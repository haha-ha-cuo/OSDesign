#include "kernel/fs/FileSystem.h"
#include "kernel/process/Process.h"
#include "kernel/process/UserThread.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <sstream>
#include <utility>

namespace {

constexpr int INDEX_ENTRIES = FileSystem::BLOCK_SIZE / static_cast<int>(sizeof(int));

std::vector<std::string> splitPath(const std::string& path) {
    std::vector<std::string> parts;
    std::string current;
    for (char ch : path) {
        if (ch == '/') {
            if (!current.empty()) {
                parts.push_back(current);
                current.clear();
            }
        } else {
            current.push_back(ch);
        }
    }
    if (!current.empty()) {
        parts.push_back(current);
    }
    return parts;
}

std::size_t boundedLength(const char* text, std::size_t max) {
    std::size_t length = 0;
    while (length < max && text[length] != '\0') {
        ++length;
    }
    return length;
}

bool validDataBlock(int block) {
    return block >= FileSystem::DATA_FIRST && block < FileSystem::BLOCK_COUNT;
}

std::array<char, FileSystem::BLOCK_SIZE> makeIndexBlock() {
    std::array<int, INDEX_ENTRIES> entries{};
    entries.fill(FileSystem::INVALID);
    std::array<char, FileSystem::BLOCK_SIZE> block{};
    std::memcpy(block.data(), entries.data(), sizeof(entries));
    return block;
}

} // namespace

FileSystem::FileSystem() {
    format();
}

/**
 * 格式化只建立超级块/位图/inode 表和根目录，不创建用户文件。
 * 根目录也用索引方式，保证目录项增长时仍能按逻辑块定位。
 */
void FileSystem::format() {
    for (auto& block : blocks_) {
        block.fill(0);
    }
    fat_.fill(INVALID);
    blockUsed_.reset();
    inodeUsed_.reset();
    inodes_.fill(Inode{});
    for (int block = 0; block < DATA_FIRST; ++block) {
        blockUsed_.set(block);
    }

    for (auto& entry : cache_) {
        entry = CacheEntry{};
    }
    cacheStats_ = CacheStats{};
    cacheStamp_ = 0;

    for (FCB* file : openFiles_) {
        if (file->owner != nullptr && file->owner->fcb == file) {
            file->owner->fcb = nullptr;
        }
        delete file;
    }
    openFiles_.clear();
    cwdIno_.clear();
    defaultAlloc_ = AllocMethod::Indexed;
    clock_ = 0;

    inodeUsed_.set(ROOT_INO);
    Inode root;
    root.type = NodeType::Directory;
    root.ownerPid = 0;
    root.ownerMode = 7;
    root.otherMode = 5;
    root.linkCount = 1;
    root.method = AllocMethod::Indexed;
    root.ctime = clock_++;
    root.mtime = root.ctime;
    inodes_[ROOT_INO] = root;
    if (dirInit(ROOT_INO, ROOT_INO) != Status::Ok) {
        inodeUsed_.reset(ROOT_INO);
        inodes_[ROOT_INO] = Inode{};
    }
}

FileSystem::Inode* FileSystem::inode(int ino) {
    if (ino < 0 || ino >= INODE_COUNT) {
        return nullptr;
    }
    return &inodes_[ino];
}

const FileSystem::Inode* FileSystem::inode(int ino) const {
    if (ino < 0 || ino >= INODE_COUNT) {
        return nullptr;
    }
    return &inodes_[ino];
}

FileSystem::Status FileSystem::allocInode(NodeType type, int ownerPid, AllocMethod method,
                                          int recordLength, int& ino) {
    for (int candidate = 1; candidate < INODE_COUNT; ++candidate) {
        if (inodeUsed_.test(candidate)) {
            continue;
        }
        inodeUsed_.set(candidate);
        Inode value;
        value.type = type;
        value.ownerPid = ownerPid;
        value.ownerMode = 7;
        value.otherMode = 5;
        value.linkCount = 1;
        value.method = method;
        value.recordLength = recordLength;
        value.ctime = clock_++;
        value.mtime = value.ctime;
        inodes_[candidate] = value;
        ino = candidate;
        return Status::Ok;
    }
    ino = INVALID;
    return Status::NoSpace;
}

void FileSystem::releaseInode(int ino) {
    Inode* value = inode(ino);
    if (value == nullptr || ino == ROOT_INO) {
        return;
    }
    freeInodeBlocks(*value);
    *value = Inode{};
    inodeUsed_.reset(ino);
}

int FileSystem::allocBlock() {
    for (int block = DATA_FIRST; block < BLOCK_COUNT; ++block) {
        if (!blockUsed_.test(block)) {
            blockUsed_.set(block);
            fat_[block] = INVALID;
            blocks_[block].fill(0);
            return block;
        }
    }
    return INVALID;
}

/**
 * 连续分配必须一次拿到一段连续空闲块，因此单独扫描位图找最长/第一个 run。
 * 找不到连续段时返回 INVALID，由上层转成 NotEnoughContiguous。
 */
int FileSystem::allocRun(int count) {
    if (count <= 0) {
        return INVALID;
    }
    int run = 0;
    for (int block = DATA_FIRST; block < BLOCK_COUNT; ++block) {
        if (!blockUsed_.test(block)) {
            ++run;
            if (run == count) {
                const int start = block - count + 1;
                for (int index = start; index <= block; ++index) {
                    blockUsed_.set(index);
                    fat_[index] = INVALID;
                    blocks_[index].fill(0);
                }
                return start;
            }
        } else {
            run = 0;
        }
    }
    return INVALID;
}

void FileSystem::freeBlock(int block) {
    if (block < DATA_FIRST || block >= BLOCK_COUNT) {
        return;
    }
    blockUsed_.reset(block);
    blocks_[block].fill(0);
    fat_[block] = INVALID;
    invalidateCache(block);
}

void FileSystem::freeInodeBlocks(Inode& value) {
    if (value.method == AllocMethod::Contiguous) {
        if (value.start != INVALID) {
            for (int index = 0; index < value.blockCount; ++index) {
                freeBlock(value.start + index);
            }
        }
    } else if (value.method == AllocMethod::Linked) {
        int current = value.start;
        int guard = 0;
        while (current != INVALID && guard++ < BLOCK_COUNT) {
            const int next = fat_[current];
            freeBlock(current);
            current = next;
        }
    } else if (value.method == AllocMethod::Indexed) {
        if (value.indexBlock != INVALID) {
            std::array<char, BLOCK_SIZE> indexBlock{};
            if (readBlock(value.indexBlock, indexBlock)) {
                for (int entry = 0; entry < INDEX_ENTRIES; ++entry) {
                    int block = INVALID;
                    std::memcpy(&block, indexBlock.data() + entry * sizeof(int), sizeof(int));
                    if (validDataBlock(block)) {
                        freeBlock(block);
                    }
                }
            }
            freeBlock(value.indexBlock);
        }
    }
    value.start = INVALID;
    value.blockCount = 0;
    value.last = INVALID;
    value.indexBlock = INVALID;
    value.size = 0;
}

/**
 * 逻辑块到物理块的分派点：连续看 start，链接查 FAT，索引读索引块。
 * 上层读写只依赖这个函数，三种分配方式才能共用文件操作。
 */
int FileSystem::blockAt(const Inode& value, int logical) {
    if (logical < 0) {
        return INVALID;
    }
    if (value.method == AllocMethod::Contiguous) {
        if (value.start == INVALID || logical >= value.blockCount) {
            return INVALID;
        }
        return value.start + logical;
    }
    if (value.method == AllocMethod::Linked) {
        int current = value.start;
        for (int index = 0; index < logical && current != INVALID; ++index) {
            current = fat_[current];
        }
        return current;
    }
    if (value.indexBlock == INVALID) {
        return INVALID;
    }
    std::array<char, BLOCK_SIZE> indexBlock{};
    if (!readBlock(value.indexBlock, indexBlock)) {
        return INVALID;
    }
    if (logical >= INDEX_ENTRIES) {
        return INVALID;
    }
    int block = INVALID;
    std::memcpy(&block, indexBlock.data() + logical * sizeof(int), sizeof(int));
    return validDataBlock(block) ? block : INVALID;
}

int FileSystem::ensureBlock(Inode& value, int logical) {
    const int existing = blockAt(value, logical);
    if (existing != INVALID) {
        return existing;
    }
    if (value.method == AllocMethod::Contiguous) {
        if (logical != value.blockCount) {
            return INVALID;
        }
        const int newCount = value.blockCount + 1;
        const int newStart = allocRun(newCount);
        if (newStart == INVALID) {
            return INVALID;
        }
        for (int index = 0; index < value.blockCount; ++index) {
            std::array<char, BLOCK_SIZE> data{};
            if (readBlock(value.start + index, data)) {
                writeBlock(newStart + index, data);
            }
        }
        for (int index = 0; index < value.blockCount; ++index) {
            freeBlock(value.start + index);
        }
        value.start = newStart;
        value.blockCount = newCount;
        return newStart + logical;
    }
    if (value.method == AllocMethod::Linked) {
        const int block = allocBlock();
        if (block == INVALID) {
            return INVALID;
        }
        if (value.start == INVALID) {
            value.start = block;
        } else if (value.last != INVALID) {
            fat_[value.last] = block;
        }
        value.last = block;
        fat_[block] = INVALID;
        return block;
    }
    if (value.indexBlock == INVALID) {
        const int block = allocBlock();
        if (block == INVALID) {
            return INVALID;
        }
        value.indexBlock = block;
        const auto indexBlock = makeIndexBlock();
        writeBlock(block, indexBlock);
    }
    if (logical >= INDEX_ENTRIES) {
        return INVALID;
    }
    std::array<char, BLOCK_SIZE> indexBlock{};
    if (!readBlock(value.indexBlock, indexBlock)) {
        return INVALID;
    }
    int block = INVALID;
    std::memcpy(&block, indexBlock.data() + logical * sizeof(int), sizeof(int));
    if (validDataBlock(block)) {
        return block;
    }
    block = allocBlock();
    if (block == INVALID) {
        return INVALID;
    }
    std::memcpy(indexBlock.data() + logical * sizeof(int), &block, sizeof(int));
    writeBlock(value.indexBlock, indexBlock);
    return block;
}

FileSystem::Status FileSystem::ensureBlocks(Inode& value, int count) {
    if (count <= 0) {
        return Status::Ok;
    }
    if (value.method == AllocMethod::Contiguous) {
        if (value.blockCount >= count) {
            return Status::Ok;
        }
        const int oldCount = value.blockCount;
        const int newStart = allocRun(count);
        if (newStart == INVALID) {
            return Status::NotEnoughContiguous;
        }
        for (int index = 0; index < oldCount; ++index) {
            std::array<char, BLOCK_SIZE> data{};
            if (readBlock(value.start + index, data)) {
                writeBlock(newStart + index, data);
            }
        }
        for (int index = 0; index < oldCount; ++index) {
            freeBlock(value.start + index);
        }
        value.start = newStart;
        value.blockCount = count;
        return Status::Ok;
    }
    if (value.method == AllocMethod::Linked) {
        for (int index = 0; index < count; ++index) {
            if (ensureBlock(value, index) == INVALID) {
                return Status::NoSpace;
            }
        }
        return Status::Ok;
    }
    if (value.indexBlock == INVALID) {
        const int block = allocBlock();
        if (block == INVALID) {
            return Status::NoSpace;
        }
        value.indexBlock = block;
        const auto indexBlock = makeIndexBlock();
        writeBlock(block, indexBlock);
    }
    for (int index = 0; index < count; ++index) {
        if (ensureBlock(value, index) == INVALID) {
            return Status::NoSpace;
        }
    }
    return Status::Ok;
}

/**
 * 块缓存用 8 个槽模拟教材 9.3.1 的磁盘高速缓存：命中直接返回，
 * 未命中按 LRU 淘汰；脏块在淘汰或 sync 时写回 blocks_。
 */
bool FileSystem::readBlock(int block, std::array<char, BLOCK_SIZE>& out) {
    if (block < 0 || block >= BLOCK_COUNT) {
        return false;
    }
    for (int index = 0; index < CACHE_CAPACITY; ++index) {
        if (cache_[index].block == block) {
            ++cacheStats_.hits;
            cache_[index].stamp = ++cacheStamp_;
            out = cacheData_[index];
            return true;
        }
    }

    int victim = -1;
    unsigned oldest = 0;
    for (int index = 0; index < CACHE_CAPACITY; ++index) {
        if (cache_[index].block == INVALID) {
            victim = index;
            break;
        }
        if (victim == -1 || cache_[index].stamp < oldest) {
            victim = index;
            oldest = cache_[index].stamp;
        }
    }
    if (victim == -1) {
        return false;
    }
    if (cache_[victim].block != INVALID && cache_[victim].dirty) {
        blocks_[cache_[victim].block] = cacheData_[victim];
        ++cacheStats_.dirtyWrites;
    }
    if (cache_[victim].block != INVALID) {
        ++cacheStats_.evictions;
    }
    cache_[victim] = CacheEntry{block, false, ++cacheStamp_};
    cacheData_[victim] = blocks_[block];
    ++cacheStats_.misses;
    out = cacheData_[victim];
    return true;
}

bool FileSystem::writeBlock(int block, const std::array<char, BLOCK_SIZE>& data) {
    if (block < 0 || block >= BLOCK_COUNT) {
        return false;
    }
    int target = -1;
    for (int index = 0; index < CACHE_CAPACITY; ++index) {
        if (cache_[index].block == block) {
            target = index;
            break;
        }
    }
    if (target == -1) {
        unsigned oldest = 0;
        for (int index = 0; index < CACHE_CAPACITY; ++index) {
            if (cache_[index].block == INVALID) {
                target = index;
                break;
            }
            if (target == -1 || cache_[index].stamp < oldest) {
                target = index;
                oldest = cache_[index].stamp;
            }
        }
    }
    if (target == -1) {
        return false;
    }
    if (cache_[target].block != INVALID && cache_[target].dirty) {
        blocks_[cache_[target].block] = cacheData_[target];
        ++cacheStats_.dirtyWrites;
    }
    if (cache_[target].block != INVALID) {
        ++cacheStats_.evictions;
    }
    cache_[target] = CacheEntry{block, true, ++cacheStamp_};
    cacheData_[target] = data;
    return true;
}

void FileSystem::invalidateCache(int block) {
    for (int index = 0; index < CACHE_CAPACITY; ++index) {
        if (cache_[index].block == block) {
            // 释放的块不再需要写回，直接丢弃缓存副本，避免把旧内容覆盖回空块。
            cache_[index] = CacheEntry{};
        }
    }
}

FileSystem::Status FileSystem::readAt(const Inode& value, std::size_t offset, std::size_t count,
                                      std::string& out) {
    out.clear();
    if (count == 0 || offset >= static_cast<std::size_t>(value.size)) {
        return Status::Ok;
    }
    const std::size_t end = std::min(static_cast<std::size_t>(value.size), offset + count);
    std::size_t position = offset;
    while (position < end) {
        const int logical = static_cast<int>(position / BLOCK_SIZE);
        const std::size_t inBlock = position % BLOCK_SIZE;
        const int block = blockAt(value, logical);
        if (block == INVALID) {
            break;
        }
        std::array<char, BLOCK_SIZE> data{};
        if (!readBlock(block, data)) {
            break;
        }
        const std::size_t chunk = std::min(BLOCK_SIZE - inBlock, end - position);
        out.append(data.data() + inBlock, chunk);
        position += chunk;
    }
    return Status::Ok;
}

FileSystem::Status FileSystem::writeAt(Inode& value, std::size_t offset, std::string_view data) {
    if (data.empty()) {
        return Status::Ok;
    }
    const std::size_t end = offset + data.size();
    const int need = static_cast<int>((end + BLOCK_SIZE - 1) / BLOCK_SIZE);
    const Status allocated = ensureBlocks(value, need);
    if (allocated != Status::Ok) {
        return allocated;
    }
    std::size_t position = offset;
    std::size_t consumed = 0;
    while (consumed < data.size()) {
        const int logical = static_cast<int>(position / BLOCK_SIZE);
        const std::size_t inBlock = position % BLOCK_SIZE;
        const int block = blockAt(value, logical);
        if (block == INVALID) {
            return Status::NoSpace;
        }
        std::array<char, BLOCK_SIZE> buffer{};
        readBlock(block, buffer);
        const std::size_t chunk = std::min(BLOCK_SIZE - inBlock, data.size() - consumed);
        std::memcpy(buffer.data() + inBlock, data.data() + consumed, chunk);
        writeBlock(block, buffer);
        position += chunk;
        consumed += chunk;
    }
    if (static_cast<int>(end) > value.size) {
        value.size = static_cast<int>(end);
    }
    value.mtime = clock_++;
    return Status::Ok;
}

FileSystem::Status FileSystem::truncate(Inode& value) {
    freeInodeBlocks(value);
    value.size = 0;
    value.mtime = clock_++;
    return Status::Ok;
}

FileSystem::Status FileSystem::dirInit(int dirIno, int parentIno) {
    Inode* dir = inode(dirIno);
    const Inode* parent = inode(parentIno);
    if (dir == nullptr || dir->type != NodeType::Directory || parent == nullptr) {
        return Status::NotDirectory;
    }
    dir->method = AllocMethod::Indexed;
    dir->size = 0;
    if (ensureBlocks(*dir, 1) != Status::Ok) {
        return Status::NoSpace;
    }
    if (dirAdd(dirIno, ".", dirIno) != Status::Ok) {
        return Status::NoSpace;
    }
    if (dirAdd(dirIno, "..", parentIno) != Status::Ok) {
        return Status::NoSpace;
    }
    return Status::Ok;
}

/**
 * 目录项只有“14B 名称 + 2B inode 号”，查找按槽线性扫描。
 * 这对应教材 8.3 的按名检索；目录较小时比额外建哈希表更直接。
 */
int FileSystem::dirFind(int dirIno, std::string_view name) {
    const Inode* dir = inode(dirIno);
    if (dir == nullptr || dir->type != NodeType::Directory) {
        return INVALID;
    }
    const int slots = dir->size / DIR_ENTRY_SIZE;
    for (int slot = 0; slot < slots; ++slot) {
        std::string raw;
        if (readAt(*dir, static_cast<std::size_t>(slot) * DIR_ENTRY_SIZE, DIR_ENTRY_SIZE, raw) !=
            Status::Ok) {
            continue;
        }
        if (raw.size() < DIR_ENTRY_SIZE) {
            continue;
        }
        std::uint16_t child = 0;
        std::memcpy(&child, raw.data() + MAX_NAME_LENGTH, sizeof(child));
        if (child == 0) {
            continue;
        }
        const std::string entryName(raw.data(), boundedLength(raw.data(), MAX_NAME_LENGTH));
        if (entryName == name) {
            return child;
        }
    }
    return INVALID;
}

FileSystem::Status FileSystem::dirAdd(int dirIno, const std::string& name, int childIno) {
    Inode* dir = inode(dirIno);
    if (dir == nullptr || dir->type != NodeType::Directory) {
        return Status::NotDirectory;
    }
    if (!validName(name)) {
        return name.size() > MAX_NAME_LENGTH ? Status::NameTooLong : Status::InvalidName;
    }
    int slot = -1;
    const int slots = dir->size / DIR_ENTRY_SIZE;
    for (int candidate = 0; candidate < slots; ++candidate) {
        std::string raw;
        readAt(*dir, static_cast<std::size_t>(candidate) * DIR_ENTRY_SIZE, DIR_ENTRY_SIZE, raw);
        if (raw.size() < DIR_ENTRY_SIZE) {
            continue;
        }
        std::uint16_t child = 0;
        std::memcpy(&child, raw.data() + MAX_NAME_LENGTH, sizeof(child));
        if (child == 0) {
            slot = candidate;
            break;
        }
    }
    if (slot == -1) {
        slot = slots;
    }
    std::string raw(DIR_ENTRY_SIZE, '\0');
    std::memcpy(raw.data(), name.data(), std::min<std::size_t>(name.size(), MAX_NAME_LENGTH));
    const std::uint16_t child = static_cast<std::uint16_t>(childIno);
    std::memcpy(raw.data() + MAX_NAME_LENGTH, &child, sizeof(child));
    if (writeAt(*dir, static_cast<std::size_t>(slot) * DIR_ENTRY_SIZE, raw) != Status::Ok) {
        return Status::NoSpace;
    }
    if (static_cast<int>(slot + 1) * DIR_ENTRY_SIZE > dir->size) {
        dir->size = (slot + 1) * DIR_ENTRY_SIZE;
    }
    return Status::Ok;
}

FileSystem::Status FileSystem::dirRemove(int dirIno, std::string_view name) {
    const int child = dirFind(dirIno, name);
    if (child == INVALID) {
        return Status::NotFound;
    }
    Inode* dir = inode(dirIno);
    const int slots = dir->size / DIR_ENTRY_SIZE;
    for (int slot = 0; slot < slots; ++slot) {
        std::string raw;
        readAt(*dir, static_cast<std::size_t>(slot) * DIR_ENTRY_SIZE, DIR_ENTRY_SIZE, raw);
        if (raw.size() < DIR_ENTRY_SIZE) {
            continue;
        }
        std::uint16_t childIno = 0;
        std::memcpy(&childIno, raw.data() + MAX_NAME_LENGTH, sizeof(childIno));
        const std::string entryName(raw.data(), boundedLength(raw.data(), MAX_NAME_LENGTH));
        if (childIno == child && entryName == name) {
            std::string empty(DIR_ENTRY_SIZE, '\0');
            return writeAt(*dir, static_cast<std::size_t>(slot) * DIR_ENTRY_SIZE, empty);
        }
    }
    return Status::NotFound;
}

FileSystem::Status FileSystem::dirEmpty(int dirIno, bool& empty) {
    const Inode* dir = inode(dirIno);
    if (dir == nullptr || dir->type != NodeType::Directory) {
        return Status::NotDirectory;
    }
    empty = true;
    const int slots = dir->size / DIR_ENTRY_SIZE;
    for (int slot = 0; slot < slots; ++slot) {
        std::string raw;
        readAt(*dir, static_cast<std::size_t>(slot) * DIR_ENTRY_SIZE, DIR_ENTRY_SIZE, raw);
        if (raw.size() < DIR_ENTRY_SIZE) {
            continue;
        }
        std::uint16_t child = 0;
        std::memcpy(&child, raw.data() + MAX_NAME_LENGTH, sizeof(child));
        if (child == 0) {
            continue;
        }
        const std::string name(raw.data(), boundedLength(raw.data(), MAX_NAME_LENGTH));
        if (name != "." && name != "..") {
            empty = false;
            break;
        }
    }
    return Status::Ok;
}

FileSystem::Status FileSystem::dirEntries(int dirIno, std::vector<std::pair<int, DirEntry>>& out) {
    const Inode* dir = inode(dirIno);
    if (dir == nullptr || dir->type != NodeType::Directory) {
        return Status::NotDirectory;
    }
    out.clear();
    const int slots = dir->size / DIR_ENTRY_SIZE;
    for (int slot = 0; slot < slots; ++slot) {
        std::string raw;
        readAt(*dir, static_cast<std::size_t>(slot) * DIR_ENTRY_SIZE, DIR_ENTRY_SIZE, raw);
        if (raw.size() < DIR_ENTRY_SIZE) {
            continue;
        }
        std::uint16_t child = 0;
        std::memcpy(&child, raw.data() + MAX_NAME_LENGTH, sizeof(child));
        if (child == 0) {
            continue;
        }
        DirEntry entry;
        entry.name.assign(raw.data(), boundedLength(raw.data(), MAX_NAME_LENGTH));
        entry.ino = child;
        out.emplace_back(slot, std::move(entry));
    }
    return Status::Ok;
}

bool FileSystem::canAccess(const Inode& value, int pid, Access access) const {
    if (pid == 0) {
        return true;
    }
    const unsigned bit = access == Access::Read ? 4u : (access == Access::Write ? 2u : 1u);
    const unsigned mode = value.ownerPid == pid ? value.ownerMode : value.otherMode;
    return (mode & bit) != 0;
}

bool FileSystem::validName(const std::string& name) const {
    if (name.empty() || name.size() > MAX_NAME_LENGTH) {
        return false;
    }
    for (char ch : name) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                        (ch >= '0' && ch <= '9') || ch == '.' || ch == '_' || ch == '-';
        if (!ok) {
            return false;
        }
    }
    return true;
}

/**
 * 路径解析按 '/' 逐分量走目录项，`.` 跳过，`..` 读目录项回到父目录。
 * 这里不引入符号链接，保持与当前项目“硬链接优先”的范围一致。
 */
FileSystem::Status FileSystem::resolveInode(const std::string& path, int pid, int& ino) {
    if (path.empty()) {
        return Status::InvalidName;
    }
    int current = ROOT_INO;
    if (path.front() != '/') {
        const auto found = cwdIno_.find(pid);
        if (found != cwdIno_.end()) {
            current = found->second;
        }
    }
    if (path == "/") {
        ino = ROOT_INO;
        return Status::Ok;
    }
    const std::vector<std::string> parts = splitPath(path);
    for (const std::string& part : parts) {
        const Inode* dir = inode(current);
        if (dir == nullptr) {
            return Status::NotFound;
        }
        if (dir->type != NodeType::Directory) {
            return Status::NotDirectory;
        }
        if (!canAccess(*dir, pid, Access::Execute)) {
            return Status::PermissionDenied;
        }
        if (part == ".") {
            continue;
        }
        if (part == "..") {
            const int parent = dirFind(current, "..");
            current = parent == INVALID ? ROOT_INO : parent;
            continue;
        }
        const int next = dirFind(current, part);
        if (next == INVALID) {
            return Status::NotFound;
        }
        current = next;
    }
    ino = current;
    return Status::Ok;
}

FileSystem::Status FileSystem::resolveParent(const std::string& path, int pid, int& parentIno,
                                             std::string& leaf) {
    if (path.empty()) {
        return Status::InvalidName;
    }
    const std::vector<std::string> parts = splitPath(path);
    if (parts.empty()) {
        return Status::InvalidName;
    }
    leaf = parts.back();
    if (leaf == "." || leaf == "..") {
        return Status::InvalidName;
    }
    if (!validName(leaf)) {
        return leaf.size() > MAX_NAME_LENGTH ? Status::NameTooLong : Status::InvalidName;
    }
    int current = ROOT_INO;
    if (path.front() != '/') {
        const auto found = cwdIno_.find(pid);
        if (found != cwdIno_.end()) {
            current = found->second;
        }
    }
    for (std::size_t index = 0; index + 1 < parts.size(); ++index) {
        const Inode* dir = inode(current);
        if (dir == nullptr) {
            return Status::NotFound;
        }
        if (dir->type != NodeType::Directory) {
            return Status::NotDirectory;
        }
        if (!canAccess(*dir, pid, Access::Execute)) {
            return Status::PermissionDenied;
        }
        const std::string& part = parts[index];
        if (part == ".") {
            continue;
        }
        if (part == "..") {
            const int parent = dirFind(current, "..");
            current = parent == INVALID ? ROOT_INO : parent;
            continue;
        }
        const int next = dirFind(current, part);
        if (next == INVALID) {
            return Status::NotFound;
        }
        current = next;
    }
    parentIno = current;
    return Status::Ok;
}

FileSystem::Status FileSystem::resolve(const std::string& path, int pid, int& ino) {
    return resolveInode(path, pid, ino);
}

FileSystem::Status FileSystem::create(const std::string& path, int pid, AllocMethod method,
                                      int recordLength) {
    if (recordLength < 0) {
        return Status::InvalidName;
    }
    int parentIno = INVALID;
    std::string leaf;
    const Status parentStatus = resolveParent(path, pid, parentIno, leaf);
    if (parentStatus != Status::Ok) {
        return parentStatus;
    }
    Inode* parent = inode(parentIno);
    if (!canAccess(*parent, pid, Access::Write)) {
        return Status::PermissionDenied;
    }
    if (dirFind(parentIno, leaf) != INVALID) {
        return Status::Exists;
    }
    int ino = INVALID;
    const Status allocStatus = allocInode(NodeType::File, pid, method, recordLength, ino);
    if (allocStatus != Status::Ok) {
        return allocStatus;
    }
    const Status addStatus = dirAdd(parentIno, leaf, ino);
    if (addStatus != Status::Ok) {
        releaseInode(ino);
    }
    return addStatus;
}

FileSystem::Status FileSystem::mkdir(const std::string& path, int pid) {
    int parentIno = INVALID;
    std::string leaf;
    const Status parentStatus = resolveParent(path, pid, parentIno, leaf);
    if (parentStatus != Status::Ok) {
        return parentStatus;
    }
    Inode* parent = inode(parentIno);
    if (!canAccess(*parent, pid, Access::Write)) {
        return Status::PermissionDenied;
    }
    if (dirFind(parentIno, leaf) != INVALID) {
        return Status::Exists;
    }
    int ino = INVALID;
    const Status allocStatus = allocInode(NodeType::Directory, pid, AllocMethod::Indexed, 0, ino);
    if (allocStatus != Status::Ok) {
        return allocStatus;
    }
    if (dirInit(ino, parentIno) != Status::Ok) {
        releaseInode(ino);
        return Status::NoSpace;
    }
    const Status addStatus = dirAdd(parentIno, leaf, ino);
    if (addStatus != Status::Ok) {
        releaseInode(ino);
    }
    return addStatus;
}

FileSystem::Status FileSystem::rmdir(const std::string& path, int pid) {
    int ino = INVALID;
    const Status resolveStatus = resolveInode(path, pid, ino);
    if (resolveStatus != Status::Ok) {
        return resolveStatus;
    }
    if (ino == ROOT_INO) {
        return Status::NotEmpty;
    }
    Inode* target = inode(ino);
    if (target == nullptr || target->type != NodeType::Directory) {
        return Status::NotDirectory;
    }
    int parentIno = INVALID;
    std::string leaf;
    const Status parentStatus = resolveParent(path, pid, parentIno, leaf);
    if (parentStatus != Status::Ok) {
        return parentStatus;
    }
    Inode* parent = inode(parentIno);
    if (!canAccess(*parent, pid, Access::Write)) {
        return Status::PermissionDenied;
    }
    bool empty = false;
    dirEmpty(ino, empty);
    if (!empty) {
        return Status::NotEmpty;
    }
    for (const auto& entry : cwdIno_) {
        if (entry.second == ino) {
            return Status::NotEmpty;
        }
    }
    dirRemove(parentIno, leaf);
    target->linkCount--;
    if (target->linkCount <= 0) {
        releaseInode(ino);
    }
    return Status::Ok;
}

FileSystem::Status FileSystem::unlink(const std::string& path, int pid) {
    int ino = INVALID;
    const Status resolveStatus = resolveInode(path, pid, ino);
    if (resolveStatus != Status::Ok) {
        return resolveStatus;
    }
    Inode* target = inode(ino);
    if (target == nullptr) {
        return Status::NotFound;
    }
    if (target->type == NodeType::Directory) {
        return Status::IsDirectory;
    }
    int parentIno = INVALID;
    std::string leaf;
    const Status parentStatus = resolveParent(path, pid, parentIno, leaf);
    if (parentStatus != Status::Ok) {
        return parentStatus;
    }
    Inode* parent = inode(parentIno);
    if (!canAccess(*parent, pid, Access::Write)) {
        return Status::PermissionDenied;
    }
    dirRemove(parentIno, leaf);
    target->linkCount--;
    if (target->linkCount <= 0 && target->openCount == 0) {
        releaseInode(ino);
    } else if (target->linkCount <= 0) {
        target->unlinked = true;
    }
    return Status::Ok;
}

FileSystem::Status FileSystem::list(const std::string& path, int pid, std::vector<DirEntry>& out) {
    int ino = INVALID;
    const Status resolveStatus = resolveInode(path, pid, ino);
    if (resolveStatus != Status::Ok) {
        return resolveStatus;
    }
    const Inode* dir = inode(ino);
    if (dir == nullptr || dir->type != NodeType::Directory) {
        return Status::NotDirectory;
    }
    if (!canAccess(*dir, pid, Access::Read)) {
        return Status::PermissionDenied;
    }
    std::vector<std::pair<int, DirEntry>> entries;
    const Status status = dirEntries(ino, entries);
    if (status != Status::Ok) {
        return status;
    }
    out.clear();
    for (auto& entry : entries) {
        if (entry.second.name == "." || entry.second.name == "..") {
            continue;
        }
        out.push_back(std::move(entry.second));
    }
    return Status::Ok;
}

FileSystem::Status FileSystem::chdir(const std::string& path, int pid) {
    int ino = INVALID;
    const Status status = resolveInode(path, pid, ino);
    if (status != Status::Ok) {
        return status;
    }
    const Inode* dir = inode(ino);
    if (dir == nullptr || dir->type != NodeType::Directory) {
        return Status::NotDirectory;
    }
    if (!canAccess(*dir, pid, Access::Execute)) {
        return Status::PermissionDenied;
    }
    cwdIno_[pid] = ino;
    return Status::Ok;
}

FileSystem::Status FileSystem::getcwd(int pid, std::string& out) {
    int current = ROOT_INO;
    const auto found = cwdIno_.find(pid);
    if (found != cwdIno_.end()) {
        current = found->second;
    }
    if (current == ROOT_INO) {
        out = "/";
        return Status::Ok;
    }
    std::vector<std::string> names;
    int guard = 0;
    while (current != ROOT_INO && guard++ < INODE_COUNT) {
        const int parent = dirFind(current, "..");
        if (parent == INVALID || parent == current) {
            break;
        }
        std::vector<std::pair<int, DirEntry>> entries;
        dirEntries(parent, entries);
        std::string name;
        for (const auto& entry : entries) {
            if (entry.second.ino == current) {
                name = entry.second.name;
                break;
            }
        }
        if (name.empty()) {
            break;
        }
        names.push_back(name);
        current = parent;
    }
    out.clear();
    for (auto it = names.rbegin(); it != names.rend(); ++it) {
        out += "/";
        out += *it;
    }
    if (out.empty()) {
        out = "/";
    }
    return Status::Ok;
}

/**
 * 打开文件时复制 inode 元数据到 FCB，并把 FCB 放进打开表。
 * FCB 同时是 PCB::fcb 指向的句柄；偏移和读写权限保存在 FCB 中。
 */
FileSystem::Status FileSystem::open(const std::string& path, PCB* owner, bool read, bool write,
                                    FCB*& handle) {
    handle = nullptr;
    if (!read && !write) {
        return Status::InvalidName;
    }
    const int pid = owner == nullptr ? 0 : owner->pid;
    int ino = INVALID;
    const Status resolveStatus = resolveInode(path, pid, ino);
    if (resolveStatus != Status::Ok) {
        return resolveStatus;
    }
    Inode* target = inode(ino);
    if (target == nullptr || target->type != NodeType::File) {
        return Status::IsDirectory;
    }
    if (read && !canAccess(*target, pid, Access::Read)) {
        return Status::PermissionDenied;
    }
    if (write && !canAccess(*target, pid, Access::Write)) {
        return Status::PermissionDenied;
    }
    if (openFiles_.size() >= 8) {
        return Status::TooManyOpen;
    }
    FCB* fresh = new FCB{};
    fresh->ino = ino;
    fresh->owner = owner;
    fresh->ownerPid = pid;
    fresh->name = path;
    fresh->path = path;
    fresh->type = FileType::File;
    fresh->allocation = target->method;
    fresh->size = target->size;
    fresh->startBlock = target->start;
    fresh->blockCount = target->blockCount;
    fresh->indexBlock = target->indexBlock;
    fresh->ownerMode = target->ownerMode;
    fresh->otherMode = target->otherMode;
    fresh->readable = read;
    fresh->writable = write;
    fresh->open = true;
    openFiles_.push_back(fresh);
    ++target->openCount;
    if (owner != nullptr) {
        owner->fcb = fresh;
    }
    handle = fresh;
    return Status::Ok;
}

std::size_t FileSystem::handleIndex(FCB* handle, int pid) const {
    for (std::size_t index = 0; index < openFiles_.size(); ++index) {
        if (openFiles_[index] == handle && openFiles_[index]->ownerPid == pid) {
            return index;
        }
    }
    return static_cast<std::size_t>(INVALID);
}

void FileSystem::releaseHandle(std::size_t index) {
    if (index >= openFiles_.size()) {
        return;
    }
    FCB* file = openFiles_[index];
    Inode* target = inode(file->ino);
    if (target != nullptr) {
        if (target->openCount > 0) {
            --target->openCount;
        }
        if (file->owner != nullptr && file->owner->fcb == file) {
            file->owner->fcb = nullptr;
        }
        if (target->unlinked && target->linkCount <= 0 && target->openCount == 0) {
            releaseInode(file->ino);
        }
    }
    file->open = false;
    delete file;
    openFiles_.erase(openFiles_.begin() + static_cast<std::ptrdiff_t>(index));
}

FileSystem::Status FileSystem::close(FCB* handle, PCB* owner) {
    const int pid = owner == nullptr ? 0 : owner->pid;
    const std::size_t index = handleIndex(handle, pid);
    if (index == static_cast<std::size_t>(INVALID)) {
        return Status::BadHandle;
    }
    releaseHandle(index);
    return Status::Ok;
}

FileSystem::Status FileSystem::closeAll(int pid) {
    for (std::size_t index = openFiles_.size(); index > 0; --index) {
        const std::size_t position = index - 1;
        if (openFiles_[position]->ownerPid == pid) {
            releaseHandle(position);
        }
    }
    return Status::Ok;
}

FileSystem::Status FileSystem::read(FCB* handle, int pid, std::size_t count, std::string& out) {
    const std::size_t index = handleIndex(handle, pid);
    if (index == static_cast<std::size_t>(INVALID)) {
        return Status::BadHandle;
    }
    FCB* file = openFiles_[index];
    if (!file->readable) {
        return Status::PermissionDenied;
    }
    Inode* target = inode(file->ino);
    if (target == nullptr) {
        return Status::NotFound;
    }
    const Status status = readAt(*target, file->offset, count, out);
    if (status == Status::Ok) {
        file->offset += out.size();
    }
    return status;
}

FileSystem::Status FileSystem::write(FCB* handle, int pid, std::string_view data) {
    const std::size_t index = handleIndex(handle, pid);
    if (index == static_cast<std::size_t>(INVALID)) {
        return Status::BadHandle;
    }
    FCB* file = openFiles_[index];
    if (!file->writable) {
        return Status::PermissionDenied;
    }
    Inode* target = inode(file->ino);
    if (target == nullptr) {
        return Status::NotFound;
    }
    const Status status = writeAt(*target, file->offset, data);
    if (status == Status::Ok) {
        file->offset += data.size();
        file->size = target->size;
    }
    return status;
}

FileSystem::Status FileSystem::seek(FCB* handle, int pid, std::size_t offset) {
    const std::size_t index = handleIndex(handle, pid);
    if (index == static_cast<std::size_t>(INVALID)) {
        return Status::BadHandle;
    }
    FCB* file = openFiles_[index];
    const Inode* target = inode(file->ino);
    if (target == nullptr) {
        return Status::NotFound;
    }
    if (offset > static_cast<std::size_t>(target->size)) {
        return Status::InvalidName;
    }
    file->offset = offset;
    return Status::Ok;
}

FileSystem::Status FileSystem::readRecord(FCB* handle, int pid, int index, std::string& out) {
    const std::size_t position = handleIndex(handle, pid);
    if (position == static_cast<std::size_t>(INVALID)) {
        return Status::BadHandle;
    }
    FCB* file = openFiles_[position];
    Inode* target = inode(file->ino);
    if (target == nullptr || target->recordLength <= 0) {
        return Status::NotRecordFile;
    }
    if (index < 0) {
        return Status::InvalidName;
    }
    const std::size_t offset = static_cast<std::size_t>(index) * target->recordLength;
    if (offset + target->recordLength > static_cast<std::size_t>(target->size)) {
        return Status::NotFound;
    }
    return readAt(*target, offset, target->recordLength, out);
}

FileSystem::Status FileSystem::writeRecord(FCB* handle, int pid, int index, std::string_view data) {
    const std::size_t position = handleIndex(handle, pid);
    if (position == static_cast<std::size_t>(INVALID)) {
        return Status::BadHandle;
    }
    FCB* file = openFiles_[position];
    Inode* target = inode(file->ino);
    if (target == nullptr || target->recordLength <= 0) {
        return Status::NotRecordFile;
    }
    if (index < 0) {
        return Status::InvalidName;
    }
    if (static_cast<int>(data.size()) != target->recordLength) {
        return Status::RecordSizeMismatch;
    }
    const Status status =
        writeAt(*target, static_cast<std::size_t>(index) * target->recordLength, data);
    file->size = target->size;
    return status;
}

/**
 * 硬链接只增加一个目录项和 linkCount，不复制数据块。
 * 删除时先减 linkCount，只有链接数和打开数都为 0 才真正回收 inode。
 */
FileSystem::Status FileSystem::link(const std::string& oldPath, const std::string& newPath,
                                    int pid) {
    int ino = INVALID;
    const Status resolveStatus = resolveInode(oldPath, pid, ino);
    if (resolveStatus != Status::Ok) {
        return resolveStatus;
    }
    Inode* target = inode(ino);
    if (target == nullptr) {
        return Status::NotFound;
    }
    if (target->type == NodeType::Directory) {
        return Status::IsDirectory;
    }
    int parentIno = INVALID;
    std::string leaf;
    const Status parentStatus = resolveParent(newPath, pid, parentIno, leaf);
    if (parentStatus != Status::Ok) {
        return parentStatus;
    }
    Inode* parent = inode(parentIno);
    if (!canAccess(*parent, pid, Access::Write)) {
        return Status::PermissionDenied;
    }
    if (dirFind(parentIno, leaf) != INVALID) {
        return Status::Exists;
    }
    const Status addStatus = dirAdd(parentIno, leaf, ino);
    if (addStatus != Status::Ok) {
        return addStatus;
    }
    ++target->linkCount;
    return Status::Ok;
}

FileSystem::Status FileSystem::chmod(const std::string& path, int pid, unsigned ownerMode,
                                     unsigned otherMode) {
    int ino = INVALID;
    const Status resolveStatus = resolveInode(path, pid, ino);
    if (resolveStatus != Status::Ok) {
        return resolveStatus;
    }
    Inode* target = inode(ino);
    if (target == nullptr) {
        return Status::NotFound;
    }
    if (pid != 0 && target->ownerPid != pid) {
        return Status::PermissionDenied;
    }
    if (ownerMode > 7 || otherMode > 7) {
        return Status::InvalidName;
    }
    target->ownerMode = ownerMode;
    target->otherMode = otherMode;
    target->mtime = clock_++;
    return Status::Ok;
}

FileSystem::Status FileSystem::stat(const std::string& path, int pid, Stat& out) {
    int ino = INVALID;
    const Status resolveStatus = resolveInode(path, pid, ino);
    if (resolveStatus != Status::Ok) {
        return resolveStatus;
    }
    return statInode(ino, out);
}

FileSystem::Status FileSystem::statInode(int ino, Stat& out) const {
    const Inode* target = inode(ino);
    if (target == nullptr) {
        return Status::NotFound;
    }
    out.ino = ino;
    out.type = target->type;
    out.method = target->method;
    out.size = target->size;
    out.linkCount = target->linkCount;
    out.openCount = target->openCount;
    out.ownerPid = target->ownerPid;
    out.ownerMode = target->ownerMode;
    out.otherMode = target->otherMode;
    out.start = target->start;
    out.blockCount = target->blockCount;
    out.indexBlock = target->indexBlock;
    out.recordLength = target->recordLength;
    out.ctime = target->ctime;
    out.mtime = target->mtime;
    return Status::Ok;
}

int FileSystem::usedBlocks() const {
    int count = 0;
    for (int block = DATA_FIRST; block < BLOCK_COUNT; ++block) {
        if (blockUsed_.test(block)) {
            ++count;
        }
    }
    return count;
}

int FileSystem::freeBlocks() const {
    return (BLOCK_COUNT - DATA_FIRST) - usedBlocks();
}

int FileSystem::usedInodes() const {
    int count = 0;
    for (int ino = 1; ino < INODE_COUNT; ++ino) {
        if (inodeUsed_.test(ino)) {
            ++count;
        }
    }
    return count;
}

std::vector<FileSystem::Extent> FileSystem::freeExtents() const {
    std::vector<Extent> extents;
    int start = INVALID;
    for (int block = DATA_FIRST; block <= BLOCK_COUNT; ++block) {
        const bool free = block < BLOCK_COUNT && !blockUsed_.test(block);
        if (free && start == INVALID) {
            start = block;
        } else if (!free && start != INVALID) {
            extents.push_back(Extent{start, block - start});
            start = INVALID;
        }
    }
    return extents;
}

int FileSystem::freeRuns() const {
    return static_cast<int>(freeExtents().size());
}

int FileSystem::largestFreeRun() const {
    int largest = 0;
    for (const Extent& extent : freeExtents()) {
        largest = std::max(largest, extent.count);
    }
    return largest;
}

void FileSystem::sync() {
    for (int index = 0; index < CACHE_CAPACITY; ++index) {
        CacheEntry& entry = cache_[index];
        if (entry.block != INVALID && entry.dirty) {
            blocks_[entry.block] = cacheData_[index];
            entry.dirty = false;
            ++cacheStats_.dirtyWrites;
        }
    }
}

FileSystem::SuperBlock FileSystem::superBlock() const {
    SuperBlock value;
    value.freeBlocks = freeBlocks();
    value.freeInodes = INODE_COUNT - 1 - usedInodes();
    return value;
}

void FileSystem::rebuildSuperBlock() {}

const char* FileSystem::statusText(Status status) {
    switch (status) {
        case Status::Ok: return "Ok";
        case Status::NotFound: return "NotFound";
        case Status::Exists: return "Exists";
        case Status::NotDirectory: return "NotDirectory";
        case Status::IsDirectory: return "IsDirectory";
        case Status::NotEmpty: return "NotEmpty";
        case Status::NoSpace: return "NoSpace";
        case Status::NotEnoughContiguous: return "NotEnoughContiguous";
        case Status::NameTooLong: return "NameTooLong";
        case Status::InvalidName: return "InvalidName";
        case Status::PermissionDenied: return "PermissionDenied";
        case Status::TooManyOpen: return "TooManyOpen";
        case Status::NotOpen: return "NotOpen";
        case Status::BadHandle: return "BadHandle";
        case Status::IsOpen: return "IsOpen";
        case Status::NotRecordFile: return "NotRecordFile";
        case Status::RecordSizeMismatch: return "RecordSizeMismatch";
        case Status::IndexFull: return "IndexFull";
        case Status::LinkLoop: return "LinkLoop";
    }
    return "Unknown";
}

const char* FileSystem::methodText(AllocMethod method) {
    switch (method) {
        case AllocMethod::Contiguous: return "contiguous";
        case AllocMethod::Linked: return "linked";
        case AllocMethod::Indexed: return "indexed";
    }
    return "unknown";
}

unsigned FileSystem::parseMode(const std::string& text) {
    if (text.size() != 3) {
        return 8;
    }
    unsigned mode = 0;
    for (std::size_t index = 0; index < text.size(); ++index) {
        const char ch = text[index];
        if (ch == 'r' && index == 0) {
            mode |= 4;
        } else if (ch == 'w' && index == 1) {
            mode |= 2;
        } else if (ch == 'x' && index == 2) {
            mode |= 1;
        } else if (ch != '-') {
            return 8;
        }
    }
    return mode;
}

/**
 * 不能新增 ctest 用例，因此用独立 FileSystem 实例跑内置自检；
 * 覆盖目录、打开表、硬链接、权限、记录文件、三种分配和磁盘满边界。
 */
int FileSystem::runSelfTest() {
    int failures = 0;
    auto check = [&](bool condition, const std::string& message) {
        if (condition) {
            std::cout << "[PASS] " << message << '\n';
        } else {
            std::cout << "[FAIL] " << message << '\n';
            ++failures;
        }
    };
    auto checkStatus = [&](Status actual, Status expected, const std::string& message) {
        check(actual == expected,
              message + " (got " + statusText(actual) + ", want " + statusText(expected) + ")");
    };

    format();
    check(freeBlocks() == 55, "format leaves 55 data blocks free");
    check(usedInodes() == 1, "format creates only the root inode");
    std::string cwd;
    checkStatus(getcwd(0, cwd), Status::Ok, "getcwd");
    check(cwd == "/", "root cwd is /");

    checkStatus(mkdir("/a", 0), Status::Ok, "mkdir /a");
    checkStatus(chdir("/a", 0), Status::Ok, "chdir /a");
    checkStatus(getcwd(0, cwd), Status::Ok, "getcwd after chdir");
    check(cwd == "/a", "cwd is /a");
    checkStatus(rmdir(".", 0), Status::InvalidName, "dot directory name rejected");
    checkStatus(mkdir("b", 0), Status::Ok, "mkdir b");
    std::vector<DirEntry> entries;
    checkStatus(list(".", 0, entries), Status::Ok, "list /a");
    bool foundB = false;
    for (const DirEntry& entry : entries) {
        foundB = foundB || entry.name == "b";
    }
    check(foundB, "ls shows b");
    checkStatus(rmdir("b", 0), Status::Ok, "rmdir empty b");

    checkStatus(create("/a/f", 0, AllocMethod::Indexed), Status::Ok, "create /a/f");
    FCB* handle = nullptr;
    checkStatus(open("/a/f", nullptr, true, true, handle), Status::Ok, "open /a/f");
    checkStatus(write(handle, 0, "hello"), Status::Ok, "write hello");
    checkStatus(seek(handle, 0, 0), Status::Ok, "seek 0");
    std::string text;
    checkStatus(read(handle, 0, 5, text), Status::Ok, "read 5");
    check(text == "hello", "read returns hello");
    checkStatus(close(handle, nullptr), Status::Ok, "close /a/f");
    Stat info;
    checkStatus(stat("/a/f", 0, info), Status::Ok, "stat /a/f");
    check(info.size == 5 && info.type == NodeType::File, "stat size/type");

    checkStatus(open("/a/f", nullptr, true, false, handle), Status::Ok, "open for delete");
    checkStatus(unlink("/a/f", 0), Status::Ok, "unlink open file");
    checkStatus(stat("/a/f", 0, info), Status::NotFound, "deleted path is gone");
    text.clear();
    checkStatus(read(handle, 0, 5, text), Status::Ok, "read open deleted file");
    check(text == "hello", "open deleted file still readable");
    checkStatus(close(handle, nullptr), Status::Ok, "close deleted file");

    checkStatus(create("/a/g", 0, AllocMethod::Indexed), Status::Ok, "create /a/g");
    checkStatus(open("/a/g", nullptr, true, true, handle), Status::Ok, "open /a/g");
    checkStatus(write(handle, 0, "abc"), Status::Ok, "write abc");
    checkStatus(close(handle, nullptr), Status::Ok, "close /a/g");
    checkStatus(link("/a/g", "/a/h", 0), Status::Ok, "hard link /a/h");
    checkStatus(stat("/a/g", 0, info), Status::Ok, "stat linked file");
    check(info.linkCount == 2, "link count is 2");
    checkStatus(unlink("/a/g", 0), Status::Ok, "unlink original name");
    checkStatus(open("/a/h", nullptr, true, false, handle), Status::Ok, "open hard link");
    text.clear();
    checkStatus(read(handle, 0, 3, text), Status::Ok, "read hard link");
    check(text == "abc", "hard link reads same data");
    checkStatus(close(handle, nullptr), Status::Ok, "close hard link");
    checkStatus(unlink("/a/h", 0), Status::Ok, "unlink hard link");

    checkStatus(create("/a/p", 0, AllocMethod::Indexed), Status::Ok, "create /a/p");
    checkStatus(open("/a/p", nullptr, true, true, handle), Status::Ok, "open /a/p");
    checkStatus(write(handle, 0, "secret"), Status::Ok, "write /a/p");
    checkStatus(close(handle, nullptr), Status::Ok, "close /a/p");
    checkStatus(chmod("/a/p", 0, 6, 4), Status::Ok, "chmod rw- r--");
    PCB other{};
    other.pid = 1;
    FCB* denied = nullptr;
    checkStatus(open("/a/p", &other, true, true, denied), Status::PermissionDenied,
                "other cannot write");
    checkStatus(open("/a/p", &other, true, false, denied), Status::Ok, "other can read");
    text.clear();
    checkStatus(read(denied, other.pid, 6, text), Status::Ok, "read as other");
    check(text == "secret", "other reads secret");
    checkStatus(close(denied, &other), Status::Ok, "close as other");

    checkStatus(create("/a/rec", 0, AllocMethod::Indexed, 4), Status::Ok, "create record file");
    checkStatus(open("/a/rec", nullptr, true, true, handle), Status::Ok, "open record file");
    checkStatus(writeRecord(handle, 0, 0, "abcd"), Status::Ok, "write record 0");
    text.clear();
    checkStatus(readRecord(handle, 0, 0, text), Status::Ok, "read record 0");
    check(text == "abcd", "record content");
    checkStatus(writeRecord(handle, 0, 0, "abc"), Status::RecordSizeMismatch,
                "record size mismatch rejected");
    checkStatus(close(handle, nullptr), Status::Ok, "close record file");

    setDefaultAlloc(AllocMethod::Contiguous);
    checkStatus(create("/a/c", 0, AllocMethod::Contiguous), Status::Ok, "create contiguous");
    checkStatus(open("/a/c", nullptr, true, true, handle), Status::Ok, "open contiguous");
    const std::string blockData(3000, 'C');
    checkStatus(write(handle, 0, blockData), Status::Ok, "write contiguous 3000 bytes");
    checkStatus(close(handle, nullptr), Status::Ok, "close contiguous");
    checkStatus(stat("/a/c", 0, info), Status::Ok, "stat contiguous");
    check(info.method == AllocMethod::Contiguous && info.blockCount >= 3, "contiguous blocks");

    checkStatus(create("/a/l", 0, AllocMethod::Linked), Status::Ok, "create linked");
    checkStatus(open("/a/l", nullptr, true, true, handle), Status::Ok, "open linked");
    const std::string linkedData(3000, 'L');
    checkStatus(write(handle, 0, linkedData), Status::Ok, "write linked 3000 bytes");
    checkStatus(seek(handle, 0, 0), Status::Ok, "seek linked");
    text.clear();
    checkStatus(read(handle, 0, 3000, text), Status::Ok, "read linked");
    check(text == linkedData, "linked content");
    checkStatus(close(handle, nullptr), Status::Ok, "close linked");
    checkStatus(stat("/a/l", 0, info), Status::Ok, "stat linked");
    check(info.method == AllocMethod::Linked && info.start != INVALID, "linked start block");

    checkStatus(create("/a/i", 0, AllocMethod::Indexed), Status::Ok, "create indexed");
    checkStatus(open("/a/i", nullptr, true, true, handle), Status::Ok, "open indexed");
    const std::string indexedData(3000, 'I');
    checkStatus(write(handle, 0, indexedData), Status::Ok, "write indexed 3000 bytes");
    checkStatus(close(handle, nullptr), Status::Ok, "close indexed");
    checkStatus(stat("/a/i", 0, info), Status::Ok, "stat indexed");
    check(info.method == AllocMethod::Indexed && info.indexBlock != INVALID, "index block");

    format();
    setDefaultAlloc(AllocMethod::Contiguous);
    checkStatus(create("/full", 0, AllocMethod::Contiguous), Status::Ok, "create full disk file");
    checkStatus(open("/full", nullptr, true, true, handle), Status::Ok, "open full disk file");
    const std::string fullData(55 * BLOCK_SIZE, 'F');
    checkStatus(write(handle, 0, fullData), Status::Ok, "fill all data blocks");
    checkStatus(close(handle, nullptr), Status::Ok, "close full disk file");
    check(freeBlocks() == 0, "disk is full");
    checkStatus(create("/over", 0, AllocMethod::Contiguous), Status::Ok, "create over file");
    checkStatus(open("/over", nullptr, true, true, handle), Status::Ok, "open over file");
    checkStatus(write(handle, 0, "x"), Status::NotEnoughContiguous,
                "contiguous allocation rejects full disk");
    checkStatus(close(handle, nullptr), Status::Ok, "close over file");

    format();
    checkStatus(mkdir("/a", 0), Status::Ok, "mkdir for non-empty test");
    checkStatus(create("/a/x", 0, AllocMethod::Indexed), Status::Ok, "create inside a");
    checkStatus(rmdir("/a", 0), Status::NotEmpty, "non-empty directory rejected");
    checkStatus(unlink("/a/x", 0), Status::Ok, "unlink inside a");
    checkStatus(rmdir("/a", 0), Status::Ok, "empty directory removed");
    check(cacheStats().hits + cacheStats().misses > 0, "block cache was used");
    sync();

    const std::vector<int> diskRequests{10, 20, 30};
    const DiskPlan fcfs = schedule(diskRequests, 15, DiskAlgorithm::FCFS);
    check(fcfs.order == diskRequests && fcfs.distance == 25, "FCFS disk schedule");
    const DiskPlan sstf = schedule(diskRequests, 15, DiskAlgorithm::SSTF);
    check(sstf.order == diskRequests && sstf.distance == 25, "SSTF disk schedule");
    const DiskPlan scan = schedule(diskRequests, 15, DiskAlgorithm::SCAN);
    check(scan.order == std::vector<int>{20, 30, 10} && scan.distance == 35, "SCAN disk schedule");

    std::cout << (failures == 0 ? "SELFTEST PASS" : "SELFTEST FAIL") << " failures=" << failures
              << '\n';
    return failures == 0 ? 0 : 1;
}

/**
 * 命令行是外存模块的临时验证入口：main.cpp 不能改，因此在 CLOCK::reset()
 * 里由 OSDESIGN_FS=demo 触发；不设置环境变量时完全不影响原脚本演示。
 */
int FileSystem::runConsole() {
    std::cout << "OSDesign file system demo (chapters 8/9)\n"
              << "type help for commands, quit to exit.\n";
    int actorPid = 0;
    PCB shell{};
    shell.pid = actorPid;
    FCB* current = nullptr;
    DiskAlgorithm diskAlgorithm = DiskAlgorithm::FCFS;
    int exitCode = 0;
    std::string line;

    struct ThreadSession {
        std::unique_ptr<PCB> pcb;
        std::unique_ptr<Process> process;
        std::unique_ptr<CPU> cpu;
        std::unique_ptr<UserThreadScheduler> scheduler;
    };
    std::unique_ptr<ThreadSession> threadSession;
    auto threadStateText = [](UserThreadScheduler::State state) {
        switch (state) {
            case UserThreadScheduler::State::Ready: return "Ready";
            case UserThreadScheduler::State::Running: return "Running";
            case UserThreadScheduler::State::Finished: return "Finished";
            case UserThreadScheduler::State::Killed: return "Killed";
        }
        return "Unknown";
    };
    auto startThreadSession = [&]() {
        threadSession = std::make_unique<ThreadSession>();
        threadSession->pcb = std::make_unique<PCB>();
        threadSession->process = std::make_unique<Process>();
        threadSession->cpu = std::make_unique<CPU>();
        threadSession->pcb->process = threadSession->process.get();
        threadSession->process->pcb = threadSession->pcb.get();
        threadSession->pcb->state = PCB::RUNNING;
        threadSession->cpu->pcb = threadSession->pcb.get();
        threadSession->scheduler =
            std::make_unique<UserThreadScheduler>(threadSession->pcb.get(), 2);
    };
    auto printThreads = [&]() {
        if (threadSession == nullptr) {
            std::cout << "no thread session\n";
            return;
        }
        for (const auto& thread : threadSession->scheduler->threads()) {
            std::cout << "TID=" << thread.tid << " name=" << thread.name
                      << " state=" << threadStateText(thread.state) << " pc=" << thread.pc
                      << " remaining=" << thread.remainingTicks << " cpu=" << thread.cpuTicks
                      << '\n';
        }
    };

    auto closeCurrent = [&]() {
        if (current != nullptr) {
            close(current, actorPid == 0 ? nullptr : &shell);
            current = nullptr;
        }
    };
    auto methodFromText = [](const std::string& text) {
        if (text == "contig" || text == "contiguous") {
            return AllocMethod::Contiguous;
        }
        if (text == "linked") {
            return AllocMethod::Linked;
        }
        return AllocMethod::Indexed;
    };
    auto printStat = [](const Stat& info) {
        std::cout << "ino=" << info.ino
                  << " type=" << (info.type == NodeType::Directory ? "dir" : "file")
                  << " method=" << methodText(info.method) << " size=" << info.size
                  << " links=" << info.linkCount << " open=" << info.openCount
                  << " owner=" << info.ownerPid << " mode=" << info.ownerMode << '/'
                  << info.otherMode;
        if (info.method == AllocMethod::Contiguous) {
            std::cout << " start=" << info.start << " blocks=" << info.blockCount;
        } else if (info.method == AllocMethod::Linked) {
            std::cout << " first=" << info.start;
        } else {
            std::cout << " index=" << info.indexBlock;
        }
        if (info.recordLength > 0) {
            std::cout << " record=" << info.recordLength;
        }
        std::cout << '\n';
    };

    while (true) {
        std::cout << "fs> " << std::flush;
        if (!std::getline(std::cin, line)) {
            break;
        }
        std::istringstream input(line);
        std::string command;
        input >> command;
        if (command.empty()) {
            continue;
        }
        if (command == "quit" || command == "exit") {
            break;
        }
        if (command == "help") {
            std::cout
                << "format pwd cd ls [path] mkdir path rmdir path\n"
                << "create path [-a contig|linked|indexed] [-r len] rm path\n"
                << "open path [r|w|rw] close read [n] write text seek n\n"
                << "readrec i writerec i text cat path ln old new\n"
                << "chmod path ownerMode otherMode stat path df alloc [method]\n"
                << "cache sync use pid disk sched <fcfs|sstf|scan> disk run head track...\n"
                << "thread new <name> <ticks> | run <n> | list | kill <tid> | demo <n> <ticks>\n"
                << "selftest quit\n";
            continue;
        }
        if (command == "format") {
            closeCurrent();
            format();
            cwdIno_.clear();
            actorPid = 0;
            shell.pid = 0;
            std::cout << "formatted\n";
            continue;
        }
        if (command == "pwd") {
            std::string path;
            const Status status = getcwd(actorPid, path);
            std::cout << (status == Status::Ok ? path : statusText(status)) << '\n';
            continue;
        }
        if (command == "use") {
            int pid = 0;
            input >> pid;
            closeCurrent();
            actorPid = pid;
            shell.pid = pid;
            std::cout << "actor pid=" << actorPid << '\n';
            continue;
        }
        if (command == "cd") {
            std::string path;
            input >> path;
            const Status status = chdir(path, actorPid);
            std::cout << statusText(status) << '\n';
            continue;
        }
        if (command == "ls") {
            std::string path = ".";
            input >> path;
            std::vector<DirEntry> entries;
            const Status status = list(path, actorPid, entries);
            if (status != Status::Ok) {
                std::cout << statusText(status) << '\n';
                continue;
            }
            for (const DirEntry& entry : entries) {
                Stat info;
                statInode(entry.ino, info);
                std::cout << entry.ino << ' ' << (info.type == NodeType::Directory ? "d" : "-")
                          << ' ' << methodText(info.method) << ' ' << info.size << '\t'
                          << entry.name << '\n';
            }
            continue;
        }
        if (command == "mkdir") {
            std::string path;
            input >> path;
            std::cout << statusText(mkdir(path, actorPid)) << '\n';
            continue;
        }
        if (command == "rmdir") {
            std::string path;
            input >> path;
            std::cout << statusText(rmdir(path, actorPid)) << '\n';
            continue;
        }
        if (command == "create") {
            std::string path;
            input >> path;
            AllocMethod method = defaultAlloc();
            int recordLength = 0;
            std::string option;
            while (input >> option) {
                if (option == "-a") {
                    std::string value;
                    input >> value;
                    method = methodFromText(value);
                } else if (option == "-r") {
                    input >> recordLength;
                }
            }
            std::cout << statusText(create(path, actorPid, method, recordLength)) << '\n';
            continue;
        }
        if (command == "rm") {
            std::string path;
            input >> path;
            std::cout << statusText(unlink(path, actorPid)) << '\n';
            continue;
        }
        if (command == "open") {
            std::string path;
            std::string mode = "rw";
            input >> path >> mode;
            closeCurrent();
            const bool read = mode.find('r') != std::string::npos;
            const bool write = mode.find('w') != std::string::npos;
            const Status status =
                open(path, actorPid == 0 ? nullptr : &shell, read, write, current);
            std::cout << statusText(status) << '\n';
            if (status != Status::Ok) {
                current = nullptr;
            }
            continue;
        }
        if (command == "close") {
            if (current == nullptr) {
                std::cout << "NotOpen\n";
            } else {
                const Status status = close(current, actorPid == 0 ? nullptr : &shell);
                current = nullptr;
                std::cout << statusText(status) << '\n';
            }
            continue;
        }
        if (command == "read") {
            std::size_t count = 4096;
            input >> count;
            if (current == nullptr) {
                std::cout << "NotOpen\n";
                continue;
            }
            std::string data;
            const Status status = read(current, actorPid, count, data);
            std::cout << statusText(status) << " [" << data << "]\n";
            continue;
        }
        if (command == "write") {
            std::string data;
            std::getline(input >> std::ws, data);
            if (current == nullptr) {
                std::cout << "NotOpen\n";
                continue;
            }
            std::cout << statusText(write(current, actorPid, data)) << '\n';
            continue;
        }
        if (command == "seek") {
            std::size_t offset = 0;
            input >> offset;
            if (current == nullptr) {
                std::cout << "NotOpen\n";
                continue;
            }
            std::cout << statusText(seek(current, actorPid, offset)) << '\n';
            continue;
        }
        if (command == "readrec" || command == "writerec") {
            int index = 0;
            input >> index;
            if (command == "readrec") {
                if (current == nullptr) {
                    std::cout << "NotOpen\n";
                    continue;
                }
                std::string data;
                std::cout << statusText(readRecord(current, actorPid, index, data)) << " [" << data
                          << "]\n";
            } else {
                std::string data;
                std::getline(input >> std::ws, data);
                if (current == nullptr) {
                    std::cout << "NotOpen\n";
                    continue;
                }
                std::cout << statusText(writeRecord(current, actorPid, index, data)) << '\n';
            }
            continue;
        }
        if (command == "cat") {
            std::string path;
            input >> path;
            FCB* handle = nullptr;
            const Status status = open(path, actorPid == 0 ? nullptr : &shell, true, false, handle);
            if (status != Status::Ok) {
                std::cout << statusText(status) << '\n';
                continue;
            }
            std::string data;
            while (read(handle, actorPid, 4096, data) == Status::Ok && !data.empty()) {
                std::cout << data;
            }
            std::cout << '\n';
            close(handle, actorPid == 0 ? nullptr : &shell);
            continue;
        }
        if (command == "ln") {
            std::string oldPath;
            std::string newPath;
            input >> oldPath >> newPath;
            std::cout << statusText(link(oldPath, newPath, actorPid)) << '\n';
            continue;
        }
        if (command == "chmod") {
            std::string path;
            std::string ownerText;
            std::string otherText;
            input >> path >> ownerText >> otherText;
            const unsigned ownerMode = parseMode(ownerText);
            const unsigned otherMode = parseMode(otherText);
            if (ownerMode > 7 || otherMode > 7) {
                std::cout << "InvalidName\n";
                continue;
            }
            std::cout << statusText(chmod(path, actorPid, ownerMode, otherMode)) << '\n';
            continue;
        }
        if (command == "stat") {
            std::string path;
            input >> path;
            Stat info;
            const Status status = stat(path, actorPid, info);
            if (status != Status::Ok) {
                std::cout << statusText(status) << '\n';
            } else {
                printStat(info);
            }
            continue;
        }
        if (command == "df") {
            std::cout << "blocks used=" << usedBlocks() << " free=" << freeBlocks()
                      << " inodes=" << usedInodes() << " freeRuns=" << freeRuns()
                      << " largestRun=" << largestFreeRun() << '\n';
            continue;
        }
        if (command == "alloc") {
            std::string method;
            if (!(input >> method)) {
                std::cout << methodText(defaultAlloc()) << '\n';
                continue;
            }
            setDefaultAlloc(methodFromText(method));
            std::cout << methodText(defaultAlloc()) << '\n';
            continue;
        }
        if (command == "cache") {
            const CacheStats& stats = cacheStats();
            std::cout << "hits=" << stats.hits << " misses=" << stats.misses
                      << " evictions=" << stats.evictions << " dirty=" << stats.dirtyWrites << '\n';
            continue;
        }
        if (command == "sync") {
            sync();
            std::cout << "synced\n";
            continue;
        }
        if (command == "disk") {
            std::string action;
            input >> action;
            if (action == "sched") {
                std::string algorithm;
                input >> algorithm;
                if (algorithm == "sstf") {
                    diskAlgorithm = DiskAlgorithm::SSTF;
                } else if (algorithm == "scan") {
                    diskAlgorithm = DiskAlgorithm::SCAN;
                } else {
                    diskAlgorithm = DiskAlgorithm::FCFS;
                }
                std::cout << (diskAlgorithm == DiskAlgorithm::SSTF
                                  ? "sstf"
                                  : (diskAlgorithm == DiskAlgorithm::SCAN ? "scan" : "fcfs"))
                          << '\n';
            } else if (action == "run") {
                int head = 0;
                input >> head;
                std::vector<int> requests;
                int track = 0;
                while (input >> track) {
                    requests.push_back(track);
                }
                const DiskPlan plan = schedule(requests, head, diskAlgorithm);
                std::cout << "order:";
                for (int value : plan.order) {
                    std::cout << ' ' << value;
                }
                std::cout << " distance=" << plan.distance << '\n';
            } else {
                std::cout << "usage: disk sched <fcfs|sstf|scan> | disk run <head> <track...>\n";
            }
            continue;
        }
        if (command == "selftest") {
            FileSystem tester;
            exitCode = tester.runSelfTest() == 0 ? exitCode : 1;
            continue;
        }
        if (command == "thread") {
            std::string action;
            input >> action;
            if (action == "new" || action == "create") {
                std::string name;
                int ticks = 0;
                input >> name >> ticks;
                if (ticks <= 0) {
                    std::cout << "InvalidName\n";
                    continue;
                }
                if (threadSession == nullptr || threadSession->scheduler->finished()) {
                    startThreadSession();
                }
                const int tid = threadSession->scheduler->create(
                    name, {Instruction{Instruction::COMPUTE, ticks}});
                std::cout << (tid < 0 ? "create thread failed" : "TID=" + std::to_string(tid))
                          << '\n';
                continue;
            }
            if (action == "run") {
                int ticks = 0;
                input >> ticks;
                if (threadSession == nullptr) {
                    std::cout << "no thread session\n";
                    continue;
                }
                if (threadSession->pcb->state == PCB::END) {
                    std::cout << "process ended\n";
                    continue;
                }
                for (int index = 0; index < ticks && !threadSession->scheduler->finished();
                     ++index) {
                    if (!threadSession->scheduler->step(*threadSession->cpu)) {
                        std::cout << "thread step failed\n";
                        break;
                    }
                }
                std::cout << "current=" << threadSession->scheduler->currentTid()
                          << " finished=" << (threadSession->scheduler->finished() ? "yes" : "no")
                          << '\n';
                printThreads();
                continue;
            }
            if (action == "list") {
                printThreads();
                continue;
            }
            if (action == "kill") {
                int tid = 0;
                input >> tid;
                if (threadSession == nullptr) {
                    std::cout << "no thread session\n";
                    continue;
                }
                std::cout << (threadSession->scheduler->kill(tid) ? "killed" : "not found") << '\n';
                printThreads();
                continue;
            }
            if (action == "reset") {
                threadSession.reset();
                std::cout << "thread session reset\n";
                continue;
            }
            if (action != "demo") {
                std::cout << "用法：thread new <name> <ticks> | run <n> | list | kill <tid> | "
                             "demo <n> <ticks> | reset\n";
                continue;
            }
            int count = 0;
            int ticks = 0;
            input >> count >> ticks;
            if (count <= 0 || count > 8 || ticks <= 0) {
                std::cout << "InvalidName\n";
                continue;
            }
            startThreadSession();
            for (int index = 0; index < count; ++index) {
                if (threadSession->scheduler->create("t" + std::to_string(index + 1),
                                                     {Instruction{Instruction::COMPUTE, ticks}}) <
                    0) {
                    std::cout << "create thread failed\n";
                    break;
                }
            }
            int guard = 0;
            while (!threadSession->scheduler->finished() && guard++ < count * ticks + 8) {
                if (!threadSession->scheduler->step(*threadSession->cpu)) {
                    std::cout << "thread step failed\n";
                    break;
                }
            }
            printThreads();
            continue;
        }
        std::cout << "unknown command, type help\n";
    }
    closeCurrent();
    return exitCode;
}

FileSystem::DiskPlan FileSystem::schedule(const std::vector<int>& requests, int head,
                                          DiskAlgorithm algorithm) {
    DiskPlan plan;
    if (requests.empty()) {
        return plan;
    }
    std::vector<int> remaining = requests;
    if (algorithm == DiskAlgorithm::FCFS) {
        plan.order = requests;
    } else if (algorithm == DiskAlgorithm::SSTF) {
        int current = head;
        while (!remaining.empty()) {
            std::size_t best = 0;
            for (std::size_t index = 1; index < remaining.size(); ++index) {
                if (std::abs(remaining[index] - current) < std::abs(remaining[best] - current)) {
                    best = index;
                }
            }
            plan.order.push_back(remaining[best]);
            current = remaining[best];
            remaining.erase(remaining.begin() + static_cast<std::ptrdiff_t>(best));
        }
    } else {
        std::sort(remaining.begin(), remaining.end());
        const auto split = std::lower_bound(remaining.begin(), remaining.end(), head);
        for (auto it = split; it != remaining.end(); ++it) {
            plan.order.push_back(*it);
        }
        for (auto it = split; it != remaining.begin();) {
            --it;
            plan.order.push_back(*it);
        }
    }
    int current = head;
    for (int track : plan.order) {
        plan.distance += std::abs(track - current);
        current = track;
    }
    return plan;
}

int runFileSystemFromEnvironment() {
    const char* mode = std::getenv("OSDESIGN_FS");
    if (mode == nullptr) {
        return -1;
    }
    FileSystem fileSystem;
    if (std::strcmp(mode, "demo") == 0) {
        return fileSystem.runConsole();
    }
    return fileSystem.runSelfTest();
}
