#ifndef OSDESIGN_FILE_SYSTEM_H
#define OSDESIGN_FILE_SYSTEM_H
#include "kernel/process/FCB.h"
#include "kernel/process/PCB.h"
#include <array>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>
/** 内存模拟文件系统：目录、inode、打开表、三种分配方式与磁盘调度。 */
class FileSystem {
public:
    static constexpr int BLOCK_SIZE = 1024;
    static constexpr int BLOCK_COUNT = 64;
    static constexpr int INODE_COUNT = 32;
    static constexpr int MAX_NAME_LENGTH = 14;
    static constexpr int ROOT_INO = 1;
    static constexpr int INVALID = -1;
    static constexpr int DATA_FIRST = 7;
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
        unsigned ownerMode = 7;
        unsigned otherMode = 5;
        int size = 0;
        int linkCount = 0;
        int openCount = 0;
        bool unlinked = false;
        AllocMethod method = AllocMethod::Indexed;
        int start = INVALID;
        int blockCount = 0;
        int indexBlock = INVALID;
        int recordLength = 0;
        int parent = ROOT_INO;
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
    Status read(FCB* handle, int pid, std::size_t count, std::string& out);
    Status write(FCB* handle, int pid, std::string_view data);
    Status seek(FCB* handle, int pid, std::size_t offset);
    // 清空可写句柄对应的文件并回收数据块，同时重置同 inode 的所有句柄偏移。
    Status truncate(FCB* handle, int pid);
    Status link(const std::string& oldPath, const std::string& newPath, int pid);
    Status chmod(const std::string& path, int pid, unsigned ownerMode, unsigned otherMode);
    Status stat(const std::string& path, int pid, Stat& out);
    Status statInode(int ino, Stat& out) const;
    int freeBlocks() const;

private:
    Inode* inode(int ino);
    const Inode* inode(int ino) const;
    Status resolveInode(const std::string& path, int pid, int& ino);
    Status resolveParent(const std::string& path, int pid, int& parent, std::string& leaf);
    bool canAccess(const Inode& value, int pid, Access access) const;
    bool validName(const std::string& name) const;
    int dirFind(int dirIno, std::string_view name) const;
    Status dirAdd(int dirIno, const std::string& name, int childIno);
    Status dirRemove(int dirIno, std::string_view name);
    Status allocInode(NodeType type, int pid, AllocMethod method, int recordLength, int& ino);
    void releaseInode(int ino);
    Status ensureBlocks(Inode& value, int needed);
    void freeInodeBlocks(int ino);
    int allocOne();
    int allocRun(int count);
    Status readAt(const Inode& value, std::size_t offset, std::size_t count,
                  std::string& out) const;
    Status writeAt(Inode& value, std::size_t offset, std::string_view data);
    std::size_t handleIndex(FCB* handle, int pid) const;
    void releaseHandle(std::size_t index);
    std::array<Inode, INODE_COUNT> inodes_{};
    std::array<std::string, INODE_COUNT> data_{};
    std::array<std::map<std::string, int>, INODE_COUNT> dirs_{};
    std::array<std::vector<int>, INODE_COUNT> blocksOf_{};
    std::bitset<INODE_COUNT> inodeUsed_;
    std::bitset<BLOCK_COUNT> blockUsed_;
    std::vector<FCB*> openFiles_;
    std::unordered_map<int, int> cwdIno_;
};
#endif
