#ifndef OSDESIGN_OS_H
#define OSDESIGN_OS_H
#include "kernel/core/IO.h"
#include "kernel/ipc/IpcManager.h"
#include "kernel/memory/Dram.h"
#include "kernel/process/PCB.h"
#include "kernel/process/Process.h"
#include "kernel/resource/ResourceManager.h"
#include <iosfwd>
#include <list>
#include <optional>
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
        std::list<ExecutionContext*> PCBlist;
    } Semaphore;
    /**
     * 创建 PCB 并申请私有内存；不足时优先按就绪队列顺序换出，无就绪进程则选择阻塞进程。
     * 失败时 pcb 为空，之前已换出的进程保持挂起。
     */
    State createProcess(PCB*& pcb, int memoryUnits = 1);
    State createChildProcess(PCB* pcb);
    // 回收 END 进程的内存、IPC 和资源，保留 PCB 供统计。
    State releaseProcessMemory(const PCB& pcb);
    State setProcessReady(PCB* pcb);
    State loadfile(Process* process, const std::string& filename);
    // 从指令文本流加载程序；解析失败时保留原程序。
    State loadProgram(Process* process, std::istream& input);
    Dram dram;
    IpcManager ipc;
    std::optional<ResourceManager> resources;
    // 邮箱已有接收者等待时直接完成其 RECV，否则保留消息供稍后读取。
    bool sendMessage(int sender, int recipient, int value);
    // 资源管理器已经分配完毕，只唤醒因 REQUEST 阻塞的进程。
    void wakeGranted(std::span<const int> granted);
    int pid_ = 1;
    int allocatePid() { return pid_++; }
    inline static std::queue<ExecutionContext*> blockedProcesses;
    IO io;
    State processBlocked();
    static void wait(ExecutionContext* pcb, Semaphore* semaphore);
    static void signal(ExecutionContext* pcb, Semaphore* semaphore);
    static void block(ExecutionContext* pcb, Semaphore* semaphore);
    static void wakeup(ExecutionContext* pcb, Semaphore* semaphore);
    static constexpr int defaultTimeQuantum = 6;
    int timeQuantum = defaultTimeQuantum;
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

private:
    PCB* findProcess(int pid);
    static void resume(ExecutionContext* pcb);
};

#endif
