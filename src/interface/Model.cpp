#include "interface/Model.h"

#include "interface/Theme.h"

#include <ftxui/screen/string.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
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

std::vector<bool> MakeBusyPattern() {
    std::vector<bool> busy(kCpuWindow, false);
    for (int index = 0; index < kCpuWindow; ++index) {
        busy[static_cast<std::size_t>(index)] = ((index * 37 + 11) % 100) < 77;
    }
    int count = static_cast<int>(std::count(busy.begin(), busy.end(), true));
    for (int index = kCpuWindow - 1; count > 46 && index >= 0; --index) {
        if (busy[static_cast<std::size_t>(index)]) {
            busy[static_cast<std::size_t>(index)] = false;
            --count;
        }
    }
    for (int index = 0; count < 46 && index < kCpuWindow; ++index) {
        if (!busy[static_cast<std::size_t>(index)]) {
            busy[static_cast<std::size_t>(index)] = true;
            ++count;
        }
    }
    return busy;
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
        case SchedulePolicy::Sjf: return "最短作业优先";
        case SchedulePolicy::Rr: return "时间片轮转";
        case SchedulePolicy::Priority: return "优先级调度";
    }
    return "时间片轮转";
}

AppState MakeDemoState() {
    AppState state;
    state.tick = 84;
    state.running = true;
    state.policy = SchedulePolicy::Rr;
    state.timeQuantum = 5;
    state.memoryUsedUnits = 10;
    state.memoryTotalUnits = 16;
    state.diskUsedBlocks = 24;

    const std::vector<bool> busy = MakeBusyPattern();
    for (bool sample : busy)
        AppendCpuSample(state, sample);
    std::vector<int> busyPositions;
    for (int index = 0; index < kCpuWindow; ++index) {
        if (busy[static_cast<std::size_t>(index)]) busyPositions.push_back(index);
    }

    ProcessInfo producer;
    producer.pid = 101;
    producer.ppid = 100;
    producer.name = "producer";
    producer.state = "等待";
    producer.cpuTime = 18;
    producer.memoryKiB = 128;
    producer.pc = 0;
    producer.path = "/examples/producer.txt";
    producer.waitReason = "信号量 empty";
    producer.priority = 2;
    producer.threads = {{1, "等待", 0, 4}};

    ProcessInfo consumer;
    consumer.pid = 102;
    consumer.ppid = 100;
    consumer.name = "consumer";
    consumer.state = "运行";
    consumer.cpuTime = 22;
    consumer.memoryKiB = 192;
    consumer.pc = 2;
    consumer.path = "/examples/consumer.txt";
    consumer.waitReason = "—";
    consumer.priority = 1;
    consumer.threads = {{1, "运行", 2, 8}, {2, "就绪", 0, 5}, {3, "就绪", 1, 3}};

    ProcessInfo workerA;
    workerA.pid = 103;
    workerA.ppid = 100;
    workerA.name = "worker_a";
    workerA.state = "就绪";
    workerA.cpuTime = 6;
    workerA.memoryKiB = 128;
    workerA.pc = 4;
    workerA.path = "/examples/fcfs_cpu.txt";
    workerA.waitReason = "—";
    workerA.priority = 3;
    workerA.threads = {{1, "就绪", 4, 6}, {2, "就绪", 0, 0}};

    ProcessInfo workerB;
    workerB.pid = 104;
    workerB.ppid = 100;
    workerB.name = "worker_b";
    workerB.state = "就绪";
    workerB.cpuTime = 4;
    workerB.memoryKiB = 128;
    workerB.pc = 3;
    workerB.path = "/examples/fcfs_io.txt";
    workerB.waitReason = "—";
    workerB.priority = 4;
    workerB.threads = {{1, "就绪", 3, 4}, {2, "就绪", 0, 0}};

    ProcessInfo logger;
    logger.pid = 105;
    logger.ppid = 100;
    logger.name = "logger";
    logger.state = "挂起";
    logger.cpuTime = 0;
    logger.memoryKiB = 64;
    logger.pc = 0;
    logger.path = "/logs/system.log";
    logger.waitReason = "用户挂起";
    logger.priority = 5;
    logger.threads = {{1, "挂起", 0, 0}};

    state.processes = {producer, consumer, workerA, workerB, logger};
    for (ProcessInfo& process : state.processes)
        process.cpuWindow.assign(kCpuWindow, false);

    int cursor = 0;
    auto fillWindow = [&](ProcessInfo& process, int busyTicks) {
        for (int count = 0; count < busyTicks && cursor < static_cast<int>(busyPositions.size());
             ++count, ++cursor) {
            process.cpuWindow[static_cast<std::size_t>(busyPositions[cursor])] = true;
        }
    };
    fillWindow(state.processes[1], 31); // consumer
    fillWindow(state.processes[2], 9); // worker_a
    fillWindow(state.processes[3], 6); // worker_b
    state.selectedPid = 101;

    state.logs = {
        {83, "producer", "P(empty) → 等待；缓冲区已满"},
        {84, "consumer", "READY → RUNNING；准备读取 buffer_0"},
    };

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

void AdvanceTick(AppState& state) {
    ++state.tick;
    // 用确定性的忙闲序列模拟单核 tick，保证暂停后继续运行仍可复现。
    const bool scheduled = (state.tick % 11 != 4) && (state.tick % 17 != 9);

    ProcessInfo* runner = nullptr;
    for (ProcessInfo& process : state.processes) {
        if (process.state == "运行") {
            runner = &process;
            break;
        }
    }
    if (scheduled) {
        if (runner == nullptr) {
            for (ProcessInfo& process : state.processes) {
                if (process.state == "就绪") {
                    process.state = "运行";
                    runner = &process;
                    AppendLog(state, process.pid, "READY → RUNNING；已调度");
                    break;
                }
            }
        }
        if (runner != nullptr) {
            ++runner->cpuTime;
            runner->pc = (runner->pc + 1) % 16;
        }
    } else if (runner != nullptr) {
        runner->state = "就绪";
        AppendLog(state, runner->pid, "RUNNING → READY；时间片用完");
        runner = nullptr;
    }

    const bool busy = scheduled && runner != nullptr;
    for (ProcessInfo& process : state.processes) {
        process.cpuWindow.push_back(&process == runner && busy);
        while (static_cast<int>(process.cpuWindow.size()) > kCpuWindow) {
            process.cpuWindow.pop_front();
        }
    }
    AppendCpuSample(state, busy);
}

void ResetProcessSimulation(AppState& state, SchedulePolicy policy, int quantum) {
    const AppState demo = MakeDemoState();
    state.tick = 0;
    state.running = false;
    state.policy = policy;
    state.timeQuantum = std::clamp(quantum, 1, 20);
    state.cpuBusyWindow.clear();
    state.cpuUsageHistory.clear();
    state.processes = demo.processes;
    for (ProcessInfo& process : state.processes)
        process.cpuWindow.clear();
    state.selectedPid = demo.selectedPid;
    state.processScroll = 0;
    state.processFilter.clear();
    state.processSearch = false;
    state.logs.clear();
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

ProcessInfo& AddProcess(AppState& state, std::string name, std::string path) {
    int nextPid = 1;
    for (const ProcessInfo& process : state.processes)
        nextPid = std::max(nextPid, process.pid + 1);

    ProcessInfo process;
    process.pid = nextPid;
    process.ppid = 100;
    process.name = name.empty() ? "process_" + std::to_string(nextPid) : std::move(name);
    process.state = "就绪";
    process.cpuTime = 0;
    process.memoryKiB = 64;
    process.pc = 0;
    process.path = std::move(path);
    process.waitReason = "—";
    process.priority = 3;
    process.cpuWindow.assign(kCpuWindow, false);
    process.threads = {{1, "就绪", 0, 0}};

    state.processes.push_back(process);
    state.processFilter.clear();
    state.processSearch = false;
    SelectProcess(state, process.pid);
    AppendLog(state, process.pid, "CREATING → READY；已载入 " + process.name);
    return state.processes.back();
}

void RemoveProcess(AppState& state, int pid) {
    auto iterator = std::find_if(state.processes.begin(), state.processes.end(),
                                 [pid](const ProcessInfo& process) { return process.pid == pid; });
    if (iterator == state.processes.end()) return;
    AppendLog(state, pid, iterator->state + " → END；进程已结束");
    const int position = static_cast<int>(std::distance(state.processes.begin(), iterator));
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
