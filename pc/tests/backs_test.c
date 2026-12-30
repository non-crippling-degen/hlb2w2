#include "../battle_world/shapes.h"
#include "check.h"
#include <SDL3/SDL.h>
#include <math.h>

// The sides that the map's things get (battle_world/backs.c), without the game: each case is a thing built by hand on a
// level floor, x east, y up, z south. The field's camera looks from the south, so what is left out is the north.
enum { SIDE = 2, FRONT = 1, ROOF = 3 };

static PcBwSnapshot *Floor(void) {
    PcBwSnapshot *snapshot = SDL_calloc(1, sizeof(*snapshot));
    const float far = 4096;
    PcGxVertex ground[6] = { { .clip = { -far, 0, -far, 1 } }, { .clip = { -far, 0, far, 1 } },
                             { .clip = { far, 0, far, 1 } },   { .clip = { -far, 0, -far, 1 } },
                             { .clip = { far, 0, far, 1 } },   { .clip = { far, 0, -far, 1 } } };
    PcBwObject *object = PcBwSnapshot_AddObject(snapshot, PC_BW_TERRAIN, 0);
    CHECK(object && PcBwSnapshot_AddVertices(snapshot, ground, 6));
    object->vertexCount = 6;
    object->min[0] = object->min[2] = -far;
    object->max[0] = object->max[2] = far;
    return snapshot;
}

static u32 Begin(PcBwSnapshot *snapshot) {
    CHECK(PcBwSnapshot_AddObject(snapshot, PC_BW_BUILDING, 100 + snapshot->objectCount));
    return snapshot->objectCount - 1;
}

// A face of four corners, which go round against the clock as seen from its front, drawn from the front alone
static void Quad(PcBwSnapshot *snapshot, u32 index, const float corners[4][3], u32 texture) {
    static const int order[6] = { 0, 1, 2, 0, 2, 3 };
    PcGxVertex made[6];
    SDL_zeroa(made);
    for (int i = 0; i < 6; i++) {
        SDL_memcpy(made[i].clip, corners[order[i]], 3 * sizeof(float));
        made[i].clip[3] = 1;
        // A texel to the unit, read from the map's east and from the ground
        made[i].uv[0] = corners[order[i]][0] + corners[order[i]][2];
        made[i].uv[1] = -corners[order[i]][1];
        made[i].color[0] = made[i].color[1] = made[i].color[2] = made[i].color[3] = 1;
        made[i].texture = texture;
        made[i].polygon = 0x80;
    }
    CHECK(PcBwSnapshot_AddVertices(snapshot, made, 6));
    PcBwObject *object = &snapshot->objects[index];
    for (int c = 0; c < 4; c++)
        for (int i = 0; i < 3; i++) {
            object->min[i] = object->vertexCount || c ? SDL_min(object->min[i], corners[c][i]) : corners[c][i];
            object->max[i] = object->vertexCount || c ? SDL_max(object->max[i], corners[c][i]) : corners[c][i];
        }
    object->vertexCount += 6;
}

// Four walls with their fronts outside, between two heights; without the north one if open
static void Walls(PcBwSnapshot *snapshot, u32 index, float x0, float z0, float x1, float z1, float low, float high,
                  bool open) {
    const float south[4][3] = { { x0, low, z1 }, { x1, low, z1 }, { x1, high, z1 }, { x0, high, z1 } };
    const float west[4][3] = { { x0, low, z0 }, { x0, low, z1 }, { x0, high, z1 }, { x0, high, z0 } };
    const float east[4][3] = { { x1, low, z1 }, { x1, low, z0 }, { x1, high, z0 }, { x1, high, z1 } };
    const float north[4][3] = { { x1, low, z0 }, { x0, low, z0 }, { x0, high, z0 }, { x1, high, z0 } };
    Quad(snapshot, index, south, FRONT);
    Quad(snapshot, index, west, SIDE);
    Quad(snapshot, index, east, SIDE);
    if (!open)
        Quad(snapshot, index, north, SIDE);
}

// A level face that looks up
static void Top(PcBwSnapshot *snapshot, u32 index, float x0, float z0, float x1, float z1, float height) {
    const float top[4][3] = { { x0, height, z1 }, { x1, height, z1 }, { x1, height, z0 }, { x0, height, z0 } };
    Quad(snapshot, index, top, ROOF);
}

// Part of a round wall about a line through (0, 0): upright, or lying along x at a height. Its fronts are outside.
// turned is the same once more, half about the line and a little inside, as the map's `close` builder leaves a can
static void Arc(PcBwSnapshot *snapshot, u32 index, bool lying, float height, float radius, int facets, float sweep,
                bool turned) {
    const float length = 40, within = turned ? -0.985f : 1;
    for (int k = 0; k < facets; k++) {
        const float a = sweep * k / facets, b = sweep * (k + 1) / facets;
        const float from[2] = { SDL_cosf(a) * radius * within, SDL_sinf(a) * radius * within };
        const float to[2] = { SDL_cosf(b) * radius * within, SDL_sinf(b) * radius * within };
        if (lying) {
            const float face[4][3] = { { 0, height + from[1], from[0] },
                                       { length, height + from[1], from[0] },
                                       { length, height + to[1], to[0] },
                                       { 0, height + to[1], to[0] } };
            Quad(snapshot, index, face, SIDE);
        } else {
            const float face[4][3] = {
                { to[0], 0, to[1] }, { from[0], 0, from[1] }, { from[0], height, from[1] }, { to[0], height, to[1] }
            };
            Quad(snapshot, index, face, SIDE);
        }
    }
}

static void Normal(const PcGxVertex *t, float normal[3]) {
    float e1[3], e2[3];
    for (int i = 0; i < 3; i++) {
        e1[i] = t[1].clip[i] - t[0].clip[i];
        e2[i] = t[2].clip[i] - t[0].clip[i];
    }
    normal[0] = e1[1] * e2[2] - e1[2] * e2[1];
    normal[1] = e1[2] * e2[0] - e1[0] * e2[2];
    normal[2] = e1[0] * e2[1] - e1[1] * e2[0];
}

// How many vertices a thing gained
static u32 Gained(PcBwSnapshot *snapshot, u32 index) {
    const u32 before = snapshot->objects[index].vertexCount;
    PcBwBacks_Run(snapshot);
    return snapshot->objects[index].vertexCount - before;
}

int main(void) {
    const float pi = 3.14159265f;
    // A house that was modelled for the south: a front, two sides and a roof. It gets one plain wall in the north, as
    // wide and as high as the gap, with its side's picture and not the front's, a little darker
    {
        PcBwSnapshot *map = Floor();
        const u32 house = Begin(map);
        Walls(map, house, 0, 0, 32, 24, 0, 20, true);
        Top(map, house, 0, 0, 32, 24, 20);
        const u32 old = map->objects[house].vertexCount, gained = Gained(map, house);
        CHECK(gained >= 6 && gained % 3 == 0);
        const PcGxVertex *made = map->vertices + map->objects[house].firstVertex + old;
        float area = 0;
        for (u32 v = 0; v < gained; v += 3) {
            float normal[3];
            Normal(&made[v], normal);
            CHECK(fabsf(normal[0]) < 1e-3f && fabsf(normal[1]) < 1e-3f && normal[2] < 0);
            area += -normal[2] / 2;
            for (int c = 0; c < 3; c++) {
                const PcGxVertex *corner = &made[v + c];
                CHECK(fabsf(corner->clip[2]) < 1e-3f && corner->clip[0] > -1e-3f && corner->clip[0] < 32.001f);
                CHECK(corner->clip[1] > -1e-3f && corner->clip[1] < 20.001f);
                CHECK(corner->texture == SIDE && fabsf(corner->color[0] - 0.85f) < 1e-3f);
                // Texel for texel at the side's own height
                CHECK(fabsf(corner->uv[1] + corner->clip[1]) < 1e-2f);
            }
        }
        CHECK(fabsf(area - 32 * 20) < 0.5f);
        // What is whole gets nothing more
        CHECK(Gained(map, house) == 0);
        PcBwSnapshot_Free(map);
    }
    // Half a tank becomes round: each of its faces once more on the other side of its middle
    {
        PcBwSnapshot *map = Floor();
        const u32 tank = Begin(map);
        Arc(map, tank, false, 16, 8, 8, pi, false);
        const u32 old = map->objects[tank].vertexCount, gained = Gained(map, tank);
        CHECK(gained == old);
        const PcGxVertex *made = map->vertices + map->objects[tank].firstVertex + old;
        for (u32 v = 0; v < gained; v += 3) {
            float normal[3], middle[3] = { 0, 0, 0 };
            Normal(&made[v], normal);
            for (int c = 0; c < 3; c++) {
                CHECK(fabsf(hypotf(made[v + c].clip[0], made[v + c].clip[2]) - 8) < 1e-2f &&
                      made[v + c].clip[2] < 1e-2f);
                for (int i = 0; i < 3; i++)
                    middle[i] += made[v + c].clip[i] / 3;
            }
            // Its front is outside
            CHECK(normal[0] * middle[0] + normal[2] * middle[2] > 0 && fabsf(normal[1]) < 1e-3f);
        }
        PcBwSnapshot_Free(map);
    }
    // A can that is whole already, its back a little inside its front, stays as it is
    {
        PcBwSnapshot *map = Floor();
        const u32 can = Begin(map);
        Arc(map, can, false, 16, 8, 8, pi, false);
        Arc(map, can, false, 16, 8, 8, pi, true);
        CHECK(Gained(map, can) == 0);
        PcBwSnapshot_Free(map);
    }
    // The upper half of a pipe that hangs in the air gets its lower half; one that lies on the ground does not
    {
        PcBwSnapshot *map = Floor();
        const u32 high = Begin(map);
        Arc(map, high, true, 28, 4, 4, pi, false);
        const u32 old = map->objects[high].vertexCount, gained = Gained(map, high);
        CHECK(gained == old);
        const PcGxVertex *made = map->vertices + map->objects[high].firstVertex + old;
        for (u32 v = 0; v < gained; v++)
            CHECK(made[v].clip[1] < 28.01f && made[v].clip[1] > 23.99f &&
                  fabsf(hypotf(made[v].clip[1] - 28, made[v].clip[2]) - 4) < 1e-2f);
        const u32 low = Begin(map);
        Arc(map, low, true, 0, 4, 4, pi, false);
        CHECK(Gained(map, low) == 0);
        PcBwSnapshot_Free(map);
    }
    // Pipes of the ground's own mesh, a top, a front and two ends each: one that hangs gets its north side and its
    // underside, and one as low as the ground does not
    {
        PcBwSnapshot *map = Floor();
        for (int low = 0; low < 2; low++) {
            const float foot = low ? 0.0f : 26, x = low ? 400.0f : 0;
            Walls(map, 0, x, 0, x + 200, 4, foot, foot + 4, true);
            Top(map, 0, x, 0, x + 200, 4, foot + 4);
        }
        const u32 ground = map->objects[0].vertexCount, first = map->vertexCount;
        PcBwBacks_Run(map);
        CHECK(map->objects[0].vertexCount == ground && map->objectCount == 2);
        const PcBwObject *made = &map->objects[1];
        CHECK(made->kind == PC_BW_TERRAIN && made->flags == PC_BW_OBJECT_ADDED && made->firstVertex == first);
        float north = 0, under = 0;
        for (u32 v = first; v < first + made->vertexCount; v += 3) {
            float normal[3];
            Normal(&map->vertices[v], normal);
            CHECK(map->vertices[v].clip[0] < 201 && fabsf(normal[0]) < 1e-2f);
            CHECK(normal[1] < 1e-2f && normal[2] < 1e-2f);
            north -= normal[2] / 2;
            under -= normal[1] / 2;
        }
        CHECK(fabsf(north - 800) < 1 && fabsf(under - 800) < 1);
        PcBwSnapshot_Free(map);
    }
    // An arch of the ground's that hangs is no slab: it stays as it is
    {
        PcBwSnapshot *map = Floor();
        for (int half = 0; half < 2; half++) {
            const float x0 = half ? 100.0f : 0, x1 = x0 + 100, a = half ? 32.0f : 26, b = half ? 26.0f : 32;
            const float south[4][3] = { { x0, a, 40 }, { x1, b, 40 }, { x1, b + 4, 40 }, { x0, a + 4, 40 } };
            const float top[4][3] = { { x0, a + 4, 40 }, { x1, b + 4, 40 }, { x1, b + 4, 0 }, { x0, a + 4, 0 } };
            Quad(map, 0, south, FRONT);
            Quad(map, 0, top, ROOF);
        }
        const u32 vertices = map->vertexCount;
        PcBwBacks_Run(map);
        CHECK(map->objectCount == 1 && map->vertexCount == vertices);
        PcBwSnapshot_Free(map);
    }
    // The rail of a flight of stairs, its front, its top and its ends: its back slopes as its front does
    {
        PcBwSnapshot *map = Floor();
        const u32 rail = Begin(map);
        const float south[4][3] = { { 0, 34, 2 }, { 32, 3, 2 }, { 32, 11, 2 }, { 0, 42, 2 } };
        const float top[4][3] = { { 0, 42, 2 }, { 32, 11, 2 }, { 32, 11, 0 }, { 0, 42, 0 } };
        const float west[4][3] = { { 0, 34, 0 }, { 0, 34, 2 }, { 0, 42, 2 }, { 0, 42, 0 } };
        const float east[4][3] = { { 32, 3, 2 }, { 32, 3, 0 }, { 32, 11, 0 }, { 32, 11, 2 } };
        Quad(map, rail, south, FRONT);
        Quad(map, rail, top, ROOF);
        Quad(map, rail, west, SIDE);
        Quad(map, rail, east, SIDE);
        const u32 old = map->objects[rail].vertexCount, gained = Gained(map, rail);
        const PcGxVertex *made = map->vertices + map->objects[rail].firstVertex + old;
        float area = 0;
        for (u32 v = 0; v < gained; v += 3) {
            float normal[3];
            Normal(&made[v], normal);
            area -= normal[2] / 2;
            for (int c = 0; c < 3; c++) {
                const float *at = made[v + c].clip, foot = 34 - at[0] * 31 / 32;
                CHECK(normal[2] < 0 && fabsf(at[2]) < 1e-3f && made[v + c].texture == FRONT);
                CHECK(at[1] > foot - 1e-2f && at[1] < foot + 8.01f);
            }
        }
        CHECK(fabsf(area - 32 * 8) < 0.1f);
        PcBwSnapshot_Free(map);
    }
    // What has nothing missing gains nothing
    {
        PcBwSnapshot *map = Floor();
        // A house that is whole, with a roof over its porch in the south and eaves in the north on two posts each
        const u32 porch = Begin(map);
        Walls(map, porch, 0, 0, 32, 24, 0, 20, false);
        Top(map, porch, 0, 0, 32, 24, 20);
        Top(map, porch, 0, 24, 32, 34, 12);
        Top(map, porch, 0, -8, 32, 0, 12);
        for (int post = 0; post < 4; post++) {
            const float x = post & 1 ? 30 : 0, z = post & 2 ? 32 : -8;
            Walls(map, porch, x, z, x + 2, z + 2, 0, 12, false);
        }
        CHECK(Gained(map, porch) == 0);
        // A table: a top on four legs
        const u32 table = Begin(map);
        Top(map, table, 100, 0, 116, 12, 10);
        for (int leg = 0; leg < 4; leg++) {
            const float x = leg & 1 ? 114 : 100, z = leg & 2 ? 10 : 0;
            Walls(map, table, x, z, x + 2, z + 2, 0, 10, false);
        }
        CHECK(Gained(map, table) == 0);
        // A parasol: a cone on a pole
        const u32 parasol = Begin(map);
        for (int k = 0; k < 8; k++) {
            const float a = 2 * pi * k / 8, b = 2 * pi * (k + 1) / 8;
            const float cloth[4][3] = { { 150 + SDL_cosf(b) * 10, 18, SDL_sinf(b) * 10 },
                                        { 150 + SDL_cosf(a) * 10, 18, SDL_sinf(a) * 10 },
                                        { 150, 24, 0 },
                                        { 150, 24, 0 } };
            Quad(map, parasol, cloth, ROOF);
        }
        Walls(map, parasol, 149.5f, -0.5f, 150.5f, 0.5f, 0, 22, false);
        CHECK(Gained(map, parasol) == 0);
        // A fence: pictures in a row, and one across them at their end
        const u32 fence = Begin(map);
        for (int panel = 0; panel < 3; panel++) {
            const float x = 200 + panel * 16.0f;
            const float picture[4][3] = { { x, 0, 0 }, { x + 16, 0, 0 }, { x + 16, 8, 0 }, { x, 8, 0 } };
            Quad(map, fence, picture, FRONT);
        }
        const float across[4][3] = { { 248, 0, 16 }, { 248, 0, 0 }, { 248, 8, 0 }, { 248, 8, 16 } };
        Quad(map, fence, across, FRONT);
        CHECK(Gained(map, fence) == 0);
        // A sign: a board on a post
        const u32 sign = Begin(map);
        const float board[4][3] = { { 300, 8, 1 }, { 312, 8, 1 }, { 312, 16, 1 }, { 300, 16, 1 } };
        Quad(map, sign, board, FRONT);
        Walls(map, sign, 305, -1, 307, 1, 0, 12, false);
        CHECK(Gained(map, sign) == 0);
        PcBwSnapshot_Free(map);
    }
    return 0;
}
