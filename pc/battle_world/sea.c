// The water of a battle's map. The sea is one level picture drawn twice, a clear surface over a solid bed. Where the
// loaded map ends in it, both go on past the edge as they lay, out to the horizon, thinning into the haze that lies
// there. This comes before a place is looked for, which may then look out over it. And in a battle on the water, the
// walk grid takes the height of the water that is drawn, which lies some way under the height people surf at.
#include "world.h"
#include <SDL3/SDL.h>
#include <math.h>

// In map units: how far the bed may lie under the surface; how far over the surface the shore may rise where the map
// still ends in the sea; from where on the sea thins, and how much of it is left at its end; and how far the drawn water may lie from the height the walk grid gives it
static const float deep = 24, shore = 12, thins = 1000, ends = PC_BW_SEA_ENDS, left = 0.35f, apart = 12;

// The map from above, a cell to a grid square: what lies in the middle of each, and the height of the highest ground
// there. It covers whole chunks of the map, and says of each on which sides the map goes on as sea past it.
enum { CHUNK = 32, WIDEST = 8 * CHUNK, BLOCK = 16 };
enum { NOTHING, LAND, SEA, KIND = 3, FILLED = 4 };
enum { WEST = 1, EAST = 2, NORTH = 4, SOUTH = 8 };
typedef struct {
    int width, depth;
    float originX, originZ;
    float *heights;
    u8 *cells;
    u8 sides[WIDEST / CHUNK][WIDEST / CHUNK];
} Plan;

static void Plan_Free(Plan *plan) {
    SDL_free(plan->heights);
    SDL_free(plan->cells);
}

// The sea's surface and its bed, each by a triangle of it
typedef struct {
    PcGxVertex surface[3], bed[3];
} Sea;

static bool Level(const PcGxVertex *t) {
    return fabsf(t[0].clip[1] - t[1].clip[1]) < 0.1f && fabsf(t[0].clip[1] - t[2].clip[1]) < 0.1f;
}

// Seen from above
static float Area(const PcGxVertex *t) {
    return fabsf((t[1].clip[0] - t[0].clip[0]) * (t[2].clip[2] - t[0].clip[2]) - (t[2].clip[0] - t[0].clip[0]) * (t[1].clip[2] - t[0].clip[2])) / 2;
}

static bool SamePicture(const PcGxVertex *a, const PcGxVertex *b) {
    return a->texture == b->texture && a->palette == b->palette;
}

// The next triangle of the terrain from v on that is level and repeats its picture both ways; vertexCount at the end
static u32 NextLevel(const PcBwSnapshot *snapshot, u32 v, bool clear) {
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        u32 end = object->firstVertex + object->vertexCount;
        if (object->kind != PC_BW_TERRAIN || end <= v)
            continue;
        for (u32 at = SDL_max(object->firstVertex, v); at + 2 < end; at += 3) {
            const PcGxVertex *t = &snapshot->vertices[at];
            if ((t->color[3] < 1) == clear && (t->texture & (3u << 16)) == 3u << 16 && ((t->texture >> 26) & 7) && Level(t) && Area(t) > 0.1f)
                return at;
        }
    }
    return snapshot->vertexCount;
}

static bool FindSea(Sea *sea, const PcBwSnapshot *snapshot) {
    const PcGxVertex *last = NULL;
    for (u32 v = 0; (v = NextLevel(snapshot, v, true)) < snapshot->vertexCount; v += 3) {
        const PcGxVertex *surface = &snapshot->vertices[v];
        if (last && SamePicture(surface, last))
            continue;
        last = surface;
        for (u32 under = 0; (under = NextLevel(snapshot, under, false)) < snapshot->vertexCount; under += 3) {
            const PcGxVertex *bed = &snapshot->vertices[under];
            if (!SamePicture(surface, bed) || bed->clip[1] >= surface->clip[1] || bed->clip[1] < surface->clip[1] - deep)
                continue;
            SDL_memcpy(sea->surface, surface, sizeof(sea->surface));
            SDL_memcpy(sea->bed, bed, sizeof(sea->bed));
            return true;
        }
    }
    return false;
}

// sea may be NULL: then the plan tells only heights
static bool Plan_Draw(Plan *plan, const PcBwSnapshot *snapshot, const Sea *sea) {
    SDL_zerop(plan);
    int first[2] = { 0, 0 }, last[2] = { 0, 0 };
    for (int axis = 0; axis < 2; axis++) {
        float min = 1e30f, max = -1e30f;
        for (u32 i = 0; i < snapshot->objectCount; i++) {
            const PcBwObject *object = &snapshot->objects[i];
            if (object->kind == PC_BW_TERRAIN) {
                min = fminf(min, object->min[axis * 2]);
                max = fmaxf(max, object->max[axis * 2]);
            }
        }
        if (min >= max)
            return false;
        // Round the player, if the map is larger than a plan may be
        const float chunk = CHUNK * PC_BW_TILE;
        int player = (int)floorf(snapshot->encounter.player[axis * 2] / chunk);
        first[axis] = SDL_max((int)floorf(min / chunk), player - WIDEST / CHUNK / 2) * CHUNK;
        last[axis] = SDL_min((int)ceilf(max / chunk), player + WIDEST / CHUNK / 2) * CHUNK;
        if (first[axis] >= last[axis])
            return false;
    }
    plan->width = last[0] - first[0];
    plan->depth = last[1] - first[1];
    plan->originX = (float)(first[0] * PC_BW_TILE);
    plan->originZ = (float)(first[1] * PC_BW_TILE);
    size_t count = (size_t)(plan->width * plan->depth);
    plan->heights = SDL_malloc(count * sizeof(*plan->heights));
    plan->cells = SDL_calloc(count, 1);
    if (!plan->heights || !plan->cells) {
        Plan_Free(plan);
        return false;
    }
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        for (u32 v = object->firstVertex; object->kind == PC_BW_TERRAIN && v + 2 < object->firstVertex + object->vertexCount; v += 3) {
            const PcGxVertex *t = &snapshot->vertices[v];
            const float *a = t[0].clip, *b = t[1].clip, *c = t[2].clip;
            float area = (b[0] - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (b[2] - a[2]);
            if (fabsf(area) < 1e-3f)
                continue;
            bool wet = sea && SamePicture(t, sea->surface) && Level(t) && a[1] < sea->surface->clip[1] + 1;
            // The cells whose middles lie in its bounds
            int x0 = (int)ceilf((fminf(fminf(a[0], b[0]), c[0]) - plan->originX) / PC_BW_TILE - 0.5f);
            int x1 = (int)floorf((fmaxf(fmaxf(a[0], b[0]), c[0]) - plan->originX) / PC_BW_TILE - 0.5f);
            int z0 = (int)ceilf((fminf(fminf(a[2], b[2]), c[2]) - plan->originZ) / PC_BW_TILE - 0.5f);
            int z1 = (int)floorf((fmaxf(fmaxf(a[2], b[2]), c[2]) - plan->originZ) / PC_BW_TILE - 0.5f);
            for (int row = SDL_max(z0, 0); row <= SDL_min(z1, plan->depth - 1); row++)
                for (int column = SDL_max(x0, 0); column <= SDL_min(x1, plan->width - 1); column++) {
                    float x = plan->originX + (column + 0.5f) * PC_BW_TILE - a[0];
                    float z = plan->originZ + (row + 0.5f) * PC_BW_TILE - a[2];
                    float s = (x * (c[2] - a[2]) - (c[0] - a[0]) * z) / area;
                    float r = ((b[0] - a[0]) * z - x * (b[2] - a[2])) / area;
                    if (s < -1e-4f || r < -1e-4f || s + r > 1.0001f)
                        continue;
                    int cell = row * plan->width + column;
                    float height = a[1] + s * (b[1] - a[1]) + r * (c[1] - a[1]);
                    if (plan->cells[cell] == NOTHING || height > plan->heights[cell])
                        plan->heights[cell] = height;
                    plan->cells[cell] = wet ? SEA : SDL_max(plan->cells[cell], LAND);
                }
        }
    }
    for (size_t cell = 0; sea && cell < count; cell++)
        if (plan->cells[cell] == SEA && plan->heights[cell] > sea->surface->clip[1] + shore)
            plan->cells[cell] = LAND;
    return true;
}

static u8 *Cell(const Plan *plan, int column, int row) {
    return &plan->cells[row * plan->width + column];
}

// Whether the map ends in the sea on one side of a chunk: a fourth of what lies outermost there is sea
static bool EndsInSea(const Plan *plan, int chunkX, int chunkZ, u8 side) {
    int sea = 0;
    for (int along = 0; along < CHUNK; along++)
        for (int inward = 0; inward < CHUNK; inward++) {
            int across = side == WEST || side == NORTH ? inward : CHUNK - 1 - inward;
            bool sideways = side == WEST || side == EAST;
            u8 kind = *Cell(plan, chunkX * CHUNK + (sideways ? across : along), chunkZ * CHUNK + (sideways ? along : across));
            if (kind == NOTHING)
                continue;
            sea += kind == SEA;
            break;
        }
    return sea >= CHUNK / 4;
}

// Decides what the empty cells are. A chunk that is not loaded (props of its neighbours may still reach into it) is
// sea if a loaded one beside it ends in the sea there; a gap at the edge of a loaded chunk takes after that chunk's side.
static void Plan_Fill(Plan *plan) {
    static const struct {
        u8 side, facing;
        int x, z;
    } ways[4] = { { WEST, EAST, -1, 0 }, { EAST, WEST, 1, 0 }, { NORTH, SOUTH, 0, -1 }, { SOUTH, NORTH, 0, 1 } };
    const int chunksX = plan->width / CHUNK, chunksZ = plan->depth / CHUNK;
    bool loaded[WIDEST / CHUNK][WIDEST / CHUNK] = { { false } };
    for (int z = 0; z < chunksZ; z++)
        for (int x = 0; x < chunksX; x++) {
            int drawn = 0;
            for (int cell = 0; cell < CHUNK * CHUNK; cell++)
                drawn += *Cell(plan, x * CHUNK + cell % CHUNK, z * CHUNK + cell / CHUNK) != NOTHING;
            loaded[z][x] = drawn >= CHUNK * CHUNK / 2;
            for (int i = 0; i < 4 && loaded[z][x]; i++)
                plan->sides[z][x] |= EndsInSea(plan, x, z, ways[i].side) ? ways[i].side : 0;
        }
    // Where more than half of the map's outer sides are sea, it is a coast or an island, and past its land lies sea too:
    // a stretch of haze there would cut the sea off along a straight line
    int outer = 0, sea = 0;
    for (int pass = 0; pass < 2; pass++)
        for (int z = 0; z < chunksZ; z++)
            for (int x = 0; x < chunksX; x++)
                for (int i = 0; i < 4 && loaded[z][x]; i++) {
                    int besideX = x + ways[i].x, besideZ = z + ways[i].z;
                    if (besideX >= 0 && besideZ >= 0 && besideX < chunksX && besideZ < chunksZ && loaded[besideZ][besideX])
                        continue;
                    if (pass && sea * 2 > outer)
                        plan->sides[z][x] |= ways[i].side;
                    else if (!pass) {
                        outer++;
                        sea += (plan->sides[z][x] & ways[i].side) != 0;
                    }
                }
    // First the ones beside a loaded chunk, then the corners between those
    for (int corners = 0; corners < 2; corners++)
        for (int z = 0; z < chunksZ; z++)
            for (int x = 0; x < chunksX; x++) {
                bool beside = false, wet = false;
                for (int i = 0; i < 4 && !loaded[z][x]; i++) {
                    int besideX = x + ways[i].x, besideZ = z + ways[i].z;
                    if (besideX < 0 || besideZ < 0 || besideX >= chunksX || besideZ >= chunksZ)
                        continue;
                    beside |= loaded[besideZ][besideX];
                    wet |= (corners || loaded[besideZ][besideX]) && plan->sides[besideZ][besideX] & ways[i].facing;
                }
                if (wet && beside != corners)
                    plan->sides[z][x] = WEST | EAST | NORTH | SOUTH;
            }
    for (int z = 0; z < chunksZ; z++)
        for (int x = 0; x < chunksX; x++)
            for (int cell = 0; cell < CHUNK * CHUNK; cell++) {
                int column = cell % CHUNK, row = cell / CHUNK;
                u8 *kind = Cell(plan, x * CHUNK + column, z * CHUNK + row);
                // The side a gap in a loaded chunk is nearest to
                int near = SDL_min(SDL_min(column, CHUNK - 1 - column), SDL_min(row, CHUNK - 1 - row));
                u8 side = near == column ? WEST : near == CHUNK - 1 - column ? EAST : near == row ? NORTH : SOUTH;
                if (*kind == NOTHING || (*kind == LAND && !loaded[z][x]))
                    *kind = FILLED | (plan->sides[z][x] & side ? SEA : LAND);
            }
}

// Whether the sea is at a cell, inside the plan or past its edge, where the map goes on as its outermost chunks end
static bool Wet(const Plan *plan, int column, int row) {
    u8 sides = (column < 0 ? WEST : column >= plan->width ? EAST : 0) | (row < 0 ? NORTH : row >= plan->depth ? SOUTH : 0);
    column = SDL_clamp(column, 0, plan->width - 1);
    row = SDL_clamp(row, 0, plan->depth - 1);
    return sides ? (plan->sides[row / CHUNK][column / CHUNK] & sides) != 0 : (*Cell(plan, column, row) & KIND) == SEA;
}

// A rectangle of the sea, in cells: the bed and then the surface over it, with their pictures laid on as they lie on
// the map. Returns how many vertices were added.
static u32 Lay(PcBwSnapshot *snapshot, const Plan *plan, const Sea *sea, int x0, int z0, int x1, int z1) {
    const float x[2] = { plan->originX + x0 * PC_BW_TILE, plan->originX + x1 * PC_BW_TILE };
    const float z[2] = { plan->originZ + z0 * PC_BW_TILE, plan->originZ + z1 * PC_BW_TILE };
    const float *at = snapshot->encounter.player;
    if (hypotf(at[0] - SDL_clamp(at[0], x[0], x[1]), at[2] - SDL_clamp(at[2], z[0], z[1])) > ends)
        return 0;
    static const u8 corners[6][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } };
    PcGxVertex out[12];
    for (int layer = 0; layer < 2; layer++) {
        const PcGxVertex *t = layer ? sea->surface : sea->bed;
        const float *a = t[0].clip, *b = t[1].clip, *c = t[2].clip;
        float area = (b[0] - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (b[2] - a[2]);
        for (int i = 0; i < 6; i++) {
            PcGxVertex *v = &out[layer * 6 + i];
            *v = *t;
            v->clip[0] = x[corners[i][0]];
            v->clip[2] = z[corners[i][1]];
            float dx = v->clip[0] - a[0], dz = v->clip[2] - a[2];
            float s = (dx * (c[2] - a[2]) - (c[0] - a[0]) * dz) / area, r = ((b[0] - a[0]) * dz - dx * (b[2] - a[2])) / area;
            for (int axis = 0; axis < 2; axis++)
                v->uv[axis] = t[0].uv[axis] + s * (t[1].uv[axis] - t[0].uv[axis]) + r * (t[2].uv[axis] - t[0].uv[axis]);
            float far = (hypotf(v->clip[0] - at[0], v->clip[2] - at[2]) - thins) / (ends - thins);
            v->color[3] *= 1 - (1 - left) * SDL_clamp(far, 0.0f, 1.0f);
            v->polygon |= 0xc0;
        }
    }
    return PcBwSnapshot_AddVertices(snapshot, out, 12) ? 12 : 0;
}

void PcBwSea_Extend(PcBwSnapshot *snapshot, bool seaward[PC_BW_BEARINGS], float *level) {
    SDL_memset(seaward, 0, PC_BW_BEARINGS * sizeof(*seaward));
    Sea sea;
    Plan plan;
    if ((snapshot->encounter.environment != PC_BW_LAND && snapshot->encounter.environment != PC_BW_SURF) ||
        !FindSea(&sea, snapshot) || !Plan_Draw(&plan, snapshot, &sea))
        return;
    *level = sea.surface->clip[1];
    u32 added = 0;
    Plan_Fill(&plan);
    // Blocks along each axis: over the plan a cell deep, so that they follow the map's edge, and past it larger
    // the further out they lie
    static const int rings[] = { 16, 48, 112, 176 };
    enum { RINGS = SDL_arraysize(rings) };
    for (int row = -RINGS; row < plan.depth + RINGS; row++) {
        int z0 = row < 0 ? -rings[-row - 1] : row < plan.depth ? row : plan.depth + (row > plan.depth ? rings[row - plan.depth - 1] : 0);
        int z1 = row < -1 ? -rings[-row - 2] : row < 0 ? 0 : row < plan.depth ? row + 1 : plan.depth + rings[row - plan.depth];
        for (int ring = 0; ring < RINGS; ring++) {
            int near = ring ? rings[ring - 1] : 0;
            if (Wet(&plan, -1, row))
                added += Lay(snapshot, &plan, &sea, -rings[ring], z0, -near, z1);
            if (Wet(&plan, plan.width, row))
                added += Lay(snapshot, &plan, &sea, plan.width + near, z0, plan.width + rings[ring], z1);
        }
        bool outside = row < 0 || row >= plan.depth;
        for (int from = 0, to; from < plan.width; from = to) {
            to = from + 1;
            if (!Wet(&plan, from, row) || !(outside || plan.cells[row * plan.width + from] & FILLED))
                continue;
            while (to < plan.width && to < from + BLOCK && Wet(&plan, to, row) &&
                   (outside || plan.cells[row * plan.width + to] & FILLED))
                to++;
            added += Lay(snapshot, &plan, &sea, from, z0, to, z1);
        }
    }
    for (int i = 0; i < PC_BW_BEARINGS; i++) {
        const float *at = snapshot->encounter.player;
        float bearing = (float)i / PC_BW_BEARINGS * 2 * SDL_PI_F;
        seaward[i] = Wet(&plan, (int)floorf((at[0] + sinf(bearing) * ends - plan.originX) / PC_BW_TILE),
                         (int)floorf((at[2] + cosf(bearing) * ends - plan.originZ) / PC_BW_TILE));
    }
    Plan_Free(&plan);
    if (!added || !PcBwSnapshot_AddObject(snapshot, PC_BW_TERRAIN, 0))
        return;
    // First of all the objects: what is clear is drawn in their order, and the far sea lies behind the rest
    SDL_memmove(snapshot->objects + 1, snapshot->objects, (snapshot->objectCount - 1) * sizeof(*snapshot->objects));
    snapshot->objects[0] = (PcBwObject){ .firstVertex = snapshot->vertexCount - added, .vertexCount = added,
                                         .kind = PC_BW_TERRAIN, .flags = PC_BW_OBJECT_ADDED };
    SDL_Log("Battle world: the sea goes on past the map, %u triangles", (unsigned)(added / 3));
}

void PcBwSea_Level(PcBwSnapshot *snapshot) {
    PcBwGrid *grid = &snapshot->grid;
    Plan plan;
    if (!Plan_Draw(&plan, snapshot, NULL))
        return;
    for (int row = 0; row < grid->depth; row++)
        for (int column = 0; column < grid->width; column++) {
            int at = row * grid->width + column;
            int x = (int)floorf((grid->originX + (column + 0.5f) * PC_BW_TILE - plan.originX) / PC_BW_TILE);
            int z = (int)floorf((grid->originZ + (row + 0.5f) * PC_BW_TILE - plan.originZ) / PC_BW_TILE);
            if ((grid->tiles[at] & PC_BW_TILE_KIND) != PC_BW_WATER || x < 0 || z < 0 || x >= plan.width || z >= plan.depth)
                continue;
            int cell = z * plan.width + x;
            if (plan.cells[cell] != NOTHING && fabsf(plan.heights[cell] - grid->heights[at]) < apart)
                grid->heights[at] = plan.heights[cell];
        }
    Plan_Free(&plan);
}
