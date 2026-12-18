#include "interface/App.h"
#include "interface/TerminalView.h"
#include <iostream>
#include <sstream>
#include <stdexcept>

namespace {
using namespace interface;
void Require(bool value, const std::string& message) {
    if (!value) throw std::runtime_error(message);
}
void Command(AppState& state, const std::string& command) {
    ExecuteTerminalCommand(state, command);
}
void LastContains(const AppState& state, const std::string& text) {
    Require(!state.terminalLines.empty() &&
                state.terminalLines.back().text.find(text) != std::string::npos,
            "终端输出缺少 " + text +
                (state.terminalLines.empty() ? "" : "；实际：" + state.terminalLines.back().text));
}
void Program(AppState& state, const std::string& path, const std::string& source) {
    state.files->mkdir("/examples", 0);
    Require(state.files->create(path, 0) == FileSystem::Status::Ok, "程序文件创建失败");
    Require(WriteFileContent(state, path, source) == FileSystem::Status::Ok, "程序文件写入失败");
    RefreshFileState(state);
}
int Process(AppState& state, const std::string& path) {
    std::string error;
    const auto* process = AddProcess(state, "test", path, error);
    Require(process != nullptr, error);
    return process->pid;
}
AppState TwoProcesses() {
    AppState state;
    state.running = false;
    Program(state, "/examples/cpu.txt", "COMPUTE 100\nEXIT 0");
    Process(state, "/examples/cpu.txt");
    Process(state, "/examples/cpu.txt");
    return state;
}

void TestFilesAndEditor() {
    auto state = TwoProcesses();
    std::string error, content;
    Require(CreateFile(state, "/examples", "edit.txt", false, error), error);
    Require(SaveFileContent(state, "/examples/edit.txt", {std::string(3000, 'x')}, error), error);
    FileSystem::Stat info;
    Require(state.files->stat("/examples/edit.txt", 0, info) == FileSystem::Status::Ok &&
                info.size == 3000,
            "编辑器没有写入内核文件系统");
    Require(state.diskUsedBlocks == (FileSystem::BLOCK_COUNT - state.files->freeBlocks()) &&
                AppState::diskBlockSize == 1024,
            "磁盘统计仍然使用虚构块数或块大小");
    const int beforeShrink = (FileSystem::BLOCK_COUNT - state.files->freeBlocks());
    Require(SaveFileContent(state, "/examples/edit.txt", {"abc"}, error), error);
    ReadFileContent(state, "/examples/edit.txt", content);
    Require(content == "abc" &&
                (FileSystem::BLOCK_COUNT - state.files->freeBlocks()) < beforeShrink,
            "缩短保存没有清除旧尾部并回收块");
    FCB* readOnly = nullptr;
    Require(state.files->open("/examples/edit.txt", nullptr, true, false, readOnly) ==
                    FileSystem::Status::Ok &&
                state.files->truncate(readOnly, 0) == FileSystem::Status::PermissionDenied,
            "截短接口允许只读句柄修改内容");
    state.files->close(readOnly, nullptr);
    Command(state, "fs link /examples/edit.txt /examples/alias.txt");
    Command(state, "fs write /examples/alias.txt 1 Z");
    ReadFileContent(state, "/examples/edit.txt", content);
    Require(content == "aZc", "硬链接没有访问同一个 inode");
    Command(state, "fs chmod /examples/edit.txt 4 4");
    Command(state, "fs access 1 /examples/edit.txt w");
    LastContains(state, "PermissionDenied");
    Command(state, "fs access 1 /examples/edit.txt r");
    LastContains(state, "Ok");
    for (const auto* command : {"fs readrec /examples/edit.txt 0",
                                "fs writerec /examples/edit.txt 0 xyz", "fs cache", "fs sync"}) {
        Command(state, command);
        LastContains(state, "当前内核不支持");
        Require(state.terminalLines.back().error, "已移除能力未明确报错");
    }
    ReadFileContent(state, "/examples/edit.txt", content);
    Require(content == "aZc", "不可用记录命令修改了文件");
    Command(state, "fs df");
    LastContains(state, "free=" + std::to_string(state.files->freeBlocks()));
    Require(CreateFile(state, "/examples", "indexed.txt", false, error), error);
    Command(state, "disk sstf 50 10 60 20");
    LastContains(state, "order=[60, 20, 10] distance=60");
    Require(!DeleteFile(state, "/examples", error), "非空目录被 UI 强行删除");
    Require(CreateFile(state, "/", "empty", true, error) && DeleteFile(state, "/empty", error),
            error);

    AppComponent app(std::move(state));
    app.state().dialog.kind = DialogKind::EditFile;
    app.state().dialog.path = "/examples/edit.txt";
    app.state().dialog.lines = {std::string(100000, 'x')};
    app.OnEvent(ftxui::Event::CtrlS);
    Require(app.state().dialog.kind == DialogKind::EditFile && !app.state().dialog.error.empty(),
            "磁盘满时编辑器仍关闭并提示保存成功");
    ReadFileContent(app.state(), "/examples/edit.txt", content);
    Require(content == "aZc", "扩写失败清空了原文件内容");
    Require(app.state().diskUsedBlocks ==
                (FileSystem::BLOCK_COUNT - app.state().files->freeBlocks()),
            "写失败后磁盘统计没有同步");
}

void TestIpcAndResources() {
    auto state = TwoProcesses();
    Command(state, "ipc send 1 2 42");
    Command(state, "ipc recv 2");
    LastContains(state, "sender=1 value=42");
    Command(state, "ipc recv 2");
    LastContains(state, "WouldBlock");
    Require(FindProcess(state, 2)->state == "就绪", "终端接收不应阻塞进程");
    Command(state, "ipc create 1 area 2");
    Command(state, "ipc attach 2 area");
    Command(state, "ipc write 1 area 1 99");
    Command(state, "ipc read 2 area 1");
    LastContains(state, "99");
    Command(state, "pipe create 2 1 1");
    LastContains(state, "pipe=1");
    Command(state, "pipe write 1 1 77");
    LastContains(state, "Done");
    Command(state, "pipe write 1 1 88");
    LastContains(state, "WouldBlock");
    Command(state, "pipe read 1 2");
    LastContains(state, "77");
    Command(state, "pipe close 1 1 w");
    Command(state, "pipe read 1 2");
    LastContains(state, "EndOfFile");

    Command(state, "mem write 1 0 11");
    Command(state, "mem write 2 0 22");
    Require(state.memoryUsedUnits == 2, "恢复前两个进程应各驻留一页");
    Command(state, "resource init detection 1 1");
    Command(state, "resource register 1 1 1");
    Command(state, "resource register 2 1 1");
    Command(state, "resource request 1 1 0");
    LastContains(state, "Granted");
    Command(state, "resource request 2 0 1");
    Command(state, "resource request 1 0 1");
    LastContains(state, "可用资源不足");
    Command(state, "resource request 2 1 0");
    Command(state, "resource deadlock");
    LastContains(state, "[1, 2]");
    Command(state, "resource recover");
    LastContains(state, "victim=2");
    Require(!FindProcess(state, 2) && state.memoryUsedUnits == 1,
            "恢复死锁没有终止内核选出的受害进程");
    Command(state, "ipc send 1 2 1");
    Require(state.terminalLines.back().error, "退出后 IPC 引用未回收");
    RemoveProcess(state, 1);
    Require(state.kernel->resources()->available()[0] == 1 &&
                state.kernel->resources()->available()[1] == 1,
            "进程退出未回收资源台账");

    auto banker = TwoProcesses();
    Command(banker, "resource init banker 3");
    Command(banker, "resource register 1 3");
    Command(banker, "resource register 2 2");
    Command(banker, "resource request 1 1");
    Command(banker, "resource request 2 1");
    Command(banker, "resource request 1 1");
    LastContains(banker, "试分配后无安全序列");
    Command(banker, "resource table");
    LastContains(banker, "安全序列：P2 → P1");
    Command(banker, "resource safe");
    LastContains(banker, "[2, 1]");
    Command(banker, "resource init ordered 1 1");
    Command(banker, "resource register 1 1 1");
    Command(banker, "resource request 1 0 1");
    Command(banker, "resource request 1 1 0");
    LastContains(banker, "Rejected");
}

void TestModuleDemos() {
    AppState state;
    Command(state, "resource demo");
    Command(state, "memlab demo");
    Require(!state.kernel->resources() && !state.memoryLab, "演示不应占用用户的实验实例");
    std::string output;
    for (const auto& line : state.terminalLines)
        output += line.text + "\n";
    std::istringstream lines(output);
    std::string checks;
    std::string word;
    while (lines >> word)
        checks += word + " ";
    std::size_t next = 0;
    for (const auto* expected :
         {"P1 REQUEST 1 → 试分配 Process Work Need Allocation Work+Alloc Finish",
          "P1 2 2 1 3 true P2 3 2 0 3 true", "安全序列：P1 → P2 Allocation=(1,0) Available=2",
          "P2 REQUEST 1 → 试分配 Process Work Need Allocation Work+Alloc Finish",
          "P2 1 1 1 2 true P1 2 2 1 3 true", "安全序列：P2 → P1 Allocation=(1,1) Available=1",
          "P1 REQUEST 1 → 试分配 Process Work Need Allocation Work+Alloc Finish",
          "P1 0 1 2 - false P2 0 1 1 - false", "撤销试分配，P1 等待 Allocation=(1,1) Available=1",
          "P2 REQUEST 1 → 试分配 Process Work Need Allocation Work+Alloc Finish",
          "P2 0 0 2 2 true P1 2 2 1 3 true", "安全序列：P2 → P1 Allocation=(1,2) Available=0",
          "P2 RELEASE 2 → 自动批准 P1 Allocation=(2,0) Available=1",
          "P1 RELEASE 2 → 全部归还 Allocation=(0,0) Available=3"}) {
        next = checks.find(expected, next);
        Require(next != std::string::npos,
                "银行家演示的检查顺序或实际分配错误：" + std::string(expected));
        ++next;
    }
    std::istringstream table(output);
    std::string cell;
    while (table >> cell && cell != "淘汰页号") {
    }
    for (const auto* victim : {"-", "-", "-", "0", "1"})
        Require((table >> cell) && cell == victim, "第三次访问命中后 FIFO 仍应先淘汰第 0 页");
    Require(output.find("缺页=4  置换=2  写回=1") != std::string::npos,
            "FIFO 演示应给出缺页、置换和写回统计");
    LastContains(state, "缺页率 80.00%；第 0 页写入 42，重新读出 42");
}

void TestPersonalDemos() {
    auto state = TwoProcesses();
    Command(state, "mem write 1 0 88");
    Command(state, "memlab init first 8 4");
    Command(state, "memlab alloc 1 4");
    Command(state, "ipc send 1 2 73");
    Command(state, "resource init banker 5");
    const auto check = [&](std::string name, std::initializer_list<std::string_view> results) {
        state.terminalLines.clear();
        Command(state, "demo " + name);
        std::string output;
        for (const auto& line : state.terminalLines)
            output += line.text + "\n";
        std::size_t pos = 0;
        for (auto result : results) {
            pos = output.find(result, pos);
            Require(pos != std::string::npos,
                    name + " 缺少 " + std::string(result) + "\n" + output);
            pos += result.size();
        }
    };
    check("list",
          {"demo ff", "demo paged", "demo demand", "demo mailbox", "demo banker", "demo deadlock"});
    check("ff", {"空闲 10", "alloc 5 7  →  操作失败", "translate 5 0  →  0", "空闲 16"});
    check("swap",
          {"translate 1 3  →  3", "read 2 3  →  0", "translate 1 3  →  7", "read 1 3  →  57"});
    check("paged",
          {"translate 4 3  →  3", "translate 4 4  →  8", "translate 4 6  →  10", "无有效映射"});
    check("demand",
          {"已用 0", "缺页，尚未调入", "缺页=0", "read 1 2  →  42", "缺页=1", "已用 2", "缺页=2"});
    check("fifo", {"缺页=4  置换=2  写回=1", "重新读出 42"});
    check("pressure", {"P17 读", "未驻留", "P1 再读", "在内存", "P1 读回 42", "仍有 17 个进程"});
    check("mailbox", {"sender=1 value=17", "sender=1 value=42", "WouldBlock"});
    check("shared",
          {"操作失败", "read 2 data 1  →  42", "read 1 data 1  →  99", "read 1 data 1  →  0"});
    check("pipe", {"WouldBlock", "WouldBlock", "EndOfFile", "NoReaders"});
    check("ordered", {"Granted", "Rejected", "Granted", "Granted"});
    check("banker", {"撤销试分配", "自动批准 P1"});
    for (int i = 0; i < 2; ++i)
        check("deadlock", {"无安全序列", "deadlock  →  []", "deadlock  →  [1, 2]",
                           "victim=2 granted=[1]", "deadlock  →  []", "available  →  [1, 1]"});
    Require(state.processes.size() == 2 && state.tick == 0 && state.memoryUsedUnits == 2 &&
                state.kernel->memory().readPrivate(1, 0) == 88 &&
                state.memoryLab->read(1, 0) == 0 && state.kernel->resources()->available()[0] == 5,
            "分项演示不应影响当前进程、内存实验和资源表");
    Command(state, "ipc recv 2");
    LastContains(state, "sender=1 value=73");
}

void TestProgramResidency() {
    AppState state;
    Program(state, "/examples/cpu.txt", "COMPUTE 100\nEXIT 0");
    std::string error;
    Require(AddProcess(state, "first", "/examples/cpu.txt", error, 3) != nullptr, error);
    const auto& memory = state.kernel->memory().privateMemory();
    Require(state.tick == 0 && state.memoryUsedUnits == 1 &&
                FindProcess(state, 1)->memoryUnits == 1 && memory.read(1, 0) == 0 &&
                !memory.read(1, 1) && !memory.read(1, 2),
            "装载后应立即显示入口页，其余页面仍按需调入");
    Command(state, "mem write 1 0 42");
    Command(state, "run /examples/cpu.txt");
    Require(state.tick == 0 && MemoryPercent(state) == 12.5 &&
                FindProcess(state, 2)->memoryUnits == 1,
            "run 后无需推进时钟即可看到实际占用");
    Command(state, "mem partitions");
    LastContains(state, "已用 2  空闲 14");
    for (int i = 2; i <= Dram::privateMemoryUnits; ++i)
        Process(state, "/examples/cpu.txt");
    Require(!memory.read(1, 0) && FindProcess(state, 1)->memoryUnits == 0 &&
                MemoryPercent(state) == 100,
            "主存满时被置换的入口页应从进程占用中扣除");
    AdvanceTick(state);
    Require(memory.read(1, 0) == 42 && FindProcess(state, 1)->memoryUnits == 1 &&
                state.memoryUsedUnits == Dram::privateMemoryUnits,
            "重新取指应调回被置换的入口页并保留原值");
    RemoveProcess(state, 1);
    Require(state.memoryUsedUnits == Dram::privateMemoryUnits - 1, "移除进程后应释放入口页");
}

void TestExplicitDemandPaging() {
    AppState state;
    std::string error;
    for (int i = 1; i <= Dram::privateMemoryUnits + 1; ++i)
        Require(state.kernel->Create("p", "", "EXIT 0", error, 1,
                                     KernelSession::PageAccess::ExplicitOnly) == i,
                error);
    SyncKernelState(state);
    Require(state.memoryUsedUnits == 0 && state.kernel->readyPids().size() == 17,
            "创建第 17 个进程不应调页或挂起进程");
    Command(state, "mem translate 1 0");
    LastContains(state, "缺页，尚未调入");
    Command(state, "mem read 1 1");
    Require(state.terminalLines.back().error, "越界访问应被拒绝");
    Command(state, "mem stats");
    LastContains(state, "缺页=0  置换=0  写回=0");
    Command(state, "mem write 1 0 42");
    for (int pid = 2; pid <= 17; ++pid) {
        Command(state, "mem read " + std::to_string(pid) + " 0");
        LastContains(state, "0");
    }
    Require(state.memoryUsedUnits == 16 && FindProcess(state, 1)->memoryUnits == 0 &&
                FindProcess(state, 1)->state == "就绪" && FindProcess(state, 17)->memoryUnits == 1,
            "换出一页后应同步两个进程的驻留量并保留就绪状态");
    Command(state, "mem stats");
    LastContains(state, "缺页=17  置换=1  写回=1");
    Command(state, "mem read 1 0");
    LastContains(state, "42");
    Command(state, "mem stats");
    LastContains(state, "缺页=18  置换=2  写回=1");
    RemoveProcess(state, 1);
    Require(state.memoryUsedUnits == 15, "退出应回收驻留页面");
}

void TestSystemDemo() {
    auto state = MakeDemoState();
    Command(state, "demo system");
    Require(state.running && state.tick == 0 && state.processes.size() == 2 &&
                state.memoryUsedUnits == 0,
            "联动演示应先建页表，首次私有读写前不占主存");
    Command(state, "mem partitions");
    LastContains(state, "已用 0  空闲 16");
    const auto& memory = state.kernel->memory().privateMemory();
    Command(state, "tick");
    Require(state.memoryUsedUnits == 1 && memory.read(1, 0) == 0 && !memory.read(2, 0),
            "P1 首次运行只调入一页");
    Command(state, "tick 2");
    Require(state.memoryUsedUnits == 16 && memory.stats().faults == 16 &&
                !memory.stats().lastEvicted && memory.translate(1, 0) != memory.translate(2, 0),
            "两个进程的私有页应填满主存且尚未置换");
    const auto& bank = *state.kernel->resources();
    const auto& first = *FindProcess(state, 1);
    Require(first.state == "阻塞" && first.wait == PCB::Wait::Unsafe && first.pc == 2 &&
                bank.available()[0] == 1 && bank.table().at(1).allocation[0] == 1 &&
                bank.table().at(1).pending[0] == 1 && state.kernel->runningPid() == 2,
            "不安全申请应保留原分配并切换到 P2");
    Command(state, "resource table");
    LastContains(state, "当前安全序列：P2 → P1");
    Command(state, "tick 2");
    Require(state.kernel->runningPid() == 1 && bank.table().at(1).pending.empty() &&
                bank.table().at(1).allocation[0] == 2 && first.pc == 2,
            "P2 释放后应交付资源并从下一条指令继续");
    Command(state, "tick");
    Require(first.state == "阻塞" && first.wait == PCB::Wait::Message &&
                state.kernel->runningPid() == 2,
            "空邮箱应阻塞 P1");
    Command(state, "tick");
    Require(state.kernel->runningPid() == 1 && first.lastReadValue == 42 && first.pc == 3,
            "SEND 应直接完成等待中的 RECV");
    Command(state, "ipc recv 1");
    LastContains(state, "WouldBlock");
    Command(state, "tick");
    const auto stats = memory.stats();
    Require(stats.faults == 18 && stats.evictions == 2 && stats.writeBacks == 1 &&
                stats.lastEvicted && stats.lastEvicted->pid == 2 && stats.lastEvicted->page == 0 &&
                !memory.read(2, 0) && memory.read(1, 0) == 42 && memory.read(1, 1) == 0 &&
                first.memoryUnits == 2 && FindProcess(state, 2)->memoryUnits == 14,
            "消息页命中后仍应首先换出，重新调入后应保留消息并换出 P2 的第 0 页");
    Command(state, "tick 2");
    Require(first.state == "结束" && first.exitCode == 0 && first.cpuTime == 5 &&
                FindProcess(state, 2)->state == "结束" && bank.table().empty() &&
                bank.available()[0] == 3 && state.memoryUsedUnits == 0 &&
                state.kernel->memory().memoryPartitions().size() == 1,
            "联动演示结束后应归还全部资源并合并空闲分区");
    Require(!state.running && !state.systemDemo, "联动演示未自动结束");
    Command(state, "demo log");
    LastContains(state, "可用资源 3 份，空闲主存 16 单元");
    Command(state, "mem stats");
    LastContains(state, "缺页=18  置换=2  写回=1");
    Command(state, "demo system");
    Require(state.memoryUsedUnits == 0 &&
                state.kernel->memory().privateMemory().stats().faults == 0,
            "重跑演示应重置页表与统计");
}

void TestExternalWakeup() {
    auto state = MakeDemoState();
    Command(state, "demo system");
    Command(state, "tick 3");
    Command(state, "resource init banker 4");
    Require(state.terminalLines.back().error, "不应丢弃被阻塞进程的请求");
    RemoveProcess(state, 2);
    Require(state.kernel->readyPids() == std::deque<int>{1} &&
                state.kernel->resources()->table().at(1).allocation[0] == 2,
            "撤销资源持有者应唤醒等待进程");
    Command(state, "tick");
    Command(state, "ipc send 1 1 17");
    Require(state.kernel->readyPids() == std::deque<int>{1} &&
                FindProcess(state, 1)->lastReadValue == 17,
            "终端投递应唤醒正在接收的进程");

    Command(state, "demo system");
    Command(state, "tick 3");
    Command(state, "ipc send 2 1 -7");
    Require(FindProcess(state, 1)->wait == PCB::Wait::Unsafe && state.kernel->readyPids().empty(),
            "提前发来的消息不能唤醒等待资源的进程");
    Command(state, "tick 3");
    Require(FindProcess(state, 1)->lastReadValue == -7 && FindProcess(state, 1)->state == "就绪",
            "RECV 应直接读取队列中已有的消息");
    Command(state, "tick 2");
    Require(state.kernel->memory().privateMemory().read(1, 0) == -7,
            "换回的消息页应保存实际收到的消息");
}

void TestDemandMemoryCommands() {
    AppState state;
    Command(state, "memlab init demand-paged 4 2");
    Command(state, "memlab alloc 1 6");
    Command(state, "memlab translate 1 0");
    LastContains(state, "缺页，尚未调入");
    Command(state, "memlab read 1 6");
    Require(state.terminalLines.back().error, "越界访问应被拒绝");
    Command(state, "memlab stats");
    LastContains(state, "缺页=0");
    Command(state, "memlab write 1 1 42");
    Command(state, "memlab read 1 2");
    Command(state, "memlab read 1 4");
    Command(state, "memlab read 1 1");
    LastContains(state, "42");
    Command(state, "memlab stats");
    LastContains(state, "缺页=4  置换=2  写回=1");
}

void TestMemoryAndReset() {
    auto state = TwoProcesses();
    Command(state, "mem write 1 0 12");
    Require(state.kernel->memory().readPrivate(1, 0) == 12, "mem 未操作进程真实主存");
    Command(state, "memlab init first 8 4");
    Command(state, "memlab alloc 1 4");
    Command(state, "memlab write 1 3 57");
    Command(state, "memlab out 1");
    Require(!state.memoryLab->read(1, 3) && state.memoryUsedUnits == 2,
            "换出未调用内存模块或污染进程主存");
    Command(state, "memlab in 1");
    Command(state, "memlab read 1 3");
    LastContains(state, "57");
    Command(state, "memlab init paged 8 2");
    Command(state, "memlab alloc 1 3");
    Command(state, "memlab write 1 2 8");
    Command(state, "memlab read 1 2");
    LastContains(state, "8");
    Command(state, "memlab read 1 3");
    Require(state.terminalLines.back().error, "常规分页末页越界未返回错误");
    Command(state, "memlab write 1 2 9 0");
    Require(state.terminalLines.back().error, "写入应拒绝多余的地址参数");
    Command(state, "memlab read 1 2");
    LastContains(state, "8");
    Command(state, "ipc send 1 wrong 4");
    Require(state.terminalLines.back().error, "无效参数被默认为成功");
    Command(state, "fs create /notes");
    Command(state, "fs write /notes 0 preserved");
    ResetProcessSimulation(state, SchedulePolicy::Rr, 2);
    std::string content;
    ReadFileContent(state, "/notes", content);
    Require(content == "preserved" && !state.kernel->resources(),
            "进程重置破坏文件系统或保留旧资源 PID");
}
} // namespace

int main() {
    try {
        TestFilesAndEditor();
        TestIpcAndResources();
        TestModuleDemos();
        TestPersonalDemos();
        TestProgramResidency();
        TestExplicitDemandPaging();
        TestSystemDemo();
        TestExternalWakeup();
        TestDemandMemoryCommands();
        TestMemoryAndReset();
        std::cout << "UI 文件、IPC、资源和内存模块接入测试通过\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
