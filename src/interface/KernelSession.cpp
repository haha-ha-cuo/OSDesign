#include "interface/KernelSession.h"
#include "kernel/core/CLOCK.h"
#include "kernel/process/Dispatcher.h"
#include <algorithm>
#include <sstream>
#include <utility>

namespace interface {

// 现有内核使用静态队列和共享区；进入会话时切换，避免重置或多个 UI 相互污染。
class KernelSession::Scope {
public:
    explicit Scope(KernelSession& session) : session_(session) { Swap(); }
    ~Scope() { Swap(); }

private:
    void Swap() {
        std::swap(session_.ready_, Dispatcher::processes);
        std::swap(session_.blocked_, Core::blockedProcesses);
        std::swap(session_.tick_, CLOCK::t);
        std::swap_ranges(session_.buffer_.begin(), session_.buffer_.end(), Dram::buffer);
    }
    KernelSession& session_;
};

KernelSession::KernelSession() {
    cpu_.empty.value = 2;
}

void KernelSession::Record(int pid, std::string message) {
    events_.push_back({CLOCK::t, pid, std::move(message)});
}

int KernelSession::Create(const std::string& name, const std::string& path,
                          const std::string& source, std::string& error) {
    Scope scope(*this);
    Process program;
    std::istringstream input(source);
    if (core_.loadProgram(&program, input) != Core::SUCCESS) {
        error = "程序指令解析失败";
        return 0;
    }
    PCB* pcb = nullptr;
    if (core_.createProcess(pcb) != Core::SUCCESS) {
        error = "PCB 或私有内存不足";
        return 0;
    }
    auto& entry = entries_[pcb->pid];
    entry.process = std::move(program);
    entry.path = path;
    entry.process.pcb = pcb;
    pcb->process = &entry.process;
    pcb->name = name.empty() ? "process_" + std::to_string(pcb->pid) : name;
    core_.setProcessReady(pcb);
    Record(pcb->pid, "CREATING → READY；已载入 " + path);
    return pcb->pid;
}

void KernelSession::Dispatch() {
    if (cpu_.pcb || Dispatcher::processes.empty()) return;
    cpu_.contextShifter();
    core_.sliceUsed = 0;
    Record(cpu_.pcb->pid, "READY → RUNNING；已调度");
}

void KernelSession::Finish(PCB* pcb, bool error) {
    pcb->state = PCB::END;
    if (error) pcb->exitCode = -1;
    core_.releaseProcessMemory(*pcb);
    Record(pcb->pid, error ? "执行错误 → END；已回收内存" : "EXIT → END；已回收内存");
    cpu_.pcb = nullptr;
    core_.sliceUsed = 0;
}

int KernelSession::Step(bool roundRobin, int quantum) {
    Scope scope(*this);
    core_.timeQuantum = quantum;
    Dispatch();
    // 与命令行演示保持一致：IO、YIELD、EXIT 不消耗 CPU tick。
    while (cpu_.pcb) {
        auto* pcb = cpu_.pcb;
        if (pcb->programCounter >= pcb->process->programs.size()) {
            cpu_.execute({Instruction::Exit, 0});
            Finish(pcb, false);
            Dispatch();
            continue;
        }
        const auto instruction = pcb->process->programs[pcb->programCounter];
        if (instruction.type != Instruction::IO && instruction.type != Instruction::READ &&
            instruction.type != Instruction::Yield && instruction.type != Instruction::Exit)
            break;
        const auto result = cpu_.execute(instruction);
        if (result == CPU::END || result == CPU::ERROR) {
            Finish(pcb, result == CPU::ERROR);
        } else {
            if (result == CPU::YIELDED) core_.setProcessReady(pcb);
            Record(pcb->pid, result == CPU::IO ? "RUNNING → BLOCK；等待 I/O" : "YIELD → READY");
            cpu_.pcb = nullptr;
            core_.sliceUsed = 0;
        }
        Dispatch();
    }
    CLOCK::tick(1);
    PCB* waiting = Core::blockedProcesses.empty() ? nullptr : Core::blockedProcesses.front();
    core_.processBlocked();
    if (waiting && waiting->state == PCB::READY) Record(waiting->pid, "I/O 完成 → READY");
    int busyPid = 0;
    if (cpu_.pcb) {
        auto* pcb = cpu_.pcb;
        const int previousCpuTime = pcb->CPUTime;
        const auto instruction = pcb->process->programs[pcb->programCounter];
        PCB* semaphoreWaiter = nullptr;
        if (instruction.type == Instruction::V) {
            Core::Semaphore* semaphores[] = {&cpu_.mutex, &cpu_.full, &cpu_.empty};
            const auto& queue = semaphores[instruction.argument]->PCBlist;
            if (!queue.empty()) semaphoreWaiter = queue.front();
        }
        const auto result = cpu_.execute(instruction);
        if (semaphoreWaiter && semaphoreWaiter->state == PCB::READY)
            Record(semaphoreWaiter->pid, "V 唤醒 → READY");
        if (pcb->CPUTime > previousCpuTime) busyPid = pcb->pid;
        if (result == CPU::ERROR) {
            Finish(pcb, true);
        } else if (result == CPU::BLOCKED) {
            Record(pcb->pid, "P → BLOCK；等待信号量");
            cpu_.pcb = nullptr;
            core_.sliceUsed = 0;
        } else if (roundRobin) {
            core_.RR(&cpu_);
            if (!cpu_.pcb) {
                Record(pcb->pid, "RUNNING → READY；RR 时间片用完，抢占并移至就绪队尾");
                core_.sliceUsed = 0;
            }
        }
    }
    Dispatch();
    return busyPid;
}

template <typename T, typename Predicate>
void EraseQueue(std::queue<T>& queue, Predicate predicate) {
    std::queue<T> kept;
    while (!queue.empty()) {
        if (!predicate(queue.front())) kept.push(queue.front());
        queue.pop();
    }
    queue.swap(kept);
}

bool KernelSession::Suspend(int pid) {
    auto& entry = entries_.at(pid);
    auto* pcb = entry.process.pcb;
    if (pcb->state != PCB::READY && pcb->state != PCB::RUNNING) return false;
    Scope scope(*this);
    EraseQueue(Dispatcher::processes, [pcb](const Process& p) { return p.pcb == pcb; });
    if (cpu_.pcb == pcb) {
        cpu_.pcb = nullptr;
        core_.sliceUsed = 0;
    }
    pcb->state = PCB::BLOCK;
    entry.suspended = true;
    Record(pid, "用户挂起");
    return true;
}

bool KernelSession::Resume(int pid) {
    auto& entry = entries_.at(pid);
    if (!entry.suspended) return false;
    Scope scope(*this);
    entry.suspended = false;
    core_.setProcessReady(entry.process.pcb);
    Record(pid, "恢复 → READY");
    return true;
}

void KernelSession::Remove(int pid) {
    Scope scope(*this);
    auto* pcb = entries_.at(pid).process.pcb;
    EraseQueue(Dispatcher::processes, [pcb](const Process& p) { return p.pcb == pcb; });
    EraseQueue(Core::blockedProcesses, [pcb](PCB* p) { return p == pcb; });
    for (auto* semaphore : {&cpu_.mutex, &cpu_.full, &cpu_.empty}) {
        const auto removed = std::erase(semaphore->PCBlist, pcb);
        semaphore->value += static_cast<int>(removed);
    }
    if (pcb->state != PCB::END) {
        pcb->state = PCB::END;
        core_.releaseProcessMemory(*pcb);
    }
    if (cpu_.pcb == pcb) {
        cpu_.pcb = nullptr;
        core_.sliceUsed = 0;
    }
    Record(pid, "进程已结束并移除");
    *pcb = PCB{};
    entries_.erase(pid);
}

std::deque<int> KernelSession::readyPids() const {
    auto queue = ready_;
    std::deque<int> result;
    while (!queue.empty()) {
        result.push_back(queue.front().pcb->pid);
        queue.pop();
    }
    return result;
}

int KernelSession::memoryUsed(int pid) const {
    int units = 0;
    for (const auto& partition : core_.dram.memoryPartitions())
        if (partition.pid != 0 && (pid == 0 || partition.pid == pid)) units += partition.units;
    return units;
}

std::vector<KernelSession::Event> KernelSession::TakeEvents() {
    return std::exchange(events_, {});
}

} // namespace interface
