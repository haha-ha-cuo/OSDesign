#include "kernel/core/CLOCK.h"
#include "kernel/core/Core.h"
#include "kernel/fs/FileSystem.h"

#include <cstdlib>
#include <iostream>
#include <thread>

int CLOCK::t = 0;
std::chrono::steady_clock::time_point CLOCK::nextTick{};

void CLOCK::reset() {
    t = 0;
    nextTick = std::chrono::steady_clock::now();
    const int filesystemResult = runFileSystemFromEnvironment();
    if (filesystemResult >= 0) {
        std::exit(filesystemResult);
    }
}

void CLOCK::advanceClock(Core& core) {
    nextTick += tickInterval;
    std::this_thread::sleep_until(nextTick);
    tick(1);
    if (!Core::blockedProcesses.empty()) {
        PCB* blocked = Core::blockedProcesses.front();
        core.processBlocked();
        std::cout << "[t=" << t << " PID=" << blocked->pid
                  << "] IO_SERVICE remaining=" << blocked->ioRemainingTicks << '\n';
        if (blocked->state == PCB::READY) {
            std::cout << "[t=" << t << " PID=" << blocked->pid << "] BLOCK → READY\n";
        }
    }
}
