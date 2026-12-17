#ifndef OSDESIGN_PCB_H
#define OSDESIGN_PCB_H

#include "kernel/process/FCB.h"
#include <cstddef>
#include <deque>
#include <list>
#include <map>
#include <string>
#include <vector>

class Process;

// 命令行的单执行流进程和 UI 中的用户线程共用同一套指令执行现场。
struct ExecutionContext {
    enum State { READY, RUNNING, BLOCK, CREATING, END, BLANK, READY_SUSPENDED, BLOCK_SUSPENDED };
    enum class Wait { None, Resource, Unsafe, Message };
    State state = BLANK;
    Wait wait = Wait::None;
    int pid = 0;
    int CPUTime = 0;
    std::size_t programCounter = 0;
    std::map<std::size_t, int> loopCounts;
    int instructionRemainingTicks = 0;
    int ioRemainingTicks = 0;
    int exitCode = 0;
    int lastReadValue = 0;
    Process* process = nullptr;
    bool IOtag = false;
};

struct TCB : ExecutionContext {
    int tid = 0;
    int kst = 0; // 进程内编号，0 表示未映射
    int joinTarget = 0;
    int used = 0;
    bool queued = false; // 在进程内等待映射
    bool killed = false;
};

struct KernelThread {
    int id;
    TCB* user = nullptr;
    int cpu = 0; // 逻辑 CPU 从 1 编号，0 表示未占用
    int slice = 0;
};

class PCB : public ExecutionContext {
public:
    std::string name;
    int ppid = 0;
    int priority = 0;
    int waitCPUTime = 0;
    int remainingTime = 0;
    std::string incident;
    std::vector<PCB*> childrens;
    FCB* fcb = nullptr;
    PCB* next = nullptr;
    // 等待队列引用 TCB，进程被移除前保留已退出线程的统计。
    std::map<int, TCB> threads;
    std::deque<TCB*> readyThreads;
    std::list<KernelThread> workers;
    int nextTid = 1;
    int nextKst = 1;
};

#endif
