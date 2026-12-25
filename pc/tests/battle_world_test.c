#include "../battle_world/world.h"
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

    // A wall where the foe would stand: the battle moves or turns until every Pokémon is on the floor
    Tiles(snapshot, 0, 0, SIZE - 1, middle - 3, PC_BW_WALL, 0);
    PcBwPlace_Solve(snapshot, &layout, NULL, &place);
    CHECK(!place.unfit && SlotsOnFloor(snapshot, &layout, &place));
    // A trainer stands where the player looks: the battle turns no further than an eighth of a turn
    snapshot->encounter.trainer = true;
    Tiles(snapshot, 0, 0, SIZE - 1, middle - 3, PC_BW_FLOOR, 0);
    Tiles(snapshot, middle + 2, 0, SIZE - 1, SIZE - 1, PC_BW_WALL, 0);
    PcBwPlace_Solve(snapshot, &layout, NULL, &place);
    CHECK(!place.unfit && fabsf(place.angle) <= pi / 4 + 0.02f && SlotsOnFloor(snapshot, &layout, &place));
    snapshot->encounter.trainer = false;
    PcBwSnapshot_Free(snapshot);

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
    // The search, left to itself, finds a place where nothing has to go
    snapshot->objects[1].flags = 0;
    PcBwPlace_Solve(snapshot, &layout, NULL, &place);
    CHECK(!place.unfit && place.parts[PC_BW_COST_SIGHT] == 0 && place.parts[PC_BW_COST_LENS] == 0);
    CHECK(PcBwVisibility_Decide(snapshot, &layout, &place) == 0);
    PcBwSnapshot_Free(snapshot);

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
    puts("Battle placement, levels, trainers, fallback, whole-object visibility and chunk objects passed");
    return EXIT_SUCCESS;
}
