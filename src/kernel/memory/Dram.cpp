#include "kernel/memory/Dram.h"

int Dram::buffer[Dram::sharedBufferSize]{};

bool Dram::allocateMemory(int pid, int units) {
    return memory_.allocate(pid, units);
}

bool Dram::releaseMemory(int pid) {
    return memory_.release(pid);
}
