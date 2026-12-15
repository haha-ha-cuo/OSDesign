#include "kernel/core/CPU.h"
#include "kernel/core/Core.h"
#include "kernel/memory/Dram.h"
#include "kernel/process/Dispatcher.h"

#include <iostream>
#include <stdexcept>

void testDispatcherSwitching() {
    CPU cpu;
    Dispatcher dispatcher;
    cpu.contextShifter();
    if (cpu.pcb != nullptr || cpu.execute({Instruction::COMPUTE, 1}) != CPU::ERROR) {
        throw std::runtime_error("空调度队列应使 CPU 保持空闲");
    }

    PCB first;
    PCB second;
    Process firstProcess;
    Process secondProcess;
    firstProcess.pcb = &first;
    secondProcess.pcb = &second;
    first.state = PCB::READY;
    second.state = PCB::READY;
    dispatcher.addProcess(firstProcess);
    dispatcher.addProcess(secondProcess);

    cpu.contextShifter();
    if (cpu.pcb != &first || first.state != PCB::RUNNING ||
        cpu.execute({Instruction::COMPUTE, 3}) != CPU::CONTINUE) {
        throw std::runtime_error("未从调度器取出首个进程执行");
    }
    cpu.contextShifter();
    if (cpu.pcb != &second || second.state != PCB::RUNNING || first.state != PCB::READY) {
        throw std::runtime_error("切换未遵循调度器顺序或未保存原进程状态");
    }

    dispatcher.addProcess(firstProcess);
    cpu.execute({Instruction::IO, 2});
    cpu.contextShifter();
    if (cpu.pcb != &first || first.state != PCB::RUNNING || second.state != PCB::BLOCK ||
        first.instructionRemainingTicks != 2 || first.CPUTime != 1 ||
        cpu.execute({Instruction::COMPUTE, 3}) != CPU::CONTINUE ||
        first.instructionRemainingTicks != 1) {
        throw std::runtime_error("调度后丢失计算进度或错误唤醒阻塞进程");
    }
    cpu.execute({Instruction::COMPUTE, 3});
    cpu.execute({Instruction::Exit, 0});
    cpu.contextShifter();
    if (cpu.pcb != nullptr || first.state != PCB::END) {
        throw std::runtime_error("进程结束后空队列应使 CPU 空闲并保留结束状态");
    }
    Core::blockedProcesses = {};
}

void testSharedBufferInstructions() {
    CPU cpu;
    PCB writer;
    PCB reader;
    writer.state = PCB::RUNNING;
    reader.state = PCB::RUNNING;

    cpu.pcb = &writer;
    if (cpu.execute({Instruction::WRITE, 0, 42}) != CPU::CONTINUE || Dram::buffer[0] != 42 ||
        writer.programCounter != 1 || writer.CPUTime != 1 || writer.state != PCB::RUNNING) {
        throw std::runtime_error("WRITE 未写入缓冲区或执行计数错误");
    }
    cpu.pcb = &reader;
    if (cpu.execute({Instruction::ACCESS, 0}) != CPU::CONTINUE || reader.lastReadValue != 42 ||
        Dram::buffer[0] != 42 || reader.programCounter != 1 || reader.CPUTime != 1 ||
        reader.state != PCB::RUNNING) {
        throw std::runtime_error("ACCESS 未读取另一进程写入的数据或修改了缓冲区");
    }

    cpu.pcb = &writer;
    if (cpu.execute({Instruction::WRITE, 9999, -7}) != CPU::CONTINUE ||
        cpu.execute({Instruction::ACCESS, 9999}) != CPU::CONTINUE || writer.lastReadValue != -7 ||
        reader.lastReadValue != 42 || writer.programCounter != 3 || writer.CPUTime != 3) {
        throw std::runtime_error("末项读写失败或进程之间覆盖了读取结果");
    }
    cpu.pcb = &reader;
    if (cpu.execute({Instruction::WRITE, 0, 0}) != CPU::CONTINUE ||
        cpu.execute({Instruction::ACCESS, 0}) != CPU::CONTINUE || Dram::buffer[0] != 0 ||
        reader.lastReadValue != 0 || writer.lastReadValue != -7 || reader.programCounter != 3 ||
        reader.CPUTime != 3) {
        throw std::runtime_error("零值写入或读取上下文保存失败");
    }
    for (int index : {-1, Dram::sharedBufferSize}) {
        if (cpu.execute({Instruction::WRITE, index, 42}) != CPU::ERROR ||
            cpu.execute({Instruction::ACCESS, index}) != CPU::ERROR || reader.programCounter != 3 ||
            reader.CPUTime != 3 || reader.lastReadValue != 0) {
            throw std::runtime_error("越界共享访问不得改变进程上下文");
        }
    }
    Dram::buffer[9999] = 0;
}

void testJumpInstructions() {
    CPU cpu;
    PCB pcb;
    Process process;
    pcb.state = PCB::RUNNING;
    pcb.process = &process;
    process.pcb = &pcb;
    process.programs = {{Instruction::JUMP, 2}, {Instruction::Exit, 7}, {Instruction::JUMP, 0}};
    cpu.pcb = &pcb;

    if (cpu.execute(process.programs[pcb.programCounter]) != CPU::CONTINUE ||
        pcb.programCounter != 2 || pcb.CPUTime != 1 ||
        cpu.execute(process.programs[pcb.programCounter]) != CPU::CONTINUE ||
        pcb.programCounter != 0 || pcb.CPUTime != 2 || pcb.state != PCB::RUNNING) {
        throw std::runtime_error("JUMP 未正确向前或向后跳转，或未消耗一个 tick");
    }
    for (int target : {-1, 3, 100}) {
        if (cpu.execute({Instruction::JUMP, target}) != CPU::ERROR || pcb.programCounter != 0 ||
            pcb.CPUTime != 2 || pcb.state != PCB::RUNNING) {
            throw std::runtime_error("越界 JUMP 未被拒绝或改变了执行状态");
        }
    }
    pcb.instructionRemainingTicks = 1;
    if (cpu.execute({Instruction::JUMP, 0}) != CPU::ERROR || pcb.CPUTime != 2 ||
        pcb.programCounter != 0 || pcb.instructionRemainingTicks != 1) {
        throw std::runtime_error("JUMP 不应打断尚未完成的计算指令");
    }
    pcb.instructionRemainingTicks = 0;
    pcb.process = nullptr;
    if (cpu.execute({Instruction::JUMP, 0}) != CPU::ERROR || pcb.CPUTime != 2 ||
        pcb.programCounter != 0) {
        throw std::runtime_error("JUMP 应拒绝缺少程序的进程");
    }
    pcb.process = &process;
    process.programs.clear();
    if (cpu.execute({Instruction::JUMP, 0}) != CPU::ERROR || pcb.CPUTime != 2 ||
        pcb.programCounter != 0) {
        throw std::runtime_error("JUMP 应拒绝空程序中的目标");
    }

    Core core;
    PCB other;
    Process otherProcess;
    other.state = PCB::READY;
    other.process = &otherProcess;
    otherProcess.pcb = &other;
    process.programs = {{Instruction::JUMP, 0}};
    Dispatcher::addProcess(otherProcess);
    for (int tick = 0; tick < core.timeQuantum; ++tick) {
        if (cpu.execute(process.programs[pcb.programCounter]) != CPU::CONTINUE) {
            throw std::runtime_error("JUMP 自循环执行失败");
        }
        core.RR(&cpu);
    }
    if (cpu.pcb != nullptr || pcb.state != PCB::READY || pcb.programCounter != 0 ||
        pcb.CPUTime != 2 + core.timeQuantum) {
        throw std::runtime_error("JUMP 自循环未在时间片耗尽时被抢占");
    }
    cpu.contextShifter();
    if (cpu.pcb != &other) {
        throw std::runtime_error("JUMP 自循环阻止了其他进程获得 CPU");
    }
    cpu.contextShifter();
    if (cpu.pcb != &pcb || pcb.programCounter != 0 || !Dispatcher::processes.empty()) {
        throw std::runtime_error("抢占后未保留 JUMP 的目标位置");
    }
}

void testLoopInstructions() {
    CPU cpu;
    PCB pcb;
    Process process;
    pcb.state = PCB::RUNNING;
    pcb.process = &process;
    cpu.pcb = &pcb;
    process.programs = {{Instruction::COMPUTE, 1},
                        {Instruction::LOOP, 0, 2},
                        {Instruction::LOOP, 0, 3},
                        {Instruction::LOOP, 0, 1},
                        {Instruction::Exit, 0}};

    for (const auto instruction :
         {Instruction{Instruction::LOOP, -1, 2}, Instruction{Instruction::LOOP, 5, 2},
          Instruction{Instruction::LOOP, 0, 0}}) {
        if (cpu.execute(instruction) != CPU::ERROR || pcb.programCounter != 0 || pcb.CPUTime != 0 ||
            !pcb.loopCounts.empty()) {
            throw std::runtime_error("非法 LOOP 改变了执行状态");
        }
    }

    for (std::size_t expected : {1, 0, 1, 2, 0, 1, 0, 1, 2, 0, 1, 0, 1, 2, 3, 4}) {
        if (cpu.execute(process.programs.at(pcb.programCounter)) != CPU::CONTINUE ||
            pcb.programCounter != expected) {
            throw std::runtime_error("LOOP 嵌套计数或最后一轮的顺序执行错误");
        }
    }
    if (pcb.CPUTime != 16 || cpu.execute(process.programs.at(pcb.programCounter)) != CPU::END) {
        throw std::runtime_error("LOOP 应每次消耗一个 tick，并在循环后执行 EXIT");
    }
}

int main() {
    try {
        testDispatcherSwitching();
        testSharedBufferInstructions();
        testJumpInstructions();
        testLoopInstructions();
        CPU cpu;
        if (cpu.execute({Instruction::COMPUTE, 1}) != CPU::ERROR) {
            throw std::runtime_error("空闲 CPU 不应执行指令");
        }

        PCB first;
        PCB second;
        cpu.pcb = &first;
        if (cpu.execute({Instruction::COMPUTE, 1}) != CPU::ERROR || first.CPUTime != 0) {
            throw std::runtime_error("非运行状态不应执行指令");
        }
        first.state = PCB::RUNNING;
        if (cpu.execute({Instruction::COMPUTE, 3}) != CPU::CONTINUE ||
            first.instructionRemainingTicks != 2 || first.CPUTime != 1 ||
            first.programCounter != 0) {
            throw std::runtime_error("计算指令未按一个 tick 执行");
        }

        first.state = PCB::READY;
        second.state = PCB::RUNNING;
        cpu.pcb = &second;
        if (cpu.execute({Instruction::COMPUTE, 1}) != CPU::CONTINUE || second.programCounter != 1 ||
            second.CPUTime != 1) {
            throw std::runtime_error("第二个进程未独立执行");
        }
        cpu.pcb = &first;
        first.state = PCB::RUNNING;
        cpu.execute({Instruction::COMPUTE, 3});
        if (first.instructionRemainingTicks != 1 || first.programCounter != 0) {
            throw std::runtime_error("恢复进程后丢失计算进度");
        }
        cpu.execute({Instruction::COMPUTE, 3});
        if (first.instructionRemainingTicks != 0 || first.programCounter != 1 ||
            first.CPUTime != 3) {
            throw std::runtime_error("计算指令完成后未正确推进");
        }

        if (cpu.execute({Instruction::IO, 4}) != CPU::IO || first.state != PCB::BLOCK ||
            first.ioRemainingTicks != 4 || first.programCounter != 2 || first.CPUTime != 3 ||
            !first.IOtag || Core::blockedProcesses.size() != 1 ||
            Core::blockedProcesses.front() != &first) {
            throw std::runtime_error("I/O 请求未正确阻塞或错误消耗 CPU 时间");
        }
        if (cpu.execute({Instruction::IO, 4}) != CPU::ERROR || first.programCounter != 2 ||
            Core::blockedProcesses.size() != 1) {
            throw std::runtime_error("阻塞期间重复提交请求");
        }

        Core::blockedProcesses.pop();
        first.IOtag = false;
        first.ioRemainingTicks = 0;
        first.state = PCB::RUNNING;
        if (cpu.execute({Instruction::Yield, 0}) != CPU::YIELDED || first.state != PCB::READY ||
            first.programCounter != 3) {
            throw std::runtime_error("YIELD 未主动让出 CPU");
        }
        first.state = PCB::RUNNING;
        if (cpu.execute({Instruction::READ, 2}) != CPU::IO || first.state != PCB::BLOCK ||
            first.ioRemainingTicks != 2 || first.programCounter != 4) {
            throw std::runtime_error("READ 未生成异步请求");
        }
        first.ioRemainingTicks = 0;
        Core::blockedProcesses.pop();
        first.IOtag = false;
        first.state = PCB::RUNNING;
        if (cpu.execute({Instruction::Exit, -1}) != CPU::END || first.state != PCB::END ||
            first.exitCode != -1 || first.programCounter != 5 || first.CPUTime != 3) {
            throw std::runtime_error("退出状态或退出码错误");
        }
        if (cpu.execute({Instruction::COMPUTE, 1}) != CPU::ERROR) {
            throw std::runtime_error("已结束的进程不应继续执行");
        }

        PCB invalid;
        invalid.state = PCB::RUNNING;
        cpu.pcb = &invalid;
        for (const Instruction instruction :
             {Instruction{Instruction::COMPUTE, 0}, Instruction{Instruction::IO, -1},
              Instruction{Instruction::READ, 0}, Instruction{Instruction::Yield, 1}}) {
            if (cpu.execute(instruction) != CPU::ERROR || invalid.programCounter != 0 ||
                invalid.CPUTime != 0 || invalid.state != PCB::RUNNING) {
                throw std::runtime_error("非法参数改变了执行状态");
            }
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
