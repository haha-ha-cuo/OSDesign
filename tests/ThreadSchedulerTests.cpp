#include "interface/Model.h"
#include "interface/TerminalView.h"
#include <iostream>
#include <stdexcept>
#include <string>

namespace {
using namespace interface;
void Require(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

PCB& Start(AppState& state, const std::string& program) {
    std::string error;
    int pid = state.kernel->Create("test", "test.txt", program, error);
    Require(pid > 0, error);
    SyncKernelState(state);
    return *state.kernel->entries().at(pid).process.pcb;
}

void TestMapping() {
    AppState s;
    auto& p = Start(s, "COMPUTE 30\nTHREAD_EXIT");
    Require(p.threads.size() == 1 && p.workers.size() == 1, "启动应只有主线程");
    ExecuteTerminalCommand(s, "mem write 1 0 42");
    AdvanceTick(s);
    Require(p.CPUTime == 1 && CpuPercent(s) == 50 && s.coreHistory[0].back() == 100 &&
                s.coreHistory[1].back() == 0,
            "单线程未正确计入双逻辑 CPU");
    Require(s.kernel->AddThread(1, 2) == -1 && s.kernel->AddThread(1, -1) == -1 &&
                p.threads.size() == 1,
            "越界地址不应创建线程");
    ExecuteTerminalCommand(s, "thread add 1 0");
    Require(s.terminalLines.back().text == "TID=2" && p.workers.size() == 2,
            "第二个用户线程未分配 KST");
    ExecuteTerminalCommand(s, "thread add 1 0");
    Require(p.threads.size() == 3 && p.workers.size() == 2 && p.readyThreads.size() == 1,
            "多余线程未排队");
    const auto& a = p.threads.at(1);
    const auto& b = p.threads.at(2);
    const auto& c = p.threads.at(3);
    Require(a.process == b.process && b.process == c.process && s.memoryUsedUnits == 1,
            "线程应共享程序和进程主存");
    AdvanceTick(s);
    Require(s.tick == 2 && p.CPUTime == 3 && a.instructionRemainingTicks == 28 &&
                b.instructionRemainingTicks == 29 && c.CPUTime == 0,
            "没有独立的执行进度");
    Require(s.kernel->cpuFor(c) == 1 && s.kernel->cpuFor(b) == 2 && !a.kst, "用户时间片未切换映射");
    ExecuteTerminalCommand(s, "thread list 1");
    Require(s.terminalLines.back().text.find("TID=3  KST=1  CPU=1") != std::string::npos,
            "列表映射错误");
    ExecuteTerminalCommand(s, "thread yield 1 3");
    Require(s.kernel->cpuFor(a) == 1 && !c.kst, "用户让出后未切换");
    ExecuteTerminalCommand(s, "thread kill 1 1");
    Require(p.workers.size() == 2 && a.killed, "三个线程撤销一个后仍需两个 KST");
    ExecuteTerminalCommand(s, "thread kill 1 2");
    Require(p.workers.size() == 1 && !c.killed, "剩余一个线程应缩减为一个 KST");
    AdvanceTick(s);
    Require(c.CPUTime == 1 && p.CPUTime == 4, "撤销同进程线程影响存活线程");
    ExecuteTerminalCommand(s, "thread kill 1 3");
    Require(ProcessCpuPercent(*FindProcess(s, 1)) == 0 && CpuPercent(s) > 0,
            "撤销最后一个线程应只清空该进程的占用率");
    Require(p.state == PCB::END && p.workers.empty() && s.memoryUsedUnits == 0 &&
                s.kernel->readyPids().empty(),
            "最后一个线程结束后应完整回收");
}

void TestCreateJoin() {
    AppState s;
    auto& p = Start(s, "THREAD_CREATE 4\nTHREAD_JOIN 2\nCOMPUTE 2\nEXIT 7\nCOMPUTE 3\nTHREAD_EXIT");
    AdvanceTick(s);
    Require(p.workers.size() == 2 && p.threads.at(2).programCounter == 4,
            "创建指令没有按入口地址启动");
    AdvanceTick(s);
    Require(FindProcess(s, 1)->threadCount == 2 && p.threads.at(1).state == PCB::BLOCK &&
                p.state == PCB::RUNNING && p.threads.at(2).CPUTime == 1,
            "等待子线程阻塞了整个进程");
    for (int i = 0; i < 3; ++i)
        AdvanceTick(s);
    Require(FindProcess(s, 1)->threadCount == 1 && p.threads.at(2).state == PCB::END &&
                p.workers.size() == 1 && p.threads.at(1).joinTarget == 0,
            "线程退出未唤醒连接者");
    for (int i = 0; i < 3; ++i)
        AdvanceTick(s);
    Require(p.exitCode == 7 && p.state == PCB::END && p.CPUTime == 7 && s.memoryUsedUnits == 0,
            "线程累计计时或资源释放错误");

    auto& early = Start(s, "THREAD_EXIT\nCOMPUTE 8\nTHREAD_EXIT");
    s.kernel->AddThread(early.pid, 1);
    AdvanceTick(s);
    Require(early.state == PCB::RUNNING && early.workers.size() == 1 && early.CPUTime == 1,
            "主线程独立退出不应终止其他线程");
    auto& stop = Start(s, "EXIT 5\nCOMPUTE 10");
    s.kernel->AddThread(stop.pid, 1);
    AdvanceTick(s);
    Require(stop.state == PCB::END && stop.exitCode == 5 && stop.workers.empty(),
            "EXIT 未撤销整个进程");
}

void TestIndependentWait() {
    AppState s;
    auto& p = Start(s, "IO 4\nCOMPUTE 1\nTHREAD_EXIT\nCOMPUTE 8\nTHREAD_EXIT");
    s.kernel->AddThread(1, 3);
    AdvanceTick(s);
    Require(p.threads.at(1).ioRemainingTicks == 3 && p.threads.at(2).CPUTime == 1 &&
                p.state == PCB::RUNNING,
            "I/O 未单独阻塞调用线程");
    for (int i = 0; i < 10; ++i)
        AdvanceTick(s);
    Require(p.state == PCB::END && p.CPUTime == 9, "I/O 完成后线程未恢复");
    auto& sem = Start(s, "P 1\nACCESS 0\nTHREAD_EXIT\nWRITE 0 42\nV 1\nTHREAD_EXIT");
    s.kernel->AddThread(sem.pid, 3);
    for (int i = 0; i < 5; ++i)
        AdvanceTick(s);
    Require(sem.state == PCB::END && sem.threads.at(1).lastReadValue == 42,
            "P/V 应跨逻辑 CPU 唤醒正确的 TCB");
    auto& recv = Start(s, "RECV\nTHREAD_EXIT\nCOMPUTE 5\nTHREAD_EXIT");
    s.kernel->AddThread(recv.pid, 2);
    AdvanceTick(s);
    Require(s.kernel->SendMessage(recv.pid, recv.pid, 66) &&
                recv.threads.at(1).lastReadValue == 66 && recv.threads.at(2).lastReadValue == 0,
            "邮箱应投递给等待的线程");
    s.kernel->Remove(recv.pid);
    AdvanceTick(s);
    Require(s.kernel->readyPids().empty() && s.memoryUsedUnits == 0, "撤销进程后队列残留");
}

void TestResourceWait() {
    AppState s;
    auto& p = Start(s, "REQUEST 1\nTHREAD_EXIT\nRECV\nTHREAD_EXIT");
    auto& holder = Start(s, "COMPUTE 20\nEXIT 0");
    auto& resources = s.kernel->resources().emplace(ResourceManager::Quantities{1},
                                                    ResourceManager::Policy::Detection);
    resources.registerProcess(p.pid, {1});
    resources.registerProcess(holder.pid, {1});
    resources.request(holder.pid, std::array{1});
    s.kernel->AddThread(p.pid, 2);
    AdvanceTick(s);
    AdvanceTick(s);
    Require(p.wait == PCB::Wait::Resource && p.threads.at(2).wait == PCB::Wait::Message,
            "等待消息的线程不能覆盖进程的资源请求");
    ExecuteTerminalCommand(s, "resource init banker 2");
    Require(s.terminalLines.back().error, "存在等待资源的线程时不能重置资源表");
    Require(s.kernel->KillThread(p.pid, 1) && resources.table().at(p.pid).pending.empty() &&
                p.workers.size() == 1 && p.wait == PCB::Wait::Message,
            "撤销线程应取消未决请求并保留其他等待者");
    s.kernel->Remove(holder.pid);
    Require(resources.available()[0] == 1 && s.kernel->SendMessage(p.pid, p.pid, 5),
            "撤销的线程不应再获批资源");
    AdvanceTick(s);
    Require(p.state == PCB::END && s.memoryUsedUnits == 0, "等待者退出后未回收资源");
}

void TestAfterSystemDemo() {
    auto s = MakeDemoState();
    ExecuteTerminalCommand(s, "demo system");
    for (int i = 0; i < 10; ++i)
        AdvanceTick(s);
    auto& p = Start(s, "COMPUTE 3\nTHREAD_EXIT");
    s.kernel->AddThread(p.pid, 0);
    AdvanceTick(s);
    Require(!s.systemDemo && p.CPUTime == 2, "联动演示结束后应恢复双 CPU 派发");
}

void TestDefaultQuantum() {
    AppState s;
    auto& p = Start(s, "COMPUTE 20\nTHREAD_EXIT");
    s.kernel->AddThread(p.pid, 0);
    s.kernel->AddThread(p.pid, 0);
    auto& next = Start(s, "COMPUTE 20\nTHREAD_EXIT");
    for (int i = 0; i < 5; ++i)
        AdvanceTick(s);
    Require(s.kernel->sliceUsed(0) == 5 && s.kernel->sliceUsed(1) == 5 && next.CPUTime == 0,
            "两个内核线程在第 5 拍不应被抢占");
    AdvanceTick(s);
    Require(s.kernel->runningPid(0) == next.pid && s.kernel->sliceUsed(0) == 0 &&
                s.kernel->sliceUsed(1) == 0 && next.CPUTime == 0,
            "第 6 拍结束后应将 CPU 交给等待的内核线程");
    for (const auto& [tid, thread] : p.threads)
        Require(thread.CPUTime == 4 && thread.used == 0,
                "用户线程应按 2 tick 轮转且在抢占时用完时间片");
    AdvanceTick(s);
    Require(next.CPUTime == 1, "新派发的线程应从第 7 拍开始计费");
}

void TestDualRoundRobin() {
    AppState s;
    s.timeQuantum = 1;
    for (int i = 0; i < 3; ++i)
        Start(s, "COMPUTE 20\nEXIT 0");
    for (int i = 0; i < 9; ++i)
        AdvanceTick(s);
    Require(s.tick == 9 && CpuPercent(s) == 100 && s.kernel->readyPids().size() == 1,
            "双 CPU 应共享同一时钟和队列");
    for (const auto& p : s.processes)
        Require(p.cpuTime == 6, "跨进程 RR 轮转不公平");
}

void TestMultiProcessExamples() {
    auto s = MakeDemoState();
    s.running = false;
    ExecuteTerminalCommand(s, "run /examples/multi_cpu.txt");
    ExecuteTerminalCommand(s, "run /examples/multi_io.txt");
    const auto* cpu = FindProcess(s, 5);
    const auto* io = FindProcess(s, 6);
    Require(cpu && io, "模拟磁盘中的多进程示例未成功加载");
    bool concurrent = false, ioBlocked = false;
    for (int i = 0; i < 300; ++i) {
        AdvanceTick(s);
        concurrent |= cpu->threadCount == 3 && io->threadCount == 2;
        if (io->threadCount == 2)
            ioBlocked |= s.kernel->entries().at(io->pid).process.pcb->threads.at(2).IOtag;
        if (cpu->state == "结束" && io->state == "结束") break;
    }
    Require(concurrent && ioBlocked, "示例没有同时运行多个线程并产生 I/O 等待");
    Require(cpu->state == "结束" && io->state == "结束" && cpu->exitCode == 0 &&
                io->exitCode == 0 && cpu->threadCount == 0 && io->threadCount == 0 &&
                cpu->cpuTime == 112 && io->cpuTime == 47,
            "多进程示例没有按预期完成计算和回收");
    const auto& workers = s.kernel->entries().at(cpu->pid).process.pcb->threads;
    Require(workers.at(2).lastReadValue == 101 && workers.at(3).lastReadValue == 101 &&
                io->lastReadValue == 202,
            "共享区读写未正确互斥");
}

void TestExample() {
    auto s = MakeDemoState();
    ExecuteTerminalCommand(s, "run /examples/threads.txt");
    const auto& p = *FindProcess(s, 5);
    bool charged = false;
    int threeThreadTicks = 0;
    for (int i = 0; i < 300 && p.state != "结束"; ++i) {
        AdvanceTick(s);
        charged |= ProcessCpuPercent(p) > 0;
        if (p.threadCount == 3) ++threeThreadTicks;
    }
    Require(threeThreadTicks >= 60, "三个线程应至少共存 60 个模拟 tick");
    Require(charged && p.state == "结束" && ProcessCpuPercent(p) == 0,
            "线程示例退出时占用率应立即归零");
    AdvanceTick(s);
    Require(ProcessCpuPercent(p) == 0 && p.cpuTime == 154, "已退出进程不应继续计费");
    const auto& pcb = *s.kernel->entries().at(5).process.pcb;
    Require(p.state == "结束" && p.threadCount == 0 && pcb.workers.empty() && p.cpuTime == 154 &&
                pcb.threads.size() == 3 && pcb.threads.at(2).CPUTime == 60 &&
                pcb.threads.at(3).CPUTime == 60,
            "程序内多线程示例未执行完毕");
}
} // namespace

int main() {
    try {
        TestMapping();
        TestCreateJoin();
        TestIndependentWait();
        TestResourceWait();
        TestAfterSystemDemo();
        TestDefaultQuantum();
        TestDualRoundRobin();
        TestExample();
        TestMultiProcessExamples();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
