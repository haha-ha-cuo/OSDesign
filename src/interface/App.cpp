#include "interface/App.h"

#include "interface/Theme.h"

#include <ftxui/component/app.hpp>
#include <ftxui/screen/string.hpp>

#include <algorithm>
#include <cctype>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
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

constexpr int kEditorRows = 10;
enum DialogAction {
    Confirm,
    Cancel,
    NameField,
    PathField,
    QuantumMinus,
    QuantumPlus,
    LocateProgram,
    InspectProcess,
    FileOpen,
    FileDelete,
    FileTerminal,
    PolicyBase = 100,
    EditorBase = 200
};

bool IsAltDigit(const Event& event, char digit) {
    return event.input() == std::string("\x1b") + digit;
}

std::string RemoveLastGlyph(std::string value) {
    if (value.empty()) return value;
    while (value.size() > 1 && (static_cast<unsigned char>(value.back()) & 0xC0) == 0x80) {
        value.pop_back();
    }
    value.pop_back();
    return value;
}

std::string Trim(std::string_view textValue) {
    std::size_t begin = 0;
    std::size_t end = textValue.size();
    while (begin < end && std::isspace(static_cast<unsigned char>(textValue[begin])))
        ++begin;
    while (end > begin && std::isspace(static_cast<unsigned char>(textValue[end - 1])))
        --end;
    return std::string(textValue.substr(begin, end - begin));
}

int PolicyIndex(SchedulePolicy policy) {
    switch (policy) {
        case SchedulePolicy::Fcfs: return 0;
        case SchedulePolicy::Sjf: return 1;
        case SchedulePolicy::Rr: return 2;
        case SchedulePolicy::Priority: return 3;
    }
    return 2;
}

SchedulePolicy PolicyFromIndex(int index) {
    switch (index) {
        case 0: return SchedulePolicy::Fcfs;
        case 1: return SchedulePolicy::Sjf;
        case 3: return SchedulePolicy::Priority;
        default: return SchedulePolicy::Rr;
    }
}

Element DialogFrame(std::string_view title, Element body, int width) {
    Element content = vbox({
        hbox({text(" "), text(std::string(title)) | ftxui::bold, filler()}),
        ftxui::separator() | ftxui::color(theme::kBorder),
        std::move(body),
    });
    // 对话框内部先铺一层不透明面板底色，避免底层界面从空白单元格透出。
    return ftxui::dbox({
               theme::SolidBackground(theme::kPanel),
               std::move(content),
           }) |
           ftxui::color(theme::kText) |
           ftxui::borderStyled(ftxui::BorderStyle::LIGHT, theme::kBorder) |
           ftxui::bgcolor(theme::kPanel) | ftxui::size(ftxui::WIDTH, ftxui::EQUAL, width);
}

Element DialogOverlay(Element box) {
    return vbox({
        filler(),
        hbox({filler(), std::move(box), filler()}),
        filler(),
    });
}

Element DialogHint(std::string_view textValue) {
    return hbox({text(" "), theme::DimText(std::string(textValue))});
}

Element ErrorLine(const DialogState& dialog) {
    if (dialog.error.empty()) return text(" ");
    return hbox({text(" "), text(dialog.error) | ftxui::color(theme::kText)});
}

Element InputRow(std::string_view label, const std::string& value, bool active,
                 std::string_view placeholder) {
    Element content;
    if (active) {
        content = hbox({text(value) | ftxui::color(theme::kText), text(" ") | ftxui::inverted});
    } else if (value.empty()) {
        content = text(std::string(placeholder)) | ftxui::color(theme::kMuted);
    } else {
        content = text(value) | ftxui::color(theme::kText);
    }
    return hbox({
        text(" " + theme::FitText(label, 10)) | ftxui::color(theme::kMuted),
        std::move(content),
    });
}

} // namespace

AppComponent::AppComponent(AppState state) : state_(std::move(state)) {}

Element AppComponent::RenderTabPage() const {
    switch (state_.activeTab) {
        case 1: return explorer_.Render(state_);
        case 2: return terminal_.Render(state_);
        default: return monitor_.Render(state_);
    }
}

Element AppComponent::OnRender() {
    Element root = vbox({
                       theme::TabBar(state_.activeTab, tabBoxes_),
                       RenderTabPage() | ftxui::flex,
                   }) |
                   ftxui::bgcolor(theme::kBackground);
    if (state_.dialog.kind != DialogKind::None) {
        root = ftxui::dbox({root | ftxui::dim, RenderDialog()});
    }
    if (state_.running && state_.dialog.kind == DialogKind::None) {
        ftxui::animation::RequestAnimationFrame();
    }
    return root;
}

bool AppComponent::OnEvent(Event event) {
    if (event.is_mouse()) {
        if (state_.dialog.kind != DialogKind::None) return HandleDialogMouse(event);
        const auto& mouse = event.mouse();
        if (mouse.button == ftxui::Mouse::Left && mouse.motion == ftxui::Mouse::Pressed) {
            for (int index = 0; index < static_cast<int>(tabBoxes_.size()); ++index) {
                if (tabBoxes_[static_cast<std::size_t>(index)].Contain(mouse.x, mouse.y)) {
                    SwitchTab(index);
                    return true;
                }
            }
        }
        switch (state_.activeTab) {
            case 0: return monitor_.OnEvent(state_, event);
            case 1: return explorer_.OnEvent(state_, event);
            default: return false;
        }
    }
    if (HandleGlobalEvent(event)) return true;
    if (state_.dialog.kind != DialogKind::None) return HandleDialogEvent(event);

    switch (state_.activeTab) {
        case 1: return explorer_.OnEvent(state_, event);
        case 2: return terminal_.OnEvent(state_, event);
        default: return monitor_.OnEvent(state_, event);
    }
}

void AppComponent::OnAnimation(ftxui::animation::Params& params) {
    if (!state_.running || state_.dialog.kind != DialogKind::None) {
        animationAccumulator_ = 0.0F;
        return;
    }
    animationAccumulator_ += params.duration().count();
    // 联动演示放慢播放速度，模拟时钟和调度规则仍由内核控制。
    const float interval = state_.systemDemo ? 0.8F : 0.1F;
    while (state_.running && animationAccumulator_ >= interval) {
        AdvanceTick(state_);
        animationAccumulator_ -= interval;
    }
    if (state_.running) ftxui::animation::RequestAnimationFrame();
    else
        animationAccumulator_ = 0.0F;
}

bool AppComponent::HandleGlobalEvent(const Event& event) {
    if (IsAltDigit(event, '1')) {
        SwitchTab(0);
        return true;
    }
    if (IsAltDigit(event, '2')) {
        SwitchTab(1);
        return true;
    }
    if (IsAltDigit(event, '3')) {
        SwitchTab(2);
        return true;
    }
    if (event == Event::F1) {
        OpenHelp();
        return true;
    }
    if (event == Event::CtrlQ) {
        if (event.screen_ != nullptr) event.screen_->Exit();
        return true;
    }
    if (state_.dialog.kind != DialogKind::None) return false;
    if (event == Event::F2 && state_.activeTab == 0) {
        OpenSchedule();
        return true;
    }
    return false;
}

void AppComponent::SwitchTab(int tab) {
    state_.activeTab = std::clamp(tab, 0, 2);
    state_.dialog = DialogState{};
}

void AppComponent::OpenHelp() {
    state_.dialog = DialogState{};
    state_.dialog.kind = DialogKind::Help;
}

void AppComponent::OpenSchedule() {
    state_.dialog = DialogState{};
    state_.dialog.kind = DialogKind::Schedule;
    state_.dialog.selection = PolicyIndex(state_.policy);
    state_.draftPolicy = state_.policy;
    state_.draftQuantum = state_.timeQuantum;
}

void AppComponent::CloseDialog() {
    state_.dialog = DialogState{};
}

bool AppComponent::HandleDialogMouse(Event event) {
    const auto& mouse = event.mouse();
    if (mouse.button != ftxui::Mouse::Left || mouse.motion != ftxui::Mouse::Pressed) return true;
    const auto* hit = dialogHits_.Find(mouse.x, mouse.y);
    if (hit == nullptr) return true;
    const int action = hit->action;
    if (action >= EditorBase) {
        auto& dialog = state_.dialog;
        dialog.cursorLine = action - EditorBase;
        const auto& line = dialog.lines[static_cast<std::size_t>(dialog.cursorLine)];
        const int target = std::max(0, mouse.x - hit->box.x_min - 5);
        int width = 0;
        dialog.cursorColumn = 0;
        for (const auto& glyph : ftxui::Utf8ToGlyphs(line)) {
            width += theme::TextWidth(glyph);
            if (width > target) break;
            dialog.cursorColumn += static_cast<int>(glyph.size());
        }
    } else if (action >= PolicyBase) {
        state_.dialog.selection = action - PolicyBase;
        state_.draftPolicy = PolicyFromIndex(state_.dialog.selection);
    } else if (action == Confirm) {
        HandleDialogEvent(state_.dialog.kind == DialogKind::EditFile ? Event::CtrlS
                                                                     : Event::Return);
    } else if (action == Cancel) {
        CloseDialog();
    } else if (action == NameField || action == PathField) {
        state_.dialog.field = action == NameField ? 0 : 1;
    } else if (action == QuantumMinus || action == QuantumPlus) {
        HandleDialogEvent(action == QuantumMinus ? Event::ArrowLeft : Event::ArrowRight);
    } else if (action == LocateProgram || action == InspectProcess) {
        state_.selectedPid = state_.dialog.pid;
        state_.monitorFocus = 0;
        state_.processSearch = false;
        CloseDialog();
        monitor_.OnEvent(state_, Event::Character(action == LocateProgram ? 'f' : 't'));
    } else {
        CloseDialog();
        state_.explorerPane = 1;
        if (action == FileOpen) explorer_.OnEvent(state_, Event::Return);
        if (action == FileDelete) explorer_.OnEvent(state_, Event::Delete);
        if (action == FileTerminal) explorer_.OnEvent(state_, Event::Character('t'));
    }
    return true;
}

bool AppComponent::HandleDialogEvent(const Event& event) {
    if (event == Event::Escape) {
        CloseDialog();
        return true;
    }

    switch (state_.dialog.kind) {
        case DialogKind::FileActions:
            if (event == Event::Return || event == Event::Delete ||
                event == Event::Character('t')) {
                CloseDialog();
                state_.explorerPane = 1;
                explorer_.OnEvent(state_, event);
            }
            return true;
        case DialogKind::Help:
        case DialogKind::ProcessDetails:
            if (event == Event::Return) CloseDialog();
            return true;
        case DialogKind::KillProcess:
            if (event == Event::Return) ConfirmKill();
            return true;
        case DialogKind::CreateProcess:
            if (event == Event::Tab || event == Event::TabReverse) {
                state_.dialog.field = 1 - state_.dialog.field;
                return true;
            }
            if (event == Event::Return) {
                ConfirmCreateProcess();
                return true;
            }
            if (event == Event::Backspace) {
                if (state_.dialog.field == 0) {
                    state_.dialog.input = RemoveLastGlyph(state_.dialog.input);
                } else {
                    state_.dialog.input2 = RemoveLastGlyph(state_.dialog.input2);
                }
                state_.dialog.error.clear();
                return true;
            }
            if (event.is_character()) {
                if (state_.dialog.field == 0) {
                    state_.dialog.input += event.character();
                } else {
                    state_.dialog.input2 += event.character();
                }
                state_.dialog.error.clear();
                return true;
            }
            return true;
        case DialogKind::NewFile:
        case DialogKind::NewDirectory:
            if (event == Event::Return) {
                ConfirmCreateFile();
                return true;
            }
            if (event == Event::Backspace) {
                state_.dialog.input = RemoveLastGlyph(state_.dialog.input);
                state_.dialog.error.clear();
                return true;
            }
            if (event.is_character()) {
                state_.dialog.input += event.character();
                state_.dialog.error.clear();
                return true;
            }
            return true;
        case DialogKind::Schedule:
            if (event == Event::ArrowUp) {
                state_.dialog.selection = (state_.dialog.selection + 3) % 4;
                state_.draftPolicy = PolicyFromIndex(state_.dialog.selection);
                return true;
            }
            if (event == Event::ArrowDown) {
                state_.dialog.selection = (state_.dialog.selection + 1) % 4;
                state_.draftPolicy = PolicyFromIndex(state_.dialog.selection);
                return true;
            }
            if (event == Event::ArrowLeft) {
                state_.draftQuantum = std::max(1, state_.draftQuantum - 1);
                return true;
            }
            if (event == Event::ArrowRight) {
                state_.draftQuantum = std::min(20, state_.draftQuantum + 1);
                return true;
            }
            if (event == Event::Return) {
                if (state_.draftPolicy == SchedulePolicy::Sjf ||
                    state_.draftPolicy == SchedulePolicy::Priority) {
                    state_.dialog.error = "现有内核尚未实现该策略，请选择 FCFS 或 RR";
                    return true;
                }
                ResetProcessSimulation(state_, state_.draftPolicy, state_.draftQuantum);
                state_.activeTab = 0;
                CloseDialog();
                return true;
            }
            return true;
        case DialogKind::ConfirmDeleteFile:
            if (event == Event::Return) {
                ConfirmDeleteFile();
                return true;
            }
            return true;
        case DialogKind::EditFile: {
            DialogState& dialog = state_.dialog;
            if (event == Event::CtrlS) {
                SaveEditor();
                return true;
            }
            if (dialog.lines.empty()) dialog.lines.push_back("");
            dialog.cursorLine =
                std::clamp(dialog.cursorLine, 0, static_cast<int>(dialog.lines.size()) - 1);
            std::string& line = dialog.lines[static_cast<std::size_t>(dialog.cursorLine)];
            dialog.cursorColumn = std::clamp(dialog.cursorColumn, 0, static_cast<int>(line.size()));

            if (event == Event::ArrowLeft) {
                if (dialog.cursorColumn > 0) {
                    int column = dialog.cursorColumn - 1;
                    while (column > 0 &&
                           (static_cast<unsigned char>(line[static_cast<std::size_t>(column)]) &
                            0xC0) == 0x80) {
                        --column;
                    }
                    dialog.cursorColumn = column;
                } else if (dialog.cursorLine > 0) {
                    --dialog.cursorLine;
                    dialog.cursorColumn = static_cast<int>(
                        dialog.lines[static_cast<std::size_t>(dialog.cursorLine)].size());
                }
                return true;
            }
            if (event == Event::ArrowRight) {
                if (dialog.cursorColumn >= static_cast<int>(line.size()) &&
                    dialog.cursorLine + 1 < static_cast<int>(dialog.lines.size())) {
                    ++dialog.cursorLine;
                    dialog.cursorColumn = 0;
                } else if (dialog.cursorColumn < static_cast<int>(line.size())) {
                    int column = dialog.cursorColumn + 1;
                    while (column < static_cast<int>(line.size()) &&
                           (static_cast<unsigned char>(line[static_cast<std::size_t>(column)]) &
                            0xC0) == 0x80) {
                        ++column;
                    }
                    dialog.cursorColumn = column;
                }
                return true;
            }
            if (event == Event::ArrowUp) {
                if (dialog.cursorLine > 0) --dialog.cursorLine;
                dialog.cursorColumn =
                    std::min(dialog.cursorColumn,
                             static_cast<int>(
                                 dialog.lines[static_cast<std::size_t>(dialog.cursorLine)].size()));
                return true;
            }
            if (event == Event::ArrowDown) {
                if (dialog.cursorLine + 1 < static_cast<int>(dialog.lines.size())) {
                    ++dialog.cursorLine;
                }
                dialog.cursorColumn =
                    std::min(dialog.cursorColumn,
                             static_cast<int>(
                                 dialog.lines[static_cast<std::size_t>(dialog.cursorLine)].size()));
                return true;
            }
            if (event == Event::Home) {
                dialog.cursorColumn = 0;
                return true;
            }
            if (event == Event::End) {
                dialog.cursorColumn = static_cast<int>(line.size());
                return true;
            }
            if (event == Event::PageUp) {
                dialog.cursorLine = std::max(0, dialog.cursorLine - 5);
                dialog.cursorColumn =
                    std::min(dialog.cursorColumn,
                             static_cast<int>(
                                 dialog.lines[static_cast<std::size_t>(dialog.cursorLine)].size()));
                return true;
            }
            if (event == Event::PageDown) {
                dialog.cursorLine =
                    std::min(static_cast<int>(dialog.lines.size()) - 1, dialog.cursorLine + 5);
                dialog.cursorColumn =
                    std::min(dialog.cursorColumn,
                             static_cast<int>(
                                 dialog.lines[static_cast<std::size_t>(dialog.cursorLine)].size()));
                return true;
            }
            if (event == Event::Return) {
                const int column = dialog.cursorColumn;
                std::string rest = line.substr(static_cast<std::size_t>(column));
                line.erase(static_cast<std::size_t>(column));
                dialog.lines.insert(dialog.lines.begin() + dialog.cursorLine + 1, rest);
                ++dialog.cursorLine;
                dialog.cursorColumn = 0;
                return true;
            }
            if (event == Event::Backspace) {
                if (dialog.cursorColumn > 0) {
                    const int column = dialog.cursorColumn;
                    int start = column - 1;
                    while (start > 0 &&
                           (static_cast<unsigned char>(line[static_cast<std::size_t>(start)]) &
                            0xC0) == 0x80) {
                        --start;
                    }
                    line.erase(static_cast<std::size_t>(start),
                               static_cast<std::size_t>(column - start));
                    dialog.cursorColumn = start;
                } else if (dialog.cursorLine > 0) {
                    const int previous = dialog.cursorLine - 1;
                    std::string& previousLine = dialog.lines[static_cast<std::size_t>(previous)];
                    dialog.cursorColumn = static_cast<int>(previousLine.size());
                    previousLine += line;
                    dialog.lines.erase(dialog.lines.begin() + dialog.cursorLine);
                    dialog.cursorLine = previous;
                }
                return true;
            }
            if (event == Event::Delete) {
                if (dialog.cursorColumn < static_cast<int>(line.size())) {
                    const int start = dialog.cursorColumn;
                    int end = start + 1;
                    while (end < static_cast<int>(line.size()) &&
                           (static_cast<unsigned char>(line[static_cast<std::size_t>(end)]) &
                            0xC0) == 0x80) {
                        ++end;
                    }
                    line.erase(static_cast<std::size_t>(start),
                               static_cast<std::size_t>(end - start));
                } else if (dialog.cursorLine + 1 < static_cast<int>(dialog.lines.size())) {
                    line += dialog.lines[static_cast<std::size_t>(dialog.cursorLine + 1)];
                    dialog.lines.erase(dialog.lines.begin() + dialog.cursorLine + 1);
                }
                return true;
            }
            if (event == Event::Tab) {
                line.insert(static_cast<std::size_t>(dialog.cursorColumn), "  ");
                dialog.cursorColumn += 2;
                return true;
            }
            if (event.is_character()) {
                const std::string value = event.character();
                line.insert(static_cast<std::size_t>(dialog.cursorColumn), value);
                dialog.cursorColumn += static_cast<int>(value.size());
                return true;
            }
            return true;
        }
        case DialogKind::None: return false;
    }
    return false;
}

void AppComponent::ConfirmKill() {
    const ProcessInfo* process = FindProcess(state_, state_.dialog.pid);
    if (process == nullptr) {
        CloseDialog();
        return;
    }
    const int pid = process->pid;
    RemoveProcess(state_, pid);
    CloseDialog();
}

void AppComponent::ConfirmCreateProcess() {
    const std::string name = Trim(state_.dialog.input);
    if (name.empty()) {
        state_.dialog.error = "进程名称不能为空";
        return;
    }
    const std::string path = NormalizePath("/", state_.dialog.input2);
    const FileEntry* entry = FindFile(state_, path);
    if (entry == nullptr) {
        state_.dialog.error = "程序路径不存在：" + path;
        return;
    }
    if (entry->directory || entry->kind != "程序") {
        state_.dialog.error = "仅程序文件可作为进程映像";
        return;
    }
    if (!AddProcess(state_, name, path, state_.dialog.error)) return;
    state_.activeTab = 0;
    state_.monitorFocus = 0;
    CloseDialog();
}

void AppComponent::ConfirmCreateFile() {
    std::string error;
    const bool directory = state_.dialog.kind == DialogKind::NewDirectory;
    if (!CreateFile(state_, state_.dialog.path, Trim(state_.dialog.input), directory, error)) {
        state_.dialog.error = error;
        return;
    }
    state_.explorerPane = 1;
    CloseDialog();
}

void AppComponent::ConfirmDeleteFile() {
    std::string error;
    if (!DeleteFile(state_, state_.dialog.path, error)) {
        state_.dialog.error = error;
        return;
    }
    state_.explorerPane = 1;
    CloseDialog();
}

void AppComponent::SaveEditor() {
    if (!SaveFileContent(state_, state_.dialog.path, state_.dialog.lines, state_.dialog.error))
        return;
    state_.explorerNotice = "已保存 " + BaseName(state_.dialog.path);
    CloseDialog();
}

Element AppComponent::DialogButtons(std::string_view primary, bool cancel) const {
    Elements buttons;
    buttons.push_back(text(" "));
    buttons.push_back(dialogHits_.Bind(Confirm, text("[ " + std::string(primary) + " ]") |
                                                    ftxui::color(theme::kText) |
                                                    ftxui::bgcolor(theme::kControl)));
    if (cancel) {
        buttons.push_back(text("  "));
        buttons.push_back(dialogHits_.Bind(Cancel, text("[ 取消 ]") | ftxui::color(theme::kMuted)));
    }
    return hbox(std::move(buttons));
}

Element AppComponent::RenderDialog() const {
    dialogHits_.Clear();
    switch (state_.dialog.kind) {
        case DialogKind::Help: return DialogOverlay(RenderHelpDialog());
        case DialogKind::ProcessDetails: return DialogOverlay(RenderProcessDetailsDialog());
        case DialogKind::KillProcess: return DialogOverlay(RenderKillDialog());
        case DialogKind::CreateProcess: return DialogOverlay(RenderCreateProcessDialog());
        case DialogKind::NewFile:
        case DialogKind::NewDirectory: return DialogOverlay(RenderCreateFileDialog());
        case DialogKind::Schedule: return DialogOverlay(RenderScheduleDialog());
        case DialogKind::EditFile: return DialogOverlay(RenderEditorDialog());
        case DialogKind::ConfirmDeleteFile: return DialogOverlay(RenderDeleteDialog());
        case DialogKind::FileActions: return DialogOverlay(RenderFileActionsDialog());
        case DialogKind::None: break;
    }
    return text("");
}

Element AppComponent::RenderHelpDialog() const {
    Elements body;
    auto section = [&body](std::string_view title) {
        body.push_back(text(" " + std::string(title)) | ftxui::bold | ftxui::color(theme::kText));
    };
    section("全局");
    body.push_back(theme::KeyHint("Alt+1/2/3", "切换活动监视器、文件资源管理器与终端"));
    body.push_back(theme::KeyHint("F1", "打开帮助"));
    body.push_back(theme::KeyHint("Ctrl+C / Ctrl+Q", "退出应用"));
    body.push_back(text(" "));
    section("活动监视器");
    body.push_back(theme::KeyHint("↑/↓", "选择进程；Tab 进入图标操作栏"));
    body.push_back(theme::KeyHint("Enter / 双击", "打开进程详情；单击选择进程"));
    body.push_back(theme::KeyHint("n", "新建进程"));
    body.push_back(theme::KeyHint("x", "结束进程（需确认）"));
    body.push_back(theme::KeyHint("r / .", "运行或暂停模拟 / 单步推进"));
    body.push_back(theme::KeyHint("F2", "调度设置；确认后重置实验"));
    body.push_back(theme::KeyHint("/", "按名称或 PID 搜索进程"));
    body.push_back(theme::KeyHint("f / t", "定位程序文件 / 在终端检查选中 PID"));
    body.push_back(text(" "));
    section("文件资源管理器");
    body.push_back(theme::KeyHint("Tab / ↑/↓", "切换位置栏与文件列表 / 选择项目"));
    body.push_back(theme::KeyHint("Enter", "打开目录、运行程序或编辑文本"));
    body.push_back(theme::KeyHint("n / d", "新建文件 / 新建目录"));
    body.push_back(theme::KeyHint("r / e", "运行程序 / 编辑文件"));
    body.push_back(theme::KeyHint("Delete", "删除选中项目"));
    body.push_back(theme::KeyHint("t", "在终端打开当前目录"));
    body.push_back(text(" "));
    section("终端");
    body.push_back(theme::KeyHint("Enter", "执行命令；↑/↓ 历史；Tab 补全"));
    body.push_back(theme::KeyHint("help", "查看可用命令与示例"));
    body.push_back(text(" "));
    body.push_back(DialogButtons("关闭", false));
    return DialogFrame("帮助", vbox(std::move(body)), 78);
}

Element AppComponent::RenderProcessDetailsDialog() const {
    const ProcessInfo* process = FindProcess(state_, state_.dialog.pid);
    if (process == nullptr) {
        return DialogFrame("进程详情", vbox({text(" "), DialogHint("进程已结束")}), 56);
    }
    Elements body;
    body.push_back(theme::LabelValue("PID", std::to_string(process->pid), 10));
    body.push_back(theme::LabelValue("名称", process->name, 10));
    body.push_back(theme::LabelValue("父进程", std::to_string(process->ppid), 10));
    body.push_back(theme::LabelValue("状态", process->state, 10));
    body.push_back(theme::LabelValue("优先级", std::to_string(process->priority), 10));
    body.push_back(theme::LabelValue("CPU %", PercentText(ProcessCpuPercent(*process), 1), 10));
    body.push_back(theme::LabelValue("CPU(t)", std::to_string(process->cpuTime), 10));
    body.push_back(theme::LabelValue("内存", std::to_string(process->memoryUnits) + " 单元", 10));
    body.push_back(theme::LabelValue("PC", PadNumber(process->pc, 2), 10));
    body.push_back(theme::LabelValue(
        "指令剩余", std::to_string(process->instructionRemainingTicks) + " tick", 10));
    body.push_back(
        theme::LabelValue("I/O 剩余", std::to_string(process->ioRemainingTicks) + " tick", 10));
    body.push_back(theme::LabelValue("退出码", std::to_string(process->exitCode), 10));
    body.push_back(theme::LabelValue("程序路径", ShortenText(process->path, 38), 10));
    body.push_back(theme::LabelValue("等待原因", process->waitReason, 10));
    body.push_back(text(" "));
    body.push_back(text(" 线程") | ftxui::bold | ftxui::color(theme::kText));
    body.push_back(text("  TID   状态    PC   CPU(t)") | ftxui::color(theme::kMuted));
    for (const ThreadInfo& thread : process->threads) {
        body.push_back(hbox({
            text("  " + theme::FitText(std::to_string(thread.tid), 5)),
            text(theme::FitText(thread.state, 8)),
            text(theme::FitText(PadNumber(thread.pc, 2), 5)),
            text(std::to_string(thread.cpuTime)),
        }));
    }
    if (process->threads.empty()) body.push_back(text("  无线程") | ftxui::color(theme::kMuted));
    body.push_back(text(" "));
    body.push_back(hbox({
        text(" "),
        dialogHits_.Bind(LocateProgram, text("[ 定位程序 ]")),
        text("  "),
        dialogHits_.Bind(InspectProcess, text("[ 终端检查 ]")),
        text("  "),
        DialogButtons("关闭", false),
    }));
    return DialogFrame("进程详情 / " + process->name, vbox(std::move(body)), 62);
}

Element AppComponent::RenderKillDialog() const {
    const ProcessInfo* process = FindProcess(state_, state_.dialog.pid);
    Elements body;
    if (process == nullptr) {
        body.push_back(text(" "));
        body.push_back(text(" 进程已结束"));
    } else {
        body.push_back(text(" "));
        body.push_back(hbox({
            text(" 确定结束 PID=" + std::to_string(process->pid) + "  ") |
                ftxui::color(theme::kText),
            text(process->name) | ftxui::bold,
            text("？"),
        }));
        body.push_back(text(" 进程内存与 IPC 引用将一并回收，此操作不可撤销。") |
                       ftxui::color(theme::kMuted));
    }
    body.push_back(text(" "));
    body.push_back(DialogButtons("确认结束"));
    return DialogFrame("结束进程", vbox(std::move(body)), 62);
}

Element AppComponent::RenderCreateProcessDialog() const {
    Elements body;
    body.push_back(text(" "));
    body.push_back(dialogHits_.Bind(
        NameField, InputRow("名称", state_.dialog.input, state_.dialog.field == 0, "新进程名")));
    body.push_back(text(" "));
    body.push_back(
        dialogHits_.Bind(PathField, InputRow("程序路径", state_.dialog.input2,
                                             state_.dialog.field == 1, "/examples/...")));
    body.push_back(text(" "));
    body.push_back(ErrorLine(state_.dialog));
    body.push_back(DialogButtons("创建"));
    body.push_back(DialogHint("Tab 切换字段   Enter 创建   Esc 取消"));
    return DialogFrame("新建进程", vbox(std::move(body)), 64);
}

Element AppComponent::RenderCreateFileDialog() const {
    const bool directory = state_.dialog.kind == DialogKind::NewDirectory;
    Elements body;
    body.push_back(text(" "));
    body.push_back(text(" 在 " + state_.dialog.path + " 中新建" + (directory ? "目录" : "文件")) |
                   ftxui::color(theme::kMuted));
    body.push_back(text(" "));
    body.push_back(dialogHits_.Bind(
        NameField, InputRow("名称", state_.dialog.input, true, "名称最多 14 个字符")));
    body.push_back(text(" "));
    body.push_back(ErrorLine(state_.dialog));
    body.push_back(DialogButtons("创建"));
    return DialogFrame(directory ? "新建目录" : "新建文件", vbox(std::move(body)), 62);
}

Element AppComponent::RenderScheduleDialog() const {
    Elements body;
    body.push_back(text(" "));
    for (int index = 0; index < 4; ++index) {
        const SchedulePolicy policy = PolicyFromIndex(index);
        const bool selected = index == state_.dialog.selection;
        const std::string marker = selected ? " ● " : " ○ ";
        body.push_back(dialogHits_.Bind(
            PolicyBase + index,
            hbox({
                text(marker) | ftxui::color(selected ? theme::kText : theme::kMuted),
                text(theme::FitText(SchedulePolicyName(policy), 8)) |
                    ftxui::color(selected ? theme::kText : theme::kMuted),
                text(SchedulePolicyDetail(policy)) |
                    ftxui::color(selected ? theme::kText : theme::kMuted),
            })));
    }
    body.push_back(text(" "));
    body.push_back(hbox({
        text(" 时间片  ") | ftxui::color(theme::kMuted),
        dialogHits_.Bind(QuantumMinus, text("[ − ]")),
        text(" " + std::to_string(state_.draftQuantum) + " ") | ftxui::bold,
        dialogHits_.Bind(QuantumPlus, text("[ + ]")),
        text("  tick（仅 RR 使用）") | ftxui::color(theme::kMuted),
    }));
    body.push_back(text(" "));
    body.push_back(ErrorLine(state_.dialog));
    body.push_back(DialogButtons("应用并重置"));
    body.push_back(DialogHint("↑/↓ 选择策略   ←/→ 调整时间片   Enter 应用并重置实验"));
    return DialogFrame("调度设置", vbox(std::move(body)), 66);
}

Element AppComponent::RenderEditorDialog() const {
    const DialogState& dialog = state_.dialog;
    Elements rows;
    const int lineCount = std::max(1, static_cast<int>(dialog.lines.size()));
    const int scroll =
        std::clamp(dialog.cursorLine - kEditorRows / 2, 0, std::max(0, lineCount - kEditorRows));
    const int end = std::min(scroll + kEditorRows, lineCount);
    for (int index = scroll; index < end; ++index) {
        const std::string emptyLine;
        const std::string& line = index < static_cast<int>(dialog.lines.size())
                                      ? dialog.lines[static_cast<std::size_t>(index)]
                                      : emptyLine;
        if (index == dialog.cursorLine) {
            const int column = std::clamp(dialog.cursorColumn, 0, static_cast<int>(line.size()));
            rows.push_back(dialogHits_.Bind(
                EditorBase + index,
                hbox({
                    text(" " + PadNumber(index + 1, 2) + "  ") | ftxui::color(theme::kMuted),
                    text(line.substr(0, static_cast<std::size_t>(column))) |
                        ftxui::color(theme::kText),
                    text(" ") | ftxui::inverted,
                    text(line.substr(static_cast<std::size_t>(column))) |
                        ftxui::color(theme::kText),
                })));
        } else {
            rows.push_back(dialogHits_.Bind(
                EditorBase + index,
                hbox({
                    text(" " + PadNumber(index + 1, 2) + "  ") | ftxui::color(theme::kMuted),
                    text(line) | ftxui::color(theme::kText),
                })));
        }
    }
    while (static_cast<int>(rows.size()) < kEditorRows)
        rows.push_back(text(" "));

    Elements body;
    body.push_back(text(" "));
    body.push_back(vbox(std::move(rows)));
    body.push_back(text(" "));
    body.push_back(ErrorLine(dialog));
    body.push_back(DialogButtons("保存"));
    body.push_back(DialogHint("Ctrl+S 保存并关闭   Esc 取消   Enter 换行"));
    return DialogFrame("编辑 " + dialog.path, vbox(std::move(body)), 82);
}

Element AppComponent::RenderDeleteDialog() const {
    Elements body;
    body.push_back(text(" "));
    body.push_back(hbox({
        text(" 确定删除 ") | ftxui::color(theme::kText),
        text(state_.dialog.input) | ftxui::bold,
        text("？"),
    }));
    body.push_back(text(" " + state_.dialog.path) | ftxui::color(theme::kMuted));
    body.push_back(text(" 目录必须为空才能删除。") | ftxui::color(theme::kMuted));
    body.push_back(text(" "));
    body.push_back(ErrorLine(state_.dialog));
    body.push_back(DialogButtons("删除"));
    return DialogFrame("删除项目", vbox(std::move(body)), 62);
}

Element AppComponent::RenderFileActionsDialog() const {
    return DialogFrame(
        "文件操作",
        vbox({
            text(" "),
            dialogHits_.Bind(FileOpen, text(" [ 打开选中项目 ]")),
            text(" "),
            dialogHits_.Bind(FileDelete, text(" [ 删除选中项目 ]") | ftxui::color(theme::kRed)),
            text(" "),
            dialogHits_.Bind(FileTerminal, text(" [ 在终端打开此目录 ]")),
            text(" "),
            dialogHits_.Bind(Cancel, text(" [ 关闭 ]")),
        }),
        42);
}

int RunApplication() {
    auto app = ftxui::App::Fullscreen();
    app.TrackMouse(true);
    app.Loop(std::make_shared<AppComponent>());
    return 0;
}

} // namespace interface
