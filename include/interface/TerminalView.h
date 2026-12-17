#ifndef OSDESIGN_INTERFACE_TERMINAL_VIEW_H
#define OSDESIGN_INTERFACE_TERMINAL_VIEW_H

#include "interface/Model.h"

#include <ftxui/component/event.hpp>
#include <ftxui/dom/elements.hpp>

#include <string>
#include <string_view>

namespace interface {

std::string TerminalPrompt(const AppState& state);

// 向终端追加一行。
void AppendTerminal(AppState& state, std::string text, bool error = false);

void PrintThreads(AppState& state, const ProcessInfo& process);

// 执行一条模拟系统命令，帮助与错误信息都会追加到终端输出。
void ExecuteTerminalCommand(AppState& state, std::string_view command);

// 从活动监视器跳转时使用：输出进程摘要并把当前页面切到终端。
void PrintProcessInspection(AppState& state, int pid);

// 终端：提示符、输入行、历史输出与命令补全。
class TerminalView {
public:
    ftxui::Element Render(const AppState& state) const;
    bool OnEvent(AppState& state, const ftxui::Event& event);
};

} // namespace interface

#endif // OSDESIGN_INTERFACE_TERMINAL_VIEW_H
