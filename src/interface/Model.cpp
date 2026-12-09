#include "interface/Model.h"

#include "interface/Theme.h"

#include <ftxui/screen/string.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace interface {
namespace {

constexpr int kMaxLogLines = 500;
constexpr int kProcessRowsPerPage = 8;

std::string Lower(std::string value) {
    for (char& ch : value)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return value;
}

std::vector<std::string> SplitLines(std::string_view text) {
    std::vector<std::string> lines;
    std::string current;
    for (const char ch : text) {
        if (ch == '\n') {
            lines.push_back(current);
            current.clear();
        } else if (ch != '\r') {
            current.push_back(ch);
        }
    }
    if (!current.empty()) lines.push_back(current);
    return lines;
}

FileEntry MakeDirectoryEntry(std::string name) {
    FileEntry entry;
    entry.name = std::move(name);
    entry.directory = true;
    entry.kind = "目录";
    entry.allocation = "索引";
    entry.blocks = "—";
    entry.access = "读写";
    entry.diskBlocks = 1;
    return entry;
}

FileEntry MakeProgramEntry(std::string name, int size, std::string blocks, std::string content) {
    FileEntry entry;
    entry.name = std::move(name);
    entry.kind = "程序";
    entry.size = size;
    entry.content = std::move(content);
    entry.allocation = "索引";
    entry.blocks = std::move(blocks);
    entry.access = "读写";
    entry.diskBlocks = 2;
    return entry;
}

FileEntry MakeTextEntry(std::string name, int size, std::string blocks, std::string content,
                        std::string access = "读写") {
    FileEntry entry;
    entry.name = std::move(name);
    entry.kind = "文本";
    entry.size = size;
    entry.content = std::move(content);
    entry.allocation = "链接";
    entry.blocks = std::move(blocks);
    entry.access = std::move(access);
    entry.diskBlocks = 3;
    return entry;
}

void AppendCpuSample(AppState& state, bool busy) {
    state.cpuBusyWindow.push_back(busy);
    if (state.cpuBusyWindow.size() > kCpuWindow) state.cpuBusyWindow.pop_front();
    state.cpuUsageHistory.push_back(CpuPercent(state));
    if (state.cpuUsageHistory.size() > kCpuWindow) state.cpuUsageHistory.pop_front();
}

void ClampScroll(AppState& state) {
    const auto visible = VisibleProcesses(state);
    const int maxScroll = std::max(0, static_cast<int>(visible.size()) - kProcessRowsPerPage);
    state.processScroll = std::clamp(state.processScroll, 0, maxScroll);
    const int position = VisibleProcessPosition(state);
    if (position < 0) return;
    if (position < state.processScroll) state.processScroll = position;
    if (position >= state.processScroll + kProcessRowsPerPage) {
        state.processScroll = position - kProcessRowsPerPage + 1;
    }
    state.processScroll = std::clamp(state.processScroll, 0, maxScroll);
}

void SelectProcess(AppState& state, int pid) {
    state.selectedPid = pid;
    state.processScroll = 0;
    ClampScroll(state);
}

} // namespace

const char* SchedulePolicyName(SchedulePolicy policy) {
    switch (policy) {
        case SchedulePolicy::Fcfs: return "FCFS";
        case SchedulePolicy::Sjf: return "SJF";
        case SchedulePolicy::Rr: return "RR";
        case SchedulePolicy::Priority: return "优先级";
    }
    return "RR";
}

const char* SchedulePolicyDetail(SchedulePolicy policy) {
    switch (policy) {
        case SchedulePolicy::Fcfs: return "先来先服务";
        case SchedulePolicy::Sjf: return "最短作业优先（内核未实现）";
        case SchedulePolicy::Rr: return "时间片轮转";
        case SchedulePolicy::Priority: return "优先级调度（内核未实现）";
    }
    return "时间片轮转";
}

AppState MakeDemoState() {
    AppState state;
    state.directories["/"] = {MakeDirectoryEntry("examples"), MakeDirectoryEntry("home"),
                              MakeDirectoryEntry("logs")};
    state.directories["/examples"] = {
        MakeProgramEntry("consumer.txt", 192, "[10, 11]", "P 1\nP 0\nACCESS 0\nV 0\nV 2\nJUMP 0"),
        MakeProgramEntry("producer.txt", 176, "[8, 9]", "P 2\nP 0\nWRITE 0 11\nV 0\nV 1\nJUMP 0"),
        MakeProgramEntry("fcfs_cpu.txt", 96, "[12]", "COMPUTE 3\nCOMPUTE 2\nCOMPUTE 4\nEXIT 0"),
        MakeProgramEntry("fcfs_io.txt", 112, "[13]", "COMPUTE 2\nIO 2\nCOMPUTE 1\nEXIT 0"),
        MakeTextEntry("README.txt", 384, "[14, 15, 16]",
                      "OSDesign 示例程序\n================\nproducer.txt  生产者\nconsumer.txt  "
                      "消费者\nfcfs_*.txt    调度演示"),
    };
    state.directories["/home"] = {MakeDirectoryEntry("student")};
    state.directories["/home/student"] = {
        MakeTextEntry("notes.txt", 96, "[20]", "OSDesign 实验记录", "只读")};
    state.directories["/logs"] = {MakeTextEntry("system.log", 160, "[21, 22]",
                                                "084 consumer READY → RUNNING\n085 producer "
                                                "P(empty) → 等待")};

    for (auto& file : state.directories["/examples"]) {
        if (file.kind != "程序") continue;
        std::ifstream input(std::string(OSDESIGN_EXAMPLES_DIR) + "/" + file.name);
        file.content.assign(std::istreambuf_iterator<char>(input), {});
        file.size = static_cast<int>(file.content.size());
    }
    ResetProcessSimulation(state, SchedulePolicy::Rr, 5);
    state.running = true;

    state.cwd = "/examples";
    state.selectedFile = 2; // ../、consumer.txt、producer.txt，对应设计稿的默认选中项
    state.explorerPane = 1;
    state.terminalPwd = "/home/student";
    SyncLocationSelection(state);
    return state;
}

void AppendLog(AppState& state, int pid, std::string message) {
    LogEntry entry;
    entry.tick = state.tick;
    if (pid != 0) {
        if (const ProcessInfo* process = FindProcess(state, pid)) entry.process = process->name;
    }
    entry.message = std::move(message);
    state.logs.push_back(std::move(entry));
    if (static_cast<int>(state.logs.size()) > kMaxLogLines) {
        state.logs.erase(state.logs.begin(),
                         state.logs.begin() + (state.logs.size() - kMaxLogLines));
    }
}

void SyncKernelState(AppState& state) {
    state.tick = state.kernel->tick();
    state.memoryUsedUnits = state.kernel->memoryUsed();
    for (const auto& [pid, entry] : state.kernel->entries()) {
        auto* process = FindProcess(state, pid);
        if (!process) {
            state.processes.emplace_back();
            process = &state.processes.back();
            process->pid = pid;
            process->cpuWindow.assign(state.cpuBusyWindow.size(), false);
        }
        const auto& pcb = *entry.process.pcb;
        process->name = pcb.name;
        process->ppid = pcb.ppid;
        process->priority = pcb.priority;
        process->path = entry.path;
        process->cpuTime = pcb.CPUTime;
        process->pc = static_cast<int>(pcb.programCounter);
        process->instructionRemainingTicks = pcb.instructionRemainingTicks;
        process->ioRemainingTicks = pcb.ioRemainingTicks;
        process->exitCode = pcb.exitCode;
        process->lastReadValue = pcb.lastReadValue;
        process->memoryUnits = state.kernel->memoryUsed(pid);
        process->waitReason = "—";
        switch (pcb.state) {
            case PCB::RUNNING: process->state = "运行"; break;
            case PCB::READY: process->state = "就绪"; break;
            case PCB::BLOCK:
                process->state = entry.suspended ? "挂起" : "等待";
                process->waitReason = entry.suspended ? "用户挂起" : pcb.IOtag ? "I/O" : "信号量";
                break;
            case PCB::END: process->state = "结束"; break;
            default: process->state = "创建"; break;
        }
    }
    for (auto& event : state.kernel->TakeEvents()) {
        AppendLog(state, event.pid, std::move(event.message));
        state.logs.back().tick = event.tick;
    }
}

void AdvanceTick(AppState& state) {
    const int busyPid = state.kernel->Step(state.policy == SchedulePolicy::Rr, state.timeQuantum);
    SyncKernelState(state);
    for (auto& process : state.processes) {
        process.cpuWindow.push_back(process.pid == busyPid);
        if (process.cpuWindow.size() > kCpuWindow) process.cpuWindow.pop_front();
    }
    AppendCpuSample(state, busyPid != 0);
}

void ResetProcessSimulation(AppState& state, SchedulePolicy policy, int quantum) {
    state.kernel = std::make_unique<KernelSession>();
    state.tick = 0;
    state.running = false;
    state.policy = policy;
    state.timeQuantum = std::clamp(quantum, 1, 20);
    state.cpuBusyWindow.clear();
    state.cpuUsageHistory.clear();
    state.processes.clear();
    state.memoryUsedUnits = 0;
    state.selectedPid = 0;
    state.processScroll = 0;
    state.processFilter.clear();
    state.processSearch = false;
    state.logs.clear();
    for (const auto& [name, file] :
         std::vector<std::pair<std::string, std::string>>{{"producer", "producer.txt"},
                                                          {"consumer", "consumer.txt"},
                                                          {"worker_a", "fcfs_cpu.txt"},
                                                          {"worker_b", "fcfs_io.txt"}}) {
        std::string error;
        if (!AddProcess(state, name, "/examples/" + file, error)) AppendLog(state, 0, error);
    }
    if (!state.processes.empty()) state.selectedPid = state.processes.front().pid;
    AppendLog(state, 0,
              std::string("调度策略：") + SchedulePolicyName(policy) +
                  "，时间片=" + std::to_string(state.timeQuantum) + "；实验已重置");
}

double CpuPercent(const AppState& state) {
    if (state.cpuBusyWindow.empty()) return 0.0;
    const auto busy = std::count(state.cpuBusyWindow.begin(), state.cpuBusyWindow.end(), true);
    return 100.0 * static_cast<double>(busy) / static_cast<double>(state.cpuBusyWindow.size());
}

double ProcessCpuPercent(const ProcessInfo& process) {
    if (process.cpuWindow.empty()) return 0.0;
    const auto busy = std::count(process.cpuWindow.begin(), process.cpuWindow.end(), true);
    return 100.0 * static_cast<double>(busy) / static_cast<double>(process.cpuWindow.size());
}

double MemoryPercent(const AppState& state) {
    if (state.memoryTotalUnits <= 0) return 0.0;
    return 100.0 * static_cast<double>(state.memoryUsedUnits) /
           static_cast<double>(state.memoryTotalUnits);
}

std::string PercentText(double percent, int decimals) {
    const double scale = std::pow(10.0, decimals);
    const double value = std::floor(percent * scale + 1e-9) / scale;
    std::ostringstream stream;
    stream.setf(std::ios::fixed);
    stream.precision(decimals);
    stream << value << "%";
    return stream.str();
}

ProcessInfo* FindProcess(AppState& state, int pid) {
    for (ProcessInfo& process : state.processes) {
        if (process.pid == pid) return &process;
    }
    return nullptr;
}

const ProcessInfo* FindProcess(const AppState& state, int pid) {
    for (const ProcessInfo& process : state.processes) {
        if (process.pid == pid) return &process;
    }
    return nullptr;
}

ProcessInfo* SelectedProcess(AppState& state) {
    return FindProcess(state, state.selectedPid);
}

const ProcessInfo* SelectedProcess(const AppState& state) {
    return FindProcess(state, state.selectedPid);
}

bool MatchesProcessFilter(const ProcessInfo& process, std::string_view filter) {
    if (filter.empty()) return true;
    const std::string query = Lower(std::string(filter));
    if (Lower(process.name).find(query) != std::string::npos) return true;
    return std::to_string(process.pid).find(query) != std::string::npos;
}

std::vector<const ProcessInfo*> VisibleProcesses(const AppState& state) {
    std::vector<const ProcessInfo*> visible;
    for (const ProcessInfo& process : state.processes) {
        if (MatchesProcessFilter(process, state.processFilter)) visible.push_back(&process);
    }
    std::sort(visible.begin(), visible.end(), [&state](const auto* left, const auto* right) {
        return state.processSortDescending ? left->pid > right->pid : left->pid < right->pid;
    });
    return visible;
}

int VisibleProcessPosition(const AppState& state) {
    const auto visible = VisibleProcesses(state);
    for (int index = 0; index < static_cast<int>(visible.size()); ++index) {
        if (visible[static_cast<std::size_t>(index)]->pid == state.selectedPid) return index;
    }
    return -1;
}

ProcessInfo* AddProcess(AppState& state, std::string name, std::string path, std::string& error) {
    const auto* file = FindFile(state, path);
    if (!file || file->directory || file->kind != "程序") {
        error = "程序文件不存在或类型错误";
        return nullptr;
    }
    const int pid = state.kernel->Create(name, path, file->content, error);
    if (!pid) return nullptr;
    SyncKernelState(state);
    state.processFilter.clear();
    state.processSearch = false;
    SelectProcess(state, pid);
    return FindProcess(state, pid);
}

void RemoveProcess(AppState& state, int pid) {
    auto iterator = std::find_if(state.processes.begin(), state.processes.end(),
                                 [pid](const ProcessInfo& process) { return process.pid == pid; });
    if (iterator == state.processes.end()) return;
    AppendLog(state, pid, iterator->state + " → END；进程已结束");
    const int position = static_cast<int>(std::distance(state.processes.begin(), iterator));
    state.kernel->Remove(pid);
    SyncKernelState(state);
    state.processes.erase(iterator);
    if (state.selectedPid == pid) {
        if (state.processes.empty()) {
            state.selectedPid = 0;
        } else {
            const int next = std::clamp(position, 0, static_cast<int>(state.processes.size()) - 1);
            SelectProcess(state, state.processes[static_cast<std::size_t>(next)].pid);
        }
    }
    ClampScroll(state);
}

void MoveProcessSelection(AppState& state, int delta) {
    const auto visible = VisibleProcesses(state);
    if (visible.empty()) {
        state.selectedPid = 0;
        return;
    }
    int position = VisibleProcessPosition(state);
    if (position < 0) position = 0;
    position = std::clamp(position + delta, 0, static_cast<int>(visible.size()) - 1);
    state.selectedPid = visible[static_cast<std::size_t>(position)]->pid;
    ClampScroll(state);
}

std::string JoinPath(std::string_view parent, std::string_view name) {
    if (name.empty()) return std::string(parent);
    if (parent.empty() || parent == "/") return "/" + std::string(name);
    return std::string(parent) + "/" + std::string(name);
}

std::string ParentPath(std::string_view path) {
    if (path.empty() || path == "/") return "/";
    const std::size_t slash = path.rfind('/');
    if (slash == std::string_view::npos) return "/";
    if (slash == 0) return "/";
    return std::string(path.substr(0, slash));
}

std::string BaseName(std::string_view path) {
    if (path.empty() || path == "/") return "/";
    const std::size_t slash = path.rfind('/');
    if (slash == std::string_view::npos) return std::string(path);
    return std::string(path.substr(slash + 1));
}

std::string NormalizePath(std::string_view base, std::string_view input) {
    std::string path(input);
    if (path.empty()) path = std::string(base);
    if (path == "~") path = "/home/student";
    if (path.rfind("~/", 0) == 0) path = "/home/student" + path.substr(1);
    if (path.empty() || path.front() != '/') path = JoinPath(base, path);

    std::vector<std::string> parts;
    std::istringstream stream(path);
    std::string token;
    while (std::getline(stream, token, '/')) {
        if (token.empty() || token == ".") continue;
        if (token == "..") {
            if (!parts.empty()) parts.pop_back();
            continue;
        }
        parts.push_back(token);
    }
    std::string result = "/";
    for (std::size_t index = 0; index < parts.size(); ++index) {
        if (index > 0) result += "/";
        result += parts[index];
    }
    return result;
}

const std::vector<FileEntry>& DirectoryEntries(const AppState& state, std::string_view path) {
    static const std::vector<FileEntry> empty;
    const auto iterator = state.directories.find(std::string(path));
    return iterator == state.directories.end() ? empty : iterator->second;
}

FileEntry* FindFile(AppState& state, std::string_view path) {
    if (path.empty() || path == "/") return nullptr;
    const std::string parent = ParentPath(path);
    const std::string name = BaseName(path);
    auto iterator = state.directories.find(parent);
    if (iterator == state.directories.end()) return nullptr;
    for (FileEntry& entry : iterator->second) {
        if (entry.name == name) return &entry;
    }
    return nullptr;
}

const FileEntry* FindFile(const AppState& state, std::string_view path) {
    if (path.empty() || path == "/") return nullptr;
    const std::string parent = ParentPath(path);
    const std::string name = BaseName(path);
    const auto iterator = state.directories.find(parent);
    if (iterator == state.directories.end()) return nullptr;
    for (const FileEntry& entry : iterator->second) {
        if (entry.name == name) return &entry;
    }
    return nullptr;
}

FileEntry* SelectedFile(AppState& state) {
    if (state.selectedFile <= 0) return nullptr;
    auto iterator = state.directories.find(state.cwd);
    if (iterator == state.directories.end()) return nullptr;
    const int index = state.selectedFile - 1;
    if (index >= static_cast<int>(iterator->second.size())) return nullptr;
    return &iterator->second[static_cast<std::size_t>(index)];
}

const FileEntry* SelectedFile(const AppState& state) {
    if (state.selectedFile <= 0) return nullptr;
    const auto iterator = state.directories.find(state.cwd);
    if (iterator == state.directories.end()) return nullptr;
    const int index = state.selectedFile - 1;
    if (index >= static_cast<int>(iterator->second.size())) return nullptr;
    return &iterator->second[static_cast<std::size_t>(index)];
}

bool CreateFile(AppState& state, std::string_view directory, std::string name, bool directoryEntry,
                std::string& error) {
    if (name.empty()) {
        error = "名称不能为空";
        return false;
    }
    if (name.size() > 14) {
        error = "名称最多 14 个字符";
        return false;
    }
    if (name.find('/') != std::string::npos || name == "." || name == "..") {
        error = "名称不能包含 / 或为 . / ..";
        return false;
    }
    auto iterator = state.directories.find(std::string(directory));
    if (iterator == state.directories.end()) {
        error = "目录不存在";
        return false;
    }
    for (const FileEntry& entry : iterator->second) {
        if (entry.name == name) {
            error = "同名项目已存在";
            return false;
        }
    }

    FileEntry entry;
    if (directoryEntry) {
        entry = MakeDirectoryEntry(name);
    } else {
        entry = MakeTextEntry(name, 0, "[" + std::to_string(state.diskUsedBlocks) + "]", "");
        entry.diskBlocks = 1;
    }
    state.diskUsedBlocks += entry.diskBlocks;
    iterator->second.push_back(entry);
    if (directoryEntry) state.directories[JoinPath(directory, name)] = {};
    state.selectedFile = static_cast<int>(iterator->second.size());
    state.explorerNotice = (directoryEntry ? "已创建目录 " : "已创建文件 ") + name;
    return true;
}

bool DeleteFile(AppState& state, std::string_view path, std::string& error) {
    if (path.empty() || path == "/") {
        error = "不能删除根目录";
        return false;
    }
    FileEntry* entry = FindFile(state, path);
    if (entry == nullptr) {
        error = "项目不存在";
        return false;
    }
    if (entry->directory) {
        const std::string full = std::string(path);
        const auto directory = state.directories.find(full);
        if (directory != state.directories.end() && !directory->second.empty()) {
            error = "目录非空，无法删除";
            return false;
        }
    }

    const std::string parent = ParentPath(path);
    const std::string name = BaseName(path);
    auto iterator = state.directories.find(parent);
    if (iterator == state.directories.end()) {
        error = "父目录不存在";
        return false;
    }
    const int blocks = entry->diskBlocks;
    const bool wasDirectory = entry->directory;
    auto& entries = iterator->second;
    entries.erase(std::remove_if(entries.begin(), entries.end(),
                                 [&name](const FileEntry& item) { return item.name == name; }),
                  entries.end());
    if (wasDirectory) state.directories.erase(std::string(path));
    state.diskUsedBlocks = std::max(0, state.diskUsedBlocks - blocks);
    state.explorerNotice = "已删除 " + name;
    if (state.cwd == path || state.cwd.rfind(std::string(path) + "/", 0) == 0) {
        SetCwd(state, "/");
    }
    state.selectedFile = std::clamp(state.selectedFile, 0, static_cast<int>(entries.size()));
    return true;
}

void SaveFileContent(AppState& state, std::string_view path,
                     const std::vector<std::string>& lines) {
    FileEntry* entry = FindFile(state, path);
    if (entry == nullptr || entry->directory) return;
    std::string content;
    for (std::size_t index = 0; index < lines.size(); ++index) {
        if (index > 0) content += '\n';
        content += lines[index];
    }
    const int blocks = std::max(1, (static_cast<int>(content.size()) + state.diskBlockSize - 1) /
                                       state.diskBlockSize);
    state.diskUsedBlocks = std::max(0, state.diskUsedBlocks + blocks - entry->diskBlocks);
    entry->diskBlocks = blocks;
    entry->blocks = "[" + std::to_string(state.diskUsedBlocks) + "]";
    entry->size = static_cast<int>(content.size());
    entry->content = std::move(content);
}

std::vector<std::pair<std::string, int>> FlattenDirectories(const AppState& state) {
    std::vector<std::pair<std::string, int>> rows;
    std::function<void(const std::string&, int)> visit = [&](const std::string& path, int depth) {
        rows.emplace_back(path, depth);
        const auto& entries = DirectoryEntries(state, path);
        for (const FileEntry& entry : entries) {
            if (!entry.directory) continue;
            visit(JoinPath(path, entry.name), depth + 1);
        }
    };
    if (state.directories.find("/") != state.directories.end()) visit("/", 0);
    return rows;
}

int LocationIndexOfPath(const AppState& state, std::string_view path) {
    const auto rows = FlattenDirectories(state);
    for (int index = 0; index < static_cast<int>(rows.size()); ++index) {
        if (rows[static_cast<std::size_t>(index)].first == path) return index;
    }
    return -1;
}

void SyncLocationSelection(AppState& state) {
    const int index = LocationIndexOfPath(state, state.cwd);
    state.selectedLocation = std::max(index, 0);
}

void SetCwd(AppState& state, std::string_view path) {
    const std::string normalized = NormalizePath("/", path);
    if (state.directories.find(normalized) == state.directories.end()) return;
    state.cwd = normalized;
    state.selectedFile = 0;
    state.explorerNotice.clear();
    SyncLocationSelection(state);
}

std::string FormatSize(int bytes) {
    if (bytes < 1024) return std::to_string(bytes) + " B";
    std::ostringstream stream;
    stream.setf(std::ios::fixed);
    stream.precision(1);
    stream << (static_cast<double>(bytes) / 1024.0) << " KiB";
    return stream.str();
}

std::string FormatDiskUsage(int blocks, int blockSize) {
    const int bytes = blocks * blockSize;
    if (bytes % 1024 == 0) return std::to_string(bytes / 1024) + " KiB";
    std::ostringstream stream;
    stream.setf(std::ios::fixed);
    stream.precision(1);
    stream << (static_cast<double>(bytes) / 1024.0) << " KiB";
    return stream.str();
}

std::string PadNumber(int value, int width) {
    std::ostringstream stream;
    stream.width(width);
    stream.fill('0');
    stream << value;
    return stream.str();
}

std::string ShortenText(std::string_view text, int width) {
    if (width <= 0) return {};
    if (theme::TextWidth(text) <= width) return std::string(text);
    std::string result;
    int used = 0;
    for (const std::string& glyph : ftxui::Utf8ToGlyphs(text)) {
        const int glyphWidth = ftxui::string_width(glyph);
        if (used + glyphWidth > width - 1) break;
        result += glyph;
        used += glyphWidth;
    }
    result += "…";
    return result;
}

} // namespace interface
