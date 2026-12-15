#include "kernel/core/CPU.h"
#include "kernel/core/Core.h"
#include "kernel/memory/Dram.h"
#include "kernel/process/Dispatcher.h"
#include <algorithm>

void CPU::contextShifter() {
    if (pcb != nullptr && pcb->state == PCB::RUNNING) {
        pcb->state = PCB::READY;
    }
    pcb = Dispatcher::nextProcess().pcb;
    if (pcb != nullptr) {
        pcb->state = PCB::RUNNING;
    }
}

std::array<Core::Semaphore*, CPU::semaphoreCount> CPU::semaphores() {
    return {&mutex, &full, &empty};
}

void CPU::consumeGrant(int index) {
    auto owner = grants_.find(pcb);
    if (index == Core::MUTEX) {
        // V 仍允许由另一个进程发出，这时注销被归还的锁许可。
        if (owner == grants_.end() || owner->second[index] == 0) {
            owner = std::find_if(grants_.begin(), grants_.end(),
                                 [](const auto& entry) { return entry.second[Core::MUTEX] > 0; });
        }
    } else if (owner != grants_.end() && owner->second[index] == 0) {
        // 生产者把空位变成数据，消费者把数据变回空位。
        index = index == Core::FULL ? Core::EMPTY : Core::FULL;
    }
    if (owner != grants_.end() && owner->second[index] > 0) --owner->second[index];
}

void CPU::postSemaphore(PCB* process, int index) {
    auto* semaphore = semaphores()[index];
    auto* waiter = semaphore->PCBlist.empty() ? nullptr : semaphore->PCBlist.front();
    Core::signal(process, semaphore);
    // P 唤醒后从下一条指令继续，许可在被调度前就已交给等待者。
    if (waiter) ++grants_.at(waiter)[index];
}

void CPU::releaseProcessSemaphores(PCB* process, bool interrupted) {
    for (auto* semaphore : semaphores()) {
        const auto removed = std::erase(semaphore->PCBlist, process);
        semaphore->value += static_cast<int>(removed);
    }
    const auto entry = grants_.extract(process);
    if (entry.empty()) return;
    const int last = interrupted ? Core::EMPTY : Core::MUTEX;
    for (int index = Core::MUTEX; index <= last; ++index) {
        for (int remaining = entry.mapped()[index]; remaining > 0; --remaining)
            postSemaphore(process, index);
    }
}

CPU::State CPU::execute(Instruction instruction, Core* core) {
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
        case Instruction::LOOP: {
            if (pcb->process == nullptr || pcb->instructionRemainingTicks != 0 ||
                instruction.argument < 0 ||
                static_cast<std::size_t>(instruction.argument) >= pcb->process->programs.size()) {
                return ERROR;
            }
            auto nextPC = static_cast<std::size_t>(instruction.argument);
            if (instruction.type == Instruction::LOOP) {
                if (instruction.value <= 0) return ERROR;
                auto& completed = pcb->loopCounts[pcb->programCounter];
                if (++completed == instruction.value) {
                    completed = 0;
                    nextPC = pcb->programCounter + 1;
                }
            }
            pcb->programCounter = nextPC;
            ++pcb->CPUTime;
            return CONTINUE;
        }

        case Instruction::REQUEST:
        case Instruction::RELEASE: {
            if (!core || !core->resources) return ERROR;
            auto& resources = *core->resources;
            const std::array amount{instruction.argument};
            if (instruction.type == Instruction::REQUEST) {
                const auto result = resources.request(pcb->pid, amount);
                if (result == ResourceManager::RequestResult::Rejected) return ERROR;
                if (result == ResourceManager::RequestResult::Waiting) {
                    pcb->wait =
                        resources.hasAvailable(amount) ? PCB::Wait::Unsafe : PCB::Wait::Resource;
                }
            } else {
                const auto granted = resources.release(pcb->pid, amount);
                if (!granted) return ERROR;
                core->wakeGranted(*granted);
            }
            break;
        }
        case Instruction::SEND:
            if (!core || !core->sendMessage(pcb->pid, instruction.argument, instruction.value))
                return ERROR;
            break;
        case Instruction::RECV: {
            if (!core) return ERROR;
            const auto message = core->ipc.receive(pcb->pid);
            if (message.status == IpcManager::Status::WouldBlock) pcb->wait = PCB::Wait::Message;
            else if (message.value)
                pcb->lastReadValue = message.value->value;
            else
                return ERROR;
            break;
        }
        case Instruction::P:
        case Instruction::V: {
            const int index = instruction.argument;
            if (index < Core::MUTEX || index > Core::EMPTY || pcb->instructionRemainingTicks != 0) {
                return ERROR;
            }
            if (instruction.type == Instruction::P) {
                auto& grants = grants_[pcb];
                Core::wait(pcb, semaphores()[index]);
                if (pcb->state != PCB::BLOCK) ++grants[index];
            } else {
                consumeGrant(index);
                postSemaphore(pcb, index);
            }
            // P 阻塞后已取得等待资格，唤醒时必须从下一条指令继续。
            ++pcb->programCounter;
            ++pcb->CPUTime;
            return pcb->state == PCB::BLOCK ? BLOCKED : CONTINUE;
        }

        default: return ERROR;
    }
    // REQUEST 和 RECV 的等待结果由内核直接交付，唤醒后不重复执行。
    ++pcb->CPUTime;
    ++pcb->programCounter;
    if (pcb->wait == PCB::Wait::None) return CONTINUE;
    pcb->state = PCB::BLOCK;
    return BLOCKED;
}
