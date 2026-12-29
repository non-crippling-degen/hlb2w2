#ifndef POKEBW2_PC_BOOT_INTERNAL_H
#define POKEBW2_PC_BOOT_INTERNAL_H

#include "types.h"
#include <stdbool.h>

// Between the three files of the game's host (pc/boot.c, pc/boot_scene.c, pc/boot_test.c); nobody else's.

// Game ticks since the game was started
u64 PcBoot_Ticks(void);
// Logs how long the Pokédex took to show its first frame, once, when it does
void PcBoot_DexFirstFrame(void);
// pc/boot_scene.c: gives back what the scene kept between frames
void PcBootScene_Stop(void);
// pc/boot_test.c: the test aids' turn in a tick, and the touch a test script holds on the lower screen (x and y may
// be NULL to ask only whether there is one)
void PcBootTest_Update(void);
bool PcBootTest_Touch(unsigned *x, unsigned *y);
bool PcBootTest_Press(float *x, float *y);
// Reads the switches as the game starts, false when a file one of them names cannot be read; the input replay's
// buttons for this tick, false when there is none left; and what the aids hold, given back
bool PcBootTest_Start(void);
bool PcBootTest_Replay(u16 *keys);
void PcBootTest_Stop(void);

#endif
