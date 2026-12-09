#include "kernel/fs/FileSystem.h"
#include <algorithm>
#include <cstdlib>
namespace {
std::vector<std::string> splitPath(const std::string& path) {
    std::vector<std::string> parts;
    std::string current;
    for (const char ch : path) {
        if (ch == '/') {
            if (!current.empty()) parts.push_back(current), current.clear();
        } else {
            current.push_back(ch);
        }
    }
    if (!current.empty()) parts.push_back(current);
    return parts;
}
int blocksFor(int size) {
    return (size + FileSystem::BLOCK_SIZE - 1) / FileSystem::BLOCK_SIZE;
}
} // namespace
FileSystem::FileSystem() {
    format();
}
void FileSystem::format() {
    for (FCB* file : openFiles_) {
        if (file->owner != nullptr && file->owner->fcb == file) file->owner->fcb = nullptr;
        delete file;
    }
    openFiles_.clear();
    cwdIno_.clear();
    inodes_.fill(Inode{});
    for (auto& value : data_)
        value.clear();
    for (auto& dir : dirs_)
        dir.clear();
    for (auto& blocks : blocksOf_)
        blocks.clear();
    inodeUsed_.reset();
    blockUsed_.reset();
    for (int block = 0; block < DATA_FIRST + 2; ++block)
        blockUsed_.set(block);
    inodeUsed_.set(ROOT_INO);
    Inode& root = inodes_[ROOT_INO];
    root.type = NodeType::Directory;
    root.linkCount = 1;
    root.parent = ROOT_INO;
}
FileSystem::Inode* FileSystem::inode(int ino) {
    return ino >= 0 && ino < INODE_COUNT ? &inodes_[ino] : nullptr;
}
const FileSystem::Inode* FileSystem::inode(int ino) const {
    return ino >= 0 && ino < INODE_COUNT ? &inodes_[ino] : nullptr;
}
bool FileSystem::validName(const std::string& name) const {
    return !name.empty() && name.size() <= MAX_NAME_LENGTH && name != "." && name != ".." &&
           name.find('/') == std::string::npos;
}
bool FileSystem::canAccess(const Inode& value, int pid, Access access) const {
    if (pid == 0) return true;
    const unsigned mode = value.ownerPid == pid ? value.ownerMode : value.otherMode;
    const unsigned bit = access == Access::Read ? 4U : access == Access::Write ? 2U : 1U;
    return (mode & bit) != 0;
}
int FileSystem::dirFind(int dirIno, std::string_view name) const {
    if (name == ".") return dirIno;
    if (name == "..") return inodes_[dirIno].parent;
    const auto found = dirs_[dirIno].find(std::string(name));
    return found == dirs_[dirIno].end() ? INVALID : found->second;
}
FileSystem::Status FileSystem::dirAdd(int dirIno, const std::string& name, int childIno) {
    if (dirs_[dirIno].count(name) != 0) return Status::Exists;
    dirs_[dirIno][name] = childIno;
    return Status::Ok;
}
FileSystem::Status FileSystem::dirRemove(int dirIno, std::string_view name) {
    return dirs_[dirIno].erase(std::string(name)) == 0 ? Status::NotFound : Status::Ok;
}
FileSystem::Status FileSystem::resolveInode(const std::string& path, int pid, int& ino) {
    int current = path.empty() || path.front() != '/' ? cwdIno_[pid] : ROOT_INO;
    if (current == 0) current = ROOT_INO;
    for (const std::string& part : splitPath(path)) {
        if (part.empty() || part == ".") continue;
        if (part == "..") {
            current = inodes_[current].parent;
            continue;
        }
        if (inodes_[current].type != NodeType::Directory) return Status::NotDirectory;
        const int next = dirFind(current, part);
        if (next == INVALID) return Status::NotFound;
        current = next;
    }
    ino = current;
    return Status::Ok;
}
FileSystem::Status FileSystem::resolveParent(const std::string& path, int pid, int& parent,
                                             std::string& leaf) {
    const auto parts = splitPath(path);
    if (parts.empty()) return Status::InvalidName;
    leaf = parts.back();
    if (!validName(leaf)) return Status::InvalidName;
    std::string parentPath = path.front() == '/' ? "/" : "";
    for (std::size_t index = 0; index + 1 < parts.size(); ++index)
        parentPath += parts[index] + "/";
    const Status status = resolveInode(parentPath, pid, parent);
    if (status != Status::Ok) return status;
    return inodes_[parent].type == NodeType::Directory ? Status::Ok : Status::NotDirectory;
}
FileSystem::Status FileSystem::allocInode(NodeType type, int pid, AllocMethod method,
                                          int recordLength, int& ino) {
    for (int candidate = 1; candidate < INODE_COUNT; ++candidate) {
        if (inodeUsed_.test(candidate)) continue;
        inodeUsed_.set(candidate);
        ino = candidate;
        Inode& value = inodes_[candidate];
        value = Inode{};
        value.type = type;
        value.ownerPid = pid;
        value.method = method;
        value.recordLength = recordLength;
        value.linkCount = 1;
        return Status::Ok;
    }
    return Status::NoSpace;
}
void FileSystem::freeInodeBlocks(int ino) {
    for (const int block : blocksOf_[ino])
        blockUsed_.reset(block);
    blocksOf_[ino].clear();
    inodes_[ino].start = INVALID;
    inodes_[ino].indexBlock = INVALID;
    inodes_[ino].blockCount = 0;
}
void FileSystem::releaseInode(int ino) {
    freeInodeBlocks(ino);
    data_[ino].clear();
    dirs_[ino].clear();
    inodeUsed_.reset(ino);
    inodes_[ino] = Inode{};
}
int FileSystem::allocOne() {
    for (int block = DATA_FIRST; block < BLOCK_COUNT; ++block) {
        if (!blockUsed_.test(block)) {
            blockUsed_.set(block);
            return block;
        }
    }
    return INVALID;
}
int FileSystem::allocRun(int count) {
    for (int start = DATA_FIRST; start + count <= BLOCK_COUNT; ++start) {
        bool free = true;
        for (int offset = 0; offset < count; ++offset)
            if (blockUsed_.test(start + offset)) free = false;
        if (!free) continue;
        for (int offset = 0; offset < count; ++offset)
            blockUsed_.set(start + offset);
        return start;
    }
    return INVALID;
}
FileSystem::Status FileSystem::ensureBlocks(Inode& value, int needed) {
    if (needed <= value.blockCount) return Status::Ok;
    const int ino = static_cast<int>(&value - inodes_.data());
    const int extra = needed - value.blockCount;
    if (value.method == AllocMethod::Contiguous) {
        if (value.blockCount == 0) {
            const int start = allocRun(needed);
            if (start == INVALID) return Status::NotEnoughContiguous;
            value.start = start;
            for (int block = start; block < start + needed; ++block)
                blocksOf_[ino].push_back(block);
            value.blockCount = needed;
            return Status::Ok;
        }
        for (int block = value.start + value.blockCount; block < value.start + needed; ++block)
            if (blockUsed_.test(block)) return Status::NotEnoughContiguous;
        for (int block = value.start + value.blockCount; block < value.start + needed; ++block) {
            blockUsed_.set(block);
            blocksOf_[ino].push_back(block);
        }
        value.blockCount = needed;
        return Status::Ok;
    }
    const int indexNeeded =
        value.method == AllocMethod::Indexed && value.indexBlock == INVALID ? 1 : 0;
    if (freeBlocks() < extra + indexNeeded) return Status::NoSpace;
    if (indexNeeded != 0) {
        value.indexBlock = allocOne();
        blocksOf_[ino].push_back(value.indexBlock);
    }
    for (int count = 0; count < extra; ++count) {
        const int block = allocOne();
        if (block == INVALID) return Status::NoSpace;
        if (value.start == INVALID) value.start = block;
        blocksOf_[ino].push_back(block);
    }
    value.blockCount = needed;
    return Status::Ok;
}
FileSystem::Status FileSystem::readAt(const Inode& value, std::size_t offset, std::size_t count,
                                      std::string& out) const {
    if (offset >= static_cast<std::size_t>(value.size)) {
        out.clear();
        return Status::Ok;
    }
    out = data_[&value - inodes_.data()].substr(offset, count);
    return Status::Ok;
}
FileSystem::Status FileSystem::writeAt(Inode& value, std::size_t offset, std::string_view data) {
    const int ino = static_cast<int>(&value - inodes_.data());
    const Status status = ensureBlocks(value, blocksFor(static_cast<int>(offset + data.size())));
    if (status != Status::Ok) return status;
    std::string& content = data_[ino];
    if (content.size() < offset + data.size()) content.resize(offset + data.size());
    content.replace(offset, data.size(), data);
    value.size = static_cast<int>(content.size());
    return Status::Ok;
}
FileSystem::Status FileSystem::create(const std::string& path, int pid, AllocMethod method,
                                      int recordLength) {
    int parent = INVALID;
    std::string leaf;
    Status status = resolveParent(path, pid, parent, leaf);
    if (status != Status::Ok) return status;
    if (dirFind(parent, leaf) != INVALID) return Status::Exists;
    if (!canAccess(inodes_[parent], pid, Access::Write)) return Status::PermissionDenied;
    int ino = INVALID;
    status = allocInode(NodeType::File, pid, method, recordLength, ino);
    if (status != Status::Ok) return status;
    inodes_[ino].parent = parent;
    status = dirAdd(parent, leaf, ino);
    if (status != Status::Ok) releaseInode(ino);
    return status;
}
FileSystem::Status FileSystem::mkdir(const std::string& path, int pid) {
    int parent = INVALID;
    std::string leaf;
    Status status = resolveParent(path, pid, parent, leaf);
    if (status != Status::Ok) return status;
    if (dirFind(parent, leaf) != INVALID) return Status::Exists;
    if (!canAccess(inodes_[parent], pid, Access::Write)) return Status::PermissionDenied;
    int ino = INVALID;
    status = allocInode(NodeType::Directory, pid, AllocMethod::Indexed, 0, ino);
    if (status != Status::Ok) return status;
    inodes_[ino].parent = parent;
    status = dirAdd(parent, leaf, ino);
    if (status != Status::Ok) releaseInode(ino);
    return status;
}
FileSystem::Status FileSystem::rmdir(const std::string& path, int pid) {
    int ino = INVALID;
    Status status = resolveInode(path, pid, ino);
    if (status != Status::Ok) return status;
    if (ino == ROOT_INO) return Status::PermissionDenied;
    if (inodes_[ino].type != NodeType::Directory) return Status::NotDirectory;
    if (!dirs_[ino].empty()) return Status::NotEmpty;
    int parent = INVALID;
    std::string leaf;
    status = resolveParent(path, pid, parent, leaf);
    if (status != Status::Ok || !canAccess(inodes_[parent], pid, Access::Write))
        return Status::PermissionDenied;
    dirRemove(parent, leaf);
    releaseInode(ino);
    return Status::Ok;
}
FileSystem::Status FileSystem::list(const std::string& path, int pid, std::vector<DirEntry>& out) {
    int ino = INVALID;
    const Status status = resolveInode(path, pid, ino);
    if (status != Status::Ok) return status;
    if (inodes_[ino].type != NodeType::Directory) return Status::NotDirectory;
    out.clear();
    for (const auto& [name, child] : dirs_[ino])
        out.push_back(DirEntry{name, child});
    return Status::Ok;
}
FileSystem::Status FileSystem::chdir(const std::string& path, int pid) {
    int ino = INVALID;
    const Status status = resolveInode(path, pid, ino);
    if (status != Status::Ok) return status;
    if (inodes_[ino].type != NodeType::Directory) return Status::NotDirectory;
    cwdIno_[pid] = ino;
    return Status::Ok;
}
FileSystem::Status FileSystem::getcwd(int pid, std::string& out) {
    int current = cwdIno_[pid] == 0 ? ROOT_INO : cwdIno_[pid];
    std::vector<std::string> names;
    while (current != ROOT_INO) {
        const int parent = inodes_[current].parent;
        for (const auto& [name, child] : dirs_[parent])
            if (child == current) {
                names.push_back(name);
                break;
            }
        current = parent;
    }
    out = "/";
    for (auto it = names.rbegin(); it != names.rend(); ++it)
        out += *it + (it + 1 == names.rend() ? "" : "/");
    return Status::Ok;
}
FileSystem::Status FileSystem::unlink(const std::string& path, int pid) {
    int ino = INVALID;
    Status status = resolveInode(path, pid, ino);
    if (status != Status::Ok) return status;
    if (ino == ROOT_INO) return Status::PermissionDenied;
    if (inodes_[ino].type == NodeType::Directory) return Status::IsDirectory;
    int parent = INVALID;
    std::string leaf;
    status = resolveParent(path, pid, parent, leaf);
    if (status != Status::Ok || !canAccess(inodes_[parent], pid, Access::Write))
        return Status::PermissionDenied;
    dirRemove(parent, leaf);
    Inode& value = inodes_[ino];
    if (--value.linkCount <= 0) {
        if (value.openCount == 0) releaseInode(ino);
        else
            value.unlinked = true;
    }
    return Status::Ok;
}
FileSystem::Status FileSystem::link(const std::string& oldPath, const std::string& newPath,
                                    int pid) {
    int ino = INVALID;
    Status status = resolveInode(oldPath, pid, ino);
    if (status != Status::Ok) return status;
    if (inodes_[ino].type == NodeType::Directory) return Status::IsDirectory;
    int parent = INVALID;
    std::string leaf;
    status = resolveParent(newPath, pid, parent, leaf);
    if (status != Status::Ok) return status;
    if (dirFind(parent, leaf) != INVALID) return Status::Exists;
    status = dirAdd(parent, leaf, ino);
    if (status == Status::Ok) ++inodes_[ino].linkCount;
    return status;
}
FileSystem::Status FileSystem::chmod(const std::string& path, int pid, unsigned ownerMode,
                                     unsigned otherMode) {
    int ino = INVALID;
    const Status status = resolveInode(path, pid, ino);
    if (status != Status::Ok) return status;
    if (pid != 0 && inodes_[ino].ownerPid != pid) return Status::PermissionDenied;
    inodes_[ino].ownerMode = ownerMode;
    inodes_[ino].otherMode = otherMode;
    return Status::Ok;
}
FileSystem::Status FileSystem::statInode(int ino, Stat& out) const {
    const Inode* value = inode(ino);
    if (value == nullptr || value->type == NodeType::Free) return Status::NotFound;
    out = Stat{};
    out.ino = ino;
    out.type = value->type;
    out.method = value->method;
    out.size = value->size;
    out.linkCount = value->linkCount;
    out.openCount = value->openCount;
    out.ownerPid = value->ownerPid;
    out.ownerMode = value->ownerMode;
    out.otherMode = value->otherMode;
    out.start = value->start;
    out.blockCount = value->blockCount;
    out.indexBlock = value->indexBlock;
    out.recordLength = value->recordLength;
    return Status::Ok;
}
FileSystem::Status FileSystem::stat(const std::string& path, int pid, Stat& out) {
    int ino = INVALID;
    const Status status = resolveInode(path, pid, ino);
    return status == Status::Ok ? statInode(ino, out) : status;
}
int FileSystem::freeBlocks() const {
    int free = 0;
    for (int block = DATA_FIRST; block < BLOCK_COUNT; ++block)
        free += blockUsed_.test(block) ? 0 : 1;
    return free;
}
FileSystem::DiskPlan FileSystem::schedule(const std::vector<int>& requests, int head,
                                          DiskAlgorithm algorithm) {
    DiskPlan plan;
    std::vector<int> remaining = requests;
    if (algorithm == DiskAlgorithm::FCFS) {
        plan.order = requests;
    } else if (algorithm == DiskAlgorithm::SSTF) {
        int current = head;
        while (!remaining.empty()) {
            auto best = remaining.begin();
            for (auto it = remaining.begin(); it != remaining.end(); ++it)
                if (std::abs(*it - current) < std::abs(*best - current)) best = it;
            current = *best;
            plan.order.push_back(current);
            remaining.erase(best);
        }
    } else {
        std::sort(remaining.begin(), remaining.end());
        const auto split = std::lower_bound(remaining.begin(), remaining.end(), head);
        for (auto it = split; it != remaining.end(); ++it)
            plan.order.push_back(*it);
        for (auto it = split; it != remaining.begin();)
            plan.order.push_back(*--it);
    }
    int current = head;
    for (const int track : plan.order)
        plan.distance += std::abs(track - current), current = track;
    return plan;
}
