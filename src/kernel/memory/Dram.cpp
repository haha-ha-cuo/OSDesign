#include "kernel/memory/Dram.h"

int Dram::buffer[Dram::sharedBufferSize]{};

Dram::Dram(MemoryManager::Layout layout)
    : memory_({.units = privateMemoryUnits,
               .layout = layout,
               .swapUnits = layout == MemoryManager::Layout::Partitioned ? swapMemoryUnits : 0}) {}

bool Dram::allocateMemory(int pid, int units) {
    return memory_.allocate(pid, units);
}

bool Dram::releaseMemory(int pid) {
    return memory_.release(pid);
}

std::optional<int> Dram::readPrivate(int pid, int offset) {
    memory_.handleFault(pid, offset);
    return memory_.read(pid, offset);
}

bool Dram::writePrivate(int pid, int offset, int value) {
    memory_.handleFault(pid, offset);
    return memory_.write(pid, offset, value);
}
