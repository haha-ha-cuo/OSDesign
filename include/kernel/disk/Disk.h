#ifndef OSDESIGN_DISK_H
#define OSDESIGN_DISK_H

#include <span>
#include <string>

/**
 * 模拟磁盘：用项目根目录 disk/disk.img 映像文件承载固定数量的块。
 * 映像按块连续排列，逻辑块号 0..blockCount-1 对应文件偏移 block * blockSize。
 */
class Disk {
public:
    static constexpr int blockSize = 1024;
    static constexpr int blockCount = 64;
    static constexpr int imageBytes = blockSize * blockCount;

    /** 映像文件的绝对路径；实际位置由构建时的 OSDESIGN_DISK_DIR 决定。 */
    static std::string imagePath();

    /**
     * 创建映像文件：目录不存在时一并创建，已存在时截断后写入全零块。
     * 返回文件是否完整写入，失败时映像可能不完整。
     */
    bool createImage() const;

    /** 读入一整块（blockSize 字节）到 buffer。 */
    bool readBlock(int block, std::span<char> buffer) const;

    /** 用 buffer 覆盖一整块（blockSize 字节）。 */
    bool writeBlock(int block, std::span<const char> buffer) const;
};

#endif
