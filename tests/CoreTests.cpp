#include "kernel/core/CPU.h"
#include "kernel/core/Core.h"
#include "kernel/process/Dispatcher.h"

#include <iostream>
#include <stdexcept>

void testBlockedProcesses() {
    Core core;
    CPU cpu;
    PCB first;
    PCB second;
    Process firstProcess;
    Process secondProcess;
    first.process = &firstProcess;
    firstProcess.pcb = &first;
    second.process = &secondProcess;
    secondProcess.pcb = &second;
    Core::blockedProcesses = {};
    Dispatcher::processes = {};

    if (core.processBlocked() != Core::SUCCESS) {
        throw std::runtime_error("空队列处理错误");
    }
    first.state = PCB::RUNNING;
    second.state = PCB::RUNNING;
    cpu.pcb = &first;
    if (cpu.execute({Instruction::IO, 2}) != CPU::IO) {
        throw std::runtime_error("未提交首个 I/O 请求");
    }
    cpu.pcb = &second;
    if (cpu.execute({Instruction::READ, 1}) != CPU::IO || Core::blockedProcesses.size() != 2) {
        throw std::runtime_error("未提交第二个 I/O 请求");
    }

    if (core.processBlocked() != Core::SUCCESS || first.ioRemainingTicks != 1 || !first.IOtag ||
        first.state != PCB::BLOCK || second.ioRemainingTicks != 1 ||
        Core::blockedProcesses.size() != 2 || !Dispatcher::processes.empty()) {
        throw std::runtime_error("请求提前唤醒或单设备同时服务了多个请求");
    }
    if (core.processBlocked() != Core::SUCCESS || first.state != PCB::READY || first.IOtag ||
        first.ioRemainingTicks != 0 || first.programCounter != 1 || first.CPUTime != 0 ||
        Core::blockedProcesses.size() != 1 || Core::blockedProcesses.front() != &second ||
        Dispatcher::processes.size() != 1 || Dispatcher::processes.front().pcb != &first) {
        throw std::runtime_error("完成请求未正确唤醒或破坏了执行上下文");
    }
    if (core.processBlocked() != Core::SUCCESS || second.state != PCB::READY || second.IOtag ||
        second.ioRemainingTicks != 0 || !Core::blockedProcesses.empty() ||
        Dispatcher::processes.size() != 2) {
        throw std::runtime_error("后续请求未完成或进程重复加入就绪队列");
    }
    cpu.contextShifter();
    if (cpu.pcb != &first || cpu.execute({Instruction::COMPUTE, 1}) != CPU::CONTINUE ||
        first.programCounter != 2) {
        throw std::runtime_error("唤醒后未能从下一条指令恢复执行");
    }
    cpu.contextShifter();
    if (cpu.pcb != &second || !Dispatcher::processes.empty() ||
        core.processBlocked() != Core::SUCCESS || !Dispatcher::processes.empty()) {
        throw std::runtime_error("唤醒顺序错误或空队列重复唤醒进程");
    }
}

void testPrivateMemoryLifecycle() {
    Core core{.dram = Dram(MemoryManager::Layout::Partitioned)};
    PCB* first = nullptr;
    PCB* second = nullptr;
    if (core.createProcess(first, 6) != Core::SUCCESS ||
        core.createProcess(second, 4) != Core::SUCCESS ||
        core.releaseProcessMemory(*first) != Core::FAILURE) {
        throw std::runtime_error("创建进程应分配私有内存，且不得提前回收");
    }
    if (!core.dram.writePrivate(first->pid, 5, 42) || core.dram.readPrivate(first->pid, 5) != 42 ||
        core.dram.readPrivate(first->pid, 6) || core.dram.readPrivate(second->pid, 0) != 0 ||
        !core.ipc.send(first->pid, second->pid, 17) ||
        !core.ipc.createShared(first->pid, "lifetime", 1)) {
        throw std::runtime_error("进程创建后应可访问私有内存和本内核的通信资源");
    }

    first->state = PCB::END;
    if (core.releaseProcessMemory(*first) != Core::SUCCESS ||
        core.releaseProcessMemory(*first) != Core::FAILURE || first->state != PCB::END) {
        throw std::runtime_error("内存应只回收一次，并保留已退出的 PCB");
    }
    if (core.dram.readPrivate(first->pid, 5) || core.ipc.send(second->pid, first->pid, 17) ||
        core.ipc.attachShared(second->pid, "lifetime")) {
        throw std::runtime_error("退出时应清理该进程的私有内存、邮箱及最后一个共享区引用");
    }

    PCB* third = nullptr;
    if (core.createProcess(third, 7) != Core::FAILURE || third != nullptr ||
        core.dram.getPCBList()[2].state != PCB::BLANK) {
        throw std::runtime_error("不连续的空闲空间不能用于分配，失败也不得占用 PCB");
    }
    if (core.createProcess(third, 3) != Core::SUCCESS || third->pid != second->pid + 1) {
        throw std::runtime_error("分配失败后应能重试，且不得消耗 PID");
    }
    const auto partitions = core.dram.memoryPartitions();
    if (partitions.size() != 4 || partitions.front().start != 0 || partitions.front().units != 3 ||
        partitions.front().pid != third->pid) {
        throw std::runtime_error("首次适应应选用第一个足够大的空闲分区");
    }

    third->state = PCB::END;
    second->state = PCB::END;
    if (core.releaseProcessMemory(*third) != Core::SUCCESS ||
        core.releaseProcessMemory(*second) != Core::SUCCESS) {
        throw std::runtime_error("退出时回收私有内存失败");
    }
    const auto free = core.dram.memoryPartitions();
    if (free.size() != 1 || free.front().start != 0 ||
        free.front().units != Dram::privateMemoryUnits || free.front().pid != 0) {
        throw std::runtime_error("回收应合并左右相邻的空闲分区");
    }
}

void testCreateWithAutomaticSwap() {
    Core core{.dram = Dram(MemoryManager::Layout::Partitioned)};
    Dispatcher::processes = {};
    PCB* first = nullptr;
    PCB* second = nullptr;
    PCB* third = nullptr;
    PCB* created = nullptr;
    Process firstProcess;
    Process secondProcess;
    Process thirdProcess;
    Process createdProcess;
    if (core.createProcess(first, 4) != Core::SUCCESS ||
        core.createProcess(second, 4) != Core::SUCCESS ||
        core.createProcess(third, 8) != Core::SUCCESS)
        throw std::runtime_error("自动换出测试创建失败");
    first->process = &firstProcess;
    firstProcess.pcb = first;
    second->process = &secondProcess;
    secondProcess.pcb = second;
    third->process = &thirdProcess;
    thirdProcess.pcb = third;
    // 入队顺序不同于 PCB 顺序，验证按就绪队列选择目标。
    core.setProcessReady(second);
    core.setProcessReady(first);
    core.setProcessReady(third);
    first->programCounter = 2;
    first->instructionRemainingTicks = 3;
    core.dram.writePrivate(third->pid, 0, 42);

    if (core.createProcess(created, 8) != Core::SUCCESS || first->state != PCB::READY_SUSPENDED ||
        second->state != PCB::READY_SUSPENDED || third->state != PCB::READY ||
        created->state != PCB::CREATING || Dispatcher::processes.size() != 1 ||
        Dispatcher::processes.front().pcb != third || first->programCounter != 2 ||
        first->instructionRemainingTicks != 3 || core.dram.readPrivate(first->pid, 0) ||
        core.dram.readPrivate(second->pid, 0) || core.dram.readPrivate(third->pid, 0) != 42 ||
        core.dram.readPrivate(created->pid, 7) != 0)
        throw std::runtime_error("创建应连续换出两个就绪进程，并保留执行现场和其他进程数据");
    created->process = &createdProcess;
    createdProcess.pcb = created;
    core.setProcessReady(created);
    core.dram.writePrivate(created->pid, 0, 99);

    PCB* failed = nullptr;
    const int nextPid = core.pid_;
    if (core.createProcess(failed, 12) != Core::FAILURE || failed != nullptr ||
        core.pid_ != nextPid || core.dram.getPCBList()[4].state != PCB::BLANK ||
        third->state != PCB::READY_SUSPENDED || created->state != PCB::READY ||
        Dispatcher::processes.size() != 1 || Dispatcher::processes.front().pcb != created ||
        core.dram.readPrivate(created->pid, 0) != 99)
        throw std::runtime_error("交换区不足应停止创建，保留已换出的状态及未换出的就绪进程");
    Dispatcher::processes = {};
}

void testReadySuspendSwapCapacity() {
    Core core{.dram = Dram(MemoryManager::Layout::Partitioned)};
    Dispatcher::processes = {};
    PCB* first = nullptr;
    PCB* second = nullptr;
    Process firstProcess;
    Process secondProcess;
    if (core.createProcess(first, Dram::privateMemoryUnits) != Core::SUCCESS)
        throw std::runtime_error("挂起测试创建失败");
    first->process = &firstProcess;
    firstProcess.pcb = first;
    core.setProcessReady(first);
    if (core.suspendProcess(first) != Core::SUCCESS || first->state != PCB::READY_SUSPENDED ||
        !Dispatcher::processes.empty() || core.dram.readPrivate(first->pid, 0))
        throw std::runtime_error("挂起未换出内存或未退出就绪队列");
    if (core.suspendProcess(first) != Core::FAILURE) throw std::runtime_error("重复挂起应失败");

    if (core.createProcess(second, Dram::privateMemoryUnits) != Core::SUCCESS)
        throw std::runtime_error("挂起释放的主存无法重用");
    second->process = &secondProcess;
    secondProcess.pcb = second;
    core.setProcessReady(second);
    core.dram.writePrivate(second->pid, 0, 42);
    if (core.suspendProcess(second) != Core::FAILURE || second->state != PCB::READY ||
        Dispatcher::processes.size() != 1 || Dispatcher::processes.front().pcb != second ||
        core.dram.readPrivate(second->pid, 0) != 42)
        throw std::runtime_error("交换区满时不应改变进程状态、内存或就绪队列");

    first->state = PCB::END;
    if (core.releaseProcessMemory(*first) != Core::SUCCESS ||
        core.suspendProcess(second) != Core::SUCCESS || second->state != PCB::READY_SUSPENDED ||
        !Dispatcher::processes.empty())
        throw std::runtime_error("结束挂起进程后未释放交换区供重用");
    second->state = PCB::END;
    if (core.releaseProcessMemory(*second) != Core::SUCCESS)
        throw std::runtime_error("挂起进程回收失败");
}

int main() {
    try {
        testBlockedProcesses();
        testPrivateMemoryLifecycle();
        testCreateWithAutomaticSwap();
        testReadySuspendSwapCapacity();
        Core core;
        for (PCB& slot : core.dram.getPCBList()) {
            PCB* pcb = nullptr;
            if (core.createProcess(pcb) != Core::SUCCESS || pcb != &slot ||
                slot.state != PCB::CREATING || slot.CPUTime != 0 || slot.programCounter != 0) {
                throw std::runtime_error("创建未返回真实的主存槽位");
            }
            // 回收主存但保留 END PCB，单独验证 PCB 表容量。
            pcb->state = PCB::END;
            if (core.releaseProcessMemory(*pcb) != Core::SUCCESS)
                throw std::runtime_error("PCB 容量测试回收主存失败");
        }
        PCB* full = nullptr;
        if (core.createProcess(full) != Core::FAILURE || full != nullptr) {
            throw std::runtime_error("PCB 表满时未正确返回失败");
        }
        Core family;
        PCB* parent = nullptr;
        family.createProcess(parent);
        if (family.createChildProcess(nullptr) != Core::FAILURE ||
            family.createChildProcess(parent) != Core::SUCCESS || parent->childrens.size() != 1) {
            throw std::runtime_error("创建子进程失败");
        }
        PCB* child = parent->childrens.front();
        if (child != &family.dram.getPCBList()[1] || child->ppid != parent->pid ||
            child->state != PCB::CREATING) {
            throw std::runtime_error("子进程未关联有效的主存槽位");
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
