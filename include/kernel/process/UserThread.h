#ifndef OSDESIGN_USER_THREAD_H
#define OSDESIGN_USER_THREAD_H

#include "kernel/core/CPU.h"
#include "kernel/process/PCB.h"
#include "kernel/program/Instruction.h"

#include <cstddef>
#include <deque>
#include <map>
#include <string>
#include <vector>

/**
 *
 * 内核只看到一个 PCB；线程的 PC、剩余 COMPUTE tick 和程序由本类保存。
 * 不创建宿主 std::thread，线程切换通过 CPU::execute 的保存/恢复完成。
 */
class UserThreadScheduler {
public:
    enum class State { Ready, Running, Finished, Killed };

    struct Thread {
        int tid = 0;
        std::string name;
        State state = State::Ready;
        std::vector<Instruction> program;
        std::size_t pc = 0;
        std::map<std::size_t, int> loopCounts;
        int remainingTicks = 0;
        int cpuTicks = 0;
    };

    explicit UserThreadScheduler(PCB* pcb, int quantum = 2);

    // 成功返回 TID；进程为空、程序为空、指令不允许或线程已满返回 -1。
    int create(const std::string& name, std::vector<Instruction> program);
    // 撤销线程；返回是否找到并撤销。
    bool kill(int tid);
    void yield();

    // 执行一个线程 tick；线程程序遇到非法指令时返回 false。
    bool step(CPU& cpu);

    bool finished() const;
    bool hasThreads() const { return !threads_.empty(); }
    int currentTid() const;
    int threadCount() const { return static_cast<int>(threads_.size()); }
    int readyCount() const { return static_cast<int>(ready_.size()); }
    const std::vector<Thread>& threads() const { return threads_; }

private:
    void switchNext();
    void finishProcessIfDone();
    static bool allowed(const Instruction& instruction);

    PCB* pcb_ = nullptr;
    std::vector<Thread> threads_;
    std::deque<int> ready_;
    int current_ = -1;
    int quantum_ = 2;
    int used_ = 0;
    int nextTid_ = 1;
};

#endif
