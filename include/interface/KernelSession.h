#ifndef OSDESIGN_INTERFACE_KERNELSESSION_H
#define OSDESIGN_INTERFACE_KERNELSESSION_H

#include "kernel/core/CPU.h"
#include "kernel/process/ThreadScheduler.h"
#include <array>
#include <map>
#include <string>
#include <vector>

namespace interface {

// 单线程 UI 的内核会话；PCB 引用有效至进程删除或会话销毁。
class KernelSession {
public:
    // 普通程序在装载和取指时访问第 0 页，分页演示由脚本显式控制访问顺序。
    enum class PageAccess { Program, ExplicitOnly };
    struct Entry {
        Process process;
        std::string path;
        bool useEntryPage = false;
    };
    struct Event {
        int tick;
        int pid;
        std::string message;
        std::string action;
    };
    explicit KernelSession(bool singleCpu = false,
                           MemoryManager::Layout layout = MemoryManager::Layout::DemandPaged);
    KernelSession(const KernelSession&) = delete;
    KernelSession& operator=(const KernelSession&) = delete;
    int Create(const std::string& name, const std::string& path, const std::string& source,
               std::string& error, int memoryUnits = 1, PageAccess access = PageAccess::Program);
    // 每个逻辑 CPU 最多执行一个计费 tick，返回各自实际执行的 PID，0 表示空闲。
    using CpuSample = std::array<int, ThreadScheduler::cpuCount>;
    CpuSample Step(bool roundRobin, int quantum, bool sequential = false);
    // 在现有程序的指定指令地址创建用户线程。失败返回 -1。
    int AddThread(int pid, int address);
    bool KillThread(int pid, int tid);
    bool YieldThread(int pid, int tid);
    int cpuCount() const { return scheduler_.capacity(); }
    int cpuFor(const TCB& t) const;
    IpcManager& ipc() { return core_.ipc; }
    std::optional<ResourceManager>& resources() { return core_.resources; }
    bool SendMessage(int sender, int recipient, int value);
    void WakeGranted(std::span<const int> granted);
    Dram& memory() { return core_.dram; }
    // 支持就绪和阻塞进程；失败原因写入 error。
    bool Suspend(int pid, std::string& error);
    void Remove(int pid);
    const std::map<int, Entry>& entries() const { return entries_; }
    int tick() const { return tick_; }
    int runningPid(int cpu = 0) const {
        auto* t = scheduler_.current(cpu);
        return t ? t->pid : 0;
    }
    int sliceUsed(int cpu = 0) const { return scheduler_.slice(cpu); }
    std::deque<int> readyPids() const;
    int memoryUsed(int pid = 0) const;
    int sharedValue(int index) const { return buffer_[index]; }
    std::vector<Event> TakeEvents();

private:
    class Scope;
    void SyncThreads();
    void Dispatch(bool sequential);
    void EndThread(TCB& t, bool killed);
    bool Prepare(int cpu);
    CPU::State Execute(TCB& task, Instruction instruction);
    void Finish(PCB* pcb, bool error);
    void ReleaseMemory(PCB* pcb, std::string action);
    void Record(int pid, std::string message, std::string action = {});
    Core core_;
    // 两个逻辑 CPU 按编号共用指令执行器，信号量和许可表在整个会话内共享。
    CPU cpu_;
    ThreadScheduler scheduler_;
    std::map<int, Entry> entries_;
    std::queue<ExecutionContext*> blocked_;
    std::array<int, Dram::sharedBufferSize> buffer_{};
    int tick_ = 0;
    std::vector<Event> events_;
};

} // namespace interface
#endif
