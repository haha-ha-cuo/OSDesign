#include "kernel/process/FCB.h"

void FCB::reset() {
    *this = FCB{};
}

bool FCB::isOpen() const {
    return open;
}

#include "kernel/fs/FileSystem.h"

#include <cstddef>

FileSystem::Status FileSystem::open(const std::string& path, PCB* owner, bool read, bool write,
                                    FCB*& handle) {
    handle = nullptr;
    if (!read && !write) return Status::InvalidName;
    const int pid = owner == nullptr ? 0 : owner->pid;
    int ino = INVALID;
    const Status status = resolveInode(path, pid, ino);
    if (status != Status::Ok) return status;
    Inode& value = inodes_[ino];
    if (value.type != NodeType::File) return Status::IsDirectory;
    if ((read && !canAccess(value, pid, Access::Read)) ||
        (write && !canAccess(value, pid, Access::Write)))
        return Status::PermissionDenied;
    if (openFiles_.size() >= 8) return Status::TooManyOpen;
    FCB* fresh = new FCB{};
    fresh->ino = ino;
    fresh->owner = owner;
    fresh->ownerPid = pid;
    fresh->name = fresh->path = path;
    fresh->type = FileType::File;
    fresh->allocation = value.method;
    fresh->size = value.size;
    fresh->startBlock = value.start;
    fresh->blockCount = value.blockCount;
    fresh->indexBlock = value.indexBlock;
    fresh->ownerMode = value.ownerMode;
    fresh->otherMode = value.otherMode;
    fresh->readable = read;
    fresh->writable = write;
    fresh->open = true;
    openFiles_.push_back(fresh);
    ++value.openCount;
    if (owner != nullptr) owner->fcb = fresh;
    handle = fresh;
    return Status::Ok;
}
std::size_t FileSystem::handleIndex(FCB* handle, int pid) const {
    for (std::size_t index = 0; index < openFiles_.size(); ++index)
        if (openFiles_[index] == handle && openFiles_[index]->ownerPid == pid) return index;
    return static_cast<std::size_t>(INVALID);
}
void FileSystem::releaseHandle(std::size_t index) {
    if (index >= openFiles_.size()) return;
    FCB* file = openFiles_[index];
    const int ino = file->ino;
    Inode& value = inodes_[ino];
    if (value.openCount > 0) --value.openCount;
    if (file->owner != nullptr && file->owner->fcb == file) file->owner->fcb = nullptr;
    const bool remove = value.unlinked && value.linkCount <= 0 && value.openCount == 0;
    file->open = false;
    delete file;
    openFiles_.erase(openFiles_.begin() + static_cast<std::ptrdiff_t>(index));
    if (remove) releaseInode(ino);
}
FileSystem::Status FileSystem::close(FCB* handle, PCB* owner) {
    const int pid = owner == nullptr ? 0 : owner->pid;
    const std::size_t index = handleIndex(handle, pid);
    if (index == static_cast<std::size_t>(INVALID)) return Status::BadHandle;
    releaseHandle(index);
    return Status::Ok;
}
FileSystem::Status FileSystem::read(FCB* handle, int pid, std::size_t count, std::string& out) {
    const std::size_t index = handleIndex(handle, pid);
    if (index == static_cast<std::size_t>(INVALID)) return Status::BadHandle;
    FCB* file = openFiles_[index];
    if (!file->readable) return Status::PermissionDenied;
    const Status status = readAt(inodes_[file->ino], file->offset, count, out);
    if (status == Status::Ok) file->offset += out.size();
    return status;
}
FileSystem::Status FileSystem::write(FCB* handle, int pid, std::string_view data) {
    const std::size_t index = handleIndex(handle, pid);
    if (index == static_cast<std::size_t>(INVALID)) return Status::BadHandle;
    FCB* file = openFiles_[index];
    if (!file->writable) return Status::PermissionDenied;
    Inode& value = inodes_[file->ino];
    const Status status = writeAt(value, file->offset, data);
    if (status == Status::Ok) {
        file->offset += data.size();
        file->size = value.size;
    }
    return status;
}
FileSystem::Status FileSystem::truncate(FCB* handle, int pid) {
    const std::size_t index = handleIndex(handle, pid);
    if (index == static_cast<std::size_t>(INVALID)) return Status::BadHandle;
    FCB* file = openFiles_[index];
    if (!file->writable) return Status::PermissionDenied;
    Inode& value = inodes_[file->ino];
    freeInodeBlocks(file->ino);
    data_[file->ino].clear();
    value.size = 0;
    for (auto* opened : openFiles_) {
        if (opened->ino != file->ino) continue;
        opened->size = 0;
        opened->offset = 0;
        opened->startBlock = value.start;
        opened->blockCount = value.blockCount;
        opened->indexBlock = value.indexBlock;
    }
    return Status::Ok;
}
FileSystem::Status FileSystem::seek(FCB* handle, int pid, std::size_t offset) {
    const std::size_t index = handleIndex(handle, pid);
    if (index == static_cast<std::size_t>(INVALID)) return Status::BadHandle;
    if (offset > static_cast<std::size_t>(inodes_[openFiles_[index]->ino].size))
        return Status::InvalidName;
    openFiles_[index]->offset = offset;
    return Status::Ok;
}
