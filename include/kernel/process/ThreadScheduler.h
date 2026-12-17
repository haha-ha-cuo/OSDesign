#ifndef OSDESIGN_THREAD_SCHEDULER_H
#define OSDESIGN_THREAD_SCHEDULER_H
#include "kernel/process/PCB.h"
#include <array>

// PCB 拥有 TCB 和内核线程。释放 PCB 前须先让所有线程退出并同步调度队列。
class ThreadScheduler {
public:
    static constexpr int cpuCount = 2;
    static constexpr int userQuantum = 2;
    explicit ThreadScheduler(bool singleCpu = false) : capacity_(singleCpu ? 1 : cpuCount) {}
    int capacity() const { return capacity_; }
    TCB* current(int cpu) const { return cpus_[cpu] ? cpus_[cpu]->user : nullptr; }
    int slice(int cpu) const { return cpus_[cpu] ? cpus_[cpu]->slice : 0; }
    std::deque<int> readyPids() const;
    // 入口为进程内从 0 开始的指令地址。成功返回进程内的 TID，地址无效返回 -1。
    int create(PCB& pcb, int address);
    void sync(PCB& pcb);
    void dispatch(bool sequential);
    void yield(TCB& thread);
    // 返回内核时间片是否到期。用户级轮转不重置内核时间片。
    bool account(int cpu, bool roundRobin, int quantum);

private:
    void unbind(KernelThread& worker);
    void enqueue(KernelThread& worker);
    void rotate(KernelThread& worker);
    int capacity_;
    std::array<KernelThread*, cpuCount> cpus_{};
    std::deque<KernelThread*> ready_;
};
#endif
