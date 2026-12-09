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
            if (!dram.allocateMemory(pid_, memoryUnits)) {
                return FAILURE;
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
    return SUCCESS;
}

Core::State Core::setProcessReady(PCB* pcb) {
    pcb->state = PCB::READY;
    Dispatcher::addProcess(*pcb->process);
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
    PCB* pcb = blockedProcesses.front();
    io.processIORequest(pcb);
    if (pcb->IOtag) {
        return SUCCESS;
    }
    setProcessReady(pcb);
    blockedProcesses.pop();
    return SUCCESS;
}

void Core::wait(PCB* pcb, Semaphore* semaphore) {
    semaphore->value--;
    if (semaphore->value < 0) {
        block(pcb, semaphore);
    }
}

void Core::block(PCB* pcb, Semaphore* semaphore) {
    pcb->state = PCB::BLOCK;
    semaphore->PCBlist.push_back(pcb);
}

void Core::wakeup(PCB* pcb, Semaphore* semaphore) {
    pcb = semaphore->PCBlist.front();
    semaphore->PCBlist.pop_front();
    pcb->state = PCB::READY;
    Dispatcher::addProcess(*pcb->process);
}

void Core::signal(PCB* pcb, Semaphore* semaphore) {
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
