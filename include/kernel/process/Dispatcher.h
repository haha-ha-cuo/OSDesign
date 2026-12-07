#ifndef OSDESIGN_DISPATCHER_H
#define OSDESIGN_DISPATCHER_H

#include "kernel/process/Process.h"
#include <queue>

class Dispatcher {
public:
    static std::queue<Process> processes;
    static Process nextProcess();
    static void addProcess(Process process);
};

#endif
