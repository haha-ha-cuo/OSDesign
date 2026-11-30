#include "../include/IO.h"
#include "../include/PCB.h"

void IO::processIORequest(PCB* pcb) {
    --pcb->ioRemainingTicks;
    if (pcb->ioRemainingTicks == 0) {
        pcb->IOtag = false;
    }
}
