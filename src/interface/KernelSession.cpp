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

void KernelSession::Record(int pid, std::string message, std::string action) {
    events_.push_back({CLOCK::t, pid, std::move(message), std::move(action)});
}

int KernelSession::Create(const std::string& name, const std::string& path,
                          const std::string& source, std::string& error, int memoryUnits) {
    Scope scope(*this);
    Process program;
    std::istringstream input(source);
    if (core_.loadProgram(&program, input) != Core::SUCCESS) {
        error = "程序指令解析失败";
        return 0;
    }
    std::vector<PCB*> swapCandidates;
    for (const auto& [pid, entry] : entries_) {
        auto* candidate = entry.process.pcb;
        if (candidate->state == PCB::READY || candidate->state == PCB::BLOCK)
            swapCandidates.push_back(candidate);
    }
    PCB* pcb = nullptr;
    const auto result = core_.createProcess(pcb, memoryUnits);
    for (const auto* candidate : swapCandidates) {
        if (candidate->state == PCB::READY_SUSPENDED)
            Record(candidate->pid, "主存不足，自动换出：READY → READY_SUSPENDED");
        if (candidate->state == PCB::BLOCK_SUSPENDED)
            Record(candidate->pid, "主存不足，自动换出：BLOCK → BLOCK_SUSPENDED");
    }
    if (result != Core::SUCCESS) {
        error = "创建失败：PCB、主存或交换区不足";
        return 0;
    }
    auto& entry = entries_[pcb->pid];
    entry.process = std::move(program);
    entry.path = path;
    entry.process.pcb = pcb;
    pcb->process = &entry.process;
    pcb->name = name.empty() ? "process_" + std::to_string(pcb->pid) : name;
    core_.setProcessReady(pcb);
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
    return core_.sendMessage(sender, recipient, value);
}

void KernelSession::WakeGranted(std::span<const int> granted) {
    Scope scope(*this);
    core_.wakeGranted(granted);
}

void KernelSession::Dispatch() {
    if (cpu_.pcb || Dispatcher::processes.empty()) return;
    cpu_.contextShifter();
    core_.sliceUsed = 0;
    Record(cpu_.pcb->pid, "READY → RUNNING；已调度");
}

void KernelSession::ReleaseMemory(PCB* pcb, std::string action) {
    const int units = memoryUsed(pcb->pid);
    core_.releaseProcessMemory(*pcb);
    Record(pcb->pid, units ? "释放主存 " + std::to_string(units) + " 单元" : "释放交换区",
           std::move(action));
}

void KernelSession::Finish(PCB* pcb, bool error) {
    pcb->state = PCB::END;
    if (error) pcb->exitCode = -1;
    cpu_.releaseProcessSemaphores(pcb, error);
    ReleaseMemory(pcb, error ? "执行错误" : "EXIT " + std::to_string(pcb->exitCode));
    if (cpu_.pcb == pcb) {
        cpu_.pcb = nullptr;
        core_.sliceUsed = 0;
    }
}

int KernelSession::Step(bool roundRobin, int quantum) {
    Scope scope(*this);
    core_.timeQuantum = quantum;
    Dispatch();
    // 与命令行演示保持一致：IO、YIELD、EXIT 不消耗 CPU tick。
    while (cpu_.pcb) {
        auto* pcb = cpu_.pcb;
        if (entries_.at(pcb->pid).threads) break;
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
    if (waiting && waiting->state == PCB::READY_SUSPENDED)
        Record(waiting->pid, "I/O 完成 → READY_SUSPENDED；等待换入");
    int busyPid = 0;
    if (cpu_.pcb) {
        auto* pcb = cpu_.pcb;
        const int previousCpuTime = pcb->CPUTime;
        CPU::State result = CPU::CONTINUE;
        if (auto& scheduler = entries_.at(pcb->pid).threads; scheduler) {
            if (!scheduler->step(cpu_)) Record(pcb->pid, "线程执行失败，已由线程调度器撤销");
            if (pcb->state == PCB::END) result = CPU::END;
        } else {
            const auto instruction = pcb->process->programs[pcb->programCounter];
            PCB* semaphoreWaiter = nullptr;
            if (instruction.type == Instruction::V) {
                Core::Semaphore* semaphores[] = {&cpu_.mutex, &cpu_.full, &cpu_.empty};
                const auto& queue = semaphores[instruction.argument]->PCBlist;
                if (!queue.empty()) semaphoreWaiter = queue.front();
            }
            result = cpu_.execute(instruction, &core_);
            const auto arg = std::to_string(instruction.argument);
            if (instruction.type == Instruction::COMPUTE && pcb->instructionRemainingTicks == 0) {
                Record(pcb->pid, "计算完成", "COMPUTE " + arg);
            } else if (instruction.type == Instruction::REQUEST) {
                std::string outcome;
                if (result == CPU::ERROR) outcome = "拒绝，检查资源登记与最大需求";
                else if (pcb->wait == PCB::Wait::Unsafe)
                    outcome = "试分配不安全，阻塞等待";
                else if (pcb->wait == PCB::Wait::Resource)
                    outcome = "可用资源不足，阻塞等待";
                else
                    outcome = "获批，持有 " +
                              std::to_string(core_.resources->table().at(pcb->pid).allocation[0]) +
                              " 份";
                Record(pcb->pid, std::move(outcome), "REQUEST " + arg);
            } else if (instruction.type == Instruction::RELEASE) {
                Record(pcb->pid, result == CPU::ERROR ? "释放失败" : "归还 " + arg + " 份资源",
                       "RELEASE " + arg);
            } else if (instruction.type == Instruction::SEND) {
                Record(pcb->pid, result == CPU::ERROR ? "发送失败" : "消息已送达 P" + arg,
                       "SEND " + arg + " " + std::to_string(instruction.value));
            } else if (instruction.type == Instruction::RECV) {
                if (result == CPU::BLOCKED) Record(pcb->pid, "邮箱为空，阻塞等待", "RECV");
                else if (result == CPU::CONTINUE)
                    Record(pcb->pid, "收到消息 " + std::to_string(pcb->lastReadValue), "RECV");
            }
            if (semaphoreWaiter && semaphoreWaiter->state == PCB::READY)
                Record(semaphoreWaiter->pid, "V 唤醒 → READY");
            if (semaphoreWaiter && semaphoreWaiter->state == PCB::READY_SUSPENDED)
                Record(semaphoreWaiter->pid, "V 唤醒 → READY_SUSPENDED；等待换入");
        }
        if (pcb->CPUTime > previousCpuTime) busyPid = pcb->pid;
        if (result == CPU::ERROR || result == CPU::END) {
            Finish(pcb, result == CPU::ERROR);
        } else if (result == CPU::BLOCKED) {
            if (pcb->wait == PCB::Wait::None) Record(pcb->pid, "P → BLOCK；等待信号量");
            cpu_.pcb = nullptr;
            core_.sliceUsed = 0;
        } else if (roundRobin && busyPid != 0) {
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

int KernelSession::CreateThreadProcess(const std::string& name, const std::string& path,
                                       const std::string& source, std::string& error) {
    const int pid = Create(name, path, source, error);
    if (!pid) return 0;
    auto& entry = entries_.at(pid);
    entry.threads = std::make_unique<UserThreadScheduler>(entry.process.pcb);
    if (AddThread(pid, name, source, error) < 0) {
        Remove(pid);
        return 0;
    }
    return pid;
}

int KernelSession::AddThread(int pid, const std::string& name, const std::string& source,
                             std::string& error) {
    auto it = entries_.find(pid);
    if (it == entries_.end() || !it->second.threads) {
        error = "不是线程进程；请先使用 thread start <程序>";
        return -1;
    }
    Process program;
    std::istringstream input(source);
    if (core_.loadProgram(&program, input) != Core::SUCCESS) {
        error = "线程程序解析失败";
        return -1;
    }
    const int tid = it->second.threads->create(name, std::move(program.programs));
    if (tid < 0) error = "线程创建失败：进程已结束、线程已满或含不支持的 I/O、P/V、资源或邮箱指令";
    return tid;
}

bool KernelSession::KillThread(int pid, int tid) {
    auto it = entries_.find(pid);
    if (it == entries_.end() || !it->second.threads) return false;
    Scope scope(*this);
    auto& entry = it->second;
    if (!entry.threads->kill(tid)) return false;
    if (entry.process.pcb->state == PCB::END) {
        EraseQueue(Dispatcher::processes,
                   [&](const Process& process) { return process.pcb == entry.process.pcb; });
        Finish(entry.process.pcb, false);
    }
    return true;
}

bool KernelSession::YieldThread(int pid) {
    auto it = entries_.find(pid);
    if (it == entries_.end() || !it->second.threads || it->second.threads->finished()) return false;
    it->second.threads->yield();
    return true;
}

void KernelSession::Remove(int pid) {
    Scope scope(*this);
    auto* pcb = entries_.at(pid).process.pcb;
    EraseQueue(Dispatcher::processes, [pcb](const Process& p) { return p.pcb == pcb; });
    EraseQueue(Core::blockedProcesses, [pcb](PCB* p) { return p == pcb; });
    if (pcb->state != PCB::END) {
        pcb->state = PCB::END;
        cpu_.releaseProcessSemaphores(pcb, true);
        ReleaseMemory(pcb, "撤销进程");
    }
    if (cpu_.pcb == pcb) {
        cpu_.pcb = nullptr;
        core_.sliceUsed = 0;
    }
    Record(pid, "进程已结束并移除");
    *pcb = PCB{};
    entries_.erase(pid);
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
    Record(pid, pcb->state == PCB::BLOCK_SUSPENDED
                    ? "BLOCK → BLOCK_SUSPENDED；已换出至模拟交换区，继续等待原事件"
                    : "READY → READY_SUSPENDED；已换出至模拟交换区并释放主存");
    return true;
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
