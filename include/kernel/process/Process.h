#ifndef OSDESIGN_PROCESS_H
#define OSDESIGN_PROCESS_H

#include "kernel/process/PCB.h"
#include "kernel/program/Instruction.h"
#include <vector>

class Process {
    friend class Core;

public:
    PCB* pcb = nullptr;
    std::vector<Instruction> programs;
    Process();
};

#endif
