#include "kernel/fs/FileSystem.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

void testFcb() {
    FCB fcb;
    fcb.ino = 3;
    fcb.open = true;
    expect(fcb.isOpen(), "FCB is open");
    fcb.reset();
    expect(!fcb.isOpen() && fcb.ino == -1, "FCB reset");
}

void testDirectoryAndFile() {
    FileSystem fs;
    fs.format();

    std::string cwd;
    expect(fs.getcwd(0, cwd) == FileSystem::Status::Ok && cwd == "/", "root cwd");
    expect(fs.mkdir("/a", 0) == FileSystem::Status::Ok, "mkdir /a");
    expect(fs.chdir("/a", 0) == FileSystem::Status::Ok, "chdir /a");
    expect(fs.getcwd(0, cwd) == FileSystem::Status::Ok && cwd == "/a", "cwd /a");

    expect(fs.create("f", 0) == FileSystem::Status::Ok, "create f");
    FCB* handle = nullptr;
    expect(fs.open("f", nullptr, true, true, handle) == FileSystem::Status::Ok, "open f");
    expect(handle != nullptr && handle->open && handle->ino > 0 && handle->path == "f",
           "open fills FCB");
    expect(fs.write(handle, 0, "hello") == FileSystem::Status::Ok, "write hello");
    expect(fs.seek(handle, 0, 0) == FileSystem::Status::Ok, "seek 0");
    std::string text;
    expect(fs.read(handle, 0, 5, text) == FileSystem::Status::Ok && text == "hello", "read hello");
    expect(fs.close(handle, nullptr) == FileSystem::Status::Ok, "close f");

    FileSystem::Stat info;
    expect(fs.stat("f", 0, info) == FileSystem::Status::Ok && info.size == 5, "stat f");
    std::vector<FileSystem::DirEntry> entries;
    expect(fs.list(".", 0, entries) == FileSystem::Status::Ok, "list /a");
}

void testHardLinkAndDeleteOpen() {
    FileSystem fs;
    fs.format();
    expect(fs.create("/f", 0) == FileSystem::Status::Ok, "create /f");

    FCB* handle = nullptr;
    expect(fs.open("/f", nullptr, true, true, handle) == FileSystem::Status::Ok, "open /f");
    expect(fs.write(handle, 0, "data") == FileSystem::Status::Ok, "write /f");
    expect(fs.close(handle, nullptr) == FileSystem::Status::Ok, "close /f");

    expect(fs.link("/f", "/g", 0) == FileSystem::Status::Ok, "link /g");
    FileSystem::Stat info;
    expect(fs.stat("/f", 0, info) == FileSystem::Status::Ok && info.linkCount == 2, "link count");
    expect(fs.unlink("/f", 0) == FileSystem::Status::Ok, "unlink /f");
    expect(fs.open("/g", nullptr, true, false, handle) == FileSystem::Status::Ok, "open /g");
    std::string text;
    expect(fs.read(handle, 0, 4, text) == FileSystem::Status::Ok && text == "data",
           "read hard link");
    expect(fs.close(handle, nullptr) == FileSystem::Status::Ok, "close /g");

    expect(fs.open("/g", nullptr, true, false, handle) == FileSystem::Status::Ok,
           "open for delete");
    expect(fs.unlink("/g", 0) == FileSystem::Status::Ok, "unlink open file");
    std::string deleted;
    expect(fs.read(handle, 0, 4, deleted) == FileSystem::Status::Ok && deleted == "data",
           "read after unlink");
    expect(fs.close(handle, nullptr) == FileSystem::Status::Ok, "close deleted file");
    expect(fs.stat("/g", 0, info) == FileSystem::Status::NotFound, "deleted path gone");
}

void testPermissions() {
    FileSystem fs;
    fs.format();
    expect(fs.create("/p", 0) == FileSystem::Status::Ok, "create /p");
    FCB* handle = nullptr;
    expect(fs.open("/p", nullptr, true, true, handle) == FileSystem::Status::Ok, "open /p");
    expect(fs.write(handle, 0, "secret") == FileSystem::Status::Ok, "write /p");
    expect(fs.close(handle, nullptr) == FileSystem::Status::Ok, "close /p");
    expect(fs.chmod("/p", 0, 6, 4) == FileSystem::Status::Ok, "chmod /p");

    PCB other{};
    other.pid = 1;
    FCB* denied = nullptr;
    expect(fs.open("/p", &other, true, true, denied) == FileSystem::Status::PermissionDenied,
           "other write denied");
    expect(fs.open("/p", &other, true, false, denied) == FileSystem::Status::Ok, "other read");
    std::string text;
    expect(fs.read(denied, other.pid, 6, text) == FileSystem::Status::Ok && text == "secret",
           "other read content");
    expect(fs.close(denied, &other) == FileSystem::Status::Ok, "close other");
}

void testIndexStructure() {
    FileSystem fs;
    fs.format();
    const int initialFree = fs.freeBlocks();
    const std::string data(3000, 'x');
    expect(fs.create("/f.txt", 0) == FileSystem::Status::Ok, "create indexed file");
    FCB* handle = nullptr;
    expect(fs.open("/f.txt", nullptr, true, true, handle) == FileSystem::Status::Ok,
           "open indexed file");
    expect(fs.write(handle, 0, data) == FileSystem::Status::Ok, "write indexed file");
    expect(fs.seek(handle, 0, 0) == FileSystem::Status::Ok, "seek indexed file");
    std::string out;
    expect(fs.read(handle, 0, data.size(), out) == FileSystem::Status::Ok && out == data,
           "read indexed file");
    expect(fs.close(handle, nullptr) == FileSystem::Status::Ok, "close indexed file");

    FileSystem::Stat info;
    expect(fs.stat("/f.txt", 0, info) == FileSystem::Status::Ok, "stat indexed file");
    expect(info.indexBlock != FileSystem::INVALID, "single-level index block exists");
    expect(info.blockCount == 3 && info.start != FileSystem::INVALID, "data blocks behind index");
    expect(fs.freeBlocks() == initialFree - 4, "index block and data blocks are allocated");

    expect(fs.create("/big.txt", 0) == FileSystem::Status::Ok, "create big file");
    expect(fs.open("/big.txt", nullptr, true, true, handle) == FileSystem::Status::Ok,
           "open big file");
    const std::string big(7 * FileSystem::BLOCK_SIZE, 'b');
    expect(fs.write(handle, 0, big) == FileSystem::Status::Ok, "write big file");
    expect(fs.close(handle, nullptr) == FileSystem::Status::Ok, "close big file");
    expect(fs.stat("/big.txt", 0, info) == FileSystem::Status::Ok, "stat big file");
    expect(info.indexBlock != FileSystem::INVALID, "big file also uses one index block");
    expect(info.blockCount == 7, "big file data blocks");
    expect(fs.freeBlocks() == initialFree - 4 - 8, "each file has a single index block");
}

void testTruncateAfterRefactor() {
    FileSystem fs;
    const int initialFree = fs.freeBlocks();
    expect(fs.create("/f", 0) == FileSystem::Status::Ok, "create truncate file");
    FCB* writer = nullptr;
    expect(fs.open("/f", nullptr, true, true, writer) == FileSystem::Status::Ok,
           "open truncate writer");
    expect(fs.write(writer, 0, std::string(3000, 'x')) == FileSystem::Status::Ok,
           "write truncate file");
    expect(fs.link("/f", "/alias", 0) == FileSystem::Status::Ok, "link truncate file");
    FCB* reader = nullptr;
    expect(fs.open("/alias", nullptr, true, false, reader) == FileSystem::Status::Ok,
           "open alias reader");
    expect(fs.seek(reader, 0, 2000) == FileSystem::Status::Ok, "seek alias reader");
    expect(fs.truncate(writer, 1) == FileSystem::Status::BadHandle, "reject foreign pid");
    expect(fs.truncate(reader, 0) == FileSystem::Status::PermissionDenied,
           "reject read-only truncate");
    expect(fs.truncate(writer, 0) == FileSystem::Status::Ok, "truncate file");
    expect(fs.freeBlocks() == initialFree, "truncate frees data and index blocks");
    FileSystem::Stat info;
    expect(fs.stat("/alias", 0, info) == FileSystem::Status::Ok && info.size == 0 &&
               info.linkCount == 2,
           "truncate preserves hard links");
    for (const auto* handle : {writer, reader}) {
        expect(handle->size == 0 && handle->offset == 0 && handle->blockCount == 0 &&
                   handle->startBlock == FileSystem::INVALID &&
                   handle->indexBlock == FileSystem::INVALID,
               "truncate resets every handle for inode");
    }
    std::string content;
    expect(fs.read(reader, 0, 10, content) == FileSystem::Status::Ok && content.empty(),
           "truncate clears content");
    expect(fs.write(writer, 0, "new") == FileSystem::Status::Ok, "write after truncate");
    expect(fs.read(reader, 0, 10, content) == FileSystem::Status::Ok && content == "new",
           "alias reads replacement from reset offset");
    expect(fs.close(reader, nullptr) == FileSystem::Status::Ok, "close alias reader");
    expect(fs.close(writer, nullptr) == FileSystem::Status::Ok, "close truncate writer");
}

void testDiskFull() {
    FileSystem fs;
    fs.format();
    expect(fs.create("/full", 0) == FileSystem::Status::Ok, "create full");
    FCB* handle = nullptr;
    expect(fs.open("/full", nullptr, true, true, handle) == FileSystem::Status::Ok, "open full");
    // 55 个数据块中，一个要给索引块，因此文件内容最多占 54 块。
    const std::string data(54 * FileSystem::BLOCK_SIZE, 'f');
    expect(fs.write(handle, 0, data) == FileSystem::Status::Ok, "fill disk");
    expect(fs.close(handle, nullptr) == FileSystem::Status::Ok, "close full");
    expect(fs.freeBlocks() == 0, "disk full");

    expect(fs.create("/over", 0) == FileSystem::Status::Ok, "create over");
    expect(fs.open("/over", nullptr, true, true, handle) == FileSystem::Status::Ok, "open over");
    expect(fs.write(handle, 0, "x") == FileSystem::Status::NoSpace, "indexed full disk");
    expect(fs.close(handle, nullptr) == FileSystem::Status::Ok, "close over");
}

void testDiskSchedule() {
    const std::vector<int> requests{10, 20, 30};
    const FileSystem::DiskPlan fcfs =
        FileSystem::schedule(requests, 15, FileSystem::DiskAlgorithm::FCFS);
    expect(fcfs.order == requests && fcfs.distance == 25, "FCFS");
    const FileSystem::DiskPlan scan =
        FileSystem::schedule(requests, 15, FileSystem::DiskAlgorithm::SCAN);
    expect(scan.order == std::vector<int>{20, 30, 10} && scan.distance == 35, "SCAN");
}

} // namespace

int main() {
    try {
        testFcb();
        testDirectoryAndFile();
        testHardLinkAndDeleteOpen();
        testPermissions();
        testIndexStructure();
        testTruncateAfterRefactor();
        testDiskFull();
        testDiskSchedule();
        std::cout << "FileSystemTests PASS\n";
    } catch (const std::exception& error) {
        std::cerr << "FileSystemTests FAIL: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
