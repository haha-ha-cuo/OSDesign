#include "kernel/core/IO.h"
#include "kernel/process/PCB.h"

void IO::processIORequest(ExecutionContext* pcb) {
    --pcb->ioRemainingTicks;
    if (pcb->ioRemainingTicks == 0) {
        pcb->IOtag = false;
    }
}
