#include "kernel/process/Dispatcher.h"

std::queue<Process> Dispatcher::processes;

Process Dispatcher::nextProcess() {
    if (processes.empty()) {
        return Process{};
    }
    Process process = processes.front();
    processes.pop();
    return process;
}

void Dispatcher::addProcess(Process process) {
    processes.push(process);
}
