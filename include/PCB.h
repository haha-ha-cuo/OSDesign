#ifndef OSDESIGN_PCB_H
#define OSDESIGN_PCB_H

#include "FCB.h"
#include <cstddef>
#include <fstream>
#include <string>
#include <vector>

class Process;

class PCB {
public:
    enum State { READY, RUNNING, BLOCK, CREATING, END, BLANK };
    State state = BLANK;
    int pid;
    std::string name;
    int ppid; //父进程进程号
    int priority;
    int waitCPUTime;
    int CPUTime = 0;
    int remainingTime;
    std::size_t programCounter = 0; // 当前指令下标
    int instructionRemainingTicks = 0; // 当前 COMPUTE 指令剩余时钟数
    int ioRemainingTicks = 0; // IO/READ 请求的剩余服务时钟数，由设备模块推进
    int exitCode = 0;
    int lastReadValue = 0; // 最近一次 ACCESS 读取的值，随进程保留
    std::string incident;
    std::vector<PCB*> childrens;
    FCB* fcb = nullptr;
    PCB* next = nullptr;
    Process* process = nullptr;
    bool IOtag = false;
};

#endif //OSDESIGN_PCB_H
