#ifndef POKEBW2_PC_GLYPH_H
#define POKEBW2_PC_GLYPH_H

#include "types.h"
#include "struct_decls.h"
#include <stdbool.h>

// The one place a glyph of the game's own font is read. Every text path of the port (pc/ui_draw.c for menus,
// pc/dialogue_text.c for dialogue) takes its pixels, its advance and its bounds from here, so that what is measured
// is what is drawn. The glyph is the game's, untouched: nothing is made bolder, smoothed or stretched.
enum { PC_GLYPH_CELL = 16, PC_GLYPH_LETTER = 1, PC_GLYPH_SHADOW = 2 };
typedef struct {
    // Row by row, PC_GLYPH_CELL across: 0 nothing, PC_GLYPH_LETTER, PC_GLYPH_SHADOW (the font's own shadow pixels)
    u8 pixels[PC_GLYPH_CELL * PC_GLYPH_CELL];
    // How far the next glyph starts, in the font's pixels
    u8 advance;
    // The letter's pixels: first column and one past the last, first row and one past the last; right is 0 for a
    // glyph with none (a space)
    u8 left, right, top, bottom;
    // The font has no such character and drew its '?'
    bool missing;
} PcGlyph;
void PcGlyph_Extract(Font *font, u16 code, PcGlyph *out);
// A number that changes when the font at this address is no longer the font it was: fonts are the game's, made and
// freed by its processes, and a new one can stand where an old one stood. A cache keeps the generation beside the
// pointer. Costs one glyph read a font a frame.
u32 PcGlyph_Generation(Font *font);
// Once a frame, before any text
void PcGlyph_NewFrame(void);

#endif
