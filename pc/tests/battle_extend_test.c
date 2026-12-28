#include "../battle_world/world.h"
#include "constants/zones.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

// The land past a battle's loaded blocks, on small blocks built by hand.
#define CHECK(condition)                                                                                               \
    do {                                                                                                               \
        if (!(condition)) {                                                                                            \
            fprintf(stderr, "Battle extend check failed at line %d: %s\n", __LINE__, #condition);                     \
            return EXIT_FAILURE;                                                                                       \
        }                                                                                                              \
    } while (0)

enum { BLOCK = 32 * PC_BW_TILE, CUTS = 4, GROUND = CUTS * CUTS * 2 };

// Ground that rises gently to the east and the south, so that no two sides of it are alike
static float Slope(float x, float z) {
    return x / 32 + z / 64;
}

static void Quad(PcBwSnapshot *snapshot, float x0, float z0, float x1, float z1, float (*height)(float, float), float lift) {
    const float corners[6][2] = { { x0, z0 }, { x1, z0 }, { x1, z1 }, { x0, z0 }, { x1, z1 }, { x0, z1 } };
    PcGxVertex v[6] = { 0 };
    for (int i = 0; i < 6; i++) {
        v[i].clip[0] = corners[i][0];
        v[i].clip[1] = (height ? height(corners[i][0], corners[i][1]) : 0) + lift;
        v[i].clip[2] = corners[i][1];
        v[i].clip[3] = v[i].color[3] = 1;
    }
    PcBwSnapshot_AddVertices(snapshot, v, 6);
}

// The object begun at the end of the list is done
static void Close(PcBwSnapshot *snapshot) {
    PcBwObject *object = &snapshot->objects[snapshot->objectCount - 1];
    object->vertexCount = snapshot->vertexCount - object->firstVertex;
    for (int axis = 0; axis < 3; axis++) {
        object->min[axis] = 1e30f;
        object->max[axis] = -1e30f;
        for (u32 v = object->firstVertex; v < snapshot->vertexCount; v++) {
            object->min[axis] = fminf(object->min[axis], snapshot->vertices[v].clip[axis]);
            object->max[axis] = fmaxf(object->max[axis], snapshot->vertices[v].clip[axis]);
        }
    }
}

static void Ground(PcBwSnapshot *snapshot, int column, int row, float (*height)(float, float), float lift) {
    PcBwSnapshot_AddObject(snapshot, PC_BW_TERRAIN, 0);
    const float step = (float)BLOCK / CUTS;
    for (int i = 0; i < CUTS * CUTS; i++) {
        const float x = column * BLOCK + (i % CUTS) * step, z = row * BLOCK + (i / CUTS) * step;
        Quad(snapshot, x, z, x + step, z + step, height, lift);
    }
    Close(snapshot);
}

// The player in the middle of the block at (1, 1)
static PcBwSnapshot *Map(void) {
    PcBwSnapshot *snapshot = SDL_calloc(1, sizeof(*snapshot));
    snapshot->encounter.player[0] = snapshot->encounter.player[2] = 1.5f * BLOCK;
    snapshot->encounter.player[1] = Slope(1.5f * BLOCK, 1.5f * BLOCK);
    return snapshot;
}

static void Extend(PcBwSnapshot *snapshot) {
    PcBwExtend_Keep(snapshot);
    PcBwExtend_Land(snapshot);
}

// The land added, which is the first object; 0 triangles if there is none
static u32 Added(const PcBwSnapshot *snapshot) {
    const PcBwObject *object = snapshot->objects;
    return object->flags & PC_BW_OBJECT_ADDED && object->model == 0 ? object->vertexCount / 3 : 0;
}

// Triangles of the object whose middle lies in a block's place
static u32 In(const PcBwSnapshot *snapshot, u32 index, int column, int row) {
    const PcBwObject *object = &snapshot->objects[index];
    u32 count = 0;
    for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3) {
        const PcGxVertex *t = &snapshot->vertices[v];
        const float x = (t[0].clip[0] + t[1].clip[0] + t[2].clip[0]) / 3, z = (t[0].clip[2] + t[1].clip[2] + t[2].clip[2]) / 3;
        count += (int)floorf(x / BLOCK) == column && (int)floorf(z / BLOCK) == row;
    }
    return count;
}

static bool Has(const PcBwSnapshot *snapshot, u32 index, const float at[3], int column, int row) {
    const PcBwObject *object = &snapshot->objects[index];
    for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3) {
        const PcGxVertex *t = &snapshot->vertices[v];
        const float x = (t[0].clip[0] + t[1].clip[0] + t[2].clip[0]) / 3, z = (t[0].clip[2] + t[1].clip[2] + t[2].clip[2]) / 3;
        if ((int)floorf(x / BLOCK) != column || (int)floorf(z / BLOCK) != row)
            continue;
        for (int i = 0; i < 3; i++)
            if (fabsf(t[i].clip[0] - at[0]) < 0.01f && fabsf(t[i].clip[1] - at[1]) < 0.01f && fabsf(t[i].clip[2] - at[2]) < 0.01f)
                return true;
    }
    return false;
}

// A lone block gets eight neighbours that meet it at its heights
static int Lone(void) {
    PcBwSnapshot *snapshot = Map();
    Ground(snapshot, 1, 1, Slope, 0);
    Extend(snapshot);
    CHECK(snapshot->objectCount == 2);
    CHECK(Added(snapshot) == 8 * GROUND); // and no bank: there is no step
    for (int row = 0; row < 3; row++)
        for (int column = 0; column < 3; column++)
            CHECK(In(snapshot, 0, column, row) == (row == 1 && column == 1 ? 0 : GROUND));
    for (int i = 0; i <= CUTS; i++) {
        const float along = BLOCK + i * (float)BLOCK / CUTS;
        for (int side = 0; side < 2; side++) {
            const float line = BLOCK * (1.0f + side);
            const float acrossX[3] = { line, Slope(line, along), along }, acrossZ[3] = { along, Slope(along, line), line };
            CHECK(Has(snapshot, 0, acrossX, side ? 2 : 0, 1));
            CHECK(Has(snapshot, 0, acrossZ, 1, side ? 2 : 0));
        }
    }
    PcBwSnapshot_Free(snapshot);
    return EXIT_SUCCESS;
}

// The sea's rectangles come first among the objects, as sea.c leaves them; what they cover gets no land
static int Sea(void) {
    PcBwSnapshot *snapshot = Map();
    PcBwSnapshot_AddObject(snapshot, PC_BW_TERRAIN, 0);
    Quad(snapshot, 2 * BLOCK, BLOCK, 3 * BLOCK, 2 * BLOCK, NULL, -4);
    Close(snapshot);
    snapshot->objects[0].flags = PC_BW_OBJECT_ADDED;
    Ground(snapshot, 1, 1, Slope, 0);
    Extend(snapshot);
    CHECK(snapshot->objectCount == 3);
    CHECK(Added(snapshot) == 7 * GROUND);
    CHECK(In(snapshot, 0, 2, 1) == 0);
    CHECK(snapshot->objects[1].vertexCount == 6); // the sea stays as it was
    PcBwSnapshot_Free(snapshot);
    return EXIT_SUCCESS;
}

// A block that is there is not laid over, and a step between two places is closed
static int Loaded(void) {
    PcBwSnapshot *snapshot = Map();
    Ground(snapshot, 1, 1, NULL, 0);
    Ground(snapshot, 2, 1, NULL, 0);
    Extend(snapshot);
    CHECK(Added(snapshot) == 10 * GROUND);
    CHECK(In(snapshot, 0, 1, 1) == 0 && In(snapshot, 0, 2, 1) == 0);
    PcBwSnapshot_Free(snapshot);

    snapshot = Map();
    Ground(snapshot, 1, 1, NULL, 0);
    Ground(snapshot, 2, 1, NULL, 24);
    Extend(snapshot);
    CHECK(Added(snapshot) > 10 * GROUND);
    PcBwSnapshot_Free(snapshot);
    return EXIT_SUCCESS;
}

// A block's standing pieces go with it, buildings do not, and some places end where their blocks do
static int Kinds(void) {
    PcBwSnapshot *snapshot = Map();
    Ground(snapshot, 1, 1, NULL, 0);
    PcBwSnapshot_AddObject(snapshot, PC_BW_BUILDING, PC_BW_PIECE);
    Quad(snapshot, 600, 600, 616, 616, NULL, 16);
    Close(snapshot);
    PcBwSnapshot_AddObject(snapshot, PC_BW_BUILDING, 7);
    Quad(snapshot, 900, 900, 916, 916, NULL, 16);
    Close(snapshot);
    Extend(snapshot);
    CHECK(Added(snapshot) == 8 * (GROUND + 2));
    PcBwSnapshot_Free(snapshot);

    snapshot = Map();
    Ground(snapshot, 1, 1, NULL, 0);
    snapshot->encounter.zone = ZONE_CELESTIAL_TOWER;
    Extend(snapshot);
    CHECK(snapshot->objectCount == 1 && snapshot->vertexCount == 3 * GROUND);
    snapshot->encounter.zone = 0;
    snapshot->encounter.environment = PC_BW_INDOOR;
    Extend(snapshot);
    CHECK(snapshot->objectCount == 1 && snapshot->vertexCount == 3 * GROUND);
    PcBwSnapshot_Free(snapshot);
    return EXIT_SUCCESS;
}

int main(void) {
    if (Lone() || Sea() || Loaded() || Kinds())
        return EXIT_FAILURE;
    PcBwSnapshot_FreeKept();
    return EXIT_SUCCESS;
}
