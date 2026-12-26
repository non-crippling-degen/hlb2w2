#include "scenery.h"
#include "constants/zones.h"
#include "field/field_g3d_mapper.h"
#include "field/field_map_chunk.h"
#include "nnsys/g3d.h"
#include <SDL3/SDL.h>
#include <math.h>

// The game has the blocks round the player loaded, and where the map ends there are none: its camera never showed
// that. Wherever a block's place is empty, the block beside it is drawn there turned over about the line its ground
// ends on, so that ground, cliffs and woods run on without a seam. A place that is only not loaded yet is filled as
// well, until the game has it. Only the block's own model is drawn, not the buildings that stand on it.
// Where two blocks meet at different heights, as woods and the sea do past the console's picture, there is nothing
// between them either: the higher ground is folded down over its edge.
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

// Triangles that are looked at together; a net's squares along each side, and how wide each is
enum { GROUP = 8, NET = 24, NET_SQUARE = 32 };
// A level triangle's first vertex and its bounds along x and z, a little widened
typedef struct {
    float low[2], high[2];
    u32 first;
} Level;
// A loaded block's model as it stands, in map space
typedef struct {
    PcGxVertex *vertices;
    u32 count, capacity;
    // The level triangles among them, by their first vertices
    u32 *level;
    u32 levelCount;
    // Where its ground ends: its least and greatest x, then z
    float ends[2][2];
    // The level triangles again, by the squares of a net over them that each may touch: those of square i are
    // net[netStarts[i]] up to net[netStarts[i + 1]], in their order in level
    Level *net;
    u32 netStarts[NET * NET + 1], netCapacity;
    float netLow[2], netHigh[2];
    // The bounds of each GROUP triangles
    struct {
        float low[3], high[3];
    } *groups;
} Block;
enum { BLOCKS = 8 };
static Block blocks[BLOCKS];

// Something drawn in a block's place: the block itself or one turned over, each axis by itself, map' = map * turn + move
typedef struct {
    const Block *block;
    float turn[2], move[2], ends[2][2];
} Place;
// One more all round stays empty
enum { BESIDE = 1, PLACES = 6 + 2 * BESIDE + 2, LINES = 32 };

void PcSceneryEdges_Stop(void) {
    for (int i = 0; i < BLOCKS; i++) {
        SDL_free(blocks[i].vertices);
        SDL_free(blocks[i].level);
        SDL_free(blocks[i].groups);
        SDL_free(blocks[i].net);
    }
    SDL_memset(blocks, 0, sizeof(blocks));
}

static void FindLevel(Block *block) {
    block->levelCount = 0;
    for (u32 i = 0; i + 2 < block->count; i += 3) {
        const float *a = block->vertices[i].clip, *b = block->vertices[i + 1].clip, *c = block->vertices[i + 2].clip;
        const float nx = (b[1] - a[1]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[1] - a[1]),
                    ny = (b[2] - a[2]) * (c[0] - a[0]) - (b[0] - a[0]) * (c[2] - a[2]),
                    nz = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
        const float size = sqrtf(nx * nx + ny * ny + nz * nz);
        if (size >= PC_SCENERY_SQUARE * PC_SCENERY_SQUARE && fabsf(ny) >= 0.9f * size) // half a square
            block->level[block->levelCount++] = i;
    }
}

static int NetSquare(const Block *block, int axis, float at) {
    return (int)SDL_clamp((at - block->netLow[axis]) / NET_SQUARE, 0.0f, NET - 1.0f);
}
static bool FillNet(Block *block) {
    enum { MARGIN = 1 }; // far more than rounding moves a point across a triangle's side
    for (int axis = 0; axis < 2; axis++) {
        block->netLow[axis] = 1e30f;
        block->netHigh[axis] = -1e30f;
        for (u32 i = 0; i < block->levelCount; i++)
            for (int corner = 0; corner < 3; corner++) {
                const float at = block->vertices[block->level[i] + corner].clip[axis * 2];
                block->netLow[axis] = SDL_min(block->netLow[axis], at - MARGIN);
                block->netHigh[axis] = SDL_max(block->netHigh[axis], at + MARGIN);
            }
    }
    // Counted first, then put in their places
    u32 *starts = block->netStarts;
    SDL_memset(starts, 0, sizeof(block->netStarts));
    for (int pass = 0; pass < 2; pass++) {
        for (u32 i = 0; i < block->levelCount; i++) {
            const PcGxVertex *v = &block->vertices[block->level[i]];
            Level level = { .first = block->level[i] };
            int from[2], to[2];
            for (int axis = 0; axis < 2; axis++) {
                const float a = v[0].clip[axis * 2], b = v[1].clip[axis * 2], c = v[2].clip[axis * 2];
                level.low[axis] = SDL_min(SDL_min(a, b), c) - MARGIN;
                level.high[axis] = SDL_max(SDL_max(a, b), c) + MARGIN;
                from[axis] = NetSquare(block, axis, level.low[axis]);
                to[axis] = NetSquare(block, axis, level.high[axis]);
            }
            for (int row = from[1]; row <= to[1]; row++)
                for (int column = from[0]; column <= to[0]; column++) {
                    u32 *start = &starts[row * NET + column];
                    if (pass)
                        block->net[(*start)++] = level;
                    else
                        start[1]++;
                }
        }
        if (pass)
            break;
        for (int i = 0; i < NET * NET; i++)
            starts[i + 1] += starts[i];
        if (starts[NET * NET] > block->netCapacity) {
            Level *net = SDL_realloc(block->net, starts[NET * NET] * sizeof(*net));
            if (!net)
                return false;
            block->net = net;
            block->netCapacity = starts[NET * NET];
        }
    }
    // Each start has moved on to the next square's
    SDL_memmove(starts + 1, starts, NET * NET * sizeof(*starts));
    starts[0] = 0;
    return true;
}
static void FindBounds(Block *block) {
    for (u32 i = 0; i < block->count; i++) {
        const float *at = block->vertices[i].clip;
        float *low = block->groups[i / (GROUP * 3)].low, *high = block->groups[i / (GROUP * 3)].high;
        for (int axis = 0; axis < 3; axis++) {
            low[axis] = i % (GROUP * 3) ? SDL_min(low[axis], at[axis]) : at[axis];
            high[axis] = i % (GROUP * 3) ? SDL_max(high[axis], at[axis]) : at[axis];
        }
    }
}

// Where most of the ground ends towards one side. axis 0 is x, 1 is z; low and high are the block's own sides. A
// block at the map's edge has ground past its sides; trees reach over the end, a path or a stream stops short of it.
static void FindEnds(Block *block, int axis, float low, float high, float acrossLow, float acrossHigh) {
    const int along = axis * 2, over = 2 - along;
    float ends[2][LINES];
    for (int line = 0; line < LINES; line++) {
        ends[0][line] = high;
        ends[1][line] = low;
    }
    for (u32 i = 0; i < block->levelCount; i++) {
        const PcGxVertex *v = &block->vertices[block->level[i]];
        const float *corners[] = { v[0].clip, v[1].clip, v[2].clip, v[0].clip };
        // Only the lines that may cross it, and one more on either hand
        const float least = SDL_min(SDL_min(v[0].clip[over], v[1].clip[over]), v[2].clip[over]);
        const float most = SDL_max(SDL_max(v[0].clip[over], v[1].clip[over]), v[2].clip[over]);
        const float width = (acrossHigh - acrossLow) / LINES;
        const int first = (int)SDL_clamp((least - acrossLow) / width - 2, 0.0f, (float)LINES);
        const int end = (int)SDL_clamp((most - acrossLow) / width + 2, 0.0f, (float)LINES);
        for (int line = first; line < end; line++) {
            const float at = acrossLow + (line + 0.52f) * (acrossHigh - acrossLow) / LINES;
            for (int side = 0; side < 3; side++) {
                const float *p = corners[side], *q = corners[side + 1];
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
        block->ends[axis][side] = side ? high : low;
        for (int line = 0; line < LINES; line++) {
            int same = 0;
            for (int other = 0; other < LINES; other++)
                same += fabsf(ends[side][other] - ends[side][line]) < 1;
            if (same > most) {
                most = same;
                block->ends[axis][side] = ends[side][line];
            }
        }
        // Never within the block: what is turned over would stand on it
        block->ends[axis][side] = side ? SDL_max(block->ends[axis][side], high) : SDL_min(block->ends[axis][side], low);
    }
}

// Has the game's own renderer draw a block where it stands, and takes it out of the picture again
static bool Take(Block *block, FieldChunk *chunk, const VecFx32 *base, const PcSceneryView *view, float span) {
    const u32 first = PcGx.vertex_count;
    VecFx32 kept = chunk->worldPos;
    VEC_Add(&kept, base, &chunk->worldPos);
    const float x = chunk->worldPos.x / 4096.0f, z = chunk->worldPos.z / 4096.0f;
    PcGx.eye_capture = true;
    FieldChunk_RenderMap(chunk);
    NNS_G3dGeFlushBuffer();
    PcGx.eye_capture = false;
    chunk->worldPos = kept;
    block->count = PcGx.vertex_count - first;
    PcGx.vertex_count = first;
    if (block->count > block->capacity) {
        PcGxVertex *vertices = SDL_realloc(block->vertices, block->count * sizeof(*vertices));
        u32 *level = vertices ? SDL_realloc(block->level, block->count / 3 * sizeof(*level)) : NULL;
        void *groups = level ? SDL_realloc(block->groups, (block->count / (GROUP * 3) + 1) * sizeof(*block->groups)) : NULL;
        block->vertices = vertices ? vertices : block->vertices;
        block->level = level ? level : block->level;
        block->groups = groups ? groups : block->groups;
        if (!groups)
            return false;
        block->capacity = block->count;
    }
    if (!block->count)
        return false;
    SDL_memcpy(block->vertices, PcGx.vertices + first, block->count * sizeof(*block->vertices));
    for (u32 i = 0; i < block->count; i++) {
        float map[3];
        PcSceneryView_EyeToMap(view, block->vertices[i].clip, map);
        SDL_memcpy(block->vertices[i].clip, map, sizeof(map));
    }
    FindBounds(block);
    FindLevel(block);
    if (!FillNet(block))
        return false;
    FindEnds(block, 0, x - span / 2, x + span / 2, z - span / 2, z + span / 2);
    FindEnds(block, 1, z - span / 2, z + span / 2, x - span / 2, x + span / 2);
    return true;
}

static bool OffScreen(const PcGxVertex v[3]) {
    for (int axis = 0; axis < 2; axis++)
        if ((v[0].clip[axis] > v[0].clip[3] && v[1].clip[axis] > v[1].clip[3] && v[2].clip[axis] > v[2].clip[3]) ||
            (v[0].clip[axis] < -v[0].clip[3] && v[1].clip[axis] < -v[1].clip[3] && v[2].clip[axis] < -v[2].clip[3]))
            return true;
    return false;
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
    const Block *block = place->block;
    const float at[2] = { (x - place->move[0]) * place->turn[0], (z - place->move[1]) * place->turn[1] };
    if (at[0] < block->netLow[0] || at[0] > block->netHigh[0] || at[1] < block->netLow[1] || at[1] > block->netHigh[1])
        return NULL;
    const int square = NetSquare(block, 1, at[1]) * NET + NetSquare(block, 0, at[0]);
    for (u32 i = block->netStarts[square]; i < block->netStarts[square + 1]; i++) {
        const Level *near = &block->net[i];
        if (at[0] < near->low[0] || at[0] > near->high[0] || at[1] < near->low[1] || at[1] > near->high[1])
            continue;
        const PcGxVertex *v = &block->vertices[near->first];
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
static void DrawBank(const PcSceneryView *view, const Place *place, int axis, float line, float low) {
    enum { STEP = PC_SCENERY_SQUARE, HIGHEST = 64 };
    for (int i = 0; i < LINES && PcGx.vertex_count + 6 <= PC_GX_SCENE_VERTICES; i++) {
        float point[2], heights[2];
        const PcGxVertex *grounds[2] = { NULL };
        const Place *owners[2];
        for (int side = 0; side < 2; side++) {
            // A block's ground may reach a little into the places on either hand
            static const int hands[] = { 0, -1, 1 };
            point[axis] = line + (side ? 1 : -1);
            point[!axis] = low + (i + 0.52f) * STEP;
            for (u32 hand = 0; !grounds[side] && hand < SDL_arraysize(hands); hand++) {
                owners[side] = place + side * (axis ? PLACES : 1) + hands[hand] * (axis ? 1 : PLACES);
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
        if (Ground(owners[high], point[0], point[1], &past))
            continue;
        const Place *owner = owners[high];
        PcGxVertex corners[4];
        for (int corner = 0; corner < 4; corner++) {
            const bool down = corner == 1 || corner == 2;
            const float drop = heights[high] - heights[!high];
            float at[2], map[3];
            at[axis] = line;
            at[!axis] = low + (i + (corner > 1)) * STEP;
            map[0] = at[0];
            map[1] = down ? heights[!high] : heights[high];
            map[2] = at[1];
            // The picture on the ground runs on down the bank
            at[axis] += down ? (high ? -drop : drop) : 0;
            const PcGxVertex *v = grounds[high];
            float second, third;
            Weigh(owner, v, at[0], at[1], &second, &third);
            corners[corner] = v[0];
            for (int part = 0; part < 2; part++)
                corners[corner].uv[part] = v[0].uv[part] + second * (v[1].uv[part] - v[0].uv[part]) + third * (v[2].uv[part] - v[0].uv[part]);
            for (int part = 0; part < 3; part++)
                corners[corner].color[part] *= 0.8f;
            corners[corner].polygon |= 0xc0; // both its sides
            PcSceneryView_ToClip(view, map, corners[corner].clip);
        }
        static const u8 order[] = { 0, 1, 2, 0, 2, 3 };
        for (u32 corner = 0; corner < SDL_arraysize(order); corner++)
            PcGx.vertices[PcGx.vertex_count++] = corners[order[corner]];
    }
}

// The places round the player: the blocks that are there, then those that are filled
static Place places[PLACES][PLACES];
static bool loaded[PLACES][PLACES];
// The first place's column and row on the map, a block's width, and where the map begins
static int west, north;
static float span, origin[2];

static bool Shown(const FieldChunk *chunk) {
    return chunk->active && chunk->model->resMdl;
}
static bool Gather(FieldG3DMapper *mapper, const PcSceneryView *view) {
    SDL_memset(places, 0, sizeof(places));
    SDL_memset(loaded, 0, sizeof(loaded));
    span = mapper->chunkSpan / 4096.0f;
    origin[0] = mapper->chunkBasePos.x / 4096.0f;
    origin[1] = mapper->chunkBasePos.z / 4096.0f;
    west = north = SDL_MAX_SINT32;
    for (u32 i = 0; i < mapper->chunkCapacity; i++) {
        const FieldChunk *chunk = mapper->chunkHandles[i].chunk;
        if (!Shown(chunk))
            continue;
        west = SDL_min(west, chunk->worldPos.x / mapper->chunkSpan - BESIDE - 1);
        north = SDL_min(north, chunk->worldPos.z / mapper->chunkSpan - BESIDE - 1);
    }
    bool any = false;
    for (u32 i = 0; i < mapper->chunkCapacity; i++) {
        FieldChunk *chunk = mapper->chunkHandles[i].chunk;
        if (!Shown(chunk))
            continue;
        const int column = chunk->worldPos.x / mapper->chunkSpan - west, row = chunk->worldPos.z / mapper->chunkSpan - north;
        if (column >= PLACES - BESIDE - 1 || row >= PLACES - BESIDE - 1 || !Take(&blocks[i], chunk, &mapper->chunkBasePos, view, span))
            continue;
        Place *place = &places[row][column];
        *place = (Place){ .block = &blocks[i], .turn = { 1, 1 } };
        SDL_memcpy(place->ends, blocks[i].ends, sizeof(place->ends));
        any = loaded[row][column] = true;
    }
    return any;
}

static void Fill(u32 sides) {
    // Along the rows first, then from row to row
    static const struct {
        int column, row;
        u32 side;
    } ways[] = { { -1, 0, EAST }, { 1, 0, WEST }, { 0, -1, SOUTH }, { 0, 1, NORTH } };
    for (int way = 0; way < 4; way++) {
        static Place before[PLACES][PLACES];
        SDL_memcpy(before, places, sizeof(before));
        const int axis = way / 2, end = !(way & 1);
        for (int row = 1; row < PLACES - 1; row++)
            for (int column = 1; column < PLACES - 1; column++) {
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
    const float across = (x - origin[0]) / span - west, down = (z - origin[1]) / span - north;
    const int column = (int)floorf(across), row = (int)floorf(down);
    const float within = SDL_min(SDL_min(across - column, column + 1 - across), SDL_min(down - row, row + 1 - down));
    return within * span > PC_SCENERY_SQUARE && column >= 0 && row >= 0 && column < PLACES && row < PLACES && loaded[row][column];
}
// The picture's four sides as weights of a map point's x, y and z and what is added: over 0 is past the side
static void FindSides(const PcSceneryView *view, float sides[4][4]) {
    const float eye[4][3] = { { view->across, 0, 1 },
                              { -view->across, 0, 1 },
                              { 0, view->up, 1 - view->shiftY },
                              { 0, -view->up, 1 + view->shiftY } };
    for (int side = 0; side < 4; side++) {
        sides[side][3] = 0;
        for (int i = 0; i < 3; i++) {
            sides[side][i] = 0;
            for (int j = 0; j < 3; j++)
                sides[side][i] += view->rotation[i][j] * eye[side][j];
            sides[side][3] += view->translation[i] * eye[side][i];
        }
    }
}
// Whether all between two points is well past one side, by more than OffScreen's own rounding
static bool FarOff(float sides[4][4], const Place *place, const float low[3], const float high[3]) {
    const float from[3] = { low[0] * place->turn[0] + place->move[0], low[1], low[2] * place->turn[1] + place->move[1] };
    const float to[3] = { high[0] * place->turn[0] + place->move[0], high[1], high[2] * place->turn[1] + place->move[1] };
    for (int side = 0; side < 4; side++) {
        float least = sides[side][3];
        for (int axis = 0; axis < 3; axis++)
            least += SDL_min(sides[side][axis] * from[axis], sides[side][axis] * to[axis]);
        if (least > 1)
            return true;
    }
    return false;
}
static void DrawPlace(const PcSceneryView *view, u32 zone, const Place *place) {
    const Block *block = place->block;
    const bool other = place->turn[0] != place->turn[1]; // wound the other way
    float sides[4][4];
    FindSides(view, sides);
    for (u32 i = 0; i + 2 < block->count && PcGx.vertex_count + 3 <= PC_GX_SCENE_VERTICES; i += 3) {
        if (i % (GROUP * 3) == 0 && FarOff(sides, place, block->groups[i / (GROUP * 3)].low, block->groups[i / (GROUP * 3)].high)) {
            i += (GROUP - 1) * 3;
            continue;
        }
        PcGxVertex *to = &PcGx.vertices[PcGx.vertex_count];
        float home[3][3], map[3][3];
        for (int corner = 0; corner < 3; corner++) {
            const PcGxVertex *from = &block->vertices[i + (other ? 2 - corner : corner)];
            SDL_memcpy(home[corner], from->clip, sizeof(home[corner]));
            map[corner][0] = from->clip[0] * place->turn[0] + place->move[0];
            map[corner][1] = from->clip[1];
            map[corner][2] = from->clip[2] * place->turn[1] + place->move[1];
            to[corner] = *from;
            PcSceneryView_ToClip(view, map[corner], to[corner].clip);
        }
        if (!OffScreen(to) && !Taken(map[0][0], map[0][2]) && !Taken(map[1][0], map[1][2]) && !Taken(map[2][0], map[2][2]) &&
            !PcSceneryPictures_Has(zone, home))
            PcGx.vertex_count += 3;
    }
}

void PcSceneryEdges_Draw(Field *field, const PcSceneryView *view, u32 zone) {
    FieldG3DMapper *mapper = Field_GetG3DMapper(field);
    u32 sides = ALL;
    for (u32 i = 0; i < SDL_arraysize(rules); i++)
        if (rules[i].zone == zone)
            sides = rules[i].sides;
    // Not a map of several floors
    if (!sides || !mapper || !mapper->chunkDatIds || !mapper->chunkHandles || mapper->chunkCapacity > BLOCKS ||
        mapper->chunkIdCount > (u32)mapper->matrixWidth * mapper->matrixHeight || !Gather(mapper, view))
        return;
    Fill(sides);
    for (int row = 1; row < PLACES - 1; row++)
        for (int column = 1; column < PLACES - 1; column++) {
            const Place *place = &places[row][column];
            if (!place->block)
                continue;
            const bool own = loaded[row][column];
            if (!own)
                DrawPlace(view, zone, place);
            for (int axis = 0; axis < 2; axis++) {
                const int nextRow = row + axis, nextColumn = column + !axis;
                const Place *next = &places[nextRow][nextColumn];
                if (!next->block)
                    continue;
                // Two of the game's own blocks meet at their sides, one turned over at the line it was turned about
                const float side[2] = { (west + nextColumn) * span + origin[0], (north + nextRow) * span + origin[1] };
                DrawBank(view, place, axis, own && loaded[nextRow][nextColumn] ? side[axis] : own ? place->ends[axis][1] : next->ends[axis][0],
                         side[!axis]);
            }
        }
}
