#include "kernel/disk/Disk.h"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <vector>

namespace {
std::vector<char> readImage(const std::filesystem::path& path) {
    std::ifstream image(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(image), std::istreambuf_iterator<char>()};
}
} // namespace

int main() {
    try {
        Disk disk;
        const std::filesystem::path path{Disk::imagePath()};
        if (path.filename() != "disk.img" || path.parent_path().filename() != "disk") {
            throw std::runtime_error("磁盘映像应位于 disk 目录下的 disk.img");
        }

        if (!disk.createImage() || !std::filesystem::exists(path)) {
            throw std::runtime_error("创建磁盘映像失败");
        }
        if (std::filesystem::file_size(path) != static_cast<std::uintmax_t>(Disk::imageBytes)) {
            throw std::runtime_error("磁盘映像大小应为 64 块 × 1024 字节");
        }
        const std::vector<char> content = readImage(path);
        if (static_cast<int>(content.size()) != Disk::imageBytes) {
            throw std::runtime_error("读回的磁盘映像长度不符");
        }
        for (const char byte : content) {
            if (byte != 0) {
                throw std::runtime_error("新磁盘映像的块内容应全为零");
            }
        }

        {
            std::ofstream dirty(path, std::ios::binary | std::ios::trunc);
            dirty << "stale";
        }
        if (!disk.createImage() ||
            readImage(path).size() != static_cast<std::size_t>(Disk::imageBytes)) {
            throw std::runtime_error("重复创建应截断并重写整个映像");
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
