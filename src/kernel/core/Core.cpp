#include "kernel/core/Core.h"
#include "kernel/core/CPU.h"
#include "kernel/core/IO.h"
#include "kernel/process/Dispatcher.h"
#include "kernel/process/PCB.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <utility>
#include <vector>

Core::State Core::createProcess(PCB*& pcb, int memoryUnits) {
    pcb = nullptr;
    for (PCB& slot : dram.getPCBList()) {
        if (slot.state == PCB::BLANK) {
            while (!dram.allocateMemory(pid_, memoryUnits)) {
                PCB* targetPcb = nullptr;
                if (!Dispatcher::processes.empty()) {
                    targetPcb = Dispatcher::processes.front().pcb;
                } else {
                    // 全部进程都在等待时，也可以换出阻塞进程腾出主存。
                    for (PCB& candidate : dram.getPCBList()) {
                        if (candidate.state == PCB::BLOCK) {
                            targetPcb = &candidate;
                            break;
                        }
                    }
                }
                if (targetPcb == nullptr) return FAILURE;
                if (suspendProcess(targetPcb) == FAILURE) return FAILURE;
            }
            try {
                if (!ipc.registerProcess(pid_)) {
                    dram.releaseMemory(pid_);
                    return FAILURE;
                }
            } catch (...) {
                dram.releaseMemory(pid_);
                throw;
            }
            slot = PCB{};
            slot.state = PCB::CREATING;
            slot.pid = allocatePid();
            pcb = &slot;
            return SUCCESS;
        }
    }
    return FAILURE;
}

Core::State Core::createChildProcess(PCB* pcb) {
    if (pcb == nullptr) {
        return FAILURE;
    }
    PCB* child = nullptr;
    if (createProcess(child) == FAILURE) {
        return FAILURE;
    }
    child->ppid = pcb->pid;
    pcb->childrens.push_back(child);
    return SUCCESS;
}

Core::State Core::releaseProcessMemory(const PCB& pcb) {
    const auto isOwned = [&pcb](const PCB& slot) { return &slot == &pcb; };
    if (pcb.state != PCB::END || !std::ranges::any_of(dram.getPCBList(), isOwned)) {
        return FAILURE;
    }
    if (!dram.releaseMemory(pcb.pid)) {
        return FAILURE;
    }
    ipc.removeProcess(pcb.pid);
    if (resources) {
        const auto granted = resources->removeProcess(pcb.pid);
        if (granted) wakeGranted(*granted);
    }
    return SUCCESS;
}

PCB* Core::findProcess(int pid) {
    for (auto& pcb : dram.getPCBList()) {
        if (pcb.state != PCB::BLANK && pcb.pid == pid) return &pcb;
    }
    return nullptr;
}

bool Core::sendMessage(int sender, int recipient, int value) {
    if (!ipc.send(sender, recipient, value)) return false;
    auto* receiver = findProcess(recipient);
    if (receiver && !receiver->threads.empty()) {
        for (auto& [tid, thread] : receiver->threads) {
            if (thread.wait != PCB::Wait::Message) continue;
            thread.lastReadValue = ipc.receive(recipient).value->value;
            receiver->lastReadValue = thread.lastReadValue;
            resume(&thread);
            break;
        }
    } else if (receiver && receiver->wait == PCB::Wait::Message) {
        receiver->lastReadValue = ipc.receive(recipient).value->value;
        resume(receiver);
    }
    return true;
}

void Core::wakeGranted(std::span<const int> granted) {
    for (int pid : granted) {
        auto* pcb = findProcess(pid);
        if (pcb && !pcb->threads.empty()) {
            for (auto& [tid, thread] : pcb->threads) {
                if (thread.wait == PCB::Wait::Resource || thread.wait == PCB::Wait::Unsafe)
                    resume(&thread);
            }
        } else if (pcb && (pcb->wait == PCB::Wait::Resource || pcb->wait == PCB::Wait::Unsafe)) {
            resume(pcb);
        }
    }
}

Core::State Core::setProcessReady(PCB* pcb) {
    pcb->state = PCB::READY;
    Dispatcher::addProcess(*pcb->process);
    return SUCCESS;
}

Core::State Core::suspendProcess(PCB* targetPcb) {
    if (targetPcb->state != PCB::READY && targetPcb->state != PCB::BLOCK) return FAILURE;
    // 先确保交换成功，再退出调度；交换区满时进程仍可正常运行。
    if (!dram.swapOut(targetPcb->pid)) return FAILURE;

    if (targetPcb->state == PCB::BLOCK) {
        // 保留等待队列中的位置，I/O 完成或信号量到达后仍需处理唤醒。
        targetPcb->state = PCB::BLOCK_SUSPENDED;
        return SUCCESS;
    }

    std::queue<Process> remainingProcesses;
    while (!Dispatcher::processes.empty()) {
        Process currentProcess = Dispatcher::processes.front();
        Dispatcher::processes.pop();
        // 目标进程不再入队，其他进程按原顺序保留。
        if (currentProcess.pcb != targetPcb) {
            remainingProcesses.push(currentProcess);
        }
    }
    Dispatcher::processes = std::move(remainingProcesses);
    targetPcb->state = PCB::READY_SUSPENDED;
    return SUCCESS;
}

Core::State Core::loadfile(Process* process, const std::string& filename) {
    if (process == nullptr) {
        return FAILURE;
    }

    std::ifstream fileStream(filename);
    if (!fileStream.is_open()) {
        return FAILURE;
    }
    return loadProgram(process, fileStream);
}

Core::State Core::loadProgram(Process* process, std::istream& input) {
    if (process == nullptr) return FAILURE;
    std::vector<Instruction> programs;
    std::string line;
    try {
        while (std::getline(input, line)) {
            if (line.find_first_not_of(" \t\r\n\v\f") == std::string::npos) {
                continue;
            }
            programs.push_back(Instruction::parseInstruction(line));
        }
    } catch (const std::invalid_argument&) {
        return FAILURE;
    }

    if (!input.eof() || input.bad() || programs.empty()) {
        return FAILURE;
    }

    process->programs = std::move(programs);
    return SUCCESS;
}

Core::State Core::processBlocked() {
    if (blockedProcesses.empty()) {
        return SUCCESS;
    }
    auto* pcb = blockedProcesses.front();
    io.processIORequest(pcb);
    if (pcb->IOtag) {
        return SUCCESS;
    }
    resume(pcb);
    blockedProcesses.pop();
    return SUCCESS;
}

void Core::wait(ExecutionContext* pcb, Semaphore* semaphore) {
    semaphore->value--;
    if (semaphore->value < 0) {
        block(pcb, semaphore);
    }
}

void Core::block(ExecutionContext* pcb, Semaphore* semaphore) {
    pcb->state = PCB::BLOCK;
    semaphore->PCBlist.push_back(pcb);
}

void Core::wakeup(ExecutionContext* pcb, Semaphore* semaphore) {
    pcb = semaphore->PCBlist.front();
    semaphore->PCBlist.pop_front();
    resume(pcb);
}

void Core::resume(ExecutionContext* pcb) {
    pcb->wait = PCB::Wait::None;
    if (pcb->state == PCB::BLOCK_SUSPENDED) {
        pcb->state = PCB::READY_SUSPENDED;
        return;
    }
    pcb->state = PCB::READY;
    // 用户线程唤醒后由所属进程重新映射，不能再投递一次整个进程。
    if (pcb->process->pcb == pcb) Dispatcher::addProcess(*pcb->process);
}

void Core::signal(ExecutionContext* pcb, Semaphore* semaphore) {
    semaphore->value++;
    if (semaphore->value <= 0) {
        wakeup(pcb, semaphore);
    }
}

void Core::RR(CPU* cpu) {
    ++sliceUsed;
    if (sliceUsed >= timeQuantum) {
        setProcessReady(cpu->pcb);
        cpu->pcb = nullptr;
    }
}
