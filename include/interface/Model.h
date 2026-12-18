#ifndef OSDESIGN_INTERFACE_MODEL_H
#define OSDESIGN_INTERFACE_MODEL_H

#include "interface/KernelSession.h"
#include "kernel/fs/FileSystem.h"
#include "kernel/resource/ResourceManager.h"
#include <deque>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace interface {

// CPU 采样窗口长度，与设计稿的最近 60 个模拟 tick 一致。
inline constexpr int kCpuWindow = 60;

enum class SchedulePolicy { Fcfs, Sjf, Rr, Priority };

const char* SchedulePolicyName(SchedulePolicy policy);
const char* SchedulePolicyDetail(SchedulePolicy policy);

enum class DialogKind {
    None,
    Help,
    ProcessDetails,
    KillProcess,
    CreateProcess,
    Schedule,
    NewFile,
    NewDirectory,
    EditFile,
    ConfirmDeleteFile,
    FileActions,
};

struct ProcessInfo {
    int pid = 0;
    int ppid = 0;
    std::string name;
    std::string state; // 运行、就绪、阻塞、挂起、结束
    int cpuTime = 0;
    int memoryUnits = 0;
    int pc = 0;
    int instructionRemainingTicks = 0;
    int ioRemainingTicks = 0;
    int exitCode = 0;
    int lastReadValue = 0;
    std::string path;
    std::string waitReason;
    PCB::Wait wait = PCB::Wait::None;
    int priority = 0;
    int threadCount = 0; // 包含阻塞和挂起的存活用户线程
    // 每拍占用的逻辑 CPU 比例，两个逻辑 CPU 分别计半份。
    std::deque<double> cpuWindow;
};

struct LogEntry {
    int tick = 0;
    std::string process;
    std::string message;
    std::string action;
};

struct FileEntry {
    std::string name;
    bool directory = false;
    std::string kind; // 目录、程序、文本
    int size = 0;
    std::string content;
    std::string blocks; // 文件索引块号
    std::string access; // 读写、只读
};

struct TerminalLine {
    std::string text;
    bool error = false;
};

struct DialogState {
    DialogKind kind = DialogKind::None;
    std::string error;
    std::string input;
    std::string input2;
    int field = 0;
    int selection = 0;
    int pid = 0;
    std::string path;
    std::vector<std::string> lines;
    int cursorLine = 0;
    int cursorColumn = 0;
};

struct AppState {
    int activeTab = 0; // 0 活动监视器，1 文件资源管理器，2 终端
    bool running = true;
    bool systemDemo = false;
    int tick = 0;
    SchedulePolicy policy = SchedulePolicy::Rr;
    int timeQuantum = Core::defaultTimeQuantum;
    std::unique_ptr<KernelSession> kernel = std::make_unique<KernelSession>();

    std::deque<double> cpuBusyWindow;
    std::array<std::deque<bool>, ThreadScheduler::cpuCount> coreBusy;
    std::array<std::deque<double>, ThreadScheduler::cpuCount> coreHistory;
    // 最近 60 tick 各自结束时的窗口占用率（0–100），用于绘制历史折线。
    std::deque<double> cpuUsageHistory;
    std::vector<ProcessInfo> processes;
    int selectedPid = 0;
    int processScroll = 0;
    std::string processFilter;
    bool processSearch = false;
    bool processSortDescending = false;
    int monitorFocus = 0; // 0 进程表，1 图标操作栏
    int toolbarFocus = 0;
    std::vector<LogEntry> logs;

    int memoryUsedUnits = 0;
    int memoryTotalUnits = Dram::privateMemoryUnits;

    std::unique_ptr<FileSystem> files = std::make_unique<FileSystem>();
    // 仅供渲染的文件系统快照，由 RefreshFileState 更新。
    std::map<std::string, std::vector<FileEntry>> directories;
    std::unique_ptr<MemoryManager> memoryLab;
    std::string cwd = "/examples";
    int selectedLocation = 0;
    int selectedFile = 2;
    int explorerPane = 1; // 0 位置，1 文件列表
    std::string explorerNotice;

    int diskUsedBlocks = 0;
    static constexpr int diskTotalBlocks = FileSystem::BLOCK_COUNT;
    static constexpr int diskBlockSize = FileSystem::BLOCK_SIZE;

    std::vector<TerminalLine> terminalLines;
    int terminalScroll = 0; // 距最新输出的行数
    std::string terminalInput;
    std::string terminalPwd = "/";
    std::vector<std::string> terminalHistory;
    int terminalHistoryIndex = -1;
    std::string terminalDraft;

    DialogState dialog;
    SchedulePolicy draftPolicy = SchedulePolicy::Rr;
    int draftQuantum = timeQuantum;
};

// 加载仓库示例，创建使用真实内核的默认实验。
AppState MakeDemoState();

// 推进一个模拟 tick；RR 到期后入队尾并切换下一进程，再次运行从完整时间片开始。
void AdvanceTick(AppState& state);

// 仅重置进程实验，保留当前目录结构、终端历史和调度策略。
void ResetProcessSimulation(AppState& state, SchedulePolicy policy, int quantum);

void AppendLog(AppState& state, int pid, std::string message);

double CpuPercent(const AppState& state);
double ProcessCpuPercent(const ProcessInfo& process);
double MemoryPercent(const AppState& state);
std::string PercentText(double percent, int decimals);

ProcessInfo* FindProcess(AppState& state, int pid);
const ProcessInfo* FindProcess(const AppState& state, int pid);
ProcessInfo* SelectedProcess(AppState& state);
const ProcessInfo* SelectedProcess(const AppState& state);
bool MatchesProcessFilter(const ProcessInfo& process, std::string_view filter);
std::vector<const ProcessInfo*> VisibleProcesses(const AppState& state);
int VisibleProcessPosition(const AppState& state);
ProcessInfo* AddProcess(AppState& state, std::string name, std::string path, std::string& error,
                        int memoryUnits = 1,
                        KernelSession::PageAccess access = KernelSession::PageAccess::Program);
void SyncKernelState(AppState& state);
void RemoveProcess(AppState& state, int pid);
void MoveProcessSelection(AppState& state, int delta);

std::string JoinPath(std::string_view parent, std::string_view name);
std::string ParentPath(std::string_view path);
std::string BaseName(std::string_view path);
std::string NormalizePath(std::string_view base, std::string_view input);

const std::vector<FileEntry>& DirectoryEntries(const AppState& state, std::string_view path);
FileEntry* FindFile(AppState& state, std::string_view path);
const FileEntry* FindFile(const AppState& state, std::string_view path);
FileEntry* SelectedFile(AppState& state);
const FileEntry* SelectedFile(const AppState& state);
bool CreateFile(AppState& state, std::string_view directory, std::string name, bool directoryEntry,
                std::string& error);
bool DeleteFile(AppState& state, std::string_view path, std::string& error);
bool SaveFileContent(AppState& state, std::string_view path, const std::vector<std::string>& lines,
                     std::string& error);
const char* FileStatusText(FileSystem::Status status);
void RefreshFileState(AppState& state);
FileSystem::Status ReadFileContent(AppState& state, const std::string& path, std::string& content);
FileSystem::Status WriteFileContent(AppState& state, const std::string& path,
                                    std::string_view content, std::size_t offset = 0,
                                    bool truncate = false);

std::vector<std::pair<std::string, int>> FlattenDirectories(const AppState& state);
int LocationIndexOfPath(const AppState& state, std::string_view path);
void SyncLocationSelection(AppState& state);
void SetCwd(AppState& state, std::string_view path);

std::string FormatSize(int bytes);
std::string FormatDiskUsage(int blocks, int blockSize);
std::string PadNumber(int value, int width);
std::string ShortenText(std::string_view text, int width);

} // namespace interface

#endif // OSDESIGN_INTERFACE_MODEL_H
