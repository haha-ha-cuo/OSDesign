#include "interface/Model.h"

#include "interface/Theme.h"
#include "scenarios/ModuleDemo.h"

#include <ftxui/screen/string.hpp>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <functional>
#include <numeric>
#include <sstream>
#include <stdexcept>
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

void AppendCpuSample(AppState& state, const KernelSession::CpuSample& sample) {
    int used = 0;
    for (int i = 0; i < state.kernel->cpuCount(); ++i) {
        auto& window = state.coreBusy[i];
        auto& history = state.coreHistory[i];
        used += sample[i] != 0;
        window.push_back(sample[i] != 0);
        if (window.size() > kCpuWindow) window.pop_front();
        history.push_back(100.0 * std::count(window.begin(), window.end(), true) / window.size());
        if (history.size() > kCpuWindow) history.pop_front();
    }
    const double busy = static_cast<double>(used) / state.kernel->cpuCount();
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
    auto check = [](FileSystem::Status status) {
        if (status != FileSystem::Status::Ok) throw std::runtime_error(FileStatusText(status));
    };
    for (const auto* path : {"/examples", "/home", "/home/student", "/logs"})
        check(state.files->mkdir(path, 0));
    for (const auto* name :
         {"consumer.txt", "producer.txt", "fcfs_cpu.txt", "fcfs_io.txt", "task_a.txt", "task_b.txt",
          "threads.txt", "multi_cpu.txt", "multi_io.txt"}) {
        std::ifstream input(std::string(OSDESIGN_EXAMPLES_DIR) + "/" + name);
        if (!input) throw std::runtime_error(std::string("无法读取示例：") + name);
        const std::string content(std::istreambuf_iterator<char>(input), {});
        const std::string path = std::string("/examples/") + name;
        check(state.files->create(path, 0));
        check(WriteFileContent(state, path, content));
    }
    check(state.files->create("/examples/README.txt", 0));
    check(
        WriteFileContent(state, "/examples/README.txt",
                         "OSDesign 示例程序\n程序内容由内核指令解析器加载。\n"
                         "多进程测试可在终端依次运行\n"
                         "run /examples/multi_cpu.txt\n"
                         "run /examples/multi_io.txt\n"
                         "两个进程分别启动 3 个和 2 个线程，通过 P 0 和 V 0 互斥访问共享区 10。"));
    check(state.files->create("/home/student/notes.txt", 0));
    check(WriteFileContent(state, "/home/student/notes.txt", "OSDesign 实验记录"));
    check(state.files->chmod("/home/student/notes.txt", 0, 4, 4));
    RefreshFileState(state);
    ResetProcessSimulation(state, state.policy, state.timeQuantum);
    state.running = true;

    state.cwd = "/examples";
    // 按名称选择设计稿的默认文件，避免依赖内核目录项的遍历顺序。
    const auto& entries = DirectoryEntries(state, state.cwd);
    for (std::size_t index = 0; index < entries.size(); ++index)
        if (entries[index].name == "producer.txt") state.selectedFile = static_cast<int>(index) + 1;
    state.explorerPane = 1;
    SyncLocationSelection(state);
    return state;
}

static void AppendEvent(AppState& state, KernelSession::Event event) {
    LogEntry entry;
    entry.tick = event.tick;
    if (event.pid != 0) {
        if (const ProcessInfo* process = FindProcess(state, event.pid))
            entry.process = process->name;
    }
    entry.message = std::move(event.message);
    entry.action = std::move(event.action);
    if (state.systemDemo && !entry.action.empty()) PrintSystemStep(state, entry);
    state.logs.push_back(std::move(entry));
    if (static_cast<int>(state.logs.size()) > kMaxLogLines) {
        state.logs.erase(state.logs.begin(),
                         state.logs.begin() + (state.logs.size() - kMaxLogLines));
    }
}

void AppendLog(AppState& state, int pid, std::string message) {
    AppendEvent(state, {state.tick, pid, std::move(message), {}});
}

void SyncKernelState(AppState& state) {
    state.tick = state.kernel->tick();
    state.memoryUsedUnits = state.kernel->memoryUsed();
    std::vector<std::pair<int, std::string>> wakeups;
    for (const auto& [pid, entry] : state.kernel->entries()) {
        auto* process = FindProcess(state, pid);
        if (!process) {
            state.processes.emplace_back();
            process = &state.processes.back();
            process->pid = pid;
            process->cpuWindow.assign(state.cpuBusyWindow.size(), false);
        }
        const auto& pcb = *entry.process.pcb;
        const auto previousWait = process->wait;
        process->wait = pcb.wait;
        if (previousWait != PCB::Wait::None && pcb.wait == PCB::Wait::None) {
            const std::string reason = previousWait == PCB::Wait::Message
                                           ? "收到消息 " + std::to_string(pcb.lastReadValue)
                                           : "资源申请获批";
            wakeups.emplace_back(
                pid, reason + (pcb.state == PCB::READY_SUSPENDED ? "，等待换入" : "，恢复就绪"));
        }
        process->threadCount = static_cast<int>(std::ranges::count_if(
            pcb.threads, [](const auto& entry) { return entry.second.state != PCB::END; }));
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
            case PCB::READY_SUSPENDED:
                process->state = "挂起";
                process->waitReason = "就绪挂起；等待激活";
                break;
            case PCB::BLOCK:
            case PCB::BLOCK_SUSPENDED:
                process->state = pcb.state == PCB::BLOCK ? "阻塞" : "挂起";
                switch (pcb.wait) {
                    case PCB::Wait::Message: process->waitReason = "邮箱消息"; break;
                    case PCB::Wait::Resource: process->waitReason = "可用资源不足"; break;
                    case PCB::Wait::Unsafe: process->waitReason = "银行家：试分配不安全"; break;
                    case PCB::Wait::None:
                        if (pcb.state == PCB::BLOCK_SUSPENDED)
                            process->waitReason = pcb.IOtag ? "等待 I/O" : "等待信号量";
                        else
                            process->waitReason = pcb.IOtag ? "I/O" : "信号量";
                        break;
                }
                if (pcb.threads.size() > 1) {
                    const auto it = std::ranges::find_if(pcb.threads, [](const auto& item) {
                        return item.second.state == PCB::BLOCK;
                    });
                    if (it != pcb.threads.end() && it->second.joinTarget)
                        process->waitReason = "等待 T" + std::to_string(it->second.joinTarget);
                }
                if (pcb.state == PCB::BLOCK_SUSPENDED)
                    process->waitReason = "阻塞挂起；" + process->waitReason;
                break;
            case PCB::END:
                process->state = "结束";
                // 退出时停止统计进程占用率，保留累计 CPU 时间和全系统历史曲线。
                process->cpuWindow.clear();
                break;
            default: process->state = "创建"; break;
        }
    }
    for (auto& event : state.kernel->TakeEvents())
        AppendEvent(state, std::move(event));
    for (auto& [pid, message] : wakeups)
        AppendEvent(state, {state.tick, pid, std::move(message), "唤醒进程"});
}

void AdvanceTick(AppState& state) {
    const auto sample =
        state.kernel->Step(state.policy == SchedulePolicy::Rr, state.timeQuantum, state.systemDemo);
    std::vector<KernelSession::Event> memoryEvents;
    if (state.systemDemo && sample[0]) memoryEvents = RunSystemMemoryStep(*state.kernel, sample[0]);
    SyncKernelState(state);
    for (auto& event : memoryEvents)
        AppendEvent(state, std::move(event));
    for (auto& process : state.processes) {
        if (process.threadCount == 0) continue;
        process.cpuWindow.push_back(static_cast<double>(std::ranges::count(sample, process.pid)) /
                                    state.kernel->cpuCount());
        if (process.cpuWindow.size() > kCpuWindow) process.cpuWindow.pop_front();
    }
    AppendCpuSample(state, sample);
    if (state.systemDemo && !state.kernel->runningPid() && state.kernel->readyPids().empty()) {
        // I/O 可自行完成；只有资源或邮箱等待时，空转无法推进演示。
        bool finished = true;
        for (const auto& [pid, entry] : state.kernel->entries()) {
            if (entry.process.pcb->IOtag) return;
            if (entry.process.pcb->state != PCB::END) finished = false;
        }
        if (finished) {
            const auto free = state.memoryTotalUnits - state.memoryUsedUnits;
            const auto available = state.kernel->resources()->available()[0];
            AppendEvent(state,
                        {state.tick, 0, MemoryStatsText(state.kernel->memory().privateMemory()),
                         "分页统计"});
            AppendEvent(state, {state.tick, 0,
                                "可用资源 " + std::to_string(available) + " 份，空闲主存 " +
                                    std::to_string(free) + " 单元",
                                "运行结束"});
        } else {
            AppendEvent(state, {state.tick, 0, "没有可运行进程，仍有进程等待", "运行暂停"});
        }
        state.running = false;
        state.systemDemo = false;
    }
}

static void ResetKernel(AppState& state, SchedulePolicy policy, int quantum) {
    state.kernel = std::make_unique<KernelSession>();
    state.tick = 0;
    state.running = false;
    state.systemDemo = false;
    state.policy = policy;
    state.timeQuantum = std::clamp(quantum, 1, 20);
    state.cpuBusyWindow.clear();
    state.cpuUsageHistory.clear();
    state.coreBusy = {};
    state.coreHistory = {};
    state.processes.clear();
    state.memoryUsedUnits = 0;
    state.selectedPid = 0;
    state.processScroll = 0;
    state.processFilter.clear();
    state.processSearch = false;
    state.logs.clear();
}

void StartSystemDemo(AppState& state) {
    // 保留逐拍讲解银行家算法的单 CPU 演示时序。
    ResetKernel(state, SchedulePolicy::Rr, 1);
    auto& resources = state.kernel->resources().emplace(ResourceManager::Quantities{3},
                                                        ResourceManager::Policy::Banker);
    std::string error;
    const auto access = KernelSession::PageAccess::ExplicitOnly;
    auto* first = AddProcess(state, "P1", "/examples/task_a.txt", error, 4, access);
    if (!first) throw std::invalid_argument("task_a.txt：" + error);
    resources.registerProcess(first->pid, {3});
    auto* second =
        AddProcess(state, "P2", "/examples/task_b.txt", error, kSystemSenderPages, access);
    if (!second) throw std::invalid_argument("task_b.txt：" + error);
    resources.registerProcess(second->pid, {2});
    SelectProcess(state, 1);
    state.systemDemo = true;
    state.running = true;
    PrintSystemLog(state);
}

void ResetProcessSimulation(AppState& state, SchedulePolicy policy, int quantum) {
    ResetKernel(state, policy, quantum);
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
    const auto busy = std::accumulate(state.cpuBusyWindow.begin(), state.cpuBusyWindow.end(), 0.0);
    return 100.0 * static_cast<double>(busy) / static_cast<double>(state.cpuBusyWindow.size());
}

double ProcessCpuPercent(const ProcessInfo& process) {
    if (process.cpuWindow.empty()) return 0.0;
    const auto busy = std::accumulate(process.cpuWindow.begin(), process.cpuWindow.end(), 0.0);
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

ProcessInfo* AddProcess(AppState& state, std::string name, std::string path, std::string& error,
                        int memoryUnits, KernelSession::PageAccess access) {
    const auto* file = FindFile(state, path);
    if (!file || file->directory || file->kind != "程序") {
        error = "程序文件不存在或类型错误";
        return nullptr;
    }
    std::string source;
    const auto status = ReadFileContent(state, path, source);
    if (status != FileSystem::Status::Ok) {
        error = FileStatusText(status);
        return nullptr;
    }
    const int pid = state.kernel->Create(name, path, source, error, memoryUnits, access);
    SyncKernelState(state);
    if (!pid) return nullptr;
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
