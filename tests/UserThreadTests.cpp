#include "kernel/process/UserThread.h"

#include "kernel/process/Process.h"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

struct Fixture {
    PCB pcb{};
    Process process{};
    CPU cpu{};

    Fixture() {
        process.pcb = &pcb;
        pcb.process = &process;
        pcb.state = PCB::RUNNING;
        cpu.pcb = &pcb;
    }
};

void testRoundRobin() {
    Fixture fixture;
    UserThreadScheduler scheduler(&fixture.pcb, 2);
    for (int index = 0; index < 3; ++index) {
        expect(scheduler.create("t" + std::to_string(index + 1),
                                {Instruction{Instruction::COMPUTE, 5}}) > 0,
               "create thread");
    }
    int ticks = 0;
    while (!scheduler.finished() && ticks < 30) {
        expect(scheduler.step(fixture.cpu), "step thread");
        ++ticks;
    }
    expect(scheduler.finished(), "threads finished");
    expect(ticks == 15, "round robin tick count");
    expect(fixture.pcb.state == PCB::END, "process ends with all threads");
    for (const auto& thread : scheduler.threads()) {
        expect(thread.state == UserThreadScheduler::State::Finished, "thread finished");
        expect(thread.cpuTicks == 5, "thread cpu ticks");
    }
}

void testYieldAndKillNonCurrent() {
    Fixture fixture;
    UserThreadScheduler scheduler(&fixture.pcb, 2);
    expect(scheduler.create("a",
                            {Instruction{Instruction::COMPUTE, 2}, Instruction{Instruction::Yield},
                             Instruction{Instruction::COMPUTE, 1}}) > 0,
           "create yielding a");
    expect(scheduler.create("b", {Instruction{Instruction::COMPUTE, 4}}) > 0, "create b");
    int guard = 0;
    while (!scheduler.finished() && guard++ < 20) {
        expect(scheduler.step(fixture.cpu), "step yield");
    }
    expect(scheduler.finished(), "yield finished");
    expect(fixture.pcb.state == PCB::END, "yield process ends");
}

void testCreateLimit() {
    Fixture fixture;
    UserThreadScheduler scheduler(&fixture.pcb, 2);
    for (int index = 0; index < 8; ++index) {
        expect(scheduler.create("t", {Instruction{Instruction::COMPUTE, 1}}) > 0,
               "create up to limit");
    }
    expect(scheduler.create("overflow", {Instruction{Instruction::COMPUTE, 1}}) == -1,
           "thread limit");
}

void testKillNonCurrent() {
    Fixture fixture;
    UserThreadScheduler scheduler(&fixture.pcb, 2);
    const int first = scheduler.create("a", {Instruction{Instruction::COMPUTE, 4}});
    const int second = scheduler.create("b", {Instruction{Instruction::COMPUTE, 4}});
    expect(first > 0 && second > 0, "create two");
    expect(scheduler.step(fixture.cpu), "step first");
    expect(scheduler.kill(second), "kill non-current");
    expect(scheduler.threads()[1].state == UserThreadScheduler::State::Killed,
           "non-current killed");
    expect(scheduler.kill(999) == false, "kill unknown");
    int guard = 0;
    while (!scheduler.finished() && guard++ < 10) {
        expect(scheduler.step(fixture.cpu), "step surviving");
    }
    expect(fixture.pcb.state == PCB::END, "process ends after surviving thread");
}

void testPreemptionSavesRemaining() {
    Fixture fixture;
    UserThreadScheduler scheduler(&fixture.pcb, 2);
    expect(scheduler.create("a", {Instruction{Instruction::COMPUTE, 3}}) > 0, "create a");
    expect(scheduler.create("b", {Instruction{Instruction::COMPUTE, 3}}) > 0, "create b");
    expect(scheduler.step(fixture.cpu), "step a1");
    expect(scheduler.step(fixture.cpu), "step a2");
    expect(scheduler.threads()[0].remainingTicks == 1, "a remaining saved");
    expect(scheduler.threads()[0].state == UserThreadScheduler::State::Ready, "a ready");
    expect(scheduler.threads()[1].state == UserThreadScheduler::State::Running, "b running");
}

void testKillCurrent() {
    Fixture fixture;
    UserThreadScheduler scheduler(&fixture.pcb, 2);
    const int first = scheduler.create("a", {Instruction{Instruction::COMPUTE, 5}});
    expect(first > 0, "create a");
    expect(scheduler.create("b", {Instruction{Instruction::COMPUTE, 1}}) > 0, "create b");
    expect(scheduler.step(fixture.cpu), "step a");
    scheduler.kill(first);
    expect(scheduler.threads()[0].state == UserThreadScheduler::State::Killed, "a killed");
    int guard = 0;
    while (!scheduler.finished() && guard++ < 10) {
        expect(scheduler.step(fixture.cpu), "step after kill");
    }
    expect(scheduler.finished(), "kill leaves runnable thread");
}

void testThreadLoopCounts() {
    Fixture fixture;
    UserThreadScheduler scheduler(&fixture.pcb, 1);
    for (int rounds : {2, 3}) {
        expect(scheduler.create("loop",
                                {{Instruction::COMPUTE, 1}, {Instruction::LOOP, 0, rounds}}) > 0,
               "线程应支持 LOOP");
    }
    for (int tick = 0; tick < 10; ++tick)
        expect(scheduler.step(fixture.cpu), "线程循环执行失败");
    expect(scheduler.finished() && scheduler.threads()[0].cpuTicks == 4 &&
               scheduler.threads()[1].cpuTicks == 6,
           "线程切换后应各自保留循环进度");
}

void testRejectUnsupported() {
    Fixture fixture;
    UserThreadScheduler scheduler(&fixture.pcb, 2);
    expect(scheduler.create("io", {Instruction{Instruction::IO, 1}}) == -1, "reject IO");
    expect(scheduler.create("empty", {}) == -1, "reject empty");
    expect(scheduler.threads().empty(), "thread table unchanged");
}

} // namespace

int main() {
    try {
        testRoundRobin();
        testThreadLoopCounts();
        testPreemptionSavesRemaining();
        testKillCurrent();
        testRejectUnsupported();
        testYieldAndKillNonCurrent();
        testCreateLimit();
        testKillNonCurrent();
        std::cout << "UserThreadTests PASS\n";
    } catch (const std::exception& error) {
        std::cerr << "UserThreadTests FAIL: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
