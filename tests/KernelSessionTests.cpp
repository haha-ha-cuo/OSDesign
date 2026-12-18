#include "interface/Model.h"
#include "kernel/core/CLOCK.h"
#include "kernel/process/Dispatcher.h"
#include <algorithm>
#include <iostream>
#include <stdexcept>

namespace {
void Require(bool value, const std::string& message) {
    if (!value) throw std::runtime_error(message);
}

int Create(interface::AppState& state, const std::string& source) {
    state.files->mkdir("/examples", 0);
    state.files->unlink("/examples/program.txt", 0);
    Require(state.files->create("/examples/program.txt", 0) == FileSystem::Status::Ok,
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
    state.kernel = std::make_unique<interface::KernelSession>(true);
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

void TestReadySuspend() {
    interface::AppState state;
    state.kernel =
        std::make_unique<interface::KernelSession>(true, MemoryManager::Layout::Partitioned);
    state.timeQuantum = 2;
    const int first = Create(state, "COMPUTE 8\nEXIT 7");
    const int second = Create(state, "COMPUTE 3\nEXIT 9");
    const int third = Create(state, "COMPUTE 1\nEXIT 0");
    interface::AdvanceTick(state);
    interface::AdvanceTick(state);
    Require(state.kernel->readyPids() == std::deque<int>({third, first}),
            "挂起前的就绪队列顺序错误");
    Require(state.kernel->memory().writePrivate(first, 0, 42), "写入私有内存失败");
    std::string error;
    Require(state.kernel->Suspend(first, error), error);
    interface::SyncKernelState(state);
    const auto* process = interface::FindProcess(state, first);
    Require(process->state == "挂起" && process->memoryUnits == 0 && state.memoryUsedUnits == 2 &&
                state.kernel->entries().at(first).process.pcb->state == PCB::READY_SUSPENDED &&
                state.kernel->readyPids() == std::deque<int>({third}) &&
                state.kernel->runningPid() == second && state.kernel->sliceUsed() == 0 &&
                !state.kernel->memory().readPrivate(first, 0),
            "挂起未同步 PCB、就绪队列或主存占用");
    Require(!state.kernel->Suspend(first, error) && !state.kernel->Suspend(second, error),
            "不能重复挂起或挂起正在运行的进程");
    for (int i = 0; i < 10; ++i)
        interface::AdvanceTick(state);
    process = interface::FindProcess(state, first);
    Require(process->state == "挂起" && process->pc == 0 && process->cpuTime == 2 &&
                process->instructionRemainingTicks == 6 &&
                interface::FindProcess(state, second)->state == "结束" &&
                interface::FindProcess(state, third)->state == "结束" &&
                state.kernel->runningPid() == 0 && state.kernel->readyPids().empty(),
            "挂起进程仍被调度、执行现场改变或其他进程无法继续执行");
    interface::RemoveProcess(state, first);
    Require(!state.kernel->entries().contains(first) && state.memoryUsedUnits == 0,
            "删除挂起进程失败");
}

void TestBlockedSuspendWithIo() {
    interface::AppState state;
    state.kernel =
        std::make_unique<interface::KernelSession>(false, MemoryManager::Layout::Partitioned);
    const int first = Create(state, "IO 3\nCOMPUTE 1\nEXIT 0");
    const int second = Create(state, "IO 1\nCOMPUTE 1\nEXIT 0");
    interface::AdvanceTick(state);
    std::string error;
    Require(state.kernel->Suspend(first, error), error);
    interface::SyncKernelState(state);
    auto* pcb = state.kernel->entries().at(first).process.pcb;
    const auto* process = interface::FindProcess(state, first);
    Require(pcb->state == PCB::BLOCK_SUSPENDED && process->state == "挂起" &&
                process->waitReason == "阻塞挂起；等待 I/O" && process->memoryUnits == 0 &&
                state.memoryUsedUnits == 1 && pcb->ioRemainingTicks == 2 &&
                state.kernel->readyPids().empty(),
            "I/O 阻塞挂起未保留等待状态或未释放主存");
    Require(!state.kernel->Suspend(first, error), "不能重复挂起阻塞挂起进程");
    interface::AdvanceTick(state);
    Require(pcb->state == PCB::BLOCK_SUSPENDED && pcb->ioRemainingTicks == 1 &&
                interface::FindProcess(state, second)->ioRemainingTicks == 1,
            "挂起不应改变 I/O 服务顺序");
    interface::AdvanceTick(state);
    Require(pcb->state == PCB::READY_SUSPENDED && !pcb->IOtag && pcb->ioRemainingTicks == 0 &&
                interface::FindProcess(state, first)->waitReason == "就绪挂起；等待激活" &&
                state.kernel->readyPids().empty() && state.kernel->runningPid() == 0,
            "I/O 完成后应转为就绪挂起，不能进入调度");
    for (int i = 0; i < 3; ++i)
        interface::AdvanceTick(state);
    Require(interface::FindProcess(state, second)->state == "结束" &&
                pcb->state == PCB::READY_SUSPENDED && pcb->programCounter == 1 &&
                pcb->CPUTime == 0 && state.memoryUsedUnits == 0,
            "挂起进程继续执行或阻碍了后续 I/O 进程");
}

void TestBlockedSuspendWithSemaphore() {
    interface::AppState state;
    state.kernel =
        std::make_unique<interface::KernelSession>(true, MemoryManager::Layout::Partitioned);
    const int first = Create(state, "P 1\nCOMPUTE 1\nEXIT 0");
    const int second = Create(state, "P 1\nCOMPUTE 1\nEXIT 0");
    interface::AdvanceTick(state);
    std::string error;
    Require(state.kernel->Suspend(first, error), error);
    interface::SyncKernelState(state);
    auto* pcb = state.kernel->entries().at(first).process.pcb;
    Require(pcb->state == PCB::BLOCK_SUSPENDED &&
                interface::FindProcess(state, first)->waitReason == "阻塞挂起；等待信号量" &&
                state.kernel->memoryUsed(first) == 0,
            "信号量阻塞挂起未保留等待原因或未换出");
    interface::AdvanceTick(state);
    Create(state, "V 1\nV 1\nEXIT 0");
    interface::AdvanceTick(state);
    Require(pcb->state == PCB::READY_SUSPENDED &&
                state.kernel->entries().at(second).process.pcb->state == PCB::BLOCK &&
                state.kernel->readyPids().empty(),
            "第一次 V 应仅唤醒队首挂起进程，且不加入就绪队列");
    interface::AdvanceTick(state);
    Require(state.kernel->readyPids() == std::deque<int>({second}),
            "第二次 V 应正常唤醒后续阻塞进程");
    for (int i = 0; i < 3; ++i)
        interface::AdvanceTick(state);
    Require(interface::FindProcess(state, second)->state == "结束" &&
                pcb->state == PCB::READY_SUSPENDED && pcb->programCounter == 1 &&
                pcb->CPUTime == 1 && state.memoryUsedUnits == 0,
            "信号量唤醒错误调度了挂起进程或破坏了后续等待者");
}

void TestIoAndYield() {
    interface::AppState state;
    const int pid = Create(state, "COMPUTE 1\nIO 2\nREAD 1\nYIELD\nCOMPUTE 1\nEXIT 4");
    interface::AdvanceTick(state);
    interface::AdvanceTick(state);
    const auto* process = interface::FindProcess(state, pid);
    Require(process->state == "阻塞" && process->ioRemainingTicks == 1 && process->cpuTime == 1 &&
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
    state.kernel = std::make_unique<interface::KernelSession>(true);
    state.timeQuantum = 1;
    const int consumer = Create(state, "P 1\nACCESS 0\nEXIT 0");
    Create(state, "WRITE 0 42\nV 1\nEXIT 0");
    interface::AdvanceTick(state);
    Require(interface::FindProcess(state, consumer)->state == "阻塞" &&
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
    first.kernel =
        std::make_unique<interface::KernelSession>(false, MemoryManager::Layout::Partitioned);
    interface::AppState second;
    Create(first, "WRITE 0 99\nIO 20\nEXIT 0");
    const int reader = Create(second, "ACCESS 0\nEXIT 0");
    interface::AdvanceTick(first);
    interface::AdvanceTick(first);
    interface::AdvanceTick(second);
    Require(second.tick == 1 && first.tick == 2 &&
                interface::FindProcess(second, reader)->lastReadValue == 0,
            "会话时钟、PCB 队列或共享内存串扰");
    std::string error;
    Require(first.kernel->Suspend(1, error), "删除前的 I/O 阻塞挂起失败");
    interface::RemoveProcess(first, 1);
    for (int i = 0; i < 30; ++i)
        interface::AdvanceTick(first);
    Require(first.processes.empty() && first.memoryUsedUnits == 0,
            "删除 IO 等待进程后仍残留内核引用");
    Require(CLOCK::t == clockBefore && Dispatcher::processes.size() == readyBefore &&
                Core::blockedProcesses.size() == blockedBefore,
            "UI 会话污染 CLI 静态状态");

    interface::AppState sem;
    sem.kernel =
        std::make_unique<interface::KernelSession>(false, MemoryManager::Layout::Partitioned);
    const int waiter = Create(sem, "P 1\nEXIT 0");
    interface::AdvanceTick(sem);
    Require(sem.kernel->Suspend(waiter, error), "删除前的信号量阻塞挂起失败");
    interface::RemoveProcess(sem, waiter);
    const int next = Create(sem, "V 1\nP 1\nEXIT 0");
    for (int i = 0; i < 3; ++i)
        interface::AdvanceTick(sem);
    Require(interface::FindProcess(sem, next)->state == "结束", "删除 P 等待者后信号量队列损坏");
}

void TestProducerConsumerExit() {
    auto state = interface::MakeDemoState();
    for (int tick = 0; tick < 500; ++tick)
        interface::AdvanceTick(state);
    const auto& producer = state.processes.at(0);
    const auto& consumer = state.processes.at(1);
    Require(producer.state == "结束" && producer.exitCode == 0 && producer.cpuTime == 5 * 45 &&
                consumer.state == "结束" && consumer.exitCode == 0 && consumer.cpuTime == 20 * 12 &&
                consumer.lastReadValue == 44,
            "生产者与消费者应各完成 20 次循环缓冲区读写");
}

void TestRingExamples() {
    auto state = interface::MakeDemoState();
    interface::RemoveProcess(state, 2);
    for (int i = 0; i < 80; ++i)
        interface::AdvanceTick(state);
    const auto* producer = interface::FindProcess(state, 1);
    Require(producer->state == "阻塞" && producer->pc == 1 && producer->cpuTime == 46,
            "写满四个槽后，第五次申请空位应阻塞");
    for (int i = 0; i < 4; ++i)
        Require(state.kernel->sharedValue(i) == 11 * (i + 1), "生产者没有依次写入全部四个槽位");

    std::string error;
    const auto* consumer =
        interface::AddProcess(state, "consumer", "/examples/consumer.txt", error);
    Require(consumer != nullptr, error);
    std::vector<int> values;
    for (int i = 0; i < 500 && consumer->state != "结束"; ++i) {
        const int before = consumer->lastReadValue;
        interface::AdvanceTick(state);
        if (consumer->lastReadValue != before) values.push_back(consumer->lastReadValue);
    }
    Require(values.size() == 20 && interface::FindProcess(state, 1)->state == "结束" &&
                consumer->state == "结束",
            "消费者启动后未唤醒生产者并读完全部产品");
    for (int i = 0; i < 20; ++i)
        Require(values[i] == 11 * (i % 4 + 1), "读指针绕回后未保持先进先出");
}

void TestRingCancellation() {
    interface::AppState s;
    const int put = Create(s, "P 2\nP 0\nPUT 77\nV 0\nV 1\nEXIT 0");
    for (int i = 0; i < 3; ++i)
        interface::AdvanceTick(s);
    interface::RemoveProcess(s, put);
    const int get = Create(s, "P 1\nP 0\nGET\nV 0\nV 2\nEXIT 0");
    for (int i = 0; i < 3; ++i)
        interface::AdvanceTick(s);
    Require(interface::FindProcess(s, get)->lastReadValue == 77, "写入后撤销应交付已写入的产品");
    interface::RemoveProcess(s, get);
    const int next = Create(s, "P 2\nP 2\nP 2\nP 2\nP 0\nV 0\nEXIT 0");
    for (int i = 0; i < 8; ++i)
        interface::AdvanceTick(s);
    Require(interface::FindProcess(s, next)->state == "结束", "取出后撤销应归还空位和互斥锁");
}

void TestProducerConsumerRestart() {
    auto state = interface::MakeDemoState();
    int producer = state.processes[0].pid;
    int consumer = state.processes[1].pid;
    interface::AdvanceTick(state);
    interface::AdvanceTick(state);
    Require(interface::FindProcess(state, producer)->pc == 2, "原生产者应已拿到空位和互斥锁");

    for (int restart = 0; restart < 2; ++restart) {
        interface::RemoveProcess(state, producer);
        interface::RemoveProcess(state, consumer);
        std::string error;
        auto* process = interface::AddProcess(state, "producer", "/examples/producer.txt", error);
        Require(process != nullptr, error);
        producer = process->pid;
        process = interface::AddProcess(state, "consumer", "/examples/consumer.txt", error);
        Require(process != nullptr, error);
        consumer = process->pid;
        for (int tick = 0; tick < 100; ++tick)
            interface::AdvanceTick(state);
        Require(interface::FindProcess(state, producer)->cpuTime > 45 &&
                    interface::FindProcess(state, consumer)->cpuTime > 12,
                "重新启动后生产者和消费者应各完成一轮，并继续运行");
    }
}

void TestCancellationAfterSemaphoreHandoff() {
    interface::AppState state;
    state.timeQuantum = 1;
    const int holder = Create(state, "P 2\nP 0\nCOMPUTE 10\nV 0\nV 1\nEXIT 0");
    interface::AdvanceTick(state);
    interface::AdvanceTick(state);
    const int next = Create(state, "P 0\nV 0\nEXIT 0");
    interface::AdvanceTick(state);
    interface::AdvanceTick(state);
    Require(interface::FindProcess(state, next)->state == "阻塞", "后来的进程应正在等待锁");
    interface::RemoveProcess(state, holder);
    Require(interface::FindProcess(state, next)->state == "就绪", "回收的锁应唤醒等待者");
    interface::RemoveProcess(state, next);

    const int reuse = Create(state, "P 2\nP 2\nP 2\nP 2\nP 0\nV 0\nV 2\nV 2\nV 2\nV 2\nEXIT 0");
    for (int tick = 0; tick < 12; ++tick)
        interface::AdvanceTick(state);
    Require(interface::FindProcess(state, reuse)->state == "结束",
            "还未执行下一条指令就被删除的进程应归还接到的锁，原生产者应归还空位");
}

void TestCancellationPreservesPublishedData() {
    interface::AppState state;
    state.kernel = std::make_unique<interface::KernelSession>(true);
    const int waiter = Create(state, "P 1\nACCESS 0\nV 2\nEXIT 0");
    interface::AdvanceTick(state);
    const int producer = Create(state, "P 2\nWRITE 0 42\nV 1\nCOMPUTE 10\nEXIT 0");
    for (int tick = 0; tick < 3; ++tick)
        interface::AdvanceTick(state);
    Require(interface::FindProcess(state, waiter)->state == "就绪", "发布数据应唤醒等待者");
    interface::RemoveProcess(state, producer);
    interface::RemoveProcess(state, waiter);

    const int fills = Create(state, "P 2\nP 2\nP 2\nP 2\nEXIT 0");
    for (int i = 0; i < CPU::ringCapacity; ++i)
        interface::AdvanceTick(state);
    Require(interface::FindProcess(state, fills)->state == "阻塞", "发布的数据仍应占用一个空位");
    const int consumer = Create(state, "P 1\nACCESS 0\nV 2\nEXIT 0");
    for (int tick = 0; tick < 5; ++tick)
        interface::AdvanceTick(state);
    Require(interface::FindProcess(state, consumer)->state == "结束" &&
                interface::FindProcess(state, consumer)->lastReadValue == 42 &&
                interface::FindProcess(state, fills)->state == "结束",
            "被删除的等待者应归还已经收到的数据许可，让下一个消费者完成读取");
}

void TestLoadingAndCapacity() {
    interface::AppState state;
    state.kernel =
        std::make_unique<interface::KernelSession>(false, MemoryManager::Layout::Partitioned);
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
    for (int i = 0; i < Dram::privateMemoryUnits; ++i)
        Create(state, "COMPUTE 1\nEXIT 0");
    const int first = state.processes.front().pid;
    Require(interface::AddProcess(state, "overflow", "/examples/program.txt", error) &&
                state.processes.size() == 17 && state.memoryUsedUnits == Dram::privateMemoryUnits &&
                interface::FindProcess(state, first)->state == "挂起" &&
                interface::FindProcess(state, first)->memoryUnits == 0 &&
                state.kernel->entries().at(first).process.pcb->state == PCB::READY_SUSPENDED,
            "第 17 个进程应触发自动换出，保留旧进程并同步挂起状态");
    Require(std::any_of(state.logs.begin(), state.logs.end(),
                        [](const auto& log) {
                            return log.message.find("自动换出：READY → READY_SUSPENDED") !=
                                   std::string::npos;
                        }),
            "自动换出缺少界面日志");
    while (state.processes.size() < Dram::processCapacity)
        Require(interface::AddProcess(state, "fill", "/examples/program.txt", error) != nullptr,
                "PCB 未满时未能利用交换区继续创建");
    Require(state.memoryUsedUnits == Dram::privateMemoryUnits &&
                std::count_if(state.processes.begin(), state.processes.end(),
                              [](const auto& process) { return process.state == "挂起"; }) ==
                    Dram::swapMemoryUnits &&
                !interface::AddProcess(state, "overflow", "/examples/program.txt", error),
            "应容纳主存与交换区中的进程，PCB 满后停止创建");
    interface::RemoveProcess(state, state.processes.front().pid);
    Require(interface::AddProcess(state, "reused", "/examples/program.txt", error) &&
                state.memoryUsedUnits == Dram::privateMemoryUnits,
            "删除后未释放 PCB 和内存供重用");
}

void TestAutomaticBlockedSwapDisplay() {
    interface::AppState state;
    state.kernel =
        std::make_unique<interface::KernelSession>(false, MemoryManager::Layout::Partitioned);
    for (int i = 0; i < Dram::privateMemoryUnits; ++i)
        Create(state, "P 1\nEXIT 0");
    for (int i = 0; i < Dram::privateMemoryUnits; ++i)
        interface::AdvanceTick(state);
    Require(state.kernel->readyPids().empty() && state.kernel->runningPid() == 0,
            "消费者应全部等待信号量");
    const int first = state.processes.front().pid;
    Create(state, "V 1\nEXIT 0");
    Require(state.processes.size() == 17 && state.memoryUsedUnits == Dram::privateMemoryUnits &&
                interface::FindProcess(state, first)->state == "挂起" &&
                interface::FindProcess(state, first)->waitReason == "阻塞挂起；等待信号量" &&
                state.kernel->entries().at(first).process.pcb->state == PCB::BLOCK_SUSPENDED,
            "无就绪进程时应换出阻塞进程，并同步到界面");
    Require(std::any_of(state.logs.begin(), state.logs.end(),
                        [](const auto& log) {
                            return log.message.find("自动换出：BLOCK → BLOCK_SUSPENDED") !=
                                   std::string::npos;
                        }),
            "自动阻塞挂起缺少日志");
    interface::AdvanceTick(state);
    Require(state.kernel->entries().at(first).process.pcb->state == PCB::READY_SUSPENDED &&
                interface::FindProcess(state, first)->state == "挂起",
            "新生产者唤醒换出进程后仍应显示挂起");
}
} // namespace

int main() {
    try {
        TestPreemptionPreservesInstruction();
        TestReadySuspend();
        TestBlockedSuspendWithIo();
        TestBlockedSuspendWithSemaphore();
        TestIoAndYield();
        TestSemaphoreAndSharedBuffer();
        TestSessionIsolationAndCancellation();
        TestProducerConsumerExit();
        TestRingExamples();
        TestRingCancellation();
        TestProducerConsumerRestart();
        TestCancellationAfterSemaphoreHandoff();
        TestCancellationPreservesPublishedData();
        TestLoadingAndCapacity();
        TestAutomaticBlockedSwapDisplay();
        std::cout << "TUI 与真实内核集成测试通过\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
