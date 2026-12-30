#include "texture_detail.h"
#include "fence_depth.h"
#include "field_fences.h"
#include "field_stairs.h"
#include "nnsys/g3d.h"
#include <SDL3/SDL.h>
#include <stdlib.h>

bool PcTextureDetail_Enabled(void) {
    static int enabled = -1;
    if (enabled < 0) {
        const char *value = SDL_getenv("POKEBW2_TEXTURE_DETAIL");
        enabled = value && SDL_atoi(value) == 1;
    }
    return enabled;
}

// What waits in the geometry buffer belongs to whatever was drawn before the mark moved
static void Mark(bool scenery) {
    if (!PcTextureDetail_Enabled())
        return;
    NNS_G3dGeFlushBuffer();
    PcGx.scenery_mark = scenery ? 1u << 31 : 0;
}

void PcTextureDetail_DispatchDraw(NNSG3dRenderObj *object) {
    PcFieldFences_Note(object->resMdl);
    Mark(true);
    const u32 fences = PcFenceDepth_Begin();
    const u32 stairs = PcFieldStairs_Begin();
    GFL_G3DSysDispatchDraw(object);
    // The stairs first: it takes triangles out of what the fences then look through
    PcFieldStairs_End(stairs);
    PcFenceDepth_End(fences);
    Mark(false);
}

void PcTextureDetail_DrawObj(G3DActor *object, const SRTMatrix *matrix) {
    Mark(true);
    GFL_G3DSysDrawObj(object, matrix);
    Mark(false);
}

BOOL PcTextureDetail_DrawObjBBoxCull(G3DActor *object, SRTMatrix *matrix) {
    Mark(true);
    BOOL visible = GFL_G3DSysDrawObjBBoxCull(object, matrix);
    Mark(false);
    return visible;
}

// Copies are four times as wide and tall; a side longer than the largest is left as it is
enum { SCALE = 4, LARGEST = 256 };

static int Channel(u32 color, int channel) {
    return (int)((color >> (channel * 8)) & 255);
}

// How unlike two texels are: the eye minds brightness most
static int Unlike(u32 a, u32 b) {
    int red = Channel(a, 0) - Channel(b, 0), green = Channel(a, 1) - Channel(b, 1), blue = Channel(a, 2) - Channel(b, 2);
    int luma = (red * 77 + green * 150 + blue * 29) / 256;
    return 2 * abs(luma) + abs(red - luma) / 2 + abs(blue - luma) / 2 + 2 * abs(Channel(a, 3) - Channel(b, 3));
}

static int Wrap(int at, int size, bool repeat, bool mirror) {
    if (!repeat)
        return SDL_clamp(at, 0, size - 1);
    int wrapped = at & (size - 1);
    return mirror && (at & size) ? size - 1 - wrapped : wrapped;
}

// Weights are of 16
static u32 Mix(u32 a, u32 b, u32 c, u32 d, int wa, int wb, int wc, int wd) {
    u32 out = 0;
    for (int i = 0; i < 4; i++)
        out |= (u32)((Channel(a, i) * wa + Channel(b, i) * wb + Channel(c, i) * wc + Channel(d, i) * wd + 8) >> 4) << (i * 8);
    return out;
}

// Each texel becomes four. A quarter lies between its texel P, the neighbours H and V beside it and D across the
// corner. Where the picture runs from H to V, the corner of P is cut off and takes their colour; where it runs from P
// to D the quarter is of those two; otherwise it stays P's where the neighbours are clearly another colour, and is
// blended evenly where they are only another shade. Which way it runs is judged from the sixteen texels round the
// corner, as a line is longer than one step of it.
void PcTextureDetail_Double(const u32 *from, int w, int h, const bool repeat[2], const bool mirror[2], u32 *to) {
    // The picture with two more texels on every side, as it goes on there
    static u32 padded[(2 * LARGEST + 4) * (2 * LARGEST + 4)];
    const int pitch = w + 4;
    for (int y = -2; y < h + 2; y++) {
        const u32 *row = from + Wrap(y, h, repeat[1], mirror[1]) * w;
        for (int x = -2; x < w + 2; x++)
            padded[(y + 2) * pitch + x + 2] = row[Wrap(x, w, repeat[0], mirror[0])];
    }
    for (int y = 0; y < h; y++) {
        for (int x = 0; x < w; x++) {
            const u32 *here = padded + (y + 2) * pitch + x + 2;
            u32 *out = to + 2 * y * 2 * w + 2 * x;
            if (here[-1] == *here && here[1] == *here && here[-pitch] == *here && here[pitch] == *here) {
                out[0] = out[1] = out[2 * w] = out[2 * w + 1] = *here;
                continue;
            }
            for (int quarter = 0; quarter < 4; quarter++) {
                const int sx = quarter & 1 ? 1 : -1, sy = quarter & 2 ? pitch : -pitch;
#define AT(i, j) here[(j) * sy + (i) * sx]
                const u32 p = AT(0, 0), across = AT(1, 0), down = AT(0, 1), corner = AT(1, 1);
                // Texels along each diagonal that differ, the cell's own counting most
                const int falling = 4 * Unlike(p, corner) + Unlike(AT(-1, 0), down) + Unlike(down, AT(1, 2)) +
                                    Unlike(AT(0, -1), across) + Unlike(across, AT(2, 1));
                const int rising = 4 * Unlike(across, down) + Unlike(AT(2, 0), corner) + Unlike(corner, AT(0, 2)) +
                                   Unlike(AT(1, -1), p) + Unlike(p, AT(-1, 1));
#undef AT
                const int contrast = SDL_max(Unlike(p, across), Unlike(p, down));
                u32 color;
                if (rising * 4 < falling * 3 && contrast > 16)
                    color = Mix(p, across, down, corner, 8, 4, 4, 0);
                else if (falling * 4 < rising * 3 && contrast > 16)
                    color = Mix(p, across, down, corner, 12, 0, 0, 4);
                else {
                    // From an even blend at a contrast of 20 to none at 60
                    const int kept = SDL_clamp((contrast - 20) / 5, 0, 8);
                    const u32 even = Mix(p, across, down, corner, 9, 3, 3, 1);
                    color = Mix(even, p, 0, 0, 16 - 2 * kept, 2 * kept, 0, 0);
                }
                out[(quarter >> 1) * 2 * w + (quarter & 1)] = color;
            }
        }
    }
}

// A texture as the console would show it, 8 bits a channel (the formats as gx.frag reads them)
static u32 Color5(u32 value) {
    u32 out = 0;
    for (int i = 0; i < 3; i++)
        out |= (((value >> (5 * i)) & 31) * 255 + 15) / 31 << (8 * i);
    return out;
}

static u32 PaletteColor(const u8 *palettes, u32 address) {
    return address + 1 < PC_GX_PLTT_BYTES ? Color5(palettes[address] | palettes[address + 1] << 8) : 0xff00ff;
}

typedef struct {
    int width, height;
    u32 format, base, palette;
    bool repeat[2], mirror[2], clear;
} Picture;

static Picture Read(u32 texture, u32 palette) {
    const u32 format = (texture >> 26) & 7;
    return (Picture){ .width = 8 << ((texture >> 20) & 7),
                      .height = 8 << ((texture >> 23) & 7),
                      .format = format,
                      .base = (texture & 0xffff) * 8,
                      .palette = (palette & 0xffff) * (format == 2 ? 8 : 16),
                      .repeat = { (texture >> 16) & 1, (texture >> 17) & 1 },
                      .mirror = { (texture >> 18) & 1, (texture >> 19) & 1 },
                      .clear = (texture >> 29) & 1 };
}

static u32 Byte(const u8 *textures, u32 address) {
    return textures[address & (PC_GX_TEX_BYTES - 1)];
}

static u32 BlockControl(const u8 *textures, u32 address) {
    const u32 at = 0x20000 + ((address & 0x1ffff) >> 1) + ((address & 0x40000) >> 2);
    return Byte(textures, at) | Byte(textures, at + 1) << 8;
}

static u32 Texel(const Picture *p, const u8 *textures, const u8 *palettes, int x, int y) {
    const u32 offset = (u32)(y * p->width + x);
    switch (p->format) {
    case 1:
    case 6: {
        const u32 value = Byte(textures, p->base + offset), index = value & (p->format == 1 ? 31 : 7);
        const u32 alpha = p->format == 1 ? (value >> 5) * 255 / 7 : (value >> 3) * 255 / 31;
        return PaletteColor(palettes, p->palette + index * 2) | alpha << 24;
    }
    case 2:
    case 3:
    case 4: {
        const u32 bits = 1u << (p->format - 1);
        const u32 index = Byte(textures, p->base + offset * bits / 8) >> ((offset * bits) & 7) & ((1u << bits) - 1);
        return PaletteColor(palettes, p->palette + index * 2) | (index || !p->clear ? 0xff000000 : 0);
    }
    case 5: {
        const u32 address = p->base + (u32)((y / 4) * (p->width / 4) + x / 4) * 4;
        const u32 index = Byte(textures, address + (y & 3)) >> ((x & 3) * 2) & 3;
        const u32 control = BlockControl(textures, address), mode = control >> 14;
        const u32 colors = p->palette + (control & 0x3fff) * 4;
        const u32 first = PaletteColor(palettes, colors), second = PaletteColor(palettes, colors + 2);
        if (mode < 2 && index == 3)
            return 0;
        if (mode == 1 && index == 2)
            return Mix(first, second, 0, 0, 8, 8, 0, 0) | 0xff000000;
        if (mode == 3 && index >= 2)
            return Mix(first, second, 0, 0, index == 2 ? 10 : 6, index == 2 ? 6 : 10, 0, 0) | 0xff000000;
        return PaletteColor(palettes, colors + index * 2) | 0xff000000;
    }
    default: {
        const u32 value = Byte(textures, p->base + offset * 2) | Byte(textures, p->base + offset * 2 + 1) << 8;
        return Color5(value) | (value & 0x8000 ? 0xff000000 : 0);
    }
    }
}

// Clear texels take the colour of what is beside them, so that nothing foreign is blended into an edge
static void FillClear(u32 *pixels, u32 *scratch, const Picture *p) {
    for (int pass = 0; pass < 4; pass++) {
        SDL_memcpy(scratch, pixels, (size_t)(p->width * p->height) * sizeof(*pixels));
        for (int y = 0; y < p->height; y++) {
            for (int x = 0; x < p->width; x++) {
                if (scratch[y * p->width + x] >> 24)
                    continue;
                int sum[3] = { 0 }, count = 0;
                for (int j = -1; j <= 1; j++)
                    for (int i = -1; i <= 1; i++) {
                        const u32 beside = scratch[Wrap(y + j, p->height, p->repeat[1], p->mirror[1]) * p->width +
                                                   Wrap(x + i, p->width, p->repeat[0], p->mirror[0])];
                        if (!(beside >> 24))
                            continue;
                        for (int c = 0; c < 3; c++)
                            sum[c] += Channel(beside, c);
                        count++;
                    }
                // Alpha 1 of 255 marks a filled texel for the next pass; it is taken off below
                if (count)
                    pixels[y * p->width + x] = (u32)(sum[0] / count) | (u32)(sum[1] / count) << 8 | (u32)(sum[2] / count) << 16 | 1u << 24;
            }
        }
    }
    for (int i = 0; i < p->width * p->height; i++)
        if (pixels[i] >> 24 == 1)
            pixels[i] &= 0xffffff;
}

// The next smaller version: four texels to one, the colours counted by how much of them is there
static void Halve(const u32 *from, int w, int h, u32 *to) {
    const int nw = SDL_max(w / 2, 1), nh = SDL_max(h / 2, 1);
    for (int y = 0; y < nh; y++) {
        for (int x = 0; x < nw; x++) {
            int sum[3] = { 0 }, plain[3] = { 0 }, alpha = 0;
            for (int i = 0; i < 4; i++) {
                const u32 color = from[SDL_min(2 * y + i / 2, h - 1) * w + SDL_min(2 * x + (i & 1), w - 1)];
                const int a = Channel(color, 3);
                for (int c = 0; c < 3; c++) {
                    sum[c] += Channel(color, c) * a;
                    plain[c] += Channel(color, c);
                }
                alpha += a;
            }
            u32 out = (u32)((alpha + 2) / 4) << 24;
            for (int c = 0; c < 3; c++)
                out |= (u32)(alpha ? sum[c] / alpha : plain[c] / 4) << (8 * c);
            to[y * nw + x] = out;
        }
    }
}

// Cut-out shapes are drawn where alpha passes a half. Averaged, a thin fence or leaf falls under it and vanishes with
// distance, so each smaller version's alpha is scaled until as much of it shows as of the full size.
static float Shown(const u32 *pixels, int count, float scale) {
    int shown = 0;
    for (int i = 0; i < count; i++)
        shown += (float)(pixels[i] >> 24) * scale >= 127.5f;
    return (float)shown / (float)count;
}

static void KeepShown(u32 *pixels, int count, float wanted) {
    float low = 0.25f, high = 4;
    for (int step = 0; step < 8; step++) {
        const float middle = (low + high) / 2;
        if (Shown(pixels, count, middle) < wanted)
            low = middle;
        else
            high = middle;
    }
    for (int i = 0; i < count; i++) {
        const u32 alpha = (u32)SDL_min((float)(pixels[i] >> 24) * high, 255.0f);
        pixels[i] = (pixels[i] & 0xffffff) | alpha << 24;
    }
}

static u32 CopyTexels(int width, int height) {
    u32 total = 0;
    for (int w = width * SCALE, h = height * SCALE;; w = SDL_max(w / 2, 1), h = SDL_max(h / 2, 1)) {
        total += (u32)(w * h);
        if (w == 1 && h == 1)
            return total;
    }
}

void PcTextureDetail_Read(u32 texture, u32 palette, const u8 *textures, const u8 *palettes, u32 *out) {
    const Picture picture = Read(texture, palette);
    for (int y = 0; y < picture.height; y++)
        for (int x = 0; x < picture.width; x++)
            *out++ = Texel(&picture, textures, palettes, x, y);
}

// The copy and, after it, every smaller version down to one texel
static void MakeCopy(const Picture *p, const u8 *textures, const u8 *palettes, u32 *out) {
    static u32 small[LARGEST * LARGEST], middle[4 * LARGEST * LARGEST];
    bool cut = false;
    for (int y = 0; y < p->height; y++)
        for (int x = 0; x < p->width; x++) {
            const u32 texel = small[y * p->width + x] = Texel(p, textures, palettes, x, y);
            cut |= !(texel >> 24);
        }
    if (cut)
        FillClear(small, middle, p);
    PcTextureDetail_Double(small, p->width, p->height, p->repeat, p->mirror, middle);
    PcTextureDetail_Double(middle, 2 * p->width, 2 * p->height, p->repeat, p->mirror, out);
    int w = p->width * SCALE, h = p->height * SCALE;
    const bool solid = p->format != 1 && p->format != 6;
    const float shown = cut && solid ? Shown(out, w * h, 1) : 1;
    while (w > 1 || h > 1) {
        u32 *next = out + w * h;
        Halve(out, w, h, next);
        w = SDL_max(w / 2, 1);
        h = SDL_max(h / 2, 1);
        if (shown < 1)
            KeepShown(next, w * h, shown);
        out = next;
    }
}

// Everything a copy is made from, so that a copy outlives the place its texture had and an animated palette finds
// the copies of its earlier turns
static u64 Hash(u64 hash, const u8 *bytes, u32 count) {
    for (; count >= 8; count -= 8, bytes += 8) {
        u64 word;
        SDL_memcpy(&word, bytes, 8);
        hash = (hash ^ word) * 0x9e3779b97f4a7c15ull;
        hash ^= hash >> 32;
    }
    for (; count; count--, bytes++)
        hash = (hash ^ *bytes) * 0x100000001b3ull;
    return hash;
}

static u64 ContentHash(const Picture *p, u32 texture, const u8 *textures, const u8 *palettes) {
    static const u8 bits[8] = { 0, 8, 2, 4, 8, 2, 8, 16 };
    static const u16 colors[8] = { 0, 32, 4, 16, 256, 0, 8, 0 };
    const u32 texels = (u32)(p->width * p->height), bytes = texels * bits[p->format] / 8;
    u64 hash = (texture >> 16) & 0x3fff;
    if (p->base + bytes > PC_GX_TEX_BYTES)
        return 0;
    hash = Hash(hash, textures + p->base, bytes);
    u32 used = colors[p->format] * 2u;
    if (p->format == 5) {
        const u32 control = 0x20000 + ((p->base & 0x1ffff) >> 1) + ((p->base & 0x40000) >> 2);
        hash = Hash(hash, textures + control, texels / 8);
        for (u32 block = 0; block < texels / 16; block++)
            used = SDL_max(used, (BlockControl(textures, p->base + block * 4) & 0x3fff) * 4 + 8);
    }
    if (p->palette < PC_GX_PLTT_BYTES)
        hash = Hash(hash, palettes + p->palette, SDL_min(used, PC_GX_PLTT_BYTES - p->palette));
    return hash ? hash : 1;
}

u64 PcTextureDetail_Hash(u32 texture, u32 palette, const u8 *textures, const u8 *palettes) {
    const Picture picture = Read(texture, palette);
    return ContentHash(&picture, texture, textures, palettes);
}

// Copies are laid one after another in a buffer that grows as they come; at its largest it starts afresh. Block 0 stays
// empty: a place of 0 means no copy.
enum { SLOTS = 4096, FIRST_BLOCKS = 1024, MOST_BLOCKS = 16384, AFRESH_FRAMES = 300 };
typedef struct {
    u64 hash;
    u32 block;
} Copy;
typedef struct {
    u32 texture, palette, block;
} Place;
typedef struct {
    Copy copies[SLOTS];
    Place places[SLOTS];
    u32 copyCount, placeCount;
    u64 version;
    // Frames since it last started afresh
    u32 age;
    // Blocks laid out, and how many of them the GPU has; the rest wait in pending
    u32 used, sent, pendingBlocks;
    u32 *pending;
    SDL_GPUBuffer *buffer;
    u32 bufferBlocks;
} Set;
static Set sets[PC_TEXTURE_DETAIL_SETS];

static void Restart(Set *set) {
    SDL_zeroa(set->copies);
    SDL_zeroa(set->places);
    set->copyCount = set->placeCount = 0;
    set->used = set->sent = 1;
    set->age = 0;
}

// Room for a copy of so many blocks, or NULL
static u32 *Room(Set *set, u32 blocks) {
    if (set->used + blocks > MOST_BLOCKS || set->copyCount > SLOTS * 3 / 4)
        return NULL;
    const u32 waiting = set->used - set->sent;
    if (waiting + blocks > set->pendingBlocks) {
        const u32 wanted = SDL_max(waiting + blocks, set->pendingBlocks * 2);
        u32 *grown = SDL_realloc(set->pending, (size_t)wanted * PC_TEXTURE_DETAIL_BLOCK * sizeof(u32));
        if (!grown)
            return NULL;
        set->pending = grown;
        set->pendingBlocks = wanted;
    }
    set->used += blocks;
    return set->pending + (size_t)waiting * PC_TEXTURE_DETAIL_BLOCK;
}

static u32 FindBlock(Set *set, u32 texture, u32 palette, const u8 *textures, const u8 *palettes, bool *full) {
    u32 at = (texture * 0x9e3779b1u ^ palette * 0x85ebca6bu) >> 20;
    for (; set->places[at].texture; at = (at + 1) % SLOTS)
        if (set->places[at].texture == texture && set->places[at].palette == palette)
            return set->places[at].block;
    const Picture picture = Read(texture, palette);
    u64 hash = 0;
    if (picture.format && picture.width <= LARGEST && picture.height <= LARGEST)
        hash = ContentHash(&picture, texture, textures, palettes);
    u32 block = 0;
    if (hash) {
        u32 slot = (u32)(hash >> 40) % SLOTS;
        while (set->copies[slot].hash && set->copies[slot].hash != hash)
            slot = (slot + 1) % SLOTS;
        if (!set->copies[slot].hash) {
            const u32 texels = CopyTexels(picture.width, picture.height);
            u32 *room = Room(set, (texels + PC_TEXTURE_DETAIL_BLOCK - 1) / PC_TEXTURE_DETAIL_BLOCK);
            if (!room) {
                *full = true;
                return 0;
            }
            MakeCopy(&picture, textures, palettes, room);
            const u32 first = set->sent + (u32)((room - set->pending) / PC_TEXTURE_DETAIL_BLOCK);
            set->copies[slot] = (Copy){ hash, first };
            set->copyCount++;
        }
        block = set->copies[slot].block;
    }
    if (set->placeCount < SLOTS * 3 / 4) {
        set->places[at] = (Place){ texture, palette, block };
        set->placeCount++;
    }
    return block;
}

void PcTextureDetail_Resolve(unsigned which, PcGxVertex *vertices, u32 count, const u8 *textures, const u8 *palettes,
                             u64 version) {
    if (!PcTextureDetail_Enabled())
        return;
    Set *set = &sets[which];
    if (!set->used)
        Restart(set);
    if (set->version != version) {
        SDL_zeroa(set->places);
        set->placeCount = 0;
        set->version = version;
    }
    set->age++;
    u32 texture = 0, palette = 0, block = 0;
    for (u32 i = 0; i < count; i++) {
        PcGxVertex *v = &vertices[i];
        if (!(v->palette & 1u << 31))
            continue;
        if (v->texture != texture || (v->palette & 0xffff) != palette) {
            texture = v->texture;
            palette = v->palette & 0xffff;
            bool full = false;
            block = FindBlock(set, texture, palette, textures, palettes, &full);
            // What finds no room is drawn from the game's own texture. Starting afresh makes room, but not again at
            // once: then one frame wants more than there is, and would make every copy anew each time
            if (full && set->age > AFRESH_FRAMES) {
                Restart(set);
                texture = 0;
                i = (u32)-1;
                continue;
            }
        }
        v->palette = 1u << 31 | block << 16 | palette;
    }
}

static bool Grow(SDL_GPUDevice *device, SDL_GPUCopyPass *copy, Set *set) {
    if (set->bufferBlocks >= set->used && set->buffer)
        return true;
    u32 blocks = set->bufferBlocks ? set->bufferBlocks : FIRST_BLOCKS;
    while (blocks < set->used)
        blocks *= 2;
    SDL_GPUBufferCreateInfo info = { .usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,
                                     .size = blocks * PC_TEXTURE_DETAIL_BLOCK * sizeof(u32) };
    SDL_GPUBuffer *grown = SDL_CreateGPUBuffer(device, &info);
    if (!grown)
        return false;
    if (set->buffer) {
        if (set->sent > 1) {
            SDL_GPUBufferLocation from = { .buffer = set->buffer }, to = { .buffer = grown };
            SDL_CopyGPUBufferToBuffer(copy, &from, &to, set->sent * PC_TEXTURE_DETAIL_BLOCK * sizeof(u32), false);
        }
        SDL_ReleaseGPUBuffer(device, set->buffer);
    }
    set->buffer = grown;
    set->bufferBlocks = blocks;
    return true;
}

void PcTextureDetail_Upload(SDL_GPUDevice *device, SDL_GPUCopyPass *copy, unsigned which) {
    Set *set = &sets[which];
    if (!PcTextureDetail_Enabled() || set->used <= set->sent)
        return;
    const u32 bytes = (set->used - set->sent) * PC_TEXTURE_DETAIL_BLOCK * (u32)sizeof(u32);
    SDL_GPUTransferBufferCreateInfo info = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes };
    SDL_GPUTransferBuffer *transfer = Grow(device, copy, set) ? SDL_CreateGPUTransferBuffer(device, &info) : NULL;
    void *mapped = transfer ? SDL_MapGPUTransferBuffer(device, transfer, false) : NULL;
    if (mapped) {
        SDL_memcpy(mapped, set->pending, bytes);
        SDL_UnmapGPUTransferBuffer(device, transfer);
        SDL_GPUTransferBufferLocation from = { .transfer_buffer = transfer };
        SDL_GPUBufferRegion to = { .buffer = set->buffer, .offset = set->sent * PC_TEXTURE_DETAIL_BLOCK * (u32)sizeof(u32), .size = bytes };
        // Copies already in use are not written over, unless the set starts afresh: then in a buffer no frame reads
        SDL_UploadToGPUBuffer(copy, &from, &to, set->sent == 1);
        set->sent = set->used;
    } else {
        Restart(set);
    }
    if (transfer)
        SDL_ReleaseGPUTransferBuffer(device, transfer);
    // Most copies are made as a map loads: the room they waited in is given back
    SDL_free(set->pending);
    set->pending = NULL;
    set->pendingBlocks = 0;
}

void PcTextureDetail_Bind(SDL_GPUDevice *device, SDL_GPURenderPass *pass, unsigned which) {
    if (!PcTextureDetail_Enabled())
        return;
    Set *set = &sets[which];
    if (!set->buffer) {
        // Nothing drawn yet reads it, but the shader's binding has to hold a buffer
        SDL_GPUBufferCreateInfo info = { .usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, .size = 4096 };
        set->buffer = SDL_CreateGPUBuffer(device, &info);
    }
    SDL_BindGPUFragmentStorageBuffers(pass, 6, &set->buffer, 1);
}

void PcTextureDetail_Destroy(SDL_GPUDevice *device) {
    for (unsigned i = 0; i < PC_TEXTURE_DETAIL_SETS; i++) {
        if (sets[i].buffer)
            SDL_ReleaseGPUBuffer(device, sets[i].buffer);
        SDL_free(sets[i].pending);
        SDL_zero(sets[i]);
    }
}
