#ifndef OSDESIGN_MEMORY_H
#define OSDESIGN_MEMORY_H
#include "PCB.h"
#include <array>
#include <span>

class Dram {
private:
    std::array<PCB, 16> PCBList{};

public:
    std::span<PCB> getPCBList() { return PCBList; }
    static int buffer[10000];
};

#endif
