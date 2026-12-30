// Tall grass. The field draws it as flat sheets of leaves a little over the ground, which its high camera takes for
// grass; a battle's low camera sees a mat. In a battle every square of it has a tuft instead: a heap of roots with
// broad leaves standing out of all of it, each folded along its rib and bent by its own weight. A leaf's outline and
// its few flat colours are pixels drawn here by hand, so that it sits with the pictures round it, and the colours are
// the sheet's own, so that it is the map's green, or its snow, in every season. What a square's tuft is like follows
// from where the square is, so it is always the same one. This comes after the place is found, and has no part in
// finding it.
#include "shapes.h"
#include <SDL3/SDL.h>
#include <math.h>

// In map units: how far over the ground the sheet may lie, and how far from the battle grass is still stood up; past
// the second distance a tuft has fewer leaves, which are not folded
static const float over = 12, reach = 22 * PC_BW_TILE, fine = 10 * PC_BW_TILE;
// How near a camera's eye, in battle units, no tuft may come, how tall one is taken to be, and how small one that would
// come nearer is made at most: the opening before a trainer starts low over whatever grass is there
static const float lens = 3, tall = 12, least = 0.3f;

// The pictures, tip first: 0 is the darkest of the sheet's colours and 7 the lightest, a dot is clear. The clear pixels
// give a leaf its stepped edge; the rib is between the fourth column and the fifth
enum { WIDTH = 8, HEIGHT = 16, DRAWINGS = 3, ROOTS = 2 };
static const char *const drawings[DRAWINGS][HEIGHT] = {
    // A broad leaf, lit on one side of its rib
    { "...00...", "...60...", "..0630..", "..0630..", ".066330.", ".066330.", ".066330.", "06663330",
      "06663330", "06663330", "06663330", ".066330.", ".056320.", "..0520..", "..0420..", "...00..." },
    // A duller one whose tip leans to a side
    { ".....00.", "....040.", "...0420.", "...0420.", "..04420.", "..04420.", ".044220.", ".044220.",
      "0444220.", "0444220.", "0444220.", ".044220.", ".034210.", "..0320..", "..0310..", "...00..." },
    // The roots: blocks of short leaves and the dark between them
    { "55335533", "55335533", "35533553", "35533553", "33113351", "33113351", "13311331", "13311331",
      "11031103", "11031103", "01100110", "01100110", "00100010", "00100010", "00000000", "00000000" },
};

// The pictures in the colours of one sheet; none where they could not be painted
typedef struct {
    u32 sheetTexture, sheetPalette, texture[DRAWINGS];
} Kind;
enum { KINDS = 4 };

// Paints the leaves with the colours a sheet's picture uses, from its darkest to its lightest
static Kind Paint(PcBwSnapshot *snapshot, const PcGxVertex *sheet, u32 *from) {
    u32 texture = sheet->texture, format = (texture >> 26) & 7, bits = PcBwTexels_Bits(texture), bytes = PcBwTexels_Bytes(texture);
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
    u32 size = WIDTH * HEIGHT * bits / 8, address;
    if (!count || !PcBwTexels_Room(snapshot, *from, size * DRAWINGS, &address))
        return kind;
    *from = address + size * DRAWINGS;
    for (u32 leaf = 0; leaf < DRAWINGS; leaf++, address += size) {
        u8 *out = snapshot->textures + address;
        SDL_memset(out, 0, size);
        for (u32 i = 0; i < WIDTH * HEIGHT; i++) {
            const char shade = drawings[leaf][i / WIDTH][i % WIDTH];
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

// Every triangle that can be the sheet, so that the squares need not look through the whole map
typedef struct {
    u32 vertex, object;
} Flat;
static Flat *Flats(const PcBwSnapshot *snapshot, u32 *count) {
    Flat *flats = NULL;
    u32 room = 0;
    *count = 0;
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        for (u32 v = object->firstVertex; object->kind != PC_BW_BUILDING && v + 2 < object->firstVertex + object->vertexCount; v += 3) {
            if (!Level(&snapshot->vertices[v]))
                continue;
            if (*count == room) {
                Flat *grown = SDL_realloc(flats, (room ? room * 2 : 256) * sizeof(*grown));
                if (!grown)
                    return flats;
                flats = grown;
                room = room ? room * 2 : 256;
            }
            flats[(*count)++] = (Flat){ v, i };
        }
    }
    return flats;
}

// The sheet over a point: the highest such triangle there
static const PcGxVertex *Sheet(const PcBwSnapshot *snapshot, const Flat *flats, u32 count, float x, float z, float ground) {
    const PcGxVertex *found = NULL;
    float height = ground - 4;
    for (u32 i = 0; i < count; i++) {
        const PcBwObject *object = &snapshot->objects[flats[i].object];
        const PcGxVertex *t = &snapshot->vertices[flats[i].vertex];
        if (t[0].clip[1] <= height || t[0].clip[1] >= ground + over || x < object->min[0] || x > object->max[0] || z < object->min[2] || z > object->max[2])
            continue;
        float side[3];
        for (int corner = 0; corner < 3; corner++) {
            const float *a = t[corner].clip, *b = t[(corner + 1) % 3].clip;
            side[corner] = (b[0] - a[0]) * (z - a[2]) - (b[2] - a[2]) * (x - a[0]);
        }
        if ((side[0] < 0 || side[1] < 0 || side[2] < 0) && (side[0] > 0 || side[1] > 0 || side[2] > 0))
            continue;
        height = t[0].clip[1];
        found = t;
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

typedef struct {
    // From and to, as x and z
    const float *covers[PC_BW_COVERS];
    u32 count;
} Stairs;

// Where one tuft is, and what it is like
typedef struct {
    const PcBwSnapshot *snapshot;
    PcGxVertex paint;
    float root[3];
    Stairs stairs;
} Tuft;

static PcGxVertex Corner(const Tuft *tuft, float x, float y, float z, float u, float v, float light) {
    PcGxVertex corner = tuft->paint;
    corner.clip[0] = tuft->root[0] + x;
    corner.clip[1] = tuft->root[1] + y;
    corner.clip[2] = tuft->root[2] + z;
    corner.clip[3] = 1;
    corner.uv[0] = u;
    corner.uv[1] = v;
    corner.polygon |= 0xc0;
    for (int channel = 0; channel < 3; channel++)
        corner.color[channel] = SDL_min(corner.color[channel] * light, 1.0f);
    return corner;
}

// The stairs so near to the middle of a square that its tuft could reach them (PcBwStairs_Cover)
static void FindStairs(const PcBwSnapshot *snapshot, float x, float z, Stairs *stairs) {
    enum { FAR = 3 * PC_BW_TILE };
    stairs->count = 0;
    for (u32 i = 0; i < snapshot->coverCount; i++) {
        const float *cover = snapshot->covers[i];
        if (x + FAR > cover[0] && x - FAR < cover[2] && z + FAR > cover[1] && z - FAR < cover[3])
            stairs->covers[stairs->count++] = cover;
    }
}

static bool OnStairs(const Stairs *stairs, float x, float z) {
    for (u32 i = 0; i < stairs->count; i++) {
        const float *cover = stairs->covers[i];
        if (x > cover[0] && x < cover[2] && z > cover[1] && z < cover[3])
            return true;
    }
    return false;
}

// Whether a corner lies over the bed, and not over stairs
static bool Inside(const Tuft *tuft, const PcGxVertex *corner) {
    const float x = corner->clip[0], z = corner->clip[2];
    return Grassy(&tuft->snapshot->grid, x, z) && !OnStairs(&tuft->stairs, x, z);
}

// One leaf: from its root it leans out by lean and bends down by bend more, in radians. Folded, it has a face on each
// side of its rib. It is as wide all along as at its widest, its picture cutting out the shape, and lit evenly, so that
// its colours stay flat. Returns how many vertices it took, 0 for one that would hang out of the bed
enum { CUTS = 3, BLADE_MAX = 12 * CUTS };
typedef struct {
    float x, z, yaw, lean, bend, length, width, light;
} Blade;
static u32 MakeBlade(const Tuft *tuft, const Blade *blade, bool folded, PcGxVertex *out) {
    const float along[2] = { cosf(blade->yaw), sinf(blade->yaw) };
    const int cuts = folded ? CUTS : 2, sides = folded ? 3 : 2;
    PcGxVertex before[3], now[3];
    float far = 0, up = 0;
    u32 count = 0;
    for (int cut = 0; cut <= cuts; cut++) {
        const float t = (float)cut / cuts;
        if (cut) {
            const float angle = blade->lean + blade->bend * (t - 0.5f / cuts) * (t - 0.5f / cuts);
            far += sinf(angle) * blade->length / cuts;
            up = SDL_max(up + cosf(angle) * blade->length / cuts, 0.4f);
        }
        for (int side = 0; side < sides; side++) {
            const float across = sides == 3 ? side - 1.0f : side * 2 - 1.0f, half = blade->width / 2;
            // Its edges stand up from its rib
            const float fold = across && sides == 3 ? half * 0.55f : 0;
            now[side] = Corner(tuft, blade->x + along[0] * (far - fold * 0.5f) - along[1] * across * half, up + fold * 0.5f,
                               blade->z + along[1] * (far - fold * 0.5f) + along[0] * across * half, WIDTH / 2 * (1 + across * 0.99f),
                               HEIGHT * (1 - t) * 0.99f, blade->light);
            if (!Inside(tuft, &now[side]))
                return 0;
        }
        for (int side = 0; cut && side + 1 < sides; side++) {
            const PcGxVertex faces[6] = { before[side], before[side + 1], now[side + 1], before[side], now[side + 1], now[side] };
            SDL_memcpy(out + count, faces, sizeof(faces));
            count += 6;
        }
        SDL_memcpy(before, now, sizeof(before));
    }
    return count;
}

// The heap a tuft stands out of: a low dome, closed on the ground. 0 too where it would reach out of the bed
enum { HEAP_SIDES = 7, HEAP_MAX = HEAP_SIDES * 9 };
static u32 MakeHeap(const Tuft *tuft, float radius, float height, float turn, float light, PcGxVertex *out) {
    u32 count = 0;
    PcGxVertex low[2], high[2];
    // One light for all of it, its picture being darker toward the ground
    const float flat = light * 0.80f;
    const PcGxVertex top = Corner(tuft, 0, height, 0, WIDTH / 2, 0, flat);
    if (!Inside(tuft, &top))
        return 0;
    for (int side = 0; side <= HEAP_SIDES; side++) {
        const float angle = turn + 2 * SDL_PI_F * (side % HEAP_SIDES) / HEAP_SIDES, x = cosf(angle), z = sinf(angle);
        const float stray = radius * (0.85f + 0.3f * PcBwShape_Chance(tuft->root[0] + side % HEAP_SIDES, tuft->root[2], 90));
        const float u = side & 1 ? WIDTH * 0.99f : 0;
        low[1] = Corner(tuft, x * stray, 0, z * stray, u, HEIGHT * 0.7f, flat);
        high[1] = Corner(tuft, x * stray * 0.7f, height * 0.7f, z * stray * 0.7f, u, HEIGHT * 0.3f, flat);
        if (!Inside(tuft, &low[1]) || !Inside(tuft, &high[1]))
            return 0;
        if (side) {
            const PcGxVertex faces[9] = { low[0], low[1], high[1], low[0], high[1], high[0], high[0], high[1], top };
            SDL_memcpy(out + count, faces, sizeof(faces));
            count += 9;
        }
        low[0] = low[1];
        high[0] = high[1];
    }
    return count;
}

// Where the tuft of the square round a point is rooted. False where stairs leave it no room; where they lie over a part of the
// square it is in the middle of the rest
static bool Root(const Stairs *stairs, float x, float z, float ground, float root[3]) {
    enum { SIDE = 8 };
    float free[2] = { 0, 0 };
    int count = stairs->count ? 0 : SIDE * SIDE;
    for (int i = 0; stairs->count && i < SIDE * SIDE; i++) {
        const float at[2] = { x + ((i % SIDE + 0.5f) / SIDE - 0.5f) * PC_BW_TILE, z + ((i / SIDE + 0.5f) / SIDE - 0.5f) * PC_BW_TILE };
        if (OnStairs(stairs, at[0], at[1]))
            continue;
        free[0] += at[0];
        free[1] += at[1];
        count++;
    }
    if (count < SIDE * SIDE) {
        root[0] = free[0] / SDL_max(count, 1);
        root[1] = ground;
        root[2] = free[1] / SDL_max(count, 1);
        return count >= SIDE * SIDE / 4;
    }
    root[0] = x + (PcBwShape_Chance(x, z, 0) - 0.5f) * 5.2f;
    root[1] = ground;
    root[2] = z + (PcBwShape_Chance(x, z, 1) - 0.5f) * 5.2f;
    return true;
}

// Stands a tuft up on a square
static void Stand(PcBwSnapshot *snapshot, const PcGxVertex *sheet, const Kind *kind, float x, float z, float ground, float low, bool near) {
    // Two rings of RING more stand round the heap of a near tuft, short and leaning out, so that the roots do not show:
    // the second a little further in, each of its leaves between two of the first
    enum { BLADES = 15, FEW = 8, RING = 6, SKIRT = 2 * RING };
    static const float degree = 0.01745329f, golden = 2.39996f;
#define CHANCE(purpose, from, to) ((from) + PcBwShape_Chance(x, z, purpose) * ((to) - (from)))
    Tuft tuft;
    tuft.snapshot = snapshot;
    tuft.paint = *sheet;
    FindStairs(snapshot, x, z, &tuft.stairs);
    if (!Root(&tuft.stairs, x, z, ground, tuft.root))
        return;
    const u32 first = snapshot->vertexCount;
    // How big it is, which way the whole of it leans, and how bright it is
    const float size = low * CHANCE(2, 0.78f, 1.16f), turn = CHANCE(3, 0, 2 * SDL_PI_F), toward = CHANCE(4, 0, 2 * SDL_PI_F);
    const float slant = CHANCE(5, 0, 16) * degree, bright = CHANCE(6, 0.90f, 1.08f);
    const u32 blades = near ? BLADES : FEW;
    PcGxVertex made[SDL_max(BLADE_MAX, HEAP_MAX)];
    tuft.paint.texture = kind->texture[ROOTS];
    float radius = 4.4f * size;
    for (int tries = 0; near && tries < 5; tries++, radius *= 0.8f) {
        const u32 count = MakeHeap(&tuft, radius, 3.2f * size, turn, bright, made);
        if (count) {
            PcBwSnapshot_AddVertices(snapshot, made, count);
            break;
        }
    }
    for (u32 i = 0; i < blades + (near ? SKIRT : 0); i++) {
        const bool skirt = i >= blades;
        const u32 purpose = 10 + i * 6;
        // Out from the middle: the first stand tall in it, the last hang over its edge
        const bool inner = i >= blades + RING;
        const float out = inner ? 0.66f : skirt ? 0.86f : sqrtf((i + 0.5f) / blades);
        const float angle = skirt ? turn + (i - blades + (inner ? 0 : 0.5f)) * 2 * SDL_PI_F / RING : turn + golden * i;
        const float yaw = angle + CHANCE(purpose, -35, 35) * degree;
        // Every fourth is a young one, low over the roots
        const float grown = inner ? 0.7f : i % 4 == 3 || skirt ? 0.55f : 1;
        Blade blade = { .x = cosf(angle) * out * 5.4f * size,
                        .z = sinf(angle) * out * 5.4f * size,
                        .yaw = yaw,
                        .lean = (4 + 30 * out + (1 - grown) * 50 + CHANCE(purpose + 1, -7, 9)) * degree + slant * cosf(yaw - toward),
                        .bend = (18 + 62 * out + CHANCE(purpose + 2, -12, 16)) * degree,
                        .length = (11.8f - 3.0f * out) * size * grown * CHANCE(purpose + 3, 0.80f, 1.14f),
                        .width = (near ? 4.2f : 5.2f) * CHANCE(purpose + 4, 0.85f, 1.15f),
                        // Lit from above and from the south-west, as the bodies are (shapes.c)
                        .light = bright * CHANCE(purpose + 5, 0.82f, 1.14f) * (1.10f - 0.14f * out) *
                                 (1 + 0.10f * (-0.62f * cosf(yaw) + 0.78f * sinf(yaw))) };
        tuft.paint.texture = kind->texture[i % 3 == 2];
        // One that would hang out of the bed is a smaller one, nearer to the middle
        for (int tries = 0; tries < 6; tries++) {
            const u32 count = MakeBlade(&tuft, &blade, near, made);
            if (count) {
                PcBwSnapshot_AddVertices(snapshot, made, count);
                break;
            }
            blade.x *= 0.72f;
            blade.z *= 0.72f;
            blade.length *= 0.90f;
            blade.lean *= 0.80f;
            blade.bend *= 0.80f;
        }
    }
#undef CHANCE
    PcBwSnapshot_AddTuft(snapshot, first, tuft.root);
}

// The part of a sheet's triangle that lies over squares without a tuft, square by square, a tenth as high as it was
static void Remain(PcBwSnapshot *snapshot, const PcGxVertex triangle[3], const bool *stands) {
    const PcBwGrid *grid = &snapshot->grid;
    const float *a = triangle[0].clip, *b = triangle[1].clip, *c = triangle[2].clip;
    const float area = (b[0] - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (b[2] - a[2]);
    if (fabsf(area) <= 1e-3f)
        return;
    // The squares round it, and one more to each side
    const int left = SDL_max((int)((fminf(a[0], fminf(b[0], c[0])) - grid->originX) / PC_BW_TILE) - 1, 0);
    const int right = SDL_min((int)((fmaxf(a[0], fmaxf(b[0], c[0])) - grid->originX) / PC_BW_TILE) + 1, grid->width - 1);
    const int top = SDL_max((int)((fminf(a[2], fminf(b[2], c[2])) - grid->originZ) / PC_BW_TILE) - 1, 0);
    const int bottom = SDL_min((int)((fmaxf(a[2], fmaxf(b[2], c[2])) - grid->originZ) / PC_BW_TILE) + 1, grid->depth - 1);
    for (int row = top; row <= bottom; row++) {
        for (int column = left; column <= right; column++) {
            const float x = grid->originX + column * PC_BW_TILE, z = grid->originZ + row * PC_BW_TILE;
            if (stands[row * grid->width + column] || !Grassy(grid, x + PC_BW_TILE / 2, z + PC_BW_TILE / 2))
                continue;
            PcBwCorner corners[4];
            bool within = true;
            for (int corner = 0; corner < 5 && within; corner++) {
                // The middle, which must be in the triangle, and the four corners
                const float px = x + (corner ? corner == 2 || corner == 3 : 0.5f) * PC_BW_TILE - a[0];
                const float pz = z + (corner ? corner > 2 : 0.5f) * PC_BW_TILE - a[2];
                const float u = (px * (c[2] - a[2]) - (c[0] - a[0]) * pz) / area, w = ((b[0] - a[0]) * pz - px * (b[2] - a[2])) / area;
                if (!corner) {
                    within = u >= 0 && w >= 0 && u + w <= 1;
                    continue;
                }
                corners[corner - 1] = (PcBwCorner){ { a[0] + px, a[1], a[2] + pz }, { 0 }, 1 };
                for (int i = 0; i < 2; i++)
                    corners[corner - 1].uv[i] = triangle[0].uv[i] + (triangle[1].uv[i] - triangle[0].uv[i]) * u + (triangle[2].uv[i] - triangle[0].uv[i]) * w;
            }
            if (within)
                PcBwShape_Face(snapshot, &triangle[0], corners, 4);
        }
    }
}

// Parts a triangle of the shadow by square, each part under a tuft being that tuft's, so that it goes with it. False if
// it is to stay as it is: no tuft stands on it, or it leaves the grid
static bool Part(PcBwSnapshot *snapshot, const PcGxVertex t[3], const bool *stands) {
    const PcBwGrid *grid = &snapshot->grid;
    const float *a = t[0].clip, *b = t[1].clip, *c = t[2].clip;
    const int left = (int)floorf((fminf(a[0], fminf(b[0], c[0])) - grid->originX) / PC_BW_TILE);
    const int top = (int)floorf((fminf(a[2], fminf(b[2], c[2])) - grid->originZ) / PC_BW_TILE);
    const int right = (int)ceilf((fmaxf(a[0], fmaxf(b[0], c[0])) - grid->originX) / PC_BW_TILE);
    const int bottom = (int)ceilf((fmaxf(a[2], fmaxf(b[2], c[2])) - grid->originZ) / PC_BW_TILE);
    if (left < 0 || top < 0 || right > grid->width || bottom > grid->depth)
        return false;
    bool any = false;
    for (int row = top; row < bottom; row++)
        for (int column = left; column < right; column++)
            any |= stands[row * grid->width + column];
    for (int row = top; any && row < bottom; row++) {
        for (int column = left; column < right; column++) {
            const float x = grid->originX + column * PC_BW_TILE, z = grid->originZ + row * PC_BW_TILE;
            // Each cut adds a corner at most
            PcGxVertex one[7], two[7];
            u32 corners = PcBwShape_Cut(t, 3, 0, x, true, one);
            corners = PcBwShape_Cut(one, corners, 0, x + PC_BW_TILE, false, two);
            corners = PcBwShape_Cut(two, corners, 2, z, true, one);
            corners = PcBwShape_Cut(one, corners, 2, z + PC_BW_TILE, false, two);
            const u32 first = snapshot->vertexCount;
            for (u32 corner = 2; corner < corners; corner++)
                PcBwSnapshot_AddVertices(snapshot, (PcGxVertex[3]){ two[0], two[corner - 1], two[corner] }, 3);
            const int square = row * grid->width + column;
            if (!stands[square])
                continue;
            float root[3];
            Stairs stairs;
            const float middle[2] = { x + 0.5f * PC_BW_TILE, z + 0.5f * PC_BW_TILE };
            FindStairs(snapshot, middle[0], middle[1], &stairs);
            Root(&stairs, middle[0], middle[1], grid->heights[square], root);
            PcBwSnapshot_AddTuft(snapshot, first, root);
        }
    }
    return any;
}

// The sheets go from under the tufts, but for their shadow, which is let down onto the ground
static void Settle(PcBwSnapshot *snapshot, const bool *stands) {
    const PcBwGrid *grid = &snapshot->grid;
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        PcBwObject *object = &snapshot->objects[i];
        u32 left = 0;
        for (u32 v = 0; object->kind != PC_BW_BUILDING && v + 2 < object->vertexCount; v += 3) {
            const PcGxVertex *from = &snapshot->vertices[object->firstVertex + v];
            if (!Level(from)) {
                if (left != v)
                    SDL_memcpy(&snapshot->vertices[object->firstVertex + left], from, 3 * sizeof(*from));
                left += 3;
                continue;
            }
            PcGxVertex t[3];
            SDL_memcpy(t, from, sizeof(t));
            const float x = (t[0].clip[0] + t[1].clip[0] + t[2].clip[0]) / 3, z = (t[0].clip[2] + t[1].clip[2] + t[2].clip[2]) / 3;
            const float ground = PcBwGrid_Height(grid, x, z, 0), lift = t[0].clip[1] - ground;
            if (Grassy(grid, x, z) && lift > 0 && lift < over) {
                for (int corner = 0; corner < 3; corner++)
                    t[corner].clip[1] = ground + (t[corner].clip[1] - ground) * 0.1f;
                const u32 format = (t[0].texture >> 26) & 7;
                if (format != 1 && format != 6) {
                    Remain(snapshot, t, stands);
                    continue;
                }
                if (Part(snapshot, t, stands))
                    continue;
            }
            SDL_memcpy(&snapshot->vertices[object->firstVertex + left], t, sizeof(t));
            left += 3;
        }
        if (object->kind != PC_BW_BUILDING)
            object->vertexCount = left;
    }
}

void PcBwGrass_Stand(PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place) {
    const PcBwGrid *grid = &snapshot->grid;
    if (snapshot->encounter.environment != PC_BW_LAND)
        return;
    const u32 first = snapshot->vertexCount;
    u32 squares = 0, kindCount = 0;
    bool *stands = SDL_calloc((size_t)grid->width * grid->depth, sizeof(*stands));
    if (!stands)
        return;
    Kind kinds[KINDS];
    // Read at the first square of grass. Nothing made here is one of them: it all goes to the list's end, which is of no object
    // yet
    u32 flatCount = 0;
    Flat *flats = NULL;
    bool looked = false;
    // Where the drawings of the kinds so far end: far tufts leave some unused, which would look free to the next kind
    u32 painted = 0;
    for (int row = 0; row < grid->depth; row++) {
        for (int column = 0; column < grid->width; column++) {
            float x = grid->originX + (column + 0.5f) * PC_BW_TILE, z = grid->originZ + (row + 0.5f) * PC_BW_TILE;
            if (!Grassy(grid, x, z))
                continue;
            float ground = grid->heights[row * grid->width + column], away = hypotf(x - place->x, z - place->z);
            if (away > reach)
                continue;
            float battle[3], map[3] = { x, ground, z }, low = 1;
            PcBwPlace_ToBattle(layout, place, map, battle);
            for (u32 eye = 0; eye < layout->eyeCount; eye++)
                if (hypotf(battle[0] - layout->eyes[eye][0][0], battle[2] - layout->eyes[eye][0][2]) < lens)
                    low = SDL_clamp((layout->eyes[eye][0][1] - lens - battle[1]) / (tall * layout->scale), least, low);
            if (!looked)
                flats = Flats(snapshot, &flatCount);
            looked = true;
            const PcGxVertex *found = Sheet(snapshot, flats, flatCount, x, z, ground);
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
                kinds[kindCount++] = Paint(snapshot, &sheet, &painted);
            if (!kinds[kind].texture[0])
                continue;
            squares++;
            stands[row * grid->width + column] = true;
            Stand(snapshot, &sheet, &kinds[kind], x, z, ground, low, away < fine);
        }
    }
    SDL_free(flats);
    if (squares)
        Settle(snapshot, stands);
    SDL_free(stands);
    // Nothing else adds to the list meanwhile, so what was added is its end
    const u32 added = snapshot->vertexCount - first;
    PcBwObject *object = added ? PcBwSnapshot_AddObject(snapshot, PC_BW_TERRAIN, 0) : NULL;
    if (!object)
        return;
    object->firstVertex = first;
    object->vertexCount = added;
    object->flags = PC_BW_OBJECT_ADDED;
    SDL_Log("Battle world: tall grass stood up over %u squares", (unsigned)squares);
}
