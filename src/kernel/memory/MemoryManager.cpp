#include "kernel/memory/MemoryManager.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

MemoryManager::MemoryManager(Config config) : config_(config) {
    if (config_.units <= 0 || config_.swapUnits < 0 ||
        (config_.layout != Layout::Partitioned && config_.swapUnits != 0) ||
        (paged() && (config_.pageSize <= 0 || config_.units % config_.pageSize != 0))) {
        throw std::invalid_argument("内存配置无效");
    }
    storage_.resize(config_.units);
    partitions_.push_back({0, config_.units, 0});
}

bool MemoryManager::allocate(int pid, int units) {
    if (units <= 0 || segmented() || (!demand() && units > config_.units)) {
        return false;
    }

    std::vector<Region> regions;
    if (paged()) {
        int remaining = units;
        while (remaining > 0) {
            const int length = std::min(remaining, config_.pageSize);
            regions.push_back({length});
            remaining -= length;
        }
    } else {
        regions.push_back({units});
    }
    return allocateRegions(pid, std::move(regions));
}

bool MemoryManager::allocateSegments(int pid, std::span<const int> units) {
    if (!segmented()) {
        return false;
    }
    std::vector<Region> regions;
    for (int length : units) {
        if (length <= 0 || length > config_.units) {
            return false;
        }
        regions.push_back({length});
    }
    return allocateRegions(pid, std::move(regions));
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
    if (demand()) {
        for (auto resident = residentOrder_.begin(); resident != residentOrder_.end();) {
            if (resident->pid == pid) {
                resident = residentOrder_.erase(resident);
            } else {
                ++resident;
            }
        }
    }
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

MemoryManager::AddressResult MemoryManager::inspect(int pid, int offset, int segment) const {
    const auto allocation = allocations_.find(pid);
    if (allocation == allocations_.end()) {
        return {AccessStatus::Invalid, std::nullopt};
    }
    const auto address = locate(allocation->second, offset, segment);
    if (!address) {
        return {AccessStatus::Invalid, std::nullopt};
    }
    const auto& region = allocation->second[address->region];
    if (region.base) {
        return {AccessStatus::Resident, *region.base + address->offset};
    }
    if (demand()) {
        const auto fault = paged() ? AccessStatus::PageFault : AccessStatus::SegmentFault;
        return {fault, std::nullopt};
    }
    return {AccessStatus::Invalid, std::nullopt};
}

bool MemoryManager::handleFault(int pid, int offset, int segment) {
    const auto allocation = allocations_.find(pid);
    if (!demand() || allocation == allocations_.end()) {
        return false;
    }
    const auto address = locate(allocation->second, offset, segment);
    if (!address) {
        return false;
    }
    auto& region = allocation->second[address->region];
    if (region.base) {
        return false;
    }

    // 分段的连续空间可能需要置换多个驻留段后才能取得。
    const int units = physicalLength(region);
    auto base = reserve(partitions_, pid, units);
    while (!base) {
        evictOldest();
        base = reserve(partitions_, pid, units);
    }
    if (region.backing.empty()) {
        std::fill_n(storage_.begin() + *base, region.length, 0);
    } else {
        std::copy(region.backing.begin(), region.backing.end(), storage_.begin() + *base);
    }
    residentOrder_.push_back({pid, address->region});
    region.base = base;
    return true;
}

std::optional<int> MemoryManager::translate(int pid, int offset, int segment) const {
    return inspect(pid, offset, segment).physical;
}

std::optional<int> MemoryManager::read(int pid, int offset, int segment) const {
    const auto physical = translate(pid, offset, segment);
    if (!physical) {
        return std::nullopt;
    }
    return storage_[*physical];
}

bool MemoryManager::write(int pid, int offset, int value, int segment) {
    const auto physical = translate(pid, offset, segment);
    if (!physical) {
        return false;
    }
    storage_[*physical] = value;
    if (demand()) {
        const int region = paged() ? offset / config_.pageSize : segment;
        allocations_.at(pid)[region].dirty = true;
    }
    return true;
}

std::span<const MemoryManager::Partition> MemoryManager::partitions() const {
    return partitions_;
}

bool MemoryManager::paged() const {
    return config_.layout == Layout::Paged || config_.layout == Layout::DemandPaged;
}

bool MemoryManager::segmented() const {
    return config_.layout == Layout::Segmented || config_.layout == Layout::DemandSegmented;
}

bool MemoryManager::demand() const {
    return config_.layout == Layout::DemandPaged || config_.layout == Layout::DemandSegmented;
}

bool MemoryManager::allocateRegions(int pid, std::vector<Region> regions) {
    if (pid <= 0 || regions.empty() || allocations_.contains(pid)) {
        return false;
    }
    if (demand()) {
        allocations_.emplace(pid, std::move(regions));
        return true;
    }

    // 页或段全部安置成功后才提交分区表。
    auto trial = partitions_;
    for (auto& region : regions) {
        region.base = reserve(trial, pid, physicalLength(region));
        if (!region.base) {
            return false;
        }
    }
    const auto entry = allocations_.emplace(pid, std::move(regions)).first;
    partitions_.swap(trial);
    for (const auto& region : entry->second) {
        std::fill_n(storage_.begin() + *region.base, region.length, 0);
    }
    return true;
}

int MemoryManager::physicalLength(const Region& region) const {
    return paged() ? config_.pageSize : region.length;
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

std::optional<MemoryManager::LogicalAddress>
MemoryManager::locate(const std::vector<Region>& regions, int offset, int segment) const {
    if (offset < 0 || segment < 0 || (!segmented() && segment != 0)) {
        return std::nullopt;
    }
    int region = segment;
    if (paged()) {
        region = offset / config_.pageSize;
        offset %= config_.pageSize;
    }
    if (static_cast<std::size_t>(region) >= regions.size() || offset >= regions[region].length) {
        return std::nullopt;
    }
    return LogicalAddress{region, offset};
}

void MemoryManager::evictOldest() {
    const auto oldest = residentOrder_.front();
    auto& region = allocations_.at(oldest.pid)[oldest.region];
    if (region.dirty) {
        const auto begin = storage_.begin() + *region.base;
        region.backing.assign(begin, begin + region.length);
        region.dirty = false;
    }
    freeRegion(*region.base);
    region.base.reset();
    residentOrder_.pop_front();
}
