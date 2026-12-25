#include "glyph.h"

#include <SDL3/SDL.h>

#include "system/gf_font.h"

static void Tiles(Font *font, u16 code, u8 tiles[128], GlyphInfo *info) {
    // Drawn with letter 1 and shadow 2 as the game's renderer would, whatever colours the game has set meanwhile
    u8 letter, shadow, background;
    GFL_TextRndGetGlobalColors(&letter, &shadow, &background);
    GFL_TextRndUpdateColorIndexLUT(PC_GLYPH_LETTER, PC_GLYPH_SHADOW, 0);
    GFL_FontGetGlyph(font, code, tiles, info);
    GFL_TextRndUpdateColorIndexLUT(letter, shadow, background);
}

void PcGlyph_Extract(Font *font, u16 code, PcGlyph *out) {
    u8 tiles[128] = { 0 };
    GlyphInfo info = { 0 };
    SDL_memset(out, 0, sizeof(*out));
    Tiles(font, code, tiles, &info);
    if (code != '?') {
        u8 unknown[128] = { 0 };
        GlyphInfo unknownInfo = { 0 };
        Tiles(font, '?', unknown, &unknownInfo);
        out->missing = SDL_memcmp(tiles, unknown, sizeof(tiles)) == 0;
    }
    out->advance = info.advance;
    u32 left = PC_GLYPH_CELL, right = 0, top = PC_GLYPH_CELL, bottom = 0;
    for (u32 y = 0; y < PC_GLYPH_CELL; y++)
        for (u32 x = 0; x < PC_GLYPH_CELL; x++) {
            // Four tiles of 8 by 8, 4 bits a pixel
            u32 offset = ((y / 8) * 2 + x / 8) * 32 + (y & 7) * 4 + (x & 7) / 2;
            u32 index = (tiles[offset] >> ((x & 1) * 4)) & 15, column = x + info.x;
            if (column >= PC_GLYPH_CELL || (index != PC_GLYPH_LETTER && index != PC_GLYPH_SHADOW))
                continue;
            out->pixels[y * PC_GLYPH_CELL + column] = (u8)index;
            if (index == PC_GLYPH_LETTER) {
                left = SDL_min(left, column);
                right = SDL_max(right, column + 1);
                top = SDL_min(top, y);
                bottom = SDL_max(bottom, y + 1);
            }
        }
    if (right) {
        out->left = (u8)left;
        out->right = (u8)right;
        out->top = (u8)top;
        out->bottom = (u8)bottom;
    }
}

static struct {
    Font *font;
    u32 signature, generation, checked, used;
} fonts[8];
static u32 frame = 1, generations;

void PcGlyph_NewFrame(void) {
    frame++;
}

u32 PcGlyph_Generation(Font *font) {
    u32 slot = 0;
    for (u32 i = 0; i < SDL_arraysize(fonts); i++) {
        if (fonts[i].font == font) {
            slot = i;
            break;
        }
        if (fonts[i].used < fonts[slot].used)
            slot = i;
    }
    if (fonts[slot].font == font && fonts[slot].checked == frame)
        return fonts[slot].generation;
    // What three of its glyphs look like tells one font from another at the same address
    u32 signature = 2166136261u;
    static const u16 probes[] = { 'A', 'g', '8' };
    for (u32 p = 0; p < SDL_arraysize(probes); p++) {
        u8 tiles[128] = { 0 };
        GlyphInfo info = { 0 };
        Tiles(font, probes[p], tiles, &info);
        for (u32 i = 0; i < sizeof(tiles); i++)
            signature = (signature ^ tiles[i]) * 16777619u;
        signature = (signature ^ info.advance) * 16777619u;
    }
    if (fonts[slot].font != font || fonts[slot].signature != signature)
        fonts[slot].generation = ++generations;
    fonts[slot].font = font;
    fonts[slot].signature = signature;
    fonts[slot].checked = fonts[slot].used = frame;
    return fonts[slot].generation;
}
