// Tall grass. The field draws it as a flat sheet of leaves a little over the ground, which its high camera takes for
// grass; a battle's low camera sees a mat. Over every square of it that the battle can see stands a bush of separate
// leaves, drawn here by hand and coloured from the sheet's own palette, so that they are the map's green, or its snow,
// in every season. The sheet stays under them. This comes after the place is found, and has no part in finding it.
#include "world.h"
#include <SDL3/SDL.h>
#include <math.h>

// In map units: how far over the ground the sheet may lie, and how far from the battle grass is still stood up; past
// the second distance a leaf bends in fewer places
static const float over = 12, reach = 22 * PC_BW_TILE, fine = 9 * PC_BW_TILE;
// How near a camera's eye, in battle units, no bush may come, and how tall one is taken to be
static const float lens = 3, tall = 10;

// The leaves, tip first: 0 is the darkest of the sheet's colours and 7 the lightest, a dot is clear
enum { LEAF_WIDTH = 8, LEAF_HEIGHT = 16, LEAVES = 3 };
static const char *const drawings[LEAVES][LEAF_HEIGHT] = {
    // A broad leaf, lit on one side of its rib
    { "...0....", "..050...", "..0530..", ".06520..", ".06730..", ".056720.", "0566730.", "0556720.",
      "0566730.", "0456720.", "0455620.", ".045520.", ".044510.", "..04410.", "..0340..", "...030.." },
    // A narrow blade
    { "...0....", "...0....", "..060...", "..060...", "..0720..", "..0620..", ".06720..", ".05620..",
      ".06630..", ".05520..", ".05530..", ".04520..", ".04420..", "..0430..", "..0330..", "...00..." },
    // A leaf whose tip curls to the side
    { "....00..", "...0440.", "..05520.", "..0630..", ".05730..", ".06720..", "056730..", "066720..",
      "056730..", "0456720.", ".045620.", ".044520.", "..04410.", "..03410.", "...0310.", "...000.." },
};

// A bush, from the ground up: rings of leaves round one heart. Angles in degrees: how steeply a leaf leaves the heart
// and how far it has bent down at its tip; its size in map units to a drawn pixel; its light
static const struct {
    int count, drawing;
    float turn, rise, bend, size, light;
} rings[] = {
    { 6, 0, 0, 34, 44, 0.60f, 0.62f },
    { 6, 2, 30, 58, 34, 0.60f, 0.92f },
    { 5, 1, 12, 78, 20, 0.56f, 1.25f },
};

// The leaves' pictures in the colours of one sheet; none where they could not be painted
typedef struct {
    u32 sheetTexture, sheetPalette, texture[LEAVES];
} Kind;
enum { KINDS = 4 };

static u32 Bits(u32 texture) {
    static const u8 bits[8] = { 0, 8, 2, 4, 8, 2, 8, 16 };
    return bits[(texture >> 26) & 7];
}

static u32 Bytes(u32 texture) {
    return (8u << ((texture >> 20) & 7)) * (8u << ((texture >> 23) & 7)) * Bits(texture) / 8;
}

// Room for so many bytes in the battle's own copy of the texture memory, where no picture of the map lies
static bool Room(const PcBwSnapshot *snapshot, u32 bytes, u32 *address) {
    enum { UNIT = 8, UNITS = PC_GX_TEX_BYTES / UNIT };
    bool *used = SDL_calloc(UNITS, sizeof(*used));
    if (!used)
        return false;
    u32 last = 0;
    for (u32 v = 0; v < snapshot->vertexCount; v += 3) {
        u32 texture = snapshot->vertices[v].texture;
        if (texture == last || !Bits(texture))
            continue;
        last = texture;
        u32 base = texture & 0xffff, units = Bytes(texture) / UNIT;
        for (u32 i = 0; i < units; i++)
            used[(base + i) % UNITS] = true;
        // A compressed picture's second part lies apart from its first
        if (((texture >> 26) & 7) == 5) {
            u32 at = base * UNIT, second = 131072 + ((at & 131071) >> 1) + ((at & 262144) >> 2);
            for (u32 i = 0; i <= units / 2; i++)
                used[(second / UNIT + i) % UNITS] = true;
        }
    }
    u32 need = (bytes + UNIT - 1) / UNIT, run = 0, unit = 0;
    while (unit < UNITS && run < need)
        run = used[unit++] ? 0 : run + 1;
    SDL_free(used);
    *address = (unit - run) * UNIT;
    return run == need;
}

// Paints the leaves with the colours a sheet's picture uses, from its darkest to its lightest
static Kind Paint(PcBwSnapshot *snapshot, const PcGxVertex *sheet) {
    u32 texture = sheet->texture, format = (texture >> 26) & 7, bits = Bits(texture), bytes = Bytes(texture);
    Kind kind = { .sheetTexture = texture, .sheetPalette = sheet->palette };
    if (format < 2 || format > 4 || (texture & 0xffff) * 8 + bytes > PC_GX_TEX_BYTES)
        return kind;
    bool uses[256] = { false };
    const u8 *picture = snapshot->textures + (texture & 0xffff) * 8;
    for (u32 i = 0; i < bytes; i++)
        for (u32 shift = 0; shift < 8; shift += bits)
            uses[(picture[i] >> shift) & ((1u << bits) - 1)] = true;
    // Index 0 is the clear one
    u8 ranked[256];
    int light[256], count = 0;
    for (u32 index = 1; index < 1u << bits; index++) {
        u32 at = sheet->palette * (format == 2 ? 8 : 16) + index * 2;
        if (!uses[index] || at + 2 > PC_GX_PLTT_BYTES)
            continue;
        u32 color = snapshot->palettes[at] | snapshot->palettes[at + 1] << 8;
        int bright = 3 * (color & 31) + 6 * ((color >> 5) & 31) + ((color >> 10) & 31), place = count++;
        for (; place && light[place - 1] > bright; place--) {
            light[place] = light[place - 1];
            ranked[place] = ranked[place - 1];
        }
        light[place] = bright;
        ranked[place] = (u8)index;
    }
    u32 size = LEAF_WIDTH * LEAF_HEIGHT * bits / 8, address;
    if (!count || !Room(snapshot, size * LEAVES, &address))
        return kind;
    for (u32 leaf = 0; leaf < LEAVES; leaf++, address += size) {
        u8 *out = snapshot->textures + address;
        SDL_memset(out, 0, size);
        for (u32 i = 0; i < LEAF_WIDTH * LEAF_HEIGHT; i++) {
            char shade = drawings[leaf][i / LEAF_WIDTH][i % LEAF_WIDTH];
            if (shade != '.')
                out[i * bits / 8] |= ranked[((shade - '0') * (count - 1) + 3) / 7] << (i * bits % 8);
        }
        // Eight pixels by sixteen, not repeated, its first colour clear
        kind.texture[leaf] = address / 8 | 1u << 23 | format << 26 | 1u << 29;
    }
    return kind;
}

// Whether a triangle can be the sheet: level, with a picture that has holes in it
static bool Level(const PcGxVertex *t) {
    unsigned format = (t->texture >> 26) & 7;
    if (!format || (!(t->texture & (1u << 29)) && format != 1 && format != 6 && format != 5))
        return false;
    return fmaxf(fmaxf(t[0].clip[1], t[1].clip[1]), t[2].clip[1]) - fminf(fminf(t[0].clip[1], t[1].clip[1]), t[2].clip[1]) <= 3;
}

// The sheet over a point: the highest such triangle there
static const PcGxVertex *Sheet(const PcBwSnapshot *snapshot, float x, float z, float ground) {
    const PcGxVertex *found = NULL;
    float height = ground - 4;
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        if (object->kind == PC_BW_BUILDING || x < object->min[0] || x > object->max[0] || z < object->min[2] || z > object->max[2])
            continue;
        for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3) {
            const PcGxVertex *t = &snapshot->vertices[v];
            if (!Level(t))
                continue;
            float side[3];
            for (int corner = 0; corner < 3; corner++) {
                const float *a = t[corner].clip, *b = t[(corner + 1) % 3].clip;
                side[corner] = (b[0] - a[0]) * (z - a[2]) - (b[2] - a[2]) * (x - a[0]);
            }
            if ((side[0] < 0 || side[1] < 0 || side[2] < 0) && (side[0] > 0 || side[1] > 0 || side[2] > 0))
                continue;
            if (t[0].clip[1] > height && t[0].clip[1] < ground + over) {
                height = t[0].clip[1];
                found = t;
            }
        }
    }
    return found;
}

// Whether a point of the map is over a square of tall grass
static bool Grassy(const PcBwGrid *grid, float x, float z) {
    int column = (int)floorf((x - grid->originX) / PC_BW_TILE), row = (int)floorf((z - grid->originZ) / PC_BW_TILE);
    if (column < 0 || row < 0 || column >= grid->width || row >= grid->depth)
        return false;
    u8 tile = grid->tiles[row * grid->width + column];
    return (tile & PC_BW_TILE_KIND) == PC_BW_FLOOR && (tile & PC_BW_TILE_ENCOUNTER);
}

// The sheets of the bed lie some way over the ground, where they would hide the bushes' lower leaves: they are let
// down onto it, in the order they lay
static void Settle(PcBwSnapshot *snapshot) {
    const PcBwGrid *grid = &snapshot->grid;
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        for (u32 v = object->firstVertex; object->kind != PC_BW_BUILDING && v + 2 < object->firstVertex + object->vertexCount; v += 3) {
            PcGxVertex *t = &snapshot->vertices[v];
            float x = (t[0].clip[0] + t[1].clip[0] + t[2].clip[0]) / 3, z = (t[0].clip[2] + t[1].clip[2] + t[2].clip[2]) / 3;
            if (!Level(t) || !Grassy(grid, x, z))
                continue;
            float ground = PcBwGrid_Height(grid, x, z, 0), lift = t[0].clip[1] - ground;
            if (lift <= 0 || lift >= over)
                continue;
            for (int corner = 0; corner < 3; corner++)
                t[corner].clip[1] = ground + (t[corner].clip[1] - ground) * 0.1f;
        }
    }
}

// A number from 0 to 1 that is always the same for a square and a purpose
static float Chance(int x, int z, u32 purpose) {
    u32 hash = (u32)x * 73856093u ^ (u32)z * 19349663u ^ purpose * 83492791u;
    hash = (hash ^ hash >> 13) * 1274126177u;
    return (float)((hash ^ hash >> 16) & 0xffff) / 65535.0f;
}

// One leaf from its root, in strips that follow its bend. False if it would lie past the bed's edge
static bool Leaf(const PcBwGrid *grid, const PcGxVertex *sheet, u32 texture, const float root[3], float yaw, float rise,
                 float bend, float size, float light, int strips, PcGxVertex *out) {
    float along[2] = { cosf(yaw), sinf(yaw) }, half = size * LEAF_WIDTH / 2;
    PcGxVertex edge[2][2];
    float far = 0, up = 0;
    for (int cut = 0; cut <= strips; cut++) {
        float t = (float)cut / strips;
        if (cut) {
            float angle = rise - bend * (t - 0.5f / strips), step = size * LEAF_HEIGHT / strips;
            far += cosf(angle) * step;
            up = SDL_max(up + sinf(angle) * step, 0.3f);
        }
        for (int side = 0; side < 2; side++) {
            PcGxVertex *v = &edge[1][side];
            float across = side ? half : -half;
            *v = *sheet;
            v->clip[0] = root[0] + along[0] * far - along[1] * across;
            v->clip[1] = root[1] + up;
            v->clip[2] = root[2] + along[1] * far + along[0] * across;
            v->clip[3] = 1;
            if (!Grassy(grid, v->clip[0], v->clip[2]))
                return false;
            v->uv[0] = side ? LEAF_WIDTH : 0;
            v->uv[1] = LEAF_HEIGHT * (1 - t);
            v->texture = texture;
            // Both faces, and darker at the root, where the leaves shade each other
            v->polygon |= 0xc0;
            for (int channel = 0; channel < 3; channel++)
                v->color[channel] = SDL_min(sheet->color[channel] * light * (0.55f + 0.45f * t), 1.0f);
        }
        if (cut) {
            const PcGxVertex quad[6] = { edge[0][0], edge[0][1], edge[1][1], edge[0][0], edge[1][1], edge[1][0] };
            SDL_memcpy(out + (cut - 1) * 6, quad, sizeof(quad));
        }
        SDL_memcpy(edge[0], edge[1], sizeof(edge[0]));
    }
    return true;
}

void PcBwGrass_Stand(PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place) {
    const PcBwGrid *grid = &snapshot->grid;
    if (snapshot->encounter.environment != PC_BW_LAND)
        return;
    static const float degree = 0.01745329f;
    u32 added = 0, squares = 0, kindCount = 0;
    Kind kinds[KINDS];
    for (int row = 0; row < grid->depth; row++) {
        for (int column = 0; column < grid->width; column++) {
            float x = grid->originX + (column + 0.5f) * PC_BW_TILE, z = grid->originZ + (row + 0.5f) * PC_BW_TILE;
            if (!Grassy(grid, x, z))
                continue;
            float ground = grid->heights[row * grid->width + column], away = hypotf(x - place->x, z - place->z);
            if (away > reach)
                continue;
            float battle[3], map[3] = { x, ground + tall, z };
            PcBwPlace_ToBattle(layout, place, map, battle);
            bool near = false;
            for (u32 eye = 0; eye < layout->eyeCount && !near; eye++)
                near = hypotf(battle[0] - layout->eyes[eye][0][0], battle[2] - layout->eyes[eye][0][2]) < lens &&
                       layout->eyes[eye][0][1] - battle[1] < lens;
            const PcGxVertex *found = near ? NULL : Sheet(snapshot, x, z, ground);
            if (!found)
                continue;
            // By value: the list moves as it grows
            const PcGxVertex sheet = *found;
            u32 kind = 0;
            while (kind < kindCount && (kinds[kind].sheetTexture != sheet.texture || kinds[kind].sheetPalette != sheet.palette))
                kind++;
            if (kind == KINDS)
                continue;
            if (kind == kindCount)
                kinds[kindCount++] = Paint(snapshot, &sheet);
            if (!kinds[kind].texture[0])
                continue;
            squares++;
            int sx = (int)floorf(x), sz = (int)floorf(z);
            const float root[3] = { x + Chance(sx, sz, 0) * 3 - 1.5f, ground, z + Chance(sx, sz, 1) * 3 - 1.5f };
            float turn = Chance(sx, sz, 2) * 360;
            u32 purpose = 3;
            for (u32 ring = 0; ring < SDL_arraysize(rings); ring++) {
                for (int i = 0; i < rings[ring].count; i++, purpose += 4) {
                    float yaw = turn + rings[ring].turn + 360.0f * i / rings[ring].count + Chance(sx, sz, purpose) * 24 - 12;
                    float rise = rings[ring].rise + Chance(sx, sz, purpose + 1) * 14 - 7;
                    float size = rings[ring].size * (0.88f + Chance(sx, sz, purpose + 2) * 0.24f);
                    float light = rings[ring].light * (0.92f + Chance(sx, sz, purpose + 3) * 0.16f);
                    enum { STRIPS = 4 };
                    int strips = away > fine ? STRIPS / 2 : STRIPS;
                    PcGxVertex leaf[STRIPS * 6];
                    // A leaf that would hang out of the bed is a smaller one
                    bool fits = false;
                    for (int tries = 0; tries < 4 && !fits; tries++, size *= 0.8f)
                        fits = Leaf(grid, &sheet, kinds[kind].texture[rings[ring].drawing], root, yaw * degree, rise * degree,
                                    rings[ring].bend * degree, size, light, strips, leaf);
                    if (fits && PcBwSnapshot_AddVertices(snapshot, leaf, strips * 6))
                        added += strips * 6;
                }
            }
        }
    }
    if (squares)
        Settle(snapshot);
    // Nothing else adds to the list meanwhile, so what was added is its end
    PcBwObject *object = added ? PcBwSnapshot_AddObject(snapshot, PC_BW_TERRAIN, 0) : NULL;
    if (!object)
        return;
    object->firstVertex = snapshot->vertexCount - added;
    object->vertexCount = added;
    object->flags = PC_BW_OBJECT_ADDED;
    SDL_Log("Battle world: tall grass stood up over %u squares", (unsigned)squares);
}
