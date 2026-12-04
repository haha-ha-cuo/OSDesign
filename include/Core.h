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
    State createProcess(PCB*& pcb);
    State createChildProcess(PCB* pcb);
    State setProcessReady(PCB* pcb);
    State loadfile(Process* process, const std::string& filename);
    Dram dram;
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
};

#endif
