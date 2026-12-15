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
    void contextShifter();
    // 退出时释放互斥锁；中途结束时也归还还未通过 V 交出的缓冲区许可。
    void releaseProcessSemaphores(PCB* process, bool interrupted);
    Core::Semaphore mutex{1, {}};
    Core::Semaphore empty{1, {}};
    Core::Semaphore full{0, {}};

private:
    static constexpr int semaphoreCount = Core::EMPTY + 1;
    std::array<Core::Semaphore*, semaphoreCount> semaphores();
    void consumeGrant(int index);
    void postSemaphore(PCB* process, int index);
    std::map<PCB*, std::array<int, semaphoreCount>> grants_;
};

#endif
