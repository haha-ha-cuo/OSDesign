#ifndef OSDESIGN_OS_H
#define OSDESIGN_OS_H
#include "Dram.h"
#include "IO.h"
#include "PCB.h"
#include "Process.h"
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
    // 成功时输出主存中的 CREATING 槽位；表满时输出 nullptr，调用方不得 delete。
    State createProcess(PCB*& pcb);
    State createChildProcess(PCB* pcb);
    // 调用方保证 PCB 绑定有效 Process、等待已结束且尚未入队。
    State setProcessReady(PCB* pcb);
    /**
     * 逐行加载指令，跳过空白行；成功时替换进程原有程序。
     * 空指针、空程序、文件读入或解析失败时返回 FAILURE，并保留原有程序。
     */
    State loadfile(Process* process, const std::string& filename);
    Dram dram;
    int pid_ = 1;
    int allocatePid() { return pid_++; }
    // 非拥有指针；进程在队列中时，调用方须保证 PCB 和 Process 有效且不重复入队。
    inline static std::queue<PCB*> blockedProcesses;
    IO io;
    /**
     * 单设备 FIFO：每次调用为队首 I/O 服务一个 tick，完成后移出并加入就绪队列。
     * 队列仅存放有效且未完成的 I/O 阻塞进程；空队列或正常处理返回 SUCCESS。
     * 全局时钟由调用方推进，每个时钟 tick 调用一次。
     */
    State processBlocked();
    void wait(PCB* pcb, Semaphore* semaphore);
    void signal(PCB* pcb, Semaphore* semaphore);
    void block(PCB* pcb, Semaphore* semaphore);
    void wakeup(PCB* pcb, Semaphore* semaphore);
    int timeQuantum = 2;
    void RR(CPU* cpu);
    int sliceUsed = 0;
};

#endif //OSDESIGN_OS_H
