#include "dialogue_text.h"

#include <SDL3/SDL.h>

#include "system/gf_font.h"
#include "system/printsys.h"

// The glyphs are kept in the last quarter of the port's texture memory, 256 by 256: 256 cells of 16 by 16, each a
// glyph of one font in one pair of colours, the least lately used given up first.
enum { CELLS = 256, CELL = 16, BASE = 384 * 1024, SIDE = 256 };

static struct {
    Font *font;
    u16 code;
    u16 ink, shadow;
    u8 advance, top, bottom;
    bool loaded;
    Uint32 used;
} cells[CELLS];
static Uint32 frame = 1;

void PcDialogueText_NewFrame(void) {
    frame++;
}

static u16 Colour(u32 rgb) {
    return (u16)(0x8000 | ((rgb >> 19) & 31) | (((rgb >> 11) & 31) << 5) | (((rgb >> 3) & 31) << 10));
}

static u32 Cell(Font *font, u16 code, u16 ink, u16 shadow) {
    u32 slot = 0;
    for (u32 i = 0; i < CELLS; i++) {
        // A measure (no colours asked) is answered by the glyph in any colours
        if (cells[i].loaded && cells[i].font == font && cells[i].code == code && (!ink || (cells[i].ink == ink && cells[i].shadow == shadow))) {
            cells[i].used = frame;
            return i;
        }
        if (!cells[i].loaded || cells[i].used < cells[slot].used)
            slot = i;
    }
    // The game's glyph, drawn with letter 1 and shadow 2 as its renderer would
    u8 tiles[128] = { 0 }, letter, shade, background;
    GlyphInfo info;
    GFL_TextRndGetGlobalColors(&letter, &shade, &background);
    GFL_TextRndUpdateColorIndexLUT(1, 2, 0);
    GFL_FontGetGlyph(font, code, tiles, &info);
    GFL_TextRndUpdateColorIndexLUT(letter, shade, background);
    u16 *picture = (u16 *)(PcUiTextures + BASE);
    const u32 tx = (slot % 16) * CELL, ty = (slot / 16) * CELL;
    u32 top = CELL, bottom = 0;
    for (u32 y = 0; y < CELL; y++)
        SDL_memset(picture + (ty + y) * SIDE + tx, 0, CELL * sizeof(u16));
    for (u32 y = 0; y < CELL; y++)
        for (u32 x = 0; x < CELL; x++) {
            u32 offset = ((y / 8) * 2 + x / 8) * 32 + (y & 7) * 4 + (x & 7) / 2;
            u32 index = (tiles[offset] >> ((x & 1) * 4)) & 15;
            if (x + info.x >= CELL)
                continue;
            picture[(ty + y) * SIDE + tx + x + info.x] = index == 1 ? ink : index == 2 ? shadow : 0;
            if (index == 1) {
                top = SDL_min(top, y);
                bottom = SDL_max(bottom, y + 1);
            }
        }
    cells[slot].font = font;
    cells[slot].code = code;
    cells[slot].ink = ink;
    cells[slot].shadow = shadow;
    cells[slot].advance = info.advance;
    cells[slot].top = (u8)top;
    cells[slot].bottom = (u8)bottom;
    cells[slot].loaded = true;
    cells[slot].used = frame;
    return slot;
}

float PcDialogueText_Width(Font *font, const u16 *text, u32 count) {
    float width = 0;
    for (u32 i = 0; font && i < count && text[i] != 0xffff; i++)
        width += cells[Cell(font, text[i], 0, 0)].advance * PC_DIALOGUE_SCALE;
    return width;
}

void PcDialogueText_Draw(Font *font, const u16 *text, u32 count, float x, float y, u32 ink, u32 shadow, float depth) {
    const u32 texture = (7u << 26) | (5u << 23) | (5u << 20) | (BASE / 8);
    for (u32 i = 0; font && i < count && text[i] != 0xffff; i++) {
        u32 slot = Cell(font, text[i], Colour(ink), Colour(shadow));
        if (text[i] != ' ')
            PcUi_Quad(x, y, CELL * PC_DIALOGUE_SCALE, CELL * PC_DIALOGUE_SCALE, depth, 1, 1, 1, texture, (float)((slot % 16) * CELL),
                      (float)((slot / 16) * CELL), CELL, CELL);
        x += cells[slot].advance * PC_DIALOGUE_SCALE;
    }
}

void PcDialogueText_Capital(Font *font, float *top, float *bottom) {
    u32 slot = Cell(font, 'H', 0, 0);
    *top = cells[slot].top;
    *bottom = cells[slot].bottom;
}
