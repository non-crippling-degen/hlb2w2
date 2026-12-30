// The field has only the blocks round the player loaded, and a battle looks along the ground, where they end in haze
// a short way off. Every place round them that has no block is filled with the block beside it, turned over about the
// line its ground ends on, as scenery/edges.c does for the field, with the same places left alone and the same banks
// where two heights meet. The blocks are copied as the field drew them, before anything is mended or made anew, and
// laid once the battle has its place, so no place is chosen, walked or judged by what is here. Buildings are left out,
// and so is what the sea already covers.
#include "world.h"
#include "constants/zones.h"
#include <SDL3/SDL.h>
#include <math.h>

// A block's width; places along each side of those looked at, with an empty one round the ring; a bank's lengths
enum { BLOCK = 32 * PC_BW_TILE, GRID = 8, LINES = 32 };
// Cells a side of the plan of where the sea lies, a square to a cell
enum { CELLS = GRID * BLOCK / PC_BW_TILE };
enum { WEST = 1, EAST = 2, NORTH = 4, SOUTH = 8, ALL = 15 };
// Places that do not go on to every side, and the sides they go on to
static const struct {
    u16 zone;
    u8 sides;
} rules[] = {
    { ZONE_ASPERTIA_CITY, WEST | EAST | SOUTH }, // to the north the lookout has its far country
    { ZONE_CELESTIAL_TOWER, 0 }, // a tower's top, over clouds
    { ZONE_VICTORY_ROAD_2, 0 },  // one model over all its blocks
    { ZONE_MARINE_TUBE, 0 },     // a tunnel under the sea
};

// A loaded block: its vertices and its level triangles among those copied, and where its ground ends along x, then z
typedef struct {
    u32 first, count, levelFirst, levelCount;
    float ends[2][2];
} Block;
// Something drawn in a block's place: the block itself or one turned over, each axis by itself, map' = map * turn + move
typedef struct {
    const Block *block;
    float turn[2], move[2], ends[2][2];
} Place;

// The blocks of the battle's map as the field drew them, from the capture until the battle has its place
// A level triangle: its first vertex, and from where to where it lies along x and z, a little over. Most are nowhere
// near a point that is asked about
typedef struct {
    u32 first;
    float low[2], high[2];
} Floor;

static struct {
    PcGxVertex *vertices;
    Floor *level;
    Block blocks[GRID][GRID];
    // The first place's column and row on the map
    int west, north;
} kept;

static void Forget(void) {
    SDL_free(kept.vertices);
    SDL_free(kept.level);
    SDL_zero(kept);
}

static u8 Sides(const PcBwSnapshot *snapshot) {
    const PcBwEncounter *encounter = &snapshot->encounter;
    if (encounter->environment != PC_BW_LAND && encounter->environment != PC_BW_SURF)
        return 0;
    for (u32 i = 0; i < SDL_arraysize(rules); i++)
        if (rules[i].zone == encounter->zone)
            return rules[i].sides;
    return ALL;
}

// A block's mesh: its ground, and the pieces of it that stand
static bool OfBlock(const PcBwObject *object) {
    return !(object->flags & PC_BW_OBJECT_ADDED) && (object->kind == PC_BW_TERRAIN || object->model >= PC_BW_PIECE);
}

static int PlaceOf(const PcBwObject *object, int axis) {
    return (int)floorf((object->min[axis * 2] + object->max[axis * 2]) / 2 / BLOCK);
}

static bool Level(const PcGxVertex *v) {
    const float *a = v[0].clip, *b = v[1].clip, *c = v[2].clip;
    const float nx = (b[1] - a[1]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[1] - a[1]),
                ny = (b[2] - a[2]) * (c[0] - a[0]) - (b[0] - a[0]) * (c[2] - a[2]),
                nz = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
    const float size = sqrtf(nx * nx + ny * ny + nz * nz);
    return size >= PC_BW_TILE * PC_BW_TILE && fabsf(ny) >= 0.9f * size; // half a square
}

static Floor FloorOf(u32 first) {
    // Rounding may put a point that is this near a triangle on it
    const float past = 1;
    const PcGxVertex *v = &kept.vertices[first];
    Floor floor = { .first = first };
    for (int axis = 0; axis < 2; axis++) {
        const float a = v[0].clip[axis * 2], b = v[1].clip[axis * 2], c = v[2].clip[axis * 2];
        floor.low[axis] = fminf(a, fminf(b, c)) - past;
        floor.high[axis] = fmaxf(a, fmaxf(b, c)) + past;
    }
    return floor;
}

// Where most of the ground ends towards either side along an axis (0 is x, 1 is z), from the block's own side low to
// high. A block at the map's edge has ground past its sides; trees reach over the end, a path or a stream stops short.
static void FindEnds(Block *block, int axis, float low, float high, float acrossLow) {
    const int along = axis * 2, over = 2 - along;
    float ends[2][LINES];
    for (int line = 0; line < LINES; line++) {
        const float at = acrossLow + (line + 0.52f) * BLOCK / LINES;
        ends[0][line] = high;
        ends[1][line] = low;
        for (u32 i = 0; i < block->levelCount; i++) {
            const Floor *floor = &kept.level[block->levelFirst + i];
            const PcGxVertex *v = &kept.vertices[floor->first];
            if (at < floor->low[!axis] || at > floor->high[!axis])
                continue;
            for (int side = 0; side < 3; side++) {
                const float *p = v[side].clip, *q = v[(side + 1) % 3].clip;
                if ((p[over] < at) == (q[over] < at))
                    continue;
                const float met = p[along] + (at - p[over]) / (q[over] - p[over]) * (q[along] - p[along]);
                ends[0][line] = SDL_min(ends[0][line], met);
                ends[1][line] = SDL_max(ends[1][line], met);
            }
        }
    }
    for (int side = 0; side < 2; side++) {
        int most = 0;
        float found = side ? high : low;
        for (int line = 0; line < LINES; line++) {
            int same = 0;
            for (int other = 0; other < LINES; other++)
                same += fabsf(ends[side][other] - ends[side][line]) < 1;
            if (same > most) {
                most = same;
                found = ends[side][line];
            }
        }
        // Never within the block: what is turned over would stand on it
        block->ends[axis][side] = side ? SDL_max(found, high) : SDL_min(found, low);
    }
}

void PcBwExtend_Keep(const PcBwSnapshot *snapshot) {
    Forget();
    if (!Sides(snapshot))
        return;
    u32 total = 0;
    kept.west = kept.north = SDL_MAX_SINT32;
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        if (!OfBlock(object))
            continue;
        total += object->vertexCount;
        if (object->kind == PC_BW_TERRAIN) {
            kept.west = SDL_min(kept.west, PlaceOf(object, 0) - 2);
            kept.north = SDL_min(kept.north, PlaceOf(object, 1) - 2);
        }
    }
    if (!total || kept.west == SDL_MAX_SINT32)
        return;
    kept.vertices = SDL_malloc(total * sizeof(*kept.vertices));
    kept.level = SDL_malloc((total / 3 + 1) * sizeof(*kept.level));
    if (!kept.vertices || !kept.level) {
        Forget();
        return;
    }
    u32 count = 0, levels = 0;
    for (int row = 2; row < GRID - 2; row++)
        for (int column = 2; column < GRID - 2; column++) {
            const int at[2] = { kept.west + column, kept.north + row };
            bool loaded = false;
            for (u32 i = 0; i < snapshot->objectCount; i++) {
                const PcBwObject *object = &snapshot->objects[i];
                loaded |= object->kind == PC_BW_TERRAIN && OfBlock(object) && object->vertexCount &&
                          PlaceOf(object, 0) == at[0] && PlaceOf(object, 1) == at[1];
            }
            if (!loaded)
                continue;
            Block *block = &kept.blocks[row][column];
            block->first = count;
            block->levelFirst = levels;
            for (u32 i = 0; i < snapshot->objectCount; i++) {
                const PcBwObject *object = &snapshot->objects[i];
                if (!OfBlock(object) || PlaceOf(object, 0) != at[0] || PlaceOf(object, 1) != at[1])
                    continue;
                SDL_memcpy(kept.vertices + count, snapshot->vertices + object->firstVertex,
                           object->vertexCount * sizeof(*kept.vertices));
                for (u32 v = count; v + 2 < count + object->vertexCount; v += 3)
                    if (Level(&kept.vertices[v]))
                        kept.level[levels++] = FloorOf(v);
                count += object->vertexCount;
            }
            block->count = count - block->first;
            block->levelCount = levels - block->levelFirst;
            for (int axis = 0; axis < 2; axis++)
                FindEnds(block, axis, (float)(at[axis] * BLOCK), (float)((at[axis] + 1) * BLOCK), (float)(at[!axis] * BLOCK));
        }
}

// Beside the blocks along the rows first, then from row to row, which fills the corners
static void Fill(Place places[GRID][GRID], u8 sides) {
    static const struct {
        int column, row;
        u8 side;
    } ways[] = { { -1, 0, EAST }, { 1, 0, WEST }, { 0, -1, SOUTH }, { 0, 1, NORTH } };
    for (int way = 0; way < 4; way++) {
        Place before[GRID][GRID];
        SDL_memcpy(before, places, sizeof(before));
        const int axis = way / 2, end = !(way & 1);
        for (int row = 1; row < GRID - 1; row++)
            for (int column = 1; column < GRID - 1; column++) {
                const Place *from = &before[row + ways[way].row][column + ways[way].column];
                Place *place = &places[row][column];
                if (place->block || !(sides & ways[way].side) || !from->block)
                    continue;
                *place = *from;
                const float line = from->ends[axis][end];
                place->turn[axis] = -from->turn[axis];
                place->move[axis] = 2 * line - from->move[axis];
                place->ends[axis][end] = 2 * line - from->ends[axis][!end];
                place->ends[axis][!end] = line;
            }
    }
}

// Whether a point is well within a block that is there: the ground past one's side may turn over into another's place
static bool Taken(float x, float z) {
    const float across = x / BLOCK - kept.west, down = z / BLOCK - kept.north;
    const int column = (int)floorf(across), row = (int)floorf(down);
    const float within = SDL_min(SDL_min(across - column, column + 1 - across), SDL_min(down - row, row + 1 - down));
    return within * BLOCK > PC_BW_TILE && column >= 0 && row >= 0 && column < GRID && row < GRID &&
           kept.blocks[row][column].count;
}

// The sea that was carried on past the map (sea.c) is the first object, in level rectangles
static void PlanSea(const PcBwSnapshot *snapshot, u8 sea[CELLS][CELLS]) {
    const PcBwObject *object = snapshot->objects;
    if (!snapshot->objectCount || object->kind != PC_BW_TERRAIN || !(object->flags & PC_BW_OBJECT_ADDED))
        return;
    const float from[2] = { (float)(kept.west * BLOCK), (float)(kept.north * BLOCK) };
    for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3) {
        int low[2], high[2];
        for (int axis = 0; axis < 2; axis++) {
            const float a = snapshot->vertices[v].clip[axis * 2], b = snapshot->vertices[v + 1].clip[axis * 2],
                        c = snapshot->vertices[v + 2].clip[axis * 2];
            low[axis] = (int)SDL_clamp((SDL_min(SDL_min(a, b), c) - from[axis]) / PC_BW_TILE, 0.0f, (float)CELLS);
            high[axis] = (int)SDL_clamp((SDL_max(SDL_max(a, b), c) - from[axis]) / PC_BW_TILE, 0.0f, (float)CELLS);
        }
        for (int row = low[1]; row < high[1]; row++)
            SDL_memset(&sea[row][low[0]], 1, (size_t)(high[0] - low[0]));
    }
}

static bool OnSea(u8 sea[CELLS][CELLS], float x, float z) {
    const int column = (int)floorf(x / PC_BW_TILE) - kept.west * (BLOCK / PC_BW_TILE),
              row = (int)floorf(z / PC_BW_TILE) - kept.north * (BLOCK / PC_BW_TILE);
    return column >= 0 && row >= 0 && column < CELLS && row < CELLS && sea[row][column];
}

// How much of a triangle's second and third corners a point of a place is made of, seen from above
static void Weigh(const Place *place, const PcGxVertex *v, float x, float z, float *second, float *third) {
    const float *a = v[0].clip, *b = v[1].clip, *c = v[2].clip;
    const float px = (x - place->move[0]) * place->turn[0] - a[0], pz = (z - place->move[1]) * place->turn[1] - a[2];
    const float whole = (b[0] - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (b[2] - a[2]);
    *second = (px * (c[2] - a[2]) - (c[0] - a[0]) * pz) / whole;
    *third = ((b[0] - a[0]) * pz - px * (b[2] - a[2])) / whole;
}
// The lowest ground at a point of a place: its height there and the triangle's first vertex
static const PcGxVertex *Ground(const Place *place, float x, float z, float *height) {
    const PcGxVertex *found = NULL;
    const float px = (x - place->move[0]) * place->turn[0], pz = (z - place->move[1]) * place->turn[1];
    const Floor *floors = &kept.level[place->block->levelFirst];
    for (u32 i = 0; i < place->block->levelCount; i++) {
        if (px < floors[i].low[0] || px > floors[i].high[0] || pz < floors[i].low[1] || pz > floors[i].high[1])
            continue;
        const PcGxVertex *v = &kept.vertices[floors[i].first];
        float second, third;
        Weigh(place, v, x, z, &second, &third);
        const float level = v[0].clip[1] + second * (v[1].clip[1] - v[0].clip[1]) + third * (v[2].clip[1] - v[0].clip[1]);
        if (second < 0 || third < 0 || second + third > 1 || (found && level >= *height))
            continue;
        found = v;
        *height = level;
    }
    return found;
}

// Closes the step between a place and the next, which meet at a line across axis; low is the line's beginning along the other
static void Bank(PcBwSnapshot *snapshot, u8 sea[CELLS][CELLS], const Place *place, int axis, float line, float low) {
    enum { STEP = BLOCK / LINES, HIGHEST = 64 };
    for (int i = 0; i < LINES; i++) {
        float point[2], heights[2];
        const PcGxVertex *grounds[2] = { NULL };
        const Place *owners[2];
        for (int side = 0; side < 2; side++) {
            // A block's ground may reach a little into the places on either hand
            static const int hands[] = { 0, -1, 1 };
            point[axis] = line + (side ? 1 : -1);
            point[!axis] = low + (i + 0.52f) * STEP;
            for (u32 hand = 0; !grounds[side] && hand < SDL_arraysize(hands); hand++) {
                owners[side] = place + side * (axis ? GRID : 1) + hands[hand] * (axis ? 1 : GRID);
                if (owners[side]->block)
                    grounds[side] = Ground(owners[side], point[0], point[1], &heights[side]);
            }
            if (!grounds[side])
                break;
        }
        if (!grounds[0] || !grounds[1] || fabsf(heights[0] - heights[1]) < 2 || fabsf(heights[0] - heights[1]) > HIGHEST)
            continue;
        const int high = heights[1] > heights[0];
        // Ground that goes on past the line covers the step itself
        float past;
        point[axis] = line + (high ? -STEP / 2 : STEP / 2);
        if (Ground(owners[high], point[0], point[1], &past) || OnSea(sea, point[0], point[1]))
            continue;
        PcGxVertex corners[4];
        for (int corner = 0; corner < 4; corner++) {
            const bool down = corner == 1 || corner == 2;
            const float drop = heights[high] - heights[!high];
            float at[2];
            at[axis] = line;
            at[!axis] = low + (i + (corner > 1)) * STEP;
            const float map[3] = { at[0], down ? heights[!high] : heights[high], at[1] };
            // The picture on the ground runs on down the bank
            at[axis] += down ? (high ? -drop : drop) : 0;
            const PcGxVertex *v = grounds[high];
            float second, third;
            Weigh(owners[high], v, at[0], at[1], &second, &third);
            corners[corner] = v[0];
            for (int part = 0; part < 2; part++)
                corners[corner].uv[part] = v[0].uv[part] + second * (v[1].uv[part] - v[0].uv[part]) + third * (v[2].uv[part] - v[0].uv[part]);
            for (int part = 0; part < 3; part++) {
                corners[corner].color[part] *= 0.8f;
                corners[corner].clip[part] = map[part];
            }
            corners[corner].polygon |= 0xc0; // both its sides
        }
        const PcGxVertex bank[6] = { corners[0], corners[1], corners[2], corners[0], corners[2], corners[3] };
        PcBwSnapshot_AddVertices(snapshot, bank, 6);
    }
}

// A block's triangles in another's place
static void Lay(PcBwSnapshot *snapshot, u8 sea[CELLS][CELLS], const Place *place) {
    // Toward the map's edge a camera may stand past the loaded blocks: near the player only low ground goes there
    const float near = 12 * PC_BW_TILE, tall = 2 * PC_BW_TILE;
    const float *player = snapshot->encounter.player;
    for (u32 i = place->block->first; i + 2 < place->block->first + place->block->count; i += 3) {
        PcGxVertex to[3];
        float middle[2] = { 0, 0 }, top = -1e30f;
        bool taken = false;
        for (int corner = 0; corner < 3; corner++) {
            PcGxVertex *v = &to[corner];
            *v = kept.vertices[i + corner];
            v->clip[0] = v->clip[0] * place->turn[0] + place->move[0];
            v->clip[2] = v->clip[2] * place->turn[1] + place->move[1];
            v->polygon |= 0xc0; // both its sides, for some are now wound the other way
            middle[0] += v->clip[0] / 3;
            middle[1] += v->clip[2] / 3;
            top = SDL_max(top, v->clip[1]);
            taken |= Taken(v->clip[0], v->clip[2]);
        }
        if (!taken && !OnSea(sea, middle[0], middle[1]) &&
            !(top > player[1] + tall && hypotf(middle[0] - player[0], middle[1] - player[2]) < near))
            PcBwSnapshot_AddVertices(snapshot, to, 3);
    }
}

void PcBwExtend_Land(PcBwSnapshot *snapshot) {
    const Uint64 start = SDL_GetPerformanceCounter();
    Place places[GRID][GRID] = { 0 };
    bool any = false;
    for (int row = 0; row < GRID; row++)
        for (int column = 0; column < GRID; column++) {
            const Block *block = &kept.blocks[row][column];
            if (!block->count)
                continue;
            places[row][column] = (Place){ .block = block, .turn = { 1, 1 } };
            SDL_memcpy(places[row][column].ends, block->ends, sizeof(block->ends));
            any = true;
        }
    if (!any || !PcBwSnapshot_AddObject(snapshot, PC_BW_TERRAIN, 0)) {
        Forget();
        return;
    }
    const u32 first = snapshot->vertexCount;
    static u8 sea[CELLS][CELLS];
    SDL_zeroa(sea);
    PlanSea(snapshot, sea);
    Fill(places, Sides(snapshot));
    for (int row = 1; row < GRID - 1; row++)
        for (int column = 1; column < GRID - 1; column++) {
            const Place *place = &places[row][column];
            if (!place->block)
                continue;
            const bool own = kept.blocks[row][column].count;
            if (!own)
                Lay(snapshot, sea, place);
            for (int axis = 0; axis < 2; axis++) {
                const int nextRow = row + axis, nextColumn = column + !axis;
                const Place *next = &places[nextRow][nextColumn];
                if (!next->block || (own && kept.blocks[nextRow][nextColumn].count))
                    continue;
                const float low = (float)((axis ? kept.west + column : kept.north + row) * BLOCK);
                Bank(snapshot, sea, place, axis, own ? place->ends[axis][1] : next->ends[axis][0], low);
            }
        }
    Forget();
    PcBwObject land = snapshot->objects[snapshot->objectCount - 1];
    land.vertexCount = snapshot->vertexCount - first;
    land.flags = PC_BW_OBJECT_ADDED;
    for (int axis = 0; axis < 3; axis++) {
        land.min[axis] = 1e30f;
        land.max[axis] = -1e30f;
    }
    for (u32 v = first; v < snapshot->vertexCount; v++)
        for (int axis = 0; axis < 3; axis++) {
            land.min[axis] = fminf(land.min[axis], snapshot->vertices[v].clip[axis]);
            land.max[axis] = fmaxf(land.max[axis], snapshot->vertices[v].clip[axis]);
        }
    if (!land.vertexCount) {
        snapshot->objectCount--;
        return;
    }
    // First of all the objects, as the sea is: what is clear is drawn in their order, and the far land lies behind
    SDL_memmove(snapshot->objects + 1, snapshot->objects, (snapshot->objectCount - 1) * sizeof(*snapshot->objects));
    snapshot->objects[0] = land;
    SDL_Log("Battle world: the land goes on past the map, %u triangles in %.1f ms", (unsigned)(land.vertexCount / 3),
            (double)(SDL_GetPerformanceCounter() - start) * 1000.0 / (double)SDL_GetPerformanceFrequency());
}
