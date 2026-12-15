#ifndef OSDESIGN_PCB_H
#define OSDESIGN_PCB_H

#include "kernel/process/FCB.h"
#include <cstddef>
#include <fstream>
#include <map>
#include <string>
#include <vector>

class Process;

class PCB {
public:
    enum State { READY, RUNNING, BLOCK, CREATING, END, BLANK, READY_SUSPENDED, BLOCK_SUSPENDED };
    State state = BLANK;
    // 区分等待内核交付的资源或消息，避免把其他原因阻塞的进程唤醒。
    enum class Wait { None, Resource, Unsafe, Message };
    Wait wait = Wait::None;
    int pid;
    std::string name;
    int ppid;
    int priority;
    int waitCPUTime;
    int CPUTime = 0;
    int remainingTime;
    std::size_t programCounter = 0;
    std::map<std::size_t, int> loopCounts; // 按 LOOP 指令地址记录已完成轮数
    int instructionRemainingTicks = 0;
    int ioRemainingTicks = 0;
    int exitCode = 0;
    int lastReadValue = 0;
    std::string incident;
    std::vector<PCB*> childrens;
    FCB* fcb = nullptr;
    PCB* next = nullptr;
    Process* process = nullptr;
    bool IOtag = false;
};

#endif
