#ifndef POKEBW2_PC_LOG_H
#define POKEBW2_PC_LOG_H

#include <SDL3/SDL.h>
#include <stdbool.h>

// What this version calls itself in its log, for a report to say which it was
#define PC_VERSION "alpha 8.1"

// Keeps what the game logs in log.txt beside the saves, and the run before it in log-previous.txt, so that a player has
// something to send when it goes wrong. A crash writes where it was. If the last run crashed the player is told where
// the file is. Runs of tests keep their own output and none of this; POKEBW2_LOG_FILE names a file for them.
void PcLog_Open(void);
// The system and what draws, once that is known
void PcLog_Machine(SDL_GPUDevice *device);
void PcLog_Close(void);
// Tells the player something they must see, and logs it. Only logs it in a run with no window.
void PcLog_Tell(const char *title, const char *text);

#endif
