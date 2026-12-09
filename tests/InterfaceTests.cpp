#include "interface/ActivityMonitorView.h"
#include "interface/App.h"
#include "interface/FileExplorerView.h"
#include "interface/Model.h"
#include "interface/TerminalView.h"

#include <ftxui/dom/node.hpp>
#include <ftxui/screen/screen.hpp>

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>

namespace {

void Require(bool condition, const std::string& message) {
    if (!condition) throw std::runtime_error(message);
}

void RequireContains(const std::string& text, const std::string& needle, const std::string& where) {
    if (text.find(needle) == std::string::npos) {
        throw std::runtime_error(where + " 渲染结果缺少：" + needle);
    }
}

std::string RenderElement(const ftxui::Element& element, int width = 150, int height = 45) {
    auto screen =
        ftxui::Screen::Create(ftxui::Dimension::Fixed(width), ftxui::Dimension::Fixed(height));
    ftxui::Render(screen, element);
    return screen.ToString();
}

void SendText(interface::AppComponent& app, const std::string& text) {
    for (const char ch : text)
        app.OnEvent(ftxui::Event::Character(ch));
}

ftxui::Event AltDigit(char digit) {
    return ftxui::Event::Special(std::string("\x1b") + digit);
}

} // namespace

int main() {
    try {
        interface::AppState state = interface::MakeDemoState();
        Require(state.processes.size() == 5, "默认进程数量错误");
        Require(state.selectedPid == 101, "默认选中进程错误");
        Require(state.cwd == "/examples", "默认目录错误");
        Require(state.selectedFile == 2, "默认选中文件错误");
        Require(std::abs(interface::CpuPercent(state) - 76.67) < 0.2, "CPU 采样窗口占用率错误");
        Require(std::abs(interface::MemoryPercent(state) - 62.5) < 0.01, "内存占用率错误");
        Require(state.cpuBusyWindow.size() == interface::kCpuWindow, "CPU 窗口长度错误");

        interface::ActivityMonitorView monitor;
        const auto monitorText = RenderElement(monitor.Render(state));
        for (const std::string label : {"CPU", "内存", "进程", "76%", "62.5%", "producer",
                                        "consumer", "信号量 empty", "log", "程序路径"}) {
            RequireContains(monitorText, label, "活动监视器");
        }

        interface::FileExplorerView explorer;
        const auto explorerText = RenderElement(explorer.Render(state));
        for (const std::string label :
             {"位置", "模拟磁盘", "examples / 5 个项目", "producer.txt", "预览 / producer.txt",
              "/examples/producer.txt", "[ 新建文件 ]", "3 KiB / 8 KiB"}) {
            RequireContains(explorerText, label, "文件资源管理器");
        }

        interface::TerminalView terminal;
        const auto terminalText = RenderElement(terminal.Render(state));
        RequireContains(terminalText, "student@os ~ %", "终端");

        interface::AppComponent app;
        Require(app.OnEvent(AltDigit('2')), "Alt+2 未处理");
        Require(app.state().activeTab == 1, "Alt+2 未切换到文件资源管理器");
        Require(app.OnEvent(ftxui::Event::ArrowDown), "文件列表下移未处理");
        Require(app.state().selectedFile == 3, "文件选择未移动");
        const auto fileSelectionText = RenderElement(app.OnRender());
        RequireContains(fileSelectionText, "预览 / fcfs_cpu.txt", "文件预览");

        Require(app.OnEvent(AltDigit('3')), "Alt+3 未处理");
        SendText(app, "help");
        Require(app.OnEvent(ftxui::Event::Return), "终端回车未处理");
        bool helpFound = false;
        for (const auto& line : app.state().terminalLines) {
            if (line.text.find("可用命令") != std::string::npos) helpFound = true;
        }
        Require(helpFound, "终端 help 未输出帮助");

        interface::AppComponent terminalApp;
        Require(terminalApp.OnEvent(AltDigit('3')), "Alt+3 未处理");
        SendText(terminalApp, "inspect 102");
        terminalApp.OnEvent(ftxui::Event::Return);
        bool inspectFound = false;
        for (const auto& line : terminalApp.state().terminalLines) {
            if (line.text.find("窗口占用=") != std::string::npos) inspectFound = true;
        }
        Require(inspectFound, "终端 inspect 未输出进程详情");

        interface::AppComponent createApp;
        SendText(createApp, "n");
        Require(createApp.state().dialog.kind == interface::DialogKind::CreateProcess,
                "n 未打开新建进程对话框");
        SendText(createApp, "tester");
        Require(createApp.OnEvent(ftxui::Event::Return), "新建进程回车未处理");
        Require(createApp.state().processes.size() == 6, "新建进程失败");
        Require(createApp.state().selectedPid == 106, "新建进程未选中");

        interface::AppComponent killApp;
        killApp.OnEvent(ftxui::Event::Delete);
        Require(killApp.state().dialog.kind == interface::DialogKind::KillProcess,
                "Delete 未打开结束确认");
        killApp.OnEvent(ftxui::Event::Return);
        Require(killApp.state().processes.size() == 4, "结束进程失败");

        killApp.state().running = false;
        const int beforeStep = killApp.state().tick;
        killApp.OnEvent(ftxui::Event::Character('.'));
        Require(killApp.state().tick == beforeStep + 1, "暂停时单步未推进 tick");

        interface::AppComponent fileApp;
        fileApp.OnEvent(AltDigit('2'));
        SendText(fileApp, "n");
        Require(fileApp.state().dialog.kind == interface::DialogKind::NewFile,
                "n 未打开新建文件对话框");
        SendText(fileApp, "test.txt");
        fileApp.OnEvent(ftxui::Event::Return);
        Require(interface::FindFile(fileApp.state(), "/examples/test.txt") != nullptr,
                "新建文件失败");
        Require(fileApp.state().diskUsedBlocks == 25, "新建文件未占用磁盘块");

        interface::AppComponent scheduleApp;
        scheduleApp.OnEvent(ftxui::Event::F2);
        Require(scheduleApp.state().dialog.kind == interface::DialogKind::Schedule,
                "F2 未打开调度设置");
        scheduleApp.OnEvent(ftxui::Event::ArrowDown);
        scheduleApp.OnEvent(ftxui::Event::Return);
        Require(scheduleApp.state().policy == interface::SchedulePolicy::Priority,
                "调度策略未应用");
        Require(scheduleApp.state().processes.size() == 5, "调度设置未重置实验");
        Require(scheduleApp.state().cpuBusyWindow.empty(), "重置实验后 CPU 采样窗口未清空");

        interface::AppComponent helpApp;
        helpApp.OnEvent(ftxui::Event::F1);
        Require(helpApp.state().dialog.kind == interface::DialogKind::Help, "F1 未打开帮助");
        const auto helpText = RenderElement(helpApp.OnRender());
        RequireContains(helpText, "Alt+1/2/3", "帮助");
        helpApp.OnEvent(ftxui::Event::Escape);
        Require(helpApp.state().dialog.kind == interface::DialogKind::None, "Esc 未关闭帮助");

        std::cout << "界面模型、渲染与交互测试通过\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
