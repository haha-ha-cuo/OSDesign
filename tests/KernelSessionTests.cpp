#include "interface/Model.h"
#include "kernel/core/CLOCK.h"
#include "kernel/process/Dispatcher.h"
#include <iostream>
#include <stdexcept>

namespace {
void Require(bool value, const std::string& message) {
    if (!value) throw std::runtime_error(message);
}

int Create(interface::AppState& state, const std::string& source) {
    state.files->mkdir("/examples", 0);
    state.files->unlink("/examples/program.txt", 0);
    Require(state.files->create("/examples/program.txt", 0, FileAllocation::Indexed) ==
                FileSystem::Status::Ok,
            "测试文件创建失败");
    Require(interface::WriteFileContent(state, "/examples/program.txt", source) ==
                FileSystem::Status::Ok,
            "测试文件写入失败");
    interface::RefreshFileState(state);
    std::string error;
    auto* process = interface::AddProcess(state, "test", "/examples/program.txt", error);
    Require(process != nullptr, error);
    return process->pid;
}

void TestPreemptionPreservesInstruction() {
    interface::AppState state;
    state.timeQuantum = 2;
    const int first = Create(state, "COMPUTE 8\nEXIT 7");
    const int second = Create(state, "COMPUTE 3\nEXIT 9");
    interface::AdvanceTick(state);
    interface::AdvanceTick(state);
    const auto* process = interface::FindProcess(state, first);
    Require(process->state == "就绪" && process->pc == 0 && process->cpuTime == 2 &&
                process->instructionRemainingTicks == 6 && state.kernel->runningPid() == second,
            "真实多 tick 指令未在时间片结束时保存上下文并抢占");
    interface::AdvanceTick(state);
    interface::AdvanceTick(state);
    interface::AdvanceTick(state);
    Require(interface::FindProcess(state, first)->instructionRemainingTicks == 5,
            "被抢占指令未从剩余时间继续");
    for (int i = 0; i < 10; ++i)
        interface::AdvanceTick(state);
    process = interface::FindProcess(state, first);
    Require(process->state == "结束" && process->cpuTime == 8 && process->pc == 2 &&
                process->exitCode == 7 && interface::FindProcess(state, second)->cpuTime == 3 &&
                state.memoryUsedUnits == 0,
            "EXIT、PC 或真实内存回收未反映到 UI");
}

void TestIoAndYield() {
    interface::AppState state;
    const int pid = Create(state, "COMPUTE 1\nIO 2\nREAD 1\nYIELD\nCOMPUTE 1\nEXIT 4");
    interface::AdvanceTick(state);
    interface::AdvanceTick(state);
    const auto* process = interface::FindProcess(state, pid);
    Require(process->state == "等待" && process->ioRemainingTicks == 1 && process->cpuTime == 1 &&
                !state.cpuBusyWindow.back(),
            "IO 未经过内核阻塞队列或被计为 CPU 占用");
    interface::AdvanceTick(state);
    Require(interface::FindProcess(state, pid)->state == "运行", "IO 完成后未进入调度");
    for (int i = 0; i < 4; ++i)
        interface::AdvanceTick(state);
    process = interface::FindProcess(state, pid);
    Require(process->state == "结束" && process->cpuTime == 2 && process->exitCode == 4 &&
                state.memoryUsedUnits == 0,
            "READ、YIELD 或 EXIT 没有调用真实指令");
}

void TestSemaphoreAndSharedBuffer() {
    interface::AppState state;
    state.timeQuantum = 1;
    const int consumer = Create(state, "P 1\nACCESS 0\nEXIT 0");
    Create(state, "WRITE 0 42\nV 1\nEXIT 0");
    interface::AdvanceTick(state);
    Require(interface::FindProcess(state, consumer)->state == "等待" &&
                interface::FindProcess(state, consumer)->pc == 1,
            "P 未阻塞或错误地重复执行");
    interface::AdvanceTick(state);
    Require(state.kernel->sharedValue(0) == 42, "WRITE 未写入真实共享区");
    interface::AdvanceTick(state);
    Require(interface::FindProcess(state, consumer)->state == "运行", "V 未唤醒真实等待队列");
    for (int i = 0; i < 4; ++i)
        interface::AdvanceTick(state);
    Require(interface::FindProcess(state, consumer)->lastReadValue == 42 &&
                interface::FindProcess(state, consumer)->state == "结束",
            "ACCESS 没有读取共享数据");

    interface::AppState jump;
    const int pid = Create(jump, "COMPUTE 1\nJUMP 0");
    for (int i = 0; i < 20; ++i)
        interface::AdvanceTick(jump);
    Require(interface::FindProcess(jump, pid)->pc == 0 &&
                interface::FindProcess(jump, pid)->cpuTime == 20,
            "JUMP 未按程序地址循环");
}

void TestSessionIsolationAndCancellation() {
    const int clockBefore = CLOCK::t;
    const auto readyBefore = Dispatcher::processes.size();
    const auto blockedBefore = Core::blockedProcesses.size();
    interface::AppState first;
    interface::AppState second;
    Create(first, "WRITE 0 99\nIO 20\nEXIT 0");
    const int reader = Create(second, "ACCESS 0\nEXIT 0");
    interface::AdvanceTick(first);
    interface::AdvanceTick(first);
    interface::AdvanceTick(second);
    Require(second.tick == 1 && first.tick == 2 &&
                interface::FindProcess(second, reader)->lastReadValue == 0,
            "会话时钟、PCB 队列或共享内存串扰");
    interface::RemoveProcess(first, 1);
    for (int i = 0; i < 30; ++i)
        interface::AdvanceTick(first);
    Require(first.processes.empty() && first.memoryUsedUnits == 0,
            "删除 IO 等待进程后仍残留内核引用");
    Require(CLOCK::t == clockBefore && Dispatcher::processes.size() == readyBefore &&
                Core::blockedProcesses.size() == blockedBefore,
            "UI 会话污染 CLI 静态状态");

    interface::AppState sem;
    const int waiter = Create(sem, "P 1\nEXIT 0");
    interface::AdvanceTick(sem);
    interface::RemoveProcess(sem, waiter);
    const int next = Create(sem, "V 1\nP 1\nEXIT 0");
    for (int i = 0; i < 3; ++i)
        interface::AdvanceTick(sem);
    Require(interface::FindProcess(sem, next)->state == "结束", "删除 P 等待者后信号量队列损坏");
}

void TestLoadingAndCapacity() {
    interface::AppState state;
    Create(state, "COMPUTE 1\nEXIT 0");
    interface::WriteFileContent(state, "/examples/program.txt", "INVALID 0");
    interface::RefreshFileState(state);
    std::string error;
    Require(!interface::AddProcess(state, "bad", "/examples/program.txt", error) &&
                !error.empty() && state.processes.size() == 1 && state.memoryUsedUnits == 1,
            "加载失败仍创建了进程或占用内存");
    interface::WriteFileContent(state, "/examples/program.txt", "COMPUTE 7\nEXIT 0");
    interface::RefreshFileState(state);
    const int edited = interface::AddProcess(state, "edited", "/examples/program.txt", error)->pid;
    for (int i = 0; i < 15; ++i)
        interface::AdvanceTick(state);
    Require(interface::FindProcess(state, edited)->cpuTime == 7,
            "创建进程没有执行编辑后的文件内容");
    interface::RemoveProcess(state, 1);
    interface::RemoveProcess(state, edited);
    for (int i = 0; i < 16; ++i)
        Create(state, "COMPUTE 1\nEXIT 0");
    Require(state.memoryUsedUnits == 16 &&
                !interface::AddProcess(state, "overflow", "/examples/program.txt", error),
            "未遵守内核 PCB 或内存容量限制");
    interface::RemoveProcess(state, state.processes.front().pid);
    Require(interface::AddProcess(state, "reused", "/examples/program.txt", error) &&
                state.memoryUsedUnits == 16,
            "删除后未释放 PCB 和内存供重用");
}
} // namespace

int main() {
    try {
        TestPreemptionPreservesInstruction();
        TestIoAndYield();
        TestSemaphoreAndSharedBuffer();
        TestSessionIsolationAndCancellation();
        TestLoadingAndCapacity();
        std::cout << "TUI 与真实内核集成测试通过\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
