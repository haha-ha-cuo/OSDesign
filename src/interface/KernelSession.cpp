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
        std::swap(saved_, Dispatcher::processes);
        std::swap(session_.blocked_, Core::blockedProcesses);
        std::swap(session_.tick_, CLOCK::t);
        std::swap_ranges(session_.buffer_.begin(), session_.buffer_.end(), Dram::buffer);
    }
    std::queue<Process> saved_;
    KernelSession& session_;
};

KernelSession::KernelSession(bool singleCpu, MemoryManager::Layout layout)
    : core_{.dram = Dram(layout)}, scheduler_(singleCpu) {}

void KernelSession::Record(int pid, std::string message, std::string action) {
    events_.push_back({CLOCK::t, pid, std::move(message), std::move(action)});
}

int KernelSession::Create(const std::string& name, const std::string& path,
                          const std::string& source, std::string& error, int memoryUnits,
                          PageAccess access) {
    Scope scope(*this);
    Process program;
    std::istringstream input(source);
    if (core_.loadProgram(&program, input) != Core::SUCCESS) {
        error = "程序指令解析失败";
        return 0;
    }
    const auto layout = core_.dram.privateMemory().layout();
    std::vector<PCB*> swapCandidates;
    // 只有连续分区需要按就绪顺序选择整进程换出。
    if (layout == MemoryManager::Layout::Partitioned) {
        for (int pid : readyPids()) {
            auto* candidate = entries_.at(pid).process.pcb;
            if (candidate->state != PCB::READY) continue;
            Process slot;
            slot.pcb = candidate;
            Dispatcher::processes.push(std::move(slot));
        }
        for (const auto& [pid, entry] : entries_) {
            auto* candidate = entry.process.pcb;
            if (candidate->state == PCB::READY || candidate->state == PCB::BLOCK)
                swapCandidates.push_back(candidate);
        }
    }
    PCB* pcb = nullptr;
    const auto result = core_.createProcess(pcb, memoryUnits);
    for (const auto* candidate : swapCandidates) {
        if (candidate->state == PCB::READY_SUSPENDED)
            Record(candidate->pid, "主存不足，自动换出：READY → READY_SUSPENDED");
        if (candidate->state == PCB::BLOCK_SUSPENDED)
            Record(candidate->pid, "主存不足，自动换出：BLOCK → BLOCK_SUSPENDED");
    }
    SyncThreads();
    if (result != Core::SUCCESS) {
        error = layout == MemoryManager::Layout::DemandPaged
                    ? "创建失败：PCB 已满或逻辑内存申请无效"
                    : "创建失败：PCB、主存或交换区不足";
        return 0;
    }
    auto& entry = entries_[pcb->pid];
    entry.process = std::move(program);
    entry.path = path;
    entry.process.pcb = pcb;
    pcb->process = &entry.process;
    pcb->name = name.empty() ? "process_" + std::to_string(pcb->pid) : name;
    scheduler_.create(*pcb, 0);
    if (layout == MemoryManager::Layout::DemandPaged) {
        entry.useEntryPage = access == PageAccess::Program;
        if (entry.useEntryPage) core_.dram.readPrivate(pcb->pid, 0);
        Record(pcb->pid,
               "建立页表，逻辑 " + std::to_string(memoryUnits) + " 单元，驻留 " +
                   std::to_string(memoryUsed(pcb->pid)) + " 单元",
               "创建进程");
        return pcb->pid;
    }
    for (const auto& part : core_.dram.memoryPartitions()) {
        if (part.pid != pcb->pid) continue;
        Record(pcb->pid,
               "分配主存 [" + std::to_string(part.start) + ", " +
                   std::to_string(part.start + part.units - 1) + "]，进入就绪队列",
               "创建进程");
    }
    return pcb->pid;
}

bool KernelSession::SendMessage(int sender, int recipient, int value) {
    Scope scope(*this);
    const bool sent = core_.sendMessage(sender, recipient, value);
    SyncThreads();
    return sent;
}

void KernelSession::WakeGranted(std::span<const int> granted) {
    Scope scope(*this);
    core_.wakeGranted(granted);
    SyncThreads();
}

void KernelSession::ReleaseMemory(PCB* pcb, std::string action) {
    const int units = memoryUsed(pcb->pid);
    core_.releaseProcessMemory(*pcb);
    const bool paged = core_.dram.privateMemory().layout() != MemoryManager::Layout::Partitioned;
    std::string message = paged ? "回收页表，" : "";
    message += units || paged ? "释放主存 " + std::to_string(units) + " 单元" : "释放交换区";
    Record(pcb->pid, std::move(message), std::move(action));
}

void KernelSession::SyncThreads() {
    for (auto& [pid, entry] : entries_)
        scheduler_.sync(*entry.process.pcb);
}

void KernelSession::Dispatch(bool sequential) {
    scheduler_.dispatch(sequential);
    for (int i = 0; i < cpuCount(); ++i) {
        auto* t = scheduler_.current(i);
        if (!t) continue;
        scheduler_.sync(*t->process->pcb);
    }
}

int KernelSession::cpuFor(const TCB& t) const {
    for (int i = 0; i < cpuCount(); ++i)
        if (scheduler_.current(i) == &t) return i + 1;
    return 0;
}

int KernelSession::AddThread(int pid, int address) {
    auto it = entries_.find(pid);
    if (it == entries_.end() || it->second.process.pcb->state == PCB::END) return -1;
    return scheduler_.create(*it->second.process.pcb, address);
}

bool KernelSession::YieldThread(int pid, int tid) {
    auto it = entries_.find(pid);
    if (it == entries_.end()) return false;
    auto& threads = it->second.process.pcb->threads;
    auto t = threads.find(tid);
    if (t == threads.end() || t->second.state != PCB::RUNNING) return false;
    scheduler_.yield(t->second);
    return true;
}

void KernelSession::EndThread(TCB& t, bool killed) {
    if (t.IOtag) {
        auto& queue = Core::blockedProcesses;
        for (auto n = queue.size(); n > 0; --n) {
            auto* waiter = queue.front();
            queue.pop();
            if (waiter != &t) queue.push(waiter);
        }
    }
    if ((t.wait == PCB::Wait::Resource || t.wait == PCB::Wait::Unsafe) && core_.resources)
        core_.resources->cancelRequest(t.pid);
    cpu_.releaseProcessSemaphores(&t, killed);
    t.state = PCB::END;
    t.killed = killed;
    t.wait = PCB::Wait::None;
    t.joinTarget = 0;
    t.IOtag = false;
    t.ioRemainingTicks = 0;
}

bool KernelSession::KillThread(int pid, int tid) {
    auto it = entries_.find(pid);
    if (it == entries_.end()) return false;
    Scope scope(*this);
    auto* pcb = it->second.process.pcb;
    auto t = pcb->threads.find(tid);
    if (t == pcb->threads.end() || t->second.state == PCB::END) return false;
    EndThread(t->second, true);
    scheduler_.sync(*pcb);
    if (pcb->state == PCB::END) ReleaseMemory(pcb, "最后一个线程被撤销");
    SyncThreads();
    return true;
}

void KernelSession::Finish(PCB* pcb, bool error) {
    if (error) pcb->exitCode = -1;
    for (auto& [tid, t] : pcb->threads)
        if (t.state != PCB::END) EndThread(t, true);
    scheduler_.sync(*pcb);
    ReleaseMemory(pcb, error ? "执行错误" : "EXIT " + std::to_string(pcb->exitCode));
    SyncThreads();
}

void KernelSession::Remove(int pid) {
    Scope scope(*this);
    auto* pcb = entries_.at(pid).process.pcb;
    if (pcb->state != PCB::END) Finish(pcb, false);
    Record(pid, "进程已结束并移除");
    *pcb = PCB{};
    entries_.erase(pid);
}

// 处理不计费指令，直到该 CPU 取得下一条需要占用 tick 的指令。
bool KernelSession::Prepare(int cpu) {
    auto* t = scheduler_.current(cpu);
    if (!t) return false;
    auto& pcb = *t->process->pcb;
    // 指令保存在宿主容器中，模拟取指时还需调回可能被 FIFO 换出的入口页。
    if (entries_.at(pcb.pid).useEntryPage) core_.dram.readPrivate(pcb.pid, 0);
    const auto& code = t->process->programs;
    const auto instruction = t->programCounter < code.size() ? code[t->programCounter]
                                                             : Instruction{Instruction::ThreadExit};
    switch (instruction.type) {
        case Instruction::Exit:
            pcb.exitCode = instruction.argument;
            pcb.programCounter = ++t->programCounter;
            EndThread(*t, false);
            Finish(&pcb, false);
            break;
        case Instruction::ThreadExit:
            pcb.programCounter = ++t->programCounter;
            EndThread(*t, false);
            scheduler_.sync(pcb);
            if (pcb.state == PCB::END) ReleaseMemory(&pcb, "最后一个线程退出");
            break;
        case Instruction::Yield:
            ++t->programCounter;
            scheduler_.yield(*t);
            Record(pcb.pid, "YIELD → READY");
            break;
        case Instruction::IO:
        case Instruction::READ:
            cpu_.executeThread(*t, instruction, &core_);
            Record(pcb.pid, "RUNNING → BLOCK；等待 I/O");
            break;
        default: return false;
    }
    SyncThreads();
    return true;
}

CPU::State KernelSession::Execute(TCB& task, Instruction instruction) {
    auto& pcb = *task.process->pcb;
    if (instruction.type == Instruction::ThreadCreate ||
        instruction.type == Instruction::ThreadJoin) {
        if (instruction.type == Instruction::ThreadCreate) {
            const int tid = AddThread(task.pid, instruction.argument);
            if (tid < 0) return CPU::ERROR;
            Record(task.pid, "创建 TID=" + std::to_string(tid));
        } else {
            auto it = pcb.threads.find(instruction.argument);
            if (it == pcb.threads.end() || instruction.argument == task.tid) return CPU::ERROR;
            if (it->second.state != PCB::END) {
                task.joinTarget = instruction.argument;
                task.state = PCB::BLOCK;
            }
        }
        ++task.programCounter;
        ++task.CPUTime;
        return task.joinTarget ? CPU::BLOCKED : CPU::CONTINUE;
    }
    ExecutionContext* semaphoreWaiter = nullptr;
    if (instruction.type == Instruction::V) {
        Core::Semaphore* semaphores[] = {&cpu_.mutex, &cpu_.full, &cpu_.empty};
        const auto& queue = semaphores[instruction.argument]->PCBlist;
        if (!queue.empty()) semaphoreWaiter = queue.front();
    }
    const auto result = cpu_.executeThread(task, instruction, &core_);
    if (instruction.type == Instruction::ACCESS || instruction.type == Instruction::RECV ||
        instruction.type == Instruction::GET)
        pcb.lastReadValue = task.lastReadValue;
    const auto arg = std::to_string(instruction.argument);
    if (result == CPU::CONTINUE &&
        (instruction.type == Instruction::PUT || instruction.type == Instruction::GET)) {
        const bool put = instruction.type == Instruction::PUT;
        Record(task.pid,
               "槽位 " + std::to_string(cpu_.lastRingSlot()) + (put ? " 写入 " : " 读出 ") +
                   (put ? arg : std::to_string(task.lastReadValue)),
               put ? "PUT" : "GET");
    } else if (instruction.type == Instruction::COMPUTE && task.instructionRemainingTicks == 0) {
        Record(task.pid, "计算完成", "COMPUTE " + arg);
    } else if (instruction.type == Instruction::REQUEST) {
        std::string outcome;
        if (result == CPU::ERROR) outcome = "拒绝，检查资源登记与最大需求";
        else if (task.wait == PCB::Wait::Unsafe)
            outcome = "试分配不安全，阻塞等待";
        else if (task.wait == PCB::Wait::Resource)
            outcome = "可用资源不足，阻塞等待";
        else
            outcome = "获批，持有 " +
                      std::to_string(core_.resources->table().at(task.pid).allocation[0]) + " 份";
        Record(task.pid, std::move(outcome), "REQUEST " + arg);
    } else if (instruction.type == Instruction::RELEASE) {
        Record(task.pid, result == CPU::ERROR ? "释放失败" : "归还 " + arg + " 份资源",
               "RELEASE " + arg);
    } else if (instruction.type == Instruction::SEND) {
        Record(task.pid, result == CPU::ERROR ? "发送失败" : "消息已送达 P" + arg,
               "SEND " + arg + " " + std::to_string(instruction.value));
    } else if (instruction.type == Instruction::RECV) {
        if (result == CPU::BLOCKED) Record(task.pid, "邮箱为空，阻塞等待", "RECV");
        else if (result == CPU::CONTINUE)
            Record(task.pid, "收到消息 " + std::to_string(task.lastReadValue), "RECV");
    }
    if (semaphoreWaiter && semaphoreWaiter->state == PCB::READY)
        Record(semaphoreWaiter->pid, "V 唤醒 → READY");
    if (semaphoreWaiter && semaphoreWaiter->state == PCB::READY_SUSPENDED)
        Record(semaphoreWaiter->pid, "V 唤醒 → READY_SUSPENDED；等待换入");

    return result;
}

KernelSession::CpuSample KernelSession::Step(bool roundRobin, int quantum, bool sequential) {
    Scope scope(*this);
    Dispatch(sequential);
    // 另一逻辑 CPU 上的 EXIT 可能连带撤销已选中的线程，需重新检查新派发的入口。
    for (int i = 0; i < cpuCount();) {
        if (Prepare(i)) {
            Dispatch(sequential);
            i = 0;
        } else
            ++i;
    }

    CLOCK::tick(1);
    auto* waiting = Core::blockedProcesses.empty() ? nullptr : Core::blockedProcesses.front();
    core_.processBlocked();
    if (waiting && waiting->state == PCB::READY) Record(waiting->pid, "I/O 完成 → READY");
    SyncThreads();
    CpuSample sample{};
    // 同一拍按 CPU 编号提交共享内存操作。新就绪线程在拍末派发，不能重复计费。
    for (int i = 0; i < cpuCount(); ++i) {
        auto* t = scheduler_.current(i);
        if (!t) continue;
        auto& pcb = *t->process->pcb;
        const auto before = t->CPUTime;
        const auto result = Execute(*t, t->process->programs[t->programCounter]);
        if (t->CPUTime > before) {
            sample[i] = t->pid;
            ++pcb.CPUTime;
        }
        // 指令唤醒的等待者应先于本拍被抢占的线程入队。
        SyncThreads();
        if (result == CPU::ERROR) {
            Record(t->pid, "执行错误 TID=" + std::to_string(t->tid) +
                               " PC=" + std::to_string(t->programCounter));
            Finish(&pcb, true);
        } else if (result == CPU::BLOCKED) {
            if (t->joinTarget) Record(t->pid, "等待 TID=" + std::to_string(t->joinTarget));
            else if (t->wait == PCB::Wait::None)
                Record(t->pid, "P → BLOCK；等待信号量");
        } else if (scheduler_.account(i, roundRobin, quantum)) {
            Record(t->pid, "RUNNING → READY；RR 时间片用完，抢占并移至就绪队尾");
        }
        SyncThreads();
    }
    Dispatch(sequential);
    return sample;
}

bool KernelSession::Suspend(int pid, std::string& error) {
    const auto entry = entries_.find(pid);
    if (entry == entries_.end()) {
        error = "请选择要挂起的进程";
        return false;
    }
    auto* pcb = entry->second.process.pcb;
    if (pcb->state != PCB::READY && pcb->state != PCB::BLOCK) {
        error = "当前仅支持挂起就绪（READY）或阻塞（BLOCK）进程";
        return false;
    }
    Scope scope(*this);
    if (core_.suspendProcess(pcb) != Core::SUCCESS) {
        error = "挂起失败：内存换出失败，进程保持原状态";
        return false;
    }
    scheduler_.sync(*pcb);
    Record(pid, pcb->state == PCB::BLOCK_SUSPENDED
                    ? "BLOCK → BLOCK_SUSPENDED；已换出至模拟交换区，继续等待原事件"
                    : "READY → READY_SUSPENDED；已换出至模拟交换区并释放主存");
    return true;
}

std::deque<int> KernelSession::readyPids() const {
    return scheduler_.readyPids();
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
