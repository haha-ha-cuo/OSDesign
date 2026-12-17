#include "kernel/resource/ResourceManager.h"

#include <stdexcept>
#include <utility>

namespace {

bool fits(std::span<const int> amounts, std::span<const int> limit) {
    if (amounts.size() != limit.size()) {
        return false;
    }
    for (std::size_t i = 0; i < amounts.size(); ++i) {
        if (amounts[i] > limit[i]) {
            return false;
        }
    }
    return true;
}

bool hasUnits(std::span<const int> amounts) {
    for (int amount : amounts) {
        if (amount > 0) {
            return true;
        }
    }
    return false;
}

} // namespace

ResourceManager::Quantities ResourceManager::ProcessResources::need() const {
    Quantities remaining = maximum;
    for (std::size_t i = 0; i < remaining.size(); ++i) {
        remaining[i] -= allocation[i];
    }
    return remaining;
}

ResourceManager::ResourceManager(Quantities total, Policy policy)
    : total_(std::move(total)), policy_(policy), available_(total_) {
    if (total_.empty()) {
        throw std::invalid_argument("资源总量必须为正");
    }
    for (int amount : total_) {
        if (amount <= 0) {
            throw std::invalid_argument("资源数量必须为正");
        }
    }
}

bool ResourceManager::registerProcess(int pid, Quantities maximum) {
    if (pid <= 0 || !validAmounts(maximum) || !fits(maximum, total_)) {
        return false;
    }
    ProcessResources process;
    process.maximum = std::move(maximum);
    process.allocation.resize(total_.size());
    return processes_.try_emplace(pid, std::move(process)).second;
}

ResourceManager::RequestResult ResourceManager::request(int pid, std::span<const int> amounts,
                                                        SafetyTrace* trace) {
    if (trace) trace->clear();
    const auto entry = processes_.find(pid);
    if (entry == processes_.end() || !validAmounts(amounts) || !hasUnits(amounts) ||
        !entry->second.pending.empty()) {
        return RequestResult::Rejected;
    }

    auto& process = entry->second;
    if (!fits(amounts, process.need())) {
        return RequestResult::Rejected;
    }
    // 死锁预防：只能往更大的资源编号申请，避免形成循环等待。
    if (policy_ == Policy::Ordered) {
        std::size_t firstAllowed = 0;
        for (std::size_t i = 0; i < amounts.size(); ++i) {
            if (process.allocation[i] > 0) {
                firstAllowed = i + 1;
            }
        }
        for (std::size_t i = 0; i < firstAllowed; ++i) {
            if (amounts[i] > 0) {
                return RequestResult::Rejected;
            }
        }
    }
    // 死锁避免：银行家算法先试分配，能找到安全序列才批准。
    if (!canGrant(pid, amounts, trace)) {
        Quantities pending(amounts.begin(), amounts.end());
        waiting_.push_back(pid);
        process.pending = std::move(pending);
        return RequestResult::Waiting;
    }
    grant(process, amounts);
    return RequestResult::Granted;
}

std::optional<std::vector<int>> ResourceManager::release(int pid, std::span<const int> amounts) {
    const auto entry = processes_.find(pid);
    if (entry == processes_.end() || !validAmounts(amounts) || !hasUnits(amounts) ||
        !fits(amounts, entry->second.allocation)) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < amounts.size(); ++i) {
        const int amount = amounts[i];
        entry->second.allocation[i] -= amount;
        available_[i] += amount;
    }
    return retryWaiters();
}

void ResourceManager::cancelRequest(int pid) {
    if (std::erase(waiting_, pid)) processes_.at(pid).pending.clear();
}

std::optional<std::vector<int>> ResourceManager::removeProcess(int pid) {
    const auto entry = processes_.find(pid);
    if (entry == processes_.end()) {
        return std::nullopt;
    }
    for (std::size_t i = 0; i < available_.size(); ++i) {
        available_[i] += entry->second.allocation[i];
    }
    std::erase(waiting_, pid);
    processes_.erase(entry);
    return retryWaiters();
}

std::span<const int> ResourceManager::available() const {
    return available_;
}

const std::map<int, ResourceManager::ProcessResources>& ResourceManager::table() const {
    return processes_;
}

bool ResourceManager::hasAvailable(std::span<const int> amounts) const {
    return fits(amounts, available_);
}

std::optional<std::vector<int>> ResourceManager::safeSequence() const {
    return safeAfter(0, {});
}

std::vector<int> ResourceManager::detectDeadlock() const {
    // 只看进程正在等的资源。能继续的进程视为会归还手里的资源。
    Quantities work = available_;
    std::vector<int> remaining;
    for (const auto& [pid, process] : processes_) {
        if (hasUnits(process.allocation)) {
            remaining.push_back(pid);
        }
    }
    for (;;) {
        const auto before = remaining.size();
        for (auto next = remaining.begin(); next != remaining.end();) {
            const auto& process = processes_.at(*next);
            if (!process.pending.empty() && !fits(process.pending, work)) {
                ++next;
                continue;
            }
            for (std::size_t i = 0; i < work.size(); ++i) {
                work[i] += process.allocation[i];
            }
            next = remaining.erase(next);
        }
        if (remaining.size() == before) {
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
    // 死锁解除：移除 PID 最大的死锁进程，回收资源后重试等待队列。
    const int victim = deadlocked.back();
    return Recovery{victim, removeProcess(victim).value()};
}

bool ResourceManager::validAmounts(std::span<const int> amounts) const {
    if (amounts.size() != total_.size()) {
        return false;
    }
    for (int amount : amounts) {
        if (amount < 0) {
            return false;
        }
    }
    return true;
}

bool ResourceManager::canGrant(int pid, std::span<const int> amounts, SafetyTrace* trace) const {
    if (!hasAvailable(amounts)) {
        return false;
    }
    // 死锁避免：银行家算法先试分配，能找到安全序列才批准。
    if (policy_ == Policy::Banker) {
        return safeAfter(pid, amounts, trace).has_value();
    }
    return true;
}

void ResourceManager::grant(ProcessResources& process, std::span<const int> amounts) {
    for (std::size_t i = 0; i < amounts.size(); ++i) {
        const int amount = amounts[i];
        available_[i] -= amount;
        process.allocation[i] += amount;
    }
}

std::vector<int> ResourceManager::retryWaiters() {
    std::vector<int> granted;
    granted.reserve(waiting_.size());
    // 按入队顺序重试，前面的请求暂时批不了也不耽误后面的。
    for (auto waiter = waiting_.begin(); waiter != waiting_.end();) {
        auto& process = processes_.at(*waiter);
        if (!canGrant(*waiter, process.pending)) {
            ++waiter;
            continue;
        }
        grant(process, process.pending);
        process.pending.clear();
        granted.push_back(*waiter);
        waiter = waiting_.erase(waiter);
    }
    return granted;
}

std::optional<std::vector<int>> ResourceManager::safeAfter(int trialPid, std::span<const int> trial,
                                                           SafetyTrace* trace) const {
    // 试分配只改副本，只有找到安全序列后才提交本次申请。
    Quantities work = available_;
    auto remaining = processes_;
    if (!trial.empty()) {
        auto& allocation = remaining.at(trialPid).allocation;
        for (std::size_t i = 0; i < trial.size(); ++i) {
            work[i] -= trial[i];
            allocation[i] += trial[i];
        }
    }

    std::vector<int> sequence;
    while (!remaining.empty()) {
        const auto before = remaining.size();
        for (auto next = remaining.begin(); next != remaining.end();) {
            const auto& [pid, process] = *next;
            const auto need = process.need();
            if (!fits(need, work)) {
                ++next;
                continue;
            }
            // 假设该进程顺利结束，归还它已占用的资源。
            if (trace) trace->push_back({pid, work, need, process.allocation, true});
            for (std::size_t i = 0; i < work.size(); ++i) {
                work[i] += process.allocation[i];
            }
            sequence.push_back(pid);
            next = remaining.erase(next);
        }
        // 一轮下来没有任何进程能结束，就找不到完整的安全序列。
        if (remaining.size() == before) {
            if (trace) {
                for (const auto& [pid, process] : remaining)
                    trace->push_back({pid, work, process.need(), process.allocation, false});
            }
            return std::nullopt;
        }
    }
    return sequence;
}
