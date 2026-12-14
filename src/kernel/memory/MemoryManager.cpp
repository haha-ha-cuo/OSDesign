#include "kernel/memory/MemoryManager.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

MemoryManager::MemoryManager(Config config) : config_(config) {
    const bool paged = config_.layout != Layout::Partitioned;
    if (config_.units <= 0 || config_.swapUnits < 0 || (paged && config_.swapUnits != 0) ||
        (paged && (config_.pageSize <= 0 || config_.units % config_.pageSize != 0))) {
        throw std::invalid_argument("内存配置无效");
    }
    storage_.resize(config_.units);
    partitions_.push_back({0, config_.units, 0});
}

bool MemoryManager::allocate(int pid, int units) {
    if (pid <= 0 || units <= 0 || allocations_.contains(pid)) {
        return false;
    }
    if (config_.layout != Layout::DemandPaged && units > config_.units) {
        return false;
    }

    // 动态分区一次分完；分页时末页即使未满，也要占用一个完整页帧。
    const int blockSize = config_.layout == Layout::Partitioned ? units : config_.pageSize;
    std::vector<Region> regions;
    for (int left = units; left > 0; left -= blockSize) {
        regions.push_back({std::min(left, blockSize)});
    }
    if (config_.layout != Layout::DemandPaged) {
        // 在副本上试分配，避免页帧不足时留下部分已分配的页。
        auto trial = partitions_;
        for (auto& region : regions) {
            region.base = reserve(trial, pid, blockSize);
            if (!region.base) {
                return false;
            }
        }
        partitions_.swap(trial);
        for (const auto& region : regions) {
            std::fill_n(storage_.begin() + *region.base, region.length, 0);
        }
    }
    allocations_.emplace(pid, std::move(regions));
    return true;
}

bool MemoryManager::release(int pid) {
    const auto allocation = allocations_.find(pid);
    if (allocation == allocations_.end()) {
        return false;
    }
    for (const auto& region : allocation->second) {
        if (region.base) {
            freeRegion(*region.base);
        } else if (config_.layout == Layout::Partitioned) {
            swapUsed_ -= region.length;
        }
    }
    std::erase_if(residentOrder_, [pid](const ResidentPage& page) { return page.pid == pid; });
    allocations_.erase(allocation);
    return true;
}

bool MemoryManager::swapOut(int pid) {
    const auto allocation = allocations_.find(pid);
    if (config_.layout != Layout::Partitioned || allocation == allocations_.end()) {
        return false;
    }
    auto& region = allocation->second.front();
    if (!region.base || region.length > config_.swapUnits - swapUsed_) {
        return false;
    }
    const auto start = storage_.begin() + *region.base;
    region.backing.assign(start, start + region.length);
    swapUsed_ += region.length;
    freeRegion(*region.base);
    region.base.reset();
    return true;
}

bool MemoryManager::swapIn(int pid) {
    const auto allocation = allocations_.find(pid);
    if (config_.layout != Layout::Partitioned || allocation == allocations_.end()) {
        return false;
    }
    auto& region = allocation->second.front();
    if (region.base) {
        return false;
    }
    const auto base = reserve(partitions_, pid, region.length);
    if (!base) {
        return false;
    }
    std::copy(region.backing.begin(), region.backing.end(), storage_.begin() + *base);
    region.base = base;
    region.backing.clear();
    swapUsed_ -= region.length;
    return true;
}

MemoryManager::AddressResult MemoryManager::inspect(int pid, int offset) const {
    const auto allocation = allocations_.find(pid);
    if (allocation == allocations_.end() || offset < 0) {
        return {AccessStatus::Invalid, std::nullopt};
    }
    const auto& regions = allocation->second;
    int page = 0;
    if (config_.layout != Layout::Partitioned) {
        page = offset / config_.pageSize;
        offset %= config_.pageSize;
    }
    if (static_cast<std::size_t>(page) >= regions.size() || offset >= regions[page].length) {
        return {AccessStatus::Invalid, std::nullopt};
    }
    const auto base = regions[page].base;
    if (base) {
        return {AccessStatus::Resident, *base + offset};
    }
    if (config_.layout == Layout::DemandPaged) {
        return {AccessStatus::PageFault, std::nullopt};
    }
    return {AccessStatus::Invalid, std::nullopt};
}

bool MemoryManager::handleFault(int pid, int offset) {
    if (inspect(pid, offset).status != AccessStatus::PageFault) {
        return false;
    }
    const int page = offset / config_.pageSize;
    auto& region = allocations_.at(pid)[page];
    auto base = reserve(partitions_, pid, config_.pageSize);
    // 页帧等长，内存满时淘汰最早调入的一页就能腾出空间。
    if (!base) {
        evictOldest();
        base = reserve(partitions_, pid, config_.pageSize);
    }
    if (region.backing.empty()) {
        std::fill_n(storage_.begin() + *base, region.length, 0);
    } else {
        std::copy(region.backing.begin(), region.backing.end(), storage_.begin() + *base);
    }
    residentOrder_.push_back({pid, page});
    region.base = base;
    ++stats_.faults;
    return true;
}

MemoryManager::Stats MemoryManager::stats() const {
    return stats_;
}

std::optional<int> MemoryManager::translate(int pid, int offset) const {
    return inspect(pid, offset).physical;
}

std::optional<int> MemoryManager::read(int pid, int offset) const {
    const auto physical = translate(pid, offset);
    if (!physical) {
        return std::nullopt;
    }
    return storage_[*physical];
}

bool MemoryManager::write(int pid, int offset, int value) {
    const auto physical = translate(pid, offset);
    if (!physical) {
        return false;
    }
    storage_[*physical] = value;
    if (config_.layout == Layout::DemandPaged) {
        const int page = offset / config_.pageSize;
        allocations_.at(pid)[page].dirty = true;
    }
    return true;
}

std::span<const MemoryManager::Partition> MemoryManager::partitions() const {
    return partitions_;
}

std::optional<int> MemoryManager::reserve(std::vector<Partition>& partitions, int pid,
                                          int units) const {
    std::size_t chosen = partitions.size();
    for (std::size_t i = 0; i < partitions.size(); ++i) {
        const auto& partition = partitions[i];
        if (partition.pid != 0 || partition.units < units) {
            continue;
        }
        if (chosen == partitions.size() || partition.units < partitions[chosen].units) {
            chosen = i;
        }
        if (config_.placement == Placement::FirstFit || partition.units == units) {
            break;
        }
    }
    if (chosen == partitions.size()) {
        return std::nullopt;
    }
    const Partition freePartition = partitions[chosen];
    if (freePartition.units > units) {
        const Partition rest{freePartition.start + units, freePartition.units - units, 0};
        partitions.insert(partitions.begin() + chosen + 1, rest);
    }
    partitions[chosen] = {freePartition.start, units, pid};
    return freePartition.start;
}

void MemoryManager::freeRegion(int base) {
    std::size_t slot = 0;
    while (partitions_[slot].start != base) {
        ++slot;
    }
    partitions_[slot].pid = 0;

    if (slot > 0 && partitions_[slot - 1].pid == 0) {
        partitions_[slot - 1].units += partitions_[slot].units;
        partitions_.erase(partitions_.begin() + slot);
        --slot;
    }
    if (slot + 1 < partitions_.size() && partitions_[slot + 1].pid == 0) {
        partitions_[slot].units += partitions_[slot + 1].units;
        partitions_.erase(partitions_.begin() + slot + 1);
    }
}

void MemoryManager::evictOldest() {
    const auto oldest = residentOrder_.front();
    auto& region = allocations_.at(oldest.pid)[oldest.page];
    if (region.dirty) {
        const auto begin = storage_.begin() + *region.base;
        region.backing.assign(begin, begin + region.length);
        region.dirty = false;
        ++stats_.writeBacks;
    }
    freeRegion(*region.base);
    region.base.reset();
    residentOrder_.pop_front();
    ++stats_.evictions;
}
