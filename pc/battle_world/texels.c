// The pictures in a battle's copy of the texture memory, read as the renderer reads them (shaders/gx_texture.glsl).
#include "shapes.h"
#include <SDL3/SDL.h>
#include <stdlib.h>

u32 PcBwTexels_Bits(u32 texture) {
    static const u8 bits[8] = { 0, 8, 2, 4, 8, 2, 8, 16 };
    return bits[(texture >> 26) & 7];
}

u32 PcBwTexels_Bytes(u32 texture) {
    return (u32)(PcBwTexels_Width(texture) * PcBwTexels_Height(texture)) * PcBwTexels_Bits(texture) / 8;
}

static int Coordinate(int at, int size, bool repeats, bool turns) {
    if (!repeats)
        return SDL_clamp(at, 0, size - 1);
    int within = at & (size - 1);
    return turns && (at & size) ? size - 1 - within : within;
}

// Where a compressed picture's second part lies
static u32 Second(u32 address) {
    return 131072 + ((address & 131071) >> 1) + ((address & 262144) >> 2);
}

static u32 Value(const PcBwSnapshot *snapshot, u32 texture, int x, int y) {
    u32 bits = PcBwTexels_Bits(texture), at = (u32)(y * PcBwTexels_Width(texture) + x) * bits;
    return (snapshot->textures[((texture & 0xffff) * 8 + at / 8) % PC_GX_TEX_BYTES] >> (at & 7)) & ((1u << SDL_min(bits, 8u)) - 1);
}

u32 PcBwTexels_Colour(const PcBwSnapshot *snapshot, u32 texture, int x, int y) {
    const u32 format = (texture >> 26) & 7;
    const u32 value = Value(snapshot, texture, Coordinate(x, PcBwTexels_Width(texture), texture & 1u << 16, texture & 1u << 18),
                            Coordinate(y, PcBwTexels_Height(texture), texture & 1u << 17, texture & 1u << 19));
    return format == 1 ? value & 31 : format == 6 ? value & 7 : value;
}

u32 PcBwTexels_Alpha(const PcBwSnapshot *snapshot, u32 texture, int x, int y) {
    u32 format = (texture >> 26) & 7, base = (texture & 0xffff) * 8;
    if (!format)
        return 255;
    int width = PcBwTexels_Width(texture);
    x = Coordinate(x, width, texture & 1u << 16, texture & 1u << 18);
    y = Coordinate(y, PcBwTexels_Height(texture), texture & 1u << 17, texture & 1u << 19);
    if (format == 5) {
        u32 block = base + (u32)(y / 4 * (width / 4) + x / 4) * 4;
        bool clear = ((snapshot->textures[(block + (y & 3)) % PC_GX_TEX_BYTES] >> ((x & 3) * 2)) & 3) == 3;
        return clear && !(snapshot->textures[(Second(block) + 1) % PC_GX_TEX_BYTES] & 0x80) ? 0 : 255;
    }
    if (format == 7)
        return snapshot->textures[(base + (u32)(y * width + x) * 2 + 1) % PC_GX_TEX_BYTES] & 0x80 ? 255 : 0;
    u32 value = Value(snapshot, texture, x, y);
    return format == 1 ? (value >> 5) * 255 / 7 : format == 6 ? (value >> 3) * 255 / 31 : value || !(texture & 1u << 29) ? 255 : 0;
}

bool PcBwTexels_Room(const PcBwSnapshot *snapshot, u32 from, u32 bytes, u32 *address) {
    enum { UNIT = 8, UNITS = PC_GX_TEX_BYTES / UNIT };
    bool *used = SDL_calloc(UNITS, sizeof(*used));
    if (!used)
        return false;
    u32 last = 0;
    // The map's by their names too: what is being rebuilt has no vertices for a while
    const u32 triangles = (snapshot->vertexCount + 2) / 3;
    for (u32 i = 0; i < triangles + snapshot->textureNameCount; i++) {
        u32 texture = i < triangles ? snapshot->vertices[i * 3].texture : snapshot->textureNames[i - triangles].texture;
        if (texture == last || !PcBwTexels_Bits(texture))
            continue;
        last = texture;
        u32 base = texture & 0xffff, units = PcBwTexels_Bytes(texture) / UNIT;
        for (u32 unit = 0; unit < units; unit++)
            used[(base + unit) % UNITS] = true;
        if (((texture >> 26) & 7) == 5)
            for (u32 unit = 0; unit <= units / 2; unit++)
                used[(Second(base * UNIT) / UNIT + unit) % UNITS] = true;
    }
    u32 need = (bytes + UNIT - 1) / UNIT, run = 0, unit = (from + UNIT - 1) / UNIT;
    while (unit < UNITS && run < need)
        run = used[unit++] ? 0 : run + 1;
    SDL_free(used);
    *address = (unit - run) * UNIT;
    return run == need;
}

u32 PcBwTexels_CutOut(PcBwSnapshot *snapshot, u32 texture, u32 palette) {
    u32 format = (texture >> 26) & 7, address;
    int width = PcBwTexels_Width(texture), height = PcBwTexels_Height(texture);
    if ((format != 1 && format != 6) || !PcBwTexels_Room(snapshot, 0, (u32)(width * height), &address))
        return 0;
    // A byte for each texel, whose first colour is the clear one; what had that colour takes the nearest other
    u32 colours = format == 1 ? 32 : 8, instead = 1;
    int least = 1 << 30;
    for (u32 i = 1; i < colours; i++) {
        const u8 *entry = snapshot->palettes + (palette & 0xffff) * 16 % PC_GX_PLTT_BYTES;
        u32 a = entry[0] | entry[1] << 8, b = entry[i * 2] | entry[i * 2 + 1] << 8;
        int apart = 0;
        for (int shift = 0; shift < 15; shift += 5)
            apart += abs((int)((a >> shift) & 31) - (int)((b >> shift) & 31));
        if (apart < least) {
            least = apart;
            instead = i;
        }
    }
    for (int y = 0; y < height; y++)
        for (int x = 0; x < width; x++) {
            u32 colour = Value(snapshot, texture, x, y) & (colours - 1);
            bool solid = PcBwTexels_Alpha(snapshot, texture & ~0xf0000u, x, y) >= 128;
            snapshot->textures[address + (u32)(y * width + x)] = (u8)(solid ? colour ? colour : instead : 0);
        }
    return (texture & 0x03ff0000) | address / 8 | 4u << 26 | 1u << 29;
}
