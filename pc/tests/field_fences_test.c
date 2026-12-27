// The field's fences: only a fence's own triangles are turned to its drawing, once, on the same part of the picture,
// and the drawing follows the colours the game has loaded.
#include "../field_fences.h"
#include <stdio.h>
#include <string.h>

static int failures;
static void Check(bool good, const char *what, const char *name) {
    if (!good) {
        fprintf(stderr, "FAILED: %s (%s)\n", what, name);
        failures++;
    }
}

static u8 textures[PC_GX_TEX_BYTES], palettes[PC_GX_PLTT_BYTES];
enum { AT = 0x4000, PALETTE = 0x40, REPEAT = 3u << 16 };

static void SetColors(int shift) {
    for (int i = 0; i < 16; i++) {
        const u16 color = (u16)((i * 2) | (i + shift) << 5 | (31 - i) << 10);
        memcpy(palettes + PALETTE * 16 + i * 2, &color, 2);
    }
}

static u32 Log2(int size) {
    u32 log = 0;
    while (size >> (log + 1))
        log++;
    return log;
}

// The colour a drawn texel has: its bits as the shader reads them, or -1 where it is clear
static int Drawn(const PcGxVertex *v, int x, int y) {
    const int width = 8 << (v->texture >> 20 & 7);
    const u8 value = PcFieldFenceTextures[(v->texture & 0xffff) * 8 + (u32)(y * width + x)];
    return value ? PcFieldFencePalettes[v->palette * 8 + value] : -1;
}

int main(void) {
    u64 version = 1;
    for (int k = 0; k < PC_FENCE_KINDS; k++) {
        const PcFenceKind *kind = &PcFenceKinds[k];
        char name[16] = { 0 };
        memcpy(name, kind->name, strlen(kind->name));
        // 16 colours, across and down the picture
        const int width = kind->width, height = kind->height;
        for (int y = 0; y < height; y++)
            for (int x = 0; x < width; x += 2)
                textures[AT * 8 + (y * width + x) / 2] = (u8)((1 + (x + y) % 15) | (1 + (x + 1 + y) % 15) << 4);
        SetColors(0);
        const u32 word = AT | REPEAT | (Log2(width) - 3) << 20 | (Log2(height) - 3) << 23 | 3u << 26 | 1u << 29;
        PcGxVertex v[4] = { { .uv = { 3, 5 }, .texture = word, .palette = PALETTE, .polygon = 0x1f00c0 },
                            { .uv = { 3, 5 }, .texture = word + 0x100, .palette = PALETTE, .polygon = 0x1f00c0 },
                            { .uv = { 3, 5 }, .texture = word, .palette = PALETTE, .polygon = PC_GX_POLYGON_UI | 0x1f00c0 },
                            { .uv = { 3, 5 }, .texture = word, .palette = PALETTE, .polygon = 0x1f00c0 } };
        const PcGxVertex before[4] = { v[0], v[1], v[2], v[3] };
        PcFieldFences_NoteTexture("other", word);
        Check(!PcFieldFences_Resolve(v, 4, textures, palettes, ++version) && !memcmp(v, before, sizeof(v)),
              "another texture's name changes nothing", kind->name);
        PcFieldFences_NoteTexture(name, word);
        Check(PcFieldFences_Resolve(v, 4, textures, palettes, ++version), "a fence is drawn", kind->name);
        Check(!memcmp(&v[1], &before[1], 2 * sizeof(v[0])), "what is not a fence is left as it was", kind->name);
        Check(!memcmp(&v[0], &v[3], sizeof(v[0])), "one drawing for one picture", kind->name);
        Check(v[0].polygon == (before[0].polygon | PC_GX_POLYGON_UI_TEXTURE), "it is marked", kind->name);
        Check(8 << (v[0].texture >> 20 & 7) == width * kind->across && 8 << (v[0].texture >> 23 & 7) == height * kind->down &&
                  v[0].uv[0] == 3.0f * kind->across && v[0].uv[1] == 5.0f * kind->down && (v[0].texture & 0xf0000) == REPEAT,
              "the same part of a finer picture", kind->name);
        int drawn = 0, clear = 0;
        for (int y = 0; y < height * kind->down; y++)
            for (int x = 0; x < width * kind->across; x++)
                Drawn(&v[0], x, y) < 0 ? clear++ : drawn++;
        Check(drawn > 100 && clear > 100, "it has a shape", kind->name);

        PcGxVertex again[4];
        memcpy(again, v, sizeof(v));
        PcFieldFences_NoteTexture(name, word);
        Check(!PcFieldFences_Resolve(again, 4, textures, palettes, version) && !memcmp(again, v, sizeof(v)),
              "a frame shown twice is not changed twice", kind->name);

        SetColors(12);
        PcGxVertex other = before[0];
        PcFieldFences_NoteTexture(name, word);
        Check(PcFieldFences_Resolve(&other, 1, textures, palettes, ++version), "new colours are drawn", kind->name);
        bool differs = false;
        for (int x = 0; x < width * kind->across; x++)
            for (int y = 0; y < height * kind->down; y++)
                differs |= Drawn(&other, x, y) != Drawn(&v[0], x, y);
        Check(differs, "in those colours", kind->name);
    }
    if (!failures)
        puts("field fences: ok");
    return failures != 0;
}
