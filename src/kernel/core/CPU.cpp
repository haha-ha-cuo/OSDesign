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

void CPU::consumeGrant(ExecutionContext* task, int index) {
    auto owner = grants_.find(task);
    if (owner != grants_.end() && owner->second.pending[index] > 0) {
        --owner->second.pending[index];
        return;
    }
    if (index == Core::MUTEX) {
        // V 仍允许由另一个进程发出，这时注销被归还的锁许可。
        if (owner == grants_.end() || owner->second.held[index] == 0) {
            owner = std::find_if(grants_.begin(), grants_.end(), [](const auto& entry) {
                return entry.second.held[Core::MUTEX] > 0;
            });
        }
    } else if (owner != grants_.end() && owner->second.held[index] == 0) {
        // 生产者把空位变成数据，消费者把数据变回空位。
        index = index == Core::FULL ? Core::EMPTY : Core::FULL;
    }
    if (owner != grants_.end() && owner->second.held[index] > 0) --owner->second.held[index];
}

void CPU::postSemaphore(ExecutionContext* process, int index) {
    auto* semaphore = semaphores()[index];
    auto* waiter = semaphore->PCBlist.empty() ? nullptr : semaphore->PCBlist.front();
    Core::signal(process, semaphore);
    // P 唤醒后从下一条指令继续，许可在被调度前就已交给等待者。
    if (waiter) ++grants_.at(waiter).held[index];
}

void CPU::releaseProcessSemaphores(ExecutionContext* process, bool interrupted) {
    for (auto* semaphore : semaphores()) {
        const auto removed = std::erase(semaphore->PCBlist, process);
        semaphore->value += static_cast<int>(removed);
    }
    const auto entry = grants_.extract(process);
    if (entry.empty()) return;
    // 读写指针已前移时必须补发对应的 V，不能把已经写入的产品当作空位归还。
    for (int index = Core::MUTEX; index <= Core::EMPTY; ++index) {
        int remaining = entry.mapped().pending[index];
        if (interrupted || index == Core::MUTEX) remaining += entry.mapped().held[index];
        for (; remaining > 0; --remaining)
            postSemaphore(process, index);
    }
}

CPU::State CPU::execute(Instruction instruction, Core* core) {
    return pcb ? executeThread(*pcb, instruction, core) : ERROR;
}

CPU::State CPU::executeThread(ExecutionContext& context, Instruction instruction, Core* core) {
    auto* task = &context;
    if (task->state != PCB::RUNNING) {
        return ERROR;
    }

    switch (instruction.type) {
        case Instruction::COMPUTE:
            if (instruction.argument <= 0) {
                return ERROR;
            }
            if (task->instructionRemainingTicks == 0) {
                task->instructionRemainingTicks = instruction.argument;
            }
            --task->instructionRemainingTicks;
            ++task->CPUTime;
            if (task->instructionRemainingTicks == 0) {
                ++task->programCounter;
            }
            return CONTINUE;

        case Instruction::IO:
        case Instruction::READ:
            if (instruction.argument <= 0 || task->instructionRemainingTicks != 0) {
                return ERROR;
            }
            task->ioRemainingTicks = instruction.argument;
            ++task->programCounter;
            task->state = PCB::BLOCK;
            task->IOtag = true;
            Core::blockedProcesses.push(task);
            return IO;

        case Instruction::Yield:
            if (instruction.argument != 0 || task->instructionRemainingTicks != 0) {
                return ERROR;
            }
            ++task->programCounter;
            task->state = PCB::READY;
            return YIELDED;

        case Instruction::Exit:
            if (task->instructionRemainingTicks != 0) {
                return ERROR;
            }
            task->exitCode = instruction.argument;
            ++task->programCounter;
            task->state = PCB::END;
            return END;

        case Instruction::ACCESS:
            if (!Dram::validSharedIndex(instruction.argument)) {
                return ERROR;
            }
            task->lastReadValue = Dram::buffer[instruction.argument];
            ++task->CPUTime;
            ++task->programCounter;
            return CONTINUE;

        case Instruction::WRITE:
            if (!Dram::validSharedIndex(instruction.argument)) {
                return ERROR;
            }
            Dram::buffer[instruction.argument] = instruction.value;
            ++task->CPUTime;
            ++task->programCounter;
            return CONTINUE;

        case Instruction::PUT:
        case Instruction::GET: {
            const bool put = instruction.type == Instruction::PUT;
            const auto required = put ? Core::EMPTY : Core::FULL;
            auto owner = grants_.find(task);
            if (owner == grants_.end() || !owner->second.held[Core::MUTEX] ||
                !owner->second.held[required])
                return ERROR;

            int& cursor = put ? in_ : out_;
            lastRingSlot_ = cursor;
            if (put) Dram::buffer[cursor] = instruction.argument;
            else
                task->lastReadValue = Dram::buffer[cursor];
            cursor = (cursor + 1) % ringCapacity;
            --owner->second.held[required];
            ++owner->second.pending[put ? Core::FULL : Core::EMPTY];
            break;
        }

        case Instruction::JUMP:
        case Instruction::LOOP: {
            if (task->process == nullptr || task->instructionRemainingTicks != 0 ||
                instruction.argument < 0 ||
                static_cast<std::size_t>(instruction.argument) >= task->process->programs.size()) {
                return ERROR;
            }
            auto nextPC = static_cast<std::size_t>(instruction.argument);
            if (instruction.type == Instruction::LOOP) {
                if (instruction.value <= 0) return ERROR;
                auto& completed = task->loopCounts[task->programCounter];
                if (++completed == instruction.value) {
                    completed = 0;
                    nextPC = task->programCounter + 1;
                }
            }
            task->programCounter = nextPC;
            ++task->CPUTime;
            return CONTINUE;
        }

        case Instruction::REQUEST:
        case Instruction::RELEASE: {
            if (!core || !core->resources) return ERROR;
            auto& resources = *core->resources;
            const std::array amount{instruction.argument};
            if (instruction.type == Instruction::REQUEST) {
                const auto result = resources.request(task->pid, amount);
                if (result == ResourceManager::RequestResult::Rejected) return ERROR;
                if (result == ResourceManager::RequestResult::Waiting) {
                    task->wait =
                        resources.hasAvailable(amount) ? PCB::Wait::Unsafe : PCB::Wait::Resource;
                }
            } else {
                const auto granted = resources.release(task->pid, amount);
                if (!granted) return ERROR;
                core->wakeGranted(*granted);
            }
            break;
        }
        case Instruction::SEND:
            if (!core || !core->sendMessage(task->pid, instruction.argument, instruction.value))
                return ERROR;
            break;
        case Instruction::RECV: {
            if (!core) return ERROR;
            const auto message = core->ipc.receive(task->pid);
            if (message.status == IpcManager::Status::WouldBlock) task->wait = PCB::Wait::Message;
            else if (message.value)
                task->lastReadValue = message.value->value;
            else
                return ERROR;
            break;
        }
        case Instruction::P:
        case Instruction::V: {
            const int index = instruction.argument;
            if (index < Core::MUTEX || index > Core::EMPTY ||
                task->instructionRemainingTicks != 0) {
                return ERROR;
            }
            if (instruction.type == Instruction::P) {
                auto& grants = grants_[task];
                Core::wait(task, semaphores()[index]);
                if (task->state != PCB::BLOCK) ++grants.held[index];
            } else {
                consumeGrant(task, index);
                postSemaphore(task, index);
            }
            // P 阻塞后已取得等待资格，唤醒时必须从下一条指令继续。
            ++task->programCounter;
            ++task->CPUTime;
            return task->state == PCB::BLOCK ? BLOCKED : CONTINUE;
        }

        default: return ERROR;
    }
    // REQUEST 和 RECV 的等待结果由内核直接交付，唤醒后不重复执行。
    ++task->CPUTime;
    ++task->programCounter;
    if (task->wait == PCB::Wait::None) return CONTINUE;
    task->state = PCB::BLOCK;
    return BLOCKED;
}
