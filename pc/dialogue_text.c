#include "dialogue_text.h"

#include <SDL3/SDL.h>

#include "glyph.h"

// The dialogue's part of the port's texture memory (PC_UI_DIALOGUE_BASE, 256 by 256) holds two masks for each glyph,
// its letter in the upper half and its shadow in the lower, white where the glyph has that pixel. They are tinted by
// the quad's colour, so a glyph has one cell whatever colours it is drawn in, and measuring needs no colours at all.
// A glyph is a font (and which font that was: PcGlyph_Generation) and a character. The least lately used is given
// up first, never one that was asked for this frame.
enum { CELL = PC_GLYPH_CELL, ACROSS = PC_UI_DIALOGUE_SIDE / CELL, SHADOW_ROW = PC_UI_DIALOGUE_SIDE / 2, LOOKUP = 256 };
#define NONE 0xffffffffu
typedef char GlyphsFit[PC_DIALOGUE_GLYPHS * 2 <= ACROSS * ACROSS ? 1 : -1];

static struct {
    Font *font;
    u32 generation;
    u16 code;
    u8 advance, top, bottom;
    // The columns and rows its two masks reach to
    u8 across, down;
    bool loaded, hasShadow;
    Uint32 used;
} cells[PC_DIALOGUE_GLYPHS];
// Where a glyph was last found, by a hash of its character and font: checked before it is believed
static u8 lookup[LOOKUP];
static Uint32 frame = 1;
static u32 refused;
static bool refusalLogged;

void PcDialogueText_NewFrame(void) {
    frame++;
}

void PcDialogueText_Reset(void) {
    SDL_memset(cells, 0, sizeof(cells));
    SDL_memset(lookup, 0, sizeof(lookup));
    refused = 0;
    refusalLogged = false;
}

u32 PcDialogueText_Loaded(void) {
    u32 count = 0;
    for (u32 i = 0; i < PC_DIALOGUE_GLYPHS; i++)
        count += cells[i].loaded;
    return count;
}

u32 PcDialogueText_Refused(void) {
    return refused;
}

static bool Is(u32 slot, Font *font, u32 generation, u16 code) {
    return cells[slot].loaded && cells[slot].font == font && cells[slot].generation == generation && cells[slot].code == code;
}

// The glyph's cell, or NONE when every cell is in use this frame
static u32 Cell(Font *font, u16 code) {
    const u32 generation = PcGlyph_Generation(font), hash = (code * 31u + generation * 131u) % LOOKUP;
    u32 slot = lookup[hash];
    if (Is(slot, font, generation, code)) {
        cells[slot].used = frame;
        return slot;
    }
    slot = NONE;
    for (u32 i = 0; i < PC_DIALOGUE_GLYPHS; i++) {
        if (Is(i, font, generation, code)) {
            cells[i].used = frame;
            lookup[hash] = (u8)i;
            return i;
        }
        if (cells[i].loaded && cells[i].used == frame)
            continue;
        if (slot == NONE || !cells[i].loaded || (cells[slot].loaded && cells[i].used < cells[slot].used))
            slot = i;
    }
    if (slot == NONE) {
        refused++;
        if (!refusalLogged)
            SDL_Log("Dialogue text: more than %d different glyphs in one frame; the rest are not drawn", PC_DIALOGUE_GLYPHS);
        refusalLogged = true;
        return NONE;
    }
    PcGlyph glyph;
    PcGlyph_Extract(font, code, &glyph);
    u16 *picture = (u16 *)(PcUiTextures + PC_UI_DIALOGUE_BASE);
    const u32 tx = (slot % ACROSS) * CELL, ty = (slot / ACROSS) * CELL;
    bool hasShadow = false;
    u32 across = 0, down = 0;
    for (u32 y = 0; y < CELL; y++)
        for (u32 x = 0; x < CELL; x++) {
            u8 pixel = glyph.pixels[y * CELL + x];
            picture[(ty + y) * PC_UI_DIALOGUE_SIDE + tx + x] = pixel == PC_GLYPH_LETTER ? 0xffff : 0;
            picture[(SHADOW_ROW + ty + y) * PC_UI_DIALOGUE_SIDE + tx + x] = pixel == PC_GLYPH_SHADOW ? 0xffff : 0;
            hasShadow |= pixel == PC_GLYPH_SHADOW;
            if (pixel == PC_GLYPH_LETTER || pixel == PC_GLYPH_SHADOW) {
                across = SDL_max(across, x + 1);
                down = y + 1;
            }
        }
    cells[slot].font = font;
    cells[slot].generation = generation;
    cells[slot].code = code;
    cells[slot].advance = glyph.advance;
    cells[slot].top = glyph.top;
    cells[slot].bottom = glyph.bottom;
    cells[slot].across = (u8)across;
    cells[slot].down = (u8)down;
    cells[slot].hasShadow = hasShadow;
    cells[slot].loaded = true;
    cells[slot].used = frame;
    lookup[hash] = (u8)slot;
    return slot;
}

// A glyph's advance, from its cell or, when it could not be given one, from the font itself: what is measured does
// not depend on what is cached
static float Advance(Font *font, u16 code, u32 slot) {
    if (slot != NONE)
        return cells[slot].advance * PC_DIALOGUE_SCALE;
    PcGlyph glyph;
    PcGlyph_Extract(font, code, &glyph);
    return glyph.advance * PC_DIALOGUE_SCALE;
}

float PcDialogueText_Width(Font *font, const u16 *text, u32 count) {
    float width = 0;
    for (u32 i = 0; font && i < count && text[i] != 0xffff; i++)
        width += Advance(font, text[i], Cell(font, text[i]));
    return width;
}

static void Mask(u32 slot, bool shadowMask, float x, float y, u32 colour, float depth) {
    const u32 texture = (7u << 26) | (5u << 23) | (5u << 20) | (PC_UI_DIALOGUE_BASE / 8);
    // Only as far as the glyph goes: a pixel whose middle lies on the quad's edge is read from just past it, which
    // is then a blank column of its own cell and not the glyph in the next one. One that fills its cell stops short.
    const float across = SDL_min((float)cells[slot].across, CELL - 0.0625f), down = SDL_min((float)cells[slot].down, CELL - 0.0625f);
    PcUi_Quad(x, y, across * PC_DIALOGUE_SCALE, down * PC_DIALOGUE_SCALE, depth, ((colour >> 16) & 255) / 255.0f, ((colour >> 8) & 255) / 255.0f,
              (colour & 255) / 255.0f, texture, (float)((slot % ACROSS) * CELL), (float)((slot / ACROSS) * CELL + (shadowMask ? SHADOW_ROW : 0)), across,
              down);
}

void PcDialogueText_Draw(Font *font, const u16 *text, u32 count, float x, float y, u32 ink, u32 shadow, float depth) {
    // Every shadow of the run lies behind every letter of it, as in the game's window, where a letter printed later
    // covers the shadow of the one before
    for (u32 i = 0; font && i < count && text[i] != 0xffff; i++) {
        u32 slot = Cell(font, text[i]);
        if (slot != NONE && text[i] != ' ') {
            if (cells[slot].hasShadow)
                Mask(slot, true, x, y, shadow, depth);
            if (cells[slot].bottom)
                Mask(slot, false, x, y, ink, depth - 0.0005f);
        }
        x += Advance(font, text[i], slot);
    }
}

void PcDialogueText_Capital(Font *font, float *top, float *bottom) {
    u32 slot = Cell(font, 'H');
    if (slot != NONE) {
        *top = cells[slot].top;
        *bottom = cells[slot].bottom;
        return;
    }
    PcGlyph glyph;
    PcGlyph_Extract(font, 'H', &glyph);
    *top = glyph.top;
    *bottom = glyph.bottom;
}
