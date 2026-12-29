#include "gfl/ui.h"
#include "nitro/os.h"
#include "twl/pm.h"
#include <SDL3/SDL.h>

// Who asks the game not to sleep, a bit each: while any does, the desktop's screen saver stays off
static u8 sleep_blocks;

static void ApplySleepBlocks(void) {
    if (!SDL_WasInit(SDL_INIT_VIDEO))
        return;
    if (sleep_blocks)
        SDL_DisableScreenSaver();
    else
        SDL_EnableScreenSaver();
}

void GCTX_HIDBlockSleep(u8 flags) {
    sleep_blocks |= flags;
    ApplySleepBlocks();
}

void GCTX_HIDUnblockSleep(u8 flags) {
    sleep_blocks &= (u8)~flags;
    ApplySleepBlocks();
}

BOOL GCTX_HIDIsSleepBlocked(u8 flags) {
    return (sleep_blocks & flags) != 0;
}

// Asking the game to close comes through SDL, not through the DSi's power button
BOOL PM_GetAutoExit(void) {
    return FALSE;
}

void PM_ReadyToExit(void) {
    OS_ResetSystem(0);
}
