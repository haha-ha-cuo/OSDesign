#include "kernel/memory/MemoryManager.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

MemoryManager::MemoryManager(Config config) : config_(config) {
    if (config.units <= 0 || config.swapUnits < 0 ||
        (config.layout == Layout::Paged &&
         (config.pageSize <= 0 || config.units % config.pageSize != 0)) ||
        (config.layout != Layout::Partitioned && config.swapUnits != 0)) {
        throw std::invalid_argument("内存配置无效");
    }
    storage_.resize(config.units);
    partitions_.push_back({0, config.units, 0});
}

bool MemoryManager::allocate(int pid, int units) {
    if (units <= 0 || units > config_.units || config_.layout == Layout::Segmented) {
        return false;
    }
    if (config_.layout == Layout::Partitioned) {
        return allocateRegions(pid, std::span(&units, 1));
    }

    std::vector<int> sizes;
    for (int remaining = units; remaining > 0;) {
        const int size = std::min(remaining, config_.pageSize);
        sizes.push_back(size);
        remaining -= size;
    }
    return allocateRegions(pid, sizes);
}

bool MemoryManager::allocateSegments(int pid, std::span<const int> units) {
    return config_.layout == Layout::Segmented && allocateRegions(pid, units);
}

bool MemoryManager::allocateRegions(int pid, std::span<const int> sizes) {
    if (pid <= 0 || allocations_.contains(pid) || sizes.empty()) {
        return false;
    }
    auto trial = partitions_;
    Allocation allocation;
    for (const int logicalUnits : sizes) {
        if (logicalUnits <= 0) {
            return false;
        }
        const int physicalUnits = config_.layout == Layout::Paged ? config_.pageSize : logicalUnits;
        const auto base = reserve(trial, pid, physicalUnits);
        if (!base) {
            return false;
        }
        allocation.regions.push_back({*base, logicalUnits});
    }
    const auto inserted = allocations_.emplace(pid, std::move(allocation)).first;
    partitions_.swap(trial);
    for (const auto& region : inserted->second.regions) {
        std::fill_n(storage_.begin() + region.base, region.logicalUnits, 0);
    }
    return true;
}

std::optional<int> MemoryManager::reserve(std::vector<Partition>& partitions, int pid,
                                          int units) const {
    auto selected = partitions.end();
    for (auto partition = partitions.begin(); partition != partitions.end(); ++partition) {
        if (partition->pid == 0 && partition->units >= units &&
            (selected == partitions.end() || partition->units < selected->units)) {
            selected = partition;
            if (config_.placement == Placement::FirstFit || partition->units == units) {
                break;
            }
        }
    }
    if (selected == partitions.end()) {
        return std::nullopt;
    }
    if (selected->units > units) {
        const Partition remainder{selected->start + units, selected->units - units, 0};
        selected = partitions.insert(selected + 1, remainder) - 1;
        selected->units = units;
    }
    selected->pid = pid;
    return selected->start;
}

bool MemoryManager::release(int pid) {
    const auto allocation = allocations_.find(pid);
    if (allocation == allocations_.end()) {
        return false;
    }
    if (allocation->second.swap) {
        swapUsed_ -= static_cast<int>(allocation->second.swap->size());
    } else {
        freePhysical(pid);
    }
    allocations_.erase(allocation);
    return true;
}

void MemoryManager::freePhysical(int pid) {
    for (auto& partition : partitions_) {
        if (partition.pid == pid) {
            partition.pid = 0;
        }
    }
    auto free = partitions_.begin();
    for (auto next = free + 1; next != partitions_.end();) {
        if (free->pid == 0 && next->pid == 0) {
            free->units += next->units;
            next = partitions_.erase(next);
        } else {
            free = next++;
        }
    }
}

bool MemoryManager::swapOut(int pid) {
    const auto allocation = allocations_.find(pid);
    if (config_.layout != Layout::Partitioned || allocation == allocations_.end() ||
        allocation->second.swap) {
        return false;
    }
    auto& record = allocation->second;
    const auto& region = record.regions.front();
    if (region.logicalUnits > config_.swapUnits - swapUsed_) {
        return false;
    }
    const auto start = storage_.begin() + region.base;
    record.swap.emplace(start, start + region.logicalUnits);
    swapUsed_ += region.logicalUnits;
    freePhysical(pid);
    return true;
}

bool MemoryManager::swapIn(int pid) {
    const auto allocation = allocations_.find(pid);
    if (allocation == allocations_.end() || !allocation->second.swap) {
        return false;
    }
    auto& record = allocation->second;
    auto& region = record.regions.front();
    const auto base = reserve(partitions_, pid, region.logicalUnits);
    if (!base) {
        return false;
    }
    std::ranges::copy(*record.swap, storage_.begin() + *base);
    region.base = *base;
    swapUsed_ -= region.logicalUnits;
    record.swap.reset();
    return true;
}

std::optional<int> MemoryManager::translate(int pid, int offset, int segment) const {
    const auto allocation = allocations_.find(pid);
    if (allocation == allocations_.end() || allocation->second.swap || offset < 0 || segment < 0 ||
        (config_.layout != Layout::Segmented && segment != 0)) {
        return std::nullopt;
    }
    if (config_.layout == Layout::Paged) {
        segment = offset / config_.pageSize;
        offset %= config_.pageSize;
    }
    const auto& regions = allocation->second.regions;
    if (static_cast<std::size_t>(segment) >= regions.size() ||
        offset >= regions[segment].logicalUnits) {
        return std::nullopt;
    }
    return regions[segment].base + offset;
}

std::optional<int> MemoryManager::read(int pid, int offset, int segment) const {
    const auto address = translate(pid, offset, segment);
    return address ? std::optional<int>{storage_[*address]} : std::nullopt;
}

bool MemoryManager::write(int pid, int offset, int value, int segment) {
    const auto address = translate(pid, offset, segment);
    if (!address) {
        return false;
    }
    storage_[*address] = value;
    return true;
}
