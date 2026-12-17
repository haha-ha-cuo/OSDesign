#include "kernel/process/ThreadScheduler.h"
#include "kernel/process/Process.h"
#include <algorithm>

std::deque<int> ThreadScheduler::readyPids() const {
    std::deque<int> pids;
    for (auto* worker : ready_)
        pids.push_back(worker->user->pid);
    return pids;
}

int ThreadScheduler::create(PCB& pcb, int address) {
    if (address < 0 || static_cast<std::size_t>(address) >= pcb.process->programs.size()) return -1;
    const int tid = pcb.nextTid++;
    auto& t = pcb.threads[tid];
    t.pid = pcb.pid;
    t.tid = tid;
    t.process = pcb.process;
    t.programCounter = address;
    t.state = PCB::READY;
    sync(pcb);
    return tid;
}

void ThreadScheduler::unbind(KernelThread& worker) {
    if (worker.cpu) cpus_[worker.cpu - 1] = nullptr;
    else
        std::erase(ready_, &worker);
    worker.user->kst = 0;
    worker.user->used = 0;
    worker = {worker.id};
}

void ThreadScheduler::enqueue(KernelThread& worker) {
    if (worker.cpu) cpus_[worker.cpu - 1] = nullptr;
    worker.cpu = 0;
    worker.slice = 0;
    worker.user->state = PCB::READY;
    ready_.push_back(&worker);
}

void ThreadScheduler::sync(PCB& pcb) {
    const bool suspended = pcb.state == PCB::READY_SUSPENDED || pcb.state == PCB::BLOCK_SUSPENDED;
    int active = 0;
    for (auto& [tid, t] : pcb.threads) {
        if (t.state == PCB::END) continue;
        ++active;
        if (t.joinTarget && pcb.threads.at(t.joinTarget).state == PCB::END) {
            t.joinTarget = 0;
            t.state = PCB::READY;
        }
    }
    // 异步等待保留在 TCB 上，释放映射供同进程的其他就绪线程使用。
    for (auto& worker : pcb.workers) {
        if (worker.user &&
            (suspended || worker.user->state == PCB::BLOCK || worker.user->state == PCB::END))
            unbind(worker);
    }
    const auto count = static_cast<std::size_t>(std::min(active, 2));
    while (pcb.workers.size() < count)
        pcb.workers.push_back({pcb.nextKst++});
    while (pcb.workers.size() > count)
        pcb.workers.erase(std::ranges::find(pcb.workers, nullptr, &KernelThread::user));
    auto& queue = pcb.readyThreads;
    std::erase_if(queue, [](auto* t) {
        if (t->state == PCB::READY) return false;
        t->queued = false;
        return true;
    });
    bool running = false, ready = false;
    TCB* display = nullptr;
    pcb.wait = PCB::Wait::None;
    for (auto& [tid, t] : pcb.threads) {
        if (t.state == PCB::END) continue;
        // 资源表按进程登记，其他线程等待消息时也须保留未决资源请求。
        if (pcb.wait == PCB::Wait::None || t.wait == PCB::Wait::Resource ||
            t.wait == PCB::Wait::Unsafe)
            pcb.wait = t.wait;
        if (t.state == PCB::READY && !t.kst && !t.queued) {
            queue.push_back(&t);
            t.queued = true;
        }
        if (!display || (t.state == PCB::RUNNING && !running) ||
            (t.state == PCB::READY && !ready && !running))
            display = &t;
        running |= t.state == PCB::RUNNING;
        ready |= t.state == PCB::READY;
    }
    if (!active) {
        pcb.state = PCB::END;
        return;
    }
    pcb.programCounter = display->programCounter;
    pcb.instructionRemainingTicks = display->instructionRemainingTicks;
    pcb.IOtag = display->IOtag;
    pcb.ioRemainingTicks = display->ioRemainingTicks;
    if (suspended) {
        pcb.state = ready ? PCB::READY_SUSPENDED : PCB::BLOCK_SUSPENDED;
        return;
    }
    pcb.state = running ? PCB::RUNNING : ready ? PCB::READY : PCB::BLOCK;
    for (auto& worker : pcb.workers) {
        if (worker.user || queue.empty()) continue;
        worker.user = queue.front();
        queue.pop_front();
        worker.user->queued = false;
        worker.user->kst = worker.id;
        enqueue(worker);
    }
}

void ThreadScheduler::dispatch(bool sequential) {
    const int limit = sequential ? 1 : capacity_;
    for (int i = 0; i < limit && !ready_.empty(); ++i) {
        if (cpus_[i]) continue;
        auto& w = *ready_.front();
        ready_.pop_front();
        cpus_[i] = &w;
        w.cpu = i + 1;
        w.user->state = PCB::RUNNING;
    }
}

void ThreadScheduler::rotate(KernelThread& worker) {
    auto& current = *worker.user;
    current.used = 0;
    auto& queue = current.process->pcb->readyThreads;
    if (queue.empty()) return;
    current.state = PCB::READY;
    current.kst = 0;
    current.queued = true;
    queue.push_back(&current);
    worker.user = queue.front();
    queue.pop_front();
    worker.user->queued = false;
    worker.user->kst = worker.id;
    worker.user->state = worker.cpu ? PCB::RUNNING : PCB::READY;
}

void ThreadScheduler::yield(TCB& thread) {
    auto& pcb = *thread.process->pcb;
    auto& worker = *std::ranges::find(pcb.workers, thread.kst, &KernelThread::id);
    if (!pcb.readyThreads.empty()) rotate(worker);
    else if (worker.cpu)
        enqueue(worker);
    sync(pcb);
}

bool ThreadScheduler::account(int cpu, bool roundRobin, int quantum) {
    auto& worker = *cpus_[cpu];
    if (++worker.user->used >= userQuantum) rotate(worker);
    if (roundRobin && ++worker.slice >= quantum) {
        enqueue(worker);
        return true;
    }
    return false;
}
