#include "scenarios/Demo.h"

#include "kernel/core/CLOCK.h"
#include "kernel/core/CPU.h"
#include "kernel/core/Core.h"
#include "kernel/process/Dispatcher.h"
#include "kernel/process/Process.h"

#include <array>
#include <iostream>
#include <vector>

namespace scenarios {

int runDemo(bool producerConsumer) {
    std::cout << std::unitbuf;
    const std::array programFiles{
        OSDESIGN_EXAMPLES_DIR "/fcfs_cpu.txt",   OSDESIGN_EXAMPLES_DIR "/fcfs_io.txt",
        OSDESIGN_EXAMPLES_DIR "/fcfs_read.txt",  OSDESIGN_EXAMPLES_DIR "/fcfs_yield.txt",
        OSDESIGN_EXAMPLES_DIR "/fcfs_mixed.txt",
    };
    const std::array producerConsumerFiles{OSDESIGN_EXAMPLES_DIR "/consumer.txt",
                                           OSDESIGN_EXAMPLES_DIR "/producer.txt"};

    Core core;
    CPU cpu;
    std::vector<Process> processes(producerConsumer ? 2 : programFiles.size());
    std::vector<int> items;
    for (int round = 0; round < 5; ++round)
        items.insert(items.end(), {11, 22, 33, 44});
    std::vector<int> produced;
    std::vector<int> consumed;
    std::array<int, 2> completedLoops{};
    std::array<int, 3> semaphoreWaits{};
    if (producerConsumer) {
        std::cout << "生产者—消费者：容量=" << CPU::ringCapacity << "，mutex=" << cpu.mutex.value
                  << " full=" << cpu.full.value << " empty=" << cpu.empty.value
                  << "，各完成20次读写\n"
                  << "P/V 参数：0=mutex，1=full，2=empty；持锁 COMPUTE 6，时间片="
                  << core.timeQuantum << '\n';
    }

    for (std::size_t i = 0; i < processes.size(); ++i) {
        Process& process = processes[i];
        const char* name = producerConsumer ? producerConsumerFiles[i] : programFiles[i];
        if (core.loadfile(&process, name) != Core::SUCCESS) {
            std::cerr << "加载失败：" << name << '\n';
            return 1;
        }

        if (core.createProcess(process.pcb) != Core::SUCCESS) {
            std::cerr << "创建失败：没有空白 PCB 或私有内存不足\n";
            return 1;
        }
        PCB* pcb = process.pcb;
        pcb->process = &process;
        pcb->name = name;
        core.setProcessReady(pcb);
        std::cout << "[t=0 PID=" << pcb->pid << "] CREATING → READY file=" << pcb->name
                  << " instructions=" << process.programs.size() << '\n';
    }

    CLOCK::reset();

    std::size_t finished = 0;
    int idleTicks = 0;
    while (finished < processes.size()) {
        Instruction instruction{};
        while (finished < processes.size()) {
            if (cpu.pcb == nullptr) {
                cpu.contextShifter();
                if (cpu.pcb != nullptr) {
                    core.sliceUsed = 0;
                    std::cout << "[t=" << CLOCK::t << " PID=" << cpu.pcb->pid
                              << "] READY → RUNNING\n";
                }
            }
            if (cpu.pcb == nullptr) {
                break;
            }

            PCB* pcb = cpu.pcb;
            instruction = pcb->programCounter == pcb->process->programs.size()
                              ? Instruction{Instruction::Exit, 0}
                              : pcb->process->programs[pcb->programCounter];
            if (instruction.type == Instruction::COMPUTE ||
                instruction.type == Instruction::ACCESS || instruction.type == Instruction::WRITE ||
                instruction.type == Instruction::PUT || instruction.type == Instruction::GET ||
                instruction.type == Instruction::JUMP || instruction.type == Instruction::LOOP ||
                instruction.type == Instruction::P || instruction.type == Instruction::V) {
                break;
            }

            switch (cpu.execute(instruction)) {
                case CPU::IO:
                    std::cout << "[t=" << CLOCK::t << " PID=" << pcb->pid << "] RUNNING → BLOCK "
                              << (instruction.type == Instruction::READ ? "READ" : "IO")
                              << " ticks=" << pcb->ioRemainingTicks << '\n';
                    cpu.pcb = nullptr;
                    break;
                case CPU::YIELDED:
                    core.setProcessReady(pcb);
                    std::cout << "[t=" << CLOCK::t << " PID=" << pcb->pid
                              << "] RUNNING → READY YIELD\n";
                    cpu.pcb = nullptr;
                    break;
                case CPU::END:
                    if (core.releaseProcessMemory(*pcb) != Core::SUCCESS) {
                        std::cerr << "内存回收失败：PID=" << pcb->pid << '\n';
                        return 1;
                    }
                    ++finished;
                    std::cout << "[t=" << CLOCK::t << " PID=" << pcb->pid
                              << "] RUNNING → END exit=" << pcb->exitCode << '\n';
                    cpu.pcb = nullptr;
                    break;
                default:
                    std::cerr << "执行失败：PID=" << pcb->pid << " PC=" << pcb->programCounter
                              << '\n';
                    return 1;
            }
        }
        if (finished == processes.size()) {
            break;
        }

        PCB* pcb = cpu.pcb;
        if (pcb == nullptr) {
            std::cout << "[t=" << CLOCK::t << "] IDLE\n";
            ++idleTicks;
        }

        CLOCK::advanceClock(core);
        if (pcb == nullptr) {
            continue;
        }
        Core::Semaphore* semaphore = nullptr;
        ExecutionContext* waiter = nullptr;
        const std::array semaphoreNames{"mutex", "full", "empty"};
        if (instruction.type == Instruction::P || instruction.type == Instruction::V) {
            const std::array semaphores{&cpu.mutex, &cpu.full, &cpu.empty};
            semaphore = semaphores[instruction.argument];
            if (instruction.type == Instruction::V && !semaphore->PCBlist.empty()) {
                waiter = semaphore->PCBlist.front();
            }
        }
        const CPU::State result = cpu.execute(instruction);
        if (result != CPU::CONTINUE && result != CPU::BLOCKED) {
            std::cerr << "执行失败：PID=" << pcb->pid << " PC=" << pcb->programCounter << '\n';
            return 1;
        }

        std::cout << "[t=" << CLOCK::t << " PID=" << pcb->pid << "] ";
        if (instruction.type == Instruction::PUT || instruction.type == Instruction::GET) {
            const bool put = instruction.type == Instruction::PUT;
            auto& values = put ? produced : consumed;
            if (cpu.lastRingSlot() != static_cast<int>(values.size() % CPU::ringCapacity)) {
                std::cerr << "循环缓冲区槽位顺序错误\n";
                return 1;
            }
            const int value = put ? instruction.argument : pcb->lastReadValue;
            values.push_back(value);
            std::cout << (put ? "PUT" : "GET") << " index=" << cpu.lastRingSlot()
                      << " value=" << value;
        } else if (instruction.type == Instruction::ACCESS) {
            std::cout << "ACCESS index=" << instruction.argument << " value=" << pcb->lastReadValue;
        } else if (instruction.type == Instruction::WRITE) {
            std::cout << "WRITE index=" << instruction.argument << " value=" << instruction.value;
        } else if (instruction.type == Instruction::JUMP) {
            std::cout << "JUMP target=" << instruction.argument;
        } else if (instruction.type == Instruction::LOOP) {
            std::cout << "LOOP target=" << instruction.argument;
            if (producerConsumer) {
                const int loops = ++completedLoops[pcb == processes[0].pcb ? 0 : 1];
                std::cout << " loops=" << loops << "/" << instruction.value;
            }
        } else if (semaphore != nullptr) {
            std::cout << (instruction.type == Instruction::P ? "P " : "V ")
                      << semaphoreNames[instruction.argument] << " value=" << semaphore->value;
        } else {
            std::cout << "COMPUTE remaining=" << pcb->instructionRemainingTicks;
        }
        std::cout << " PC=" << pcb->programCounter << '\n';
        if (waiter != nullptr && waiter->state == PCB::READY) {
            std::cout << "[t=" << CLOCK::t << " PID=" << waiter->pid
                      << "] BLOCK → READY semaphore=" << semaphoreNames[instruction.argument]
                      << '\n';
        }
        if (result == CPU::BLOCKED) {
            ++semaphoreWaits[instruction.argument];
            std::cout << "[t=" << CLOCK::t << " PID=" << pcb->pid
                      << "] RUNNING → BLOCK semaphore=" << semaphoreNames[instruction.argument]
                      << '\n';
            cpu.pcb = nullptr;
        } else {
            core.RR(&cpu);
        }
    }

    int cpuTicks = 0;
    for (const Process& process : processes) {
        const PCB& pcb = *process.pcb;
        cpuTicks += pcb.CPUTime;
        std::cout << "PROCESS PID=" << pcb.pid << " state=END CPU=" << pcb.CPUTime
                  << " exit=" << pcb.exitCode << '\n';
    }
    std::cout << "SUMMARY finished=" << finished << " CPU=" << cpuTicks << " elapsed=" << CLOCK::t
              << " idle=" << idleTicks << " ready=" << Dispatcher::processes.size()
              << " blocked=" << Core::blockedProcesses.size() << '\n';
    const auto partitions = core.dram.memoryPartitions();
    if (partitions.size() != 1 || partitions.front().pid != 0 ||
        partitions.front().units != Dram::privateMemoryUnits) {
        std::cerr << "私有内存未完全回收\n";
        return 1;
    }
    std::cout << "MEMORY privateFree=" << partitions.front().units
              << " partitions=" << partitions.size() << '\n';
    if (producerConsumer) {
        if (produced != items || consumed != items || cpu.mutex.value != 1 ||
            cpu.empty.value != CPU::ringCapacity || cpu.full.value != 0 ||
            !cpu.mutex.PCBlist.empty() || !cpu.empty.PCBlist.empty() || !cpu.full.PCBlist.empty() ||
            !Dispatcher::processes.empty() || !Core::blockedProcesses.empty() ||
            completedLoops != std::array{20, 5} || semaphoreWaits[Core::MUTEX] == 0 ||
            semaphoreWaits[Core::FULL] == 0) {
            std::cerr << "生产者—消费者测试失败：数据、循环、竞争或信号量最终状态错误\n";
            return 1;
        }
        std::cout << "PRODUCER_CONSUMER PASS produced=" << produced.size()
                  << " consumed=" << consumed.size() << " mutex=1 full=0 empty=" << cpu.empty.value
                  << " loops=" << completedLoops[0] + completedLoops[1]
                  << " mutex_waits=" << semaphoreWaits[Core::MUTEX]
                  << " full_waits=" << semaphoreWaits[Core::FULL]
                  << " empty_waits=" << semaphoreWaits[Core::EMPTY] << '\n';
    }
    return 0;
}

} // namespace scenarios
