#ifndef OSDESIGN_CPU_H
#define OSDESIGN_CPU_H

#include "kernel/core/Core.h"
#include "kernel/process/PCB.h"
#include "kernel/program/Instruction.h"

class CPU {
public:
    int id;
    PCB* pcb = nullptr;
    enum State { ERROR, IO, END, CONTINUE, YIELDED, BLOCKED };
    State execute(Instruction instruction);
    void contextShifter();
    Core::Semaphore mutex{1, {}};
    Core::Semaphore empty{1, {}};
    Core::Semaphore full{0, {}};
};

#endif
