// Where a battle stands on the map it began on. The search follows Project Eidos's (docs/battle-backdrop.md there):
// every open square near the encounter, with every facing, costs what it would show wrong, and the cheapest is taken.
// Nothing here reads the game: it works from a snapshot, so it can run beside the game's thread.
#include "world.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdlib.h>

static const float pi = 3.14159265358979f;

u8 PcBwGrid_Tile(const PcBwGrid *grid, float x, float z) {
    int column = (int)floorf((x - grid->originX) / PC_BW_TILE), row = (int)floorf((z - grid->originZ) / PC_BW_TILE);
    if (column < 0 || row < 0 || column >= grid->width || row >= grid->depth)
        return PC_BW_OUTSIDE;
    return grid->tiles[row * grid->width + column];
}

float PcBwGrid_Height(const PcBwGrid *grid, float x, float z, float fallback) {
    int column = (int)floorf((x - grid->originX) / PC_BW_TILE), row = (int)floorf((z - grid->originZ) / PC_BW_TILE);
    if (column < 0 || row < 0 || column >= grid->width || row >= grid->depth ||
        (grid->tiles[row * grid->width + column] & PC_BW_TILE_KIND) == PC_BW_OUTSIDE)
        return fallback;
    return grid->heights[row * grid->width + column];
}

// A point of the battle in map units from the first of the player's Pokémon, before the battle is turned
static void Apart(const PcBwLayout *layout, const float battle[3], float apart[3]) {
    for (int i = 0; i < 3; i++)
        apart[i] = (battle[i] - layout->slots[0][i]) / layout->scale;
}

// The map point under the first of the player's Pokémon, its ground, and the cosine and sine of the battle's turn
typedef struct {
    float x, z, ground, c, s;
} Spot;

static Spot SpotOf(const PcBwPlacement *place) {
    return (Spot){ place->x, place->z, place->ground, cosf(place->angle), sinf(place->angle) };
}

static void Stand(const Spot *spot, const float apart[3], float map[3]) {
    const float dx = apart[0], dz = apart[2];
    map[0] = spot->x + spot->c * dx + spot->s * dz;
    map[2] = spot->z - spot->s * dx + spot->c * dz;
    map[1] = spot->ground + apart[1];
}

void PcBwPlace_ToMap(const PcBwLayout *layout, const PcBwPlacement *place, const float battle[3], float map[3]) {
    const Spot spot = SpotOf(place);
    float apart[3];
    Apart(layout, battle, apart);
    Stand(&spot, apart, map);
}

// A view of the foe's side stands on the foe's ground
static bool LooksAtFoe(const PcBwLayout *layout, u32 eye) {
    return layout->eyes[eye][1][2] < -4;
}

// A view as Apart has its points, with the foe's side this far over the player's
static void ViewApart(const PcBwLayout *layout, float foeLift, u32 eye, PcBwView *view) {
    float eyeAt[3] = { layout->eyes[eye][0][0], layout->eyes[eye][0][1], layout->eyes[eye][0][2] };
    float lookAt[3] = { layout->eyes[eye][1][0], layout->eyes[eye][1][1], layout->eyes[eye][1][2] };
    if (LooksAtFoe(layout, eye)) {
        eyeAt[1] += foeLift;
        lookAt[1] += foeLift;
    }
    Apart(layout, eyeAt, view->from);
    Apart(layout, lookAt, view->target);
    float forward[3] = { lookAt[0] - eyeAt[0], lookAt[1] - eyeAt[1], lookAt[2] - eyeAt[2] };
    float flat = sqrtf(forward[0] * forward[0] + forward[2] * forward[2]);
    if (flat < 0.00001f)
        flat = 0.00001f;
    float side[3] = { forward[2] / flat, 0, -forward[0] / flat };
    float reach = sqrtf(flat * flat + forward[1] * forward[1]);
    for (int ray = 0; ray < PC_BW_LENS_RAYS; ray++) {
        static const float across[5] = { 0, -0.36f, 0.36f, -0.2f, 0.2f }, up[5] = { 0, 0, 0, 0.16f, 0.16f };
        float battle[3];
        for (int i = 0; i < 3; i++)
            battle[i] = eyeAt[i] + 0.34f * (forward[i] + across[ray] * reach * side[i] + (i == 1 ? up[ray] * reach : 0));
        Apart(layout, battle, view->nearPoint[ray]);
    }
    for (int corner = 0; corner < PC_BW_CORNERS; corner++) {
        float battle[3];
        for (int i = 0; i < 3; i++)
            battle[i] = eyeAt[i] + 0.6f * (forward[i] + (corner ? 0.42f : -0.42f) * reach * side[i] - (i == 1 ? 0.24f * reach : 0));
        Apart(layout, battle, view->corners[corner]);
    }
}

// Placement and prop removal must inspect the same lines in map space.
void PcBwPlace_View(const PcBwLayout *layout, const PcBwPlacement *place, u32 eye, PcBwView *view) {
    const Spot spot = SpotOf(place);
    PcBwView apart;
    ViewApart(layout, place->foeLift, eye, &apart);
    Stand(&spot, apart.from, view->from);
    Stand(&spot, apart.target, view->target);
    for (int ray = 0; ray < PC_BW_LENS_RAYS; ray++)
        Stand(&spot, apart.nearPoint[ray], view->nearPoint[ray]);
    for (int corner = 0; corner < PC_BW_CORNERS; corner++)
        Stand(&spot, apart.corners[corner], view->corners[corner]);
}

static void BodyApart(const PcBwLayout *layout, float foeLift, u32 slot, u32 point, float apart[3]) {
    static const float heights[PC_BW_BODY_POINTS] = { 0.15f, 0.5f, 0.95f, 0.5f, 0.5f };
    float lift = slot < layout->ownCount ? 0 : foeLift;
    float battle[3] = { layout->slots[slot][0] + (point == 3 ? -1 : point == 4 ? 1 : 0) * layout->bodyHalfWidth,
                        layout->slots[slot][1] + lift + heights[point] * layout->bodyHeight, layout->slots[slot][2] };
    Apart(layout, battle, apart);
}

void PcBwPlace_BodyPoint(const PcBwLayout *layout, const PcBwPlacement *place, u32 slot, u32 point, float to[3]) {
    const Spot spot = SpotOf(place);
    float apart[3];
    BodyApart(layout, place->foeLift, slot, point, apart);
    Stand(&spot, apart, to);
}

void PcBwPlace_ToBattle(const PcBwLayout *layout, const PcBwPlacement *place, const float map[3], float battle[3]) {
    float c = cosf(place->angle), s = sinf(place->angle);
    float ux = map[0] - place->x, uz = map[2] - place->z;
    battle[0] = layout->scale * (c * ux - s * uz) + layout->slots[0][0];
    battle[2] = layout->scale * (s * ux + c * uz) + layout->slots[0][2];
    battle[1] = layout->scale * (map[1] - place->ground) + layout->slots[0][1];
}

// Boxes are kept eight together, axis by axis, in the processor's own fours, so that a line is tested against all of
// them in a few instructions
enum { TOGETHER = 8 };
typedef float Four __attribute__((vector_size(16)));
typedef s32 FourBits __attribute__((vector_size(16)));
typedef union {
    // side[0] is where each begins and side[1] where it ends
    float side[2][3][TOGETHER];
    Four fours[2][3][TOGETHER / 4];
} Boxes;
static inline Four Larger(Four a, Four b) {
    const FourBits first = a > b;
    return (Four)((first & (FourBits)a) | (~first & (FourBits)b));
}
static inline Four Smaller(Four a, Four b) {
    const FourBits first = a < b;
    return (Four)((first & (FourBits)a) | (~first & (FourBits)b));
}

// Eight triangles over a cell, one after another: the boxes round them, and the first vertex of each
typedef struct {
    Boxes boxes;
    u32 first[TOGETHER];
} Leaf;
// The snapshot's triangles by the squares they lie over, for lines of sight
struct PcBwIndex {
    const PcBwSnapshot *snapshot;
    float originX, originZ;
    int width, depth;
    // leaves[firstLeaf[i]] .. leaves[firstLeaf[i + 1]] are the triangles over cell i, in their own order. A cell can
    // hold hundreds and a line misses most: groups[firstGroup[i]] and on are the boxes round eight leaves each
    u32 *firstLeaf, *firstGroup;
    Leaf *leaves;
    Boxes *groups;
    // The object of each triangle
    u32 *owner;
    // Whether faces that are drawn plain black count as nothing
    bool skipBlank;
    // and those with a picture on them too
    bool skipBlack;
    // Whether the ground counts as nothing
    bool skipTerrain;
    // and whether all but the ground does
    bool onlyTerrain;
};

// A room's map is skirted with plain black faces where the DS showed nothing: untextured, opaque and black. Some have
// the floor's picture on them, in black all the same: painted counts those too
static bool Blank(const PcGxVertex *v, bool painted) {
    for (int corner = 0; corner < 3; corner++)
        if ((!painted && ((v[corner].texture >> 26) & 7) != 0) || v[corner].color[3] < 0.5f ||
            v[corner].color[0] + v[corner].color[1] + v[corner].color[2] > 0.12f)
            return false;
    return true;
}

void PcBwIndex_SkipBlank(PcBwIndex *index, bool skip) {
    index->skipBlank = skip;
}
void PcBwIndex_SkipBlack(PcBwIndex *index, bool skip) {
    index->skipBlack = skip;
}
void PcBwIndex_SkipTerrain(PcBwIndex *index, bool skip) {
    index->skipTerrain = skip;
}
void PcBwIndex_OnlyTerrain(PcBwIndex *index, bool only) {
    index->onlyTerrain = only;
}
enum { CELL = 2 * PC_BW_TILE };

// The box round a triangle, and the columns and rows of cells it lies over, from and to
typedef struct {
    float min[3], max[3];
    s16 columns[2], rows[2];
} Extent;

static s16 CellAt(float along, int count) {
    return (s16)SDL_clamp((int)floorf(along / CELL), 0, count - 1);
}

static void EmptyBoxes(Boxes *boxes) {
    for (int axis = 0; axis < 3; axis++)
        for (int i = 0; i < TOGETHER; i++) {
            boxes->side[0][axis][i] = 1e30f;
            boxes->side[1][axis][i] = -1e30f;
        }
}

// Puts each triangle into the cells it lies over
static bool FillCells(PcBwIndex *index, Extent *extents, u32 triangles) {
    const u32 cellCount = (u32)(index->width * index->depth);
    // How many triangles each cell has, and then how many it has been given
    u32 *counts = SDL_calloc(cellCount, sizeof(u32));
    index->firstLeaf = SDL_malloc((cellCount + 1) * sizeof(u32));
    index->firstGroup = SDL_malloc((cellCount + 1) * sizeof(u32));
    if (!counts || !index->firstLeaf || !index->firstGroup) {
        SDL_free(counts);
        return false;
    }
    for (u32 i = 0; i < triangles; i++) {
        Extent *extent = &extents[i];
        for (int end = 0; end < 2; end++) {
            const float *at = end ? extent->max : extent->min;
            extent->columns[end] = CellAt(at[0] - index->originX, index->width);
            extent->rows[end] = CellAt(at[2] - index->originZ, index->depth);
        }
        for (int row = extent->rows[0]; row <= extent->rows[1]; row++)
            for (int column = extent->columns[0]; column <= extent->columns[1]; column++)
                counts[row * index->width + column]++;
    }
    u32 leaves = 0, groups = 0;
    for (u32 cell = 0; cell < cellCount; cell++) {
        const u32 own = (counts[cell] + TOGETHER - 1) / TOGETHER;
        index->firstLeaf[cell] = leaves;
        index->firstGroup[cell] = groups;
        leaves += own;
        groups += (own + TOGETHER - 1) / TOGETHER;
        counts[cell] = 0;
    }
    index->firstLeaf[cellCount] = leaves;
    index->firstGroup[cellCount] = groups;
    index->leaves = SDL_malloc((leaves + 1) * sizeof(Leaf));
    index->groups = SDL_malloc((groups + 1) * sizeof(Boxes));
    if (!index->leaves || !index->groups) {
        SDL_free(counts);
        return false;
    }
    for (u32 i = 0; i < triangles; i++) {
        const Extent *extent = &extents[i];
        for (int row = extent->rows[0]; row <= extent->rows[1]; row++)
            for (int column = extent->columns[0]; column <= extent->columns[1]; column++) {
                const u32 cell = (u32)(row * index->width + column), at = counts[cell]++, leafAt = at / TOGETHER;
                Leaf *leaf = &index->leaves[index->firstLeaf[cell] + leafAt];
                if (at % TOGETHER == 0)
                    EmptyBoxes(&leaf->boxes);
                leaf->first[at % TOGETHER] = i * 3;
                for (int axis = 0; axis < 3; axis++) {
                    leaf->boxes.side[0][axis][at % TOGETHER] = extent->min[axis] - 0.1f;
                    leaf->boxes.side[1][axis][at % TOGETHER] = extent->max[axis] + 0.1f;
                }
            }
    }
    for (u32 cell = 0; cell < cellCount; cell++)
        for (u32 leaf = index->firstLeaf[cell]; leaf < index->firstLeaf[cell + 1]; leaf++) {
            const u32 at = leaf - index->firstLeaf[cell];
            Boxes *group = &index->groups[index->firstGroup[cell] + at / TOGETHER];
            if (at % TOGETHER == 0)
                EmptyBoxes(group);
            for (int axis = 0; axis < 3; axis++) {
                const Four *begins = index->leaves[leaf].boxes.fours[0][axis];
                const Four *ends = index->leaves[leaf].boxes.fours[1][axis];
                const Four low = Smaller(begins[0], begins[1]), high = Larger(ends[0], ends[1]);
                group->side[0][axis][at % TOGETHER] = fminf(fminf(low[0], low[1]), fminf(low[2], low[3]));
                group->side[1][axis][at % TOGETHER] = fmaxf(fmaxf(high[0], high[1]), fmaxf(high[2], high[3]));
            }
        }
    SDL_free(counts);
    return true;
}

PcBwIndex *PcBwIndex_Create(const PcBwSnapshot *snapshot) {
    const u32 triangles = snapshot->vertexCount / 3;
    PcBwIndex *index = SDL_calloc(1, sizeof(*index));
    Extent *extents = SDL_malloc((triangles + 1) * sizeof(Extent));
    if (index)
        index->owner = SDL_calloc(triangles + 1, sizeof(u32));
    if (!index || !extents || !index->owner) {
        SDL_free(extents);
        PcBwIndex_Destroy(index);
        return NULL;
    }
    index->snapshot = snapshot;
    float min[3] = { 1e30f, 1e30f, 1e30f }, max[3] = { -1e30f, -1e30f, -1e30f };
    for (u32 i = 0; i < triangles; i++) {
        const PcGxVertex *v = &snapshot->vertices[i * 3];
        for (int axis = 0; axis < 3; axis++) {
            extents[i].min[axis] = fminf(v[0].clip[axis], fminf(v[1].clip[axis], v[2].clip[axis]));
            extents[i].max[axis] = fmaxf(v[0].clip[axis], fmaxf(v[1].clip[axis], v[2].clip[axis]));
            min[axis] = fminf(min[axis], extents[i].min[axis]);
            max[axis] = fmaxf(max[axis], extents[i].max[axis]);
        }
    }
    if (!triangles)
        min[0] = min[2] = max[0] = max[2] = 0;
    index->originX = min[0];
    index->originZ = min[2];
    index->width = SDL_clamp((int)((max[0] - min[0]) / CELL) + 1, 1, 512);
    index->depth = SDL_clamp((int)((max[2] - min[2]) / CELL) + 1, 1, 512);
    for (u32 object = 0; object < snapshot->objectCount; object++) {
        const PcBwObject *o = &snapshot->objects[object];
        for (u32 i = o->firstVertex; i + 2 < o->firstVertex + o->vertexCount; i += 3)
            index->owner[i / 3] = object;
    }
    const bool filled = FillCells(index, extents, triangles);
    SDL_free(extents);
    if (!filled) {
        PcBwIndex_Destroy(index);
        return NULL;
    }
    return index;
}

void PcBwIndex_Destroy(PcBwIndex *index) {
    if (!index)
        return;
    SDL_free(index->firstLeaf);
    SDL_free(index->firstGroup);
    SDL_free(index->leaves);
    SDL_free(index->groups);
    SDL_free(index->owner);
    SDL_free(index);
}

// Moller and Trumbore's test, for a segment, with the ends themselves left out
static bool CrossesTriangle(const float a[3], const float b[3], const PcGxVertex *v) {
    float d[3], e1[3], e2[3], p[3], t[3], q[3];
    for (int i = 0; i < 3; i++) {
        d[i] = b[i] - a[i];
        e1[i] = v[1].clip[i] - v[0].clip[i];
        e2[i] = v[2].clip[i] - v[0].clip[i];
        t[i] = a[i] - v[0].clip[i];
    }
    p[0] = d[1] * e2[2] - d[2] * e2[1];
    p[1] = d[2] * e2[0] - d[0] * e2[2];
    p[2] = d[0] * e2[1] - d[1] * e2[0];
    float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
    if (fabsf(det) < 1e-6f)
        return false;
    float u = (t[0] * p[0] + t[1] * p[1] + t[2] * p[2]) / det;
    if (u < 0 || u > 1)
        return false;
    q[0] = t[1] * e1[2] - t[2] * e1[1];
    q[1] = t[2] * e1[0] - t[0] * e1[2];
    q[2] = t[0] * e1[1] - t[1] * e1[0];
    float w = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) / det;
    if (w < 0 || u + w > 1)
        return false;
    float along = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) / det;
    return along > 0.02f && along < 0.98f;
}

static const u32 nothing = UINT32_MAX;
typedef struct {
    // Its ends, and one over its length along each axis
    const float *at, *to;
    float over[3];
    // The part of it that is looked at, as shares of its length
    float begin, end;
    // What it has met, whether it is followed past that to something else, and whether only the ground and what is not
    // the ground are something else to one another
    u32 hit;
    bool further, kinds;
    // An object's triangles lie together, so the last answer mostly holds: the object it was for, and whether the line
    // passes that object
    u32 known;
    bool passes;
} Line;

// Whether a line comes into the box round an object, and a little more
static bool Meets(const Line *line, const PcBwObject *object) {
    const float margin = 0.1f;
    float from = 0, to = 1;
    for (int i = 0; i < 3; i++) {
        const float low = (object->min[i] - margin - line->at[i]) * line->over[i],
                    high = (object->max[i] + margin - line->at[i]) * line->over[i];
        from = fmaxf(from, fminf(low, high));
        to = fminf(to, fmaxf(low, high));
    }
    return from <= to;
}

// Which of eight boxes the looked-at part of a line comes into, a bit for each: most of what stands near a line does
// not cross it
static u32 Met(const Line *line, const Boxes *boxes) {
    u32 met = 0;
    for (int half = 0; half < TOGETHER / 4; half++) {
        Four from = { line->begin, line->begin, line->begin, line->begin };
        Four to = { line->end, line->end, line->end, line->end };
        for (int axis = 0; axis < 3; axis++) {
            const bool back = line->over[axis] < 0;
            from = Larger(from, (boxes->fours[back][axis][half] - line->at[axis]) * line->over[axis]);
            to = Smaller(to, (boxes->fours[!back][axis][half] - line->at[axis]) * line->over[axis]);
        }
        const FourBits bits = (from <= to) & (FourBits){ 1, 2, 4, 8 };
        met |= (u32)(bits[0] | bits[1] | bits[2] | bits[3]) << (half * 4);
    }
    return met;
}

// Whether a line that comes into a triangle's box crosses it, and the triangle counts
static bool Stops(const PcBwIndex *index, Line *line, u32 first, u32 owner) {
    const PcBwSnapshot *snapshot = index->snapshot;
    if (owner != line->known) {
        const PcBwObject *of = &snapshot->objects[owner];
        line->known = owner;
        line->passes = (of->flags & PC_BW_OBJECT_HIDDEN) ||
                       (of->kind == PC_BW_TERRAIN ? index->skipTerrain : index->onlyTerrain || !Meets(line, of));
    }
    const PcGxVertex *v = &snapshot->vertices[first];
    return !line->passes && !((index->skipBlank || index->skipBlack) && Blank(v, index->skipBlack)) &&
           CrossesTriangle(line->at, line->to, v);
}

// Whether an object is something else than what the line has met
static bool Else(const PcBwIndex *index, const Line *line, u32 owner) {
    const PcBwObject *objects = index->snapshot->objects;
    if (line->hit == nothing || !line->kinds)
        return owner != line->hit;
    return (objects[owner].kind == PC_BW_TERRAIN) != (objects[line->hit].kind == PC_BW_TERRAIN);
}

// Follows a line through the triangles over a cell, in their order. Returns whether it ends there
static bool EndsInCell(const PcBwIndex *index, Line *line, u32 cell) {
    u32 leaves = index->firstLeaf[cell];
    for (u32 group = index->firstGroup[cell]; group < index->firstGroup[cell + 1]; group++, leaves += TOGETHER)
        for (u32 near = Met(line, &index->groups[group]); near; near &= near - 1) {
            const Leaf *leaf = &index->leaves[leaves + (u32)__builtin_ctz(near)];
            for (u32 met = Met(line, &leaf->boxes); met; met &= met - 1) {
                const u32 first = leaf->first[__builtin_ctz(met)], owner = index->owner[first / 3];
                if (!Else(index, line, owner) || !Stops(index, line, first, owner))
                    continue;
                line->further = line->further && line->hit == nothing;
                line->hit = owner;
                if (!line->further)
                    return true;
            }
        }
    return false;
}

// Narrows a part of a line to where it is over a row of cells, or a column, and a little more: wider than the boxes
// round the triangles are drawn
static const float beside = 0.2f;
static void Narrow(float start, float over, int cell, float *begin, float *end) {
    const float one = ((float)(cell * CELL) - beside - start) * over;
    const float other = ((float)((cell + 1) * CELL) + beside - start) * over;
    *begin = fmaxf(*begin, fminf(one, other));
    *end = fminf(*end, fmaxf(one, other));
}

// Follows a line through the cells it lies over and no others, and through each only what it meets there: a triangle
// over several is found in the one where the line comes to it. Where it meets two objects this does not tell which
// counts
static void FollowClosely(const PcBwIndex *index, Line *line) {
    const float x = line->at[0] - index->originX, z = line->at[2] - index->originZ;
    const float dx = line->to[0] - line->at[0], dz = line->to[2] - line->at[2];
    const int top = SDL_max((int)floorf((fminf(z, z + dz) - beside) / CELL), 0);
    const int bottom = SDL_min((int)floorf((fmaxf(z, z + dz) + beside) / CELL), index->depth - 1);
    for (int row = top; row <= bottom; row++) {
        float begin = 0, end = 1;
        Narrow(z, line->over[2], row, &begin, &end);
        const float from = x + dx * begin, to = x + dx * end;
        const int left = SDL_max((int)floorf((fminf(from, to) - beside) / CELL), 0);
        const int right = SDL_min((int)floorf((fmaxf(from, to) + beside) / CELL), index->width - 1);
        for (int column = left; column <= right; column++) {
            line->begin = begin;
            line->end = end;
            Narrow(x, line->over[0], column, &line->begin, &line->end);
            if (EndsInCell(index, line, (u32)(row * index->width + column)))
                return;
        }
    }
}

// Follows a line from its start through every cell near it, to the first object that is met on that way: not always the
// nearest, but the one that places have been weighed by
static void FollowInOrder(const PcBwIndex *index, Line *line) {
    const float *a = line->at, *b = line->to;
    float length = sqrtf((b[0] - a[0]) * (b[0] - a[0]) + (b[2] - a[2]) * (b[2] - a[2]));
    int steps = (int)(length / (CELL / 2)) + 1, lastColumn = 0, lastRow = 0;
    for (int step = 0; step <= steps; step++) {
        float along = (float)step / steps;
        float x = a[0] + (b[0] - a[0]) * along, z = a[2] + (b[2] - a[2]) * along;
        int column = (int)floorf((x - index->originX) / CELL), row = (int)floorf((z - index->originZ) / CELL);
        if (step && column == lastColumn && row == lastRow)
            continue;
        for (int dz = -1; dz <= 1; dz++)
            for (int dx = -1; dx <= 1; dx++) {
                int cx = column + dx, cz = row + dz;
                if (cx < 0 || cz < 0 || cx >= index->width || cz >= index->depth)
                    continue;
                // The step before went through this cell
                if (step && abs(cx - lastColumn) <= 1 && abs(cz - lastRow) <= 1)
                    continue;
                if (EndsInCell(index, line, (u32)(cz * index->width + cx)))
                    return;
            }
        lastColumn = column;
        lastRow = row;
    }
}

// The object a line meets, nothing for none. further asks for the first on its way (FollowInOrder), and kinds only for
// one that is ground if the first is and is not if it is not; otherwise it is any of those met
static u32 Follow(const PcBwIndex *index, const float a[3], const float b[3], bool further, bool kinds) {
    Line line = { .at = a, .to = b, .hit = nothing, .further = further, .kinds = kinds, .known = nothing };
    for (int i = 0; i < 3; i++) {
        const float d = b[i] - a[i];
        line.over[i] = 1 / (fabsf(d) < 1e-6f ? 1e-6f : d);
    }
    FollowClosely(index, &line);
    // Ended by something else than it met first here: which of the two is the first on its way has to be found
    if (further && !line.further) {
        line.hit = nothing;
        line.begin = 0;
        line.end = 1;
        FollowInOrder(index, &line);
    }
    return line.hit;
}

// A picture with holes (a fence, leaves) or one that lets light through does not hide what is behind it as a wall
// does, but from a low camera it still stands in front: it counts.
bool PcBwIndex_Crossed(PcBwIndex *index, const float a[3], const float b[3], u32 *object) {
    const u32 hit = Follow(index, a, b, object, false);
    if (hit != nothing && object)
        *object = hit;
    return hit != nothing;
}

// What each fault costs, in the units of Eidos's fitted weights: a square of distance is 6.
static const float costWall = 130, costWrongGround = 60, costOffEncounter = 25;
static const float costLevelUnit = 30, costOtherLevel = 150, costOtherFloor = 40, stepLimit = 20;
static const float costBetweenWall = 40, costBetweenObject = 35;
static const float costSightCommand = 28, costSightOpening = 14, costSightSide = 12, costSightTerrain = 1.6f;
// An object across a line goes, whole (visibility.c): it costs a view its scenery, not the Pokémon
static const float costSightObject = 0.3f;
// The Pokémon after a side's first count for less: in a rotation battle two of each side stand out of the picture
static const float costLaterSlot = 0.35f;
static const float costDrift = 20, costLens = 70, costCorner = 20, costBuried = 160;
static const float costAhead = 15, costBehind = 5;
static const float costDistance = 6, costTurn = 18, costAbout = 60;
enum { FACINGS = 16 };

typedef struct {
    const PcBwSnapshot *snapshot;
    const PcBwLayout *layout;
    const PcBwIndex *index;
    u8 encounterTile;
    // Every camera's view (ViewApart), and how far over the player's side the foe's was when it was made
    PcBwView views[PC_BW_EYES];
    float lifts[PC_BW_EYES];
} Search;

// The cameras on the way, without the ends of the waiting one's
enum { WAY = PC_BW_EYE_TURNS + 1 };
// A place while it is weighed: first by its squares, then by what stands there, then by one camera after another. Its
// cost is what is known of it so far, and only grows
typedef struct {
    Spot spot;
    float angle, foeLift, foeGround, cost, parts[PC_BW_COST_COUNT];
    u32 faults, steps;
    // What is known to come yet, from cameras that stand in something
    float ahead;
    float slots[PC_BW_MAX_SLOTS][3], eyes[WAY][3];
    // Of each camera, whether it is under the ground and how many things it stands in
    bool buried[WAY];
    u16 within[WAY];
} Place;

static void StartSearch(Search *search, const PcBwSnapshot *snapshot, const PcBwLayout *layout,
                        const PcBwIndex *index) {
    const float *player = snapshot->encounter.player;
    search->snapshot = snapshot;
    search->layout = layout;
    search->index = index;
    search->encounterTile = PcBwGrid_Tile(&snapshot->grid, player[0], player[2]);
    for (u32 eye = 0; eye < layout->eyeCount + layout->driftCount; eye++) {
        search->lifts[eye] = 0;
        ViewApart(layout, 0, eye, &search->views[eye]);
    }
}

// Most places have both sides on one level: a view is made anew only where that changes, and it looks at the foe's side
static const PcBwView *ViewFor(Search *search, const Place *place, u32 eye) {
    if (search->lifts[eye] != place->foeLift && LooksAtFoe(search->layout, eye)) {
        search->lifts[eye] = place->foeLift;
        ViewApart(search->layout, place->foeLift, eye, &search->views[eye]);
    }
    return &search->views[eye];
}

static bool Open(u8 tile, const Search *search) {
    u8 kind = tile & PC_BW_TILE_KIND;
    return search->snapshot->encounter.environment == PC_BW_SURF ? kind == PC_BW_WATER : kind == PC_BW_FLOOR;
}

static float TileCost(const Search *search, u8 tile) {
    u8 kind = tile & PC_BW_TILE_KIND;
    if (kind == PC_BW_OUTSIDE || kind == PC_BW_WALL)
        return costWall;
    if (!Open(tile, search))
        return costWrongGround;
    // A battle that began in tall grass stays in it
    if ((search->encounterTile & PC_BW_TILE_ENCOUNTER) && !(tile & PC_BW_TILE_ENCOUNTER))
        return costOffEncounter;
    return 0;
}

// How far from the encounter, and how far from the way the player looked
static void WeighWay(const Search *search, Place *place) {
    const PcBwEncounter *encounter = &search->snapshot->encounter;
    // On a walkway over the grass the battle began in, or under it
    if (fabsf(place->spot.ground - encounter->player[1]) > stepLimit)
        place->parts[PC_BW_COST_LEVEL] = costOtherFloor;
    float dx = (place->spot.x - encounter->player[0]) / PC_BW_TILE;
    float dz = (place->spot.z - encounter->player[2]) / PC_BW_TILE;
    place->parts[PC_BW_COST_DISTANCE] = costDistance * sqrtf(dx * dx + dz * dz);
    float turn = fabsf(remainderf(place->angle - encounter->facing, 2 * pi));
    place->parts[PC_BW_COST_TURN] = costTurn * turn / (pi / 4);
    // A trainer stands where the player looks: the battle turns a little, and about only where no other place will do
    if (encounter->trainer && turn > pi / 4 + 0.01f)
        place->parts[PC_BW_COST_TURN] += costAbout;
}

// Each Pokémon's own square and ground
static void WeighSlots(const Search *search, Place *place) {
    const PcBwLayout *layout = search->layout;
    const PcBwGrid *grid = &search->snapshot->grid;
    const float own = place->spot.ground;
    float *parts = place->parts, foeGround = 0;
    for (u32 slot = 0; slot < layout->slotCount; slot++) {
        float apart[3], *at = place->slots[slot];
        Apart(layout, layout->slots[slot], apart);
        Stand(&place->spot, apart, at);
        u8 tile = PcBwGrid_Tile(grid, at[0], at[2]);
        bool first = slot == 0 || slot == layout->ownCount;
        parts[PC_BW_COST_TILE] += TileCost(search, tile) * (first ? 1 : costLaterSlot);
        // No Pokémon stands in a wall, off the map or on the wrong kind of ground, whichever of its side it is
        if (!Open(tile, search))
            place->faults |= 1u << ((tile & PC_BW_TILE_KIND) == PC_BW_WALL      ? PC_BW_FAULT_SLOT_WALL
                                    : (tile & PC_BW_TILE_KIND) == PC_BW_OUTSIDE ? PC_BW_FAULT_SLOT_OFF_MAP
                                                                                : PC_BW_FAULT_SLOT_GROUND);
        float ground = PcBwGrid_Height(grid, at[0], at[2], own);
        if (slot >= layout->ownCount) {
            foeGround += ground;
        } else if (fabsf(ground - own) > 1) {
            parts[PC_BW_COST_LEVEL] += costLevelUnit * fabsf(ground - own) * layout->scale;
            if (fabsf(ground - own) > stepLimit)
                place->faults |= 1u << PC_BW_FAULT_SLOT_LEVEL;
        }
    }
    if (layout->slotCount > layout->ownCount) {
        foeGround /= layout->slotCount - layout->ownCount;
        float apart = fabsf(foeGround - own);
        parts[PC_BW_COST_LEVEL] += apart > stepLimit ? costOtherLevel : costLevelUnit * apart * layout->scale;
        if (apart > stepLimit)
            place->faults |= 1u << PC_BW_FAULT_SLOT_LEVEL;
        place->foeLift = (foeGround - own) * layout->scale;
        // The foes share one ground: one of them on another counts as the player's do
        for (u32 slot = layout->ownCount; slot < layout->slotCount; slot++) {
            float ground = PcBwGrid_Height(grid, place->slots[slot][0], place->slots[slot][2], foeGround);
            if (fabsf(ground - foeGround) > 1)
                parts[PC_BW_COST_LEVEL] += costLevelUnit * fabsf(ground - foeGround) * layout->scale;
            if (fabsf(ground - foeGround) > stepLimit)
                place->faults |= 1u << PC_BW_FAULT_SLOT_LEVEL;
        }
    }
    place->foeGround = foeGround;
}

static const float *FoeLead(const PcBwLayout *layout, const Place *place) {
    return place->slots[layout->ownCount < layout->slotCount ? layout->ownCount : 0];
}

// The squares between the two sides, and the open ground ahead of the player's side and behind it
static void WeighRoom(const Search *search, Place *place) {
    const PcBwGrid *grid = &search->snapshot->grid;
    const float *own = place->slots[0], *foe = FoeLead(search->layout, place);
    float span = sqrtf((foe[0] - own[0]) * (foe[0] - own[0]) + (foe[2] - own[2]) * (foe[2] - own[2]));
    int between = (int)(span / PC_BW_TILE);
    for (int i = 1; i < between; i++) {
        float along = (float)i / between;
        u8 tile = PcBwGrid_Tile(grid, own[0] + (foe[0] - own[0]) * along, own[2] + (foe[2] - own[2]) * along);
        if ((tile & PC_BW_TILE_KIND) == PC_BW_WALL || (tile & PC_BW_TILE_KIND) == PC_BW_OUTSIDE)
            place->parts[PC_BW_COST_BETWEEN] += costBetweenWall;
    }
    float ahead[2] = { -place->spot.s, -place->spot.c };
    int openAhead = 0, openBehind = 0;
    for (int i = 1; i <= 6 && Open(PcBwGrid_Tile(grid, own[0] + ahead[0] * i * PC_BW_TILE, own[2] + ahead[1] * i * PC_BW_TILE), search); i++)
        openAhead++;
    for (int i = 1; i <= 4 && Open(PcBwGrid_Tile(grid, own[0] - ahead[0] * i * PC_BW_TILE, own[2] - ahead[1] * i * PC_BW_TILE), search); i++)
        openBehind++;
    place->parts[PC_BW_COST_ROOM] = costAhead * (6 - openAhead) + costBehind * (4 - openBehind);
}

// Where the cameras on the way stand. Returns whether one is under the ground
static bool PlaceEyes(Search *search, Place *place) {
    const PcBwLayout *layout = search->layout;
    const PcBwGrid *grid = &search->snapshot->grid;
    bool buried = false;
    for (u32 eye = 0; eye < layout->eyeCount; eye++) {
        float *at = place->eyes[eye];
        Stand(&place->spot, ViewFor(search, place, eye)->from, at);
        place->buried[eye] = (PcBwGrid_Tile(grid, at[0], at[2]) & PC_BW_TILE_KIND) != PC_BW_OUTSIDE &&
                             at[1] < PcBwGrid_Height(grid, at[0], at[2], place->spot.ground) + 1 / layout->scale;
        buried |= place->buried[eye];
    }
    return buried;
}

// Buildings and props that stand in a Pokémon's own space or on the line between the sides, and those a camera stands
// in
static void WeighThings(const Search *search, Place *place) {
    enum { STEPS = 8 };
    const PcBwSnapshot *snapshot = search->snapshot;
    const PcBwLayout *layout = search->layout;
    const float *own = place->slots[0], *foe = FoeLead(layout, place);
    const float reach = layout->bodyHalfWidth / layout->scale, height = layout->bodyHeight / layout->scale;
    const float margin = PcBwLayout_Margin(layout, 6);
    float line[STEPS][2];
    for (int step = 1; step < STEPS; step++) {
        const float along = step / 8.0f;
        line[step][0] = own[0] + (foe[0] - own[0]) * along;
        line[step][1] = own[2] + (foe[2] - own[2]) * along;
    }
    // Every Pokémon and every camera is within this: most things are not near it, and are asked no more
    const float off = fmaxf(reach, margin) + 1;
    float low[2] = { own[0], own[2] }, high[2] = { own[0], own[2] };
    for (u32 i = 1; i < layout->slotCount + layout->eyeCount; i++) {
        const float *at = i < layout->slotCount ? place->slots[i] : place->eyes[i - layout->slotCount];
        low[0] = fminf(low[0], at[0]), high[0] = fmaxf(high[0], at[0]);
        low[1] = fminf(low[1], at[2]), high[1] = fmaxf(high[1], at[2]);
    }
    SDL_zeroa(place->within);
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        const float *min = object->min, *max = object->max;
        if (min[0] > high[0] + off || max[0] < low[0] - off || min[2] > high[1] + off || max[2] < low[1] - off ||
            object->kind == PC_BW_TERRAIN || (object->flags & PC_BW_OBJECT_HIDDEN))
            continue;
        for (u32 slot = 0; slot < layout->slotCount; slot++) {
            const float *at = place->slots[slot];
            const float ground = slot < layout->ownCount ? place->spot.ground : place->foeGround;
            if (at[0] + reach > min[0] && at[0] - reach < max[0] && at[2] + reach > min[2] && at[2] - reach < max[2] &&
                max[1] > ground + 4 && min[1] < ground + height)
                place->parts[PC_BW_COST_BETWEEN] += costBetweenObject * 2;
        }
        for (int step = 1; step < STEPS && max[1] > place->spot.ground + 6; step++)
            if (line[step][0] > min[0] && line[step][0] < max[0] && line[step][1] > min[2] && line[step][1] < max[2]) {
                place->parts[PC_BW_COST_BETWEEN] += costBetweenObject;
                break;
            }
        for (u32 eye = 0; eye < layout->eyeCount; eye++) {
            const float *at = place->eyes[eye];
            place->within[eye] += at[0] > min[0] - margin && at[0] < max[0] + margin && at[1] > min[1] - margin &&
                                  at[1] < max[1] + margin && at[2] > min[2] - margin && at[2] < max[2] + margin;
        }
    }
    for (u32 eye = 0; eye < layout->eyeCount; eye++)
        place->ahead += costLens * layout->eyeWeights[eye] * place->within[eye];
}

// How much of a cost a line across one of these brings. The ground cannot be taken away as an object can
static float Across(const Search *search, u32 hit, float ground) {
    return search->snapshot->objects[hit].kind == PC_BW_TERRAIN ? ground : costSightObject;
}

// Whether a line from a camera meets nothing; hit, if asked, gets what tells whether it met the ground first
static bool Sees(const Search *search, const Place *place, const float from[3], const float apart[3], u32 *hit) {
    float to[3];
    Stand(&place->spot, apart, to);
    const u32 met = Follow(search->index, from, to, hit, true);
    if (hit)
        *hit = met;
    return met == nothing;
}

// One camera on the way: where it stands, and its lines to each Pokémon's feet, middle, head and sides
static void WeighEye(Search *search, Place *place, u32 eye) {
    const PcBwLayout *layout = search->layout;
    const PcBwView *view = ViewFor(search, place, eye);
    const float *from = place->eyes[eye], counts = layout->eyeWeights[eye];
    float *parts = place->parts;
    // Under the ground at any point of the camera's way, the picture is the ground's underside
    if (place->buried[eye])
        parts[PC_BW_COST_LENS] += costBuried * counts;
    for (u32 i = 0; i < place->within[eye]; i++)
        parts[PC_BW_COST_LENS] += costLens * counts;
    place->ahead -= costLens * counts * place->within[eye];
    // What is right in front of the lens fills the screen: lines through the middle of the picture and toward
    // its sides, a third of the way to what the camera looks at
    for (int ray = 0; ray < PC_BW_LENS_RAYS; ray++)
        if (!Sees(search, place, from, view->nearPoint[ray], NULL))
            parts[PC_BW_COST_LENS] += costLens * counts * (ray ? 0.5f : 1);
    // A rail or a trunk that stands close by at the picture's side covers less, and stays
    for (int corner = 0; corner < PC_BW_CORNERS; corner++)
        if (!Sees(search, place, from, view->corners[corner], NULL))
            parts[PC_BW_COST_LENS] += costCorner * counts;
    u32 hit;
    // A view on the camera's way sees what it looks at, or the place is poorer for it
    if (eye >= 2 && !Sees(search, place, from, view->target, &hit))
        parts[PC_BW_COST_SIGHT] += costSightCommand * counts * Across(search, hit, costSightTerrain);
    for (u32 slot = 0; eye < 2 && slot < layout->slotCount; slot++)
        for (u32 point = 0; point < PC_BW_BODY_POINTS; point++) {
            float apart[3];
            BodyApart(layout, place->foeLift, slot, point, apart);
            if (Sees(search, place, from, apart, &hit))
                continue;
            float weight = point >= 3 ? costSightSide : eye ? costSightOpening : costSightCommand;
            weight *= Across(search, hit, costSightTerrain);
            if (slot != 0 && slot != layout->ownCount)
                weight *= costLaterSlot;
            parts[PC_BW_COST_SIGHT] += weight;
        }
}

// One end of the waiting camera's way: its lens, and its lines to the two leads
static void WeighDrift(Search *search, Place *place, u32 eye) {
    const PcBwLayout *layout = search->layout;
    const PcBwView *view = ViewFor(search, place, eye);
    float *parts = place->parts, from[3];
    u32 hit;
    Stand(&place->spot, view->from, from);
    for (int ray = 0; ray < PC_BW_LENS_RAYS; ray++)
        if (!Sees(search, place, from, view->nearPoint[ray], &hit))
            parts[PC_BW_COST_LENS] += costDrift * Across(search, hit, 1);
    for (u32 side = 0; side < 2; side++)
        for (u32 point = 0; point < 3; point++) {
            float apart[3];
            BodyApart(layout, place->foeLift, side ? layout->ownCount : 0, point, apart);
            if (!Sees(search, place, from, apart, &hit))
                parts[PC_BW_COST_SIGHT] += costDrift * Across(search, hit, 1);
        }
}

static void AddUp(Place *place) {
    float total = 0;
    for (int i = 0; i < PC_BW_COST_COUNT; i++)
        total += place->parts[i];
    place->cost = total;
}

// Begins with a place: what its squares tell
static void WeighSquares(const Search *search, float x, float z, float angle, Place *place) {
    SDL_zerop(place);
    place->spot = (Spot){ x, z, PcBwGrid_Height(&search->snapshot->grid, x, z, search->snapshot->encounter.player[1]),
                          cosf(angle), sinf(angle) };
    place->angle = angle;
    WeighWay(search, place);
    WeighSlots(search, place);
    WeighRoom(search, place);
    AddUp(place);
}

// The next step after the squares. Returns false once there is none
static bool WeighOn(Search *search, Place *place) {
    const u32 step = place->steps, eyes = search->layout->eyeCount;
    if (step > eyes + search->layout->driftCount)
        return false;
    place->steps++;
    if (!step) {
        if (PlaceEyes(search, place))
            place->faults |= 1u << PC_BW_FAULT_EYE_BURIED;
        WeighThings(search, place);
    } else if (step <= eyes) {
        WeighEye(search, place, step - 1);
    } else {
        WeighDrift(search, place, step - 1);
    }
    AddUp(place);
    return true;
}

static void Give(const Place *place, PcBwPlacement *out) {
    out->x = place->spot.x;
    out->z = place->spot.z;
    out->angle = place->angle;
    out->ground = place->spot.ground;
    out->foeLift = place->foeLift;
    out->cost = place->cost;
    SDL_memcpy(out->parts, place->parts, sizeof(out->parts));
    out->hard = place->faults;
    out->faults = place->faults;
}

// Without an index only what the squares tell: the two sides' ground
void PcBwPlace_EvaluateWith(const PcBwSnapshot *snapshot, const PcBwLayout *layout, PcBwPlacement *place, PcBwIndex *index) {
    Search search;
    Place weighed;
    StartSearch(&search, snapshot, layout, index);
    WeighSquares(&search, place->x, place->z, place->angle, &weighed);
    if (index) {
        PcBwIndex_SkipBlank(index, false);
        while (WeighOn(&search, &weighed)) {
        }
    }
    Give(&weighed, place);
}

void PcBwPlace_Evaluate(const PcBwSnapshot *snapshot, const PcBwLayout *layout, PcBwPlacement *place) {
    place->hard = true;
    place->cost = 1e30f;
    PcBwIndex *index = PcBwIndex_Create(snapshot);
    if (!index)
        return;
    PcBwPlace_EvaluateWith(snapshot, layout, place, index);
    PcBwIndex_Destroy(index);
}

enum { KEPT = SDL_arraysize(((PcBwPlacement *)0)->tried) };

// Lists every open square of the rings with every facing, in the order they are tried in, with what the squares tell.
// Returns how many; enough is set where as many as are kept have no hard fault
static u32 ListPlaces(Search *search, const PcBwOverride *fixed, int from, int to, Place *places, bool *enough) {
    const PcBwEncounter *encounter = &search->snapshot->encounter;
    const bool turned = fixed && fixed->found && fixed->hasAngle;
    // The middle of the player's square
    const float homeX = (floorf(encounter->player[0] / PC_BW_TILE) + 0.5f) * PC_BW_TILE;
    const float homeZ = (floorf(encounter->player[2] / PC_BW_TILE) + 0.5f) * PC_BW_TILE;
    u32 count = 0, sound = 0;
    for (int ring = from; ring <= to; ring++)
        for (int row = -ring; row <= ring; row++)
            for (int column = -ring; column <= ring; column++) {
                if (SDL_max(abs(row), abs(column)) != ring)
                    continue;
                const float x = homeX + column * PC_BW_TILE, z = homeZ + row * PC_BW_TILE;
                if (!Open(PcBwGrid_Tile(&search->snapshot->grid, x, z), search))
                    continue;
                for (int facing = 0; facing < (turned ? 1 : FACINGS); facing++) {
                    // Nearest the player's own facing first, so that equal costs keep it
                    const int turn = (facing + 1) / 2 * ((facing & 1) ? 1 : -1);
                    const float offset = turned ? remainderf(fixed->angle - encounter->facing, 2 * pi)
                                                : turn * (2 * pi / FACINGS);
                    Place *place = &places[count++];
                    WeighSquares(search, x, z, encounter->facing + offset, place);
                    sound += sound < KEPT && !place->faults && !PlaceEyes(search, place);
                }
            }
    *enough = sound == KEPT;
    return count;
}

// A place in the heap: the least it can cost, and its number
typedef struct {
    float least;
    u32 at;
} Rank;

static bool Before(Rank a, Rank b) {
    return a.least < b.least || (a.least == b.least && a.at < b.at);
}

// Moves a rank down the heap to where it belongs: the first of all is at 0
static void Settle(Rank *heap, u32 count, u32 at) {
    const Rank moved = heap[at];
    for (u32 child; (child = at * 2 + 1) < count; at = child) {
        child += child + 1 < count && Before(heap[child + 1], heap[child]);
        if (!Before(heap[child], moved))
            break;
        heap[at] = heap[child];
    }
    heap[at] = moved;
}

static void Keep(PcBwPlacement *out, u32 at, const Place *place) {
    out->tried[at] = (PcBwCandidate){ place->spot.x, place->spot.z, place->angle, place->cost };
    out->triedCount = SDL_min(out->triedCount + 1, KEPT);
    if (!at)
        Give(place, out);
}

// The cheapest places, where enough have no hard fault: those with one are left out. A place's cost only grows as more
// of it is weighed, so the one that may still be the cheapest is weighed on, by one step, until it is known whole: then
// it is the next best. Of the others no more is found out than that they cost more. Of two that cost the same the first
// listed is taken
static void TakeCheapest(Search *search, Place *places, u32 count, Rank *heap, PcBwPlacement *out) {
    u32 left = 0;
    for (u32 i = 0; i < count; i++)
        if (!places[i].faults)
            heap[left++] = (Rank){ places[i].cost, i };
    for (u32 i = left / 2; i-- > 0;)
        Settle(heap, left, i);
    while (left && out->triedCount < KEPT) {
        Place *place = &places[heap[0].at];
        const bool on = WeighOn(search, place);
        if (!on)
            Keep(out, out->triedCount, place);
        if (!on || place->faults)
            heap[0] = heap[--left];
        else
            // What is to come is added up in another order than the cost will be, which can differ in the last bits
            heap[0].least = place->cost + fmaxf(place->ahead - 0.01f, 0);
        Settle(heap, left, 0);
    }
}

// The cheapest places in the order they are listed. Which of those with a hard fault are kept, and how many are counted
// for each, hangs on what was tried before
static void TakeInTurn(Search *search, Place *places, u32 count, PcBwPlacement *out) {
    for (u32 i = 0; i < count; i++) {
        Place *place = &places[i];
        // No more is asked of a place no battle can stand in, once enough others are known
        while (!(place->steps == 0 && place->faults && out->triedCount == KEPT) && WeighOn(search, place)) {
        }
        // A place with a hard fault is taken only while there is no other, whatever the other costs
        if (place->faults)
            place->cost += 1e6f;
        for (u32 fault = 0; fault < PC_BW_FAULT_COUNT; fault++)
            out->refused[fault] += (place->faults >> fault) & 1;
        u32 at = out->triedCount;
        while (at > 0 && out->tried[at - 1].cost > place->cost)
            at--;
        if (at == KEPT)
            continue;
        const u32 after = SDL_min(out->triedCount, KEPT - 1) - at;
        SDL_memmove(&out->tried[at + 1], &out->tried[at], after * sizeof(out->tried[0]));
        Keep(out, at, place);
    }
}

void PcBwPlace_Solve(const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwOverride *fixed,
                     PcBwPlacement *out) {
    PcBwPlace_SolveWithin(snapshot, layout, fixed, 0, PC_BW_NEAR_TILES, out);
}

void PcBwPlace_SolveWithin(const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwOverride *fixed, int from,
                           int to, PcBwPlacement *out) {
    Uint64 start = SDL_GetPerformanceCounter();
    PcBwIndex *index = PcBwIndex_Create(snapshot);
    const u32 across = (u32)(2 * to + 1), most = across * across * FACINGS;
    Place *places = SDL_malloc(most * sizeof(*places));
    Rank *heap = SDL_malloc(most * sizeof(*heap));
    SDL_zerop(out);
    out->cost = 1e30f;
    out->unfit = true;
    if (index && places && heap) {
        Search search;
        StartSearch(&search, snapshot, layout, index);
        out->overridden = fixed && fixed->found && (fixed->hasSpot || fixed->hasAngle);
        if (fixed && fixed->found && fixed->hasSpot) {
            const float angle = fixed->hasAngle ? fixed->angle : snapshot->encounter.facing;
            WeighSquares(&search, fixed->x, fixed->z, angle, places);
            while (WeighOn(&search, places)) {
            }
            Give(places, out);
            out->unfit = false;
            out->searched = 1;
        } else {
            bool enough;
            out->searched = ListPlaces(&search, fixed, from, to, places, &enough);
            if (enough)
                TakeCheapest(&search, places, out->searched, heap, out);
            else
                TakeInTurn(&search, places, out->searched, out);
            out->unfit = out->hard || out->cost >= 1e29f;
        }
    }
    SDL_free(heap);
    SDL_free(places);
    PcBwIndex_Destroy(index);
    out->solveMs = (double)(SDL_GetPerformanceCounter() - start) * 1000.0 / (double)SDL_GetPerformanceFrequency();
}
