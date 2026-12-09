#include "interface/ActivityMonitorView.h"
#include "interface/App.h"
#include "interface/FileExplorerView.h"
#include "interface/Model.h"
#include "interface/TerminalView.h"
#include "interface/Theme.h"

#include <ftxui/dom/node.hpp>
#include <ftxui/screen/screen.hpp>

#include <algorithm>
#include <cmath>
#include <deque>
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

ftxui::Screen RenderScreen(const ftxui::Element& element, int width = 150, int height = 45) {
    auto screen =
        ftxui::Screen::Create(ftxui::Dimension::Fixed(width), ftxui::Dimension::Fixed(height));
    ftxui::Render(screen, element);
    return screen;
}

std::string RenderElement(const ftxui::Element& element, int width = 150, int height = 45) {
    return RenderScreen(element, width, height).ToString();
}

void SendText(interface::AppComponent& app, const std::string& text) {
    for (const char ch : text)
        app.OnEvent(ftxui::Event::Character(ch));
}

ftxui::Event AltDigit(char digit) {
    return ftxui::Event::Special(std::string("\x1b") + digit);
}

ftxui::Event MouseEvent(int x, int y, ftxui::Mouse::Button button = ftxui::Mouse::Left,
                        ftxui::Mouse::Motion motion = ftxui::Mouse::Pressed) {
    ftxui::Mouse mouse;
    mouse.x = x;
    mouse.y = y;
    mouse.button = button;
    mouse.motion = motion;
    return ftxui::Event::Mouse("", mouse);
}

std::pair<int, int> FindLabel(const ftxui::Screen& screen, const std::string& label,
                              int occurrence = 0, bool skipDim = false) {
    for (int y = 0; y < screen.dimy(); ++y) {
        for (int x = 0; x < screen.dimx(); ++x) {
            if (screen.CellAt(x, y).character.empty() || (skipDim && screen.CellAt(x, y).dim))
                continue;
            std::string text;
            for (int column = x; column < screen.dimx() && text.size() < label.size(); ++column)
                text += screen.CellAt(column, y).character;
            if (text == label && occurrence-- == 0) return {x, y};
        }
    }
    throw std::runtime_error("未找到可点击标签：" + label);
}

void ClickLabel(interface::AppComponent& app, const std::string& label, int occurrence = 0) {
    const auto screen = RenderScreen(app.OnRender());
    while (true) {
        const auto [x, y] = FindLabel(screen, label, occurrence++,
                                      app.state().dialog.kind != interface::DialogKind::None);
        if (!app.OnEvent(MouseEvent(x, y))) continue;
        app.OnEvent(MouseEvent(x, y, ftxui::Mouse::Left, ftxui::Mouse::Released));
        return;
    }
}

void TestMonitorClicks() {
    interface::AppComponent app;
    app.state().running = false;
    ClickLabel(app, "consumer");
    Require(app.state().selectedPid == 102, "点击进程行未选择对应 PID");
    ClickLabel(app, " || ");
    Require(interface::SelectedProcess(app.state())->state == "挂起", "挂起按钮未生效");
    ClickLabel(app, " ▶ ");
    Require(interface::SelectedProcess(app.state())->state == "就绪", "唤醒按钮未生效");
    ClickLabel(app, " ▶ ", 1);
    Require(app.state().running, "运行按钮未生效");
    ClickLabel(app, " || ", 1);
    Require(!app.state().running, "暂停按钮未生效");
    const int tick = app.state().tick;
    ClickLabel(app, " ↓ ");
    Require(app.state().tick == tick + 1, "单步按钮未推进 tick");
    ClickLabel(app, " + ");
    Require(app.state().dialog.kind == interface::DialogKind::CreateProcess, "新建进程按钮无效");
    ClickLabel(app, "程序路径");
    Require(app.state().dialog.field == 1, "点击路径字段未切换输入焦点");
    ClickLabel(app, "名称");
    SendText(app, "mouse_process");
    ClickLabel(app, "[ 创建 ]");
    Require(app.state().processes.size() == 6, "点击创建未添加进程");
    ClickLabel(app, " □ ");
    ClickLabel(app, "[ 取消 ]");
    Require(app.state().processes.size() == 6, "取消结束进程仍执行了删除");
    ClickLabel(app, " □ ");
    ClickLabel(app, "[ 确认结束 ]");
    Require(app.state().processes.size() == 5, "点击确认结束未删除进程");
    ClickLabel(app, "[PID ↑]");
    Require(interface::VisibleProcesses(app.state()).front()->pid == 105, "PID 排序按钮无效");
    ClickLabel(app, "[/ 搜索名称或 PID]");
    SendText(app, "consumer");
    Require(interface::VisibleProcesses(app.state()).size() == 1, "点击搜索未接收输入");
    app.OnEvent(ftxui::Event::Escape);
    ClickLabel(app, "[调度]");
    ClickLabel(app, "SJF");
    ClickLabel(app, "[ + ]");
    Require(app.state().draftQuantum == 6, "时间片增加按钮无效");
    ClickLabel(app, "[ − ]");
    ClickLabel(app, "[ 应用并重置 ]");
    Require(app.state().policy == interface::SchedulePolicy::Sjf && app.state().tick == 0,
            "点击应用未重置调度实验");
    ClickLabel(app, "consumer");
    ClickLabel(app, "consumer");
    Require(app.state().dialog.kind == interface::DialogKind::ProcessDetails, "双击进程未打开详情");
    ClickLabel(app, "[ 定位程序 ]");
    Require(app.state().activeTab == 1, "详情定位程序按钮无效");
    app.OnEvent(AltDigit('1'));
    ClickLabel(app, "[帮助]");
    ClickLabel(app, "[ 关闭 ]");
    Require(app.state().dialog.kind == interface::DialogKind::None, "帮助关闭按钮无效");
}

void TestExplorerClicks() {
    interface::AppComponent app;
    app.state().running = false;
    app.OnEvent(AltDigit('2'));
    ClickLabel(app, "[ 新建文件 ]");
    SendText(app, "mouse.txt");
    ClickLabel(app, "[ 创建 ]");
    Require(interface::FindFile(app.state(), "/examples/mouse.txt") != nullptr, "点击新建文件失败");
    ClickLabel(app, "mouse.txt");
    ClickLabel(app, "[ 编辑 ]");
    SendText(app, "hello");
    ClickLabel(app, "[ 保存 ]");
    Require(interface::FindFile(app.state(), "/examples/mouse.txt")->content == "hello",
            "点击保存失败");
    ClickLabel(app, "[ 更多… ]");
    Require(app.state().dialog.kind == interface::DialogKind::FileActions, "更多未显示文件操作");
    ClickLabel(app, "[ 删除选中项目 ]");
    ClickLabel(app, "[ 取消 ]");
    Require(interface::FindFile(app.state(), "/examples/mouse.txt") != nullptr,
            "取消删除未保留文件");
    ClickLabel(app, "[ 更多… ]");
    ClickLabel(app, "[ 删除选中项目 ]");
    ClickLabel(app, "[ 删除 ]");
    Require(interface::FindFile(app.state(), "/examples/mouse.txt") == nullptr, "点击删除失败");
    ClickLabel(app, "[ 新建目录 ]");
    SendText(app, "mouse_dir");
    ClickLabel(app, "[ 创建 ]");
    ClickLabel(app, "mouse_dir", 1);
    Require(app.state().cwd == "/examples/mouse_dir", "点击目录行未进入目录");
    ClickLabel(app, "../");
    Require(app.state().cwd == "/examples", "点击上级目录无效");
    ClickLabel(app, "student");
    Require(app.state().cwd == "/home/student", "点击位置树未切换目录");
    ClickLabel(app, "[ 在终端打开此目录 ]");
    Require(app.state().activeTab == 2 && app.state().terminalPwd == "/home/student",
            "终端目录按钮无效");
    app.OnEvent(AltDigit('2'));
    ClickLabel(app, "examples");
    ClickLabel(app, "consumer.txt");
    const auto count = app.state().processes.size();
    ClickLabel(app, "[ 运行程序 ]");
    Require(app.state().activeTab == 0 && app.state().processes.size() == count + 1,
            "运行程序按钮无效");
    app.OnEvent(AltDigit('2'));
    ClickLabel(app, "[ 运行并查看进程 → ]");
    Require(app.state().activeTab == 0 && app.state().processes.size() == count + 2,
            "预览运行按钮无效");
}

void TestSummaryLayout() {
    interface::AppComponent app;
    app.state().running = false;
    for (int width : {120, 150, 180}) {
        const auto screen = RenderScreen(app.OnRender(), width);
        const auto [cpuX, cpuY] = FindLabel(screen, "CPU");
        const auto [memoryX, memoryY] = FindLabel(screen, "内存");
        Require(cpuY == memoryY && std::abs(memoryX - width / 2) <= 4, "CPU 与内存面板未等宽");
        const auto [valueX, valueY] = FindLabel(screen, "█▀▀ ▀▀█");
        int barX = -1;
        int barY = -1;
        for (int y = valueY + 3; y < screen.dimy() && barY < 0; ++y)
            for (int x = valueX; x < screen.dimx(); ++x)
                if (screen.CellAt(x, y).character == "█") {
                    barX = x;
                    barY = y;
                    break;
                }
        Require(barY > valueY && barX == valueX, "内存进度条未位于百分比下方并左对齐");
        const auto [cpuValueX, cpuValueY] = FindLabel(screen, "▀▀█ █▀▀");
        Require(cpuValueX > cpuX - 2 && cpuValueY == valueY, "CPU、内存百分比位置不协调");
        int tabLine = 0;
        for (int x = 0; x < width; ++x) {
            const auto& cell = screen.CellAt(x, 2);
            if (cell.foreground_color == interface::theme::kAccent) {
                ++tabLine;
                Require(cell.character == "─", "标签选中条仍为整格色块");
            }
        }
        Require(tabLine > 0 && tabLine < 24, "标签选中条没有缩窄");
    }
}

void TestTabClicks() {
    interface::AppComponent app;
    RenderElement(app.OnRender());
    Require(app.OnEvent(MouseEvent(27, 1)) && app.state().activeTab == 1,
            "点击文件资源管理器标签未切换页面");
    RenderElement(app.OnRender());
    Require(app.OnEvent(MouseEvent(45, 2)) && app.state().activeTab == 2,
            "点击终端标签指示线未切换页面");
    SendText(app, "123");
    Require(app.state().terminalInput == "123", "普通数字未保留为终端输入");
    RenderElement(app.OnRender());
    for (const auto& event :
         {MouseEvent(3, 1, ftxui::Mouse::Right), MouseEvent(3, 1, ftxui::Mouse::WheelDown),
          MouseEvent(3, 1, ftxui::Mouse::Left, ftxui::Mouse::Moved),
          MouseEvent(3, 1, ftxui::Mouse::Left, ftxui::Mouse::Released), MouseEvent(1, 1),
          MouseEvent(80, 1), MouseEvent(3, 3)}) {
        app.OnEvent(event);
        Require(app.state().activeTab == 2, "非标签左键按下事件误触发页面切换");
    }
    Require(app.OnEvent(MouseEvent(3, 1)) && app.state().activeTab == 0,
            "点击活动监视器标签未切换页面");

    // 移动布局并重新渲染，验证命中区域来自实际布局而不是硬编码坐标。
    RenderElement(ftxui::hbox({ftxui::text("     "),
                               ftxui::vbox({ftxui::text(" "), ftxui::text(" "), app.OnRender()})}),
                  180, 50);
    app.OnEvent(MouseEvent(3, 1));
    Require(app.state().activeTab == 0, "布局移动后旧坐标仍然命中标签");
    Require(app.OnEvent(MouseEvent(32, 3)) && app.state().activeTab == 1,
            "布局移动后标签点击区域未更新");

    app.OnEvent(AltDigit('1'));
    SendText(app, "n");
    SendText(app, "draft");
    RenderElement(app.OnRender());
    app.OnEvent(MouseEvent(45, 1));
    Require(app.state().activeTab == 0 &&
                app.state().dialog.kind == interface::DialogKind::CreateProcess &&
                app.state().dialog.input == "draft",
            "标签点击穿透对话框并丢失输入");
}

void TestCpuHistory() {
    interface::AppState state;
    interface::ProcessInfo process;
    process.state = "运行";
    state.processes.push_back(process);
    for (int tick = 0; tick < 4; ++tick)
        interface::AdvanceTick(state);
    Require(state.cpuUsageHistory == std::deque<double>({100.0, 100.0, 100.0, 75.0}),
            "CPU 历史没有记录每个 tick 结束时的窗口占用率");
    for (int tick = 4; tick < interface::kCpuWindow; ++tick)
        interface::AdvanceTick(state);
    const double nextOldest = state.cpuUsageHistory[1];
    interface::AdvanceTick(state);
    Require(state.cpuUsageHistory.size() == interface::kCpuWindow &&
                state.cpuBusyWindow.size() == interface::kCpuWindow &&
                state.cpuUsageHistory.front() == nextOldest,
            "CPU 历史未按最近 60 tick 滚动");
    Require(std::abs(state.cpuUsageHistory.back() - interface::CpuPercent(state)) < 0.001,
            "CPU 折线末端与占用率摘要不一致");

    interface::AppComponent app(state);
    app.state().running = false;
    const auto before = app.state().cpuUsageHistory;
    const auto beforeRender = RenderElement(app.OnRender());
    ftxui::animation::Params params(ftxui::animation::Duration(1.0F));
    app.OnAnimation(params);
    Require(app.state().cpuUsageHistory == before && app.state().tick == state.tick &&
                RenderElement(app.OnRender()) == beforeRender,
            "暂停时 CPU 历史或图表发生变化");
    app.OnEvent(ftxui::Event::Character('.'));
    Require(app.state().tick == state.tick + 1 && app.state().cpuUsageHistory.front() == before[1],
            "单步没有同步推进 CPU 历史");
}

void TestCpuChart() {
    interface::ActivityMonitorView monitor;
    interface::AppState state;
    for (int width : {100, 150, 200}) {
        state.cpuUsageHistory.clear();
        const auto empty = RenderScreen(monitor.Render(state), width);
        ftxui::Box chart{width, -1, 45, -1};
        for (int y = 0; y < empty.dimy(); ++y) {
            for (int x = 0; x < empty.dimx(); ++x) {
                if (empty.CellAt(x, y).foreground_color != interface::theme::kGrid) continue;
                chart.x_min = std::min(chart.x_min, x);
                chart.x_max = std::max(chart.x_max, x);
                chart.y_min = std::min(chart.y_min, y);
                chart.y_max = std::max(chart.y_max, y);
            }
        }
        Require(!chart.IsEmpty(), "空 CPU 历史没有显示网格");
        const int pointHeight = chart.y_max - chart.y_min + 1;
        for (double percent : {0.0, 50.0, 100.0}) {
            state.cpuUsageHistory.assign(interface::kCpuWindow, percent);
            const auto screen = RenderScreen(monitor.Render(state), width);
            const int pointY =
                static_cast<int>(std::lround((100.0 - percent) * pointHeight / 100.0));
            const int lineY = chart.y_min + std::min(pointY, pointHeight - 1);
            for (int y = chart.y_min; y <= chart.y_max; ++y) {
                for (int x = chart.x_min; x <= chart.x_max; ++x) {
                    const auto& cell = screen.CellAt(x, y);
                    Require((cell.foreground_color == interface::theme::kAccent) == (y == lineY),
                            "CPU 占用率未映射到正确高度");
                    if (y == lineY) {
                        Require(cell.character == (percent == 0.0 ? "▁" : "▔"),
                                "CPU 折线混入网格点或未连续连接");
                    }
                    Require(cell.background_color == interface::theme::kPanel,
                            "CPU 网格或折线背景与面板不一致");
                }
            }
        }
        state.cpuUsageHistory = {50.0};
        const auto single = RenderScreen(monitor.Render(state), width);
        int points = 0;
        for (int y = chart.y_min; y <= chart.y_max; ++y) {
            for (int x = chart.x_min; x <= chart.x_max; ++x) {
                if (single.CellAt(x, y).foreground_color != interface::theme::kAccent) continue;
                ++points;
                Require(x == chart.x_max, "不足 60 tick 时 CPU 采样未右对齐");
            }
        }
        Require(points == 1, "单个 CPU 采样点未显示");

        for (int pattern = 0; pattern < 3; ++pattern) {
            state.cpuUsageHistory.clear();
            for (int index = 0; index < interface::kCpuWindow; ++index) {
                const double t = static_cast<double>(index) / (interface::kCpuWindow - 1);
                const double percent =
                    pattern == 0 ? t * 100.0
                    : pattern == 1
                        ? (1.0 - t) * 100.0
                        : 20.0 + 60.0 * (1.0 - std::abs(2.0 * std::fmod(t * 2.0, 1.0) - 1.0));
                state.cpuUsageHistory.push_back(percent);
            }
            const auto slope = RenderScreen(monitor.Render(state), width);
            int rising = 0;
            int falling = 0;
            int previousEnd = -1;
            for (int x = chart.x_min; x <= chart.x_max; ++x) {
                int lineCells = 0;
                for (int y = chart.y_min; y <= chart.y_max; ++y) {
                    const auto& cell = slope.CellAt(x, y);
                    if (cell.foreground_color != interface::theme::kAccent) continue;
                    ++lineCells;
                    int start = y - chart.y_min;
                    int end = start;
                    if (cell.character == "╱") {
                        ++start;
                        ++rising;
                    } else if (cell.character == "╲") {
                        ++end;
                        ++falling;
                    } else if (cell.character == "▁") {
                        ++start;
                        ++end;
                    } else
                        Require(cell.character == "▔", "CPU 缓坡仍使用横竖转角或点阵");
                    Require(previousEnd < 0 || start == previousEnd,
                            "斜线与相邻线段的端点没有相接");
                    previousEnd = end;
                }
                Require(lineCells == 1, "CPU 缓坡断开或出现多余的竖直台阶");
            }
            Require(pattern == 1 || rising > 0, "上升段没有斜线");
            Require(pattern == 0 || falling > 0, "下降段没有斜线");
            if (pattern < 2) {
                const int leftY = pattern == 0 ? chart.y_max : chart.y_min;
                const int rightY = pattern == 0 ? chart.y_min : chart.y_max;
                Require(slope.CellAt(chart.x_min, leftY).foreground_color ==
                                interface::theme::kAccent &&
                            slope.CellAt(chart.x_max, rightY).foreground_color ==
                                interface::theme::kAccent,
                        "CPU 斜线的 0% / 100% 端点不正确");
            }
        }
    }
}

} // namespace

int main() {
    try {
        TestTabClicks();
        TestMonitorClicks();
        TestExplorerClicks();
        TestSummaryLayout();
        TestCpuHistory();
        TestCpuChart();
        interface::AppState state = interface::MakeDemoState();
        Require(state.processes.size() == 5, "默认进程数量错误");
        Require(state.selectedPid == 101, "默认选中进程错误");
        Require(state.cwd == "/examples", "默认目录错误");
        Require(state.selectedFile == 2, "默认选中文件错误");
        Require(std::abs(interface::CpuPercent(state) - 76.67) < 0.2, "CPU 采样窗口占用率错误");
        Require(std::abs(interface::MemoryPercent(state) - 62.5) < 0.01, "内存占用率错误");
        Require(state.cpuBusyWindow.size() == interface::kCpuWindow, "CPU 窗口长度错误");
        Require(state.cpuUsageHistory.size() == interface::kCpuWindow &&
                    state.cpuUsageHistory.back() == interface::CpuPercent(state),
                "演示数据的 CPU 历史与摘要不一致");

        interface::ActivityMonitorView monitor;
        const auto monitorText = RenderElement(monitor.Render(state));
        for (const std::string label : {"CPU", "内存", "进程", "▀▀█ █▀▀", "█▀▀ ▀▀█", "producer",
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
        Require(scheduleApp.state().cpuUsageHistory.empty(), "重置实验后 CPU 折线历史未清空");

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
