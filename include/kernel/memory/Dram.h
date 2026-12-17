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
    // PCB 容量独立于进程当前驻留的页帧数。
    static constexpr int processCapacity = 32;
    static constexpr int sharedBufferSize = 10000;

    static int buffer[sharedBufferSize];
    static constexpr bool validSharedIndex(int index) {
        return index >= 0 && index < sharedBufferSize;
    }

    Dram() = default;
    explicit Dram(MemoryManager::Layout layout);
    std::span<PCB> getPCBList() { return PCBList; }
    bool allocateMemory(int pid, int units);
    bool releaseMemory(int pid);
    bool swapOut(int pid) { return memory_.swapOut(pid); }
    // 私有读写按需调页，查询映射和统计不会改变驻留状态。
    std::optional<int> readPrivate(int pid, int offset);
    bool writePrivate(int pid, int offset, int value);
    const MemoryManager& privateMemory() const { return memory_; }
    std::span<const MemoryPartition> memoryPartitions() const { return memory_.partitions(); }

private:
    std::array<PCB, processCapacity> PCBList{};
    MemoryManager memory_{{.units = privateMemoryUnits}};
};

#endif
