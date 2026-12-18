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

void TestTerminalCompletion() {
    using ftxui::Event;
    interface::AppComponent app;
    app.OnEvent(AltDigit('3'));
    auto& state = app.state();
    const auto complete = [&](std::string input, std::string expected) {
        state.terminalInput = input;
        Require(app.OnEvent(Event::Tab), "Tab 未处理");
        Require(state.terminalInput == expected, input + " 补全结果为 " + state.terminalInput);
    };

    Require(state.terminalPwd == "/", "控制台启动目录应为根目录");
    complete("", "");
    Require(!state.terminalLines.empty(), "根目录按 Tab 未列出子目录");
    for (const auto* name : {"examples/", "home/", "logs/"})
        RequireContains(state.terminalLines.back().text, name, "启动目录补全");
    complete("cd ex", "cd examples/");
    complete("ru", "run ");
    complete("cd ..", "cd ../");
    complete("cd ~", "cd ~/");
    app.OnEvent(Event::Return);
    Require(state.terminalPwd == "/home/student", "cd ~ 未回到主目录");
    complete("", "");
    RequireContains(state.terminalLines.back().text, "没有子目录", "主目录");
    const auto home = RenderElement(app.OnRender());
    const auto message = home.find("当前目录没有子目录");
    Require(message != std::string::npos && home.find("console@os ~ %") < message &&
                home.find("console@os ~ %", message) != std::string::npos,
            "空目录提示应位于两行提示符之间");
    complete("cd missing", "cd missing");
    const auto missing = RenderElement(app.OnRender());
    const auto result = missing.find("没有可补全的路径");
    Require(result != std::string::npos && missing.find("console@os ~ % cd missing") < result &&
                missing.find("console@os ~ % cd missing", result) != std::string::npos,
            "没有匹配路径时应在提示下方保留输入");
    complete("ls ../../ex", "ls ../../examples/");
    complete("cd /examples/p", "cd /examples/p");
    complete("run /examples/R", "run /examples/R");
    complete("run /examples/pro", "run /examples/producer.txt");
    complete("run /no/such", "run /no/such");
    complete("echo /ex", "echo /ex");
    complete("cd /", "cd /");
    RequireContains(state.terminalLines.back().text, "examples/", "根目录");
    app.OnEvent(Event::Return);
    complete("", "");
    RequireContains(state.terminalLines.back().text, "home/", "空行 Tab");
    complete("cd ex", "cd examples/");
    app.OnEvent(Event::Return);
    Require(state.terminalPwd == "/examples", "补全后未进入目录");
    complete("run f", "run fcfs_");
    Require(state.terminalLines[state.terminalLines.size() - 2].text ==
                "console@os examples % run f",
            "候选列表上方应回显补全前的命令");
    RequireContains(state.terminalLines.back().text, "fcfs_cpu.txt", "多个程序");
    RequireContains(state.terminalLines.back().text, "fcfs_io.txt", "多个程序");
    complete("run mu", "run multi_");
    RequireContains(state.terminalLines.back().text, "multi_cpu.txt", "多进程计算示例");
    RequireContains(state.terminalLines.back().text, "multi_io.txt", "多进程 I/O 示例");
    complete("run ", "run ");
    Require(state.terminalLines.back().text.find("README.txt") == std::string::npos,
            "普通文本不应出现在程序候选中");
    complete("run pro", "run producer.txt");
    app.OnEvent(Event::ArrowUp);
    Require(state.terminalInput == "cd examples/", "Tab 不应写入历史");
    app.OnEvent(Event::ArrowDown);
    Require(state.terminalInput == "run producer.txt", "未恢复草稿");
    const auto count = state.processes.size();
    app.OnEvent(Event::Return);
    Require(state.processes.size() == count + 1, "补全后未创建进程");

    std::string error;
    for (const auto* name : {"实验甲", "实验申", "my dir"})
        Require(interface::CreateFile(state, "/home/student", name, true, error), error);
    complete("cd ~/实", "cd ~/实验");
    complete("cd ~/实验甲", "cd ~/实验甲/");
    complete("  cd   ~/my", "  cd   ~/my dir/");
    app.OnEvent(Event::Return);
    Require(state.terminalPwd == "/home/student/my dir", "含空格的目录名被截断");
    SendText(app, "pwd");
    app.OnEvent(Event::Return);
    Require(state.terminalLines[state.terminalLines.size() - 2].text == "console@os my dir % pwd",
            "提示符应只显示最后一级目录名");
    Require(state.terminalLines.back().text == "/home/student/my dir", "pwd 应显示完整路径");
}

void TestMonitorClicks() {
    interface::AppComponent app;
    app.state().running = false;
    ClickLabel(app, "consumer");
    Require(app.state().selectedPid == 2, "点击进程行未选择对应 PID");
    ClickLabel(app, " ▶ ");
    Require(app.state().running, "运行按钮未生效");
    ClickLabel(app, " || ");
    Require(!app.state().running && interface::SelectedProcess(app.state())->state == "就绪" &&
                app.state().memoryUsedUnits == 4 &&
                app.state().kernel->readyPids() == std::deque<int>({1, 2, 3, 4}),
            "暂停模拟应只停止自动推进，不应挂起进程或释放主存");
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
    Require(app.state().processes.size() == 5, "点击创建未添加进程");
    ClickLabel(app, " □ ");
    ClickLabel(app, "[ 取消 ]");
    Require(app.state().processes.size() == 5, "取消结束进程仍执行了删除");
    ClickLabel(app, " □ ");
    ClickLabel(app, "[ 确认结束 ]");
    Require(app.state().processes.size() == 4, "点击确认结束未删除进程");
    ClickLabel(app, "[PID ↑]");
    Require(interface::VisibleProcesses(app.state()).front()->pid == 4, "PID 排序按钮无效");
    ClickLabel(app, "[/ 搜索名称或 PID]");
    SendText(app, "consumer");
    Require(interface::VisibleProcesses(app.state()).size() == 1, "点击搜索未接收输入");
    app.OnEvent(ftxui::Event::Escape);
    ClickLabel(app, "[调度]");
    Require(app.state().timeQuantum == 6 && app.state().draftQuantum == 6,
            "默认 RR 时间片应为 6 tick");
    ClickLabel(app, "SJF");
    ClickLabel(app, "[ 应用并重置 ]");
    Require(!app.state().dialog.error.empty() &&
                app.state().policy == interface::SchedulePolicy::Rr,
            "未实现的策略不应显示应用成功");
    ClickLabel(app, "FCFS");
    ClickLabel(app, "[ + ]");
    Require(app.state().draftQuantum == 7, "时间片增加按钮无效");
    ClickLabel(app, "[ − ]");
    ClickLabel(app, "[ 应用并重置 ]");
    Require(app.state().policy == interface::SchedulePolicy::Fcfs && app.state().tick == 0,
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

void TestAutomaticSuspendDisplay() {
    interface::AppComponent app;
    auto& state = app.state();
    state.processes.clear();
    state.kernel =
        std::make_unique<interface::KernelSession>(false, MemoryManager::Layout::Partitioned);
    state.running = false;
    std::string error;
    while (state.processes.size() < Dram::privateMemoryUnits) {
        const std::string path =
            state.processes.size() % 2 == 0 ? "/examples/producer.txt" : "/examples/consumer.txt";
        Require(interface::AddProcess(state, "fill", path, error) != nullptr, error);
    }
    const int first = state.processes.front().pid;
    app.OnEvent(ftxui::Event::Character('n'));
    SendText(app, "overflow");
    app.OnEvent(ftxui::Event::Return);
    Require(state.dialog.kind == interface::DialogKind::None && state.processes.size() == 17 &&
                interface::FindProcess(state, first)->state == "挂起",
            "通过新建对话框添加第 17 个进程未触发挂起");
    const auto text = RenderElement(app.OnRender());
    RequireContains(text, "挂起 1", "进程栏");
    RequireContains(text, "自动换出", "日志");
    state.selectedPid = first;
    state.processScroll = 0;
    RequireContains(RenderElement(app.OnRender()), "就绪挂起", "被换出的进程行");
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
    app.state().coreHistory[0] = {76.0};
    app.state().coreHistory[1] = {34.0};
    app.state().memoryUsedUnits = 10;
    app.state().running = false;
    for (int width : {80, 100, 120, 150, 180, 240}) {
        const auto screen = RenderScreen(app.OnRender(), width);
        const auto [cpuX, cpuY] = FindLabel(screen, "CPU 1");
        const auto [cpu2X, cpu2Y] = FindLabel(screen, "CPU 2");
        const auto [memoryX, memoryY] = FindLabel(screen, "内存");
        Require(cpuY == cpu2Y && cpuY == memoryY && cpuX < cpu2X && cpu2X < memoryX,
                "面板顺序或标题对齐错误");
        std::vector<int> widths;
        int left = 2;
        for (int x = 2; x < width - 2; ++x) {
            if (screen.CellAt(x, cpuY - 1).character != "┐") continue;
            Require(screen.CellAt(left, cpuY - 1).character == "┌", "顶部面板间距错误");
            widths.push_back(x - left + 1);
            left = x + 2;
        }
        Require(widths.size() == 3 && left == width - 1 &&
                    std::ranges::max(widths) - std::ranges::min(widths) <= 1,
                "三个面板应等宽且填满可用空间");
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
        const bool compact = width < 120;
        const auto [cpuValueX, cpuValueY] = FindLabel(screen, compact ? "76%" : "▀▀█ █▀▀");
        const auto [cpu2ValueX, cpu2ValueY] = FindLabel(screen, compact ? "34%" : "▀▀█ █ █");
        Require(cpuValueX == cpuX && cpu2ValueX == cpu2X && cpuValueY == cpu2ValueY &&
                    (compact || cpuValueY == valueY) && valueX == memoryX,
                "CPU、内存百分比位置不协调");
        for (int start : {cpuX, cpu2X}) {
            int cells = 0;
            for (int x = start; x < start + widths.front() - 3; ++x)
                if (screen.CellAt(x, cpuY + 2).foreground_color == interface::theme::kGrid) ++cells;
            Require(cells >= 11, "CPU 曲线可视宽度不足");
        }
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

void TestDemoDisplay() {
    auto state = interface::MakeDemoState();
    interface::TerminalView terminal;
    interface::ExecuteTerminalCommand(state, "resource demo");
    terminal.OnEvent(state, ftxui::Event::PageUp);
    const auto banker = RenderElement(terminal.Render(state), 64, 20);
    RequireContains(banker, "银行家算法", "银行家演示开头");
    RequireContains(banker, "Work+Alloc", "银行家检查表");
    RequireContains(banker, "Finish", "银行家检查表末列");
    RequireContains(banker, "Available=2", "首次申请后的可用量");
    terminal.OnEvent(state, ftxui::Event::PageDown);
    RequireContains(RenderElement(terminal.Render(state), 64, 20), "自动批准 P1", "银行家演示结尾");
    interface::ExecuteTerminalCommand(state, "memlab demo");
    const auto fifo = RenderElement(terminal.Render(state), 64, 16);
    RequireContains(fifo, "淘汰页号", "小窗口 FIFO 表格");
    RequireContains(fifo, "重新读出 42", "小窗口 FIFO 结果");
    RequireContains(fifo, "console@os / %", "小窗口终端输入");

    interface::AppComponent app;
    app.OnEvent(AltDigit('3'));
    SendText(app, "demo system");
    app.OnEvent(ftxui::Event::Return);
    const auto start = RenderElement(app.OnRender(), 80, 24);
    RequireContains(start, "建立页表，逻辑 4 单元", "进程创建");
    Require(start.find("REQUEST") == std::string::npos, "未执行指令时不应提前显示申请结果");
    ftxui::animation::Params advance(ftxui::animation::Duration(2.5F));
    app.OnAnimation(advance);
    interface::ActivityMonitorView monitor;
    const auto narrow = RenderElement(monitor.Render(app.state()), 100, 40);
    RequireContains(narrow, "CPU 1", "窄窗口逻辑 CPU 1");
    RequireContains(narrow, "CPU 2", "窄窗口逻辑 CPU 2");
    RequireContains(narrow, "100%", "逻辑 CPU 1 占用率应为 100%");
    RequireContains(narrow, " 0%", "逻辑 CPU 2 占用率应为 0%");
    RequireContains(narrow, "银行家：试分配不安全", "活动监视器等待原因");
    const auto waiting = RenderElement(app.OnRender(), 80, 24);
    RequireContains(waiting, "试分配不安全", "自动运行到资源等待");
    Require(waiting.find("SEND") == std::string::npos, "资源等待时不应提前显示发信");
    ftxui::animation::Params finish(ftxui::animation::Duration(10.0F));
    app.OnAnimation(finish);
    Require(!app.state().running && app.state().tick == 10, "运行结束应自动停止时钟");
    const auto log = RenderElement(app.OnRender(), 80, 24);
    RequireContains(start, "指令或事件", "运行表头");
    RequireContains(log, "收到消息 42", "联动日志唤醒");
    RequireContains(log, "命中，写入 42", "接收消息后写入私有页");
    RequireContains(log, "FIFO 换出 P1 第 0 页，脏页写回", "最早调入的消息页被换出");
    RequireContains(log, "FIFO 换出 P2 第 0 页，读回 42", "重新调入消息页");
    RequireContains(log, "回收页表，释放主存 2 单元", "联动日志结尾");
    RequireContains(log, "缺页=18  置换=2  写回=1", "联动分页统计");
    RequireContains(log, "空闲主存 16 单元", "资源回收结果");
    Require(log.find("RELEASE 2") < log.find("资源申请获批") &&
                log.find("RECV") < log.find("邮箱为空") &&
                log.find("SEND 1 42") < log.find("收到消息 42") &&
                log.find("COMPUTE 1") < log.find("EXIT 0"),
            "运行过程应按指令、处理结果和唤醒的实际顺序显示");
}

void TestThreadColumn() {
    auto s = interface::MakeDemoState();
    interface::ActivityMonitorView monitor;
    auto check = [&](const std::string& count) {
        const auto screen = RenderScreen(monitor.Render(s), 120, 40);
        const auto x = FindLabel(screen, "线程数").first;
        const auto y = FindLabel(screen, "producer").second;
        Require(screen.CellAt(x, y).character == count, "活动监视器线程数错误");
    };
    check("1");
    interface::ExecuteTerminalCommand(s, "thread add 1 0");
    interface::ExecuteTerminalCommand(s, "thread add 1 0");
    check("3");
    interface::ExecuteTerminalCommand(s, "thread kill 1 2");
    check("2");
    interface::ExecuteTerminalCommand(s, "thread kill 1 3");
    interface::ExecuteTerminalCommand(s, "thread kill 1 1");
    check("0");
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

interface::AppState MakeRrState(int quantum) {
    interface::AppState state;
    // 保留原有单 CPU 实验的时间片和队列顺序断言。
    state.kernel = std::make_unique<interface::KernelSession>(true);
    state.running = false;
    state.timeQuantum = quantum;
    state.files->mkdir("/examples", 0);
    state.files->create("/examples/fcfs_cpu.txt", 0);
    Require(interface::WriteFileContent(state, "/examples/fcfs_cpu.txt", "COMPUTE 1000\nEXIT 0") ==
                FileSystem::Status::Ok,
            "测试程序写入失败");
    interface::RefreshFileState(state);
    for (int pid = 1; pid <= 3; ++pid) {
        std::string error;
        Require(interface::AddProcess(state, "rr_" + std::to_string(pid), "/examples/fcfs_cpu.txt",
                                      error) != nullptr,
                error);
    }
    state.selectedPid = 1;
    return state;
}

void TestUiRoundRobin() {
    for (int quantum : {1, 2, 5, 6, 20}) {
        auto state = MakeRrState(quantum);
        state.processSortDescending = true;
        state.processFilter = "rr_3";
        for (int tick = 0; tick < quantum * 6; ++tick) {
            const int pid = (tick / quantum) % 3 + 1;
            const int previousCpu = interface::FindProcess(state, pid)->cpuTime;
            interface::AdvanceTick(state);
            const auto* executed = interface::FindProcess(state, pid);
            Require(executed->cpuTime == previousCpu + 1 && executed->cpuWindow.back(),
                    "RR 没有按时间片和就绪队列轮转，或受表格排序/筛选影响");
            const bool expired = (tick + 1) % quantum == 0;
            const int nextPid = expired ? pid % 3 + 1 : pid;
            Require(interface::FindProcess(state, nextPid)->state == "运行" &&
                        state.kernel->runningPid() == nextPid &&
                        state.kernel->sliceUsed() == (tick + 1) % quantum,
                    "时间片结束时 UI 未切换进程，或下一轮未重置时间片");
            int running = 0;
            int busy = 0;
            for (const auto& process : state.processes) {
                running += process.state == "运行";
                busy += process.cpuWindow.back();
            }
            Require(running == 1 && busy == 1 && state.cpuBusyWindow.back() &&
                        state.kernel->readyPids().size() == 2,
                    "RR 切换导致空闲 tick、重复运行或重复入队");
        }
        Require(std::abs(interface::CpuPercent(state) - 100.0) < 0.001,
                "连续就绪的 RR 进程仍出现虚假的 CPU 空闲");
    }

    interface::AppComponent app(MakeRrState(2));
    app.OnEvent(ftxui::Event::Character('.'));
    ftxui::animation::Params paused(ftxui::animation::Duration(1.0F));
    app.OnAnimation(paused);
    Require(app.state().tick == 1 && app.state().kernel->sliceUsed() == 1,
            "暂停消耗或重置了当前进程的时间片");
    app.OnEvent(ftxui::Event::Character('.'));
    Require(app.state().kernel->readyPids() == std::deque<int>({3, 1}) &&
                interface::FindProcess(app.state(), 2)->cpuTime == 0,
            "UI 单步未将到期进程入队尾，或把上一 tick 计给了新进程");
    const auto screen = RenderScreen(app.OnRender());
    const auto [x, y] = FindLabel(screen, "rr_2");
    std::string row;
    for (int column = x; column < screen.dimx(); ++column)
        row += screen.CellAt(column, y).character;
    RequireContains(row, "运行", "RR 切换后的进程表");
    bool preemptionLogged = false;
    for (const auto& log : app.state().logs)
        preemptionLogged |=
            log.tick == 2 && log.process == "rr_1" && log.message.find("抢占") != std::string::npos;
    Require(preemptionLogged, "UI 日志未在时间片边界记录抢占");
    app.state().running = true;
    ftxui::animation::Params advance(ftxui::animation::Duration(0.21F));
    app.OnAnimation(advance);
    Require(app.state().tick == 4 && app.state().kernel->runningPid() == 3,
            "自动运行没有使用同一 RR 调度逻辑");
    app.OnEvent(AltDigit('3'));
    SendText(app, "tick 2");
    app.OnEvent(ftxui::Event::Return);
    Require(app.state().tick == 6 && app.state().kernel->runningPid() == 1,
            "终端 tick 没有使用同一 RR 调度逻辑");

    auto solo = MakeRrState(2);
    interface::RemoveProcess(solo, 2);
    interface::RemoveProcess(solo, 3);
    for (int tick = 0; tick < 7; ++tick)
        interface::AdvanceTick(solo);
    Require(solo.processes.front().cpuTime == 7 && solo.processes.front().state == "运行" &&
                solo.kernel->readyPids().empty() && solo.kernel->sliceUsed() == 1,
            "仅一个进程时换片导致空转或重复入队");
    interface::RemoveProcess(solo, 1);
    interface::SyncKernelState(solo);
    interface::AdvanceTick(solo);
    Require(!solo.cpuBusyWindow.back() && solo.kernel->sliceUsed() == 0,
            "无可运行进程时没有正确进入空闲");

    auto fcfs = MakeRrState(1);
    fcfs.policy = interface::SchedulePolicy::Fcfs;
    for (int tick = 0; tick < 10; ++tick)
        interface::AdvanceTick(fcfs);
    Require(fcfs.processes.front().cpuTime == 10 && fcfs.kernel->runningPid() == 1,
            "非 RR 策略被错误地按时间片抢占");
}

void TestUiReadyQueueChanges() {
    auto state = MakeRrState(2);
    interface::ActivityMonitorView monitor;
    const auto logCount = state.logs.size();
    Require(!monitor.OnEvent(state, ftxui::Event::Character('s')) &&
                !monitor.OnEvent(state, ftxui::Event::Character('w')) &&
                state.kernel->readyPids() == std::deque<int>({1, 2, 3}) &&
                state.memoryUsedUnits == 3 && state.logs.size() == logCount,
            "已移除的手动挂起和激活快捷键不应改变进程状态");
    interface::AdvanceTick(state);
    Require(state.kernel->readyPids() == std::deque<int>({2, 3}) && state.kernel->sliceUsed() == 1,
            "单步推进后的调度队列或时间片错误");
    interface::AdvanceTick(state);
    Require(state.kernel->runningPid() == 2 && state.kernel->sliceUsed() == 0,
            "未按真实时间片切换");
    interface::RemoveProcess(state, 2);
    interface::RemoveProcess(state, 1);
    Require(state.kernel->readyPids() == std::deque<int>({3}) && state.kernel->sliceUsed() == 0,
            "结束进程未清理就绪队列或当前时间片");
    interface::AdvanceTick(state);
    std::string error;
    const int added = interface::AddProcess(state, "new_rr", "/examples/fcfs_cpu.txt", error)->pid;
    interface::AdvanceTick(state);
    Require(state.kernel->runningPid() == added &&
                interface::FindProcess(state, 3)->state == "就绪",
            "新建进程没有参与下一轮调度");
    interface::AdvanceTick(state);
    state = interface::MakeDemoState();
    interface::AdvanceTick(state);
    interface::ResetProcessSimulation(state, interface::SchedulePolicy::Rr, 3);
    Require(state.kernel->sliceUsed() == 0 &&
                state.kernel->readyPids() == std::deque<int>({1, 2, 3, 4}),
            "重置实验后仍残留旧就绪队列或时间片");
    for (int tick = 0; tick < 3; ++tick)
        interface::AdvanceTick(state);
    Require(state.kernel->runningPid() == 4 && interface::FindProcess(state, 1)->cpuTime == 3,
            "默认程序未按真实 RR 时间片轮转");
}

void TestCpuHistory() {
    auto state = MakeRrState(5);
    interface::RemoveProcess(state, 2);
    interface::RemoveProcess(state, 3);
    for (int tick = 0; tick < 3; ++tick)
        interface::AdvanceTick(state);
    interface::RemoveProcess(state, 1);
    interface::SyncKernelState(state);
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

    const int previousTick = state.tick;
    interface::AppComponent app(std::move(state));
    app.state().running = false;
    const auto before = app.state().cpuUsageHistory;
    const auto beforeRender = RenderElement(app.OnRender());
    ftxui::animation::Params params(ftxui::animation::Duration(1.0F));
    app.OnAnimation(params);
    Require(app.state().cpuUsageHistory == before && app.state().tick == previousTick &&
                RenderElement(app.OnRender()) == beforeRender,
            "暂停时 CPU 历史或图表发生变化");
    app.OnEvent(ftxui::Event::Character('.'));
    Require(app.state().tick == previousTick + 1 &&
                app.state().cpuUsageHistory.front() == before[1],
            "单步没有同步推进 CPU 历史");
}

void TestCpuChart() {
    interface::ActivityMonitorView monitor;
    interface::AppState state;
    state.kernel = std::make_unique<interface::KernelSession>(true);
    for (int width : {100, 150, 200}) {
        state.coreHistory[0].clear();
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
            state.coreHistory[0].assign(interface::kCpuWindow, percent);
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
        state.coreHistory[0] = {50.0};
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
            state.coreHistory[0].clear();
            for (int index = 0; index < interface::kCpuWindow; ++index) {
                const double t = static_cast<double>(index) / (interface::kCpuWindow - 1);
                const double percent =
                    pattern == 0 ? t * 100.0
                    : pattern == 1
                        ? (1.0 - t) * 100.0
                        : 20.0 + 60.0 * (1.0 - std::abs(2.0 * std::fmod(t * 2.0, 1.0) - 1.0));
                state.coreHistory[0].push_back(percent);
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
        TestDemoDisplay();
        TestTabClicks();
        TestThreadColumn();
        TestTerminalCompletion();
        TestMonitorClicks();
        TestAutomaticSuspendDisplay();
        TestExplorerClicks();
        TestSummaryLayout();
        TestUiRoundRobin();
        TestUiReadyQueueChanges();
        TestCpuHistory();
        TestCpuChart();
        interface::AppState state = interface::MakeDemoState();
        Require(state.processes.size() == 4, "默认进程数量错误");
        Require(state.selectedPid == 1, "默认选中进程错误");
        Require(state.cwd == "/examples", "默认目录错误");
        Require(interface::SelectedFile(state)->name == "producer.txt", "默认选中文件错误");
        Require(interface::CpuPercent(state) == 0, "CPU 采样窗口占用率错误");
        Require(interface::MemoryPercent(state) == 25, "默认四个进程装载后应占用 25% 主存");
        Require(state.cpuBusyWindow.empty(), "启动前不应有伪造的 CPU 采样");
        Require(state.cpuUsageHistory.empty(), "演示数据的 CPU 历史与摘要不一致");

        interface::ActivityMonitorView monitor;
        const auto monitorText = RenderElement(monitor.Render(state));
        for (const std::string label :
             {"CPU 1", "CPU 2", "内存", "进程", "producer", "consumer", "log", "程序路径"}) {
            RequireContains(monitorText, label, "活动监视器");
        }

        interface::FileExplorerView explorer;
        const auto explorerText = RenderElement(explorer.Render(state));
        for (const std::string label :
             {"位置", "模拟磁盘", "examples / 10 个项目", "producer.txt", "预览 / producer.txt",
              "/examples/producer.txt", "[ 新建文件 ]", "64 KiB"}) {
            RequireContains(explorerText, label, "文件资源管理器");
        }

        interface::TerminalView terminal;
        const auto terminalText = RenderElement(terminal.Render(state));
        RequireContains(terminalText, "console@os / %", "终端");

        interface::AppComponent app;
        Require(app.OnEvent(AltDigit('2')), "Alt+2 未处理");
        Require(app.state().activeTab == 1, "Alt+2 未切换到文件资源管理器");
        const int initialFile = app.state().selectedFile;
        Require(app.OnEvent(ftxui::Event::ArrowUp), "文件列表上移未处理");
        Require(app.state().selectedFile == initialFile - 1, "文件选择未移动");
        const auto fileSelectionText = RenderElement(app.OnRender());
        RequireContains(fileSelectionText, "预览 / " + interface::SelectedFile(app.state())->name,
                        "文件预览");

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
        SendText(terminalApp, "inspect 2");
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
        Require(createApp.state().processes.size() == 5, "新建进程失败");
        Require(createApp.state().selectedPid == 5, "新建进程未选中");

        interface::AppComponent killApp;
        killApp.OnEvent(ftxui::Event::Delete);
        Require(killApp.state().dialog.kind == interface::DialogKind::KillProcess,
                "Delete 未打开结束确认");
        killApp.OnEvent(ftxui::Event::Return);
        Require(killApp.state().processes.size() == 3, "结束进程失败");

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
        Require(fileApp.state().diskUsedBlocks ==
                    (FileSystem::BLOCK_COUNT - fileApp.state().files->freeBlocks()),
                "文件磁盘统计不是内核值");

        interface::AppComponent scheduleApp;
        scheduleApp.OnEvent(ftxui::Event::F2);
        Require(scheduleApp.state().dialog.kind == interface::DialogKind::Schedule,
                "F2 未打开调度设置");
        scheduleApp.OnEvent(ftxui::Event::ArrowDown);
        scheduleApp.OnEvent(ftxui::Event::Return);
        Require(!scheduleApp.state().dialog.error.empty(), "未实现策略应显示错误");
        scheduleApp.OnEvent(ftxui::Event::ArrowUp);
        scheduleApp.OnEvent(ftxui::Event::Return);
        Require(scheduleApp.state().policy == interface::SchedulePolicy::Rr, "RR 策略未应用");
        Require(scheduleApp.state().processes.size() == 4, "调度设置未重置实验");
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
