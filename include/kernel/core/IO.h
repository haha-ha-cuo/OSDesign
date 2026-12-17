#ifndef OSDESIGN_IO_H
#define OSDESIGN_IO_H

struct ExecutionContext;

class IO {
public:
    void processIORequest(ExecutionContext* pcb);
};

#endif
