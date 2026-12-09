#include "kernel/core/CPU.h"
#include "kernel/core/Core.h"
#include "kernel/memory/Dram.h"
#include "kernel/process/Dispatcher.h"

void CPU::contextShifter() {
    if (pcb != nullptr && pcb->state == PCB::RUNNING) {
        pcb->state = PCB::READY;
    }
    pcb = Dispatcher::nextProcess().pcb;
    if (pcb != nullptr) {
        pcb->state = PCB::RUNNING;
    }
}

CPU::State CPU::execute(Instruction instruction) {
    if (pcb == nullptr || pcb->state != PCB::RUNNING) {
        return ERROR;
    }

    switch (instruction.type) {
        case Instruction::COMPUTE:
            if (instruction.argument <= 0) {
                return ERROR;
            }
            if (pcb->instructionRemainingTicks == 0) {
                pcb->instructionRemainingTicks = instruction.argument;
            }
            --pcb->instructionRemainingTicks;
            ++pcb->CPUTime;
            if (pcb->instructionRemainingTicks == 0) {
                ++pcb->programCounter;
            }
            return CONTINUE;

        case Instruction::IO:
        case Instruction::READ:
            if (instruction.argument <= 0 || pcb->instructionRemainingTicks != 0) {
                return ERROR;
            }
            pcb->ioRemainingTicks = instruction.argument;
            ++pcb->programCounter;
            pcb->state = PCB::BLOCK;
            pcb->IOtag = true;
            Core::blockedProcesses.push(pcb);
            return IO;

        case Instruction::Yield:
            if (instruction.argument != 0 || pcb->instructionRemainingTicks != 0) {
                return ERROR;
            }
            ++pcb->programCounter;
            pcb->state = PCB::READY;
            return YIELDED;

        case Instruction::Exit:
            if (pcb->instructionRemainingTicks != 0) {
                return ERROR;
            }
            pcb->exitCode = instruction.argument;
            ++pcb->programCounter;
            pcb->state = PCB::END;
            return END;

        case Instruction::ACCESS:
            if (!Dram::validSharedIndex(instruction.argument)) {
                return ERROR;
            }
            pcb->lastReadValue = Dram::buffer[instruction.argument];
            ++pcb->CPUTime;
            ++pcb->programCounter;
            return CONTINUE;

        case Instruction::WRITE:
            if (!Dram::validSharedIndex(instruction.argument)) {
                return ERROR;
            }
            Dram::buffer[instruction.argument] = instruction.value;
            ++pcb->CPUTime;
            ++pcb->programCounter;
            return CONTINUE;

        case Instruction::JUMP:
            if (pcb->process == nullptr || pcb->instructionRemainingTicks != 0 ||
                instruction.argument < 0 ||
                static_cast<std::size_t>(instruction.argument) >= pcb->process->programs.size()) {
                return ERROR;
            }
            pcb->programCounter = static_cast<std::size_t>(instruction.argument);
            ++pcb->CPUTime;
            return CONTINUE;

        case Instruction::P:
        case Instruction::V: {
            if (instruction.argument < Core::MUTEX || instruction.argument > Core::EMPTY ||
                pcb->instructionRemainingTicks != 0) {
                return ERROR;
            }
            Core::Semaphore* semaphores[] = {&mutex, &full, &empty};
            if (instruction.type == Instruction::P) {
                Core::wait(pcb, semaphores[instruction.argument]);
            } else {
                Core::signal(pcb, semaphores[instruction.argument]);
            }
            // P 阻塞后已取得等待资格，唤醒时必须从下一条指令继续。
            ++pcb->programCounter;
            ++pcb->CPUTime;
            return pcb->state == PCB::BLOCK ? BLOCKED : CONTINUE;
        }

        default: return ERROR;
    }
}
