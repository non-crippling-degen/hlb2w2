#ifndef POKEBW2_PC_UI_MOTION_H
#define POKEBW2_PC_UI_MOTION_H

#include <SDL3/SDL.h>
#include <stdbool.h>
#include "types.h"

// The port's motion and sounds beyond what the shared controls do by themselves (pc/UI_DESIGN.md, section 17). All of
// it is by the clock, is at its end at once with Reduced Motion on, and never moves a hit shape or holds a key back.
//
// A thing is known by a key, the address of something of its owner's, and a part, such as its row. One that was not
// asked about for a tenth of a second is new again. Ask once in each tick, and only while the thing is drawn.

// How far in a thing is that has come up: 0 to 1 over the milliseconds, eased, after waiting for the delay
float PcUi_Shown(const void *key, unsigned part, unsigned delay, unsigned milliseconds);
// A value that follows its target and is as good as there after the milliseconds: a bar, a cursor's place, a switch.
// The first time, it is the target.
float PcUi_Glide(const void *key, unsigned part, float target, unsigned milliseconds);
// 1 falling to 0 over the milliseconds after the value changes, and 0 otherwise: the light on something that is new
float PcUi_Changed(const void *key, unsigned part, u32 value, unsigned milliseconds);

// What is drawn between the two is moved by logical pixels, and its shapes and words faded, 0 to 1. The pictures of
// PcMenuSkin_Add move and cannot fade. Hit shapes stay where they were given.
typedef struct {
    u32 vertex, layer;
} PcUiMotion;
PcUiMotion PcUi_MotionBegin(void);
void PcUi_MotionEnd(PcUiMotion from, float x, float y, float alpha);

// The game's own sounds, by what they mean. One is dropped if the game makes any sound effect of its own in the same
// tick or the next, so that a key it answers too is never heard twice.
typedef enum {
    PC_UI_SOUND_MOVE,
    PC_UI_SOUND_CHOOSE,
    PC_UI_SOUND_BACK,
    PC_UI_SOUND_OPEN,
    PC_UI_SOUND_CLOSE,
    PC_UI_SOUND_PAGE,
    PC_UI_SOUND_REFUSE,
    PC_UI_SOUND_COUNT
} PcUiSound;
void PcUi_Sound(PcUiSound sound);
// Told by pc/audio.c of every sound effect that starts
void PcUi_SoundHeard(void);
// Once in each tick, when everything is drawn
void PcUi_SoundEndFrame(void);

#endif
