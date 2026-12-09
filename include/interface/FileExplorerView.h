#ifndef OSDESIGN_INTERFACE_FILE_EXPLORER_VIEW_H
#define OSDESIGN_INTERFACE_FILE_EXPLORER_VIEW_H

#include "interface/Model.h"
#include "interface/Theme.h"

#include <chrono>

#include <ftxui/component/event.hpp>
#include <ftxui/dom/elements.hpp>

namespace interface {

// 文件资源管理器：位置树、模拟磁盘摘要、文件列表与预览。
class FileExplorerView {
public:
    ftxui::Element Render(const AppState& state) const;
    bool OnEvent(AppState& state, ftxui::Event event);

private:
    mutable theme::HitRegions hits_;
    std::string lastClickedPath_;
    std::chrono::steady_clock::time_point lastClick_;
    bool HandleLocations(AppState& state, const ftxui::Event& event);
    bool HandleFiles(AppState& state, const ftxui::Event& event);
    void MoveLocationSelection(AppState& state, int delta);
    void MoveFileSelection(AppState& state, int delta);
    void OpenSelectedFile(AppState& state);
    void GoParent(AppState& state);
    void RunSelectedProgram(AppState& state);
    void EditSelectedFile(AppState& state);
    void OpenDeleteDialog(AppState& state);
    void OpenCreateDialog(AppState& state, bool directory);
    void OpenTerminalHere(AppState& state);
    void SetNotice(AppState& state, std::string notice);
};

} // namespace interface

#endif // OSDESIGN_INTERFACE_FILE_EXPLORER_VIEW_H
