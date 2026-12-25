#ifndef PC_DIALOGUE_TEXT_H
#define PC_DIALOGUE_TEXT_H

#include "ui_draw.h"

// Overworld dialogue is set as the game sets it (pc/UI_DESIGN.md, sections 4 and 14): the game's own glyph, letter
// and shadow as its font has them, each of the font's pixels 3.75 of the frame's at the full interface scale (what
// the game's own windows show on a 720-line frame), lines 16 of the font's pixels apart. Nothing is made bolder,
// smoothed or stretched, and the shadow is part of the glyph's picture, so it is drawn once.
#define PC_DIALOGUE_SCALE 3.75f
#define PC_DIALOGUE_PITCH 60.0f

// Called once a frame, before any dialogue text
void PcDialogueText_NewFrame(void);
// How wide count characters stand at the dialogue scale
float PcDialogueText_Width(Font *font, const u16 *text, u32 count);
// count characters from (x, y), the top left of the first glyph's cell, in the two colours given (0xRRGGBB)
void PcDialogueText_Draw(Font *font, const u16 *text, u32 count, float x, float y, u32 ink, u32 shadow, float depth);
// The rows of a capital's letter pixels inside the glyph's cell (top, and one past the bottom), in the font's pixels
void PcDialogueText_Capital(Font *font, float *top, float *bottom);

#endif
