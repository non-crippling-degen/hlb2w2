#include "../battle_world/shapes.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

// The placement of battles on a map, without the game: each case builds a small map by hand.
#define CHECK(condition)                                                                                               \
    do {                                                                                                               \
        if (!(condition)) {                                                                                            \
            fprintf(stderr, "Battle world check failed at line %d: %s\n", __LINE__, #condition);                      \
            return EXIT_FAILURE;                                                                                       \
        }                                                                                                              \
    } while (0)

enum { SIZE = 41 };
static const float pi = 3.14159265358979f;

static PcBwLayout Single(void) {
    PcBwLayout layout = { .scale = 0.18f,
                          .slots = { { 0.5f, 0.4f, 7 }, { 0.3f, 0.4f, -10 } },
                          .slotCount = 2,
                          .ownCount = 1,
                          .eyes = { { { 6.7f, 6.7f, 17.3f }, { 0, 2.6f, 0 } }, { { 16.7f, 7.7f, 33.3f }, { 6, 4.6f, 16 } } },
                          .eyeWeights = { 1, 0.8f },
                          .eyeCount = 2,
                          .bodyHeight = 3.2f,
                          .bodyHalfWidth = 1.5f };
    return layout;
}

// A level floor of SIZE squares a side with the player in the middle, facing north
static PcBwSnapshot *Field(void) {
    PcBwSnapshot *snapshot = SDL_calloc(1, sizeof(*snapshot));
    snapshot->grid.width = snapshot->grid.depth = SIZE;
    snapshot->grid.tiles = SDL_malloc(SIZE * SIZE);
    snapshot->grid.heights = SDL_calloc(SIZE * SIZE, sizeof(float));
    SDL_memset(snapshot->grid.tiles, PC_BW_FLOOR, SIZE * SIZE);
    snapshot->encounter.player[0] = snapshot->encounter.player[2] = (SIZE / 2 + 0.5f) * PC_BW_TILE;
    float extent = SIZE * PC_BW_TILE;
    PcGxVertex ground[6] = { { .clip = { 0, 0, 0, 1 } },      { .clip = { extent, 0, 0, 1 } },
                             { .clip = { extent, 0, extent, 1 } }, { .clip = { 0, 0, 0, 1 } },
                             { .clip = { extent, 0, extent, 1 } }, { .clip = { 0, 0, extent, 1 } } };
    PcBwObject *object = PcBwSnapshot_AddObject(snapshot, PC_BW_TERRAIN, 0);
    PcBwSnapshot_AddVertices(snapshot, ground, 6);
    object->vertexCount = 6;
    object->max[0] = object->max[2] = extent;
    return snapshot;
}

// A box of walls standing on the ground, as an object
static void Box(PcBwSnapshot *snapshot, float x0, float z0, float x1, float z1, float height) {
    PcBwObject *object = PcBwSnapshot_AddObject(snapshot, PC_BW_BUILDING, 100 + snapshot->objectCount);
    const float corners[4][2] = { { x0, z0 }, { x1, z0 }, { x1, z1 }, { x0, z1 } };
    for (int side = 0; side < 4; side++) {
        const float *a = corners[side], *b = corners[(side + 1) % 4];
        PcGxVertex wall[6] = { { .clip = { a[0], 0, a[1], 1 } },      { .clip = { b[0], 0, b[1], 1 } },
                               { .clip = { b[0], height, b[1], 1 } }, { .clip = { a[0], 0, a[1], 1 } },
                               { .clip = { b[0], height, b[1], 1 } }, { .clip = { a[0], height, a[1], 1 } } };
        PcBwSnapshot_AddVertices(snapshot, wall, 6);
    }
    // Adding vertices may have moved the objects
    object = &snapshot->objects[snapshot->objectCount - 1];
    object->vertexCount = 24;
    object->min[0] = x0;
    object->min[2] = z0;
    object->max[0] = x1;
    object->max[1] = height;
    object->max[2] = z1;
}

// Whether the triangles from first on enclose a space: every edge belongs to as many faces one way as another
static bool Closed(const PcBwSnapshot *snapshot, u32 first, u32 count) {
    for (u32 v = first; v < first + count; v++) {
        const float *a = snapshot->vertices[v].clip, *b = snapshot->vertices[v % 3 == 2 ? v - 2 : v + 1].clip;
        u32 shared = 0;
        if (SDL_memcmp(a, b, 3 * sizeof(float)) == 0)
            continue;
        for (u32 w = first; w < first + count; w++) {
            const float *c = snapshot->vertices[w].clip, *d = snapshot->vertices[w % 3 == 2 ? w - 2 : w + 1].clip;
            shared += (!SDL_memcmp(a, c, 3 * sizeof(float)) && !SDL_memcmp(b, d, 3 * sizeof(float))) ||
                      (!SDL_memcmp(a, d, 3 * sizeof(float)) && !SDL_memcmp(b, c, 3 * sizeof(float)));
        }
        if (shared % 2)
            return false;
    }
    return true;
}

// A picture standing on, or lying over, the field: a quad of the terrain or a building with a texture of its own
static void Picture(PcBwSnapshot *snapshot, u8 kind, const char *name, u32 texture, const float at[3], const float across[3],
                    const float down[3], float width, float height) {
    PcBwObject *object = PcBwSnapshot_AddObject(snapshot, kind, 7);
    object->firstVertex = snapshot->vertexCount;
    object->vertexCount = 6;
    SDL_strlcpy(object->name, name, sizeof(object->name));
    static const float corners[6][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } };
    for (int axis = 0; axis < 3; axis++) {
        object->min[axis] = 1e30f;
        object->max[axis] = -1e30f;
    }
    PcGxVertex quad[6] = { 0 };
    for (int i = 0; i < 6; i++) {
        quad[i].uv[0] = corners[i][0] * width;
        quad[i].uv[1] = corners[i][1] * height;
        quad[i].texture = texture;
        quad[i].clip[3] = 1;
        for (int c = 0; c < 4; c++)
            quad[i].color[c] = 1;
        for (int axis = 0; axis < 3; axis++) {
            quad[i].clip[axis] = at[axis] + across[axis] * quad[i].uv[0] + down[axis] * quad[i].uv[1];
            object->min[axis] = fminf(object->min[axis], quad[i].clip[axis]);
            object->max[axis] = fmaxf(object->max[axis], quad[i].clip[axis]);
        }
    }
    PcBwSnapshot_AddVertices(snapshot, quad, 6);
    if (snapshot->textureNameCount == 0 || SDL_strcmp(snapshot->textureNames[snapshot->textureNameCount - 1].name, name)) {
        PcBwTextureName *entry = &snapshot->textureNames[snapshot->textureNameCount++];
        entry->texture = texture & PC_BW_TEXTURE_BITS;
        SDL_strlcpy(entry->name, name, sizeof(entry->name));
    }
}

// A box as a piece of a block's mesh, over the ground
static u32 Piece(PcBwSnapshot *snapshot, u32 texture, float x, float z, float half, float low, float high) {
    const u32 first = snapshot->vertexCount;
    Box(snapshot, x - half, z - half, x + half, z + half, high - low);
    PcBwObject *object = &snapshot->objects[snapshot->objectCount - 1];
    object->firstVertex = first;
    object->model = PC_BW_PIECE;
    object->min[1] = low;
    object->max[1] = high;
    for (u32 v = first; v < snapshot->vertexCount; v++) {
        snapshot->vertices[v].clip[1] += low;
        snapshot->vertices[v].texture = texture;
        snapshot->vertices[v].color[3] = 1;
    }
    return snapshot->objectCount - 1;
}

// Whether a texel is as long as it is high, and as large, on every face
static bool Square(const PcBwSnapshot *snapshot, u32 first, u32 count, float size) {
    for (u32 v = first; v < first + count; v++) {
        const PcGxVertex *a = &snapshot->vertices[v], *b = &snapshot->vertices[v % 3 == 2 ? v - 2 : v + 1];
        const float length = hypotf(hypotf(a->clip[0] - b->clip[0], a->clip[1] - b->clip[1]), a->clip[2] - b->clip[2]);
        if (fabsf(length - size * hypotf(a->uv[0] - b->uv[0], a->uv[1] - b->uv[1])) > 0.02f)
            return false;
    }
    return true;
}

static void Tiles(PcBwSnapshot *snapshot, int x0, int z0, int x1, int z1, u8 tile, float height) {
    for (int z = z0; z <= z1; z++)
        for (int x = x0; x <= x1; x++) {
            snapshot->grid.tiles[z * SIZE + x] = tile;
            snapshot->grid.heights[z * SIZE + x] = height;
        }
}

static bool SlotsOnFloor(const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place) {
    for (u32 slot = 0; slot < layout->slotCount; slot++) {
        float at[3];
        PcBwPlace_ToMap(layout, place, layout->slots[slot], at);
        if ((PcBwGrid_Tile(&snapshot->grid, at[0], at[2]) & PC_BW_TILE_KIND) != PC_BW_FLOOR)
            return false;
    }
    return true;
}

// How deep what was made is where a line across a fence along x meets it
static float Across(const PcBwSnapshot *snapshot, u32 first, float x, float y) {
    float near = 1e30f, far = -1e30f;
    for (u32 v = first; v + 2 < snapshot->vertexCount; v += 3) {
        const float *a = snapshot->vertices[v].clip, *b = snapshot->vertices[v + 1].clip,
                    *c = snapshot->vertices[v + 2].clip;
        const float area = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]);
        if (fabsf(area) < 1e-4f)
            continue;
        const float s = ((x - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (y - a[1])) / area;
        const float t = ((b[0] - a[0]) * (y - a[1]) - (x - a[0]) * (b[1] - a[1])) / area;
        if (s < -1e-4f || t < -1e-4f || s + t > 1.0001f)
            continue;
        const float z = a[2] + s * (b[2] - a[2]) + t * (c[2] - a[2]);
        near = fminf(near, z);
        far = fmaxf(far, z);
    }
    return far > near ? far - near : 0;
}

// Whether a search kept the cheapest of all the places near the player that have no hard fault, each with its whole
// cost, and of two that cost the same the one that comes first: by rings, then rows, then columns, then from the
// player's facing out
static bool KeepsCheapest(const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *found) {
    enum { KEPT = SDL_arraysize(found->tried) };
    PcBwCandidate best[KEPT + 1];
    PcBwPlacement first = { 0 };
    PcBwIndex *index = PcBwIndex_Create(snapshot);
    u32 count = 0, places = 0;
    for (int ring = 0; ring <= PC_BW_NEAR_TILES; ring++)
        for (int row = -ring; row <= ring; row++)
            for (int column = -ring; column <= ring; column++)
                for (int facing = 0; facing < 16 && SDL_max(abs(row), abs(column)) == ring; facing++) {
                    PcBwPlacement place = { .x = snapshot->encounter.player[0] + column * PC_BW_TILE,
                                            .z = snapshot->encounter.player[2] + row * PC_BW_TILE };
                    place.angle = snapshot->encounter.facing + (facing + 1) / 2 * (facing & 1 ? 1 : -1) * (2 * pi / 16);
                    if (PcBwGrid_Tile(&snapshot->grid, place.x, place.z) != PC_BW_FLOOR)
                        continue;
                    places++;
                    PcBwPlace_EvaluateWith(snapshot, layout, &place, index);
                    u32 at = count;
                    for (; at > 0 && best[at - 1].cost > place.cost; at--)
                        best[at] = best[at - 1];
                    if (place.hard) {
                        SDL_memmove(&best[at], &best[at + 1], (count - at) * sizeof(best[0]));
                        continue;
                    }
                    best[at] = (PcBwCandidate){ place.x, place.z, place.angle, place.cost };
                    first = at ? first : place;
                    count = SDL_min(count + 1, KEPT);
                }
    PcBwIndex_Destroy(index);
    return count == KEPT && found->triedCount == KEPT && found->searched == places && !found->hard &&
           !SDL_memcmp(best, found->tried, sizeof(found->tried)) && found->cost == first.cost &&
           found->ground == first.ground && found->foeLift == first.foeLift &&
           !SDL_memcmp(found->parts, first.parts, sizeof(first.parts));
}

int main(void) {
    PcBwLayout layout = Single();
    PcBwPlacement place, again;
    const int middle = SIZE / 2;

    // Open ground: the battle stays on the player's square and faces the player's way, and the same every time
    PcBwSnapshot *snapshot = Field();
    PcBwPlace_Solve(snapshot, &layout, NULL, &place);
    PcBwPlace_Solve(snapshot, &layout, NULL, &again);
    CHECK(!place.unfit && place.x == snapshot->encounter.player[0] && place.z == snapshot->encounter.player[2]);
    CHECK(place.angle == 0 && place.foeLift == 0);
    CHECK(place.x == again.x && place.z == again.z && place.angle == again.angle && place.cost == again.cost);
    CHECK(place.searched > 100 && place.triedCount > 1 && place.tried[0].cost <= place.tried[1].cost);
    // To the map and back
    float battle[3] = { 3, 1.5f, -6 }, map[3], back[3];
    place.angle = 1.1f;
    PcBwPlace_ToMap(&layout, &place, battle, map);
    PcBwPlace_ToBattle(&layout, &place, map, back);
    CHECK(fabsf(back[0] - battle[0]) < 1e-3f && fabsf(back[1] - battle[1]) < 1e-3f && fabsf(back[2] - battle[2]) < 1e-3f);
    // The foe stands the way the battle faces: north of the player at angle 0, west at a quarter turn
    place.angle = 0;
    PcBwPlace_ToMap(&layout, &place, layout.slots[1], map);
    CHECK(map[2] < place.z - 5 * PC_BW_TILE);
    place.angle = pi / 2;
    PcBwPlace_ToMap(&layout, &place, layout.slots[1], map);
    CHECK(map[0] < place.x - 5 * PC_BW_TILE);

    // What is kept is the cheapest there is: on open ground, where many places cost the same; among things and over a
    // step; and in a passage, where few more places than are kept will do and some have a camera in a thing
    for (int busy = 0; busy < 3; busy++) {
        for (int thing = 0; thing < 12 && busy == 1; thing++) {
            const float x = (middle - 9 + thing * 7 % 19) * PC_BW_TILE, z = (middle - 9 + thing * 11 % 17) * PC_BW_TILE;
            Box(snapshot, x, z, x + 12 + thing, z + 20, 8 + thing * 5);
        }
        if (busy == 1)
            Tiles(snapshot, middle + 3, 0, SIZE - 1, SIZE - 1, PC_BW_FLOOR, 6);
        if (busy == 2) {
            Tiles(snapshot, 0, 0, middle - 3, SIZE - 1, PC_BW_WALL, 0);
            Tiles(snapshot, middle + 4, 0, SIZE - 1, SIZE - 1, PC_BW_WALL, 0);
        }
        for (u32 rule = PC_BW_SINGLE; rule <= (busy < 2 ? PC_BW_ROTATION : PC_BW_SINGLE); rule++) {
            PcBwLayout formation;
            PcBwLayout_For(&formation, rule, false);
            PcBwPlace_Solve(snapshot, &formation, NULL, &place);
            CHECK(KeepsCheapest(snapshot, &formation, &place));
        }
    }
    PcBwSnapshot_Free(snapshot);
    snapshot = Field();

    // A wall where the foe would stand: the battle moves or turns until every Pokémon is on the floor
    Tiles(snapshot, 0, 0, SIZE - 1, middle - 3, PC_BW_WALL, 0);
    PcBwPlace_Solve(snapshot, &layout, NULL, &place);
    CHECK(!place.unfit && SlotsOnFloor(snapshot, &layout, &place));
    // A trainer stands where the player looks: the battle turns no further than an eighth of a turn where it can
    snapshot->encounter.trainer = true;
    Tiles(snapshot, 0, 0, SIZE - 1, middle - 3, PC_BW_FLOOR, 0);
    Tiles(snapshot, middle + 2, 0, SIZE - 1, SIZE - 1, PC_BW_WALL, 0);
    PcBwPlace_Solve(snapshot, &layout, NULL, &place);
    CHECK(!place.unfit && fabsf(place.angle) <= pi / 4 + 0.02f && SlotsOnFloor(snapshot, &layout, &place));
    // Across a passage it has to
    Tiles(snapshot, 0, 0, SIZE - 1, SIZE - 1, PC_BW_WALL, 0);
    Tiles(snapshot, 0, middle - 1, SIZE - 1, middle + 1, PC_BW_FLOOR, 0);
    PcBwPlace_Solve(snapshot, &layout, NULL, &place);
    CHECK(!place.unfit && fabsf(place.angle) > pi / 4 + 0.02f && SlotsOnFloor(snapshot, &layout, &place));
    snapshot->encounter.trainer = false;
    PcBwSnapshot_Free(snapshot);

    // A corner too small for a battle, with open ground eight squares off: the near search finds nothing, the far one does
    {
        PcBwLayout formation;
        PcBwVerdict verdict;
        u32 gone, tries;
        PcBwLayout_For(&formation, PC_BW_SINGLE, false);
        snapshot = Field();
        Tiles(snapshot, 0, 0, middle + 7, SIZE - 1, PC_BW_WALL, 0);
        Tiles(snapshot, middle, middle, middle + 1, middle + 1, PC_BW_FLOOR, 0);
        PcBwPlace_Solve(snapshot, &formation, NULL, &place);
        CHECK(place.unfit);
        CHECK(PcBwValidate_Settle(snapshot, &formation, NULL, &place, &gone, &verdict, &tries));
        CHECK(!place.unfit && place.x > (middle + 8) * PC_BW_TILE && SlotsOnFloor(snapshot, &formation, &place));
        PcBwSnapshot_Free(snapshot);
    }

    // A passage one square wide. A single battle's sides are six squares apart at the battle's own scale, five at the
    // next and four at the last: where the passage is too short for one the next is tried, and none for less than that
    for (int length = 7; length >= 4; length--) {
        PcBwLayout formation;
        PcBwVerdict verdict;
        PcBwPlacement alone;
        char why[640];
        u32 gone = 0, tries;
        const u32 scale = 7 - length;
        PcBwLayout_For(&formation, PC_BW_SINGLE, false);
        CHECK(formation.scale == 0.18f && !formation.scaleFixed);
        snapshot = Field();
        Tiles(snapshot, 0, 0, SIZE - 1, SIZE - 1, PC_BW_WALL, 0);
        Tiles(snapshot, middle, middle - length + 1, middle, middle, PC_BW_FLOOR, 0);
        // Something in the camera's way at either end, whichever scale it is
        const float end = middle + 1 - length;
        Box(snapshot, (middle + 1.2f) * PC_BW_TILE, (middle + 1) * PC_BW_TILE, (middle + 2.5f) * PC_BW_TILE, (middle + 3) * PC_BW_TILE, 60);
        Box(snapshot, (middle - 1.5f) * PC_BW_TILE, (end - 2) * PC_BW_TILE, (middle - 0.2f) * PC_BW_TILE, end * PC_BW_TILE, 60);
        const bool stands = PcBwValidate_SettleScales(snapshot, &formation, NULL, &place, &gone, &verdict, &tries, why, sizeof(why));
        CHECK(stands == (length > 4) && place.unfit == !stands);
        CHECK(!stands == !gone && !stands == !((snapshot->objects[1].flags | snapshot->objects[2].flags) & PC_BW_OBJECT_HIDDEN));
        CHECK(formation.scale == (stands ? PcBwScales[scale] : 0.18f) && place.scale == formation.scale);
        // The scales that would not do are told, each with its reason
        CHECK(!SDL_strstr(why, "at 0.18 none of the ") == !scale && !SDL_strstr(why, "at 0.22 none of the ") == (scale < 2) &&
              !SDL_strstr(why, "at 0.26 none of the ") == (scale < 3));
        if (stands) {
            CHECK(!verdict.faults && SlotsOnFloor(snapshot, &formation, &place));
            // It holds at its own scale, and not at the one before
            snapshot->objects[1].flags = snapshot->objects[2].flags = 0;
            CHECK(PcBwValidate_Reuse(snapshot, &formation, &place, &gone, &verdict) && gone);
            PcBwLayout other = formation;
            PcBwLayout_SetScale(&other, PcBwScales[SDL_max(scale, 1u) - 1]);
            CHECK(PcBwValidate_Reuse(snapshot, &other, &place, &gone, &verdict) == !scale && (!scale || !gone));
            snapshot->objects[1].flags = snapshot->objects[2].flags = 0;
        }
        // With one scale asked for no other is tried
        PcBwLayout_For(&formation, PC_BW_SINGLE, false);
        CHECK(PcBwValidate_Settle(snapshot, &formation, NULL, &alone, &gone, &verdict, &tries) == !scale);
        CHECK(scale || (alone.x == place.x && alone.z == place.z && alone.angle == place.angle && alone.cost == place.cost));
        snapshot->objects[1].flags = snapshot->objects[2].flags = 0;
        PcBwLayout_SetScale(&formation, 0.22f);
        formation.scaleFixed = true;
        CHECK(PcBwValidate_SettleScales(snapshot, &formation, NULL, &alone, &gone, &verdict, &tries, why, sizeof(why)) == (length >= 6));
        CHECK(formation.scale == 0.22f && !SDL_strstr(why, "0.18") && !SDL_strstr(why, "0.26"));
        snapshot->objects[1].flags = snapshot->objects[2].flags = 0;
        // A facing fixed by hand is kept at every scale
        PcBwOverride along = { .found = true, .hasAngle = true, .angle = pi };
        PcBwLayout_For(&formation, PC_BW_SINGLE, false);
        CHECK(PcBwValidate_SettleScales(snapshot, &formation, &along, &alone, &gone, &verdict, &tries, why, sizeof(why)) == stands);
        CHECK(!stands || (alone.overridden && fabsf(remainderf(alone.angle - pi, 2 * pi)) < 1e-4f && formation.scale == PcBwScales[scale]));
        PcBwSnapshot_Free(snapshot);
    }

    // Nowhere to stand: the game's own background
    snapshot = Field();
    Tiles(snapshot, 0, 0, SIZE - 1, SIZE - 1, PC_BW_WALL, 0);
    PcBwPlace_Solve(snapshot, &layout, NULL, &place);
    CHECK(place.unfit);
    PcBwSnapshot_Free(snapshot);

    // The foe's ground half a square higher: the battle stands, and knows how far the foe's side is lifted
    snapshot = Field();
    Tiles(snapshot, 0, 0, SIZE - 1, middle - 3, PC_BW_FLOOR, 8);
    PcBwOverride fixed = { .found = true, .hasSpot = true, .hasAngle = true, .x = snapshot->encounter.player[0],
                           .z = snapshot->encounter.player[2] };
    PcBwPlace_Solve(snapshot, &layout, &fixed, &place);
    CHECK(place.overridden && !place.unfit && fabsf(place.foeLift - 8 * layout.scale) < 1e-4f);
    // Another level altogether is a hard fault
    Tiles(snapshot, 0, 0, SIZE - 1, middle - 3, PC_BW_FLOOR, 48);
    PcBwPlace_Solve(snapshot, &layout, &fixed, &place);
    CHECK(place.hard);
    PcBwSnapshot_Free(snapshot);

    // A floor drawn a little under the height the field walks at: both sides stand on it. A deck under the foe keeps it up,
    // and one over the feet or taken away is nothing to stand on
    {
        snapshot = Field();
        for (u32 v = 0; v < snapshot->vertexCount; v++)
            snapshot->vertices[v].color[3] = 1;
        Tiles(snapshot, 0, 0, SIZE - 1, SIZE - 1, PC_BW_FLOOR, 2);
        PcBwPlace_Solve(snapshot, &layout, &fixed, &place);
        const PcBwPlacement walks = place;
        PcBwRebuild_Settle(snapshot, &layout, &place);
        CHECK(walks.ground == 2 && fabsf(place.ground) < 1e-3f && fabsf(place.foeLift) < 1e-4f);
        const float extent = SIZE * PC_BW_TILE, end = place.z - 2 * PC_BW_TILE;
        PcGxVertex deck[6] = { { .clip = { 0, 2, 0, 1 } }, { .clip = { extent, 2, 0, 1 } }, { .clip = { extent, 2, end, 1 } },
                               { .clip = { 0, 2, 0, 1 } }, { .clip = { extent, 2, end, 1 } }, { .clip = { 0, 2, end, 1 } } };
        for (int v = 0; v < 6; v++)
            deck[v].color[3] = 1;
        PcBwObject *object = PcBwSnapshot_AddObject(snapshot, PC_BW_BUILDING, 1);
        object->firstVertex = snapshot->vertexCount;
        object->vertexCount = 6;
        SDL_memcpy(object->min, (float[3]){ 0, 2, 0 }, sizeof(object->min));
        SDL_memcpy(object->max, (float[3]){ extent, 2, end }, sizeof(object->max));
        PcBwSnapshot_AddVertices(snapshot, deck, 6);
        place = walks;
        PcBwRebuild_Settle(snapshot, &layout, &place);
        CHECK(fabsf(place.ground) < 1e-3f && fabsf(place.foeLift - 2 * layout.scale) < 1e-3f);
        for (int v = 0; v < 6; v++)
            snapshot->vertices[snapshot->vertexCount - 6 + v].clip[1] = 20;
        place = walks;
        PcBwRebuild_Settle(snapshot, &layout, &place);
        CHECK(fabsf(place.ground) < 1e-3f && fabsf(place.foeLift) < 1e-3f);
        for (int v = 0; v < 6; v++)
            snapshot->vertices[snapshot->vertexCount - 6 + v].clip[1] = 2;
        snapshot->objects[1].flags |= PC_BW_OBJECT_HIDDEN;
        place = walks;
        PcBwRebuild_Settle(snapshot, &layout, &place);
        CHECK(fabsf(place.foeLift) < 1e-3f);
        PcBwSnapshot_Free(snapshot);
    }

    // Something tall between the command camera and the player's Pokémon. A place fixed there by hand keeps it, and
    // the object goes: whole, with every triangle, and the ground stays. Afterwards no line to a Pokémon is crossed.
    snapshot = Field();
    fixed.x = snapshot->encounter.player[0];
    fixed.z = snapshot->encounter.player[2];
    PcBwPlace_Solve(snapshot, &layout, &fixed, &place);
    float eye[3], feet[3], between[3];
    PcBwPlace_ToMap(&layout, &place, layout.eyes[0][0], eye);
    PcBwPlace_ToMap(&layout, &place, layout.slots[0], feet);
    for (int i = 0; i < 3; i++)
        between[i] = (eye[i] + feet[i]) / 2;
    Box(snapshot, between[0] - 10, between[2] - 10, between[0] + 10, between[2] + 10, 80);
    Box(snapshot, 40, 40, 60, 60, 80);
    PcBwIndex *index = PcBwIndex_Create(snapshot);
    u32 hit = 99;
    float head[3] = { layout.slots[0][0], layout.slots[0][1] + 1.6f, layout.slots[0][2] }, to[3];
    PcBwPlace_ToMap(&layout, &place, head, to);
    CHECK(PcBwIndex_Crossed(index, eye, to, &hit) && hit == 1);
    PcBwIndex_Destroy(index);
    CHECK(PcBwVisibility_Decide(snapshot, &layout, &place) == 1);
    CHECK((snapshot->objects[1].flags & PC_BW_OBJECT_HIDDEN) && snapshot->objects[1].vertexCount == 24);
    CHECK(!(snapshot->objects[0].flags & PC_BW_OBJECT_HIDDEN) && !(snapshot->objects[2].flags & PC_BW_OBJECT_HIDDEN));
    index = PcBwIndex_Create(snapshot);
    CHECK(!PcBwIndex_Crossed(index, eye, to, &hit));
    PcBwIndex_Destroy(index);
    // A piece of the ground on the same line, found before it, does not keep it there
    const u8 kind = snapshot->objects[1].kind;
    snapshot->objects[1].kind = PC_BW_TERRAIN;
    snapshot->objects[1].flags = 0;
    Box(snapshot, between[0] - 10, between[2] - 10, between[0] + 10, between[2] + 10, 80);
    PcBwVisibility_Decide(snapshot, &layout, &place);
    CHECK((snapshot->objects[3].flags & PC_BW_OBJECT_HIDDEN) && !(snapshot->objects[1].flags & PC_BW_OBJECT_HIDDEN));
    snapshot->objects[1].kind = kind;
    // The search, left to itself, finds a place where nothing has to go
    snapshot->objects[1].flags = 0;
    PcBwPlace_Solve(snapshot, &layout, NULL, &place);
    CHECK(!place.unfit && place.parts[PC_BW_COST_SIGHT] == 0 && place.parts[PC_BW_COST_LENS] == 0);
    CHECK(PcBwVisibility_Decide(snapshot, &layout, &place) == 0);
    PcBwSnapshot_Free(snapshot);

    // Thin props can miss every centre line while cutting across a flank or a send-out.
    for (u32 camera = 0; camera < 2; camera++) {
        snapshot = Field();
        PcBwPlace_Solve(snapshot, &layout, &fixed, &place);
        PcBwPlace_ToMap(&layout, &place, layout.eyes[camera][0], eye);
        float flank[3] = { layout.slots[0][0] - layout.bodyHalfWidth, 2, layout.slots[0][2] };
        PcBwPlace_ToMap(&layout, &place, camera ? layout.slots[0] : flank, feet);
        for (int i = 0; i < 3; i++)
            between[i] = (eye[i] + feet[i]) / 2;
        Box(snapshot, between[0] - 0.5f, between[2] - 0.5f, between[0] + 0.5f, between[2] + 0.5f, 80);
        CHECK(PcBwVisibility_Decide(snapshot, &layout, &place) == 1);
        CHECK(snapshot->objects[1].flags & PC_BW_OBJECT_HIDDEN);
        CHECK(!(snapshot->objects[0].flags & PC_BW_OBJECT_HIDDEN));
        CHECK(PcBwVisibility_Decide(snapshot, &layout, &place) == 0);
        PcBwSnapshot_Free(snapshot);
    }

    // At the side of the send-out's view, where none of those lines goes: a tree near the lens goes, for it would fill a
    // part of the picture. Another thing there stays, and so does a tree further off.
    for (u32 thing = 0; thing < 3; thing++) {
        snapshot = Field();
        PcBwPlace_Solve(snapshot, &layout, &fixed, &place);
        PcBwView view;
        PcBwPlace_View(&layout, &place, 1, &view);
        const float x = view.target[0] - view.from[0], z = view.target[2] - view.from[2], length = hypotf(x, z);
        const float ahead = thing == 2 ? 120 : 60, across = thing == 2 ? 56 : 34;
        const float at[2] = { view.from[0] + (x * ahead - z * across) / length, view.from[2] + (z * ahead + x * across) / length };
        Box(snapshot, at[0] - 14, at[1] - 14, at[0] + 14, at[1] + 14, 50);
        snapshot->objects[1].flags |= thing ? PC_BW_OBJECT_TREE : 0;
        CHECK(PcBwVisibility_Decide(snapshot, &layout, &place) == (thing == 1));
        PcBwSnapshot_Free(snapshot);
    }

    // A chunk's mesh with a post standing in it: the post becomes an object of its own, whole, and the ground stays
    snapshot = Field();
    u32 before = snapshot->vertexCount;
    snapshot->objectCount = 0;
    snapshot->vertexCount = 0;
    PcBwObject *chunk = PcBwSnapshot_AddObject(snapshot, PC_BW_TERRAIN, 0);
    snapshot->vertexCount = before;
    Box(snapshot, 100, 100, 110, 110, 40);
    snapshot->objectCount = 1;
    chunk = &snapshot->objects[0];
    chunk->vertexCount = snapshot->vertexCount;
    CHECK(PcBwChunk_Split(snapshot, 0) == 1 && snapshot->objectCount == 2);
    CHECK(snapshot->objects[0].vertexCount == 6 && snapshot->objects[1].vertexCount == 24);
    CHECK(snapshot->objects[1].kind == PC_BW_BUILDING && snapshot->objects[1].min[0] == 100 &&
          snapshot->objects[1].max[1] == 40 && snapshot->objects[1].firstVertex == 6);
    PcBwSnapshot_Free(snapshot);

    // A board that hangs between two posts and leans north, in a chunk's mesh: all three stood upright, still
    // together, and with one post gone the rest goes. A ramp up to higher ground leans as much and stays.
    for (int ramp = 0; ramp < 2; ramp++) {
        snapshot = Field();
        const float parts[3][4] = { { 100, 106, 0, 40 }, { 107, 143, 8, 38 }, { 144, 150, 0, 40 } };
        for (int part = 0; part < 3; part++) {
            const u32 first = snapshot->vertexCount;
            Box(snapshot, parts[part][0], 100, parts[part][1], 104, parts[part][3] - parts[part][2]);
            for (u32 v = first; v < snapshot->vertexCount; v++) {
                snapshot->vertices[v].clip[1] += parts[part][2];
                snapshot->vertices[v].clip[2] -= 0.6f * snapshot->vertices[v].clip[1];
            }
        }
        if (ramp)
            Tiles(snapshot, 0, 0, SIZE - 1, 4, PC_BW_FLOOR, 40);
        snapshot->objectCount = 1;
        snapshot->objects[0].vertexCount = snapshot->vertexCount;
        CHECK(PcBwChunk_Split(snapshot, 0) == 3 && snapshot->objects[2].min[1] == 8);
        for (int part = 1; part <= 3; part++) {
            const PcBwObject *object = &snapshot->objects[part];
            const float leans = ramp ? 0.6f * (object->max[1] - object->min[1]) : 0;
            CHECK(fabsf(object->max[2] - object->min[2] - 4 - leans) < 0.1f && (ramp || fabsf(object->min[2] - 100) < 0.1f));
        }
        for (int gone = 1; gone <= 3 && !ramp; gone++) {
            for (int part = 1; part <= 3; part++)
                snapshot->objects[part].flags = part == gone ? PC_BW_OBJECT_HIDDEN : 0;
            CHECK(PcBwVisibility_Decide(snapshot, &layout, &place) == 2);
        }
        PcBwSnapshot_Free(snapshot);
    }

    // A picture that leans back toward the field's camera, with clear texels at its edges: once the place is found it stands
    // upright, square to the command view, its texels square and its lowest drawn row where that was
    {
        const u32 texture = 0x100 | 1u << 20 | 1u << 23 | 4u << 26 | 1u << 29;
        const float at[3] = { 180, 14, 180 }, across[3] = { 1, 0, 0 }, down[3] = { 0, -1, 1.5f };
        snapshot = Field();
        snapshot->textures = SDL_calloc(1, PC_GX_TEX_BYTES);
        for (int y = 4; y < 12; y++)
            SDL_memset(snapshot->textures + 0x100 * 8 + y * 16 + 3, 1, 10);
        Picture(snapshot, PC_BW_BUILDING, "log", texture, at, across, down, 16, 16);
        u32 gone, tries;
        CHECK(PcBwValidate_Settle(snapshot, &layout, NULL, &place, &gone, NULL, &tries));
        const PcBwObject *log = &snapshot->objects[1];
        const PcGxVertex *corner = &snapshot->vertices[log->firstVertex];
        PcBwView view;
        PcBwPlace_View(&layout, &place, 0, &view);
        CHECK(fabsf(log->max[1] - log->min[1] - 16) < 0.01f && fabsf(log->min[1] + 4 - 2) < 0.01f);
        CHECK(Square(snapshot, log->firstVertex, 6, 1));
        const float way[2] = { corner[1].clip[0] - corner[0].clip[0], corner[1].clip[2] - corner[0].clip[2] };
        CHECK(fabsf(way[0] * (view.from[0] - 188) + way[1] * (view.from[2] - 198)) < 0.01f * 16 * hypotf(view.from[0] - 188, view.from[2] - 198));
        PcBwSnapshot_Free(snapshot);
    }

    // Of two walls well apart, a line tells the one it comes to first, whichever way it goes
    {
        snapshot = Field();
        Box(snapshot, 200, 100, 300, 110, 40);
        Box(snapshot, 200, 400, 300, 410, 40);
        PcBwIndex *index = PcBwIndex_Create(snapshot);
        const float north[3] = { 240, 20, 40 }, south[3] = { 260, 20, 460 };
        u32 hit;
        CHECK(PcBwIndex_Crossed(index, north, south, &hit) && hit == 1);
        CHECK(PcBwIndex_Crossed(index, south, north, &hit) && hit == 2);
        snapshot->objects[2].flags |= PC_BW_OBJECT_HIDDEN;
        CHECK(PcBwIndex_Crossed(index, south, north, &hit) && hit == 1);
        PcBwIndex_Destroy(index);
        PcBwSnapshot_Free(snapshot);
    }

    // A line meets something among many triangles just where it meets one of them alone, however far it goes
    {
        enum { TRIANGLES = 60, LINES = 400 };
        PcBwIndex *each[TRIANGLES], *all;
        PcBwSnapshot *alone[TRIANGLES];
        u32 seed = 7, met = 0;
        snapshot = SDL_calloc(1, sizeof(*snapshot));
        for (u32 i = 0; i < TRIANGLES; i++) {
            PcGxVertex t[3] = { 0 };
            alone[i] = SDL_calloc(1, sizeof(*snapshot));
            for (int part = 0; part < 9; part++) {
                seed = seed * 1103515245 + 12345;
                t[part / 3].clip[part % 3] = (float)((seed >> 16) % 80) + (part % 3 == 1 ? 0 : (float)(i * (part % 3 ? 131 : 97) % 640));
            }
            PcBwSnapshot *const both[2] = { snapshot, alone[i] };
            for (int into = 0; into < 2; into++) {
                PcBwObject *object = PcBwSnapshot_AddObject(both[into], PC_BW_TERRAIN, 0);
                object->vertexCount = 3;
                PcBwSnapshot_AddVertices(both[into], t, 3);
            }
            each[i] = PcBwIndex_Create(alone[i]);
        }
        all = PcBwIndex_Create(snapshot);
        for (u32 line = 0; line < LINES; line++) {
            float ends[2][3];
            bool crossed = false;
            for (int part = 0; part < 6; part++) {
                seed = seed * 1103515245 + 12345;
                ends[part / 3][part % 3] = (float)((seed >> 16) % (part % 3 == 1 ? 80 : 720));
            }
            for (u32 i = 0; i < TRIANGLES; i++)
                crossed |= PcBwIndex_Crossed(each[i], ends[0], ends[1], NULL);
            CHECK(PcBwIndex_Crossed(all, ends[0], ends[1], NULL) == crossed);
            u32 hit = TRIANGLES;
            CHECK(PcBwIndex_Crossed(all, ends[0], ends[1], &hit) == crossed);
            CHECK(crossed ? PcBwIndex_Crossed(each[hit], ends[0], ends[1], NULL) : hit == TRIANGLES);
            met += crossed;
        }
        CHECK(met > LINES / 8 && met < LINES * 7 / 8);
        PcBwIndex_Destroy(all);
        for (u32 i = 0; i < TRIANGLES; i++) {
            PcBwIndex_Destroy(each[i]);
            PcBwSnapshot_Free(alone[i]);
        }
        PcBwSnapshot_Free(snapshot);
    }

    // Banks in the send-out's view. At its side one is scenery, and the search's first choice stays; across the whole of it, or
    // at its side but right at the lens, it hides the scene, and no such place is taken
    static const struct {
        float from, ahead;
        bool hides;
    } banks[] = { { 16, 50, false }, { -40, 50, true }, { 5, 25, true } };
    for (u32 which = 0; which < SDL_arraysize(banks); which++) {
        const float from = banks[which].from, ahead = banks[which].ahead;
        const bool hides = banks[which].hides;
        PcBwLayout formation;
        PcBwPlacement here = { .x = (middle + 0.5f) * PC_BW_TILE, .z = (middle + 0.5f) * PC_BW_TILE };
        PcBwVerdict verdict;
        PcBwView view;
        u32 gone, tries;
        PcBwLayout_For(&formation, PC_BW_SINGLE, false);
        snapshot = Field();
        PcBwPlace_View(&formation, &here, 1, &view);
        const float to[2] = { view.target[0] - view.from[0], view.target[2] - view.from[2] };
        const float length = hypotf(to[0], to[1]);
        PcGxVertex bank[6];
        static const float corners[6][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } };
        for (int c = 0; c < 6; c++) {
            const float side = from + corners[c][0] * (45 - from);
            bank[c] = (PcGxVertex){ .clip = { view.from[0] + (to[0] * ahead - to[1] * side) / length, corners[c][1] * 60,
                                              view.from[2] + (to[1] * ahead + to[0] * side) / length, 1 } };
        }
        PcBwObject *ground = PcBwSnapshot_AddObject(snapshot, PC_BW_TERRAIN, 1);
        ground->firstVertex = 6;
        ground->vertexCount = 6;
        PcBwSnapshot_AddVertices(snapshot, bank, 6);
        PcBwValidate_Run(snapshot, &formation, &here, &verdict);
        // Not told by the lines through the lens
        const u32 blocked = 1u << PC_BW_FAULT_EYE_BLOCKED;
        CHECK((hides ? verdict.faults & blocked : !verdict.faults) && !(verdict.eyes[1] & blocked));
        CHECK(PcBwValidate_Settle(snapshot, &formation, NULL, &place, &gone, NULL, &tries));
        CHECK(hides || tries == 1);
        CHECK(!PcBwValidate_Run(snapshot, &formation, &place, NULL));
        // Of a mast as near as this nothing but a leg would be seen: it goes
        for (int c = 0; c < 6; c++) {
            bank[c].clip[0] -= to[0] / length * (ahead - 30), bank[c].clip[2] -= to[1] / length * (ahead - 30);
            snapshot->vertices[6 + c] = bank[c];
        }
        snapshot->objects[1].kind = PC_BW_BUILDING;
        for (int axis = 0; axis < 3; axis++) {
            snapshot->objects[1].min[axis] = fminf(bank[0].clip[axis], bank[2].clip[axis]);
            snapshot->objects[1].max[axis] = fmaxf(bank[0].clip[axis], bank[2].clip[axis]);
        }
        CHECK(PcBwVisibility_Decide(snapshot, &formation, &here) == 1);
        PcBwSnapshot_Free(snapshot);
    }

    // Every rule on open ground, wild and against a trainer: placed, and nothing found wrong with the place
    for (u32 variant = 0; variant < 8; variant++) {
        PcBwLayout formation;
        PcBwVerdict verdict;
        PcBwLayout_For(&formation, variant / 2, variant & 1);
        snapshot = Field();
        snapshot->encounter.rule = (u8)(variant / 2);
        snapshot->encounter.trainer = variant & 1;
        u32 gone = 9, tries = 0;
        CHECK(PcBwValidate_Settle(snapshot, &formation, NULL, &place, &gone, &verdict, &tries));
        CHECK(!place.unfit && !verdict.faults && tries == 1 && gone == 0 && SlotsOnFloor(snapshot, &formation, &place));
        PcBwSnapshot_Free(snapshot);
    }

    // A wall under a Pokémon that is not its side's first: the search will not stand a battle there, whichever
    // rule is played, and moves until all of them are on the floor
    for (u32 rule = PC_BW_DOUBLE; rule <= PC_BW_ROTATION; rule++) {
        PcBwLayout formation;
        PcBwLayout_For(&formation, rule, false);
        snapshot = Field();
        snapshot->encounter.rule = (u8)rule;
        PcBwPlacement here = { .x = snapshot->encounter.player[0], .z = snapshot->encounter.player[2] };
        PcBwGroundSpan span = PcBwLayout_GroundSpan(&formation);
        CHECK(span.ownZ > span.foeZ);
        for (u32 slot = 0; slot < formation.slotCount; slot++)
            CHECK(slot < formation.ownCount ? formation.slots[slot][2] >= span.ownZ : formation.slots[slot][2] <= span.foeZ);
        float later[3];
        u32 last = formation.slotCount - 1;
        PcBwPlace_ToMap(&formation, &here, formation.slots[last], later);
        int column = (int)(later[0] / PC_BW_TILE), row = (int)(later[2] / PC_BW_TILE);
        Tiles(snapshot, column, row, column, row, PC_BW_WALL, 0);
        PcBwPlace_Evaluate(snapshot, &formation, &here);
        CHECK(here.hard);
        // The judge finds the same fault by itself, on that Pokémon and no other
        PcBwVerdict verdict;
        CHECK(PcBwValidate_Run(snapshot, &formation, &here, &verdict) == 1u << PC_BW_FAULT_SLOT_WALL);
        u32 removed = 99;
        CHECK(!PcBwValidate_Reuse(snapshot, &formation, &here, &removed, &verdict));
        CHECK(!removed && (verdict.faults & (1u << PC_BW_FAULT_SLOT_WALL)));
        CHECK(verdict.slots[last] && !verdict.slots[0] && !verdict.slots[formation.ownCount]);
        PcBwPlace_Solve(snapshot, &formation, NULL, &place);
        CHECK(!place.unfit && SlotsOnFloor(snapshot, &formation, &place));
        // Water under it in a battle on land is no better
        Tiles(snapshot, column, row, column, row, PC_BW_WATER, 0);
        PcBwPlace_Evaluate(snapshot, &formation, &here);
        CHECK(here.hard && PcBwValidate_Run(snapshot, &formation, &here, NULL) == 1u << PC_BW_FAULT_SLOT_GROUND);
        // Nor another level
        Tiles(snapshot, column, row, column, row, PC_BW_FLOOR, 48);
        PcBwPlace_Evaluate(snapshot, &formation, &here);
        CHECK(here.hard && (PcBwValidate_Run(snapshot, &formation, &here, NULL) & (1u << PC_BW_FAULT_SLOT_LEVEL)));
        PcBwSnapshot_Free(snapshot);
    }

    // A camera under the ground anywhere on its way, not only where the commands are chosen: a rise under the
    // place the opening starts from
    {
        PcBwLayout formation;
        PcBwLayout_For(&formation, PC_BW_SINGLE, false);
        snapshot = Field();
        PcBwPlacement here = { .x = snapshot->encounter.player[0], .z = snapshot->encounter.player[2] };
        float start[3];
        PcBwPlace_ToMap(&formation, &here, formation.eyes[2][0], start);
        int column = (int)(start[0] / PC_BW_TILE), row = (int)(start[2] / PC_BW_TILE);
        Tiles(snapshot, column, row, column, row, PC_BW_WALL, 80);
        PcBwPlace_Evaluate(snapshot, &formation, &here);
        PcBwVerdict verdict;
        CHECK(here.hard && (PcBwValidate_Run(snapshot, &formation, &here, &verdict) & (1u << PC_BW_FAULT_EYE_BURIED)));
        CHECK(verdict.eyes[2] && !verdict.eyes[0]);
        PcBwPlace_Solve(snapshot, &formation, NULL, &place);
        CHECK(!place.unfit && !(PcBwValidate_Run(snapshot, &formation, &place, NULL) & (1u << PC_BW_FAULT_EYE_BURIED)));
        PcBwSnapshot_Free(snapshot);
    }

    // A room: a floor of seven squares a side with nothing drawn round it. The walk grid says floor all the way,
    // so the search is content; the judge sees that the views are mostly nothing and that Pokémon would stand
    // where no ground is drawn, no other place is better, and the battle goes to the game's own background.
    {
        PcBwLayout formation;
        PcBwVerdict verdict;
        PcBwLayout_For(&formation, PC_BW_SINGLE, false);
        snapshot = Field();
        snapshot->encounter.environment = PC_BW_INDOOR;
        float low = (middle - 3) * PC_BW_TILE, high = (middle + 4) * PC_BW_TILE;
        PcGxVertex floor[6] = { { .clip = { low, 0, low, 1 } },   { .clip = { high, 0, low, 1 } },
                                { .clip = { high, 0, high, 1 } }, { .clip = { low, 0, low, 1 } },
                                { .clip = { high, 0, high, 1 } }, { .clip = { low, 0, high, 1 } } };
        SDL_memcpy(snapshot->vertices, floor, sizeof(floor));
        u32 gone, tries;
        CHECK(!PcBwValidate_Settle(snapshot, &formation, NULL, &place, &gone, &verdict, &tries));
        CHECK(place.unfit && tries > 1 && (verdict.faults & (1u << PC_BW_FAULT_VOID)));
        // Everything that the search kept was judged, and the log's words say so
        char why[256], count[64];
        CHECK(place.judged == tries && place.refused[PC_BW_FAULT_VOID]);
        PcBwValidate_Reason(&place, why, sizeof(why));
        SDL_snprintf(count, sizeof(count), "none of the %u places judged", (unsigned)tries);
        CHECK(SDL_strstr(why, count) && SDL_strstr(why, PcBwValidate_Name(PC_BW_FAULT_VOID)));
        // The same floor out of doors, where the sky is something: the foe would still stand on nothing
        snapshot->encounter.environment = PC_BW_LAND;
        CHECK(!PcBwValidate_Settle(snapshot, &formation, NULL, &place, &gone, &verdict, &tries));
        CHECK(verdict.faults & (1u << PC_BW_FAULT_SLOT_FLOOR));
        PcBwSnapshot_Free(snapshot);
    }

    // A ledge right behind the trainer: the opening looks over it onto ground eighty units lower, which is not nothing.
    // With that ground taken away it is.
    {
        PcBwLayout formation;
        PcBwVerdict verdict;
        PcBwLayout_For(&formation, PC_BW_SINGLE, true);
        snapshot = Field();
        PcBwPlacement here = { .x = snapshot->encounter.player[0], .z = snapshot->encounter.player[2] };
        float foe[3], extent = SIZE * PC_BW_TILE;
        PcBwPlace_ToMap(&formation, &here, formation.slots[1], foe);
        float edge = foe[2] - 1.5f * PC_BW_TILE;
        for (int i = 0; i < 6; i++)
            snapshot->vertices[i].clip[2] = SDL_max(snapshot->vertices[i].clip[2], edge);
        CHECK(PcBwValidate_Run(snapshot, &formation, &here, &verdict) & (1u << PC_BW_FAULT_VOID));
        PcGxVertex lower[6] = { { .clip = { -extent, -80, -extent, 1 } },   { .clip = { 2 * extent, -80, -extent, 1 } },
                                { .clip = { 2 * extent, -80, edge, 1 } },   { .clip = { -extent, -80, -extent, 1 } },
                                { .clip = { 2 * extent, -80, edge, 1 } },   { .clip = { -extent, -80, edge, 1 } } };
        PcBwSnapshot_AddObject(snapshot, PC_BW_TERRAIN, 1);
        PcBwSnapshot_AddVertices(snapshot, lower, 6);
        snapshot->objects[1].vertexCount = 6;
        CHECK(!PcBwValidate_Run(snapshot, &formation, &here, &verdict));
        PcBwSnapshot_Free(snapshot);
    }

    // A bank low enough for the command camera to look over, between the player's Pokémon and the view it is sent out in:
    // such a place is borne, but not at a larger scale, and another without one is taken first
    for (u32 scale = 0; scale < PC_BW_SCALES; scale++) {
        PcBwLayout formation;
        PcBwVerdict verdict;
        u32 gone, tries;
        PcBwLayout_For(&formation, PC_BW_SINGLE, false);
        PcBwLayout_SetScale(&formation, PcBwScales[scale]);
        snapshot = Field();
        PcBwPlacement here = { .x = snapshot->encounter.player[0], .z = snapshot->encounter.player[2] };
        static const float bank[6][2] = { { 3.8f, 0.4f }, { 5.3f, 0.4f }, { 5.3f, 4 }, { 3.8f, 0.4f }, { 5.3f, 4 }, { 3.8f, 4 } };
        PcGxVertex wall[6] = { { .clip = { 0 } } };
        for (int i = 0; i < 6; i++) {
            const float at[3] = { bank[i][0], bank[i][1], 13.6f };
            PcBwPlace_ToMap(&formation, &here, at, wall[i].clip);
        }
        PcBwSnapshot_AddObject(snapshot, PC_BW_TERRAIN, 1);
        PcBwSnapshot_AddVertices(snapshot, wall, 6);
        snapshot->objects[1].vertexCount = 6;
        CHECK(PcBwValidate_Run(snapshot, &formation, &here, &verdict) == 1u << PC_BW_FAULT_VIEW_HIDDEN && verdict.eyes[1]);
        CHECK(PcBwValidate_Reuse(snapshot, &formation, &here, &gone, &verdict) == !scale);
        CHECK(PcBwValidate_Settle(snapshot, &formation, NULL, &place, &gone, &verdict, &tries));
        CHECK(!PcBwValidate_Run(snapshot, &formation, &place, NULL));
        PcBwSnapshot_Free(snapshot);
    }

    // A bank before one place where the waiting camera turns back and no other view: at a larger scale it will not do
    static const u32 turns[] = { 2, 4, 9 };
    for (u32 step = 0; step < PC_BW_SCALES * SDL_arraysize(turns); step++) {
        const u32 scale = step % PC_BW_SCALES, turn = turns[step / PC_BW_SCALES];
        PcBwLayout formation;
        PcBwView waiting;
        PcBwLayout_For(&formation, PC_BW_SINGLE, false);
        PcBwLayout_SetScale(&formation, PcBwScales[scale]);
        snapshot = Field();
        PcBwPlacement here = { .x = snapshot->encounter.player[0], .z = snapshot->encounter.player[2] };
        PcBwPlace_View(&formation, &here, formation.eyeCount + turn, &waiting);
        PcGxVertex wall[6] = { { .clip = { 0 } } };
        for (int i = 0; i < 6; i++) {
            wall[i].clip[0] = waiting.from[0] + (i == 1 || i == 2 || i == 4 ? 6 : -6);
            wall[i].clip[1] = waiting.from[1] + (i == 2 || i == 4 || i == 5 ? 6 : -6);
            wall[i].clip[2] = waiting.from[2] + (waiting.target[2] > waiting.from[2] ? 4 : -4);
        }
        PcBwSnapshot_AddObject(snapshot, PC_BW_TERRAIN, 1);
        PcBwSnapshot_AddVertices(snapshot, wall, 6);
        snapshot->objects[1].vertexCount = 6;
        CHECK(PcBwValidate_Run(snapshot, &formation, &here, NULL) == (scale ? 1u << PC_BW_FAULT_VIEW_HIDDEN : 0));
        // Unless its room is let bear it
        PcBwVerdict verdict;
        u32 gone;
        CHECK(PcBwValidate_Reuse(snapshot, &formation, &here, &gone, &verdict) == !scale);
        formation.bearsGround = true;
        CHECK(PcBwValidate_Reuse(snapshot, &formation, &here, &gone, &verdict));
        PcBwSnapshot_Free(snapshot);
    }

    // Ground between the command camera and the player's Pokémon: a place fixed there by hand stands, as fixed
    // places do, and the judge still says what is wrong with it
    {
        PcBwLayout formation;
        PcBwVerdict verdict;
        PcBwLayout_For(&formation, PC_BW_SINGLE, false);
        snapshot = Field();
        PcBwOverride byHand = { .found = true, .hasSpot = true, .hasAngle = true, .x = snapshot->encounter.player[0],
                                .z = snapshot->encounter.player[2] };
        PcBwPlace_Solve(snapshot, &formation, &byHand, &place);
        float camera[3], body[3], halfway[3];
        PcBwPlace_ToMap(&formation, &place, formation.eyes[0][0], camera);
        PcBwPlace_ToMap(&formation, &place, formation.slots[0], body);
        for (int i = 0; i < 3; i++)
            halfway[i] = (camera[i] + body[i]) / 2;
        PcGxVertex ridge[6] = { { .clip = { halfway[0] - 30, 0, halfway[2], 1 } },  { .clip = { halfway[0] + 30, 0, halfway[2], 1 } },
                                { .clip = { halfway[0] + 30, 90, halfway[2], 1 } }, { .clip = { halfway[0] - 30, 0, halfway[2], 1 } },
                                { .clip = { halfway[0] + 30, 90, halfway[2], 1 } }, { .clip = { halfway[0] - 30, 90, halfway[2], 1 } } };
        PcBwSnapshot_AddVertices(snapshot, ridge, 6);
        snapshot->objects[0].vertexCount = 12;
        u32 gone, tries;
        CHECK(PcBwValidate_Settle(snapshot, &formation, &byHand, &place, &gone, &verdict, &tries));
        CHECK(place.overridden && (verdict.slots[0] & (1u << PC_BW_FAULT_SLOT_UNSEEN)));
        PcBwSnapshot_Free(snapshot);
    }
    // A rotation battle's commands are chosen from further back than the others'. Ground that stands right before that
    // camera (a wood is part of the ground's mesh) is no fault in a single battle at the same place. In a rotation
    // battle the judge names it, and another place is found.
    {
        PcBwLayout single, formation;
        PcBwVerdict verdict;
        PcBwPlacement blocked;
        PcBwView view;
        PcBwLayout_For(&single, PC_BW_SINGLE, false);
        PcBwLayout_For(&formation, PC_BW_ROTATION, false);
        snapshot = Field();
        snapshot->encounter.rule = PC_BW_ROTATION;
        PcBwPlace_Solve(snapshot, &formation, NULL, &blocked);
        CHECK(!PcBwValidate_Run(snapshot, &formation, &blocked, &verdict));
        PcBwPlace_View(&formation, &blocked, 0, &view);
        float at[3], ahead[2] = { view.target[0] - view.from[0], view.target[2] - view.from[2] };
        float length = hypotf(ahead[0], ahead[1]), side[2] = { -ahead[1] / length * 12, ahead[0] / length * 12 };
        for (int i = 0; i < 3; i++)
            at[i] = view.from[i] + (view.target[i] - view.from[i]) * 0.15f;
        PcGxVertex wood[6];
        SDL_zeroa(wood);
        static const float corners[6][2] = { { -1, 0 }, { 1, 0 }, { 1, 90 }, { -1, 0 }, { 1, 90 }, { -1, 90 } };
        for (int i = 0; i < 6; i++) {
            wood[i].clip[0] = at[0] + side[0] * corners[i][0];
            wood[i].clip[1] = corners[i][1];
            wood[i].clip[2] = at[2] + side[1] * corners[i][0];
            wood[i].clip[3] = 1;
        }
        PcBwSnapshot_AddVertices(snapshot, wood, 6);
        snapshot->objects[0].vertexCount = 12;
        CHECK(PcBwValidate_Run(snapshot, &formation, &blocked, &verdict) & (1u << PC_BW_FAULT_EYE_BLOCKED));
        CHECK(verdict.eyes[0] & (1u << PC_BW_FAULT_EYE_BLOCKED));
        snapshot->encounter.rule = PC_BW_SINGLE;
        PcBwValidate_Run(snapshot, &single, &blocked, &verdict);
        CHECK(!verdict.eyes[0]);
        snapshot->encounter.rule = PC_BW_ROTATION;
        u32 gone, tries;
        CHECK(PcBwValidate_Settle(snapshot, &formation, NULL, &place, &gone, NULL, &tries));
        CHECK(!PcBwValidate_Run(snapshot, &formation, &place, &verdict));
        CHECK(place.x != blocked.x || place.z != blocked.z || place.angle != blocked.angle);
        PcBwSnapshot_Free(snapshot);
    }
    puts("Battle placement, levels, trainers, fallback, whole-object visibility, chunk objects, every rule, later "
         "Pokémon, the camera's whole way, a rotation battle's own view and the judge passed");
    // Tall grass stands up inside its bed, whichever way the battle is turned: no corner past the bed's edge. Its
    // leaves have pictures of their own, in the sheet's colours, where no picture of the map lies: flat colours and clear
    // pixels round them
    for (int turn = 0; turn < 16; turn++) {
        const float bed[4] = { (middle - 2) * PC_BW_TILE, (middle - 6) * PC_BW_TILE, (middle + 3) * PC_BW_TILE, (middle - 1) * PC_BW_TILE };
        PcBwSnapshot *grassy = Field();
        for (int row = middle - 6; row < middle - 1; row++)
            for (int column = middle - 2; column < middle + 3; column++)
                grassy->grid.tiles[row * SIZE + column] |= PC_BW_TILE_ENCOUNTER;
        // A sheet 5 over the ground whose picture, of 8 pixels a side, has a dark colour (2), a light one (1) and holes
        grassy->textures = SDL_calloc(1, PC_GX_TEX_BYTES);
        grassy->palettes = SDL_calloc(1, PC_GX_PLTT_BYTES);
        SDL_memset(grassy->textures, 0x21, 16);
        grassy->palettes[2] = 0xff;
        grassy->palettes[3] = 0x7f;
        grassy->palettes[4] = 0x21;
        const u32 leaves = (3u << 26) | (1u << 29);
        const float size = 5 * PC_BW_TILE;
        PcGxVertex sheet[6] = { { .clip = { bed[0], 5, bed[1], 1 }, .uv = { 0, 0 } },       { .clip = { bed[2], 5, bed[1], 1 }, .uv = { size, 0 } },
                                { .clip = { bed[2], 5, bed[3], 1 }, .uv = { size, size } }, { .clip = { bed[0], 5, bed[1], 1 }, .uv = { 0, 0 } },
                                { .clip = { bed[2], 5, bed[3], 1 }, .uv = { size, size } }, { .clip = { bed[0], 5, bed[3], 1 }, .uv = { 0, size } } };
        for (int i = 0; i < 6; i++)
            sheet[i].texture = leaves;
        PcBwObject *object = PcBwSnapshot_AddObject(grassy, PC_BW_TERRAIN, 1);
        SDL_memcpy(object->min, (float[3]){ bed[0], 5, bed[1] }, sizeof(object->min));
        SDL_memcpy(object->max, (float[3]){ bed[2], 5, bed[3] }, sizeof(object->max));
        PcBwSnapshot_AddVertices(grassy, sheet, 6);
        object->vertexCount = 6;
        const u32 before = grassy->vertexCount, objects = grassy->objectCount;
        PcBwPlacement turned = { .x = grassy->encounter.player[0], .z = grassy->encounter.player[2], .angle = turn * pi / 8 };
        PcBwLayout far = layout;
        far.eyeCount = 0;
        PcBwGrass_Stand(grassy, &far, &turned);
        CHECK(grassy->objectCount == objects + 1 && grassy->vertexCount > before + 25 * 6);
        const PcBwObject *added = &grassy->objects[objects];
        CHECK(added->firstVertex == before && added->vertexCount == grassy->vertexCount - before && (added->flags & PC_BW_OBJECT_ADDED));
        // Each square's tuft is told apart: one run after another, its root on the ground of the bed
        CHECK(grassy->tuftCount == 25 && grassy->tufts[0].first == before);
        for (u32 i = 0; i < grassy->tuftCount; i++) {
            const PcBwTuft *tuft = &grassy->tufts[i];
            CHECK(tuft->count && tuft->root[1] == 0 && (PcBwGrid_Tile(&grassy->grid, tuft->root[0], tuft->root[2]) & PC_BW_TILE_ENCOUNTER));
            CHECK(!i || tuft->first == grassy->tufts[i - 1].first + grassy->tufts[i - 1].count);
        }
        bool holed = false;
        for (u32 i = before; i < grassy->vertexCount; i++) {
            const PcGxVertex *v = &grassy->vertices[i];
            CHECK(v->clip[0] >= bed[0] - 0.01f && v->clip[0] <= bed[2] + 0.01f && v->clip[2] >= bed[1] - 0.01f && v->clip[2] <= bed[3] + 0.01f);
            CHECK(v->clip[1] >= 0 && v->clip[1] < PC_BW_TILE);
            CHECK(v->uv[0] >= 0 && v->uv[0] <= 8 && v->uv[1] >= 0 && v->uv[1] <= 16);
            // Eight by sixteen of sixteen colours: past the sheet's 32 bytes, its first colour clear, and both of the
            // sheet's colours
            CHECK((v->texture >> 20 & 0x3ff) == (1u << 3 | 3u << 6 | 1u << 9) && (v->texture & 0xffff) >= 4);
            const u8 *leaf = grassy->textures + (v->texture & 0xffff) * 8;
            bool colors[16] = { false };
            for (int pixel = 0; pixel < 128; pixel++)
                colors[leaf[pixel / 2] >> (pixel % 2 * 4) & 15] = true;
            CHECK(colors[1] && colors[2] && !colors[3]);
            holed |= colors[0];
        }
        // The leaves have clear pixels round them, which steps their edges
        CHECK(holed);
        // No tuft takes more than its heap and fifteen leaves of twelve faces, with two rings of six more round the heap
        CHECK(grassy->vertexCount - before <= 25 * (63 + 27 * 36));
        // The sheet is gone from under the tufts, and the ground stays
        CHECK(grassy->objects[0].vertexCount == 6 && grassy->vertices[0].clip[1] == 0 && grassy->objects[1].vertexCount == 0);
        // In a room or on water nothing is stood up
        const u32 standing = grassy->vertexCount;
        grassy->encounter.environment = PC_BW_INDOOR;
        PcBwGrass_Stand(grassy, &far, &turned);
        CHECK(grassy->vertexCount == standing);
        // Nor where the map's pictures leave no room for the leaves': one of 1024 by 512 fills the memory
        grassy->encounter.environment = PC_BW_LAND;
        grassy->vertices[0].texture = 7u << 20 | 6u << 23 | 4u << 26;
        PcBwGrass_Stand(grassy, &far, &turned);
        CHECK(grassy->vertexCount == standing);
        PcBwSnapshot_Free(grassy);
    }
    // The shadow under a bed is parted by square, each part with the root of its square's tuft, and none of it is lost or
    // laid twice: a bed of three squares by two, and a column of shadow past it that has no tuft
    {
        PcBwSnapshot *grassy = Field();
        Tiles(grassy, middle, middle, middle + 2, middle + 1, PC_BW_FLOOR | PC_BW_TILE_ENCOUNTER, 0);
        grassy->textures = SDL_calloc(1, PC_GX_TEX_BYTES);
        grassy->palettes = SDL_calloc(1, PC_GX_PLTT_BYTES);
        SDL_memset(grassy->textures, 0x21, 16);
        const float from[2] = { middle * PC_BW_TILE, middle * PC_BW_TILE }, to[2] = { from[0] + 4 * PC_BW_TILE, from[1] + 2 * PC_BW_TILE };
        PcGxVertex quads[12];
        SDL_zeroa(quads);
        static const int corners[6][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } };
        for (int i = 0; i < 12; i++) {
            const int *corner = corners[i % 6];
            quads[i].clip[0] = corner[0] ? to[0] : from[0];
            quads[i].clip[1] = i < 6 ? 5 : 1;
            quads[i].clip[2] = corner[1] ? to[1] : from[1];
            quads[i].clip[3] = 1;
            quads[i].uv[0] = corner[0] * 64;
            quads[i].uv[1] = corner[1] * 32;
            // The leaves over it have holes, and the shadow is of the kind that blends
            quads[i].texture = i < 6 ? 3u << 26 | 1u << 29 : 6u << 26;
        }
        PcBwObject *object = PcBwSnapshot_AddObject(grassy, PC_BW_TERRAIN, 1);
        SDL_memcpy(object->min, (float[3]){ from[0], 1, from[1] }, sizeof(object->min));
        SDL_memcpy(object->max, (float[3]){ to[0], 5, to[1] }, sizeof(object->max));
        PcBwSnapshot_AddVertices(grassy, quads, 12);
        object->vertexCount = 12;
        PcBwPlacement here = { .x = grassy->encounter.player[0], .z = grassy->encounter.player[2] };
        PcBwLayout far = layout;
        far.eyeCount = 0;
        PcBwGrass_Stand(grassy, &far, &here);
        CHECK(grassy->objects[1].vertexCount == 0 && grassy->tuftCount > 6);
        float whole = 0, under[6] = { 0 };
        for (u32 v = grassy->tufts[5].first + grassy->tufts[5].count; v < grassy->vertexCount; v += 3) {
            const PcGxVertex *t = &grassy->vertices[v];
            const float area = fabsf((t[1].clip[0] - t[0].clip[0]) * (t[2].clip[2] - t[0].clip[2]) -
                                     (t[2].clip[0] - t[0].clip[0]) * (t[1].clip[2] - t[0].clip[2])) / 2;
            whole += area;
            CHECK(t->texture >> 26 == 6 && fabsf(t->clip[1] - 0.1f) < 1e-3f);
            CHECK(fabsf(t->uv[0] - (t->clip[0] - from[0]) * 64 / (to[0] - from[0])) < 0.01f);
            const float x = (t[0].clip[0] + t[1].clip[0] + t[2].clip[0]) / 3, z = (t[0].clip[2] + t[1].clip[2] + t[2].clip[2]) / 3;
            bool told = false;
            for (u32 i = 6; i < grassy->tuftCount; i++) {
                if (v < grassy->tufts[i].first || v >= grassy->tufts[i].first + grassy->tufts[i].count)
                    continue;
                told = true;
                for (int leaves = 0; leaves < 6; leaves++)
                    if (!SDL_memcmp(grassy->tufts[i].root, grassy->tufts[leaves].root, sizeof(grassy->tufts[i].root))) {
                        CHECK(floorf(x / PC_BW_TILE) == floorf(grassy->tufts[leaves].root[0] / PC_BW_TILE) &&
                              floorf(z / PC_BW_TILE) == floorf(grassy->tufts[leaves].root[2] / PC_BW_TILE));
                        under[leaves] += area;
                    }
            }
            CHECK(told == (x < from[0] + 3 * PC_BW_TILE));
        }
        CHECK(fabsf(whole - 8 * PC_BW_TILE * PC_BW_TILE) < 0.5f);
        for (int leaves = 0; leaves < 6; leaves++)
            CHECK(fabsf(under[leaves] - PC_BW_TILE * PC_BW_TILE) < 0.1f);
        PcBwSnapshot_Free(grassy);
    }
    // No bush comes to a camera's eye: under one low over the bed they are small, and one well above it changes nothing
    float tops[2] = { 0 };
    for (int high = 0; high < 2; high++) {
        PcBwSnapshot *grassy = Field();
        Tiles(grassy, middle - 2, middle - 2, middle + 2, middle + 2, PC_BW_FLOOR | PC_BW_TILE_ENCOUNTER, 0);
        grassy->textures = SDL_calloc(1, PC_GX_TEX_BYTES);
        grassy->palettes = SDL_calloc(1, PC_GX_PLTT_BYTES);
        SDL_memset(grassy->textures, 0x21, 16);
        for (int i = 0; i < 6; i++)
            grassy->vertices[i].texture = 3u << 26 | 1u << 29;
        PcBwPlacement here = { .x = grassy->encounter.player[0], .z = grassy->encounter.player[2] };
        PcBwLayout seen = layout;
        seen.eyeCount = 1;
        SDL_memcpy(seen.eyes[0][0], (float[3]){ seen.slots[0][0], high ? 7 : 2.5f, seen.slots[0][2] }, sizeof(seen.eyes[0][0]));
        PcBwGrass_Stand(grassy, &seen, &here);
        for (u32 i = 6; i < grassy->vertexCount; i++) {
            const float *at = grassy->vertices[i].clip;
            if (fabsf(at[0] - here.x) < PC_BW_TILE / 4 && fabsf(at[2] - here.z) < PC_BW_TILE / 4)
                tops[high] = SDL_max(tops[high], at[1]);
        }
        PcBwSnapshot_Free(grassy);
    }
    CHECK(tops[0] > 1 && tops[0] < 6 && tops[1] > 8);

    // The sea: a chunk of land with a chunk of water to its east, a clear surface over a solid bed, both 16 pixels to a square
    PcBwSnapshot *coast = Field();
    const float land = 32 * PC_BW_TILE, water = 2 * land;
    for (int i = 0; i < 6; i++)
        for (int axis = 0; axis < 3; axis += 2)
            coast->vertices[i].clip[axis] = SDL_min(coast->vertices[i].clip[axis], land);
    coast->objects[0].max[0] = coast->objects[0].max[2] = land;
    PcBwObject *wet = PcBwSnapshot_AddObject(coast, PC_BW_TERRAIN, 1);
    for (int layer = 0; layer < 2; layer++) {
        const float at[6][2] = { { land, 0 }, { water, 0 }, { water, land }, { land, 0 }, { water, land }, { land, land } };
        for (int i = 0; i < 6; i++) {
            PcGxVertex v = { .clip = { at[i][0], layer ? -11 : -24, at[i][1], 1 }, .uv = { at[i][0], at[i][1] },
                             .color = { 1, 1, 1, layer ? 0.5f : 1 }, .texture = 3u << 26 | 3u << 16 };
            PcBwSnapshot_AddVertices(coast, &v, 1);
        }
    }
    wet->vertexCount = 12;
    wet->min[0] = land;
    wet->max[0] = water;
    wet->max[2] = land;
    bool seaward[PC_BW_BEARINGS];
    float level = 0;
    const u32 dry = coast->vertexCount;
    coast->encounter.environment = PC_BW_INDOOR;
    PcBwSea_Extend(coast, seaward, &level);
    CHECK(coast->vertexCount == dry && !seaward[PC_BW_BEARINGS / 4]);
    coast->encounter.environment = PC_BW_LAND;
    PcBwSea_Extend(coast, seaward, &level);
    CHECK(level == -11 && seaward[PC_BW_BEARINGS / 4] && !seaward[PC_BW_BEARINGS * 3 / 4]);
    // It is drawn before the rest of what is clear, only past the map's edge, and its picture goes on as it lay
    CHECK(coast->vertexCount > dry && coast->objects[0].firstVertex == dry && coast->objects[0].vertexCount == coast->vertexCount - dry);
    float reaches = 0;
    for (u32 i = dry; i < coast->vertexCount; i++) {
        const PcGxVertex *v = &coast->vertices[i];
        CHECK(v->clip[0] >= water || (v->clip[0] >= land && (v->clip[2] <= 0 || v->clip[2] >= land)));
        CHECK(fabsf(v->uv[0] - v->clip[0]) < 0.1f && fabsf(v->uv[1] - v->clip[2]) < 0.1f);
        reaches = fmaxf(reaches, v->clip[0]);
    }
    CHECK(reaches >= coast->encounter.player[0] + PC_BW_SEA_ENDS);
    // On the water a battle stands at the height of what is drawn
    Tiles(coast, middle, middle, middle, middle, PC_BW_WATER, 3);
    PcBwSea_Level(coast);
    CHECK(coast->grid.heights[middle * SIZE + middle] == 0 && coast->grid.heights[0] == 0);
    PcBwSnapshot_Free(coast);

    // What the field has as pictures and shells becomes bodies. The pictures are 8 texels a side, 256 colours, clear
    // where they are 0: a tree with a crown 8 wide over a trunk 2 wide, and a fence of two posts and a rail. First with
    // the tiers of a round tree, then with a pointed one's.
    for (int pointed = 0; pointed < 2; pointed++) {
        static const u32 bits = 4u << 26 | 1u << 29 | 1u << 16;
        static const char *const pictures[2][8] = {
            { "..1111..", ".111111.", "11111111", "11111111", ".111111.", "...22...", "...22...", "...22..." },
            { ".1....1.", ".1....1.", "11111111", "11111111", ".1....1.", ".1....1.", ".1....1.", ".1....1." },
        };
        PcBwSnapshot *map = Field();
        map->textures = SDL_calloc(1, PC_GX_TEX_BYTES);
        map->palettes = SDL_calloc(1, PC_GX_PLTT_BYTES);
        for (int i = 0; i < 6; i++)
            map->vertices[i].color[3] = 1;
        for (int i = 0; i < 128; i++)
            map->textures[i] = (u8)(pictures[i / 64][i / 8 % 8][i % 8] == '.' ? 0 : 1);
        const float x = map->encounter.player[0], z = map->encounter.player[2];
        // Three trees in a row, 5 over the ground, with a ring of leaves through them; a fence 32 long and 3 over it;
        // a shadow 2 over it; a building nobody has a rule for; and a dark inside 2 over it, a floor and the wall behind it
        Picture(map, PC_BW_TERRAIN, "tree", bits, (float[3]){ x, 45, z + 60 }, (float[3]){ 4, 0, 0 }, (float[3]){ 0, -5, 0 }, 24, 8);
        Picture(map, PC_BW_TERRAIN, "leaves", bits | 32, (float[3]){ x, 25, z + 40 }, (float[3]){ 4, 0, 0 }, (float[3]){ 0, 0, 4 }, 24, 8);
        Picture(map, PC_BW_TERRAIN, "fence", bits | 8, (float[3]){ x - 60, 19, z }, (float[3]){ 2, 0, 0 }, (float[3]){ 0, -2, 0 }, 16, 8);
        Picture(map, PC_BW_TERRAIN, "shadow", bits | 40, (float[3]){ x - 60, 2, z + 80 }, (float[3]){ 2, 0, 0 }, (float[3]){ 0, 0, 2 }, 8, 8);
        Picture(map, PC_BW_BUILDING, "other", 0, (float[3]){ x + 200, 12, z }, (float[3]){ 2, 0, 0 }, (float[3]){ 0, -2, 0 }, 8, 6);
        Picture(map, PC_BW_TERRAIN, "inside", bits | 48, (float[3]){ x - 60, 2, z + 120 }, (float[3]){ 2, 0, 0 }, (float[3]){ 0, 0, 2 }, 8, 8);
        Picture(map, PC_BW_BUILDING, "inside", bits | 48, (float[3]){ x - 60, 18, z + 120 }, (float[3]){ 2, 0, 0 }, (float[3]){ 0, -2, 0 }, 8, 8);
        const PcBwRule given[] = { { true, "tree", PC_BW_BUILD_TREE, 0, { "leaves" }, { pointed, 2, 0, { 2, 4 } } }, { true, "fence", PC_BW_BUILD_FENCE, 1.5f, { "" }, { 0 } } };
        const u32 shadow = 6 + 3 * 6;
        PcBwRebuild_Ground(map, given, SDL_arraysize(given));
        CHECK(map->vertices[shadow].clip[1] > 0 && map->vertices[shadow].clip[1] < 0.5f);
        CHECK(map->vertices[0].clip[1] == 0);
        // The floor stays where its wall stands
        CHECK(map->vertices[shadow + 2 * 6].clip[1] == 2);
        PcBwRebuild_Run(map, given, SDL_arraysize(given));
        // As they are while a place is looked for, and with their leaves once it is found.
        for (int placed = 0; placed < 2; placed++) {
            const u32 before = map->vertexCount;
            if (placed)
                PcBwRebuild_Dress(map);
            CHECK(!placed || map->vertexCount > before + 3 * 500);
            u32 trees = 0, fences = 0;
            for (u32 i = 0; i < map->objectCount; i++) {
                const PcBwObject *object = &map->objects[i];
                CHECK(SDL_strcmp(object->name, "leaves"));
                if (!SDL_strcmp(object->name, "other"))
                    CHECK(object->vertexCount == 6 && object->min[1] == 0);
                if (!SDL_strcmp(object->name, "tree")) {
                    // Each over its own trunk, as wide and as tall as its picture or a little more, its foot in the ground
                    const float trunk = x + 16 + 32 * trees++;
                    // Under the leaves, which hang open, there is a whole body
                    u32 body = 0;
                    while (body < object->vertexCount && map->vertices[object->firstVertex + body].texture == bits)
                        body++;
                    CHECK(Closed(map, object->firstVertex, body) && object->flags & PC_BW_OBJECT_TREE && (body < object->vertexCount) == placed);
                    // The leaves are cut out of the tree's own picture: some of each strip's last row is clear
                    u32 clear = 0;
                    for (int column = 0; placed && column < 8; column++)
                        clear += !PcBwTexels_Alpha(map, map->vertices[object->firstVertex + body].texture, column, 2 * 32 - 1);
                    CHECK(!placed || (clear && (clear < 8 || pointed)));
                    CHECK(object->min[1] <= 0 && object->min[1] >= -3 && object->max[1] > 30 && object->max[1] < 48);
                    CHECK(object->min[0] < trunk - 10 && object->min[0] > trunk - 20 && object->max[0] > trunk + 10 && object->max[0] < trunk + 20);
                    CHECK(object->min[2] < z + 60 - 10 && object->min[2] > z + 60 - 20 && object->max[2] > z + 60 + 10 && object->max[2] < z + 60 + 20);
                    for (u32 v = object->firstVertex; v < object->firstVertex + object->vertexCount; v++)
                        CHECK(object->flags & PC_BW_OBJECT_ADDED && (map->vertices[v].polygon & 0xc0) == 0xc0);
                }
                if (!SDL_strcmp(object->name, "fence")) {
                    fences++;
                    // Its feet in the ground, and its rail the deepest of it: four posts and a rail, six sides each
                    CHECK(object->min[1] < 0 && object->min[1] > -0.5f && object->max[1] > 15.5f && object->max[1] <= 16);
                    CHECK(fabsf(object->max[2] - object->min[2] - 1.5f) < 0.01f && object->vertexCount == 5 * 6 * 6);
                    CHECK(object->min[0] >= x - 60.01f && object->max[0] <= x - 60 + 32.01f);
                    CHECK(Closed(map, object->firstVertex, object->vertexCount) && Square(map, object->firstVertex, object->vertexCount, 2));
                }
            }
            CHECK(trees == 3 && fences == 1);
        }
        PcBwSnapshot_Free(map);
    }
    // Fences by their pictures: a pointed picket before its rail, a mesh, one post, and a picture that shows no fence
    {
        static const u32 bits = 4u << 26 | 1u << 29 | 1u << 16;
        static const char *const pictures[4][8] = {
            { "...22...", "..2222..", "..2222..", "11222211", "11222211", "..2222..", "..2222..", "..2222.." },
            { "11111111", "1.1.1.11", "11.1.1.1", "1.1.1.11", "11.1.1.1", "1.1.1.11", "11111111", "1......1" },
            { "11......", "11......", "11......", "11......", "11......", "11......", "11......", "11......" },
            { "........", "..1.....", "........", ".1...1..", "......1.", "...1....", ".....1..", "........" },
        };
        PcBwSnapshot *map = Field();
        map->textures = SDL_calloc(1, PC_GX_TEX_BYTES);
        map->palettes = SDL_calloc(1, PC_GX_PLTT_BYTES);
        for (int i = 0; i < 256; i++)
            map->textures[i] = (u8)(pictures[i / 64][i / 8 % 8][i % 8] == '.' ? 0 : pictures[i / 64][i / 8 % 8][i % 8] - '0');
        for (int i = 0; i < 4; i++) {
            const PcGxVertex paint = { .color = { 1, 1, 1, 1 }, .texture = bits | (u32)i * 8 };
            const float width = i == 2 ? 2 : 16;
            const PcBwCard card = { { 100, 16, 100 }, { 2, 0, 0 }, { 0, -2, 0 }, { 0, 0 }, { width, 8 } };
            PcBwFence fence = { .depth = 2 };
            const u32 first = map->vertexCount;
            CHECK(PcBwShape_IsPost(map, &paint, &card) == (i == 2));
            CHECK(PcBwShape_Fence(map, &paint, &card, &fence) == (i < 3));
            const u32 count = map->vertexCount - first;
            float min[3] = { 1e30f, 1e30f, 1e30f }, max[3] = { -1e30f, -1e30f, -1e30f };
            for (u32 v = first; v < map->vertexCount; v++)
                for (int axis = 0; axis < 3; axis++) {
                    min[axis] = fminf(min[axis], map->vertices[v].clip[axis]);
                    max[axis] = fmaxf(max[axis], map->vertices[v].clip[axis]);
                }
            CHECK(i < 3 || count == 0);
            CHECK(i == 3 || (Closed(map, first, count) && Square(map, first, count, 2) && fence.topCount));
            CHECK(i == 3 || (min[1] < 0 && min[1] > -0.5f && max[1] > 15.5f && max[1] <= 16 && min[0] >= 100 && max[0] <= 100 + 2 * width));
            // The picket stands out from the rail; a post is as deep as it is wide
            CHECK(i == 3 || fabsf(max[2] - min[2] - 4) < 0.01f || i == 1);
        }
        // What shows no fence still has the thickness of its drawing
        Picture(map, PC_BW_TERRAIN, "blots", bits | 24, (float[3]){ map->encounter.player[0], 16, map->encounter.player[2] }, (float[3]){ 2, 0, 0 }, (float[3]){ 0, -2, 0 }, 16, 8);
        const PcBwRule given = { true, "blots", PC_BW_BUILD_FENCE, 2, { "" }, { 0 } };
        PcBwRebuild_Run(map, &given, 1);
        const PcBwObject *blots = &map->objects[map->objectCount - 1];
        CHECK(!SDL_strcmp(blots->name, "blots") && blots->vertexCount > 12 && fabsf(blots->max[2] - blots->min[2] - 2) < 0.01f);
        PcBwSnapshot_Free(map);
    }
    // The same as models of their kind: closed, no higher and hardly wider than their picture, and painted with a picture of
    // their own. Two posts, each at the middle of a repeat of 16 texels, a rail on top and one low down, and a mesh between
    {
        static const u32 bits = 4u << 26 | 1u << 29 | 1u << 20 | 1u << 23 | 1u << 16;
        static const char *const kinds[] = { "pickets", "planks", "logs", "balusters", "balustrade", "stubs", "bars", "scrolls", "ornate", "lattice", "frame", "tubes" };
        PcBwSnapshot *map = Field();
        map->textures = SDL_calloc(1, PC_GX_TEX_BYTES);
        map->palettes = SDL_calloc(1, PC_GX_PLTT_BYTES);
        for (int i = 1; i < 6; i++)
            map->palettes[i * 2] = (u8)(i * 5);
        for (int y = 0; y < 16; y++)
            for (int x = 0; x < 16; x++) {
                const bool rail = (y >= 1 && y < 4) || (y >= 7 && y < 9) || (y >= 11 && y < 13), post = x >= 6 && x < 10;
                map->textures[y * 16 + x] = rail ? 3 : post ? 2 : y < 13 && y > 3 && (x + y) % 4 == 0 ? 1 : 0;
                // Beside it a post alone
                map->textures[256 + y * 16 + x] = post ? 4 : 0;
                // And rails alone, as lit tubes are drawn: the frame they are in is another picture
                map->textures[512 + y * 16 + x] = rail ? 3 : 0;
            }
        const PcGxVertex paint = { .color = { 1, 1, 1, 1 }, .texture = bits };
        // The map has all three, so nothing is painted over them
        for (u32 i = 0; i < 3; i++) {
            const PcGxVertex drawn = { .texture = bits + i * 32 };
            PcBwSnapshot_AddVertices(map, (PcGxVertex[3]){ drawn, drawn, drawn }, 3);
        }
        u8 pictures[768];
        SDL_memcpy(pictures, map->textures, sizeof(pictures));
        for (u32 kind = 0; kind < SDL_arraysize(kinds); kind++)
            for (int form = 0; form < 5; form++) {
                // Level, on stairs, with a corner at both ends, a post alone, and where no memory is left for its paint
                PcGxVertex picture = paint;
                picture.texture += form == 3 ? 32 : !SDL_strcmp(kinds[kind], "tubes") ? 64 : 0;
                const PcBwCard card = { { 100, 16, 100 }, { 1, form == 1 ? 0.5f : 0, 0 }, { 0, -1, 0 }, { form == 3 ? 6 : 0, 0 }, { form == 3 ? 10 : 32, 16 } };
                PcBwFence fence = { .depth = 2 };
                for (int end = 0; end < 2 && form == 2; end++) {
                    fence.joined[end] = fence.corner[end] = true;
                    fence.yields[end] = end;
                    fence.mitre[end] = end ? 1 : -1;
                }
                map->vertices[0].texture = form == 4 ? 7u << 20 | 6u << 23 | 4u << 26 : 0;
                const u32 first = map->vertexCount;
                CHECK(PcBwFence_Model(map, &picture, &card, &fence, kinds[kind]));
                const u32 count = map->vertexCount - first;
                CHECK(count && Closed(map, first, count) && fence.topCount && fence.capped == (form != 4));
                const float rise = form == 1 ? 16 : 0;
                for (u32 v = first; v < map->vertexCount; v++) {
                    const PcGxVertex *vertex = &map->vertices[v];
                    CHECK((vertex->texture != picture.texture) == (form != 4));
                    CHECK(vertex->clip[0] > 97.5f && vertex->clip[0] < 134.5f && fabsf(vertex->clip[2] - 100) < 3.5f);
                    CHECK(vertex->clip[1] > -2 && vertex->clip[1] < 18.5f + rise);
                }
                map->vertices[0].texture = 0;
                map->vertexCount = first;
            }
        CHECK(!SDL_memcmp(pictures, map->textures, sizeof(pictures)));
        // Posts, the top rail and the rest each have a thickness of their own: the thickest, six tenths and three
        // tenths of it. Where to cross each, along and up; no rest has 0. The planks' post is a picture of its own
        {
            static const struct {
                const char *kind;
                bool topmost;
                float depth, post, top[2], rest[2];
            } parts[] = {
                { "pickets", false, 2, 6, { 116, 13.5f }, { 116, 4 } },
                { "planks", false, 1.3f, 6, { 116, 13.5f }, { 116, 4 } },
                { "logs", false, 2, 6, { 116, 13.5f }, { 116, 4 } },
                { "balusters", true, 2, 6, { 116, 13.5f }, { 116, 11.5f } },
                { "balustrade", true, 2, 6, { 116, 13.5f }, { 116, 11.5f } },
                { "stubs", false, 2, 6, { 116, 15 }, { 0, 0 } },
                { "bars", true, 2, 6, { 116, 13.5f }, { 116, 4 } },
                { "scrolls", true, 2, 6, { 116, 13.5f }, { 116, 4 } },
                { "ornate", false, 2, 6, { 116, 13.5f }, { 116, 4 } },
                { "lattice", false, 2, 6, { 116, 13.5f }, { 116, 4 } },
                { "frame", true, 2, 8, { 116, 14.5f }, { 116, 4.5f } },
            };
            for (u32 i = 0; i < SDL_arraysize(parts); i++) {
                const PcBwCard whole = { { 100, 16, 100 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 0 }, { 32, 16 } };
                const PcBwCard one = { { 100, 16, 100 }, { 1, 0, 0 }, { 0, -1, 0 }, { 6, 0 }, { 10, 16 } };
                const bool apart = !SDL_strcmp(parts[i].kind, "planks");
                PcGxVertex picture = paint;
                PcBwFence fence = { .depth = parts[i].depth };
                const u32 first = map->vertexCount;
                CHECK(PcBwFence_Model(map, &picture, &whole, &fence, parts[i].kind));
                const float top = Across(map, first, parts[i].top[0], parts[i].top[1]);
                const float rest = parts[i].rest[0] > 0 ? Across(map, first, parts[i].rest[0], parts[i].rest[1]) : 0;
                float post = apart ? 0 : Across(map, first, 108, parts[i].post);
                map->vertexCount = first;
                if (apart) {
                    picture.texture += 32;
                    CHECK(PcBwFence_Model(map, &picture, &one, &fence, parts[i].kind));
                    post = Across(map, first, 108, parts[i].post);
                    map->vertexCount = first;
                }
                const float most = parts[i].topmost ? top : post, middle = parts[i].topmost ? post : top;
                CHECK(most > 0 && fabsf(middle / most - 0.6f) < 0.07f);
                CHECK(parts[i].rest[0] == 0 || fabsf(rest / most - 0.3f) < 0.05f);
            }
            // Lit tubes have no posts: the lower ones are half as thick as the top one for their height
            PcGxVertex picture = paint;
            picture.texture += 64;
            const PcBwCard whole = { { 100, 16, 100 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 0 }, { 32, 16 } };
            PcBwFence fence = { .depth = 2 };
            const u32 first = map->vertexCount;
            CHECK(PcBwFence_Model(map, &picture, &whole, &fence, "tubes"));
            // The top one is drawn 3 high, the lowest 2
            CHECK(fabsf(Across(map, first, 116, 13.5f) - 3) < 0.01f && fabsf(Across(map, first, 116, 4) - 1) < 0.01f);
            map->vertexCount = first;
        }
        // One picture is painted once for all lengths, and a name that is no kind's leaves the fence its picture's boxes
        PcBwFencePaints paints = { 0 };
        const PcBwCard card = { { 100, 16, 100 }, { 1, 0, 0 }, { 0, -1, 0 }, { 0, 0 }, { 32, 16 } };
        for (int i = 0; i < 2; i++) {
            PcBwFence fence = { .depth = 2, .paints = &paints };
            CHECK(PcBwFence_Model(map, &paint, &card, &fence, "lattice") && paints.count == 1);
        }
        PcBwFence fence = { .depth = 2 };
        CHECK(PcBwFence_Model(map, &paint, &card, &fence, "") && !fence.capped);
        PcBwSnapshot_Free(map);
    }
    // What stands in a block's mesh a little over the ground comes down to it, unless something may hold it up
    {
        static const u32 whole = 4u << 26, cut = whole | 1u << 29;
        PcBwSnapshot *map = Field();
        map->textures = SDL_calloc(1, PC_GX_TEX_BYTES);
        for (int i = 0; i < 6; i++)
            map->vertices[i].color[3] = 1;
        const u32 haystack = Piece(map, cut, 100, 100, 12, 3.9f, 20);
        // A cart and its wheel, which are pictures of their own and hang by different amounts
        const u32 cart = Piece(map, whole | 8, 200, 100, 12, 2.5f, 20), wheel = Piece(map, whole | 16, 206, 100, 7, 2.9f, 14);
        const u32 table = Piece(map, whole | 8, 300, 100, 12, 0, 3), vase = Piece(map, whole | 16, 300, 100, 5, 3, 16);
        const u32 lamp = Piece(map, whole | 8, 100, 200, 5, 3, 16);
        const u32 over = Piece(map, whole | 8, 200, 200, 5, 3, 16);
        Tiles(map, 200 / 16, 200 / 16, 200 / 16, 200 / 16, PC_BW_WATER, 0);
        // The lamp is on a wall
        Picture(map, PC_BW_TERRAIN, "wall", whole | 24, (float[3]){ 60, 40, 194.5f }, (float[3]){ 10, 0, 0 }, (float[3]){ 0, -5, 0 }, 8, 8);
        // A drip
        Picture(map, PC_BW_BUILDING, "drip", cut | 32, (float[3]){ 300, 62, 200 }, (float[3]){ 0.25f, 0, 0 }, (float[3]){ 0, -7.5f, 0 }, 8, 8);
        const u32 drip = map->objectCount - 1;
        map->objects[drip].model = PC_BW_PIECE;
        // A tomb beside stairs that go down through the floor, and one with a shadow level with its foot
        const u32 stairs = Piece(map, whole | 8, 200, 300, 12, -10, 10), beside = Piece(map, whole | 16, 206, 300, 7, 3, 16);
        const u32 tomb = Piece(map, whole | 8, 100, 300, 12, 3, 16), shadow = map->vertexCount;
        PcGxVertex level[3] = { { .clip = { 85, 3, 285, 1 } }, { .clip = { 115, 3, 285, 1 } }, { .clip = { 100, 3, 315, 1 } } };
        for (int i = 0; i < 3; i++) {
            level[i].texture = whole;
            level[i].color[3] = 1;
        }
        PcBwSnapshot_AddVertices(map, level, 3);
        map->objects[tomb].vertexCount += 3;
        PcBwRebuild_Ground(map, NULL, 0);
        CHECK(map->objects[stairs].min[1] == -10 && map->objects[beside].min[1] == 3);
        CHECK(fabsf(map->objects[tomb].min[1]) < 0.01f && fabsf(map->vertices[shadow].clip[1] - 0.15f) < 0.01f);
        const float *low[] = { map->objects[haystack].min, map->objects[cart].min, map->objects[wheel].min };
        CHECK(fabsf(low[0][1]) < 0.01f && fabsf(low[1][1]) < 0.01f && fabsf(low[2][1] - 0.4f) < 0.01f);
        CHECK(map->objects[table].min[1] == 0 && map->objects[vase].min[1] == 3 && map->objects[lamp].min[1] == 3);
        CHECK(map->objects[over].min[1] == 3 && map->objects[drip].min[1] == 2);
        PcBwSnapshot_Free(map);
    }
    // A flight painted on a slope gets as many steps as are painted, each tread level and light and each riser upright and dark,
    // and nothing grows on it; the landing at its head stays, and the curb at each side of the head is level
    for (int uphill = 0; uphill < 2; uphill++) {
        // Thirty-two texels by sixteen, repeated: eight rows of tread, then eight of riser
        static const u32 bits = 1u << 16 | 1u << 17 | 2u << 20 | 1u << 23 | 3u << 26;
        PcBwSnapshot *map = Field();
        map->textures = SDL_calloc(1, PC_GX_TEX_BYTES);
        map->palettes = SDL_calloc(1, PC_GX_PLTT_BYTES);
        SDL_memset(map->textures, uphill ? 0x22 : 0x11, 128);
        SDL_memset(map->textures + 128, uphill ? 0x11 : 0x22, 128);
        map->palettes[2] = map->palettes[3] = 0xff;
        map->textureNames[0].texture = bits & PC_BW_TEXTURE_BITS;
        SDL_strlcpy(map->textureNames[0].name, "kaidan01a", sizeof(map->textureNames[0].name));
        map->textureNameCount = 1;
        const float x = map->encounter.player[0], z = map->encounter.player[2];
        if (uphill)
            Picture(map, PC_BW_TERRAIN, "stairs", bits, (float[3]){ x, 0, z + 16 }, (float[3]){ 1, 0, 0 }, (float[3]){ 0, 0.25f, -0.25f }, 32, 64);
        else
            Picture(map, PC_BW_TERRAIN, "stairs", bits, (float[3]){ x, 16, z }, (float[3]){ 1, 0, 0 }, (float[3]){ 0, -0.25f, 0.25f }, 32, 64);
        Picture(map, PC_BW_TERRAIN, "landing", bits, (float[3]){ x, 16, z - 8 }, (float[3]){ 1, 0, 0 }, (float[3]){ 0, 0, 1 }, 32, 8);
        // The tops of two curbs, which rise from the ground behind the head: one texel of the picture each
        const u32 curbs = map->vertexCount;
        for (int side = 0; side < 2 && !uphill; side++) {
            PcBwObject *curb = PcBwSnapshot_AddObject(map, PC_BW_TERRAIN, 0);
            curb->firstVertex = map->vertexCount;
            curb->vertexCount = 6;
            static const int corners[6][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } };
            for (int c = 0; c < 6; c++)
                PcBwSnapshot_AddVertices(map, &(PcGxVertex){ .clip = { x + (side ? 32 : -2) + corners[c][0] * 2, 16 + corners[c][1] * 2, z - 8 + corners[c][1] * 10, 1 },
                                                             .color = { 1, 1, 1, 1 }, .texture = bits }, 1);
        }
        PcBwStairs_Stand(map);
        for (u32 v = curbs; v < curbs + (uphill ? 0 : 12); v++)
            CHECK(fabsf(map->vertices[v].clip[1] - 17.3f) < 0.01f && map->vertices[v].clip[2] < z + 2.71f);
        CHECK(map->objects[1].vertexCount == 0 && map->objects[2].vertexCount == 6);
        const PcBwObject *steps = &map->objects[map->objectCount - 1];
        CHECK(steps->kind == PC_BW_TERRAIN && steps->flags & PC_BW_OBJECT_ADDED && steps->vertexCount);
        float level[4] = { 0 }, risen = 0;
        for (u32 v = steps->firstVertex; v < steps->firstVertex + steps->vertexCount; v += 3) {
            const PcGxVertex *t = &map->vertices[v];
            const float *a = t[0].clip, *b = t[1].clip, *c = t[2].clip;
            const float n[3] = { (b[1] - a[1]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[1] - a[1]), (b[2] - a[2]) * (c[0] - a[0]) - (b[0] - a[0]) * (c[2] - a[2]),
                                 (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]) };
            const float row = (t[0].uv[1] + t[1].uv[1] + t[2].uv[1]) / 3;
            const bool light = ((int)floorf(row / 8) & 1) == uphill;
            // The curbs' ends are beside the flight
            if ((a[0] + b[0] + c[0]) / 3 < x + 0.01f || (a[0] + b[0] + c[0]) / 3 > x + 31.99f)
                continue;
            CHECK(a[1] > -0.01f && a[1] < 16.01f && b[2] > z - 0.01f && b[2] < z + 16.01f);
            if (fabsf(n[1]) > 0.01f) {
                CHECK(fabsf(n[0]) < 0.01f && fabsf(n[2]) < 0.01f && light);
                level[(int)SDL_clamp(a[1] / 4 - 0.5f, 0.0f, 3.0f)] += fabsf(n[1]) / 2;
            } else if (fabsf(n[2]) > 0.01f) {
                CHECK(!light);
                risen += fabsf(n[2]) / 2;
            }
        }
        for (int i = 0; i < 4; i++)
            CHECK(fabsf(level[i] - 128) < 0.5f);
        CHECK(fabsf(risen - 16 * 32) < 0.5f);
        CHECK(PcBwStairs_Cover(map, x + 16, z + 8) && PcBwStairs_Cover(map, x + 16, z - 4) && !PcBwStairs_Cover(map, x + 16, z + 20));
        PcBwSnapshot_Free(map);
    }
    // Beside a curb as high as the slope the steps are cut into it, so that none stands over the curb, and the flight is closed at
    // its sides, though the map has it twice
    {
        static const u32 bits = 1u << 16 | 1u << 17 | 2u << 20 | 1u << 23 | 3u << 26;
        PcBwSnapshot *map = Field();
        map->textures = SDL_calloc(1, PC_GX_TEX_BYTES);
        map->palettes = SDL_calloc(1, PC_GX_PLTT_BYTES);
        map->textureNames[0].texture = bits & PC_BW_TEXTURE_BITS;
        SDL_strlcpy(map->textureNames[0].name, "kaidan01a", sizeof(map->textureNames[0].name));
        map->textureNameCount = 1;
        const float x = map->encounter.player[0], z = map->encounter.player[2];
        for (int twice = 0; twice < 2; twice++)
            Picture(map, PC_BW_TERRAIN, "stairs", bits, (float[3]){ x, 16, z }, (float[3]){ 1, 0, 0 }, (float[3]){ 0, -0.25f, 0.25f }, 32, 64);
        Picture(map, PC_BW_TERRAIN, "curb", 0, (float[3]){ x + 32, 16, z }, (float[3]){ 1, 0, 0 }, (float[3]){ 0, -0.25f, 0.25f }, 8, 64);
        PcBwStairs_Stand(map);
        const PcBwObject *steps = &map->objects[map->objectCount - 1];
        float sides[2] = { 0 };
        CHECK(steps->flags & PC_BW_OBJECT_ADDED && steps->vertexCount);
        for (u32 v = steps->firstVertex; v < steps->firstVertex + steps->vertexCount; v += 3) {
            const float *a = map->vertices[v].clip, *b = map->vertices[v + 1].clip, *c = map->vertices[v + 2].clip;
            for (int i = 0; i < 3; i++)
                CHECK(map->vertices[v + i].clip[1] < 16 - (map->vertices[v + i].clip[2] - z) + 0.01f);
            if (fabsf(a[0] - b[0]) < 0.01f && fabsf(a[0] - c[0]) < 0.01f)
                sides[a[0] > x + 16] += fabsf((b[1] - a[1]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[1] - a[1])) / 2;
        }
        // Each copy closes both
        CHECK(fabsf(sides[0] - 256) < 0.5f && fabsf(sides[1] - 256) < 0.5f);
        PcBwSnapshot_Free(map);
    }
    // The top of a rail that goes down beside stairs has their picture too, and stays smooth
    {
        static const u32 bits = 1u << 16 | 1u << 17 | 1u << 20 | 1u << 23 | 3u << 26 | 1u << 29;
        PcBwSnapshot *map = Field();
        map->textures = SDL_calloc(1, PC_GX_TEX_BYTES);
        map->palettes = SDL_calloc(1, PC_GX_PLTT_BYTES);
        map->textureNames[0].texture = bits & PC_BW_TEXTURE_BITS;
        SDL_strlcpy(map->textureNames[0].name, "kaidan01a", sizeof(map->textureNames[0].name));
        map->textureNameCount = 1;
        const float x = map->encounter.player[0], z = map->encounter.player[2];
        Picture(map, PC_BW_TERRAIN, "rail", bits, (float[3]){ x, 16, z }, (float[3]){ 1, 0, 0 }, (float[3]){ 0, -0.25f, 0.25f }, 2, 64);
        const PcBwObject *rail = &map->objects[map->objectCount - 1];
        PcGxVertex before[6];
        CHECK(rail->vertexCount == 6);
        SDL_memcpy(before, &map->vertices[rail->firstVertex], sizeof(before));
        PcBwStairs_Stand(map);
        const PcBwObject *kept = &map->objects[map->objectCount - 1];
        CHECK(kept->vertexCount == 6 && !SDL_memcmp(before, &map->vertices[kept->firstVertex], sizeof(before)));
        PcBwSnapshot_Free(map);
    }
    // Rows of lavender become plants where their pictures stood; one that was left out, or is far off, stays as it was
    {
        static const u32 bits = 1u << 16 | 1u << 20 | 3u << 26 | 1u << 29;
        PcBwSnapshot *map = Field();
        map->textures = SDL_calloc(1, PC_GX_TEX_BYTES);
        map->palettes = SDL_calloc(1, PC_GX_PLTT_BYTES);
        // Sixteen texels by eight: flower over leaf
        SDL_memset(map->textures, 0x11, 32);
        SDL_memset(map->textures + 32, 0x22, 32);
        map->palettes[3] = 31 << 2;
        map->palettes[4] = 31 << 5 & 0xff;
        map->palettes[5] = 31 >> 3;
        map->textureNames[0].texture = bits & PC_BW_TEXTURE_BITS;
        SDL_strlcpy(map->textureNames[0].name, "54lav", sizeof(map->textureNames[0].name));
        map->textureNameCount = 1;
        const float x = map->encounter.player[0], z = map->encounter.player[2];
        const float rows[3][2] = { { x, z }, { x, z + 32 }, { x, z - 30 * PC_BW_TILE } };
        for (int row = 0; row < 3; row++)
            Picture(map, PC_BW_BUILDING, "54lav", bits, (float[3]){ rows[row][0], 18, rows[row][1] }, (float[3]){ 1, 0, 0 },
                    (float[3]){ 0, -2.25f, 1 }, 64, 8);
        map->objects[2].flags |= PC_BW_OBJECT_HIDDEN;
        for (int i = 0; i < 6; i++)
            map->vertices[map->objects[1].firstVertex + i].palette = 1u << 16;
        const PcBwPlacement here = { .x = x, .z = z };
        const u32 before = map->objectCount;
        PcBwPlants_Stand(map, &here);
        const PcBwObject *plants = &map->objects[map->objectCount - 1];
        CHECK(map->objectCount == before + 1 && map->objects[1].vertexCount == 0 && map->objects[2].vertexCount == 6 && map->objects[3].vertexCount == 6);
        // Each plant is told apart, as a tuft is, and between them they are all that was made
        u32 told = 0;
        for (u32 i = 0; i < map->tuftCount; i++)
            told += map->tufts[i].count;
        CHECK(map->tuftCount == 4 && told == map->objects[before].vertexCount);
        bool stands[4] = { false };
        for (u32 v = plants->firstVertex; v < plants->firstVertex + plants->vertexCount; v++) {
            const float *at = map->vertices[v].clip;
            CHECK(at[1] > -1 && at[1] < 20 && at[0] > x - 8 && at[0] < x + 72 && fabsf(at[2] - z - 4) < 16);
            // The upper half of the picture is flower
            stands[(int)SDL_clamp((at[0] - x) / 16, 0.0f, 3.0f)] |= at[1] > 10 && map->vertices[v].uv[1] < 4;
        }
        CHECK(stands[0] && stands[1] && stands[2] && stands[3]);
        PcBwSnapshot_Free(map);
    }
    // A stone drawn from above is raised under its own pixels, over each repeat, but not where stairs are
    {
        static const u32 bits = 1u << 16 | 1u << 17 | 1u << 20 | 1u << 23 | 3u << 26 | 1u << 29;
        PcBwSnapshot *map = Field();
        map->textures = SDL_calloc(1, PC_GX_TEX_BYTES);
        map->palettes = SDL_calloc(1, PC_GX_PLTT_BYTES);
        // Sixteen by sixteen, with a stone of eight by eight in its middle
        for (int y = 4; y < 12; y++)
            SDL_memset(map->textures + y * 8 + 2, 0x11, 4);
        map->palettes[2] = 0x10;
        map->textureNames[0].texture = bits & PC_BW_TEXTURE_BITS;
        SDL_strlcpy(map->textureNames[0].name, "michi_isi", sizeof(map->textureNames[0].name));
        map->textureNameCount = 1;
        const float x = map->encounter.player[0], z = map->encounter.player[2];
        Picture(map, PC_BW_TERRAIN, "stones", bits, (float[3]){ x, 0.2f, z }, (float[3]){ 1, 0, 0 }, (float[3]){ 0, 0, 1 }, 48, 16);
        // The last is under a flight
        SDL_memcpy(map->covers[0], ((float[4]){ x + 32, z, x + 48, z + 16 }), sizeof(map->covers[0]));
        map->coverCount = 1;
        const PcBwPlacement here = { .x = x, .z = z };
        const u32 before = map->objectCount;
        PcBwPlants_Stand(map, &here);
        CHECK(map->objectCount == before + 1 && map->objects[1].vertexCount == 0);
        CHECK(map->tuftCount == 2);
        for (u32 i = 0; i < 2; i++) {
            const PcBwTuft *stone = &map->tufts[i];
            float high = 0;
            for (u32 v = stone->first; v < stone->first + stone->count; v++) {
                const PcGxVertex *at = &map->vertices[v];
                // Each corner has a texel of the stone's, the one under it or nearer to the middle
                CHECK(at->uv[0] > 16 * i + 3.9f && at->uv[0] < 16 * i + 12.1f && at->uv[1] > 3.9f && at->uv[1] < 12.1f);
                CHECK(at->clip[0] > x + 16 * i + 3 && at->clip[0] < x + 16 * i + 13);
                high = fmaxf(high, at->clip[1]);
            }
            CHECK(high > 1.5f && high < 6);
        }
        PcBwSnapshot_Free(map);
    }
    // A dead tree is made anew, trunk, bough and roots, down to the ground and always the same; one that is no row of rings stays
    for (int broken = 0; broken < 2; broken++) {
        u32 counts[2];
        for (int run = 0; run < 2; run++) {
            PcBwSnapshot *map = Field();
            static const char *const names[] = { "out52_touboku", "out52_ne" };
            for (u32 i = 0; i < 2; i++) {
                map->textureNames[i].texture = (i + 1) << 4;
                SDL_strlcpy(map->textureNames[i].name, names[i], sizeof(map->textureNames[i].name));
            }
            map->textureNameCount = 2;
            const float x = map->encounter.player[0], z = map->encounter.player[2];
            PcBwObject *tree = PcBwSnapshot_AddObject(map, PC_BW_TERRAIN, 9);
            const u32 own = map->objectCount - 1;
            tree->firstVertex = map->vertexCount;
            // Three lengths of four sides, thinner and thinner, whose thin end is over the ground
            for (int part = 0; part < 3 - 2 * broken; part++)
                for (int side = 0; side < 4; side++)
                    for (int c = 0; c < 6; c++) {
                        static const int corners[6][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } };
                        const int ring = part + corners[c][0];
                        const float angle = (side + corners[c][1]) * pi / 2, wide = 5 - ring;
                        PcBwSnapshot_AddVertices(map, &(PcGxVertex){ .clip = { x + ring * 12, 7 + cosf(angle) * wide, z + sinf(angle) * wide, 1 },
                                                                     .uv = { corners[c][1] * 11.0f, ring * 12.0f }, .color = { 1, 1, 1, 1 }, .texture = 1 << 4 }, 1);
                    }
            // A bough's picture beside it, and the roots' across its thick end
            static const float flat[6][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } };
            for (int c = 0; c < 12; c++) {
                const float a = flat[c % 6][0], b = flat[c % 6][1];
                PcGxVertex corner = { .clip = { x + 14 + b * 20, 7, z + 2 + a * 20, 1 }, .uv = { 11 + a * 21, b * 32 }, .color = { 1, 1, 1, 1 }, .texture = 1 << 4 };
                if (c >= 6)
                    corner = (PcGxVertex){ .clip = { x, 7 + (a - 0.5f) * 24, z + (b - 0.5f) * 24, 1 }, .uv = { a * 32, b * 32 }, .color = { 1, 1, 1, 1 }, .texture = 2 << 4 };
                PcBwSnapshot_AddVertices(map, &corner, 1);
            }
            map->objects[own].vertexCount = map->vertexCount - map->objects[own].firstVertex;
            const u32 had = map->objects[own].vertexCount, before = map->objectCount;
            const PcBwPlacement here = { .x = x, .z = z };
            PcBwDeadwood_Stand(map, &here);
            counts[run] = map->vertexCount;
            if (broken) {
                CHECK(map->objectCount == before && map->objects[own].vertexCount == had);
            } else {
                CHECK(map->objectCount == before + 1 && map->objects[own].vertexCount == 0);
                const PcBwObject *made = &map->objects[before];
                float low = 100, high = -100, far = -100;
                for (u32 v = made->firstVertex; v < made->firstVertex + made->vertexCount; v++) {
                    const float *at = map->vertices[v].clip;
                    CHECK(at[0] > x - 40 && at[0] < x + 60 && fabsf(at[2] - z) < 50);
                    low = fminf(low, at[1]);
                    high = fmaxf(high, at[1]);
                    far = fmaxf(far, at[2] - z);
                }
                CHECK(low > -3 && low < 0.5f && high > 12 && high < 40 && far > 12);
            }
            PcBwSnapshot_Free(map);
        }
        CHECK(counts[0] == counts[1]);
    }
    // A dome and a post by themselves
    {
        PcBwSnapshot *map = Field();
        const PcBwRing rings[] = { { 10, 2, 0, 1, 0 }, { 8, 6, 2, 3, 0.2f }, { 3, 5, 5, 3, 0.2f }, { 0, 4, 7, 2, 0 } };
        const PcBwTurned body = { { 100, 0, 100 }, rings, 4, 12, 4 };
        const PcGxVertex paint = { .color = { 1, 1, 1, 1 } };
        const u32 first = map->vertexCount;
        CHECK(PcBwShape_Turned(map, &paint, &body) && Closed(map, first, map->vertexCount - first));
        for (u32 v = first; v < map->vertexCount; v++)
            CHECK(map->vertices[v].clip[1] >= 0 && hypotf(map->vertices[v].clip[0] - 100, map->vertices[v].clip[2] - 100) < 6 * 1.2f &&
                  map->vertices[v].uv[0] >= 1 && map->vertices[v].uv[0] <= 7 && map->vertices[v].color[0] <= 1);
        PcBwSnapshot_Free(map);
    }
    // A bin whose wall goes round only its south half gets the other half
    {
        PcBwSnapshot *map = Field();
        PcBwObject *bin = PcBwSnapshot_AddObject(map, PC_BW_BUILDING, 3);
        bin->firstVertex = map->vertexCount;
        SDL_strlcpy(bin->name, "bin", sizeof(bin->name));
        for (int side = 0; side < 8; side++) {
            const float a = side * pi / 4, b = (side + 1) * pi / 4;
            const PcGxVertex rim[3] = { { .clip = { 100, 10, 100, 1 } }, { .clip = { 100 + 6 * cosf(a), 10, 100 + 6 * sinf(a), 1 } },
                                        { .clip = { 100 + 6 * cosf(b), 10, 100 + 6 * sinf(b), 1 } } };
            const PcGxVertex wall[6] = { rim[1], rim[2], { .clip = { rim[2].clip[0], 0, rim[2].clip[2], 1 } },
                                         rim[1], { .clip = { rim[2].clip[0], 0, rim[2].clip[2], 1 } }, { .clip = { rim[1].clip[0], 0, rim[1].clip[2], 1 } } };
            PcBwSnapshot_AddVertices(map, rim, 3);
            if (side < 4)
                PcBwSnapshot_AddVertices(map, wall, 6);
        }
        bin->vertexCount = map->vertexCount - bin->firstVertex;
        SDL_memcpy(bin->min, (float[3]){ 94, 0, 94 }, sizeof(bin->min));
        SDL_memcpy(bin->max, (float[3]){ 106, 10, 106 }, sizeof(bin->max));
        const PcBwRule given = { false, "bin", PC_BW_BUILD_CLOSE, 0, { "" }, { 0 } };
        PcBwRebuild_Run(map, &given, 1);
        bin = &map->objects[1];
        float north = 200;
        for (u32 v = bin->firstVertex; v < bin->firstVertex + bin->vertexCount; v++)
            if (map->vertices[v].clip[1] < 1)
                north = fminf(north, map->vertices[v].clip[2]);
        CHECK(north < 95 && north >= 94 && bin->min[2] >= 94 - 0.01f && bin->max[2] <= 106.01f);
        PcBwSnapshot_Free(map);
    }
    return EXIT_SUCCESS;
}
