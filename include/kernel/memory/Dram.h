#ifndef OSDESIGN_MEMORY_H
#define OSDESIGN_MEMORY_H

#include "kernel/memory/MemoryManager.h"
#include "kernel/process/PCB.h"
#include <array>
#include <span>

class Dram {
public:
    using MemoryPartition = MemoryManager::Partition;
    static constexpr int privateMemoryUnits = 16;
    static constexpr int swapMemoryUnits = 16;
    // PCB 同时管理驻留主存和已换出的进程。
    static constexpr int processCapacity = 32;
    static constexpr int sharedBufferSize = 10000;

    static int buffer[sharedBufferSize];
    static constexpr bool validSharedIndex(int index) {
        return index >= 0 && index < sharedBufferSize;
    }

    std::span<PCB> getPCBList() { return PCBList; }
    bool allocateMemory(int pid, int units);
    bool releaseMemory(int pid);
    bool swapOut(int pid) { return memory_.swapOut(pid); }
    std::optional<int> readPrivate(int pid, int offset) const { return memory_.read(pid, offset); }
    bool writePrivate(int pid, int offset, int value) { return memory_.write(pid, offset, value); }
    std::span<const MemoryPartition> memoryPartitions() const { return memory_.partitions(); }

private:
    std::array<PCB, processCapacity> PCBList{};
    MemoryManager memory_{{.units = privateMemoryUnits, .swapUnits = swapMemoryUnits}};
};

#endif
