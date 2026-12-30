#include "../dialogue_text.h"
#include "../glyph.h"
#include "check.h"
#include "system/gf_font.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <string.h>

// The glyph layer without the game: two made-up fonts whose glyphs have a letter and a shadow, and a record of the
// quads the dialogue text asks for.
u8 PcUiTextures[PC_UI_TEX_BYTES];

static int fontA, fontB;
// What stands at fontA's address: changed to stand for a font freed and another made in its place
static unsigned variantA;
static unsigned extractions;
static u8 colours[3] = { 1, 2, 0 };

static void Put(u8 tiles[128], unsigned x, unsigned y, unsigned index) {
    unsigned offset = ((y / 8) * 2 + x / 8) * 32 + (y & 7) * 4 + (x & 7) / 2;
    tiles[offset] = (u8)((tiles[offset] & ~(15u << ((x & 1) * 4))) | (index << ((x & 1) * 4)));
}

// A glyph: a bar as tall as the character asks, with its shadow one to the right and one below; '?' and any
// character from 0x3000 up (which these fonts lack) are the same picture
static void Picture(Font *font, u16 code, u8 tiles[128], GlyphInfo *info) {
    unsigned variant = font == (Font *)&fontA ? variantA : 7;
    if (code >= 0x3000)
        code = '?';
    unsigned width = 2 + (code + variant) % 4, height = 4 + (code * 3 + variant) % 7;
    memset(tiles, 0, 128);
    for (unsigned y = 2; y < 2 + height; y++)
        for (unsigned x = 0; x < width; x++) {
            Put(tiles, x + 1, y + 1, colours[1]);
            Put(tiles, x, y, colours[0]);
        }
    for (unsigned y = 2; y < 2 + height; y++)
        for (unsigned x = 0; x < width; x++)
            Put(tiles, x, y, colours[0]);
    info->x = 1;
    info->advance = (u8)(width + 2);
    info->width = (u8)width;
    info->height = 16;
}

void GFL_FontGetGlyph(Font *font, u16 code, void *dest, GlyphInfo *info) {
    extractions++;
    Picture(font, code, dest, info);
}
void GFL_TextRndGetGlobalColors(u8 *letter, u8 *shadow, u8 *background) {
    *letter = colours[0];
    *shadow = colours[1];
    *background = colours[2];
}
void GFL_TextRndUpdateColorIndexLUT(u8 letter, u8 shadow, u8 background) {
    colours[0] = letter;
    colours[1] = shadow;
    colours[2] = background;
}

typedef struct {
    float x, y, depth, red, green, blue, u, v;
} Quad;
static Quad quads[2048];
static unsigned quadCount;
void PcUi_Quad(float x, float y, float width, float height, float depth, float red, float green, float blue, u32 texture, float u, float v,
               float textureWidth, float textureHeight) {
    CHECK(width == textureWidth * PC_DIALOGUE_SCALE && height == textureHeight * PC_DIALOGUE_SCALE);
    CHECK((texture & 0xffff) == PC_UI_DIALOGUE_BASE / 8);
    // It ends inside its own cell, so that its last column and row never show the next glyph's first (the light line
    // after a text), and what it leaves out of the cell is blank
    CHECK(textureWidth > 0 && textureWidth < 16 && textureHeight > 0 && textureHeight < 16);
    const u16 *picture = (const u16 *)(PcUiTextures + PC_UI_DIALOGUE_BASE);
    for (unsigned row = 0; row < 16; row++)
        for (unsigned column = 0; column < 16; column++)
            if ((float)column >= textureWidth || (float)row >= textureHeight)
                CHECK(!picture[((unsigned)v + row) * PC_UI_DIALOGUE_SIDE + (unsigned)u + column]);
    CHECK(quadCount < SDL_arraysize(quads));
    quads[quadCount++] = (Quad){ x, y, depth, red, green, blue, u, v };
}

static u16 Texel(float u, float v, unsigned x, unsigned y) {
    const u16 *picture = (const u16 *)(PcUiTextures + PC_UI_DIALOGUE_BASE);
    return picture[((unsigned)v + y) * PC_UI_DIALOGUE_SIDE + (unsigned)u + x];
}

static void NewFrame(void) {
    PcGlyph_NewFrame();
    PcDialogueText_NewFrame();
    quadCount = 0;
}

int main(void) {
    Font *a = (Font *)&fontA, *b = (Font *)&fontB;

    // One extraction: letter and shadow where the font has them, moved right by the glyph's own offset; the bounds
    // are the letter's; the game's colour numbers are as they were afterwards
    PcGlyph glyph;
    colours[0] = 9, colours[1] = 4, colours[2] = 15;
    PcGlyph_Extract(a, 'H', &glyph);
    CHECK(colours[0] == 9 && colours[1] == 4 && colours[2] == 15);
    unsigned width = 2 + 'H' % 4, height = 4 + ('H' * 3) % 7;
    CHECK(glyph.advance == width + 2 && !glyph.missing);
    CHECK(glyph.left == 1 && glyph.right == 1 + width && glyph.top == 2 && glyph.bottom == 2 + height);
    unsigned letters = 0, shadows = 0;
    for (unsigned y = 0; y < 16; y++)
        for (unsigned x = 0; x < 16; x++) {
            u8 pixel = glyph.pixels[y * 16 + x];
            bool inLetter = x >= 1 && x < 1 + width && y >= 2 && y < 2 + height;
            bool inShadow = !inLetter && x >= 2 && x < 2 + width && y >= 3 && y < 3 + height;
            CHECK(pixel == (inLetter ? PC_GLYPH_LETTER : inShadow ? PC_GLYPH_SHADOW : 0));
            letters += pixel == PC_GLYPH_LETTER;
            shadows += pixel == PC_GLYPH_SHADOW;
        }
    CHECK(letters == width * height && shadows == width + height - 1);
    PcGlyph_Extract(a, 0x3042, &glyph);
    CHECK(glyph.missing);
    PcGlyph_Extract(a, '?', &glyph);
    CHECK(!glyph.missing);
    PcGlyph_Extract(a, ' ', &glyph);
    CHECK(glyph.advance);

    // Measuring makes no second cell, and what is measured is what is drawn: each glyph's quad starts where the
    // widths before it end
    NewFrame();
    static const u16 word[] = { 'H', 'e', 'l', 'l', 'o', 0xffff };
    float total = PcDialogueText_Width(a, word, 5);
    CHECK(PcDialogueText_Loaded() == 4);
    PcDialogueText_Draw(a, word, 5, 100, 50, 0x202020, 0xa0a0a0, -0.6f);
    CHECK(PcDialogueText_Loaded() == 4);
    // A shadow and a letter for each glyph: drawn once each, the shadow behind
    CHECK(quadCount == 10);
    float at = 100;
    for (unsigned i = 0; i < 5; i++) {
        const Quad *shadow = &quads[i * 2], *letter = &quads[i * 2 + 1];
        CHECK(shadow->x == at && letter->x == at && shadow->y == 50 && letter->y == 50);
        CHECK(letter->depth < shadow->depth);
        CHECK(shadow->v == letter->v + PC_UI_DIALOGUE_SIDE / 2 && shadow->u == letter->u);
        CHECK(fabsf(letter->red - 0x20 / 255.0f) < 1e-6f && fabsf(shadow->red - 0xa0 / 255.0f) < 1e-6f);
        // The cell's two masks are the glyph's letter and its shadow, pixel for pixel
        PcGlyph_Extract(a, word[i], &glyph);
        for (unsigned y = 0; y < 16; y++)
            for (unsigned x = 0; x < 16; x++) {
                CHECK((Texel(letter->u, letter->v, x, y) != 0) == (glyph.pixels[y * 16 + x] == PC_GLYPH_LETTER));
                CHECK((Texel(shadow->u, shadow->v, x, y) != 0) == (glyph.pixels[y * 16 + x] == PC_GLYPH_SHADOW));
            }
        at += glyph.advance * PC_DIALOGUE_SCALE;
    }
    CHECK(at - 100 == total);
    // The two l's share a cell
    CHECK(quads[5].u == quads[7].u && quads[5].v == quads[7].v);

    // Other colours: the same cells
    PcDialogueText_Draw(a, word, 5, 100, 110, 0xc02020, 0xe0a0a0, -0.6f);
    CHECK(PcDialogueText_Loaded() == 4 && quadCount == 20);
    CHECK(quads[11].u == quads[1].u && quads[11].v == quads[1].v);
    // A found glyph is not read from the font again
    unsigned before = extractions;
    PcDialogueText_Width(a, word, 5);
    // (one font check a frame has been made already)
    CHECK(extractions == before);
    // Another font: its own cells
    PcDialogueText_Draw(b, word, 5, 100, 170, 0, 0, -0.6f);
    CHECK(PcDialogueText_Loaded() == 8);
    // The capital's rows
    float top, bottom;
    PcDialogueText_Capital(a, &top, &bottom);
    CHECK(top == 2 && bottom == 2 + height);
    // A space takes its width and draws nothing
    static const u16 spaced[] = { 'a', ' ', 'b' };
    unsigned drawn = quadCount;
    PcDialogueText_Draw(a, spaced, 3, 0, 0, 0, 0, -0.6f);
    CHECK(quadCount == drawn + 4);

    // Pressure: more different glyphs in one frame than there are cells. The first PC_DIALOGUE_GLYPHS keep their
    // cells untouched (this frame's quads point at them); the rest are measured all the same and not drawn.
    PcDialogueText_Reset();
    NewFrame();
    static u16 many[PC_DIALOGUE_GLYPHS + 40];
    for (unsigned i = 0; i < SDL_arraysize(many); i++)
        many[i] = (u16)(0x100 + i);
    PcDialogueText_Draw(a, many, PC_DIALOGUE_GLYPHS, 0, 0, 0xffffff, 0x808080, -0.6f);
    CHECK(PcDialogueText_Loaded() == PC_DIALOGUE_GLYPHS && PcDialogueText_Refused() == 0);
    static u8 held[PC_UI_DIALOGUE_SIDE * PC_UI_DIALOGUE_SIDE * 2];
    memcpy(held, PcUiTextures + PC_UI_DIALOGUE_BASE, sizeof(held));
    unsigned queued = quadCount;
    float expected = 0;
    for (unsigned i = 0; i < SDL_arraysize(many); i++) {
        PcGlyph_Extract(a, many[i], &glyph);
        expected += glyph.advance * PC_DIALOGUE_SCALE;
    }
    CHECK(PcDialogueText_Width(a, many, SDL_arraysize(many)) == expected);
    PcDialogueText_Draw(a, many + PC_DIALOGUE_GLYPHS, 40, 0, 60, 0xffffff, 0x808080, -0.6f);
    CHECK(PcDialogueText_Refused() >= 40 && quadCount == queued);
    CHECK(memcmp(held, PcUiTextures + PC_UI_DIALOGUE_BASE, sizeof(held)) == 0);
    // The next frame they are free again: the newcomers take the cells used longest ago
    NewFrame();
    PcDialogueText_Draw(a, many + PC_DIALOGUE_GLYPHS, 40, 0, 60, 0xffffff, 0x808080, -0.6f);
    CHECK(quadCount == 80 && PcDialogueText_Loaded() == PC_DIALOGUE_GLYPHS);
    // A long message in many colours, frame after frame: nothing grows
    for (unsigned frame = 0; frame < 200; frame++) {
        NewFrame();
        for (unsigned run = 0; run < 12; run++)
            PcDialogueText_Draw(a, many + (frame + run * 7) % 100, 10, 0, 0, run * 0x151515, run * 0x0a0a0a, -0.6f);
        CHECK(PcDialogueText_Loaded() <= PC_DIALOGUE_GLYPHS);
    }

    // A font freed and another made at its address: the glyph is read again, not taken from the old font's cell
    PcDialogueText_Reset();
    NewFrame();
    static const u16 one[] = { 'H' };
    PcDialogueText_Draw(a, one, 1, 0, 0, 0, 0, -0.6f);
    u32 generation = PcGlyph_Generation(a);
    float oldWidth = PcDialogueText_Width(a, one, 1);
    NewFrame();
    CHECK(PcGlyph_Generation(a) == generation);
    variantA = 1;
    // Within the frame the font is trusted (it is checked once a frame)
    CHECK(PcGlyph_Generation(a) == generation);
    NewFrame();
    CHECK(PcGlyph_Generation(a) != generation);
    CHECK(PcGlyph_Generation(b) != PcGlyph_Generation(a));
    PcDialogueText_Draw(a, one, 1, 0, 0, 0, 0, -0.6f);
    PcGlyph_Extract(a, 'H', &glyph);
    CHECK(PcDialogueText_Width(a, one, 1) == glyph.advance * PC_DIALOGUE_SCALE && PcDialogueText_Width(a, one, 1) != oldWidth);
    for (unsigned y = 0; y < 16; y++)
        for (unsigned x = 0; x < 16; x++)
            CHECK((Texel(quads[1].u, quads[1].v, x, y) != 0) == (glyph.pixels[y * 16 + x] == PC_GLYPH_LETTER));
    // Screens come and go: many frames of two fonts changing places leave no more cells than there are
    for (unsigned frame = 0; frame < 300; frame++) {
        NewFrame();
        variantA = frame / 10 % 3;
        PcDialogueText_Draw(frame & 1 ? a : b, word, 5, 0, 0, 0, 0, -0.6f);
        CHECK(PcDialogueText_Loaded() <= PC_DIALOGUE_GLYPHS && quadCount == 10);
    }
    return 0;
}
