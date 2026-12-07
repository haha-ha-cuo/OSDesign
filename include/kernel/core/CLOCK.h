#ifndef OSDESIGN_CLOCK_H
#define OSDESIGN_CLOCK_H

#include <chrono>

class Core;

class CLOCK {
public:
    static int t;
    static constexpr auto tickInterval = std::chrono::milliseconds{100};
    static void reset();
    static void advanceClock(Core& core);
    static int tick(int n) {
        t += n;
        return t;
    }
    CLOCK() { reset(); }

private:
    static std::chrono::steady_clock::time_point nextTick;
};

#endif
