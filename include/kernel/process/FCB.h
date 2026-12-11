#ifndef OSDESIGN_FCB_H
#define OSDESIGN_FCB_H

#include <cstddef>
#include <string>

class PCB;

// 教材 8.3.1 的文件类型；文件内容统一采用索引结构组织。
enum class FileType { Free, File, Directory };

/**
 * 文件控制块。目录/索引节点中的持久元数据由 FileSystem::Inode 保存；
 * 本类是打开文件时复制到内存的 FCB，也是 PCB::fcb 指向的句柄。
 */
class FCB {
public:
    int ino = -1;
    PCB* owner = nullptr;
    int ownerPid = 0;
    std::string name;
    std::string path;
    FileType type = FileType::Free;
    int size = 0;
    int startBlock = -1;
    int blockCount = 0;
    int indexBlock = -1;
    unsigned ownerMode = 0;
    unsigned otherMode = 0;
    std::size_t offset = 0;
    bool readable = false;
    bool writable = false;
    bool open = false;

    void reset();
    bool isOpen() const;
};

#endif
