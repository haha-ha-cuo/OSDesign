#include "kernel/process/UserThread.h"

#include <algorithm>
#include <utility>

UserThreadScheduler::UserThreadScheduler(PCB* pcb, int quantum)
    : pcb_(pcb), quantum_(quantum > 0 ? quantum : 1) {}

bool UserThreadScheduler::allowed(const Instruction& instruction) {
    switch (instruction.type) {
        case Instruction::COMPUTE:
        case Instruction::JUMP:
        case Instruction::LOOP:
        case Instruction::ACCESS:
        case Instruction::WRITE:
        case Instruction::Yield:
        case Instruction::Exit: return true;
        default: return false;
    }
}

int UserThreadScheduler::create(const std::string& name, std::vector<Instruction> program) {
    if (pcb_ == nullptr || pcb_->process == nullptr || pcb_->state == PCB::END || program.empty() ||
        threads_.size() >= 8) {
        return -1;
    }
    for (const Instruction& instruction : program) {
        if (!allowed(instruction)) {
            return -1;
        }
    }
    Thread thread;
    thread.tid = nextTid_++;
    thread.name = name;
    thread.program = std::move(program);
    threads_.push_back(std::move(thread));
    ready_.push_back(static_cast<int>(threads_.size()) - 1);
    return threads_.back().tid;
}

void UserThreadScheduler::switchNext() {
    if (current_ >= 0) {
        Thread& current = threads_[current_];
        if (current.state == State::Running) {
            current.state = State::Ready;
            ready_.push_back(current_);
        }
        current_ = -1;
    }
    if (ready_.empty()) {
        return;
    }
    current_ = ready_.front();
    ready_.pop_front();
    threads_[current_].state = State::Running;
    used_ = 0;
}

bool UserThreadScheduler::kill(int tid) {
    for (std::size_t index = 0; index < threads_.size(); ++index) {
        Thread& thread = threads_[index];
        if (thread.tid != tid || thread.state == State::Finished || thread.state == State::Killed) {
            continue;
        }
        thread.state = State::Killed;
        ready_.erase(std::remove(ready_.begin(), ready_.end(), static_cast<int>(index)),
                     ready_.end());
        if (current_ == static_cast<int>(index)) {
            switchNext();
        }
        finishProcessIfDone();
        return true;
    }
    return false;
}

void UserThreadScheduler::yield() {
    if (current_ >= 0) {
        switchNext();
    }
}

void UserThreadScheduler::finishProcessIfDone() {
    if (pcb_ != nullptr && finished()) {
        pcb_->state = PCB::END;
        pcb_->exitCode = 0;
    }
}

bool UserThreadScheduler::step(CPU& cpu) {
    if (current_ < 0) {
        switchNext();
        if (current_ < 0) {
            finishProcessIfDone();
            return true;
        }
    }

    Thread& thread = threads_[current_];
    if (thread.pc >= thread.program.size()) {
        thread.state = State::Finished;
        switchNext();
        finishProcessIfDone();
        return true;
    }

    const Instruction instruction = thread.program[thread.pc];
    if (instruction.type == Instruction::Yield) {
        ++thread.pc;
        switchNext();
        finishProcessIfDone();
        return true;
    }
    if (instruction.type == Instruction::Exit) {
        thread.state = State::Finished;
        switchNext();
        finishProcessIfDone();
        return true;
    }
    if (!allowed(instruction)) {
        thread.state = State::Killed;
        switchNext();
        finishProcessIfDone();
        return false;
    }

    // 跳转目标和循环进度都属于当前线程，执行期间切换到该线程的程序和计数器。
    std::swap(pcb_->process->programs, thread.program);
    pcb_->loopCounts.swap(thread.loopCounts);
    pcb_->programCounter = thread.pc;
    pcb_->instructionRemainingTicks = thread.remainingTicks;
    pcb_->state = PCB::RUNNING;
    cpu.pcb = pcb_;
    const CPU::State result = cpu.execute(instruction);
    thread.pc = pcb_->programCounter;
    thread.remainingTicks = pcb_->instructionRemainingTicks;
    ++thread.cpuTicks;
    pcb_->loopCounts.swap(thread.loopCounts);
    std::swap(pcb_->process->programs, thread.program);

    if (result == CPU::ERROR) {
        thread.state = State::Killed;
        switchNext();
        finishProcessIfDone();
        return false;
    }

    ++used_;
    if (thread.pc >= thread.program.size()) {
        thread.state = State::Finished;
        switchNext();
    } else if (used_ >= quantum_) {
        switchNext();
    }
    finishProcessIfDone();
    return true;
}

bool UserThreadScheduler::finished() const {
    for (const Thread& thread : threads_) {
        if (thread.state == State::Ready || thread.state == State::Running) {
            return false;
        }
    }
    return true;
}

int UserThreadScheduler::currentTid() const {
    return current_ < 0 ? -1 : threads_[current_].tid;
}
