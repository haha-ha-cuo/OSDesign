#include "interface/FileExplorerView.h"

#include "interface/Theme.h"

#include <algorithm>
#include <cstddef>
#include <sstream>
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

constexpr int kNameWidth = 34;
constexpr int kTypeWidth = 12;
constexpr int kSizeWidth = 10;
constexpr int kLocationRows = 9;
enum ExplorerAction {
    NewFile,
    NewDirectory,
    Run,
    Edit,
    More,
    Terminal,
    RunAndView,
    LocationBase = 1000,
    FileBase = 2000
};

bool IsCharacter(const Event& event, char lower) {
    if (!event.is_character()) return false;
    const std::string value = event.character();
    if (value.size() != 1) return false;
    char ch = value.front();
    if (ch >= 'A' && ch <= 'Z') ch = static_cast<char>(ch - 'A' + 'a');
    return ch == lower;
}

std::vector<std::string> SplitContent(std::string_view content) {
    std::vector<std::string> lines;
    std::string current;
    for (const char ch : content) {
        if (ch == '\n') {
            lines.push_back(current);
            current.clear();
        } else if (ch != '\r') {
            current.push_back(ch);
        }
    }
    if (!current.empty() || lines.empty()) lines.push_back(current);
    return lines;
}

std::string FullPath(const AppState& state, const FileEntry& entry) {
    return JoinPath(state.cwd, entry.name);
}

std::string ProgramName(const std::string& fileName) {
    const std::size_t dot = fileName.rfind('.');
    if (dot == std::string::npos || dot == 0) return fileName;
    return fileName.substr(0, dot);
}

Element LocationRow(const std::string& path, int depth, bool selected) {
    const std::string label = path == "/" ? "/" : BaseName(path);
    const std::string prefix(static_cast<std::size_t>(depth) * 2, ' ');
    Element row = hbox({
        selected ? text("▌") | ftxui::color(theme::kAccent) : text(" "),
        text(" "),
        text(prefix + label) | ftxui::color(theme::kText),
    });
    return row | ftxui::bgcolor(selected ? theme::kSelection : theme::kPanel);
}

Element LocationPanel(const AppState& state, theme::HitRegions& hits) {
    const auto rows = FlattenDirectories(state);
    const int count = static_cast<int>(rows.size());
    const int maxScroll = std::max(0, count - kLocationRows);
    const int selected = std::clamp(state.selectedLocation, 0, std::max(0, count - 1));
    const int scroll = std::clamp(selected - kLocationRows / 2, 0, maxScroll);

    Elements tree;
    if (rows.empty()) {
        tree.push_back(text("  /") | ftxui::color(theme::kMuted));
    } else {
        const int end = std::min(scroll + kLocationRows, count);
        for (int index = scroll; index < end; ++index) {
            tree.push_back(hits.Bind(LocationBase + index,
                                     LocationRow(rows[static_cast<std::size_t>(index)].first,
                                                 rows[static_cast<std::size_t>(index)].second,
                                                 index == selected)));
        }
    }

    const int used = state.diskUsedBlocks;
    const int total = AppState::diskTotalBlocks;
    const int freeBlocks = std::max(0, total - used);
    const std::string usedText = FormatDiskUsage(used, AppState::diskBlockSize) + " / " +
                                 FormatDiskUsage(total, AppState::diskBlockSize);
    Elements disk;
    disk.push_back(text(" 模拟磁盘") | ftxui::color(theme::kText));
    disk.push_back(text(" "));
    disk.push_back(hbox({text(" " + usedText) | ftxui::color(theme::kMuted)}));
    disk.push_back(hbox({text(" "), theme::SegmentedBar(static_cast<double>(used) / total, 16)}));
    disk.push_back(text(" "));
    disk.push_back(text(" " + std::to_string(used) + " / " + std::to_string(total) + " 块已用") |
                   ftxui::color(theme::kMuted));
    disk.push_back(text(" 每块 " + std::to_string(AppState::diskBlockSize) + " B") |
                   ftxui::color(theme::kMuted));
    disk.push_back(text(" 剩余 " + FormatDiskUsage(freeBlocks, AppState::diskBlockSize)) |
                   ftxui::color(theme::kMuted));

    Element body = vbox({
        vbox(std::move(tree)),
        text(" "),
        hbox({text(" "), ftxui::separator() | ftxui::color(theme::kBorder) | ftxui::flex,
              text(" ")}),
        text(" "),
        vbox(std::move(disk)),
        filler(),
    });
    return theme::Panel("位置", std::move(body));
}

Element FileTableHeader() {
    Elements cells;
    cells.push_back(text(" "));
    cells.push_back(theme::Cell("名称", kNameWidth) | ftxui::color(theme::kMuted));
    cells.push_back(theme::Cell("类型", kTypeWidth) | ftxui::color(theme::kMuted));
    cells.push_back(theme::Cell("大小", kSizeWidth) | ftxui::color(theme::kMuted));
    cells.push_back(filler());
    return hbox(std::move(cells)) | ftxui::bgcolor(theme::kHeader);
}

Element FileTableRow(std::string_view name, std::string_view kind, std::string_view size,
                     bool selected, bool striped) {
    const auto background =
        selected ? theme::kSelection : (striped ? theme::kStripe : theme::kPanel);
    Elements cells;
    cells.push_back(selected ? text("▌") | ftxui::color(theme::kAccent) : text(" "));
    cells.push_back(theme::Cell(name, kNameWidth));
    cells.push_back(theme::Cell(kind, kTypeWidth));
    cells.push_back(theme::Cell(size, kSizeWidth));
    cells.push_back(filler());
    return hbox(std::move(cells)) | ftxui::bgcolor(background) | ftxui::color(theme::kText);
}

std::string CurrentSelectionLabel(const AppState& state) {
    if (state.selectedFile == 0) return "..";
    const FileEntry* entry = SelectedFile(state);
    return entry == nullptr ? "未选择" : entry->name;
}

Element FileListPanel(const AppState& state, theme::HitRegions& hits) {
    const auto& entries = DirectoryEntries(state, state.cwd);
    const std::string title = (state.cwd == "/" ? std::string("/") : BaseName(state.cwd)) + " / " +
                              std::to_string(entries.size()) + " 个项目";

    Elements rows;
    const int totalRows = static_cast<int>(entries.size()) + 1;
    for (int index = 0; index < totalRows; ++index) {
        const bool selected = index == state.selectedFile;
        const bool striped = (index % 2) == 0;
        if (index == 0) {
            rows.push_back(
                hits.Bind(FileBase, FileTableRow("../", "目录", "—", selected, striped)));
            continue;
        }
        const FileEntry& entry = entries[static_cast<std::size_t>(index - 1)];
        rows.push_back(
            hits.Bind(FileBase + index, FileTableRow(entry.name, entry.kind,
                                                     entry.directory ? "—" : FormatSize(entry.size),
                                                     selected, striped)));
    }
    rows.push_back(filler());

    const std::string notice = state.explorerNotice.empty()
                                   ? "已选中 " + CurrentSelectionLabel(state)
                                   : state.explorerNotice;
    Element body = vbox({
        FileTableHeader(),
        vbox(std::move(rows)) | ftxui::flex,
        text(" " + notice) | ftxui::color(theme::kMuted),
        hbox({text(" "), hits.Bind(NewFile, text("[ 新建文件 ]") | ftxui::color(theme::kText)),
              text("  "),
              hits.Bind(NewDirectory, text("[ 新建目录 ]") | ftxui::color(theme::kText)),
              text("  "), hits.Bind(Run, text("[ 运行程序 ]") | ftxui::color(theme::kText)),
              text("  "), hits.Bind(Edit, text("[ 编辑 ]") | ftxui::color(theme::kText)),
              text("  "), hits.Bind(More, text("[ 更多… ]") | ftxui::color(theme::kText))}),
    });
    return theme::Panel(title, std::move(body));
}

Element PreviewAttributes(std::string_view path, std::string_view size, std::string_view blocks,
                          std::string_view access) {
    return vbox({
        theme::LabelValue("路径", path, 10),
        theme::LabelValue("文件大小", size, 10),
        theme::LabelValue("占用块", blocks, 10),
        theme::LabelValue("访问方式", access, 10),
    });
}

Element PreviewPanel(const AppState& state, theme::HitRegions& hits) {
    const FileEntry* entry = SelectedFile(state);
    const bool parent = state.selectedFile == 0;
    const FileEntry* shown = entry;
    std::string title = "预览";
    std::string path;
    std::string kindText;
    std::vector<std::string> contentLines;
    bool program = false;

    if (parent) {
        const std::string parentPath = ParentPath(state.cwd);
        title = "预览 / ..";
        path = parentPath;
        kindText = "上级目录";
        const auto& parentEntries = DirectoryEntries(state, parentPath);
        contentLines.push_back("包含 " + std::to_string(parentEntries.size()) + " 个项目");
    } else if (shown == nullptr) {
        title = "预览";
        kindText = "未选择项目";
    } else {
        title = "预览 / " + shown->name;
        path = FullPath(state, *shown);
        kindText = shown->directory ? "目录" : (shown->kind == "程序" ? "程序文件" : "文本文件");
        program = shown->kind == "程序";
        contentLines = SplitContent(shown->content);
    }

    Elements content;
    content.push_back(text(" " + kindText) | ftxui::color(theme::kMuted));
    content.push_back(text(" "));
    if (shown != nullptr && shown->directory) {
        const auto& children = DirectoryEntries(state, path);
        content.push_back(text(" 包含 " + std::to_string(children.size()) + " 个项目") |
                          ftxui::color(theme::kText));
    } else if (!contentLines.empty()) {
        const int limit = program ? 6 : 8;
        const int count = std::min(limit, static_cast<int>(contentLines.size()));
        for (int index = 0; index < count; ++index) {
            const std::string& line = contentLines[static_cast<std::size_t>(index)];
            if (program) {
                content.push_back(hbox({
                    text(" " + PadNumber(index + 1, 2)) | ftxui::color(theme::kMuted),
                    text("  "),
                    text(line) | ftxui::color(theme::kText),
                }));
            } else {
                content.push_back(text(" " + line) | ftxui::color(theme::kText));
            }
        }
    } else {
        content.push_back(text(" （空文件）") | ftxui::color(theme::kMuted));
    }

    const std::string sizeText =
        shown == nullptr || shown->directory ? "—" : FormatSize(shown->size);
    const std::string blocksText = shown == nullptr ? "—" : shown->blocks;
    const std::string accessText = shown == nullptr ? "—" : shown->access;

    content.push_back(text(" "));
    content.push_back(hbox(
        {text(" "), ftxui::separator() | ftxui::color(theme::kBorder) | ftxui::flex, text(" ")}));
    content.push_back(text(" "));
    content.push_back(PreviewAttributes(path, sizeText, blocksText, accessText));
    content.push_back(filler());
    content.push_back(hbox({text(" "), hits.Bind(Terminal, text("[ 在终端打开此目录 ]") |
                                                               ftxui::color(theme::kText))}));
    content.push_back(text(" "));
    content.push_back(hbox({
        text(" "),
        hits.Bind(RunAndView, text("[ 运行并查看进程 → ]") |
                                  ftxui::color(program ? theme::kText : theme::kMuted)),
        text(program ? "" : "  ") | ftxui::color(theme::kMuted),
    }));
    if (!program) {
        content.push_back(text(" 仅程序文件可运行；目录可在列表中打开") |
                          ftxui::color(theme::kMuted));
    }

    return theme::Panel(ShortenText(title, 34), vbox(std::move(content)));
}

} // namespace

Element FileExplorerView::Render(const AppState& state) const {
    hits_.Clear();
    return hbox({
        text("  "),
        vbox({
            text(" "),
            hbox({
                LocationPanel(state, hits_) | ftxui::size(ftxui::WIDTH, ftxui::EQUAL, 26),
                text(" "),
                FileListPanel(state, hits_) | ftxui::flex,
                text(" "),
                PreviewPanel(state, hits_) | ftxui::size(ftxui::WIDTH, ftxui::EQUAL, 43),
            }) | ftxui::flex,
        }) | ftxui::flex,
        text("  "),
    });
}

bool FileExplorerView::OnEvent(AppState& state, Event event) {
    if (event.is_mouse()) {
        const auto& mouse = event.mouse();
        const auto* hit = hits_.Find(mouse.x, mouse.y);
        if (hit == nullptr) return false;
        const int action = hit->action;
        if (mouse.button == ftxui::Mouse::WheelUp || mouse.button == ftxui::Mouse::WheelDown) {
            const int delta = mouse.button == ftxui::Mouse::WheelUp ? -1 : 1;
            if (action >= FileBase) MoveFileSelection(state, delta);
            else if (action >= LocationBase)
                MoveLocationSelection(state, delta);
            else
                return false;
            return true;
        }
        if (mouse.button != ftxui::Mouse::Left || mouse.motion != ftxui::Mouse::Pressed)
            return false;
        if (action >= FileBase) {
            state.selectedFile = action - FileBase;
            state.explorerPane = 1;
            state.explorerNotice.clear();
            const auto* entry = SelectedFile(state);
            const std::string path =
                state.selectedFile == 0 ? ParentPath(state.cwd) : FullPath(state, *entry);
            const auto now = std::chrono::steady_clock::now();
            const bool doubleClick =
                path == lastClickedPath_ && now - lastClick_ < std::chrono::milliseconds(400);
            lastClickedPath_ = path;
            lastClick_ = now;
            if (state.selectedFile == 0 || entry->directory || doubleClick) {
                OpenSelectedFile(state);
                lastClickedPath_.clear();
            }
        } else if (action >= LocationBase) {
            const auto locations = FlattenDirectories(state);
            SetCwd(state, locations[static_cast<std::size_t>(action - LocationBase)].first);
            state.explorerPane = 0;
        } else {
            state.explorerPane = 1;
            switch (action) {
                case NewFile: OpenCreateDialog(state, false); break;
                case NewDirectory: OpenCreateDialog(state, true); break;
                case Run:
                case RunAndView: RunSelectedProgram(state); break;
                case Edit: EditSelectedFile(state); break;
                case Terminal: OpenTerminalHere(state); break;
                case More:
                    state.dialog = DialogState{};
                    state.dialog.kind = DialogKind::FileActions;
                    break;
            }
        }
        return true;
    }
    if (state.explorerPane == 0) return HandleLocations(state, event);
    return HandleFiles(state, event);
}

bool FileExplorerView::HandleLocations(AppState& state, const Event& event) {
    if (event == Event::ArrowUp) {
        MoveLocationSelection(state, -1);
        return true;
    }
    if (event == Event::ArrowDown) {
        MoveLocationSelection(state, 1);
        return true;
    }
    if (event == Event::PageUp) {
        MoveLocationSelection(state, -kLocationRows);
        return true;
    }
    if (event == Event::PageDown) {
        MoveLocationSelection(state, kLocationRows);
        return true;
    }
    if (event == Event::Tab || event == Event::TabReverse) {
        state.explorerPane = 1;
        return true;
    }
    if (event == Event::Return || event == Event::ArrowRight) {
        const auto rows = FlattenDirectories(state);
        if (!rows.empty()) {
            const int index =
                std::clamp(state.selectedLocation, 0, static_cast<int>(rows.size()) - 1);
            const std::string& path = rows[static_cast<std::size_t>(index)].first;
            if (path != state.cwd) SetCwd(state, path);
            state.explorerPane = 1;
        }
        return true;
    }
    if (event == Event::Backspace || event == Event::ArrowLeft) {
        GoParent(state);
        return true;
    }
    return false;
}

bool FileExplorerView::HandleFiles(AppState& state, const Event& event) {
    if (event == Event::ArrowUp) {
        MoveFileSelection(state, -1);
        return true;
    }
    if (event == Event::ArrowDown) {
        MoveFileSelection(state, 1);
        return true;
    }
    if (event == Event::PageUp) {
        MoveFileSelection(state, -8);
        return true;
    }
    if (event == Event::PageDown) {
        MoveFileSelection(state, 8);
        return true;
    }
    if (event == Event::Tab || event == Event::TabReverse) {
        state.explorerPane = 0;
        return true;
    }
    if (event == Event::Return || event == Event::ArrowRight) {
        OpenSelectedFile(state);
        return true;
    }
    if (event == Event::ArrowLeft || event == Event::Backspace) {
        GoParent(state);
        return true;
    }
    if (IsCharacter(event, 'n')) {
        OpenCreateDialog(state, false);
        return true;
    }
    if (IsCharacter(event, 'd')) {
        OpenCreateDialog(state, true);
        return true;
    }
    if (IsCharacter(event, 'r')) {
        RunSelectedProgram(state);
        return true;
    }
    if (IsCharacter(event, 'e')) {
        EditSelectedFile(state);
        return true;
    }
    if (event == Event::Delete) {
        OpenDeleteDialog(state);
        return true;
    }
    if (IsCharacter(event, 't')) {
        OpenTerminalHere(state);
        return true;
    }
    if (IsCharacter(event, 'm')) {
        state.dialog = DialogState{};
        state.dialog.kind = DialogKind::FileActions;
        return true;
    }
    if (event == Event::Escape) {
        state.explorerNotice.clear();
        return true;
    }
    return false;
}

void FileExplorerView::MoveLocationSelection(AppState& state, int delta) {
    const auto rows = FlattenDirectories(state);
    if (rows.empty()) return;
    const int next =
        std::clamp(state.selectedLocation + delta, 0, static_cast<int>(rows.size()) - 1);
    state.selectedLocation = next;
}

void FileExplorerView::MoveFileSelection(AppState& state, int delta) {
    const auto& entries = DirectoryEntries(state, state.cwd);
    const int last = static_cast<int>(entries.size());
    state.selectedFile = std::clamp(state.selectedFile + delta, 0, last);
    state.explorerNotice.clear();
}

void FileExplorerView::OpenSelectedFile(AppState& state) {
    if (state.selectedFile == 0) {
        GoParent(state);
        return;
    }
    FileEntry* entry = SelectedFile(state);
    if (entry == nullptr) return;
    if (entry->directory) {
        SetCwd(state, FullPath(state, *entry));
        state.explorerPane = 1;
        return;
    }
    if (entry->kind == "程序") {
        RunSelectedProgram(state);
    } else {
        EditSelectedFile(state);
    }
}

void FileExplorerView::GoParent(AppState& state) {
    if (state.cwd == "/") {
        SetNotice(state, "已在根目录");
        return;
    }
    const std::string current = state.cwd;
    const std::string parent = ParentPath(current);
    SetCwd(state, parent);
    const auto& entries = DirectoryEntries(state, parent);
    for (int index = 0; index < static_cast<int>(entries.size()); ++index) {
        if (entries[static_cast<std::size_t>(index)].name == BaseName(current) &&
            entries[static_cast<std::size_t>(index)].directory) {
            state.selectedFile = index + 1;
            break;
        }
    }
}

void FileExplorerView::RunSelectedProgram(AppState& state) {
    FileEntry* entry = SelectedFile(state);
    if (entry == nullptr || entry->directory || entry->kind != "程序") {
        SetNotice(state, "仅程序文件可运行");
        return;
    }
    const std::string path = FullPath(state, *entry);
    if (!AddProcess(state, ProgramName(entry->name), path, state.explorerNotice)) return;
    state.activeTab = 0;
    state.monitorFocus = 0;
}

void FileExplorerView::EditSelectedFile(AppState& state) {
    FileEntry* entry = SelectedFile(state);
    if (entry == nullptr || entry->directory) {
        SetNotice(state, "目录不能编辑；请先打开目录");
        return;
    }
    state.dialog = DialogState{};
    state.dialog.kind = DialogKind::EditFile;
    state.dialog.path = FullPath(state, *entry);
    state.dialog.lines = SplitContent(entry->content);
    state.dialog.cursorLine = 0;
    state.dialog.cursorColumn = 0;
}

void FileExplorerView::OpenDeleteDialog(AppState& state) {
    FileEntry* entry = SelectedFile(state);
    if (entry == nullptr) {
        SetNotice(state, "请选择要删除的文件或目录");
        return;
    }
    state.dialog = DialogState{};
    state.dialog.kind = DialogKind::ConfirmDeleteFile;
    state.dialog.path = FullPath(state, *entry);
    state.dialog.input = entry->name;
}

void FileExplorerView::OpenCreateDialog(AppState& state, bool directory) {
    state.dialog = DialogState{};
    state.dialog.kind = directory ? DialogKind::NewDirectory : DialogKind::NewFile;
    state.dialog.path = state.cwd;
    state.dialog.field = 0;
}

void FileExplorerView::OpenTerminalHere(AppState& state) {
    state.terminalPwd = state.cwd;
    state.activeTab = 2;
}

void FileExplorerView::SetNotice(AppState& state, std::string notice) {
    state.explorerNotice = std::move(notice);
}

} // namespace interface
