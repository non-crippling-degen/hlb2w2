// Where a battle stands on the map it began on. The search follows Project Eidos's (docs/battle-backdrop.md there):
// every open square near the encounter, with every facing, costs what it would show wrong, and the cheapest is taken.
// Nothing here reads the game: it works from a snapshot, so it can run beside the game's thread.
#include "world.h"
#include <SDL3/SDL.h>
#include <math.h>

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

void PcBwPlace_ToMap(const PcBwLayout *layout, const PcBwPlacement *place, const float battle[3], float map[3]) {
    float c = cosf(place->angle), s = sinf(place->angle);
    float dx = (battle[0] - layout->slots[0][0]) / layout->scale, dz = (battle[2] - layout->slots[0][2]) / layout->scale;
    map[0] = place->x + c * dx + s * dz;
    map[2] = place->z - s * dx + c * dz;
    map[1] = place->ground + (battle[1] - layout->slots[0][1]) / layout->scale;
}

// Placement and prop removal must inspect the same lines in map space.
void PcBwPlace_View(const PcBwLayout *layout, const PcBwPlacement *place, u32 eye, PcBwView *view) {
    float eyeBattle[3] = { layout->eyes[eye][0][0], layout->eyes[eye][0][1], layout->eyes[eye][0][2] };
    float lookBattle[3] = { layout->eyes[eye][1][0], layout->eyes[eye][1][1], layout->eyes[eye][1][2] };
    // A view of the foe's side stands on the foe's ground
    if (lookBattle[2] < -4) {
        eyeBattle[1] += place->foeLift;
        lookBattle[1] += place->foeLift;
    }
    PcBwPlace_ToMap(layout, place, eyeBattle, view->from);
    PcBwPlace_ToMap(layout, place, lookBattle, view->target);
    const float *eyeAt = eyeBattle, *lookAt = lookBattle;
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
        PcBwPlace_ToMap(layout, place, battle, view->nearPoint[ray]);
    }
    for (int corner = 0; corner < PC_BW_CORNERS; corner++) {
        float battle[3];
        for (int i = 0; i < 3; i++)
            battle[i] = eyeAt[i] + 0.6f * (forward[i] + (corner ? 0.42f : -0.42f) * reach * side[i] - (i == 1 ? 0.24f * reach : 0));
        PcBwPlace_ToMap(layout, place, battle, view->corners[corner]);
    }
}

void PcBwPlace_BodyPoint(const PcBwLayout *layout, const PcBwPlacement *place, u32 slot, u32 point, float to[3]) {
    static const float heights[PC_BW_BODY_POINTS] = { 0.15f, 0.5f, 0.95f, 0.5f, 0.5f };
    float lift = slot < layout->ownCount ? 0 : place->foeLift;
    float battle[3] = { layout->slots[slot][0] + (point == 3 ? -1 : point == 4 ? 1 : 0) * layout->bodyHalfWidth,
                        layout->slots[slot][1] + lift + heights[point] * layout->bodyHeight, layout->slots[slot][2] };
    PcBwPlace_ToMap(layout, place, battle, to);
}

void PcBwPlace_ToBattle(const PcBwLayout *layout, const PcBwPlacement *place, const float map[3], float battle[3]) {
    float c = cosf(place->angle), s = sinf(place->angle);
    float ux = map[0] - place->x, uz = map[2] - place->z;
    battle[0] = layout->scale * (c * ux - s * uz) + layout->slots[0][0];
    battle[2] = layout->scale * (s * ux + c * uz) + layout->slots[0][2];
    battle[1] = layout->scale * (map[1] - place->ground) + layout->slots[0][1];
}

// A triangle's first vertex, and the box round it: most triangles over a cell are nowhere near a line through it
typedef struct {
    u32 first;
    float min[3], max[3];
} Entry;
// The snapshot's triangles by the squares they lie over, for lines of sight
struct PcBwIndex {
    const PcBwSnapshot *snapshot;
    float originX, originZ;
    int width, depth;
    // cells[i] .. cells[i + 1] of entries are the triangles over cell i
    u32 *cells;
    Entry *entries;
    // The object of each triangle, and the query that last looked at it
    u32 *owner, *seen, query;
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

static void TriangleCells(const PcBwIndex *index, const PcGxVertex *v, int range[4]) {
    float minX = fminf(v[0].clip[0], fminf(v[1].clip[0], v[2].clip[0]));
    float maxX = fmaxf(v[0].clip[0], fmaxf(v[1].clip[0], v[2].clip[0]));
    float minZ = fminf(v[0].clip[2], fminf(v[1].clip[2], v[2].clip[2]));
    float maxZ = fmaxf(v[0].clip[2], fmaxf(v[1].clip[2], v[2].clip[2]));
    range[0] = SDL_clamp((int)floorf((minX - index->originX) / CELL), 0, index->width - 1);
    range[1] = SDL_clamp((int)floorf((maxX - index->originX) / CELL), 0, index->width - 1);
    range[2] = SDL_clamp((int)floorf((minZ - index->originZ) / CELL), 0, index->depth - 1);
    range[3] = SDL_clamp((int)floorf((maxZ - index->originZ) / CELL), 0, index->depth - 1);
}

PcBwIndex *PcBwIndex_Create(const PcBwSnapshot *snapshot) {
    PcBwIndex *index = SDL_calloc(1, sizeof(*index));
    if (!index)
        return NULL;
    index->snapshot = snapshot;
    float min[2] = { 1e30f, 1e30f }, max[2] = { -1e30f, -1e30f };
    for (u32 i = 0; i < snapshot->vertexCount; i++) {
        min[0] = fminf(min[0], snapshot->vertices[i].clip[0]);
        max[0] = fmaxf(max[0], snapshot->vertices[i].clip[0]);
        min[1] = fminf(min[1], snapshot->vertices[i].clip[2]);
        max[1] = fmaxf(max[1], snapshot->vertices[i].clip[2]);
    }
    if (!snapshot->vertexCount)
        min[0] = min[1] = max[0] = max[1] = 0;
    index->originX = min[0];
    index->originZ = min[1];
    index->width = SDL_clamp((int)((max[0] - min[0]) / CELL) + 1, 1, 512);
    index->depth = SDL_clamp((int)((max[1] - min[1]) / CELL) + 1, 1, 512);
    u32 cellCount = (u32)(index->width * index->depth), triangles = snapshot->vertexCount / 3;
    index->cells = SDL_calloc(cellCount + 1, sizeof(u32));
    index->owner = SDL_calloc(triangles + 1, sizeof(u32));
    index->seen = SDL_calloc(triangles + 1, sizeof(u32));
    if (!index->cells || !index->owner || !index->seen) {
        PcBwIndex_Destroy(index);
        return NULL;
    }
    for (u32 object = 0; object < snapshot->objectCount; object++) {
        const PcBwObject *o = &snapshot->objects[object];
        for (u32 i = o->firstVertex; i + 2 < o->firstVertex + o->vertexCount; i += 3)
            index->owner[i / 3] = object;
    }
    // Count, then fill
    for (int pass = 0; pass < 2; pass++) {
        for (u32 i = 0; i + 2 < snapshot->vertexCount; i += 3) {
            int range[4];
            const PcGxVertex *v = &snapshot->vertices[i];
            TriangleCells(index, v, range);
            Entry entry = { .first = i };
            for (int axis = 0; axis < 3; axis++) {
                entry.min[axis] = fminf(v[0].clip[axis], fminf(v[1].clip[axis], v[2].clip[axis])) - 0.1f;
                entry.max[axis] = fmaxf(v[0].clip[axis], fmaxf(v[1].clip[axis], v[2].clip[axis])) + 0.1f;
            }
            for (int row = range[2]; row <= range[3]; row++)
                for (int column = range[0]; column <= range[1]; column++) {
                    u32 cell = (u32)(row * index->width + column);
                    if (pass)
                        index->entries[index->cells[cell]++] = entry;
                    else
                        index->cells[cell + 1]++;
                }
        }
        if (!pass) {
            for (u32 cell = 0; cell < cellCount; cell++)
                index->cells[cell + 1] += index->cells[cell];
            index->entries = SDL_malloc((index->cells[cellCount] + 1) * sizeof(Entry));
            if (!index->entries) {
                PcBwIndex_Destroy(index);
                return NULL;
            }
        } else {
            // Filling moved each start to its end: move them back
            for (u32 cell = cellCount; cell > 0; cell--)
                index->cells[cell] = index->cells[cell - 1];
            index->cells[0] = 0;
        }
    }
    return index;
}

void PcBwIndex_Destroy(PcBwIndex *index) {
    if (!index)
        return;
    SDL_free(index->cells);
    SDL_free(index->entries);
    SDL_free(index->owner);
    SDL_free(index->seen);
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

// Whether a line comes into the box round an object: most of what stands near a line does not cross it
static bool Meets(const PcBwObject *object, const float a[3], const float b[3]) {
    float from = 0, to = 1;
    for (int i = 0; i < 3; i++) {
        const float low = object->min[i] - 0.1f - a[i], high = object->max[i] + 0.1f - a[i], d = b[i] - a[i];
        if (fabsf(d) < 1e-6f) {
            if (low > 0 || high < 0)
                return false;
            continue;
        }
        from = fmaxf(from, fminf(low / d, high / d));
        to = fminf(to, fmaxf(low / d, high / d));
    }
    return from <= to;
}

// A picture with holes (a fence, leaves) or one that lets light through does not hide what is behind it as a wall
// does, but from a low camera it still stands in front: it counts.
bool PcBwIndex_Crossed(PcBwIndex *index, const float a[3], const float b[3], u32 *object) {
    const PcBwSnapshot *snapshot = index->snapshot;
    // An object's triangles lie together, so the last answer mostly holds
    u32 known = UINT32_MAX;
    bool passes = false;
    index->query++;
    const float low[3] = { fminf(a[0], b[0]), fminf(a[1], b[1]), fminf(a[2], b[2]) };
    const float high[3] = { fmaxf(a[0], b[0]), fmaxf(a[1], b[1]), fmaxf(a[2], b[2]) };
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
                if (step && SDL_abs(cx - lastColumn) <= 1 && SDL_abs(cz - lastRow) <= 1)
                    continue;
                u32 cell = (u32)(cz * index->width + cx);
                for (u32 entry = index->cells[cell]; entry < index->cells[cell + 1]; entry++) {
                    const Entry *box = &index->entries[entry];
                    u32 first = box->first;
                    if ((box->max[1] < low[1]) | (box->min[1] > high[1]) | (box->max[0] < low[0]) | (box->min[0] > high[0]) |
                        (box->max[2] < low[2]) | (box->min[2] > high[2]))
                        continue;
                    if (index->seen[first / 3] == index->query)
                        continue;
                    index->seen[first / 3] = index->query;
                    u32 owner = index->owner[first / 3];
                    if (owner != known) {
                        const PcBwObject *of = &snapshot->objects[owner];
                        known = owner;
                        passes = (of->flags & PC_BW_OBJECT_HIDDEN) ||
                                 (of->kind == PC_BW_TERRAIN ? index->skipTerrain : index->onlyTerrain || !Meets(of, a, b));
                    }
                    if (passes)
                        continue;
                    if ((index->skipBlank || index->skipBlack) && Blank(&snapshot->vertices[first], index->skipBlack))
                        continue;
                    if (CrossesTriangle(a, b, &snapshot->vertices[first])) {
                        if (object)
                            *object = owner;
                        return true;
                    }
                }
            }
        lastColumn = column;
        lastRow = row;
    }
    return false;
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
    PcBwIndex *index;
    u8 encounterTile;
} Search;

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

static void Fault(PcBwPlacement *place, u32 fault) {
    place->hard = true;
    place->faults |= 1u << fault;
}

// The cost of a place. limit lets a place that is already worse than the best stop before its lines of sight.
static float Cost(const Search *search, PcBwPlacement *place, float limit) {
    const PcBwSnapshot *snapshot = search->snapshot;
    const PcBwLayout *layout = search->layout;
    const PcBwGrid *grid = &snapshot->grid;
    float *parts = place->parts, total;
    SDL_memset(parts, 0, sizeof(place->parts));
    place->hard = false;
    place->faults = 0;
    place->ground = PcBwGrid_Height(grid, place->x, place->z, snapshot->encounter.player[1]);
    place->foeLift = 0;
    // On a walkway over the grass the battle began in, or under it
    if (fabsf(place->ground - snapshot->encounter.player[1]) > stepLimit)
        parts[PC_BW_COST_LEVEL] = costOtherFloor;

    float dx = (place->x - snapshot->encounter.player[0]) / PC_BW_TILE;
    float dz = (place->z - snapshot->encounter.player[2]) / PC_BW_TILE;
    parts[PC_BW_COST_DISTANCE] = costDistance * sqrtf(dx * dx + dz * dz);
    float turn = fabsf(remainderf(place->angle - snapshot->encounter.facing, 2 * pi));
    parts[PC_BW_COST_TURN] = costTurn * turn / (pi / 4);
    // A trainer stands where the player looks: the battle turns a little, and about only where no other place will do
    if (snapshot->encounter.trainer && turn > pi / 4 + 0.01f)
        parts[PC_BW_COST_TURN] += costAbout;

    // Each Pokémon's own square and ground
    float slotMap[PC_BW_MAX_SLOTS][3], foeGround = 0;
    u32 foes = 0;
    for (u32 slot = 0; slot < layout->slotCount; slot++) {
        PcBwPlace_ToMap(layout, place, layout->slots[slot], slotMap[slot]);
        u8 tile = PcBwGrid_Tile(grid, slotMap[slot][0], slotMap[slot][2]);
        bool first = slot == 0 || slot == layout->ownCount;
        parts[PC_BW_COST_TILE] += TileCost(search, tile) * (first ? 1 : costLaterSlot);
        // No Pokémon stands in a wall, off the map or on the wrong kind of ground, whichever of its side it is
        if (!Open(tile, search))
            Fault(place, (tile & PC_BW_TILE_KIND) == PC_BW_WALL      ? PC_BW_FAULT_SLOT_WALL
                         : (tile & PC_BW_TILE_KIND) == PC_BW_OUTSIDE ? PC_BW_FAULT_SLOT_OFF_MAP
                                                                     : PC_BW_FAULT_SLOT_GROUND);
        float ground = PcBwGrid_Height(grid, slotMap[slot][0], slotMap[slot][2], place->ground);
        if (slot >= layout->ownCount) {
            foeGround += ground;
            foes++;
        } else if (fabsf(ground - place->ground) > 1) {
            parts[PC_BW_COST_LEVEL] += costLevelUnit * fabsf(ground - place->ground) * layout->scale;
            if (fabsf(ground - place->ground) > stepLimit)
                Fault(place, PC_BW_FAULT_SLOT_LEVEL);
        }
    }
    if (foes) {
        foeGround /= foes;
        float apart = fabsf(foeGround - place->ground);
        parts[PC_BW_COST_LEVEL] += apart > stepLimit ? costOtherLevel : costLevelUnit * apart * layout->scale;
        if (apart > stepLimit)
            Fault(place, PC_BW_FAULT_SLOT_LEVEL);
        place->foeLift = (foeGround - place->ground) * layout->scale;
        // The foes share one ground: one of them on another counts as the player's do
        for (u32 slot = layout->ownCount; slot < layout->slotCount; slot++) {
            float ground = PcBwGrid_Height(grid, slotMap[slot][0], slotMap[slot][2], foeGround);
            if (fabsf(ground - foeGround) > 1)
                parts[PC_BW_COST_LEVEL] += costLevelUnit * fabsf(ground - foeGround) * layout->scale;
            if (fabsf(ground - foeGround) > stepLimit)
                Fault(place, PC_BW_FAULT_SLOT_LEVEL);
        }
    }

    // The squares between the two sides, and the open ground ahead of the player's side and behind it
    const float *own = slotMap[0], *foe = slotMap[layout->ownCount < layout->slotCount ? layout->ownCount : 0];
    float span = sqrtf((foe[0] - own[0]) * (foe[0] - own[0]) + (foe[2] - own[2]) * (foe[2] - own[2]));
    int between = (int)(span / PC_BW_TILE);
    for (int i = 1; i < between; i++) {
        float along = (float)i / between;
        u8 tile = PcBwGrid_Tile(grid, own[0] + (foe[0] - own[0]) * along, own[2] + (foe[2] - own[2]) * along);
        if ((tile & PC_BW_TILE_KIND) == PC_BW_WALL || (tile & PC_BW_TILE_KIND) == PC_BW_OUTSIDE)
            parts[PC_BW_COST_BETWEEN] += costBetweenWall;
    }
    float ahead[2] = { -sinf(place->angle), -cosf(place->angle) };
    int openAhead = 0, openBehind = 0;
    for (int i = 1; i <= 6 && Open(PcBwGrid_Tile(grid, own[0] + ahead[0] * i * PC_BW_TILE, own[2] + ahead[1] * i * PC_BW_TILE), search); i++)
        openAhead++;
    for (int i = 1; i <= 4 && Open(PcBwGrid_Tile(grid, own[0] - ahead[0] * i * PC_BW_TILE, own[2] - ahead[1] * i * PC_BW_TILE), search); i++)
        openBehind++;
    parts[PC_BW_COST_ROOM] = costAhead * (6 - openAhead) + costBehind * (4 - openBehind);

    total = 0;
    for (int i = 0; i < PC_BW_COST_COUNT; i++)
        total += parts[i];
    // Nor is more asked of a place no battle can stand in, once enough others are known
    if (total >= limit || (place->hard && limit < 1e29f))
        return place->cost = total;

    // Buildings and props that stand in a Pokémon's own space or on the line between the sides
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        if (object->kind == PC_BW_TERRAIN || (object->flags & PC_BW_OBJECT_HIDDEN))
            continue;
        float reach = layout->bodyHalfWidth / layout->scale;
        for (u32 slot = 0; slot < layout->slotCount; slot++) {
            const float *at = slotMap[slot];
            float ground = slot < layout->ownCount ? place->ground : foeGround;
            if (at[0] + reach > object->min[0] && at[0] - reach < object->max[0] && at[2] + reach > object->min[2] &&
                at[2] - reach < object->max[2] && object->max[1] > ground + 4 &&
                object->min[1] < ground + layout->bodyHeight / layout->scale)
                parts[PC_BW_COST_BETWEEN] += costBetweenObject * 2;
        }
        for (int step = 1; step < 8; step++) {
            float along = step / 8.0f, x = own[0] + (foe[0] - own[0]) * along, z = own[2] + (foe[2] - own[2]) * along;
            if (x > object->min[0] && x < object->max[0] && z > object->min[2] && z < object->max[2] &&
                object->max[1] > place->ground + 6) {
                parts[PC_BW_COST_BETWEEN] += costBetweenObject;
                break;
            }
        }
    }

    // The cameras: under the ground or in something, and their lines to each Pokémon's feet, middle, head and sides
    const float margin = PcBwLayout_Margin(layout, 6);
    for (u32 eye = 0; eye < layout->eyeCount; eye++) {
        float counts = layout->eyeWeights[eye];
        PcBwView view;
        PcBwPlace_View(layout, place, eye, &view);
        const float *from = view.from, *target = view.target;
        u8 tile = PcBwGrid_Tile(grid, from[0], from[2]);
        float under = PcBwGrid_Height(grid, from[0], from[2], place->ground);
        if ((tile & PC_BW_TILE_KIND) != PC_BW_OUTSIDE && from[1] < under + 1 / layout->scale) {
            // Under the ground at any point of the camera's way, the picture is the ground's underside
            parts[PC_BW_COST_LENS] += costBuried * counts;
            Fault(place, PC_BW_FAULT_EYE_BURIED);
        }
        for (u32 i = 0; i < snapshot->objectCount; i++) {
            const PcBwObject *object = &snapshot->objects[i];
            if (object->kind == PC_BW_TERRAIN || (object->flags & PC_BW_OBJECT_HIDDEN))
                continue;
            if (from[0] > object->min[0] - margin && from[0] < object->max[0] + margin &&
                from[1] > object->min[1] - margin && from[1] < object->max[1] + margin &&
                from[2] > object->min[2] - margin && from[2] < object->max[2] + margin)
                parts[PC_BW_COST_LENS] += costLens * counts;
        }
        // What is right in front of the lens fills the screen: lines through the middle of the picture and toward
        // its sides, a third of the way to what the camera looks at
        u32 hit;
        for (int ray = 0; ray < PC_BW_LENS_RAYS; ray++) {
            if (PcBwIndex_Crossed(search->index, from, view.nearPoint[ray], &hit))
                parts[PC_BW_COST_LENS] += costLens * counts * (ray ? 0.5f : 1);
        }
        // A rail or a trunk that stands close by at the picture's side covers less, and stays
        for (int corner = 0; corner < PC_BW_CORNERS; corner++)
            if (PcBwIndex_Crossed(search->index, from, view.corners[corner], &hit))
                parts[PC_BW_COST_LENS] += costCorner * counts;
        // A view on the camera's way sees what it looks at, or the place is poorer for it
        if (eye >= 2 && PcBwIndex_Crossed(search->index, from, target, &hit))
            parts[PC_BW_COST_SIGHT] += costSightCommand * counts *
                                       (snapshot->objects[hit].kind == PC_BW_TERRAIN ? costSightTerrain : costSightObject);
        for (u32 slot = 0; eye < 2 && slot < layout->slotCount; slot++) {
            for (u32 point = 0; point < PC_BW_BODY_POINTS; point++) {
                float to[3];
                PcBwPlace_BodyPoint(layout, place, slot, point, to);
                if (!PcBwIndex_Crossed(search->index, from, to, &hit))
                    continue;
                float weight = point >= 3 ? costSightSide : eye ? costSightOpening : costSightCommand;
                // The ground cannot be taken away as an object can
                weight *= snapshot->objects[hit].kind == PC_BW_TERRAIN ? costSightTerrain : costSightObject;
                if (slot != 0 && slot != layout->ownCount)
                    weight *= costLaterSlot;
                parts[PC_BW_COST_SIGHT] += weight;
            }
        }
        total = 0;
        for (int i = 0; i < PC_BW_COST_COUNT; i++)
            total += parts[i];
        if (total >= limit)
            return place->cost = total;
    }
    for (u32 drift = 0; drift < layout->driftCount; drift++) {
        PcBwView view;
        u32 hit;
        PcBwPlace_View(layout, place, layout->eyeCount + drift, &view);
        for (int ray = 0; ray < PC_BW_LENS_RAYS; ray++)
            if (PcBwIndex_Crossed(search->index, view.from, view.nearPoint[ray], &hit))
                parts[PC_BW_COST_LENS] += costDrift * (snapshot->objects[hit].kind == PC_BW_TERRAIN ? 1 : costSightObject);
        for (u32 side = 0; side < 2; side++)
            for (u32 point = 0; point < 3; point++) {
                float to[3];
                PcBwPlace_BodyPoint(layout, place, side ? layout->ownCount : 0, point, to);
                if (PcBwIndex_Crossed(search->index, view.from, to, &hit))
                    parts[PC_BW_COST_SIGHT] += costDrift * (snapshot->objects[hit].kind == PC_BW_TERRAIN ? 1 : costSightObject);
            }
    }
    total = 0;
    for (int i = 0; i < PC_BW_COST_COUNT; i++)
        total += parts[i];
    return place->cost = total;
}

// Without an index only what the squares tell: the two sides' ground
void PcBwPlace_EvaluateWith(const PcBwSnapshot *snapshot, const PcBwLayout *layout, PcBwPlacement *place, PcBwIndex *index) {
    Search search = { snapshot, layout, index,
                      PcBwGrid_Tile(&snapshot->grid, snapshot->encounter.player[0], snapshot->encounter.player[2]) };
    if (index)
        PcBwIndex_SkipBlank(index, false);
    Cost(&search, place, index ? 1e30f : 0);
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

static void Remember(PcBwPlacement *best, const PcBwPlacement *tried) {
    // Keep the cheapest, in order
    u32 capacity = SDL_arraysize(best->tried), at = best->triedCount;
    while (at > 0 && best->tried[at - 1].cost > tried->cost)
        at--;
    if (at >= capacity)
        return;
    u32 last = SDL_min(best->triedCount, capacity - 1);
    for (u32 i = last; i > at; i--)
        best->tried[i] = best->tried[i - 1];
    best->tried[at] = (PcBwCandidate){ tried->x, tried->z, tried->angle, tried->cost };
    best->triedCount = SDL_min(best->triedCount + 1, capacity);
}

void PcBwPlace_Solve(const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwOverride *fixed,
                     PcBwPlacement *out) {
    PcBwPlace_SolveWithin(snapshot, layout, fixed, 0, PC_BW_NEAR_TILES, out);
}

void PcBwPlace_SolveWithin(const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwOverride *fixed, int from,
                           int to, PcBwPlacement *out) {
    Uint64 start = SDL_GetPerformanceCounter();
    Search search = { snapshot, layout, PcBwIndex_Create(snapshot),
                      PcBwGrid_Tile(&snapshot->grid, snapshot->encounter.player[0], snapshot->encounter.player[2]) };
    SDL_zerop(out);
    out->cost = 1e30f;
    out->unfit = true;
    if (!search.index)
        return;
    const PcBwEncounter *encounter = &snapshot->encounter;
    // The middle of the player's square
    float homeX = (floorf(encounter->player[0] / PC_BW_TILE) + 0.5f) * PC_BW_TILE;
    float homeZ = (floorf(encounter->player[2] / PC_BW_TILE) + 0.5f) * PC_BW_TILE;
    if (fixed && fixed->found && fixed->hasSpot) {
        PcBwPlacement place = { .x = fixed->x, .z = fixed->z,
                                .angle = fixed->hasAngle ? fixed->angle : encounter->facing };
        Cost(&search, &place, 1e30f);
        *out = place;
        out->overridden = true;
        out->unfit = false;
        out->searched = 1;
    } else {
        PcBwPlacement best = { .cost = 1e30f };
        u32 refused[PC_BW_FAULT_COUNT] = { 0 };
        for (int ring = from; ring <= to; ring++) {
            for (int row = -ring; row <= ring; row++) {
                for (int column = -ring; column <= ring; column++) {
                    if (SDL_max(SDL_abs(row), SDL_abs(column)) != ring)
                        continue;
                    float x = homeX + column * PC_BW_TILE, z = homeZ + row * PC_BW_TILE;
                    if (!Open(PcBwGrid_Tile(&snapshot->grid, x, z), &search))
                        continue;
                    for (int facing = 0; facing < FACINGS; facing++) {
                        // Nearest the player's own facing first, so that equal costs keep it
                        int turn = (facing + 1) / 2 * ((facing & 1) ? 1 : -1);
                        float offset = turn * (2 * pi / FACINGS);
                        if (fixed && fixed->found && fixed->hasAngle)
                            offset = remainderf(fixed->angle - encounter->facing, 2 * pi);
                        PcBwPlacement place = { .x = x, .z = z, .angle = encounter->facing + offset };
                        out->searched++;
                        // Every place that is kept has its whole cost, for the next best to be known should the best
                        // not be one that can be shown
                        Cost(&search, &place, out->triedCount < SDL_arraysize(out->tried) ? 1e30f : out->tried[out->triedCount - 1].cost);
                        // A place with a hard fault is taken only while there is no other, whatever the other costs
                        if (place.hard)
                            place.cost += 1e6f;
                        Remember(out, &place);
                        for (u32 fault = 0; fault < PC_BW_FAULT_COUNT; fault++)
                            refused[fault] += (place.faults >> fault) & 1;
                        if (place.cost < best.cost)
                            best = place;
                        if (fixed && fixed->found && fixed->hasAngle)
                            break;
                    }
                }
            }
        }
        best.searched = out->searched;
        best.triedCount = out->triedCount;
        SDL_memcpy(best.tried, out->tried, sizeof(best.tried));
        SDL_memcpy(best.refused, refused, sizeof(best.refused));
        *out = best;
        out->unfit = best.hard || best.cost >= 1e29f;
        out->overridden = fixed && fixed->found && fixed->hasAngle;
    }
    PcBwIndex_Destroy(search.index);
    out->solveMs = (double)(SDL_GetPerformanceCounter() - start) * 1000.0 / (double)SDL_GetPerformanceFrequency();
}
