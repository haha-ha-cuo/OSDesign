#include "interface/ActivityMonitorView.h"

#include "interface/TerminalView.h"
#include "interface/Theme.h"

#include <ftxui/dom/canvas.hpp>

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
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

constexpr int kPidWidth = 5;
constexpr int kNameWidth = 15;
constexpr int kStateWidth = 8;
constexpr int kCpuWidth = 7;
constexpr int kCpuTimeWidth = 8;
constexpr int kMemoryWidth = 6;
constexpr int kPcWidth = 4;
constexpr int kPathWidth = 30;
constexpr int kWaitWidth = 26;
constexpr int kTableRows = 8;

const char* const kToolbarLabels[] = {"新建进程", "挂起进程", "唤醒进程",
                                      "结束进程", "暂停模拟", "单步推进"};

bool IsCharacter(const Event& event, char lower) {
    if (!event.is_character()) return false;
    const std::string value = event.character();
    if (value.size() != 1) return false;
    char ch = value.front();
    if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    return ch == lower;
}

std::string RemoveLastGlyph(std::string value) {
    if (value.empty()) return value;
    while (value.size() > 1 && (static_cast<unsigned char>(value.back()) & 0xC0) == 0x80) {
        value.pop_back();
    }
    value.pop_back();
    return value;
}

Element YLabel(std::string value) {
    return hbox({filler(), text(std::move(value)) | ftxui::color(theme::kMuted)}) |
           ftxui::size(ftxui::WIDTH, ftxui::EQUAL, 4);
}

Element CpuChart(const AppState& state) {
    const std::vector<bool> samples(state.cpuBusyWindow.begin(), state.cpuBusyWindow.end());
    return ftxui::canvas([samples](ftxui::Canvas& canvas) {
               const int width = canvas.width();
               const int height = canvas.height();
               if (width <= 1 || height <= 1) return;
               for (int column = 0; column <= 12; ++column) {
                   const int x = (width - 1) * column / 12;
                   canvas.DrawPointLine(x, 0, x, height - 1, theme::kGrid);
               }
               for (int row = 0; row <= 6; ++row) {
                   const int y = (height - 1) * row / 6;
                   canvas.DrawPointLine(0, y, width - 1, y, theme::kGrid);
               }
               int previousX = -1;
               int previousY = 0;
               for (int index = 0; index < static_cast<int>(samples.size()); ++index) {
                   // 不足 60 tick 时把数据对齐到右侧，左侧保持空白。
                   const int slot = kCpuWindow - static_cast<int>(samples.size()) + index;
                   const int x = (width - 1) * slot / (kCpuWindow - 1);
                   const int y = samples[static_cast<std::size_t>(index)] ? 1 : height - 2;
                   if (previousX >= 0) {
                       canvas.DrawPointLine(previousX, previousY, x, previousY, theme::kAccent);
                       canvas.DrawPointLine(x, previousY, x, y, theme::kAccent);
                   }
                   previousX = x;
                   previousY = y;
               }
               if (previousX >= 0) canvas.DrawPoint(previousX, previousY, true, theme::kAccent);
           }) |
           ftxui::flex;
}

Element CpuPanel(const AppState& state) {
    Element chart = vbox({
        text(" "),
        hbox({
            vbox({YLabel("100"), filler(), YLabel("50"), filler(), YLabel("0")}),
            CpuChart(state) | ftxui::flex,
        }) | ftxui::flex,
        hbox({
            text("-60t") | ftxui::color(theme::kMuted),
            filler(),
            text("-30t") | ftxui::color(theme::kMuted),
            filler(),
            text("现在") | ftxui::color(theme::kMuted),
            text(" "),
        }),
    });
    Element summary = vbox({
                          text(" "),
                          text(PercentText(CpuPercent(state), 0)) | ftxui::bold,
                          filler(),
                      }) |
                      ftxui::size(ftxui::WIDTH, ftxui::EQUAL, 9);
    return theme::Panel("CPU", hbox({std::move(summary), std::move(chart) | ftxui::flex}));
}

Element MemoryPanel(const AppState& state) {
    Element summary = vbox({
                          text(" "),
                          text(PercentText(MemoryPercent(state), 1)) | ftxui::bold,
                          filler(),
                      }) |
                      ftxui::size(ftxui::WIDTH, ftxui::EQUAL, 15);
    Element bar = vbox({
        text(" "),
        theme::FlexibleBar(MemoryPercent(state) / 100.0),
        filler(),
    });
    return theme::Panel("内存", hbox({std::move(summary), std::move(bar) | ftxui::flex}));
}

Element TableHeader() {
    Elements cells;
    cells.push_back(text(" "));
    cells.push_back(theme::Cell("PID", kPidWidth) | ftxui::color(theme::kMuted));
    cells.push_back(theme::Cell("进程名称", kNameWidth) | ftxui::color(theme::kMuted));
    cells.push_back(theme::Cell("状态", kStateWidth) | ftxui::color(theme::kMuted));
    cells.push_back(theme::Cell("CPU %", kCpuWidth) | ftxui::color(theme::kMuted));
    cells.push_back(theme::Cell("CPU(t)", kCpuTimeWidth) | ftxui::color(theme::kMuted));
    cells.push_back(theme::Cell("内存", kMemoryWidth) | ftxui::color(theme::kMuted));
    cells.push_back(theme::Cell("PC", kPcWidth) | ftxui::color(theme::kMuted));
    cells.push_back(theme::Cell("程序路径", kPathWidth) | ftxui::color(theme::kMuted));
    cells.push_back(theme::Cell("等待原因", kWaitWidth) | ftxui::color(theme::kMuted));
    cells.push_back(filler());
    return hbox(std::move(cells)) | ftxui::bgcolor(theme::kHeader);
}

Element ProcessRow(const ProcessInfo& process, bool selected, bool striped) {
    const auto rowBackground =
        selected ? theme::kSelection : (striped ? theme::kStripe : theme::kPanel);
    Elements cells;
    cells.push_back(selected ? text("▌") | ftxui::color(theme::kAccent) : text(" "));
    cells.push_back(theme::Cell(std::to_string(process.pid), kPidWidth));
    cells.push_back(theme::Cell(process.name, kNameWidth));
    cells.push_back(theme::Cell(process.state, kStateWidth));
    cells.push_back(theme::Cell(PercentText(ProcessCpuPercent(process), 1), kCpuWidth));
    cells.push_back(theme::Cell(std::to_string(process.cpuTime), kCpuTimeWidth));
    cells.push_back(theme::Cell(std::to_string(process.memoryKiB), kMemoryWidth));
    cells.push_back(theme::Cell(PadNumber(process.pc, 2), kPcWidth));
    cells.push_back(theme::Cell(ShortenText(process.path, kPathWidth - 1), kPathWidth));
    cells.push_back(theme::Cell(ShortenText(process.waitReason, kWaitWidth - 1), kWaitWidth));
    cells.push_back(filler());
    return hbox(std::move(cells)) | ftxui::bgcolor(rowBackground) | ftxui::color(theme::kText);
}

Element SearchArea(const AppState& state) {
    Element search;
    if (state.processSearch) {
        search = hbox({
            text("/ " + state.processFilter) | ftxui::color(theme::kText),
            text(" ") | ftxui::inverted,
        });
    } else if (!state.processFilter.empty()) {
        search = text("/ " + state.processFilter) | ftxui::color(theme::kMuted);
    } else {
        search = text("[/ 搜索名称或 PID]") | ftxui::color(theme::kMuted);
    }
    return hbox({
        std::move(search),
        text("   "),
        text("[PID ↑]") | ftxui::color(theme::kMuted),
        text(" "),
    });
}

Element ProcessPanel(const AppState& state) {
    const int focusedIcon = state.monitorFocus == 1 ? state.toolbarFocus : -1;
    Elements titleRow;
    titleRow.push_back(text(" "));
    titleRow.push_back(text("进程") | ftxui::bold);
    titleRow.push_back(text("  "));
    const auto addIcon = [&titleRow](std::string_view glyph, const ftxui::Color& color, int index,
                                     int focused) {
        titleRow.push_back(theme::IconButton(glyph, color, focused == index));
        titleRow.push_back(text(" "));
    };
    addIcon("+", theme::kAccent, 0, focusedIcon);
    addIcon("||", theme::kText, 1, focusedIcon);
    addIcon("▶", theme::kText, 2, focusedIcon);
    addIcon("□", theme::kRed, 3, focusedIcon);
    titleRow.push_back(text("│") | ftxui::color(theme::kBorder));
    titleRow.push_back(text(" "));
    addIcon(state.running ? "||" : "▶", theme::kText, 4, focusedIcon);
    addIcon("↓", state.running ? theme::kBorder : theme::kText, 5, focusedIcon);
    if (focusedIcon >= 0) {
        titleRow.push_back(text(std::string("  ") + kToolbarLabels[focusedIcon]) |
                           ftxui::color(theme::kMuted));
    }
    titleRow.push_back(filler());
    titleRow.push_back(SearchArea(state));

    Elements rows;
    const auto visible = VisibleProcesses(state);
    const int maxScroll = std::max(0, static_cast<int>(visible.size()) - kTableRows);
    const int scroll = std::clamp(state.processScroll, 0, maxScroll);
    if (visible.empty()) {
        rows.push_back(hbox({text("  没有匹配的进程") | ftxui::color(theme::kMuted)}));
    } else {
        const int end = std::min(scroll + kTableRows, static_cast<int>(visible.size()));
        for (int index = scroll; index < end; ++index) {
            const ProcessInfo& process = *visible[static_cast<std::size_t>(index)];
            rows.push_back(ProcessRow(process, process.pid == state.selectedPid, (index % 2) == 0));
        }
    }
    rows.push_back(filler());

    return vbox({
               hbox(std::move(titleRow)),
               ftxui::separator() | ftxui::color(theme::kBorder),
               TableHeader(),
               vbox(std::move(rows)) | ftxui::flex,
           }) |
           ftxui::color(theme::kText) |
           ftxui::borderStyled(ftxui::BorderStyle::LIGHT, theme::kBorder) |
           ftxui::bgcolor(theme::kPanel);
}

Element LogPanel(const AppState& state) {
    Elements lines;
    const int begin = std::max(0, static_cast<int>(state.logs.size()) - 6);
    for (int index = begin; index < static_cast<int>(state.logs.size()); ++index) {
        const LogEntry& entry = state.logs[static_cast<std::size_t>(index)];
        lines.push_back(hbox({
            text(PadNumber(entry.tick, 3)) | ftxui::color(theme::kMuted),
            text("  "),
            text(entry.process.empty() ? "system" : entry.process) | ftxui::color(theme::kText),
            text("  "),
            text(entry.message) | ftxui::color(theme::kText),
        }));
    }
    lines.push_back(filler());
    return theme::Panel("log", vbox(std::move(lines)));
}

} // namespace

Element ActivityMonitorView::Render(const AppState& state) const {
    return hbox({
        text("  "),
        vbox({
            text(" "),
            hbox({
                CpuPanel(state) | ftxui::flex,
                text(" "),
                MemoryPanel(state) | ftxui::flex,
            }) | ftxui::size(ftxui::HEIGHT, ftxui::EQUAL, 11),
            text(" "),
            ProcessPanel(state) | ftxui::flex,
            text(" "),
            LogPanel(state) | ftxui::size(ftxui::HEIGHT, ftxui::EQUAL, 12),
        }) | ftxui::flex,
        text("  "),
    });
}

bool ActivityMonitorView::OnEvent(AppState& state, const Event& event) {
    if (state.processSearch) return HandleSearch(state, event);
    if (state.monitorFocus == 1) return HandleToolbar(state, event);
    return HandleTable(state, event);
}

bool ActivityMonitorView::HandleSearch(AppState& state, const Event& event) {
    if (event == Event::Escape) {
        state.processSearch = false;
        state.processFilter.clear();
        state.processScroll = 0;
        MoveProcessSelection(state, 0);
        return true;
    }
    if (event == Event::Return) {
        state.processSearch = false;
        return true;
    }
    if (event == Event::ArrowUp) {
        MoveProcessSelection(state, -1);
        return true;
    }
    if (event == Event::ArrowDown) {
        MoveProcessSelection(state, 1);
        return true;
    }
    if (event == Event::Backspace) {
        state.processFilter = RemoveLastGlyph(state.processFilter);
        state.processScroll = 0;
        MoveProcessSelection(state, 0);
        return true;
    }
    if (event.is_character()) {
        state.processFilter += event.character();
        state.processScroll = 0;
        MoveProcessSelection(state, 0);
        return true;
    }
    return true;
}

bool ActivityMonitorView::HandleToolbar(AppState& state, const Event& event) {
    if (event == Event::Tab || event == Event::TabReverse) {
        state.monitorFocus = 0;
        return true;
    }
    if (event == Event::ArrowLeft) {
        state.toolbarFocus = (state.toolbarFocus + 5) % 6;
        return true;
    }
    if (event == Event::ArrowRight) {
        state.toolbarFocus = (state.toolbarFocus + 1) % 6;
        return true;
    }
    if (event == Event::Return) {
        ActivateToolbar(state, state.toolbarFocus);
        return true;
    }
    if (event == Event::Escape) {
        state.monitorFocus = 0;
        return true;
    }
    return true;
}

bool ActivityMonitorView::HandleTable(AppState& state, const Event& event) {
    if (event == Event::ArrowUp) {
        MoveProcessSelection(state, -1);
        return true;
    }
    if (event == Event::ArrowDown) {
        MoveProcessSelection(state, 1);
        return true;
    }
    if (event == Event::PageUp) {
        MoveProcessSelection(state, -kTableRows);
        return true;
    }
    if (event == Event::PageDown) {
        MoveProcessSelection(state, kTableRows);
        return true;
    }
    if (event == Event::Tab || event == Event::TabReverse) {
        state.monitorFocus = 1;
        state.toolbarFocus = 0;
        return true;
    }
    if (event == Event::Return) {
        OpenDetails(state);
        return true;
    }
    if (event == Event::Escape) {
        state.processFilter.clear();
        state.processSearch = false;
        state.processScroll = 0;
        MoveProcessSelection(state, 0);
        return true;
    }

    if (IsCharacter(event, '/')) {
        state.processSearch = true;
        state.processFilter.clear();
        state.processScroll = 0;
        return true;
    }
    if (IsCharacter(event, 'n')) {
        state.dialog = DialogState{};
        state.dialog.kind = DialogKind::CreateProcess;
        state.dialog.input2 = "/examples/producer.txt";
        if (const ProcessInfo* process = SelectedProcess(state)) {
            if (FindFile(state, process->path) != nullptr) state.dialog.input2 = process->path;
        }
        return true;
    }
    if (IsCharacter(event, 's')) {
        SuspendSelected(state);
        return true;
    }
    if (IsCharacter(event, 'w')) {
        WakeSelected(state);
        return true;
    }
    if (IsCharacter(event, 'x') || event == Event::Delete) {
        OpenKillDialog(state);
        return true;
    }
    if (IsCharacter(event, 'r')) {
        ToggleRunning(state);
        return true;
    }
    if (IsCharacter(event, '.')) {
        StepOnce(state);
        return true;
    }
    if (IsCharacter(event, 't')) {
        InspectInTerminal(state);
        return true;
    }
    if (IsCharacter(event, 'f')) {
        LocateProgram(state);
        return true;
    }
    return false;
}

void ActivityMonitorView::ActivateToolbar(AppState& state, int index) {
    switch (index) {
        case 0:
            state.dialog = DialogState{};
            state.dialog.kind = DialogKind::CreateProcess;
            state.dialog.input2 = "/examples/producer.txt";
            break;
        case 1: SuspendSelected(state); break;
        case 2: WakeSelected(state); break;
        case 3: OpenKillDialog(state); break;
        case 4: ToggleRunning(state); break;
        case 5: StepOnce(state); break;
        default: break;
    }
}

void ActivityMonitorView::SuspendSelected(AppState& state) {
    ProcessInfo* process = SelectedProcess(state);
    if (process == nullptr) {
        AppendLog(state, 0, "没有可挂起的进程");
        return;
    }
    if (process->state != "运行" && process->state != "就绪") {
        AppendLog(state, process->pid,
                  "处于" + process->state + "状态，无法挂起；请先唤醒或等待调度");
        return;
    }
    process->state = "挂起";
    process->waitReason = "用户挂起";
    AppendLog(state, process->pid, "RUNNING → SUSPENDED；用户挂起");
}

void ActivityMonitorView::WakeSelected(AppState& state) {
    ProcessInfo* process = SelectedProcess(state);
    if (process == nullptr) {
        AppendLog(state, 0, "没有可唤醒的进程");
        return;
    }
    if (process->state != "挂起") {
        AppendLog(state, process->pid,
                  "处于" + process->state + "状态，无需唤醒；只有挂起进程可唤醒");
        return;
    }
    process->state = "就绪";
    process->waitReason = "—";
    AppendLog(state, process->pid, "SUSPENDED → READY；用户唤醒");
}

void ActivityMonitorView::ToggleRunning(AppState& state) {
    state.running = !state.running;
    AppendLog(state, 0, state.running ? "模拟继续运行" : "模拟已暂停；可单步推进");
}

void ActivityMonitorView::StepOnce(AppState& state) {
    if (state.running) {
        AppendLog(state, 0, "请先暂停模拟，再单步推进一个 tick");
        return;
    }
    AdvanceTick(state);
    AppendLog(state, 0, "单步推进到 t=" + std::to_string(state.tick));
}

void ActivityMonitorView::OpenKillDialog(AppState& state) {
    const ProcessInfo* process = SelectedProcess(state);
    if (process == nullptr) {
        AppendLog(state, 0, "没有选中的进程");
        return;
    }
    state.dialog = DialogState{};
    state.dialog.kind = DialogKind::KillProcess;
    state.dialog.pid = process->pid;
}

void ActivityMonitorView::OpenDetails(AppState& state) {
    const ProcessInfo* process = SelectedProcess(state);
    if (process == nullptr) return;
    state.dialog = DialogState{};
    state.dialog.kind = DialogKind::ProcessDetails;
    state.dialog.pid = process->pid;
}

void ActivityMonitorView::LocateProgram(AppState& state) {
    const ProcessInfo* process = SelectedProcess(state);
    if (process == nullptr) {
        AppendLog(state, 0, "没有选中的进程");
        return;
    }
    const std::string directory = ParentPath(process->path);
    if (state.directories.find(directory) == state.directories.end()) {
        AppendLog(state, process->pid, "程序目录不存在：" + directory);
        return;
    }
    SetCwd(state, directory);
    const std::string name = BaseName(process->path);
    const auto& entries = DirectoryEntries(state, directory);
    for (int index = 0; index < static_cast<int>(entries.size()); ++index) {
        if (entries[static_cast<std::size_t>(index)].name == name) {
            state.selectedFile = index + 1;
            break;
        }
    }
    state.explorerPane = 1;
    state.explorerNotice = "已定位 " + name;
    state.activeTab = 1;
}

void ActivityMonitorView::InspectInTerminal(AppState& state) {
    const ProcessInfo* process = SelectedProcess(state);
    if (process == nullptr) {
        AppendLog(state, 0, "没有选中的进程");
        return;
    }
    PrintProcessInspection(state, process->pid);
    state.activeTab = 2;
}

} // namespace interface
