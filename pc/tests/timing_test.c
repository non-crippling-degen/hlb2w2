#include "timing.h"
#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition)                                                                                               \
    do {                                                                                                               \
        if (!(condition)) {                                                                                            \
            fprintf(stderr, "line %d: %s\n", __LINE__, #condition);                                                    \
            return EXIT_FAILURE;                                                                                       \
        }                                                                                                              \
    } while (0)

int main(void) {
    const unsigned rates[] = { 24, 30, 60, 120, 144, 240, 1000 };
    for (unsigned rate = 0; rate < sizeof(rates) / sizeof(rates[0]); rate++) {
        PcGameClock clock;
        PcGameClock_Init(&clock, 0);
        unsigned ticks = 0;
        for (unsigned frame = 0; frame <= rates[rate] * 10; frame++) {
            unsigned updates = PcGameClock_Advance(&clock, (uint64_t)frame * UINT64_C(1000000000) / rates[rate]);
            CHECK(updates <= PC_GAME_MAX_CATCHUP);
            ticks += updates;
        }
        /* One initial tick plus ten seconds, regardless of the presentation cadence; the last can be still to come. */
        CHECK(ticks + clock.phase / UINT64_C(1000000000) == 601);
        CHECK(clock.phase % UINT64_C(1000000000) == 0);
    }

    PcGameClock clock;
    PcGameClock_Init(&clock, 0);
    CHECK(PcGameClock_Advance(&clock, 0) == 1);
    CHECK(PcGameClock_Advance(&clock, 0) == 0);
    CHECK(PcGameClock_Advance(&clock, 16666666) == 0);
    CHECK(PcGameClock_Advance(&clock, 16666667) == 1);
    CHECK(PcGameClock_Advance(&clock, 50000000) == 2);
    /* A debugger stop discards excess full ticks, retaining the fractional frame. */
    CHECK(PcGameClock_Advance(&clock, 1060000000) == PC_GAME_MAX_CATCHUP);
    CHECK(PcGameClock_Advance(&clock, 1060000000) == 0);
    CHECK(PcGameClock_Advance(&clock, 1066666667) == 1);
    /* Long suspends cannot overflow the scaled accumulator or cause a catch-up spiral. */
    CHECK(PcGameClock_Advance(&clock, UINT64_MAX) == PC_GAME_MAX_CATCHUP);
    CHECK(PcGameClock_Advance(&clock, UINT64_MAX) == 0);
    /* A replaced clock origin must never look like an unsigned multi-century stall. */
    CHECK(PcGameClock_Advance(&clock, 0) == 0);
    CHECK(PcGameClock_Advance(&clock, 16666667) == 1);
    /* Pictures a tick apart, each a little early or late, get one tick each; waiting until the tick is due never gives
       none; and on a display a little slower than the game the time that adds up is given back one tick at a time. */
    PcGameClock_Init(&clock, 0);
    uint64_t now = 0;
    unsigned ticks = 0, doubled = 0;
    for (unsigned frame = 0; frame < 6000; frame++) {
        unsigned updates = PcGameClock_Advance(&clock, now + frame % 7 * 100000);
        CHECK(updates == 1 || updates == 2);
        ticks += updates;
        doubled += updates == 2;
        uint64_t due = PcGameClock_Due(&clock), display = now + UINT64_C(1000000000) * 1001 / 60000;
        now = due > display ? due : display;
    }
    CHECK(doubled >= 5 && doubled <= 6);
    CHECK(ticks == 6000 + doubled);
    PcGameClock_Init(&clock, 0);
    for (unsigned frame = 0; frame < 6000; frame++) {
        uint64_t due = PcGameClock_Due(&clock);
        CHECK(frame == 0 || due > clock.previous_ns);
        CHECK(PcGameClock_Advance(&clock, due + frame % 7 * 100000) == 1);
    }
    puts("Fixed game timing is independent of presentation rate");
    return EXIT_SUCCESS;
}
