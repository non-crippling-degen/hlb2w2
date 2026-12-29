#include "timing.h"
#include <stdbool.h>

// The clock's phase counts in billionths of a tick: each nanosecond adds PC_GAME_HZ of them, so no time is rounded away
#define TICK UINT64_C(1000000000)
#define SECOND_NS UINT64_C(1000000000)

void PcGameClock_Init(PcGameClock *clock, uint64_t now_ns) {
    *clock = (PcGameClock){ .previous_ns = now_ns, .phase = TICK };
}

unsigned PcGameClock_Advance(PcGameClock *clock, uint64_t now_ns) {
    const uint64_t elapsed = now_ns > clock->previous_ns ? now_ns - clock->previous_ns : 0;
    clock->previous_ns = now_ns;
    // Of a long stop only the part of a second is counted, which keeps the product small and the phase in step
    const uint64_t earned = clock->phase + elapsed % SECOND_NS * PC_GAME_HZ;
    const uint64_t ticks = earned / TICK;
    clock->phase = earned % TICK;
    // A suspend or a stop in the debugger is never made up for beyond a few ticks
    if (elapsed >= SECOND_NS || ticks > PC_GAME_MAX_CATCHUP)
        return PC_GAME_MAX_CATCHUP;
    /* Pictures a tick apart get a tick each: one that comes a little late, just past the edge of a second tick, leaves
       that one to the next picture. Without this, frames that fall on the edge would run two ticks and none by turns. */
    if (ticks == 2 && elapsed * PC_GAME_HZ < TICK * 3 / 2 && clock->phase < TICK / 2) {
        clock->phase += TICK;
        return 1;
    }
    return (unsigned)ticks;
}

uint64_t PcGameClock_Due(const PcGameClock *clock) {
    // A tick left over is due at once; else when the phase has been filled, rounded up to a whole nanosecond
    const uint64_t missing = clock->phase < TICK ? TICK - clock->phase : 0;
    return clock->previous_ns + (missing + PC_GAME_HZ - 1) / PC_GAME_HZ;
}
