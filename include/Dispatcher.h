#ifndef OSDESIGN_DISPATCHER_H
#define OSDESIGN_DISPATCHER_H

#include "Process.h"
#include <queue>

class Dispatcher {
public:
    static std::queue<Process> processes;
    // 按入队顺序取出进程；队列为空时返回 pcb 为 nullptr 的 Process。
    static Process nextProcess();
    // 仅加入绑定有效 PCB 的 READY 进程；PCB 由调用方持有，同一进程不得重复入队。
    static void addProcess(Process process);
};

#endif //OSDESIGN_DISPATCHER_H
