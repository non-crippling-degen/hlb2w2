#include "timing.h"
#include <stdbool.h>

#define NS_PER_SECOND UINT64_C(1000000000)

void PcGameClock_Init(PcGameClock *clock, uint64_t now_ns) {
    clock->previous_ns = now_ns;
    clock->phase = NS_PER_SECOND;
}

unsigned PcGameClock_Advance(PcGameClock *clock, uint64_t now_ns) {
    uint64_t elapsed = now_ns >= clock->previous_ns ? now_ns - clock->previous_ns : 0;
    clock->previous_ns = now_ns;
    /* Whole seconds already exceed the catch-up budget; discard them before multiplying. */
    bool stalled = elapsed >= NS_PER_SECOND;
    clock->phase += (elapsed % NS_PER_SECOND) * PC_GAME_HZ;
    uint64_t ticks = clock->phase / NS_PER_SECOND;
    clock->phase %= NS_PER_SECOND;
    /* Pictures a tick apart get a tick each: one that comes a little late, just past the edge of a second tick, leaves
       that one to the next picture. Without this, frames that fall on the edge would run two ticks and none by turns. */
    if (ticks == 2 && !stalled && elapsed * PC_GAME_HZ < NS_PER_SECOND * 3 / 2 && clock->phase < NS_PER_SECOND / 2) {
        clock->phase += NS_PER_SECOND;
        ticks = 1;
    }
    /* Retain the fractional phase, but never repay an unbounded suspend/debugger backlog. */
    return stalled || ticks > PC_GAME_MAX_CATCHUP ? PC_GAME_MAX_CATCHUP : (unsigned)ticks;
}

uint64_t PcGameClock_Due(const PcGameClock *clock) {
    if (clock->phase >= NS_PER_SECOND)
        return clock->previous_ns;
    return clock->previous_ns + (NS_PER_SECOND - clock->phase + PC_GAME_HZ - 1) / PC_GAME_HZ;
}
