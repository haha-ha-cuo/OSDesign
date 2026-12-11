#include "kernel/disk/Disk.h"

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <vector>

std::string Disk::imagePath() {
    return std::string(OSDESIGN_DISK_DIR) + "/disk.img";
}

bool Disk::createImage() const {
    const std::filesystem::path path{imagePath()};
    std::filesystem::create_directories(path.parent_path());

    std::ofstream image(path, std::ios::binary | std::ios::trunc);
    const std::vector<char> zeroBlock(blockSize, 0);
    for (int block = 0; image && block < blockCount; ++block) {
        image.write(zeroBlock.data(), static_cast<std::streamsize>(zeroBlock.size()));
    }
    return image.good();
}

bool Disk::readBlock(int block, std::span<char> buffer) const {
    std::ifstream image(imagePath(), std::ios::binary);
    image.seekg(static_cast<std::streamoff>(block) * blockSize);
    return static_cast<bool>(image.read(buffer.data(), blockSize));
}

bool Disk::writeBlock(int block, std::span<const char> buffer) const {
    std::fstream image(imagePath(), std::ios::binary | std::ios::in | std::ios::out);
    image.seekp(static_cast<std::streamoff>(block) * blockSize);
    image.write(buffer.data(), blockSize);
    return static_cast<bool>(image);
}
