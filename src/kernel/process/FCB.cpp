#include "kernel/process/FCB.h"

void FCB::reset() {
    *this = FCB{};
}

bool FCB::isOpen() const {
    return open;
}
