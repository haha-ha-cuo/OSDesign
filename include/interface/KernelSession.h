#ifndef OSDESIGN_INTERFACE_KERNELSESSION_H
#define OSDESIGN_INTERFACE_KERNELSESSION_H

#include "kernel/core/CPU.h"
#include "kernel/process/UserThread.h"
#include <array>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace interface {

// 单线程 UI 的内核会话；PCB 引用有效至进程删除或会话销毁。
class KernelSession {
public:
    struct Entry {
        Process process;
        std::string path;
        std::unique_ptr<UserThreadScheduler> threads;
    };
    struct Event {
        int tick;
        int pid;
        std::string message;
        std::string action;
    };
    KernelSession();
    KernelSession(const KernelSession&) = delete;
    KernelSession& operator=(const KernelSession&) = delete;
    int Create(const std::string& name, const std::string& path, const std::string& source,
               std::string& error, int memoryUnits = 1);
    // 推进一个时钟 tick，返回实际消耗 CPU 的 PID，空闲返回 0。
    int Step(bool roundRobin, int quantum);
    int CreateThreadProcess(const std::string& name, const std::string& path,
                            const std::string& source, std::string& error);
    int AddThread(int pid, const std::string& name, const std::string& source, std::string& error);
    bool KillThread(int pid, int tid);
    bool YieldThread(int pid);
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
    int runningPid() const { return cpu_.pcb ? cpu_.pcb->pid : 0; }
    int sliceUsed() const { return core_.sliceUsed; }
    std::deque<int> readyPids() const;
    int memoryUsed(int pid = 0) const;
    int sharedValue(int index) const { return buffer_[index]; }
    std::vector<Event> TakeEvents();

private:
    class Scope;
    void Dispatch();
    void Finish(PCB* pcb, bool error);
    void ReleaseMemory(PCB* pcb, std::string action);
    void Record(int pid, std::string message, std::string action = {});
    Core core_;
    CPU cpu_;
    std::map<int, Entry> entries_;
    std::queue<Process> ready_;
    std::queue<PCB*> blocked_;
    std::array<int, Dram::sharedBufferSize> buffer_{};
    int tick_ = 0;
    std::vector<Event> events_;
};

} // namespace interface
#endif
