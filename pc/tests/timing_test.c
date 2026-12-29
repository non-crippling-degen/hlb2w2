#include "timing.h"
#include <stdio.h>
#include <stdlib.h>

#define SECOND_NS UINT64_C(1000000000)
#define CHECK(condition)                                                                                               \
    do {                                                                                                               \
        if (!(condition)) {                                                                                            \
            fprintf(stderr, "line %d: %s\n", __LINE__, #condition);                                                    \
            exit(EXIT_FAILURE);                                                                                        \
        }                                                                                                              \
    } while (0)

// However often the screen asks, ten seconds are one tick at the start and 600 more; the last can be still to come
static void CheckRates(void) {
    const unsigned rates[] = { 24, 30, 60, 120, 144, 240, 1000 };
    for (unsigned i = 0; i < sizeof(rates) / sizeof(rates[0]); i++) {
        PcGameClock clock;
        PcGameClock_Init(&clock, 0);
        unsigned ticks = 0;
        for (unsigned frame = 0; frame <= rates[i] * 10; frame++) {
            const unsigned updates = PcGameClock_Advance(&clock, frame * SECOND_NS / rates[i]);
            CHECK(updates <= PC_GAME_MAX_CATCHUP);
            ticks += updates;
        }
        CHECK(ticks + clock.phase / SECOND_NS == 601);
        CHECK(clock.phase % SECOND_NS == 0);
    }
}

// One clock asked at these times in turn
static void CheckStops(void) {
    static const struct {
        uint64_t now;
        unsigned ticks;
    } steps[] = {
        { 0, 1 },
        { 0, 0 },
        { 16666666, 0 },
        { 16666667, 1 },
        { 50000000, 2 },
        // A debugger stop discards the ticks over the limit and keeps the fraction
        { 1060000000, PC_GAME_MAX_CATCHUP },
        { 1060000000, 0 },
        { 1066666667, 1 },
        // A long suspend neither overflows nor leaves a backlog
        { UINT64_MAX, PC_GAME_MAX_CATCHUP },
        { UINT64_MAX, 0 },
        // Time that goes backwards is no time, not centuries of it
        { 0, 0 },
        { 16666667, 1 },
    };
    PcGameClock clock;
    PcGameClock_Init(&clock, 0);
    for (unsigned i = 0; i < sizeof(steps) / sizeof(steps[0]); i++) {
        const unsigned ticks = PcGameClock_Advance(&clock, steps[i].now);
        if (ticks != steps[i].ticks)
            fprintf(stderr, "step %u gave %u ticks\n", i, ticks);
        CHECK(ticks == steps[i].ticks);
    }
}

// Pictures a tick apart, each a little early or late, get one tick each; on a display a little slower than the game
// the time that adds up is given back one tick at a time
static void CheckSlowDisplay(void) {
    PcGameClock clock;
    PcGameClock_Init(&clock, 0);
    uint64_t now = 0;
    unsigned ticks = 0, doubled = 0;
    for (unsigned frame = 0; frame < 6000; frame++) {
        const unsigned updates = PcGameClock_Advance(&clock, now + frame % 7 * 100000);
        CHECK(updates == 1 || updates == 2);
        ticks += updates;
        doubled += updates == 2;
        const uint64_t due = PcGameClock_Due(&clock), display = now + SECOND_NS * 1001 / 60000;
        now = due > display ? due : display;
    }
    CHECK(doubled >= 5 && doubled <= 6);
    CHECK(ticks == 6000 + doubled);
}

// A picture that comes late, just past the edge of a second tick, leaves that one to the next picture
static void CheckLatePicture(void) {
    PcGameClock clock;
    PcGameClock_Init(&clock, 0);
    CHECK(PcGameClock_Advance(&clock, 0) == 1);
    CHECK(PcGameClock_Advance(&clock, 16666666) == 0);
    CHECK(PcGameClock_Advance(&clock, 33334666) == 1);
    CHECK(PcGameClock_Advance(&clock, 33334666) == 1);
}

// Waiting until the tick is due never gives none
static void CheckDue(void) {
    PcGameClock clock;
    PcGameClock_Init(&clock, 0);
    for (unsigned frame = 0; frame < 6000; frame++) {
        const uint64_t due = PcGameClock_Due(&clock);
        CHECK(frame == 0 || due > clock.previous_ns);
        CHECK(PcGameClock_Advance(&clock, due + frame % 7 * 100000) == 1);
    }
}

int main(void) {
    CheckRates();
    CheckStops();
    CheckSlowDisplay();
    CheckLatePicture();
    CheckDue();
    puts("Fixed game timing is independent of presentation rate");
    return EXIT_SUCCESS;
}
