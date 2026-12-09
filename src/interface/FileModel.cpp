#include "interface/Model.h"
#include <algorithm>
#include <functional>
#include <sstream>

namespace interface {

const char* FileStatusText(FileSystem::Status status) {
    switch (status) {
        case FileSystem::Status::Ok: return "Ok";
        case FileSystem::Status::NotFound: return "NotFound";
        case FileSystem::Status::Exists: return "Exists";
        case FileSystem::Status::NotDirectory: return "NotDirectory";
        case FileSystem::Status::IsDirectory: return "IsDirectory";
        case FileSystem::Status::NotEmpty: return "NotEmpty";
        case FileSystem::Status::NoSpace: return "NoSpace";
        case FileSystem::Status::NotEnoughContiguous: return "NotEnoughContiguous";
        case FileSystem::Status::NameTooLong: return "NameTooLong";
        case FileSystem::Status::InvalidName: return "InvalidName";
        case FileSystem::Status::PermissionDenied: return "PermissionDenied";
        case FileSystem::Status::TooManyOpen: return "TooManyOpen";
        case FileSystem::Status::NotOpen: return "NotOpen";
        case FileSystem::Status::BadHandle: return "BadHandle";
        case FileSystem::Status::IsOpen: return "IsOpen";
        case FileSystem::Status::NotRecordFile: return "NotRecordFile";
        case FileSystem::Status::RecordSizeMismatch: return "RecordSizeMismatch";
        case FileSystem::Status::IndexFull: return "IndexFull";
        case FileSystem::Status::LinkLoop: return "LinkLoop";
    }
    return "Unknown";
}

const char* FileAllocationText(FileAllocation method) {
    switch (method) {
        case FileAllocation::Contiguous: return "contiguous";
        case FileAllocation::Linked: return "linked";
        case FileAllocation::Indexed: return "indexed";
    }
    return "unknown";
}

FileSystem::Status ReadFileContent(AppState& state, const std::string& path, std::string& content) {
    FCB* handle = nullptr;
    auto status = state.files->open(path, nullptr, true, false, handle);
    if (status != FileSystem::Status::Ok) return status;
    status =
        state.files->read(handle, 0, FileSystem::BLOCK_SIZE * FileSystem::BLOCK_COUNT, content);
    state.files->close(handle, nullptr);
    return status;
}

FileSystem::Status WriteFileContent(AppState& state, const std::string& path,
                                    std::string_view content, std::size_t offset, bool truncate) {
    FCB* handle = nullptr;
    auto status = state.files->open(path, nullptr, false, true, handle);
    if (status != FileSystem::Status::Ok) return status;
    if (truncate) status = state.files->truncate(handle, 0);
    if (status == FileSystem::Status::Ok) status = state.files->seek(handle, 0, offset);
    if (status == FileSystem::Status::Ok) status = state.files->write(handle, 0, content);
    state.files->close(handle, nullptr);
    return status;
}

void RefreshFileState(AppState& state) {
    state.directories.clear();
    std::function<void(const std::string&)> visit = [&](const std::string& path) {
        std::vector<FileSystem::DirEntry> children;
        if (state.files->list(path, 0, children) != FileSystem::Status::Ok) return;
        auto& entries = state.directories[path];
        for (const auto& child : children) {
            if (child.name == "." || child.name == "..") continue;
            FileSystem::Stat info;
            if (state.files->statInode(child.ino, info) != FileSystem::Status::Ok) continue;
            FileEntry entry;
            entry.name = child.name;
            entry.directory = info.type == FileType::Directory;
            entry.size = info.size;
            entry.allocation = FileAllocationText(info.method);
            if (info.method == FileAllocation::Contiguous)
                entry.blocks = "起始 " + std::to_string(info.start) + "，共 " +
                               std::to_string(info.blockCount) + " 块";
            else if (info.method == FileAllocation::Linked)
                entry.blocks = "链首 " + std::to_string(info.start);
            else
                entry.blocks = "索引块 " + std::to_string(info.indexBlock);
            entry.access =
                "权限 " + std::to_string(info.ownerMode) + "/" + std::to_string(info.otherMode);
            const auto fullPath = JoinPath(path, child.name);
            entry.kind = entry.directory ? "目录" : "文本";
            if (!entry.directory) {
                ReadFileContent(state, fullPath, entry.content);
                // 程序是普通文件；可执行标签取决于现有指令解析器能否加载当前内容。
                Process program;
                Core parser;
                std::istringstream input(entry.content);
                if (parser.loadProgram(&program, input) == Core::SUCCESS) entry.kind = "程序";
            }
            entries.push_back(std::move(entry));
            if (info.type == FileType::Directory) visit(fullPath);
        }
    };
    visit("/");
    state.diskUsedBlocks = (FileSystem::BLOCK_COUNT - state.files->freeBlocks());
    if (!state.directories.contains(state.cwd)) state.cwd = "/";
    if (!state.directories.contains(state.terminalPwd)) state.terminalPwd = "/";
    state.selectedFile = std::clamp(state.selectedFile, 0,
                                    static_cast<int>(DirectoryEntries(state, state.cwd).size()));
    SyncLocationSelection(state);
}

bool CreateFile(AppState& state, std::string_view directory, std::string name, bool directoryEntry,
                std::string& error) {
    // 名称字段只接受一个目录项；路径解析和容量检查交给文件系统。
    if (name.empty() || name.find('/') != std::string::npos) {
        error = "名称不能为空或包含 /";
        return false;
    }
    const auto path = JoinPath(directory, name);
    const auto status = directoryEntry ? state.files->mkdir(path, 0)
                                       : state.files->create(path, 0, state.defaultFileAllocation);
    RefreshFileState(state);
    if (status != FileSystem::Status::Ok) {
        error = FileStatusText(status);
        return false;
    }
    const auto& entries = DirectoryEntries(state, directory);
    for (std::size_t i = 0; i < entries.size(); ++i)
        if (entries[i].name == name) state.selectedFile = static_cast<int>(i) + 1;
    state.explorerNotice = (directoryEntry ? "已创建目录 " : "已创建文件 ") + name;
    return true;
}

bool DeleteFile(AppState& state, std::string_view path, std::string& error) {
    FileSystem::Stat info;
    const std::string full(path);
    auto status = state.files->stat(full, 0, info);
    if (status == FileSystem::Status::Ok)
        status = info.type == FileType::Directory ? state.files->rmdir(full, 0)
                                                  : state.files->unlink(full, 0);
    RefreshFileState(state);
    if (status != FileSystem::Status::Ok) {
        error = FileStatusText(status);
        return false;
    }
    state.explorerNotice = "已删除 " + BaseName(path);
    return true;
}

bool SaveFileContent(AppState& state, std::string_view path, const std::vector<std::string>& lines,
                     std::string& error) {
    std::string content;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        if (i) content += '\n';
        content += lines[i];
    }
    FileSystem::Stat info;
    auto status = state.files->stat(std::string(path), 0, info);
    if (status == FileSystem::Status::Ok) {
        // 缩短内容所需空间不超过原文件；扩写直接交给内核，失败时不预先清空旧内容。
        status = WriteFileContent(state, std::string(path), content, 0,
                                  content.size() < static_cast<std::size_t>(info.size));
    }
    RefreshFileState(state);
    if (status != FileSystem::Status::Ok) {
        error = FileStatusText(status);
        return false;
    }
    return true;
}

} // namespace interface
