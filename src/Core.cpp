#include "../include/Core.h"
#include "CPU.h"
#include "Dispatcher.h"
#include "IO.h"
#include "PCB.h"
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <utility>
#include <vector>

Core::State Core::createProcess(PCB*& pcb) {
    for (PCB& slot : dram.getPCBList()) {
        if (slot.state == PCB::BLANK) {
            slot = PCB{};
            slot.state = PCB::CREATING;
            slot.pid = allocatePid();
            pcb = &slot;
            return SUCCESS;
        }
    }
    pcb = nullptr;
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

Core::State Core::setProcessReady(PCB* pcb) {
    // I/O 唤醒不依赖 FCB，绑定的 Process 才是调度器需要的对象。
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

    std::vector<Instruction> programs;
    std::string line;
    try {
        while (std::getline(fileStream, line)) {
            if (line.find_first_not_of(" \t\r\n\v\f") == std::string::npos) {
                continue;
            }
            programs.push_back(Instruction::parseInstruction(line));
        }
    } catch (const std::invalid_argument&) {
        return FAILURE;
    }

    if (!fileStream.eof() || fileStream.bad() || programs.empty()) {
        return FAILURE;
    }

    // 整个文件通过检查后再替换，避免失败时破坏已有程序。
    process->programs = std::move(programs);
    return SUCCESS;
}

Core::State Core::processBlocked() {
    if (blockedProcesses.empty()) {
        return SUCCESS;
    }
    PCB* pcb = blockedProcesses.front();
    // 未完成的请求留在队首，单个设备每 tick 只服务一个请求。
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
        std::cout << "抢占" << std::endl;
    }
}
