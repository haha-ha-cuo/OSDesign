#ifndef OSDESIGN_INTERFACE_APP_H
#define OSDESIGN_INTERFACE_APP_H

#include "interface/ActivityMonitorView.h"
#include "interface/FileExplorerView.h"
#include "interface/Model.h"
#include "interface/TerminalView.h"

#include <ftxui/component/animation.hpp>
#include <ftxui/component/component_base.hpp>
#include <ftxui/component/event.hpp>
#include <ftxui/dom/elements.hpp>
#include <ftxui/screen/box.hpp>

#include <array>

namespace interface {

// 应用外壳：顶部标签、三个工作界面、对话框与跨界面动作。
class AppComponent : public ftxui::ComponentBase {
public:
    explicit AppComponent(AppState state = MakeDemoState());

    ftxui::Element OnRender() override;
    bool OnEvent(ftxui::Event event) override;
    void OnAnimation(ftxui::animation::Params& params) override;

    const AppState& state() const { return state_; }
    AppState& state() { return state_; }

private:
    bool HandleGlobalEvent(const ftxui::Event& event);
    bool HandleDialogEvent(const ftxui::Event& event);
    bool HandleDialogMouse(ftxui::Event event);
    void SwitchTab(int tab);
    void OpenHelp();
    void OpenSchedule();
    void CloseDialog();
    void ConfirmKill();
    void ConfirmCreateProcess();
    void ConfirmCreateFile();
    void ConfirmDeleteFile();
    void SaveEditor();

    ftxui::Element RenderDialog() const;
    ftxui::Element RenderHelpDialog() const;
    ftxui::Element RenderProcessDetailsDialog() const;
    ftxui::Element RenderKillDialog() const;
    ftxui::Element RenderCreateProcessDialog() const;
    ftxui::Element RenderCreateFileDialog() const;
    ftxui::Element RenderScheduleDialog() const;
    ftxui::Element RenderEditorDialog() const;
    ftxui::Element RenderDeleteDialog() const;
    ftxui::Element RenderFileActionsDialog() const;
    ftxui::Element DialogButtons(std::string_view primary, bool cancel = true) const;
    ftxui::Element RenderTabPage() const;

    AppState state_;
    ActivityMonitorView monitor_;
    FileExplorerView explorer_;
    TerminalView terminal_;
    mutable theme::HitRegions dialogHits_;
    std::array<ftxui::Box, 3> tabBoxes_{{{0, -1, 0, -1}, {0, -1, 0, -1}, {0, -1, 0, -1}}};
    float animationAccumulator_ = 0.0F;
};

// 启动全屏 FTXUI 应用，返回进程退出码。
int RunApplication();

} // namespace interface

#endif // OSDESIGN_INTERFACE_APP_H
