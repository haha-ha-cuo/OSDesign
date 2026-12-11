#ifndef OSDESIGN_MEMORY_MANAGER_H
#define OSDESIGN_MEMORY_MANAGER_H

#include <deque>
#include <map>
#include <optional>
#include <span>
#include <vector>

class MemoryManager {
public:
    enum class Layout { Partitioned, Paged, Segmented, DemandPaged, DemandSegmented };
    enum class Placement { FirstFit, BestFit };
    enum class AccessStatus { Resident, PageFault, SegmentFault, Invalid };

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

    struct AddressResult {
        AccessStatus status;
        std::optional<int> physical;
    };

    // 采用模拟内存单元；分页容量必须是页大小的整数倍，swapUnits 仅用于整进程交换。
    explicit MemoryManager(Config config);

    // 分页使用连续逻辑地址，分段须提供各段长度。请求式分配仅建立逻辑映射。
    bool allocate(int pid, int units);
    bool allocateSegments(int pid, std::span<const int> units);
    bool release(int pid);
    bool swapOut(int pid);
    bool swapIn(int pid);

    // segment 从 0 开始。查询不调入数据，缺页或缺段时可调入后重试原读写。
    AddressResult inspect(int pid, int offset, int segment = 0) const;
    bool handleFault(int pid, int offset, int segment = 0);
    std::optional<int> translate(int pid, int offset, int segment = 0) const;
    std::optional<int> read(int pid, int offset, int segment = 0) const;
    bool write(int pid, int offset, int value, int segment = 0);

    // 按物理起址排序，物理布局变化后旧视图失效。
    std::span<const Partition> partitions() const;

private:
    struct Region {
        int length;
        std::optional<int> base{};
        std::vector<int> backing{};
        bool dirty = false;
    };

    struct LogicalAddress {
        int region;
        int offset;
    };

    struct ResidentRegion {
        int pid;
        int region;
    };

    bool paged() const;
    bool segmented() const;
    bool demand() const;
    bool allocateRegions(int pid, std::vector<Region> regions);
    int physicalLength(const Region& region) const;
    std::optional<int> reserve(std::vector<Partition>& partitions, int pid, int units) const;
    void freeRegion(int base);
    std::optional<LogicalAddress> locate(const std::vector<Region>& regions, int offset,
                                         int segment) const;
    void evictOldest();

    Config config_;
    std::vector<int> storage_;
    std::vector<Partition> partitions_;
    std::map<int, std::vector<Region>> allocations_;
    std::deque<ResidentRegion> residentOrder_;
    int swapUsed_ = 0;
};

#endif
