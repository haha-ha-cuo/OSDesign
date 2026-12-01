#include "CLOCK.h"
#include "CPU.h"
#include "Core.h"
#include "Dispatcher.h"
#include "Process.h"

#include <array>
#include <iostream>
#include <vector>

int main() {
    std::cout << std::unitbuf;
    const std::array programFiles{
        OSDESIGN_EXAMPLES_DIR "/fcfs_cpu.txt",   OSDESIGN_EXAMPLES_DIR "/fcfs_io.txt",
        OSDESIGN_EXAMPLES_DIR "/fcfs_read.txt",  OSDESIGN_EXAMPLES_DIR "/fcfs_yield.txt",
        OSDESIGN_EXAMPLES_DIR "/fcfs_mixed.txt",
    };

    Core core;
    CPU cpu;
    std::vector<Process> processes(programFiles.size());

    for (std::size_t i = 0; i < programFiles.size(); ++i) {
        Process& process = processes[i];
        if (core.createProcess(process.pcb) != Core::SUCCESS) {
            std::cerr << "创建失败：没有空白 PCB\n";
            return 1;
        }
        PCB* pcb = process.pcb;
        pcb->process = &process;
        pcb->name = programFiles[i];
        if (core.loadfile(&process, programFiles[i]) != Core::SUCCESS) {
            std::cerr << "加载失败：" << programFiles[i] << '\n';
            return 1;
        }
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
                instruction.type == Instruction::ACCESS || instruction.type == Instruction::WRITE) {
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
        if (cpu.execute(instruction) != CPU::CONTINUE) {
            std::cerr << "执行失败：PID=" << pcb->pid << " PC=" << pcb->programCounter << '\n';
            return 1;
        }

        std::cout << "[t=" << CLOCK::t << " PID=" << pcb->pid << "] ";
        if (instruction.type == Instruction::ACCESS) {
            std::cout << "ACCESS index=" << instruction.argument << " value=" << pcb->lastReadValue;
        } else if (instruction.type == Instruction::WRITE) {
            std::cout << "WRITE index=" << instruction.argument << " value=" << instruction.value;
        } else {
            std::cout << "COMPUTE remaining=" << pcb->instructionRemainingTicks;
        }
        std::cout << " PC=" << pcb->programCounter << '\n';
        core.RR(&cpu);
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
    return 0;
}
