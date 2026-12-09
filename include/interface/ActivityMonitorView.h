#ifndef OSDESIGN_INTERFACE_ACTIVITY_MONITOR_VIEW_H
#define OSDESIGN_INTERFACE_ACTIVITY_MONITOR_VIEW_H

#include "interface/Model.h"
#include "interface/Theme.h"

#include <chrono>

#include <ftxui/component/event.hpp>
#include <ftxui/dom/elements.hpp>

namespace interface {

// 活动监视器：CPU/内存摘要、进程表、进程操作与模拟控制、日志。
class ActivityMonitorView {
public:
    ftxui::Element Render(const AppState& state) const;
    bool OnEvent(AppState& state, ftxui::Event event);

private:
    mutable theme::HitRegions hits_;
    int lastClickedPid_ = -1;
    std::chrono::steady_clock::time_point lastClick_;
    bool HandleToolbar(AppState& state, const ftxui::Event& event);
    bool HandleTable(AppState& state, const ftxui::Event& event);
    bool HandleSearch(AppState& state, const ftxui::Event& event);
    void ActivateToolbar(AppState& state, int index);
    void SuspendSelected(AppState& state);
    void WakeSelected(AppState& state);
    void ToggleRunning(AppState& state);
    void StepOnce(AppState& state);
    void OpenKillDialog(AppState& state);
    void OpenDetails(AppState& state);
    void LocateProgram(AppState& state);
    void InspectInTerminal(AppState& state);
};

} // namespace interface

#endif // OSDESIGN_INTERFACE_ACTIVITY_MONITOR_VIEW_H
