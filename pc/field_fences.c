#include "field_fences.h"
#include "fence_depth.h"
#include "field_stairs.h"
#include "texture_detail.h"
#include <SDL3/SDL.h>
#include <limits.h>
#include <stdlib.h>

// A texture's place, size and format in its word, without how it repeats
enum { TEXTURE_BITS = 0x3ff0ffff };
enum { NOTES = 64 };

u8 PcFieldFenceTextures[PC_FIELD_FENCES_TEX_BYTES];
u16 PcFieldFencePalettes[PC_FIELD_FENCES_PLTT_BYTES / 2];

typedef struct {
    u32 texture;
    const PcFenceKind *kind;
} Note;
static Note notes[NOTES];
static u32 noteCount;

// A drawing, and what tells the game's picture it was made from (PcTextureDetail_Hash)
typedef struct {
    const PcFenceKind *kind;
    u64 from;
    // Its word: place, size and format
    u32 texture;
} Drawing;
static Drawing drawings[PC_FIELD_FENCES_SLOTS];
static u32 drawingCount;

// What was found for a texture with a palette, as long as neither memory changes
typedef struct {
    u32 texture, palette;
    int slot;
} Place;
static Place places[NOTES];
static u32 placeCount;
static u64 placesVersion;

static bool Enabled(void) {
    static int enabled = -1;
    if (enabled < 0) {
        const char *value = SDL_getenv("POKEBW2_FIELD_FENCES");
        enabled = !value || SDL_atoi(value) != 0;
    }
    return enabled;
}

void PcFieldFences_NoteTexture(const char name[16], u32 texture) {
    if (!(texture >> 26 & 7))
        return;
    for (u32 i = 0; i < PC_FENCE_KINDS; i++) {
        const PcFenceKind *kind = &PcFenceKinds[i];
        if (SDL_strncmp(name, kind->name, 16))
            continue;
        texture &= TEXTURE_BITS;
        for (u32 n = 0; n < noteCount; n++)
            if (notes[n].texture == texture)
                return;
        if (noteCount < NOTES && 8 << (texture >> 20 & 7) == kind->width && 8 << (texture >> 23 & 7) == kind->height)
            notes[noteCount++] = (Note){ texture, kind };
        return;
    }
}

void PcFieldFences_Note(const NNSG3dResMdl *model) {
    if (!model)
        return;
    const bool lattices = Enabled();
    const NNSG3dResMat *materials = NNS_G3dGetMat(model);
    const NNSG3dResDict *names = (const NNSG3dResDict *)((const u8 *)materials + materials->ofsDictTexToMatList);
    for (u32 i = 0; i < names->numEntry; i++) {
        const NNSG3dResDictTexToMatIdxData *users = NNS_G3dGetResDataByIdx(names, i);
        if (!users->numIdx)
            continue;
        const char *name = NNS_G3dGetResNameByIdx(names, i)->name;
        const u32 texture = NNS_G3dGetMatDataByIdx(materials, ((const u8 *)materials + users->offset)[0])->texImageParam;
        if (lattices)
            PcFieldFences_NoteTexture(name, texture);
        PcFenceDepth_NoteTexture(name, texture);
        PcFieldStairs_NoteTexture(name, texture);
    }
}

static u32 Log2(u32 size) {
    u32 log = 0;
    while (size >> (log + 1))
        log++;
    return log;
}

static u32 Nearest(const u16 *colors, u32 first, u16 color) {
    u32 best = first;
    int least = INT_MAX;
    for (u32 i = first; i < PC_FENCE_COLORS; i++) {
        int apart = 0;
        for (int shift = 0; shift < 15; shift += 5)
            apart += abs((colors[i] >> shift & 31) - (color >> shift & 31));
        if (apart < least) {
            least = apart;
            best = i;
        }
    }
    return best;
}

// Keeps a drawing in a slot with the colours it uses. With shades of alpha it is of the format that has eight of them,
// without, of the one whose first colour is clear.
static void Store(u32 slot, const PcFenceKind *kind, const u32 *pixels) {
    const u32 width = kind->width * kind->across, height = kind->height * kind->down, texels = width * height;
    u8 *out = PcFieldFenceTextures + slot * PC_FENCE_MOST_TEXELS;
    u16 *colors = PcFieldFencePalettes + slot * PC_FENCE_COLORS;
    bool shades = false;
    for (u32 i = 0; i < texels; i++)
        shades |= pixels[i] >> 24 && pixels[i] >> 24 < 255;
    u32 used = shades ? 0 : 1;
    for (u32 i = 0; i < texels; i++) {
        const u32 pixel = pixels[i], alpha = pixel >> 24;
        out[i] = 0;
        if (!alpha)
            continue;
        const u16 color = (u16)((pixel >> 3 & 31) | (pixel >> 11 & 31) << 5 | (pixel >> 19 & 31) << 10);
        u32 index = shades ? 0 : 1;
        while (index < used && colors[index] != color)
            index++;
        if (index == PC_FENCE_COLORS)
            index = Nearest(colors, shades ? 0 : 1, color);
        else if (index == used)
            colors[used++] = color;
        out[i] = (u8)(shades ? index | (alpha * 7 + 127) / 255 << 5 : index);
    }
    drawings[slot].texture = slot * PC_FENCE_MOST_TEXELS / 8 | (Log2(width) - 3) << 20 | (Log2(height) - 3) << 23 |
                             (shades ? 1u << 26 : 4u << 26 | 1u << 29);
}

static int FindDrawing(const PcFenceKind *kind, u32 texture, u32 palette, const u8 *textures, const u8 *palettes, bool *changed) {
    static u32 from[16 * 32], to[PC_FENCE_MOST_TEXELS];
    const u64 hash = PcTextureDetail_Hash(texture, palette, textures, palettes);
    for (u32 i = 0; i < drawingCount; i++)
        if (drawings[i].kind == kind && drawings[i].from == hash)
            return (int)i;
    // With no room left the game's own picture stays
    if (drawingCount == PC_FIELD_FENCES_SLOTS)
        return -1;
    PcTextureDetail_Read(texture, palette, textures, palettes, from);
    PcFenceArt_Draw(kind, from, to);
    Store(drawingCount, kind, to);
    drawings[drawingCount].kind = kind;
    drawings[drawingCount].from = hash;
    *changed = true;
    return (int)drawingCount++;
}

static int FindPlace(const Note *note, u32 palette, const u8 *textures, const u8 *palettes, bool *changed) {
    for (u32 i = 0; i < placeCount; i++)
        if (places[i].texture == note->texture && places[i].palette == palette)
            return places[i].slot;
    const int slot = FindDrawing(note->kind, note->texture, palette, textures, palettes, changed);
    if (placeCount < NOTES)
        places[placeCount++] = (Place){ note->texture, palette, slot };
    return slot;
}

bool PcFieldFences_Resolve(PcGxVertex *vertices, u32 count, const u8 *textures, const u8 *palettes, u64 version) {
    if (!noteCount)
        return false;
    bool changed = false;
    if (placesVersion != version) {
        placesVersion = version;
        placeCount = 0;
        // Maps come and go: nearly full, it starts afresh with what this frame shows
        if (drawingCount > PC_FIELD_FENCES_SLOTS - 8)
            drawingCount = 0;
    }
    u32 texture = 0, palette = 0;
    int slot = -1;
    for (u32 i = 0; i < count; i++) {
        PcGxVertex *v = &vertices[i];
        // Not the 2D layers, nor what has a drawing already: a frame can be shown twice
        if (v->polygon & (0xc0000000u | PC_GX_POLYGON_UI | PC_GX_POLYGON_SCENE_SPACE | PC_GX_POLYGON_UI_TEXTURE))
            continue;
        if ((v->texture & TEXTURE_BITS) != texture || (v->palette & 0xffff) != palette) {
            texture = v->texture & TEXTURE_BITS;
            palette = v->palette & 0xffff;
            slot = -1;
            for (u32 n = 0; n < noteCount; n++)
                if (notes[n].texture == texture)
                    slot = FindPlace(&notes[n], palette, textures, palettes, &changed);
        }
        if (slot < 0)
            continue;
        const PcFenceKind *kind = drawings[slot].kind;
        v->texture = (v->texture & ~(u32)TEXTURE_BITS) | drawings[slot].texture;
        v->palette = (u32)slot * PC_FENCE_COLORS * 2 / 16;
        v->polygon |= PC_GX_POLYGON_UI_TEXTURE;
        v->uv[0] *= kind->across;
        v->uv[1] *= kind->down;
    }
    noteCount = 0;
    return changed;
}
