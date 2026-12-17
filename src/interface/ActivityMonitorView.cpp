#include "interface/ActivityMonitorView.h"

#include "interface/TerminalView.h"
#include "interface/Theme.h"

#include <ftxui/dom/canvas.hpp>
#include <ftxui/dom/node.hpp>

#include <memory>

#include <algorithm>
#include <cmath>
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
constexpr int kThreadWidth = 8;
constexpr int kCpuWidth = 7;
constexpr int kCpuTimeWidth = 8;
constexpr int kMemoryWidth = 6;
constexpr int kPcWidth = 4;
constexpr int kPathWidth = 26;
constexpr int kWaitWidth = 26;
constexpr int kTableRows = 8;
enum MonitorAction { Create, Kill, Toggle, Step, Search, Sort, Schedule, Help, ProcessBase = 1000 };

const char* const kToolbarLabels[] = {"新建进程", "结束进程", "暂停模拟", "单步推进"};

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

Element CpuChart(const std::deque<double>& samples) {
    return ftxui::canvas([samples](ftxui::Canvas& canvas) {
               const int width = canvas.width();
               const int height = canvas.height();
               if (width <= 1 || height <= 1) return;
               // 网格与折线分别着色，交点优先显示折线。
               for (int row = 0; row < height / 4; ++row) {
                   for (int column = 0; column < width / 2; ++column) {
                       const bool vertical = column % 4 == 0 || column == width / 2 - 1;
                       const bool horizontal = row % 2 == 0 || row == height / 4 - 1;
                       ftxui::Cell cell;
                       cell.character =
                           horizontal ? (vertical ? "┼" : "─") : (vertical ? "│" : " ");
                       cell.foreground_color = theme::kGrid;
                       cell.background_color = theme::kPanel;
                       canvas.DrawCell(column * 2, row * 4, cell);
                   }
               }
               const int columns = width / 2;
               const int rows = height / 4;
               if (samples.empty() || columns == 0 || rows == 0) return;
               /**
                * 在字符边界上连接线段：斜线端点与上下边线共用角点，
                * 避免中心横线接斜线时出现半格断口。先插值，再量化到显示高度。
                */
               const double start =
                   columns * static_cast<double>(kCpuWindow - samples.size()) / (kCpuWindow - 1);
               auto heightAt = [&](double x) {
                   const double position =
                       std::clamp(x * (kCpuWindow - 1) / columns -
                                      (kCpuWindow - static_cast<int>(samples.size())),
                                  0.0, static_cast<double>(samples.size() - 1));
                   const auto index = static_cast<std::size_t>(position);
                   const double fraction = position - index;
                   const double percent =
                       index + 1 == samples.size()
                           ? samples[index]
                           : samples[index] * (1.0 - fraction) + samples[index + 1] * fraction;
                   return static_cast<int>(std::lround((100.0 - percent) * rows / 100.0));
               };
               auto draw = [&](int x, int y, const char* glyph) {
                   ftxui::Cell cell;
                   cell.character = glyph;
                   cell.foreground_color = theme::kAccent;
                   cell.background_color = theme::kPanel;
                   canvas.DrawCell(x * 2, y * 4, cell);
               };
               for (int x = std::min(columns - 1, static_cast<int>(std::ceil(start))); x < columns;
                    ++x) {
                   const int left = heightAt(x);
                   const int right = heightAt(x + 1);
                   if (left == right) {
                       draw(x, std::min(left, rows - 1), left == rows ? "▁" : "▔");
                   } else if (std::abs(left - right) == 1) {
                       draw(x, std::min(left, right), left > right ? "╱" : "╲");
                   } else {
                       // 一列内跨越多行时以竖线连接陡峭段，不增加虚假的水平平台。
                       for (int y = std::min(left, right); y < std::max(left, right); ++y)
                           draw(x, y, "│");
                   }
               }
           }) |
           ftxui::flex;
}

// 窄面板改用普通字号，避免百分比占满整张曲线。
class CpuReadout final : public ftxui::Node {
public:
    explicit CpuReadout(const std::string& value)
        : Node({vbox({text(" "), hbox({text(" "), theme::LargePercent(value)}), filler()}),
                vbox({filler(), text(" " + value) | ftxui::bold, filler()})}) {}

    void SetBox(ftxui::Box box) override {
        Node::SetBox(box);
        selected_ = box.x_max - box.x_min + 1 < 17 ? 1 : 0;
        children_[selected_]->SetBox(box);
    }

    void Render(ftxui::Screen& screen) override { children_[selected_]->Render(screen); }

private:
    int selected_ = 0;
};

Element CpuPanel(const AppState& state, int index) {
    const auto& history = state.coreHistory[index];
    const double percent = history.empty() ? 0.0 : history.back();
    Element summary = std::make_shared<CpuReadout>(PercentText(percent, 0)) |
                      ftxui::size(ftxui::WIDTH, ftxui::EQUAL, 17) | ftxui::xflex_shrink;
    return theme::Panel(
        "CPU " + std::to_string(index + 1),
        vbox({
            hbox({
                std::move(summary),
                vbox({YLabel("100"), filler(), YLabel("50"), filler(), YLabel("0")}),
                CpuChart(history) | ftxui::size(ftxui::WIDTH, ftxui::GREATER_THAN, 12) |
                    ftxui::xflex_grow,
                text(" "),
            }) | ftxui::flex,
            hbox({
                text(" 最近 60 tick"),
                filler(),
                text("现在 "),
            }) | ftxui::color(theme::kMuted),
        }));
}

Element MemoryPanel(const AppState& state) {
    return theme::Panel("内存", hbox({
                                    text(" "),
                                    vbox({
                                        text(" "),
                                        theme::LargePercent(PercentText(MemoryPercent(state), 1)),
                                        text(" "),
                                        theme::FlexibleBar(MemoryPercent(state) / 100.0),
                                        filler(),
                                    }) | ftxui::flex,
                                    text(" "),
                                }));
}

Element TableHeader() {
    Elements cells;
    cells.push_back(text(" "));
    cells.push_back(theme::Cell("PID", kPidWidth) | ftxui::color(theme::kMuted));
    cells.push_back(theme::Cell("进程名称", kNameWidth) | ftxui::color(theme::kMuted));
    cells.push_back(theme::Cell("状态", kStateWidth) | ftxui::color(theme::kMuted));
    cells.push_back(theme::Cell("线程数", kThreadWidth) | ftxui::color(theme::kMuted));
    cells.push_back(theme::Cell("CPU %", kCpuWidth) | ftxui::color(theme::kMuted));
    cells.push_back(theme::Cell("CPU(t)", kCpuTimeWidth) | ftxui::color(theme::kMuted));
    cells.push_back(theme::Cell("内存", kMemoryWidth) | ftxui::color(theme::kMuted));
    cells.push_back(theme::Cell("PC", kPcWidth) | ftxui::color(theme::kMuted));
    cells.push_back(theme::Cell("等待原因", kWaitWidth) | ftxui::color(theme::kMuted));
    cells.push_back(theme::Cell("程序路径", kPathWidth) | ftxui::color(theme::kMuted));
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
    cells.push_back(theme::Cell(std::to_string(process.threadCount), kThreadWidth));
    cells.push_back(theme::Cell(PercentText(ProcessCpuPercent(process), 1), kCpuWidth));
    cells.push_back(theme::Cell(std::to_string(process.cpuTime), kCpuTimeWidth));
    cells.push_back(theme::Cell(std::to_string(process.memoryUnits), kMemoryWidth));
    cells.push_back(theme::Cell(PadNumber(process.pc, 2), kPcWidth));
    cells.push_back(theme::Cell(ShortenText(process.waitReason, kWaitWidth - 1), kWaitWidth));
    cells.push_back(theme::Cell(ShortenText(process.path, kPathWidth - 1), kPathWidth));
    cells.push_back(filler());
    return hbox(std::move(cells)) | ftxui::bgcolor(rowBackground) | ftxui::color(theme::kText);
}

Element SearchArea(const AppState& state, theme::HitRegions& hits) {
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
        hits.Bind(Search, std::move(search)),
        text("   "),
        hits.Bind(Sort, text(state.processSortDescending ? "[PID ↓]" : "[PID ↑]") |
                            ftxui::color(theme::kMuted)),
        text(" "),
    });
}

Element ProcessPanel(const AppState& state, theme::HitRegions& hits) {
    const int focusedIcon = state.monitorFocus == 1 ? state.toolbarFocus : -1;
    Elements titleRow;
    titleRow.push_back(text(" "));
    titleRow.push_back(text("进程") | ftxui::bold);
    const auto suspended =
        std::count_if(state.processes.begin(), state.processes.end(),
                      [](const ProcessInfo& process) { return process.state == "挂起"; });
    titleRow.push_back(text("  挂起 " + std::to_string(suspended)) | ftxui::color(theme::kMuted));
    titleRow.push_back(text("  "));
    const auto addIcon = [&titleRow, &hits](std::string_view glyph, const ftxui::Color& color,
                                            int index, int focused) {
        titleRow.push_back(hits.Bind(index, theme::IconButton(glyph, color, focused == index)));
        titleRow.push_back(text(" "));
    };
    addIcon("+", theme::kAccent, Create, focusedIcon);
    addIcon("□", theme::kRed, Kill, focusedIcon);
    titleRow.push_back(text("│") | ftxui::color(theme::kBorder));
    titleRow.push_back(text(" "));
    addIcon(state.running ? "||" : "▶", theme::kText, Toggle, focusedIcon);
    addIcon("↓", state.running ? theme::kBorder : theme::kText, Step, focusedIcon);
    if (focusedIcon >= 0) {
        const char* label =
            focusedIcon == Toggle && !state.running ? "继续模拟" : kToolbarLabels[focusedIcon];
        titleRow.push_back(text(std::string("  ") + label) | ftxui::color(theme::kMuted));
    }
    titleRow.push_back(hits.Bind(Schedule, text("[调度]") | ftxui::color(theme::kMuted)));
    titleRow.push_back(text(" "));
    titleRow.push_back(hits.Bind(Help, text("[帮助]") | ftxui::color(theme::kMuted)));
    titleRow.push_back(filler());
    titleRow.push_back(SearchArea(state, hits));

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
            rows.push_back(
                hits.Bind(ProcessBase + process.pid,
                          ProcessRow(process, process.pid == state.selectedPid, (index % 2) == 0)));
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
            text(entry.action.empty() ? entry.message : entry.action + " → " + entry.message) |
                ftxui::color(theme::kText),
        }));
    }
    lines.push_back(filler());
    return theme::Panel("log", vbox(std::move(lines)));
}

} // namespace

Element ActivityMonitorView::Render(const AppState& state) const {
    hits_.Clear();
    // 统一面板的起始宽度，再等比例伸缩，避免宽终端中固定宽度截断边框。
    const auto column = ftxui::size(ftxui::WIDTH, ftxui::GREATER_THAN, 40) | ftxui::xflex;
    Elements panels;
    for (int i = 0; i < state.kernel->cpuCount(); ++i) {
        panels.push_back(CpuPanel(state, i) | column);
        panels.push_back(text(" ") | ftxui::notflex);
    }
    panels.push_back(MemoryPanel(state) | column);
    return hbox({
        text("  "),
        vbox({
            text(" "),
            hbox(std::move(panels)) | ftxui::size(ftxui::HEIGHT, ftxui::EQUAL, 11),
            text(" "),
            ProcessPanel(state, hits_) | ftxui::flex,
            text(" "),
            LogPanel(state) | ftxui::size(ftxui::HEIGHT, ftxui::EQUAL, 12),
        }) | ftxui::flex,
        text("  "),
    });
}

bool ActivityMonitorView::OnEvent(AppState& state, Event event) {
    if (event.is_mouse()) {
        const auto& mouse = event.mouse();
        const auto* hit = hits_.Find(mouse.x, mouse.y);
        if (hit == nullptr) return false;
        if (mouse.button == ftxui::Mouse::WheelUp || mouse.button == ftxui::Mouse::WheelDown) {
            if (hit->action < ProcessBase) return false;
            MoveProcessSelection(state, mouse.button == ftxui::Mouse::WheelUp ? -1 : 1);
            return true;
        }
        if (mouse.button != ftxui::Mouse::Left || mouse.motion != ftxui::Mouse::Pressed)
            return false;
        const int action = hit->action;
        if (action >= ProcessBase) {
            const int pid = action - ProcessBase;
            const auto now = std::chrono::steady_clock::now();
            const bool doubleClick =
                lastClickedPid_ == pid && now - lastClick_ < std::chrono::milliseconds(400);
            state.selectedPid = pid;
            state.monitorFocus = 0;
            state.processSearch = false;
            lastClickedPid_ = pid;
            lastClick_ = now;
            if (doubleClick) {
                OpenDetails(state);
                lastClickedPid_ = -1;
            }
        } else if (action <= Step) {
            state.monitorFocus = 1;
            state.toolbarFocus = action;
            state.processSearch = false;
            ActivateToolbar(state, action);
        } else if (action == Search) {
            state.processSearch = true;
        } else if (action == Sort) {
            state.processSortDescending = !state.processSortDescending;
            state.processScroll = 0;
            MoveProcessSelection(state, 0);
        } else if (action == Schedule) {
            state.dialog = DialogState{};
            state.dialog.kind = DialogKind::Schedule;
            state.dialog.selection = static_cast<int>(state.policy);
            state.draftPolicy = state.policy;
            state.draftQuantum = state.timeQuantum;
        } else if (action == Help) {
            state.dialog = DialogState{};
            state.dialog.kind = DialogKind::Help;
        }
        return true;
    }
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
        state.toolbarFocus = (state.toolbarFocus + Step) % (Step + 1);
        return true;
    }
    if (event == Event::ArrowRight) {
        state.toolbarFocus = (state.toolbarFocus + 1) % (Step + 1);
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
        case Create:
            state.dialog = DialogState{};
            state.dialog.kind = DialogKind::CreateProcess;
            state.dialog.input2 = "/examples/producer.txt";
            break;
        case Kill: OpenKillDialog(state); break;
        case Toggle: ToggleRunning(state); break;
        case Step: StepOnce(state); break;
        default: break;
    }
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
