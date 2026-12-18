#ifndef OSDESIGN_CPU_H
#define OSDESIGN_CPU_H

#include "kernel/core/Core.h"
#include "kernel/process/PCB.h"
#include "kernel/program/Instruction.h"
#include <array>
#include <map>

class CPU {
public:
    int id;
    PCB* pcb = nullptr;
    enum State { ERROR, IO, END, CONTINUE, YIELDED, BLOCKED };
    // 资源和邮箱指令需要当前进程所属的内核，其他指令可独立执行。
    State execute(Instruction instruction, Core* core = nullptr);
    State executeThread(ExecutionContext& context, Instruction instruction, Core* core);
    void contextShifter();
    // 退出时释放互斥锁；中途结束时也归还还未通过 V 交出的缓冲区许可。
    void releaseProcessSemaphores(ExecutionContext* process, bool interrupted);
    // 循环缓冲区使用共享区的前 ringCapacity 个槽位，读写指针由同一会话的线程共用。
    static constexpr int ringCapacity = 4;
    static_assert(ringCapacity <= Dram::sharedBufferSize);
    // 最近一次成功执行 PUT 或 GET 的槽位，尚未读写时返回 -1。
    int lastRingSlot() const { return lastRingSlot_; }
    Core::Semaphore mutex{1, {}};
    Core::Semaphore empty{ringCapacity, {}};
    Core::Semaphore full{0, {}};

private:
    static constexpr int semaphoreCount = Core::EMPTY + 1;
    std::array<Core::Semaphore*, semaphoreCount> semaphores();
    void consumeGrant(ExecutionContext* task, int index);
    void postSemaphore(ExecutionContext* process, int index);
    struct Grants {
        std::array<int, semaphoreCount> held{};
        std::array<int, semaphoreCount> pending{}; // 已完成读写，等待 V 发布的许可
    };
    std::map<ExecutionContext*, Grants> grants_;
    int in_ = 0;
    int out_ = 0;
    int lastRingSlot_ = -1;
};

#endif
