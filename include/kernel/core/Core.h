#ifndef OSDESIGN_OS_H
#define OSDESIGN_OS_H
#include "kernel/core/IO.h"
#include "kernel/ipc/IpcManager.h"
#include "kernel/memory/Dram.h"
#include "kernel/process/PCB.h"
#include "kernel/process/Process.h"
#include <iosfwd>
#include <list>
#include <queue>
#include <string>

class CPU;

class Core {
public:
    enum State {
        SUCCESS,
        FAILURE,
    };

    typedef struct Semaphore {
        int value;
        std::list<PCB*> PCBlist;
    } Semaphore;
    /**
     * 创建 PCB 并申请私有内存；不足时优先按就绪队列顺序换出，无就绪进程则选择阻塞进程。
     * 失败时 pcb 为空，之前已换出的进程保持挂起。
     */
    State createProcess(PCB*& pcb, int memoryUnits = 1);
    State createChildProcess(PCB* pcb);
    // 回收由本 Core 创建且已处于 END 状态的进程的私有内存和 IPC 引用，保留 PCB 供统计。
    State releaseProcessMemory(const PCB& pcb);
    State setProcessReady(PCB* pcb);
    State loadfile(Process* process, const std::string& filename);
    // 从指令文本流加载程序；解析失败时保留原程序。
    State loadProgram(Process* process, std::istream& input);
    Dram dram;
    IpcManager ipc;
    int pid_ = 1;
    int allocatePid() { return pid_++; }
    inline static std::queue<PCB*> blockedProcesses;
    IO io;
    State processBlocked();
    static void wait(PCB* pcb, Semaphore* semaphore);
    static void signal(PCB* pcb, Semaphore* semaphore);
    static void block(PCB* pcb, Semaphore* semaphore);
    static void wakeup(PCB* pcb, Semaphore* semaphore);
    int timeQuantum = 5;
    void RR(CPU* cpu);
    int sliceUsed = 0;
    enum SemaphoreType {
        MUTEX,
        FULL,
        EMPTY,
    };
    /**
     * targetPcb 须指向本 Core 的有效 PCB，支持 READY 和 BLOCK 状态；阻塞挂起保留等待队列位置。
     * 换出失败时保留状态和队列，成功后保留 PCB 执行现场。
     */
    State suspendProcess(PCB* targetPcb);
};

#endif
