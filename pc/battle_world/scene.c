// Runs a battle's map from the encounter to the battle's end: the capture on the game's thread, the placement and
// everything after it on a worker with the snapshot to itself, and each battle frame's view for the renderer.
#include "world.h"
#include "shapes.h"
#include "../settings.h"
#include "host_battle_backdrop.h"
#include "../ball_throw/ball_throw.h"
#include "battle/btlv_camera.h"
#include "battle/btlv_effect.h"
#include "battle/btlv_mcss.h"
#include "field/player_state.h"
#include "nnsys/g3d.h"
#include "system/game_data.h"
#include "system/game_system.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdlib.h>

static struct {
    PcBwSnapshot *snapshot;
    PcBwLayout layout;
    PcBwPlacement place;
    SDL_Thread *worker;
    bool ready, standing;
    // The log has said why this battle has the game's own background
    bool told;
    // The placed map
    // Kept from battle to battle (PcBattleWorld_End)
    PcGxVertex *vertices;
    u32 vertexCapacity;
    u32 vertexCount;
    PcBwDraw *draws;
    u32 drawCount, hidden;
    // The placed map's tufts, and its draws without those in a ball's way (clearing.c)
    PcBwTuft tufts[PC_BW_TUFTS];
    u32 tuftCount;
    PcBwClearing clearing;
    // What was wrong with the search's own choice, and how many places were judged before one could be shown
    PcBwVerdict verdict;
    u32 tries;
    // Why the scales before the one taken would not do, or none at all
    char scales[640];
    double placeMs;
    bool seaward[PC_BW_BEARINGS];
    float seaLevel;
    PcBwFrame frame;
    bool frameValid;
    u32 generation;
    u32 arenaStart, arenaEnd;
} scene;

// Places found before, by where the encounter was: the search gives the same answer for the same place, so a second
// battle on a square does not search again. Bounded; the oldest goes.
enum { CACHE = 32 };
static struct {
    PcBwEncounter encounter;
    PcBwPlacement place;
    u32 used;
} cache[CACHE];
static u32 cacheClock, cacheHits, cacheMisses;

static bool SameEncounter(const PcBwEncounter *a, const PcBwEncounter *b) {
    return a->zone == b->zone && floorf(a->player[0] / PC_BW_TILE) == floorf(b->player[0] / PC_BW_TILE) &&
           floorf(a->player[2] / PC_BW_TILE) == floorf(b->player[2] / PC_BW_TILE) && a->facing == b->facing &&
           a->rule == b->rule && a->trainer == b->trainer && a->environment == b->environment &&
           a->season == b->season;
}

// The battle view's measures for a rule; POKEBW2_BATTLE_WORLD_SCALE=K has it at that scale and no other
static void Layout(PcBwLayout *layout, u32 rule, bool trainer) {
    PcBwLayout_For(layout, rule, trainer);
    const char *scale = SDL_getenv("POKEBW2_BATTLE_WORLD_SCALE");
    if (scale && SDL_atof(scale) > 0.01)
        PcBwLayout_SetScale(layout, (float)SDL_atof(scale)), layout->scaleFixed = true;
}

static int Pipeline(const PcGxVertex *vertex) {
    unsigned format = (vertex->texture >> 26) & 7;
    bool blend = vertex->color[3] < 1 || format == 1 || format == 6;
    return blend ? ((vertex->polygon & 0x800) ? 2 : 1) : 0;
}

// The map moved under the battle. Where the foe's ground is higher or lower than the player's, the map leans between
// the two sides so that each stands on its own ground at the height the battle view puts it.
// The lean is a curve, laid as so many level steps: a triangle is cut where one meets the next, or a long edge would part
// from the short ones along it.
enum { LEANS = 8 };
static float Lean(float along) {
    const float step = SDL_clamp(along, 0.0f, 1.0f) * LEANS, under = SDL_min(floorf(step), LEANS - 1.0f);
    const float a = under / LEANS, b = (under + 1) / LEANS;
    return a * a * (3 - 2 * a) + (b * b * (3 - 2 * b) - a * a * (3 - 2 * a)) * (step - under);
}

// Room at the end of the placed map for so many vertices more
static bool Reserve(u32 more) {
    if (scene.vertexCount + more <= scene.vertexCapacity)
        return true;
    const u32 room = scene.vertexCapacity + scene.vertexCapacity / 2 + 9;
    PcGxVertex *grown = SDL_realloc(scene.vertices, room * sizeof(*grown));
    if (!grown)
        return false;
    scene.vertices = grown;
    scene.vertexCapacity = room;
    return true;
}

// How far along the lean a corner is
static float Along(const PcBwGroundSpan *span, const PcGxVertex *corner) {
    return (span->ownZ - corner->clip[2]) / (span->ownZ - span->foeZ);
}

// A placed triangle that lies over more than one step of the lean, cut where they meet
static bool Cut(const PcBwGroundSpan *span, const PcGxVertex t[3], int first, int last) {
    for (int step = first; step <= last; step++) {
        PcGxVertex nearer[4], part[5];
        const float to = span->ownZ - (span->ownZ - span->foeZ) * (step + 1) / LEANS;
        const float from = span->ownZ - (span->ownZ - span->foeZ) * step / LEANS;
        u32 corners = 3;
        if (step > first)
            corners = PcBwShape_Cut(t, 3, 2, from, span->ownZ < span->foeZ, nearer);
        else
            SDL_memcpy(nearer, t, 3 * sizeof(*t));
        if (step < last)
            corners = PcBwShape_Cut(nearer, corners, 2, to, span->ownZ > span->foeZ, part);
        else
            SDL_memcpy(part, nearer, corners * sizeof(*part));
        if (corners < 3)
            continue;
        if (!Reserve((corners - 2) * 3))
            return false;
        for (u32 corner = 0; corner < corners; corner++)
            part[corner].clip[1] -= scene.place.foeLift * Lean(Along(span, &part[corner]));
        for (u32 corner = 2; corner < corners; corner++) {
            scene.vertices[scene.vertexCount++] = part[0];
            scene.vertices[scene.vertexCount++] = part[corner - 1];
            scene.vertices[scene.vertexCount++] = part[corner];
        }
    }
    return true;
}

// Adds a triangle of the map where it stands in the battle. cosine and sine are those of the place's angle: with them
// this is PcBwPlace_ToBattle, which would work them out again for every corner
static bool PlaceTriangle(const PcBwGroundSpan *span, const PcGxVertex from[3], float cosine, float sine) {
    if (!Reserve(3))
        return false;
    const PcBwLayout *layout = &scene.layout;
    const PcBwPlacement *place = &scene.place;
    PcGxVertex *t = &scene.vertices[scene.vertexCount];
    SDL_memcpy(t, from, 3 * sizeof(*t));
    for (int corner = 0; corner < 3; corner++) {
        const float x = t[corner].clip[0] - place->x, z = t[corner].clip[2] - place->z;
        t[corner].clip[0] = layout->scale * (cosine * x - sine * z) + layout->slots[0][0];
        t[corner].clip[2] = layout->scale * (sine * x + cosine * z) + layout->slots[0][2];
        t[corner].clip[1] = layout->scale * (t[corner].clip[1] - place->ground) + layout->slots[0][1];
        t[corner].clip[3] = 1;
    }
    if (fabsf(place->foeLift) > 0.01f) {
        float far = -1e30f, near = 1e30f;
        for (int corner = 0; corner < 3; corner++) {
            far = SDL_max(far, Along(span, &t[corner]) * LEANS);
            near = SDL_min(near, Along(span, &t[corner]) * LEANS);
        }
        // Step -1 is the player's side, which does not lean, and step LEANS the foe's, which is all level again
        const int first = (int)SDL_clamp(floorf(near), -1.0f, (float)LEANS);
        const int last = (int)SDL_clamp(ceilf(far) - 1, (float)first, (float)LEANS);
        if (first != last) {
            const PcGxVertex whole[3] = { t[0], t[1], t[2] };
            return Cut(span, whole, first, last);
        }
    }
    for (int corner = 0; corner < 3 && place->foeLift != 0; corner++)
        t[corner].clip[1] -= place->foeLift * Lean(Along(span, &t[corner]));
    scene.vertexCount += 3;
    return true;
}

static bool PlaceMap(void) {
    const PcBwSnapshot *snapshot = scene.snapshot;
    u32 count = 0;
    for (u32 i = 0; i < snapshot->objectCount; i++)
        if (!(snapshot->objects[i].flags & PC_BW_OBJECT_HIDDEN))
            count += snapshot->objects[i].vertexCount;
    if (scene.vertexCapacity < count + 3) {
        SDL_free(scene.vertices);
        scene.vertexCapacity = count + count / 4 + 3;
        scene.vertices = SDL_malloc(scene.vertexCapacity * sizeof(*scene.vertices));
        if (!scene.vertices)
            scene.vertexCapacity = 0;
    }
    scene.draws = SDL_malloc((count / 3 + 1) * sizeof(*scene.draws));
    if (!scene.vertices || !scene.draws)
        return false;
    const PcBwGroundSpan span = PcBwLayout_GroundSpan(&scene.layout);
    const float cosine = cosf(scene.place.angle), sine = sinf(scene.place.angle);
    scene.vertexCount = scene.drawCount = scene.tuftCount = 0;
    // Solid triangles first, then the ones that blend, each in the order the field drew them
    for (int blended = 0; blended < 2; blended++) {
        for (u32 i = 0; i < snapshot->objectCount; i++) {
            const PcBwObject *object = &snapshot->objects[i];
            if (object->flags & PC_BW_OBJECT_HIDDEN)
                continue;
            for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3) {
                const int pipeline = Pipeline(&snapshot->vertices[v]);
                if ((pipeline != 0) != (blended != 0))
                    continue;
                const u32 start = scene.vertexCount;
                if (!PlaceTriangle(&span, &snapshot->vertices[v], cosine, sine))
                    return false;
                if (scene.vertexCount == start)
                    continue;
                PcBwClearing_Note(snapshot, &scene.layout, &scene.place, v, start, scene.vertexCount - start,
                                  scene.tufts, &scene.tuftCount);
                PcBwDraw *draw = scene.drawCount ? &scene.draws[scene.drawCount - 1] : NULL;
                if (draw && draw->pipeline == pipeline)
                    draw->count += scene.vertexCount - start;
                else
                    scene.draws[scene.drawCount++] = (PcBwDraw){ start, scene.vertexCount - start, (u8)pipeline };
            }
        }
    }
    return scene.vertexCount != 0;
}

// Surfaces of the field that lie in one place, a floor on the ground or a mark on a road, are not quite in one place
// once they are placed: a ten-thousandth of a unit is enough for the battle's low camera to see one through the other
// in patches. The later of two is meant to be seen, so it is lifted toward the eye by a step for each surface it lies
// on (gx_polygon.vert). The steps are counted here, on the worker: the drawing thread would stop for them.
enum { LIFT_MOST = 63 };
// How far apart two may be, in battle units
static const float together = 0.001f;
typedef struct {
    float low[3], high[3], normal[3];
    // The axis it faces along most; -1 for one too small to be a surface something lies on, such as a leaf
    int axis;
    // The last triangle that was held against it: two meet in every cell they both lie over
    u32 asked;
} Face;

static Face FaceOf(const PcGxVertex corners[3]) {
    Face face = { .asked = 0 };
    float one[3], two[3];
    for (int i = 0; i < 3; i++) {
        const float a = corners[0].clip[i], b = corners[1].clip[i], c = corners[2].clip[i];
        face.low[i] = SDL_min(SDL_min(a, b), c);
        face.high[i] = SDL_max(SDL_max(a, b), c);
        one[i] = b - a;
        two[i] = c - a;
    }
    for (int i = 0; i < 3; i++) {
        face.normal[i] = one[(i + 1) % 3] * two[(i + 2) % 3] - one[(i + 2) % 3] * two[(i + 1) % 3];
        if (fabsf(face.normal[i]) > fabsf(face.normal[face.axis]))
            face.axis = i;
    }
    const float *n = face.normal, length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (length < 0.02f)
        face.axis = -1;
    for (int i = 0; i < 3; i++)
        face.normal[i] /= SDL_max(length, 1e-12f);
    return face;
}

// Whether a line along one of a's sides has all of b, seen along the axis, on its other side. Triangles that only share
// a side are apart.
static bool Apart(const PcGxVertex a[3], const PcGxVertex b[3], int axis) {
    const int u = (axis + 1) % 3, v = (axis + 2) % 3;
    for (int side = 0; side < 3; side++) {
        const float *from = a[side].clip, *to = a[(side + 1) % 3].clip, *own = a[(side + 2) % 3].clip;
        const float x = from[v] - to[v], y = to[u] - from[u], length = sqrtf(x * x + y * y);
        const float inside = (own[u] - from[u]) * x + (own[v] - from[v]) * y;
        const float most = 0.01f * length, sign = inside < 0 ? -1 : 1;
        bool past = false;
        for (int i = 0; i < 3 && !past; i++)
            past = ((b[i].clip[u] - from[u]) * x + (b[i].clip[v] - from[v]) * y) * sign > most;
        if (!past)
            return true;
    }
    return false;
}

// Whether every corner of a triangle is in the plane of a face, a corner of which is given
static bool Within(const PcGxVertex corners[3], const Face *face, const float *origin) {
    for (int corner = 0; corner < 3; corner++) {
        float off = 0;
        for (int i = 0; i < 3; i++)
            off += (corners[corner].clip[i] - origin[i]) * face->normal[i];
        if (fabsf(off) > together)
            return false;
    }
    return true;
}

static bool InOnePlace(const PcGxVertex *a, const Face *one, const PcGxVertex *b, const Face *two) {
    bool meet = one->axis == two->axis;
    for (int i = 0; i < 3; i++)
        meet &= (one->low[i] <= two->high[i] + together) & (one->high[i] >= two->low[i] - together);
    // The larger has the truer plane: a narrow one's leans too far to be followed to the other's corners
    return meet && (Within(a, two, b[0].clip) || Within(b, one, a[0].clip)) &&
           !Apart(a, b, one->axis) &&
           !Apart(b, a, one->axis);
}

// The triangles by the cells of the plane they lie nearest to, seen along their axis, and by how far along it they pass
// through the cell's middle: only what can lie in one place meets in a cell
typedef struct {
    u32 heads[1 << 16];
    struct Entry {
        u32 triangle, next;
    } *entries;
    u32 used, room;
} Grid;

static u32 *Cell(Grid *grid, int axis, int x, int y, int level) {
    const u32 key = (u32)x * 73856093u ^ (u32)y * 19349663u ^ (u32)level * 83492791u ^
                       (u32)axis * 2654435761u;
    return &grid->heads[(key ^ key >> 16) & (SDL_arraysize(grid->heads) - 1)];
}

static bool Enter(Grid *grid, u32 *head, u32 triangle) {
    if (grid->used == grid->room) {
        const u32 room = SDL_max(grid->room * 2, 1 << 16);
        struct Entry *grown = SDL_realloc(grid->entries, room * sizeof(*grown));
        if (!grown)
            return false;
        grid->entries = grown;
        grid->room = room;
    }
    // The first entry is nobody's: 0 ends a list
    grid->used = SDL_max(grid->used, 1);
    grid->entries[grid->used] = (struct Entry){ triangle, *head };
    *head = grid->used++;
    return true;
}

// How many surfaces each triangle lies on: one more than the most that one under it does. Without the memory to find
// out, what was found so far.
static void FindLifts(const PcGxVertex *vertices, u32 count, u8 *lifts) {
    const float cell = 8, level = 0.05f;
    // The cells asked about on each side of the battle, which stands in the middle: past those nothing is told apart
    const int edge = 20;
    Face *faces = SDL_malloc(count * sizeof(*faces));
    Grid *grid = SDL_calloc(1, sizeof(*grid));
    bool room = faces && grid;
    for (u32 i = 0; room && i < count; i++) {
        const PcGxVertex *corners = &vertices[i * 3];
        Face *face = &faces[i];
        *face = FaceOf(corners);
        face->asked = i;
        if (face->axis < 0)
            continue;
        const int axis = face->axis, u = (axis + 1) % 3, v = (axis + 2) % 3;
        const int left = SDL_max((int)floorf(face->low[u] / cell), -edge),
                  right = SDL_min((int)floorf(face->high[u] / cell), edge);
        const int top = SDL_max((int)floorf(face->low[v] / cell), -edge),
                  bottom = SDL_min((int)floorf(face->high[v] / cell), edge);
        for (int y = top; y <= bottom; y++)
            for (int x = left; room && x <= right; x++) {
                const float across = (x + 0.5f) * cell - corners[0].clip[u],
                            down = (y + 0.5f) * cell - corners[0].clip[v];
                const float along = corners[0].clip[axis] - (across * face->normal[u] + down * face->normal[v]) /
                                    face->normal[axis];
                const int own = (int)floorf(along / level), first = (int)floorf(along / level - 0.1f),
                          last = (int)floorf(along / level + 0.1f);
                for (int at = first; at <= last; at++)
                    for (u32 entry = *Cell(grid, axis, x, y, at); entry; entry = grid->entries[entry].next) {
                        const u32 under = grid->entries[entry].triangle;
                        if (faces[under].asked == i || lifts[under] < lifts[i] || lifts[under] == LIFT_MOST)
                            continue;
                        faces[under].asked = i;
                        if (InOnePlace(corners, face, &vertices[under * 3], &faces[under]))
                            lifts[i] = lifts[under] + 1;
                    }
                room = Enter(grid, Cell(grid, axis, x, y, own), i);
            }
    }
    if (grid)
        SDL_free(grid->entries);
    SDL_free(grid);
    SDL_free(faces);
}

// The placed vertices get the number of lifts where the console has a polygon's number, bits 24 to 29, which nothing
// reads of them
static void Lift(void) {
    u8 *lifts = SDL_calloc(scene.vertexCount / 3, 1);
    if (lifts)
        FindLifts(scene.vertices, scene.vertexCount / 3, lifts);
    for (u32 i = 0; i < scene.vertexCount; i++) {
        PcGxVertex *vertex = &scene.vertices[i];
        vertex->polygon = (vertex->polygon & ~(63u << 24)) | (lifts ? (u32)lifts[i / 3] << 24 : 0);
    }
    SDL_free(lifts);
}

// How much of what lies far off along a bearing of the map is sea, 0 to 1, weighed over what a view takes in
static float Seaward(float bearing) {
    const float width = 0.45f;
    float sea = 0, all = 0;
    for (int i = 0; i < PC_BW_BEARINGS; i++) {
        float off = fabsf(remainderf(bearing - (float)i / PC_BW_BEARINGS * 2 * SDL_PI_F, 2 * SDL_PI_F));
        float weight = SDL_max(1 - off / width, 0.0f);
        all += weight;
        sea += scene.seaward[i] ? weight : 0;
    }
    return sea / all;
}

static int SDLCALL Work(void *unused) {
    (void)unused;
    Uint64 start = SDL_GetPerformanceCounter();
    PcBwSnapshot *snapshot = scene.snapshot;
    if (snapshot->encounter.environment == PC_BW_SURF)
        PcBwSea_Level(snapshot);
    PcBwExtend_Keep(snapshot);
    PcBwRepair_Run(snapshot);
    // Before a place is looked for: a view out to sea past the map's edge is not one of nothing
    PcBwSea_Extend(snapshot, scene.seaward, &scene.seaLevel);
    PcBwOverride fixed = PcBwOverride_Find(&snapshot->encounter);
    scene.layout.bearsGround = fixed.bearsGround;
    bool cached = false;
    for (u32 i = 0; i < CACHE && !fixed.found; i++) {
        if (cache[i].used && SameEncounter(&cache[i].encounter, &snapshot->encounter)) {
            scene.place = cache[i].place;
            // The tile can be the same while the loaded geometry has changed. A place holds at the scale it was found at.
            PcBwLayout layout = scene.layout;
            PcBwLayout_SetScale(&layout, scene.place.scale);
            cached = PcBwValidate_Reuse(snapshot, &layout, &scene.place, &scene.hidden, &scene.verdict);
            cache[i].used = cached ? ++cacheClock : 0;
            if (cached) {
                scene.layout = layout;
                scene.tries = 1;
            }
            break;
        }
    }
    if (fixed.found && fixed.original) {
        SDL_zero(scene.place);
        scene.place.unfit = scene.place.overridden = true;
    } else if (cached) {
        cacheHits++;
    } else {
        cacheMisses++;
        PcBwValidate_SettleScales(snapshot, &scene.layout, &fixed, &scene.place, &scene.hidden, &scene.verdict, &scene.tries,
                                  scene.scales, sizeof(scene.scales));
    }
    if (!cached && !fixed.found && !scene.place.unfit) {
        u32 oldest = 0;
        for (u32 i = 1; i < CACHE; i++)
            if (cache[i].used < cache[oldest].used)
                oldest = i;
        cache[oldest].encounter = snapshot->encounter;
        cache[oldest].place = scene.place;
        cache[oldest].used = ++cacheClock;
    }
    scene.standing = false;
    if (!scene.place.unfit) {
        // On water the surface lies over the height the field gives
        PcBwPlacement drawn = scene.place;
        if (snapshot->encounter.environment != PC_BW_SURF)
            PcBwRebuild_Settle(snapshot, &scene.layout, &drawn);
        // The cameras go down with the Pokémon, so it is judged again; where that will not do, it stays at the field's height
        if (drawn.ground != scene.place.ground || drawn.foeLift != scene.place.foeLift) {
            PcBwVerdict verdict;
            u32 more;
            if (PcBwValidate_Reuse(snapshot, &scene.layout, &drawn, &more, &verdict)) {
                scene.place = drawn;
                scene.hidden += more;
            } else {
                SDL_Log("Battle world: kept at the field's height, over the floor that is drawn");
                PcBwValidate_Reuse(snapshot, &scene.layout, &scene.place, &scene.hidden, &verdict);
            }
        }
        PcBwRebuild_Dress(snapshot);
        PcBwStairs_Stand(snapshot);
        PcBwGrass_Stand(snapshot, &scene.layout, &scene.place);
        PcBwPlants_Stand(snapshot, &scene.place);
        PcBwDeadwood_Stand(snapshot, &scene.place);
        PcBwExtend_Land(snapshot);
        scene.standing = PlaceMap();
        if (scene.standing)
            Lift();
    }
    scene.placeMs = (double)(SDL_GetPerformanceCounter() - start) * 1000.0 / (double)SDL_GetPerformanceFrequency();
    return 0;
}

// Always said, once for each battle, so that a player's log tells why a battle was not on the map
static void Fallback(u32 rule, bool trainer, const char *why) {
    static const char *const rules[] = { "single", "double", "triple", "rotation" };
    PlayerState *player = GameData_GetPlayerState(GSYS_GetGameData(g_GameSystem));
    const VecFx32 *at = PlayerState_GetWPos(player);
    SDL_Log("Battle background: the game's own, not the map: zone %u, square (%d, %d), %s %s battle; %s",
            (unsigned)PlayerState_GetZoneID(player), at->x / (PC_BW_TILE * FX32_ONE), at->z / (PC_BW_TILE * FX32_ONE),
            trainer ? "trainer" : "wild", rules[rule & 3], why);
    scene.told = true;
}

static void Join(void) {
    if (!scene.worker)
        return;
    SDL_WaitThread(scene.worker, NULL);
    scene.worker = NULL;
    scene.ready = true;
    scene.generation++;
    PcBwDebug_Report(scene.snapshot, &scene.layout, &scene.place);
    SDL_Log("Battle world: zone %u, %u objects, %u triangles drawn; capture %.1f ms, placing %.1f ms (search %.1f ms over %u "
            "places, cache %u hits %u misses); %s, scale %.2f, cost %.0f, %u objects left out",
            (unsigned)scene.snapshot->encounter.zone, (unsigned)scene.snapshot->objectCount,
            (unsigned)(scene.vertexCount / 3), scene.snapshot->captureMs, scene.placeMs,
            scene.place.solveMs, (unsigned)scene.place.searched, (unsigned)cacheHits, (unsigned)cacheMisses,
            scene.standing ? (scene.place.overridden ? "placed by hand" : "placed") : "the game's own background",
            scene.layout.scale, scene.place.cost, (unsigned)scene.hidden);
    if (scene.standing && *scene.scales)
        SDL_Log("Battle world: a larger scale was taken: %s", scene.scales);
    if (!scene.standing) {
        const PcBwEncounter *encounter = &scene.snapshot->encounter;
        char why[640];
        if (scene.place.overridden && scene.place.unfit)
            SDL_strlcpy(why, "placements.tsv asks for it here", sizeof(why));
        else if (scene.place.unfit)
            SDL_strlcpy(why, scene.scales, sizeof(why));
        else
            SDL_strlcpy(why, "no memory for the placed map", sizeof(why));
        Fallback(encounter->rule, encounter->trainer, why);
    } else if (scene.verdict.faults) {
        char faults[160] = "";
        for (u32 fault = 0; fault < PC_BW_FAULT_COUNT; fault++)
            if (scene.verdict.faults & (1u << fault))
                SDL_snprintf(faults + SDL_strlen(faults), sizeof(faults) - SDL_strlen(faults), " %s;", PcBwValidate_Name(fault));
        SDL_Log("Battle world: the first place could not be shown (%s command view %.0f%% empty); another was taken after %u",
                faults, scene.verdict.empty[0] * 100, (unsigned)scene.tries);
    }
    if (SDL_getenv("POKEBW2_BATTLE_WORLD_DEBUG") && scene.tries)
        SDL_Log("Battle world: empty share of each view at the first place: %.2f %.2f %.2f %.2f %.2f %.2f",
                scene.verdict.empty[0], scene.verdict.empty[1], scene.verdict.empty[2], scene.verdict.empty[3],
                scene.verdict.empty[4], scene.verdict.empty[5]);
}

void PcBattleWorld_End(void) {
    PcThrow_Reset();
    Join();
    PcBwSnapshot_Free(scene.snapshot);
    SDL_free(scene.draws);
    PcBwClearing_Close(&scene.clearing);
    // The placed map's own array stays for the next battle: tens of megabytes given back and asked for again each time
    // pile up with the system
    u32 generation = scene.generation, capacity = scene.vertexCapacity;
    PcGxVertex *vertices = scene.vertices;
    SDL_zero(scene);
    scene.generation = generation;
    scene.vertices = vertices;
    scene.vertexCapacity = capacity;
}

void PcBattleWorld_Shutdown(void) {
    PcBattleWorld_End();
    SDL_free(scene.vertices);
    scene.vertices = NULL;
    scene.vertexCapacity = 0;
    PcBwSnapshot_FreeKept();
    PcBwOverride_Free();
}

void PcBattleWorld_NewFrame(void) {
    scene.frameValid = false;
}

// An effect takes a Pokémon's shadow away (one that goes into a ball), or gives it back. The game forgets it while its
// own shadows are off, so it is kept here. btlv_effvm.c calls this in place of the game's function (CMakeLists.txt).
static bool shadowGone[BTLV_MCSS_POS_TRAINER];
void PcBattleWorld_SetShadowVanish(BtlvMcss *work, int pos, u8 value) {
    if (pos >= 0 && pos < BTLV_MCSS_POS_TRAINER)
        shadowGone[pos] = value != 0;
    BtlvMcss_SetShadowVanish(work, pos, value);
}

// BtlvMcss_GetNativePos asks for this of the sprite it is about, which only the game's file can reach: how large that
// is for its own size is noted by the way. btlv_mcss.c calls it in place of the game's function (CMakeLists.txt).
static float spriteSize;
void PcBattleWorld_GetPositionOffset(MCSS *sprite, VecFx32 *out) {
    VecFx32 scale;
    MCSS_GetScaleOffset(sprite, &scale);
    spriteSize = fabsf(scale.x / 4096.0f);
    MCSS_GetPositionOffset(sprite, out);
}

void PcBattleWorld_Begin(u32 rule, BOOL trainer) {
    SDL_zeroa(shadowGone);
    PcBattleWorld_End();
    const char *value = SDL_getenv("POKEBW2_REAL_MAP_BATTLES");
    if (PcSettings_Get()->battleBackground || (value && !SDL_strcmp(value, "0"))) {
        Fallback(rule, trainer != FALSE, "the Battle Background setting asks for it");
        return;
    }
    const char *why;
    scene.snapshot = PcBwCapture_Take(rule, trainer != FALSE, NULL, &why);
    if (!scene.snapshot) {
        Fallback(rule, trainer != FALSE, why);
        return;
    }
    // Test aid: POKEBW2_TEST_WATER=1 begins the battle on the water square nearest the player, as if surfing there
    if (SDL_getenv("POKEBW2_TEST_WATER")) {
        const PcBwGrid *grid = &scene.snapshot->grid;
        PcBwEncounter *encounter = &scene.snapshot->encounter;
        float nearest = 1e30f;
        for (int row = 0; row < grid->depth; row++)
            for (int column = 0; column < grid->width; column++) {
                float x = grid->originX + (column + 0.5f) * PC_BW_TILE, z = grid->originZ + (row + 0.5f) * PC_BW_TILE;
                float away = (x - encounter->player[0]) * (x - encounter->player[0]) +
                             (z - encounter->player[2]) * (z - encounter->player[2]);
                if ((grid->tiles[row * grid->width + column] & PC_BW_TILE_KIND) != PC_BW_WATER || away >= nearest)
                    continue;
                bool open = true;
                // Not the bank: water on every side
                for (int dz = -1; dz <= 1 && open; dz++)
                    for (int dx = -1; dx <= 1 && open; dx++)
                        open = (PcBwGrid_Tile(grid, x + dx * PC_BW_TILE, z + dz * PC_BW_TILE) & PC_BW_TILE_KIND) == PC_BW_WATER;
                if (open)
                    nearest = away;
            }
        if (nearest < 1e29f) {
            for (int row = 0; row < grid->depth; row++)
                for (int column = 0; column < grid->width; column++) {
                    float x = grid->originX + (column + 0.5f) * PC_BW_TILE, z = grid->originZ + (row + 0.5f) * PC_BW_TILE;
                    float away = (x - encounter->player[0]) * (x - encounter->player[0]) +
                                 (z - encounter->player[2]) * (z - encounter->player[2]);
                    if (away == nearest && (grid->tiles[row * grid->width + column] & PC_BW_TILE_KIND) == PC_BW_WATER) {
                        float found[3] = { x, grid->heights[row * grid->width + column], z };
                        SDL_memcpy(encounter->player, found, sizeof(found));
                        encounter->environment = PC_BW_SURF;
                        nearest = -1;
                    }
                }
        }
    }
    Layout(&scene.layout, rule, trainer != FALSE);
    scene.worker = SDL_CreateThread(Work, "battle world", NULL);
    if (!scene.worker) {
        Work(NULL);
        scene.ready = true;
        scene.generation++;
    }
}

BOOL PcBattleBackdrop_Active(void) {
    Join();
    if (!scene.snapshot && !scene.told) {
        // Said once until the field's next battle: these never pass through PcBattleWorld_Begin
        SDL_Log("Battle background: the game's own, not the map: this battle did not begin on the field");
        scene.told = true;
    }
    return scene.ready && scene.standing;
}

// The shadow setting; POKEBW2_TEST_SHADOWS=0..3 stands in for it in test runs
static unsigned ShadowQuality(void) {
    const char *value = SDL_getenv("POKEBW2_TEST_SHADOWS");
    return value ? (unsigned)SDL_clamp(SDL_atoi(value), 0, 3) : PcSettings_Get()->shadowQuality;
}

BOOL PcBattleWorld_HidesGameShadows(void) {
    return PcBattleBackdrop_Active() && ShadowQuality() != 1;
}

void PcBattleBackdrop_ArenaBegin(void) {
    if (!PcBattleBackdrop_Active())
        return;
    NNS_G3dGeFlushBuffer();
    scene.arenaStart = PcGx.vertex_count;
}

void PcBattleBackdrop_ArenaEnd(void) {
    if (!PcBattleBackdrop_Active())
        return;
    NNS_G3dGeFlushBuffer();
    scene.arenaEnd = PcGx.vertex_count;
}

static PcBwPlaced Placed(void) {
    return (PcBwPlaced){ scene.vertices, scene.draws, scene.drawCount, scene.tufts, scene.tuftCount };
}

bool PcBattleWorld_Clear(const float spot[3], const float (*eyes)[3], u32 eyeCount) {
    if (!PcBattleBackdrop_Active())
        return true;
    const PcBwPlaced map = Placed();
    return PcBwClearing_Open(&scene.clearing, &map, spot, eyes, eyeCount);
}

void PcBattleWorld_Unclear(void) {
    PcBwClearing_Close(&scene.clearing);
}

// The battle's camera and projection, as the geometry engine multiplies them, with the wide view's scale
static void SetView(PcBwFrame *frame, float camera[4][4], float projection[4][4]) {
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 3; j++)
            camera[i][j] = NNS_G3dGlb.cameraMtx.m[i][j] / 4096.0f;
        camera[i][3] = i == 3;
        for (int j = 0; j < 4; j++)
            projection[i][j] = NNS_G3dGlb.projMtx.m[i][j] / 4096.0f;
    }
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            frame->view[i][j] = 0;
            for (int k = 0; k < 4; k++)
                frame->view[i][j] += camera[i][k] * projection[k][j];
        }
        frame->view[i][0] *= PcGx.projection_scale_x;
        frame->view[i][1] = frame->view[i][1] * PcGx.projection_scale_y + frame->view[i][3] * PcGx.projection_shift_y;
    }
}

// How far down the scene the sea ends, along the camera's heading: at its own distance or where the camera sees no
// further
static float SeaEnds(const PcBwFrame *frame, const float camera[4][4], const float projection[4][4],
                     const float ahead[3], float length) {
    float map[3] = { scene.place.x, scene.seaLevel, scene.place.z }, end[4] = { 0, 0, 0, 1 }, at[4] = { 0 };
    PcBwPlace_ToBattle(&scene.layout, &scene.place, map, end);
    float far = projection[3][2] / (projection[2][2] + 1);
    far = SDL_min(fabsf(far), PC_BW_SEA_ENDS * scene.layout.scale);
    for (int axis = 0; axis < 3; axis += 2) {
        float eye = 0;
        for (int i = 0; i < 3; i++)
            eye -= camera[3][i] * camera[axis][i];
        end[axis] = eye + ahead[axis] / length * far;
    }
    end[1] -= scene.place.foeLift;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            at[j] += end[i] * frame->view[i][j];
    return at[3] > 0.0001f ? (1 - at[1] / at[3]) / 2 : 0;
}

// Out of doors the field's clear colour was never meant to be seen (its camera looks down), and past the loaded
// map it would stand as a flat wall. The battle looks along the ground, so there it sees a sky of the hour and
// the weather over a horizon, with the far ground in haze under it.
static void SetSky(PcBwFrame *frame, const float camera[4][4], const float projection[4][4]) {
    static const float skies[5][3] = {
        { 0.52f, 0.70f, 0.93f }, { 0.34f, 0.57f, 0.90f }, { 0.80f, 0.50f, 0.36f },
        { 0.07f, 0.11f, 0.26f }, { 0.03f, 0.05f, 0.15f },
    };
    static const float overcast[3] = { 0.50f, 0.54f, 0.60f };
    const PcBwEncounter *encounter = &scene.snapshot->encounter;
    u8 hour = SDL_min(encounter->timeZone, 4);
    bool clouded = encounter->weather >= 2;
    for (int i = 0; i < 3; i++)
        frame->sky[i] = clouded ? overcast[i] * (hour >= 3 ? 0.25f : 1) : skies[hour][i];
    // Where level ground ahead of the camera meets the sky: a point infinitely far along the camera's heading
    float ahead[3] = { -camera[0][2], 0, -camera[2][2] };
    float length = sqrtf(ahead[0] * ahead[0] + ahead[2] * ahead[2]);
    if (length <= 0.001f)
        return;
    float y = (ahead[0] * frame->view[0][1] + ahead[2] * frame->view[2][1]) / length;
    float w = (ahead[0] * frame->view[0][3] + ahead[2] * frame->view[2][3]) / length;
    // The heading on the map itself, so that the sky keeps still however the battle is turned
    // (and measured from the foe's side, which the camera swings about, so that it never jumps a full turn)
    float bearing = SDL_PI_F + atan2f(-ahead[0], -ahead[2]) + scene.place.angle;
    float sea = Seaward(bearing), top = sea > 0 ? SeaEnds(frame, camera, projection, ahead, length) : 0;
    if (w > 0.0001f)
        // The battle's camera often looks down so far that the horizon is over the picture's top. What is past
        // the map would then be haze of one colour: it is kept in sight, for the sky to show over it. Where
        // the sea lies the sky begins at its end.
        frame->horizon = SDL_clamp((1 - y / w) / 2, 0.30f, 4.0f) * (1 - sea) + top * sea;
    frame->clouds[0] = -bearing * projection[1][1] * PcGx.projection_scale_y / 2 + encounter->zone * 0.37f;
    frame->clouds[1] = clouded ? 0 : 1;
    // The sun and the moon keep their place over the map, as the clouds do
    static const float stands[5] = { 1.2f, 2.6f, 4.4f, 2.0f, 3.4f };
    frame->heavens[0] =
        remainderf(bearing - stands[hour], 2 * SDL_PI_F) * projection[1][1] * PcGx.projection_scale_y / 2;
    frame->heavens[1] = hour;
    frame->heavens[2] = 1 - sea;
    frame->heavens[3] = 1;
}

// Soft and Sharp lay a shadow on whatever ground is under each Pokémon, where the Pokémon is this frame: it
// follows a lunge, a switch and a faint, shrinks with one that shrinks or leaves the ground, and goes when the
// sprite does. Original leaves the game's own.
static void SetShadows(PcBwFrame *frame) {
    const unsigned quality = ShadowQuality();
    BtlvMcss *sprites = BtlvEffect_GetMcss();
    // A wild foe is there before the game is told to draw no shadows, and kept its own through the opening
    for (int position = 0; quality != 1 && position < BTLV_MCSS_POS_TRAINER; position++)
        if (BtlvMcss_Exists(sprites, position))
            BtlvMcss_SetShadowVanish(sprites, position, 1);
    if (quality < 2)
        return;
    const PcBwLayout *layout = &scene.layout;
    for (int position = 0; position < BTLV_MCSS_POS_TRAINER && frame->shadowCount < 8; position++) {
        VecFx32 at;
        if (!sprites || !BtlvMcss_Exists(sprites, position)) {
            shadowGone[position] = false;
            continue;
        }
        if (shadowGone[position] || !BtlvMcss_GetNativePos(sprites, position, &at))
            continue;
        // One that digs itself in takes its shadow along. Measured in the game's own steps, so one that stands is at 0
        float height = (at.y - (int)(layout->slots[0][1] * 4096)) / 4096.0f;
        if (height <= -1 || spriteSize == 0)
            continue;
        float *shadow = frame->shadows[frame->shadowCount++];
        shadow[0] = at.x / 4096.0f;
        shadow[1] = layout->slots[0][1];
        shadow[2] = at.z / 4096.0f;
        shadow[3] = 1.35f * spriteSize * (height < 0 ? 1 + height : 1 / (1 + height * 0.25f));
    }
    frame->shadowSoftness = quality == 2 ? 0.75f : 0.08f;
    frame->shadowStrength = 0.42f;
}

// Test aid: POKEBW2_BATTLE_WORLD_CAMERA=1 logs the battle camera whenever it has moved, to learn its ways
static void LogCamera(void) {
    static VecFx32 last;
    VecFx32 eye, target;
    BtlvCamera_GetPosTarget(BtlvEffect_GetCamera(), &eye, &target);
    if (abs(eye.x - last.x) + abs(eye.y - last.y) + abs(eye.z - last.z) > 0x800) {
        SDL_Log("Battle world camera: eye (%.1f, %.1f, %.1f) target (%.1f, %.1f, %.1f)", eye.x / 4096.0f,
                eye.y / 4096.0f, eye.z / 4096.0f, target.x / 4096.0f, target.y / 4096.0f, target.z / 4096.0f);
        last = eye;
    }
}

void PcBattleWorld_Compose(void) {
    u32 start = scene.arenaStart, end = scene.arenaEnd;
    scene.arenaStart = scene.arenaEnd = 0;
    scene.frameValid = false;
    if (!PcBattleBackdrop_Active())
        return;
    // The game's own arena is not drawn where the map stands
    if (end > start && end <= PcGx.vertex_count) {
        SDL_memmove(PcGx.vertices + start, PcGx.vertices + end, (PcGx.vertex_count - end) * sizeof(*PcGx.vertices));
        PcGx.vertex_count -= end - start;
    }
    PcBwFrame *frame = &scene.frame;
    SDL_zerop(frame);
    frame->vertices = scene.vertices;
    frame->vertexCount = scene.vertexCount;
    frame->generation = scene.generation;
    frame->textures = scene.snapshot->textures;
    frame->palettes = scene.snapshot->palettes;
    const PcBwPlaced map = Placed();
    frame->draws = PcBwClearing_Draws(&scene.clearing, &map, &frame->drawCount);
    float camera[4][4], projection[4][4];
    SetView(frame, camera, projection);
    const PcBwLight *light = &scene.snapshot->light;
    SDL_memcpy(frame->sky, light->sky, sizeof(frame->sky));
    const u8 environment = scene.snapshot->encounter.environment;
    if (environment == PC_BW_LAND || environment == PC_BW_SURF)
        SetSky(frame, camera, projection);
    if (light->fog) {
        SDL_memcpy(frame->fog, light->fogColor, sizeof(light->fogColor));
        frame->fog[3] = 1;
        PcBwLight_FogRange(light, scene.layout.scale, frame->fogRange);
    }
    // A move that darkens or colours the game's background does the same to the map; one that hides it hides the map
    u32 evy = 0;
    u16 fadeColor = 0;
    BOOL hiddenByEffect = FALSE;
    if (BtlvEffect_GetNativeFieldFade(&evy, &fadeColor, &hiddenByEffect)) {
        if (hiddenByEffect)
            return;
        for (int i = 0; i < 3; i++)
            frame->tint[i] = ((fadeColor >> (i * 5)) & 31) / 31.0f;
        frame->tint[3] = SDL_min(evy, 16u) / 16.0f;
    }
    if (BtlvEffect_GetWork()) {
        SetShadows(frame);
        if (SDL_getenv("POKEBW2_BATTLE_WORLD_CAMERA"))
            LogCamera();
    }
    scene.frameValid = true;
    PcBwDebug_Draw(scene.snapshot, &scene.layout, &scene.place);
}

const PcBwFrame *PcBattleWorld_Frame(void) {
    return scene.frameValid ? &scene.frame : NULL;
}
