#include "CPU.h"
#include "Core.h"
#include "Dispatcher.h"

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

int main() {
    try {
        testBlockedProcesses();
        Core core;
        for (PCB& slot : core.dram.getPCBList()) {
            PCB* pcb = nullptr;
            if (core.createProcess(pcb) != Core::SUCCESS || pcb != &slot ||
                slot.state != PCB::CREATING || slot.CPUTime != 0 || slot.programCounter != 0) {
                throw std::runtime_error("创建未返回真实的主存槽位");
            }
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
