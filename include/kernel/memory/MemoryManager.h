#ifndef OSDESIGN_MEMORY_MANAGER_H
#define OSDESIGN_MEMORY_MANAGER_H

#include <map>
#include <optional>
#include <span>
#include <vector>

class MemoryManager {
public:
    enum class Layout { Partitioned, Paged, Segmented };
    enum class Placement { FirstFit, BestFit };

    struct Config {
        int units;
        Layout layout = Layout::Partitioned;
        Placement placement = Placement::FirstFit;
        int pageSize = 1;
        int swapUnits = 0;
    };

    struct Partition {
        int start;
        int units;
        int pid; // 0 表示空闲
    };

    // 分页模式要求容量是页大小的整数倍；交换区仅用于动态分区模式。
    explicit MemoryManager(Config config);

    // 动态分区和分页使用连续逻辑地址；分段模式须单独提供各段长度。
    bool allocate(int pid, int units);
    bool allocateSegments(int pid, std::span<const int> units);
    bool release(int pid);
    bool swapOut(int pid);
    bool swapIn(int pid);

    // 分段模式的 segment 从 0 开始。未分配、已换出或越界时均返回空值。
    std::optional<int> translate(int pid, int offset, int segment = 0) const;
    std::optional<int> read(int pid, int offset, int segment = 0) const;
    bool write(int pid, int offset, int value, int segment = 0);

    // 按物理起址排序；下次成功分配、释放或交换后旧视图失效。
    std::span<const Partition> partitions() const { return partitions_; }

private:
    struct Region {
        int base;
        int logicalUnits;
    };

    struct Allocation {
        std::vector<Region> regions;
        std::optional<std::vector<int>> swap;
    };

    bool allocateRegions(int pid, std::span<const int> sizes);
    std::optional<int> reserve(std::vector<Partition>& partitions, int pid, int units) const;
    void freePhysical(int pid);

    Config config_;
    std::vector<int> storage_;
    std::vector<Partition> partitions_;
    std::map<int, Allocation> allocations_;
    int swapUsed_ = 0;
};

#endif
