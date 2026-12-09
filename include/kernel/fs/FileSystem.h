#ifndef OSDESIGN_FILE_SYSTEM_H
#define OSDESIGN_FILE_SYSTEM_H

#include "kernel/process/FCB.h"
#include "kernel/process/PCB.h"

#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

/**
 * 内存模拟的磁盘文件系统，覆盖教材第 8 章的文件/目录/打开表与第 9 章的
 * 连续、链接、索引三种物理组织和位图/空闲区管理。
 *
 * 生命周期：FileSystem 拥有所有 inode、数据块、打开文件句柄和当前目录。
 * 返回 Status 而不抛异常；pid 0 表示系统控制台，拥有全部权限。
 */
class FileSystem {
public:
    static constexpr int BLOCK_SIZE = 1024;
    static constexpr int BLOCK_COUNT = 64;
    static constexpr int INODE_COUNT = 32;
    static constexpr int MAX_NAME_LENGTH = 14;
    static constexpr int ROOT_INO = 1;
    static constexpr int INVALID = -1;
    static constexpr int DATA_FIRST = 7;
    static constexpr int DIR_ENTRY_SIZE = 16;
    static constexpr int CACHE_CAPACITY = 8;

    using NodeType = FileType;
    using AllocMethod = FileAllocation;
    enum class Access { Read, Write, Execute };
    enum class DiskAlgorithm { FCFS, SSTF, SCAN };

    enum class Status {
        Ok,
        NotFound,
        Exists,
        NotDirectory,
        IsDirectory,
        NotEmpty,
        NoSpace,
        NotEnoughContiguous,
        NameTooLong,
        InvalidName,
        PermissionDenied,
        TooManyOpen,
        NotOpen,
        BadHandle,
        IsOpen,
        NotRecordFile,
        RecordSizeMismatch,
        IndexFull,
        LinkLoop
    };

    struct Inode {
        NodeType type = NodeType::Free;
        int ownerPid = 0;
        unsigned ownerMode = 7; // rwx 三位
        unsigned otherMode = 5; // r-x
        int size = 0;
        int linkCount = 0;
        int openCount = 0;
        bool unlinked = false;
        AllocMethod method = AllocMethod::Indexed;
        int start = INVALID; // 连续起始块 / 链接首块
        int blockCount = 0; // 连续块数
        int last = INVALID; // 链接末块
        int indexBlock = INVALID; // 单级索引块
        int recordLength = 0; // 0 表示流式文件
        std::int64_t ctime = 0;
        std::int64_t mtime = 0;
    };

    struct DirEntry {
        std::string name;
        int ino = 0;
    };

    struct Stat {
        int ino = 0;
        NodeType type = NodeType::Free;
        AllocMethod method = AllocMethod::Indexed;
        int size = 0;
        int linkCount = 0;
        int openCount = 0;
        int ownerPid = 0;
        unsigned ownerMode = 0;
        unsigned otherMode = 0;
        int start = INVALID;
        int blockCount = 0;
        int indexBlock = INVALID;
        int recordLength = 0;
        std::int64_t ctime = 0;
        std::int64_t mtime = 0;
    };

    struct Extent {
        int start = INVALID;
        int count = 0;
    };

    struct CacheStats {
        int hits = 0;
        int misses = 0;
        int evictions = 0;
        int dirtyWrites = 0;
    };

    struct DiskStats {
        long long seekDistance = 0;
        int requests = 0;
    };

    struct DiskPlan {
        std::vector<int> order;
        long long distance = 0;
    };

    static DiskPlan schedule(const std::vector<int>& requests, int head, DiskAlgorithm algorithm);

    FileSystem();

    void format();

    Status mkdir(const std::string& path, int pid);
    Status rmdir(const std::string& path, int pid);
    Status list(const std::string& path, int pid, std::vector<DirEntry>& out);
    Status chdir(const std::string& path, int pid);
    Status getcwd(int pid, std::string& out);

    Status create(const std::string& path, int pid, AllocMethod method, int recordLength = 0);
    Status unlink(const std::string& path, int pid);
    Status open(const std::string& path, PCB* owner, bool read, bool write, FCB*& handle);
    Status close(FCB* handle, PCB* owner);
    Status closeAll(int pid);
    Status read(FCB* handle, int pid, std::size_t count, std::string& out);
    Status write(FCB* handle, int pid, std::string_view data);
    Status seek(FCB* handle, int pid, std::size_t offset);
    Status readRecord(FCB* handle, int pid, int index, std::string& out);
    Status writeRecord(FCB* handle, int pid, int index, std::string_view data);
    Status link(const std::string& oldPath, const std::string& newPath, int pid);
    Status chmod(const std::string& path, int pid, unsigned ownerMode, unsigned otherMode);
    Status stat(const std::string& path, int pid, Stat& out);
    Status statInode(int ino, Stat& out) const;
    Status resolve(const std::string& path, int pid, int& ino);

    AllocMethod defaultAlloc() const { return defaultAlloc_; }
    void setDefaultAlloc(AllocMethod method) { defaultAlloc_ = method; }

    int usedBlocks() const;
    int freeBlocks() const;
    int usedInodes() const;
    std::vector<Extent> freeExtents() const;
    int freeRuns() const;
    int largestFreeRun() const;
    const std::vector<FCB*>& openFiles() const { return openFiles_; }
    const CacheStats& cacheStats() const { return cacheStats_; }
    void sync();

    static const char* statusText(Status status);
    static const char* methodText(AllocMethod method);
    static unsigned parseMode(const std::string& text);

    int runSelfTest();
    int runConsole();

private:
    struct CacheEntry {
        int block = INVALID;
        bool dirty = false;
        unsigned stamp = 0;
    };

    Inode* inode(int ino);
    const Inode* inode(int ino) const;

    Status allocInode(NodeType type, int ownerPid, AllocMethod method, int recordLength, int& ino);
    void releaseInode(int ino);
    int allocBlock();
    int allocRun(int count);
    void freeBlock(int block);
    void freeInodeBlocks(Inode& inode);
    int blockAt(const Inode& inode, int logical);
    int ensureBlock(Inode& inode, int logical);
    Status ensureBlocks(Inode& inode, int count);

    bool readBlock(int block, std::array<char, BLOCK_SIZE>& out);
    bool writeBlock(int block, const std::array<char, BLOCK_SIZE>& data);
    void invalidateCache(int block);

    Status resolveInode(const std::string& path, int pid, int& ino);
    Status resolveParent(const std::string& path, int pid, int& parentIno, std::string& leaf);
    bool canAccess(const Inode& inode, int pid, Access access) const;
    bool validName(const std::string& name) const;

    int dirFind(int dirIno, std::string_view name);
    Status dirAdd(int dirIno, const std::string& name, int childIno);
    Status dirRemove(int dirIno, std::string_view name);
    Status dirInit(int dirIno, int parentIno);
    Status dirEmpty(int dirIno, bool& empty);
    Status dirEntries(int dirIno, std::vector<std::pair<int, DirEntry>>& out);
    Status readAt(const Inode& inode, std::size_t offset, std::size_t count, std::string& out);
    Status writeAt(Inode& inode, std::size_t offset, std::string_view data);
    Status truncate(Inode& inode);

    std::size_t handleIndex(FCB* handle, int pid) const;
    void releaseHandle(std::size_t index);

    struct SuperBlock;
    SuperBlock superBlock() const;
    void rebuildSuperBlock();

    struct SuperBlock {
        std::uint32_t magic = 0x4F534446;
        int blockSize = BLOCK_SIZE;
        int blockCount = BLOCK_COUNT;
        int inodeCount = INODE_COUNT;
        int freeBlocks = 0;
        int freeInodes = 0;
        int rootIno = ROOT_INO;
    };

    std::array<Inode, INODE_COUNT> inodes_{};
    std::array<std::array<char, BLOCK_SIZE>, BLOCK_COUNT> blocks_{};
    std::array<int, BLOCK_COUNT> fat_{};
    std::bitset<BLOCK_COUNT> blockUsed_{};
    std::bitset<INODE_COUNT> inodeUsed_{};

    std::array<CacheEntry, CACHE_CAPACITY> cache_{};
    std::array<std::array<char, BLOCK_SIZE>, CACHE_CAPACITY> cacheData_{};
    unsigned cacheStamp_ = 0;
    CacheStats cacheStats_{};

    std::vector<FCB*> openFiles_;
    std::unordered_map<int, int> cwdIno_;
    AllocMethod defaultAlloc_ = AllocMethod::Indexed;
    std::int64_t clock_ = 0;
};

int runFileSystemFromEnvironment();

#endif
