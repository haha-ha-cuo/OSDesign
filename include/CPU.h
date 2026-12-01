#ifndef OSDESIGN_CPU_H
#define OSDESIGN_CPU_H

#include "Core.h"
#include "Instruction.h"
#include "PCB.h"

class CPU {
public:
    int id;
    PCB* pcb = nullptr;
    enum State { ERROR, IO, END, CONTINUE, YIELDED };
    State execute(Instruction instruction);
    void contextShifter();
    Core::Semaphore semaphore{1, {}};
};

#endif
