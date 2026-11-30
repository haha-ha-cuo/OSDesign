#ifndef OSDESIGN_CPU_H
#define OSDESIGN_CPU_H

#include "Core.h"
#include "Instruction.h"
#include "PCB.h"

class CPU {
public:
    int id;
    PCB* pcb = nullptr;
    enum State { ERROR, IO, END, CONTINUE, YIELDED };
    /**
     * 调用方传入 programCounter 对应的指令，且 PCB 必须处于 RUNNING 状态。
     * COMPUTE 每次消耗一个 CPU tick；完成或提交请求后推进 programCounter。
     * ACCESS/WRITE 下标须在缓冲区范围内，各消耗一个 tick；读取结果保存在 PCB 中。
     * IO/READ 返回 IO，由内核提交设备请求并在完成后唤醒；全局时钟由内核推进。
     */
    State execute(Instruction instruction);
    /**
     * 从调度器取出下一就绪进程并置为 RUNNING；队列为空时 CPU 空闲。
     * 原运行进程恢复 READY，重新入队或阻塞处理由调用方负责；PCB 生命周期须覆盖执行期。
     */
    void contextShifter();
    Core::Semaphore semaphore{1, {}};
};

#endif //OSDESIGN_CPU_H
