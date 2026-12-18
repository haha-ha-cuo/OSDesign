#ifndef OSDESIGN_MEMORY_MANAGER_H
#define OSDESIGN_MEMORY_MANAGER_H

#include <deque>
#include <map>
#include <optional>
#include <span>
#include <vector>

class MemoryManager {
public:
    enum class Layout { Partitioned, Paged, DemandPaged };
    enum class Placement { FirstFit };
    enum class AccessStatus { Resident, PageFault, Invalid };

    struct Config {
        int units;
        Layout layout = Layout::DemandPaged;
        Placement placement = Placement::FirstFit;
        int pageSize = 1;
        int swapUnits = 0;
    };

    struct Partition {
        int start;
        int units;
        int pid; // 0 表示空闲
    };

    struct AddressResult {
        AccessStatus status;
        std::optional<int> physical;
    };

    struct ResidentPage {
        int pid;
        int page;
    };

    struct Stats {
        int faults = 0; // 成功处理的缺页次数
        int evictions = 0; // 换出的页数
        int writeBacks = 0; // 脏页写回次数
        std::optional<ResidentPage> lastEvicted; // 最近一次置换的进程与逻辑页号
    };

    // 每个模拟单元存放一个 int。分页容量必须是页大小的整数倍，swapUnits 仅用于整进程交换。
    explicit MemoryManager(Config config);
    Layout layout() const { return config_.layout; }

    // 动态分区按首次适应分配连续空间，常规分页分配全部页帧，请求分页只建立页表。
    bool allocate(int pid, int units);
    bool release(int pid);
    bool swapOut(int pid);
    bool swapIn(int pid);

    // offset 从 0 开始。缺页时由调用方执行 handleFault 后重试读写。
    AddressResult inspect(int pid, int offset) const;
    bool handleFault(int pid, int offset);
    // 同一内存实例累计统计，查询地址和释放进程不计入置换。
    Stats stats() const;
    std::optional<int> translate(int pid, int offset) const;
    std::optional<int> read(int pid, int offset) const;
    bool write(int pid, int offset, int value);

    // 按物理起址排序，物理布局变化后旧视图失效。
    std::span<const Partition> partitions() const;

private:
    // 动态分区每个进程只有一条记录，分页时每个逻辑页一条，末页可能未满。
    struct Region {
        int length; // 可访问的逻辑长度
        std::optional<int> base{}; // 未驻留时为空
        std::vector<int> backing{};
        bool dirty = false;
    };

    std::optional<int> reserve(std::vector<Partition>& partitions, int pid, int units) const;
    void freeRegion(int base);
    void evictOldest();

    Config config_;
    std::vector<int> storage_;
    std::vector<Partition> partitions_;
    std::map<int, std::vector<Region>> allocations_;
    std::deque<ResidentPage> residentOrder_;
    Stats stats_;
    int swapUsed_ = 0;
};

#endif
