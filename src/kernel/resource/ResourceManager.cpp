#include "kernel/resource/ResourceManager.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace {
bool fits(std::span<const int> amounts, std::span<const int> available) {
    return std::ranges::equal(amounts, available,
                              [](int amount, int limit) { return amount <= limit; });
}

bool hasUnits(std::span<const int> amounts) {
    return std::ranges::any_of(amounts, [](int amount) { return amount > 0; });
}
} // namespace

ResourceManager::ResourceManager(Quantities total, Policy policy)
    : policy_(policy), total_(std::move(total)), available_(total_) {
    if (total_.empty() || std::ranges::any_of(total_, [](int amount) { return amount <= 0; })) {
        throw std::invalid_argument("资源类型及总量无效");
    }
}

bool ResourceManager::registerProcess(int pid, Quantities maximum) {
    if (pid <= 0 || !validAmounts(maximum) || !fits(maximum, total_) || processes_.contains(pid)) {
        return false;
    }
    processes_.emplace(pid, ProcessResources{std::move(maximum), Quantities(total_.size()), {}});
    return true;
}

bool ResourceManager::validAmounts(std::span<const int> amounts) const {
    return amounts.size() == total_.size() &&
           std::ranges::none_of(amounts, [](int amount) { return amount < 0; });
}

ResourceManager::RequestResult ResourceManager::request(int pid, std::span<const int> amounts) {
    const auto entry = processes_.find(pid);
    if (entry == processes_.end() || entry->second.pending || !validAmounts(amounts) ||
        !hasUnits(amounts)) {
        return RequestResult::Rejected;
    }
    auto& process = entry->second;
    int highestHeld = -1;
    for (std::size_t i = 0; i < amounts.size(); ++i) {
        if (amounts[i] > process.maximum[i] - process.held[i]) {
            return RequestResult::Rejected;
        }
        if (process.held[i] != 0) {
            highestHeld = static_cast<int>(i);
        }
    }
    if (policy_ == Policy::Ordered &&
        hasUnits(amounts.first(static_cast<std::size_t>(highestHeld + 1)))) {
        return RequestResult::Rejected;
    }
    if (canGrant(pid, amounts)) {
        grant(process, amounts);
        return RequestResult::Granted;
    }
    Quantities pending(amounts.begin(), amounts.end());
    waiting_.push_back(pid);
    process.pending.emplace(std::move(pending));
    return RequestResult::Waiting;
}

bool ResourceManager::canGrant(int pid, std::span<const int> amounts) const {
    return fits(amounts, available_) &&
           (policy_ != Policy::Banker || safeAfter(pid, amounts).has_value());
}

void ResourceManager::grant(ProcessResources& process, std::span<const int> amounts) {
    for (std::size_t i = 0; i < amounts.size(); ++i) {
        const int amount = amounts[i];
        available_[i] -= amount;
        process.held[i] += amount;
    }
}

std::optional<std::vector<int>> ResourceManager::release(int pid, std::span<const int> amounts) {
    const auto entry = processes_.find(pid);
    if (entry == processes_.end() || !validAmounts(amounts) || !hasUnits(amounts) ||
        !fits(amounts, entry->second.held)) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < amounts.size(); ++i) {
        entry->second.held[i] -= amounts[i];
        available_[i] += amounts[i];
    }
    return retryWaiters();
}

std::optional<std::vector<int>> ResourceManager::removeProcess(int pid) {
    const auto entry = processes_.find(pid);
    if (entry == processes_.end()) {
        return std::nullopt;
    }
    std::erase(waiting_, pid);
    for (std::size_t i = 0; i < total_.size(); ++i) {
        available_[i] += entry->second.held[i];
    }
    processes_.erase(entry);
    return retryWaiters();
}

std::vector<int> ResourceManager::retryWaiters() {
    std::vector<int> granted;
    granted.reserve(waiting_.size());
    for (auto waiter = waiting_.begin(); waiter != waiting_.end();) {
        auto& process = processes_.at(*waiter);
        if (!canGrant(*waiter, *process.pending)) {
            ++waiter;
            continue;
        }
        grant(process, *process.pending);
        process.pending.reset();
        granted.push_back(*waiter);
        waiter = waiting_.erase(waiter);
    }
    return granted;
}

std::optional<std::vector<int>> ResourceManager::safeSequence() const {
    return safeAfter(0, {});
}

std::optional<std::vector<int>> ResourceManager::safeAfter(int trialPid,
                                                           std::span<const int> amounts) const {
    // 试分配只影响 Work 和试分配进程的虚拟 Allocation。
    auto work = available_;
    for (std::size_t i = 0; i < amounts.size(); ++i) {
        work[i] -= amounts[i];
    }
    std::vector<int> sequence;
    for (;;) {
        const auto before = sequence.size();
        for (const auto& [pid, process] : processes_) {
            if (std::ranges::find(sequence, pid) != sequence.end()) {
                continue;
            }
            auto held = process.held;
            auto need = process.maximum;
            for (std::size_t i = 0; i < work.size(); ++i) {
                if (pid == trialPid) {
                    held[i] += amounts[i];
                }
                need[i] -= held[i];
            }
            if (fits(need, work)) {
                sequence.push_back(pid);
                for (std::size_t i = 0; i < work.size(); ++i) {
                    work[i] += held[i];
                }
            }
        }
        if (sequence.size() == processes_.size()) {
            return sequence;
        }
        if (sequence.size() == before) {
            return std::nullopt;
        }
    }
}

std::vector<int> ResourceManager::detectDeadlock() const {
    auto work = available_;
    std::vector<int> remaining;
    for (const auto& [pid, process] : processes_) {
        // 不持有资源的进程可能在等待，但它不能阻碍其他进程完成。
        if (hasUnits(process.held)) {
            remaining.push_back(pid);
        }
    }
    for (;;) {
        const auto removed = std::erase_if(remaining, [&](int pid) {
            const auto& process = processes_.at(pid);
            if (process.pending && !fits(*process.pending, work)) {
                return false;
            }
            for (std::size_t i = 0; i < work.size(); ++i) {
                work[i] += process.held[i];
            }
            return true;
        });
        if (removed == 0) {
            return remaining;
        }
    }
}

std::optional<ResourceManager::Recovery> ResourceManager::recoverOne() {
    if (policy_ != Policy::Detection) {
        return std::nullopt;
    }
    const auto deadlocked = detectDeadlock();
    if (deadlocked.empty()) {
        return std::nullopt;
    }
    const int victim = deadlocked.back();
    return Recovery{victim, removeProcess(victim).value()};
}
