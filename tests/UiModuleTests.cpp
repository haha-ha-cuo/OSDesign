#include "interface/App.h"
#include "interface/TerminalView.h"
#include <iostream>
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
    Command(state, "help thread");
    LastContains(state, "不支持 I/O");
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

void TestThreads() {
    AppState state;
    state.timeQuantum = 2;
    Program(state, "/examples/thread.txt", "COMPUTE 4\nEXIT 0");
    Command(state, "thread start /examples/thread.txt");
    LastContains(state, "PID=1");
    Command(state, "thread add 1 /examples/thread.txt");
    LastContains(state, "TID=2");
    const int normal = Process(state, "/examples/thread.txt");
    for (int i = 0; i < 25; ++i)
        AdvanceTick(state);
    const auto* process = FindProcess(state, 1);
    Require(process->threads.size() == 2 && process->cpuTime == 8 && process->state == "结束" &&
                process->threads[0].cpuTime == 4 && process->threads[1].cpuTime == 4 &&
                state.memoryUsedUnits == 0,
            "用户线程调度、真实 CPU 时间或退出回收没有同步到 UI");
    Require(FindProcess(state, normal)->cpuTime == 4, "线程调度污染了其他进程");

    auto other = TwoProcesses();
    Command(other, "thread start /examples/cpu.txt");
    AdvanceTick(other);
    const int running = other.kernel->runningPid();
    Command(other, "thread kill 3 1");
    Require(other.kernel->runningPid() == running && FindProcess(other, 3)->state == "结束" &&
                other.memoryUsedUnits == 2,
            "撤销非运行进程最后一个线程破坏了当前 CPU");
    Program(other, "/examples/io.txt", "IO 2\nEXIT 0");
    Command(other, "thread start /examples/io.txt");
    Require(other.terminalLines.back().error && other.processes.size() == 3 &&
                other.memoryUsedUnits == 2,
            "不支持的线程指令未拒绝或失败后泄漏 PCB");
}

void TestIpcAndResources() {
    auto state = TwoProcesses();
    Command(state, "ipc send 1 2 42");
    Command(state, "ipc recv 2");
    LastContains(state, "sender=1 value=42");
    Command(state, "ipc recv 2");
    LastContains(state, "WouldBlock");
    Require(FindProcess(state, 2)->state == "就绪", "未实现的 IPC 阻塞被 UI 伪造");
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
    Require(state.resources->available()[0] == 1 && state.resources->available()[1] == 1,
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
    LastContains(banker, "安全序列=[2, 1]");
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
    Require(!state.resources && !state.memoryLab, "演示不应占用用户的实验实例");
    std::string output;
    for (const auto& line : state.terminalLines)
        output += line.text + "\n";
    Require(output.find("尚需=[2]  等待=[1]") != std::string::npos &&
                output.find("安全序列=[2, 1]") != std::string::npos &&
                output.find("自动批准的 PID=[1]") != std::string::npos,
            "银行家演示应展示等待、当前安全序列和重试结果");
    Require(output.find("页帧=[2, 1]") != std::string::npos &&
                output.find("页帧=[2, 0]  读出 42") != std::string::npos,
            "FIFO 命中不应改变置换顺序，重新调入应恢复原值");
    LastContains(state, "缺页=4  置换=2  写回=1");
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
    Command(state, "memlab init best 8 4");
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
    Require(content == "preserved" && !state.resources, "进程重置破坏文件系统或保留旧资源 PID");
}
} // namespace

int main() {
    try {
        TestFilesAndEditor();
        TestThreads();
        TestIpcAndResources();
        TestModuleDemos();
        TestDemandMemoryCommands();
        TestMemoryAndReset();
        std::cout << "UI 文件、线程、IPC、资源和内存模块接入测试通过\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
