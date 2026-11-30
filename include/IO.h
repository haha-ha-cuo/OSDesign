#ifndef OSDESIGN_IO_H
#define OSDESIGN_IO_H

class PCB;

class IO {
public:
    // 请求须处于 I/O 阻塞状态且剩余时间为正；服务一个 tick，归零时清除 IOtag。
    void processIORequest(PCB* pcb);
};

#endif //OSDESIGN_IO_H
