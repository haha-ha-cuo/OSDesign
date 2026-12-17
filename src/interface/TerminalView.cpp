#include "interface/TerminalView.h"

#include "interface/ModuleCommands.h"
#include "interface/Theme.h"

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <sstream>
#include <string>
#include <vector>

namespace interface {
namespace {

using ftxui::Element;
using ftxui::Elements;
using ftxui::Event;
using ftxui::filler;
using ftxui::hbox;
using ftxui::text;
using ftxui::vbox;

constexpr int kVisibleLines = 32;
constexpr int kMaxTerminalLines = 2000;

const char* const kCommands[] = {"help", "ps",   "inspect", "run",      "ls",   "cd",
                                 "pwd",  "tick", "status",  "clear",    "echo", "whoami",
                                 "fs",   "ipc",  "pipe",    "resource", "mem",  "memlab",
                                 "disk", "demo", "thread"};

std::string RemoveLastGlyph(std::string value) {
    if (value.empty()) return value;
    while (value.size() > 1 && (static_cast<unsigned char>(value.back()) & 0xC0) == 0x80) {
        value.pop_back();
    }
    value.pop_back();
    return value;
}

std::string Trim(std::string_view text) {
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(text[begin])))
        ++begin;
    while (end > begin && std::isspace(static_cast<unsigned char>(text[end - 1])))
        --end;
    return std::string(text.substr(begin, end - begin));
}

std::vector<std::string> SplitWords(std::string_view line) {
    std::vector<std::string> words;
    std::istringstream stream{std::string(line)};
    std::string word;
    while (stream >> word)
        words.push_back(word);
    return words;
}

std::string RestAfterFirstWord(std::string_view line) {
    std::size_t index = 0;
    while (index < line.size() && !std::isspace(static_cast<unsigned char>(line[index])))
        ++index;
    while (index < line.size() && std::isspace(static_cast<unsigned char>(line[index])))
        ++index;
    return std::string(line.substr(index));
}

void PrintCandidates(AppState& state, std::vector<std::string>& matches,
                     std::string_view emptyMessage = "没有可补全的路径") {
    // 回显补全前的输入，保留可编辑行，不写入命令历史。
    AppendTerminal(state, TerminalPrompt(state) + state.terminalInput);
    if (matches.empty()) {
        AppendTerminal(state, std::string(emptyMessage));
        return;
    }
    std::sort(matches.begin(), matches.end());
    std::string row;
    for (const auto& name : matches) {
        if (row.size() + name.size() + 2 > 64) {
            AppendTerminal(state, row);
            row.clear();
        }
        if (!row.empty()) row += "  ";
        row += name;
    }
    AppendTerminal(state, row);
}

void CompleteTerminalInput(AppState& state) {
    auto& input = state.terminalInput;
    const auto start = input.find_first_not_of(" \t");
    if (start == std::string::npos) {
        std::vector<std::string> directories;
        for (const auto& entry : DirectoryEntries(state, state.terminalPwd)) {
            if (entry.directory) directories.push_back(entry.name + "/");
        }
        PrintCandidates(state, directories, "当前目录没有子目录");
        return;
    }

    const auto space = input.find_first_of(" \t", start);
    const auto command = input.substr(start, space - start);
    std::vector<std::string> matches;
    if (space == std::string::npos) {
        for (std::string_view name : kCommands) {
            if (name.starts_with(command)) matches.emplace_back(name);
        }
        if (matches.size() == 1) input.replace(start, command.size(), matches.front() + " ");
        else if (!matches.empty())
            PrintCandidates(state, matches);
        return;
    }

    if (command != "cd" && command != "ls" && command != "run") return;
    const auto path = RestAfterFirstWord(std::string_view(input).substr(start));
    if (path == "." || path == ".." || path == "~") {
        input += '/';
        return;
    }

    // 只解析父目录，保留用户输入的相对路径和 ~/ 前缀。
    const auto slash = path.rfind('/');
    const auto offset = slash == std::string::npos ? 0 : slash + 1;
    const auto directory = NormalizePath(state.terminalPwd, path.substr(0, offset));
    const auto prefix = path.substr(offset);
    for (const auto& entry : DirectoryEntries(state, directory)) {
        if (!entry.name.starts_with(prefix)) continue;
        if (entry.directory) matches.push_back(entry.name + "/");
        else if (command == "run" && entry.kind == "程序")
            matches.push_back(entry.name);
    }
    if (matches.size() != 1) PrintCandidates(state, matches);
    if (matches.empty()) return;

    // 按完整字符缩短公共前缀，避免截断中文的 UTF-8 编码。
    auto common = matches.front();
    for (const auto& name : matches) {
        while (!name.starts_with(common))
            common = RemoveLastGlyph(std::move(common));
    }
    input += common.substr(prefix.size());
}

std::string ProgramName(const std::string& fileName) {
    const std::size_t dot = fileName.rfind('.');
    if (dot == std::string::npos || dot == 0) return fileName;
    return fileName.substr(0, dot);
}

std::string ProcessLine(const ProcessInfo& process) {
    return theme::FitText(std::to_string(process.pid), 6) + theme::FitText(process.name, 16) +
           theme::FitText(process.state, 8) +
           theme::FitText(std::to_string(process.threadCount), 8) +
           theme::FitText(PercentText(ProcessCpuPercent(process), 1), 8) +
           theme::FitText(std::to_string(process.cpuTime), 8) +
           theme::FitText(std::to_string(process.memoryUnits), 7) +
           theme::FitText(PadNumber(process.pc, 2), 5) + process.path;
}

void PrintProcessDetails(AppState& state, const ProcessInfo& process) {
    AppendTerminal(state, "PID=" + std::to_string(process.pid) + "  " + process.name);
    AppendTerminal(state, "状态=" + process.state + "  PPID=" + std::to_string(process.ppid) +
                              "  优先级=" + std::to_string(process.priority));
    AppendTerminal(state, "CPU 累计=" + std::to_string(process.cpuTime) +
                              " tick  窗口占用=" + PercentText(ProcessCpuPercent(process), 1));
    AppendTerminal(state, "内存=" + std::to_string(process.memoryUnits) +
                              " 单元  PC=" + PadNumber(process.pc, 2));
    AppendTerminal(state, "指令剩余=" + std::to_string(process.instructionRemainingTicks) +
                              " tick  I/O 剩余=" + std::to_string(process.ioRemainingTicks) +
                              " tick  退出码=" + std::to_string(process.exitCode));
    AppendTerminal(state, "程序=" + process.path);
    AppendTerminal(state, "等待原因=" + process.waitReason);
    AppendTerminal(state, "最近读入值=" + std::to_string(process.lastReadValue));
    AppendTerminal(state, "线程数=" + std::to_string(process.threadCount));
}

void PrintHelp(AppState& state) {
    AppendTerminal(state, "可用命令：");
    AppendTerminal(state, "  help              显示本帮助");
    AppendTerminal(state, "  ps                列出进程");
    AppendTerminal(state, "  inspect <PID>     查看进程详情");
    AppendTerminal(state, "  run <程序文件>     创建并运行程序");
    AppendTerminal(state, "  ls [目录]          列出目录");
    AppendTerminal(state, "  cd <目录>          切换当前目录");
    AppendTerminal(state, "  pwd               显示当前目录");
    AppendTerminal(state, "  tick [n]          推进 n 个 tick");
    AppendTerminal(state, "  status            显示系统状态");
    AppendTerminal(state, "  clear             清空终端");
    AppendTerminal(state, "  Tab               列出子目录，补全命令或 cd、ls、run 的路径");
    AppendTerminal(state, "示例：run /examples/producer.txt、inspect 2");
    PrintModuleHelp(state);
}

void ListDirectory(AppState& state, std::string_view argument) {
    const std::string target =
        argument.empty() ? state.terminalPwd : NormalizePath(state.terminalPwd, argument);
    if (state.directories.find(target) == state.directories.end()) {
        AppendTerminal(state, "ls: 目录不存在：" + target, true);
        return;
    }
    AppendTerminal(state, target + " :");
    for (const FileEntry& entry : DirectoryEntries(state, target)) {
        const std::string name = entry.directory ? entry.name + "/" : entry.name;
        AppendTerminal(state, "  " + theme::FitText(name, 22) + theme::FitText(entry.kind, 8) +
                                  (entry.directory ? "—" : FormatSize(entry.size)));
    }
}

void ChangeDirectory(AppState& state, std::string_view argument) {
    const std::string target =
        argument.empty() ? "/home/student" : NormalizePath(state.terminalPwd, argument);
    if (state.directories.find(target) == state.directories.end()) {
        AppendTerminal(state, "cd: 目录不存在：" + target, true);
        return;
    }
    const auto status = state.files->chdir(target, 0);
    if (status != FileSystem::Status::Ok) {
        AppendTerminal(state, FileStatusText(status), true);
        return;
    }
    state.files->getcwd(0, state.terminalPwd);
}

void RunProgram(AppState& state, std::string_view argument) {
    if (argument.empty()) {
        AppendTerminal(state, "run: 缺少程序文件名", true);
        return;
    }
    const std::string path = NormalizePath(state.terminalPwd, argument);
    const FileEntry* entry = FindFile(state, path);
    if (entry == nullptr) {
        AppendTerminal(state, "run: 文件不存在：" + path, true);
        return;
    }
    if (entry->directory || entry->kind != "程序") {
        AppendTerminal(state, "run: 仅程序文件可运行", true);
        return;
    }
    std::string error;
    const ProcessInfo* process = AddProcess(state, ProgramName(entry->name), path, error);
    if (!process) {
        AppendTerminal(state, "run: " + error, true);
        return;
    }
    AppendTerminal(state, "[t=" + std::to_string(state.tick) +
                              " PID=" + std::to_string(process == nullptr ? 0 : process->pid) +
                              "] 已创建进程 " + (process == nullptr ? "" : process->name));
}

void PrintStatus(AppState& state) {
    int ready = 0;
    int blocked = 0;
    int suspended = 0;
    for (const ProcessInfo& process : state.processes) {
        if (process.state == "就绪") ++ready;
        if (process.state == "阻塞") ++blocked;
        if (process.state == "挂起") ++suspended;
    }
    AppendTerminal(state, "t=" + std::to_string(state.tick) +
                              (state.running ? "  模拟运行中" : "  模拟已暂停"));
    AppendTerminal(state, "CPU=" + PercentText(CpuPercent(state), 0) +
                              "  内存=" + PercentText(MemoryPercent(state), 1));
    AppendTerminal(state, "进程=" + std::to_string(state.processes.size()) + "  就绪=" +
                              std::to_string(ready) + "  阻塞=" + std::to_string(blocked) +
                              "  挂起=" + std::to_string(suspended));
    AppendTerminal(state, std::string("调度=") + SchedulePolicyName(state.policy) +
                              "  时间片=" + std::to_string(state.timeQuantum));
}

} // namespace

void PrintThreads(AppState& state, const ProcessInfo& process) {
    const auto& pcb = *state.kernel->entries().at(process.pid).process.pcb;
    AppendTerminal(state, "PID=" + std::to_string(process.pid) +
                              "  ULT=" + std::to_string(process.threadCount) +
                              "  KST=" + std::to_string(pcb.workers.size()));
    for (const auto& [tid, t] : pcb.threads) {
        const int cpu = state.kernel->cpuFor(t);
        std::string label;
        if (t.state == PCB::END) label = t.killed ? "撤销" : "结束";
        else if (pcb.state == PCB::READY_SUSPENDED || pcb.state == PCB::BLOCK_SUSPENDED)
            label = "挂起";
        else if (t.state == PCB::RUNNING)
            label = "运行";
        else if (t.state == PCB::READY)
            label = "就绪";
        else if (t.joinTarget)
            label = "等待 T" + std::to_string(t.joinTarget);
        else if (t.IOtag)
            label = "等待 I/O";
        else if (t.wait == PCB::Wait::Message)
            label = "等待消息";
        else if (t.wait != PCB::Wait::None)
            label = "等待资源";
        else
            label = "等待信号量";
        AppendTerminal(state, "  TID=" + std::to_string(tid) +
                                  "  KST=" + (t.kst ? std::to_string(t.kst) : "—") +
                                  "  CPU=" + (cpu ? std::to_string(cpu) : "—") +
                                  "  PC=" + std::to_string(t.programCounter) +
                                  "  tick=" + std::to_string(t.CPUTime) + "  " + label);
    }
}

std::string TerminalPrompt(const AppState& state) {
    const std::string& pwd = state.terminalPwd;
    const std::string name = pwd == "/home/student" ? "~" : BaseName(pwd);
    return "console@os " + name + " % ";
}

void AppendTerminal(AppState& state, std::string textValue, bool error) {
    state.terminalScroll = 0;
    TerminalLine line;
    line.text = std::move(textValue);
    line.error = error;
    state.terminalLines.push_back(std::move(line));
    if (static_cast<int>(state.terminalLines.size()) > kMaxTerminalLines) {
        state.terminalLines.erase(state.terminalLines.begin(),
                                  state.terminalLines.begin() +
                                      (state.terminalLines.size() - kMaxTerminalLines));
    }
}

void ExecuteTerminalCommand(AppState& state, std::string_view command) {
    const std::string line = Trim(command);
    AppendTerminal(state, TerminalPrompt(state) + line);
    if (!line.empty()) {
        if (state.terminalHistory.empty() || state.terminalHistory.back() != line) {
            state.terminalHistory.push_back(line);
        }
        state.terminalHistoryIndex = -1;
        state.terminalDraft.clear();
    }
    if (line.empty()) return;

    if (ExecuteModuleCommand(state, line)) return;

    const std::vector<std::string> words = SplitWords(line);
    const std::string& name = words.front();
    const std::string argument = words.size() > 1 ? words[1] : "";

    if (name == "help") {
        if (argument.empty()) PrintHelp(state);
        else
            PrintModuleHelp(state, argument);
    } else if (name == "clear") {
        state.terminalLines.clear();
    } else if (name == "ps") {
        AppendTerminal(state, theme::FitText("PID", 6) + theme::FitText("名称", 16) +
                                  theme::FitText("状态", 8) + theme::FitText("线程数", 8) +
                                  theme::FitText("CPU%", 8) + theme::FitText("CPU(t)", 8) +
                                  theme::FitText("内存", 7) + theme::FitText("PC", 5) + "路径");
        for (const ProcessInfo& process : state.processes) {
            AppendTerminal(state, ProcessLine(process));
        }
    } else if (name == "inspect") {
        if (argument.empty()) {
            AppendTerminal(state, "inspect: 缺少 PID", true);
        } else {
            const ProcessInfo* process = nullptr;
            try {
                process = FindProcess(state, std::stoi(argument));
            } catch (const std::exception&) {
                process = nullptr;
            }
            if (process == nullptr) {
                AppendTerminal(state, "inspect: 进程不存在：" + argument, true);
            } else {
                PrintProcessDetails(state, *process);
            }
        }
    } else if (name == "run") {
        RunProgram(state, RestAfterFirstWord(line));
    } else if (name == "ls") {
        ListDirectory(state, RestAfterFirstWord(line));
    } else if (name == "cd") {
        ChangeDirectory(state, RestAfterFirstWord(line));
    } else if (name == "pwd") {
        AppendTerminal(state, state.terminalPwd);
    } else if (name == "tick") {
        int count = 1;
        if (!argument.empty()) {
            try {
                count = std::stoi(argument);
            } catch (const std::exception&) {
                count = 1;
            }
        }
        count = std::clamp(count, 1, 100);
        for (int index = 0; index < count; ++index)
            AdvanceTick(state);
        AppendTerminal(state, "[t=" + std::to_string(state.tick) + "] 已推进 " +
                                  std::to_string(count) + " 个 tick");
    } else if (name == "status") {
        PrintStatus(state);
    } else if (name == "echo") {
        AppendTerminal(state, RestAfterFirstWord(line));
    } else if (name == "whoami") {
        AppendTerminal(state, "系统控制台（PID 0）");
    } else {
        AppendTerminal(state, "command not found: " + name + "；输入 help 查看可用命令", true);
    }
}

void PrintProcessInspection(AppState& state, int pid) {
    const ProcessInfo* process = FindProcess(state, pid);
    if (process == nullptr) {
        AppendTerminal(state, "inspect: 进程不存在：" + std::to_string(pid), true);
        return;
    }
    AppendTerminal(state, TerminalPrompt(state) + "inspect " + std::to_string(pid));
    PrintProcessDetails(state, *process);
    state.activeTab = 2;
}

Element TerminalView::Render(const AppState& state) const {
    Elements lines;
    const int end = static_cast<int>(state.terminalLines.size()) - state.terminalScroll;
    const int begin = std::max(0, end - kVisibleLines);
    for (int index = begin; index < end; ++index) {
        const TerminalLine& line = state.terminalLines[static_cast<std::size_t>(index)];
        lines.push_back(text(line.text) | ftxui::color(line.error ? theme::kMuted : theme::kText));
    }

    Element input = hbox({
        text(TerminalPrompt(state)) | ftxui::color(theme::kText),
        text(state.terminalInput) | ftxui::color(theme::kText),
        text(" ") | ftxui::inverted,
    });

    // 窗口高度不足时优先保留最新输出和输入行。
    lines.push_back(std::move(input) | ftxui::focus);
    return hbox({
        text("  "),
        vbox({
            vbox(std::move(lines)) | ftxui::yframe | ftxui::yflex_shrink,
            filler(),
        }) | ftxui::flex,
        text("  "),
    });
}

bool TerminalView::OnEvent(AppState& state, const Event& event) {
    if (event == Event::PageUp || event == Event::PageDown) {
        const int maxScroll = std::max(0, static_cast<int>(state.terminalLines.size()) - 1);
        const int delta = event == Event::PageUp ? 10 : -10;
        state.terminalScroll = std::clamp(state.terminalScroll + delta, 0, maxScroll);
        return true;
    }
    if (event == Event::Return) {
        const std::string command = state.terminalInput;
        state.terminalInput.clear();
        state.terminalHistoryIndex = -1;
        ExecuteTerminalCommand(state, command);
        return true;
    }
    if (event == Event::Backspace) {
        state.terminalInput = RemoveLastGlyph(state.terminalInput);
        return true;
    }
    if (event == Event::ArrowUp) {
        if (state.terminalHistory.empty()) return true;
        if (state.terminalHistoryIndex < 0) {
            state.terminalDraft = state.terminalInput;
            state.terminalHistoryIndex = static_cast<int>(state.terminalHistory.size()) - 1;
        } else if (state.terminalHistoryIndex > 0) {
            --state.terminalHistoryIndex;
        }
        state.terminalInput =
            state.terminalHistory[static_cast<std::size_t>(state.terminalHistoryIndex)];
        return true;
    }
    if (event == Event::ArrowDown) {
        if (state.terminalHistoryIndex < 0) return true;
        ++state.terminalHistoryIndex;
        if (state.terminalHistoryIndex >= static_cast<int>(state.terminalHistory.size())) {
            state.terminalHistoryIndex = -1;
            state.terminalInput = state.terminalDraft;
        } else {
            state.terminalInput =
                state.terminalHistory[static_cast<std::size_t>(state.terminalHistoryIndex)];
        }
        return true;
    }
    if (event == Event::Tab) {
        CompleteTerminalInput(state);
        return true;
    }
    if (event == Event::CtrlL) {
        state.terminalScroll = 0;
        state.terminalLines.clear();
        return true;
    }
    if (event == Event::Escape) {
        state.terminalInput.clear();
        return true;
    }
    if (event.is_character()) {
        state.terminalInput += event.character();
        return true;
    }
    return false;
}

} // namespace interface
