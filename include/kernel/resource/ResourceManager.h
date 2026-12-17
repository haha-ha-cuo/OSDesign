#ifndef OSDESIGN_RESOURCE_MANAGER_H
#define OSDESIGN_RESOURCE_MANAGER_H

#include <deque>
#include <map>
#include <optional>
#include <span>
#include <vector>

class ResourceManager {
public:
    enum class Policy { Ordered, Banker, Detection };
    enum class RequestResult { Granted, Waiting, Rejected };
    using Quantities = std::vector<int>;

    struct ProcessResources {
        Quantities maximum; // 最大需求
        Quantities allocation; // 已分配
        Quantities pending; // 正在等待的请求，空表示没有请求

        Quantities need() const;
    };

    struct Recovery {
        int victim;
        std::vector<int> granted; // 资源释放后按等待顺序获批的 PID。
    };

    struct SafetyStep {
        int pid;
        Quantities work;
        Quantities need;
        Quantities allocation;
        bool finished;
    };
    using SafetyTrace = std::vector<SafetyStep>;

    // 初始化
    // 资源编号由 total 中的顺序决定，每种资源必须有正数份。
    ResourceManager(Quantities total, Policy policy);
    bool registerProcess(int pid, Quantities maximum);
    // 合法但暂时不能分配的请求会入队。可选的 trace 记录本次试分配的安全性检查。

    // 资源管理
    RequestResult request(int pid, std::span<const int> amounts, SafetyTrace* trace = nullptr);
    // 空值表示无效操作；成功时返回此次释放后获批的等待者。
    std::optional<std::vector<int>> release(int pid, std::span<const int> amounts);
    // 撤销等待线程的请求，保留进程已经持有的资源。
    void cancelRequest(int pid);
    std::optional<std::vector<int>> removeProcess(int pid);

    // 状态查询
    // 视图在本管理器的生命周期内有效，内容随分配和释放更新。
    std::span<const int> available() const;
    const std::map<int, ProcessResources>& table() const;
    // 只比较资源数量，银行家算法还需检查试分配后的安全性。
    bool hasAvailable(std::span<const int> amounts) const;
    // 找不到能让所有进程顺利结束的顺序时，返回空值。
    std::optional<std::vector<int>> safeSequence() const;

    // 死锁检测与解除
    std::vector<int> detectDeadlock() const;
    // 检测模式中回收一个死锁进程的资源记录，受害 PID 取检测结果中的最大值。
    std::optional<Recovery> recoverOne();

private:
    Quantities total_;
    Policy policy_;
    Quantities available_;
    std::map<int, ProcessResources> processes_;
    std::deque<int> waiting_;

    bool validAmounts(std::span<const int> amounts) const;
    bool canGrant(int pid, std::span<const int> amounts, SafetyTrace* trace = nullptr) const;
    void grant(ProcessResources& process, std::span<const int> amounts);
    std::vector<int> retryWaiters();
    std::optional<std::vector<int>> safeAfter(int trialPid, std::span<const int> trial,
                                              SafetyTrace* trace = nullptr) const;
};

#endif
