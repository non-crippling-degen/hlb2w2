#ifndef PC_DIALOGUE_TEXT_H
#define PC_DIALOGUE_TEXT_H

#include "ui_draw.h"

// Dialogue is set as the game sets it (pc/UI_DESIGN.md, sections 4 and 14): the game's own glyph (pc/glyph.c), letter
// and shadow as its font has them, each of the font's pixels 3.75 of the frame's at the full interface scale (what
// the game's own windows show on a 720-line frame), lines 16 of the font's pixels apart. Nothing is made bolder,
// smoothed or stretched. The shadow is the glyph's own and is drawn once, behind the letters of the whole run.
//
// This is the dialogue role only: overworld speech, system messages, signs, choices and the introduction
// (pc/dialogue_window.c). Menus, battle and labels use pc/ui_draw.c's plain text.
#define PC_DIALOGUE_SCALE 3.75f
#define PC_DIALOGUE_PITCH 60.0f

// How many different glyphs one frame can show. A glyph asked for beyond that is measured but not drawn, and logged
// once: a cell that this frame's queued quads point at is never given to another glyph. The game's text cannot reach
// it: of its 46,553 messages the one with the most has 55 different characters (names put into it aside), a whole
// bank of them at most 112, and a question with sixteen answers and a message under it takes 44 cells.
enum { PC_DIALOGUE_GLYPHS = 128 };

// Called once a frame, before any dialogue text
void PcDialogueText_NewFrame(void);
// Forgets every glyph: at shutdown
void PcDialogueText_Reset(void);
// How wide count characters stand at the dialogue scale
float PcDialogueText_Width(Font *font, const u16 *text, u32 count);
// count characters from (x, y), the top left of the first glyph's cell, in the two colours given (0xRRGGBB)
void PcDialogueText_Draw(Font *font, const u16 *text, u32 count, float x, float y, u32 ink, u32 shadow, float depth);
// The rows of a capital's letter pixels inside the glyph's cell (top, and one past the bottom), in the font's pixels
void PcDialogueText_Capital(Font *font, float *top, float *bottom);
// How many glyphs hold a cell now, and how many were refused one since the last reset: for tests and diagnostics
u32 PcDialogueText_Loaded(void);
u32 PcDialogueText_Refused(void);

#endif
