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

static bool PlaceMap(void) {
    const PcBwSnapshot *snapshot = scene.snapshot;
    const PcBwLayout *layout = &scene.layout;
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
    PcBwGroundSpan span = PcBwLayout_GroundSpan(layout);
    scene.vertexCount = scene.drawCount = scene.tuftCount = 0;
    // Solid triangles first, then the ones that blend, each in the order the field drew them
    for (int blended = 0; blended < 2; blended++) {
        for (u32 i = 0; i < snapshot->objectCount; i++) {
            const PcBwObject *object = &snapshot->objects[i];
            if (object->flags & PC_BW_OBJECT_HIDDEN)
                continue;
            for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3) {
                int pipeline = Pipeline(&snapshot->vertices[v]);
                if ((pipeline != 0) != (blended != 0))
                    continue;
                PcGxVertex t[3];
                float far = -1e30f, near = 1e30f;
                for (u32 corner = 0; corner < 3; corner++) {
                    t[corner] = snapshot->vertices[v + corner];
                    PcBwPlace_ToBattle(layout, &scene.place, snapshot->vertices[v + corner].clip, t[corner].clip);
                    t[corner].clip[3] = 1;
                    far = SDL_max(far, (span.ownZ - t[corner].clip[2]) / (span.ownZ - span.foeZ) * LEANS);
                    near = SDL_min(near, (span.ownZ - t[corner].clip[2]) / (span.ownZ - span.foeZ) * LEANS);
                }
                // Step -1 is the player's side, which does not lean, and step LEANS the foe's, which is all level again
                const bool leans = SDL_fabsf(scene.place.foeLift) > 0.01f;
                const int first = leans ? (int)SDL_clamp(floorf(near), -1.0f, (float)LEANS) : 0;
                const int last = leans ? (int)SDL_clamp(ceilf(far) - 1, (float)first, (float)LEANS) : 0;
                const u32 start = scene.vertexCount;
                for (int step = first; step <= last; step++) {
                    PcGxVertex nearer[4], part[5];
                    const float to = span.ownZ - (span.ownZ - span.foeZ) * (step + 1) / LEANS;
                    const float from = span.ownZ - (span.ownZ - span.foeZ) * step / LEANS;
                    u32 corners = 3;
                    SDL_memcpy(nearer, t, sizeof(t));
                    if (step > first)
                        corners = PcBwShape_Cut(t, 3, 2, from, span.ownZ < span.foeZ, nearer);
                    if (step < last)
                        corners = PcBwShape_Cut(nearer, corners, 2, to, span.ownZ > span.foeZ, part);
                    else
                        SDL_memcpy(part, nearer, corners * sizeof(*part));
                    if (corners < 3)
                        continue;
                    if (scene.vertexCount + (corners - 2) * 3 > scene.vertexCapacity) {
                        const u32 room = scene.vertexCapacity + scene.vertexCapacity / 2 + 9;
                        PcGxVertex *grown = SDL_realloc(scene.vertices, room * sizeof(*grown));
                        if (!grown)
                            return false;
                        scene.vertices = grown;
                        scene.vertexCapacity = room;
                    }
                    for (u32 corner = 0; corner < corners; corner++)
                        part[corner].clip[1] -= scene.place.foeLift * Lean((span.ownZ - part[corner].clip[2]) / (span.ownZ - span.foeZ));
                    for (u32 corner = 2; corner < corners; corner++) {
                        scene.vertices[scene.vertexCount++] = part[0];
                        scene.vertices[scene.vertexCount++] = part[corner - 1];
                        scene.vertices[scene.vertexCount++] = part[corner];
                    }
                }
                if (scene.vertexCount == start)
                    continue;
                PcBwClearing_Note(snapshot, layout, &scene.place, v, start, scene.vertexCount - start, scene.tufts,
                                  &scene.tuftCount);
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
    // The battle's camera and projection, as the geometry engine multiplies them, with the wide view's scale
    float cameraMatrix[4][4] = { 0 }, projection[4][4];
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 3; j++)
            cameraMatrix[i][j] = NNS_G3dGlb.cameraMtx.m[i][j] / 4096.0f;
        for (int j = 0; j < 4; j++)
            projection[i][j] = NNS_G3dGlb.projMtx.m[i][j] / 4096.0f;
    }
    cameraMatrix[3][3] = 1;
    for (int i = 0; i < 4; i++) {
        for (int j = 0; j < 4; j++) {
            frame->view[i][j] = 0;
            for (int k = 0; k < 4; k++)
                frame->view[i][j] += cameraMatrix[i][k] * projection[k][j];
        }
        frame->view[i][0] *= PcGx.projection_scale_x;
        frame->view[i][1] = frame->view[i][1] * PcGx.projection_scale_y + frame->view[i][3] * PcGx.projection_shift_y;
    }
    const PcBwLight *light = &scene.snapshot->light;
    SDL_memcpy(frame->sky, light->sky, sizeof(frame->sky));
    // Out of doors the field's clear colour was never meant to be seen (its camera looks down), and past the loaded
    // map it would stand as a flat wall. The battle looks along the ground, so there it sees a sky of the hour and
    // the weather over a horizon, with the far ground in haze under it.
    u8 environment = scene.snapshot->encounter.environment;
    if (environment == PC_BW_LAND || environment == PC_BW_SURF) {
        static const float skies[5][3] = {
            { 0.52f, 0.70f, 0.93f }, { 0.34f, 0.57f, 0.90f }, { 0.80f, 0.50f, 0.36f },
            { 0.07f, 0.11f, 0.26f }, { 0.03f, 0.05f, 0.15f },
        };
        static const float overcast[3] = { 0.50f, 0.54f, 0.60f };
        u8 hour = SDL_min(scene.snapshot->encounter.timeZone, 4);
        bool clouded = scene.snapshot->encounter.weather >= 2;
        for (int i = 0; i < 3; i++)
            frame->sky[i] = clouded ? overcast[i] * (hour >= 3 ? 0.25f : 1) : skies[hour][i];
        // Where level ground ahead of the camera meets the sky: a point infinitely far along the camera's heading
        float ahead[3] = { -cameraMatrix[0][2], 0, -cameraMatrix[2][2] };
        float length = SDL_sqrtf(ahead[0] * ahead[0] + ahead[2] * ahead[2]);
        if (length > 0.001f) {
            float y = (ahead[0] * frame->view[0][1] + ahead[2] * frame->view[2][1]) / length;
            float w = (ahead[0] * frame->view[0][3] + ahead[2] * frame->view[2][3]) / length;
            // The heading on the map itself, so that the sky keeps still however the battle is turned
            // (and measured from the foe's side, which the camera swings about, so that it never jumps a full turn)
            float bearing = SDL_PI_F + atan2f(-ahead[0], -ahead[2]) + scene.place.angle;
            float sea = Seaward(bearing), top = 0;
            if (sea > 0) {
                // Where the sea ends: at its own distance or where the camera sees no further
                float map[3] = { scene.place.x, scene.seaLevel, scene.place.z }, end[4] = { 0, 0, 0, 1 }, at[4] = { 0 };
                PcBwPlace_ToBattle(&scene.layout, &scene.place, map, end);
                float far = projection[3][2] / (projection[2][2] + 1);
                far = SDL_min(fabsf(far), PC_BW_SEA_ENDS * scene.layout.scale);
                for (int axis = 0; axis < 3; axis += 2) {
                    float eye = 0;
                    for (int i = 0; i < 3; i++)
                        eye -= cameraMatrix[3][i] * cameraMatrix[axis][i];
                    end[axis] = eye + ahead[axis] / length * far;
                }
                end[1] -= scene.place.foeLift;
                for (int i = 0; i < 4; i++)
                    for (int j = 0; j < 4; j++)
                        at[j] += end[i] * frame->view[i][j];
                top = at[3] > 0.0001f ? (1 - at[1] / at[3]) / 2 : 0;
            }
            if (w > 0.0001f)
                // The battle's camera often looks down so far that the horizon is over the picture's top. What is past
                // the map would then be haze of one colour: it is kept in sight, for the sky to show over it. Where
                // the sea lies the sky begins at its end.
                frame->horizon = SDL_clamp((1 - y / w) / 2, 0.30f, 4.0f) * (1 - sea) + top * sea;
            frame->clouds[0] = -bearing * projection[1][1] * PcGx.projection_scale_y / 2 + scene.snapshot->encounter.zone * 0.37f;
            frame->clouds[1] = clouded ? 0 : 1;
            // The sun and the moon keep their place over the map, as the clouds do
            static const float stands[5] = { 1.2f, 2.6f, 4.4f, 2.0f, 3.4f };
            frame->heavens[0] = remainderf(bearing - stands[hour], 2 * SDL_PI_F) * projection[1][1] * PcGx.projection_scale_y / 2;
            frame->heavens[1] = hour;
            frame->heavens[2] = 1 - sea;
            frame->heavens[3] = 1;
        }
    }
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
    // Soft and Sharp lay a shadow on whatever ground is under each Pokémon, where the Pokémon is this frame: it
    // follows a lunge, a switch and a faint, shrinks with one that shrinks or leaves the ground, and goes when the
    // sprite does. Original leaves the game's own.
    unsigned quality = ShadowQuality();
    // A wild foe is there before the game is told to draw no shadows, and kept its own through the opening
    for (int position = 0; quality != 1 && BtlvEffect_GetWork() && position < BTLV_MCSS_POS_TRAINER; position++)
        if (BtlvMcss_Exists(BtlvEffect_GetMcss(), position))
            BtlvMcss_SetShadowVanish(BtlvEffect_GetMcss(), position, 1);
    if (quality >= 2 && BtlvEffect_GetWork()) {
        const PcBwLayout *layout = &scene.layout;
        BtlvMcss *sprites = BtlvEffect_GetMcss();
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
    if (SDL_getenv("POKEBW2_BATTLE_WORLD_CAMERA") && BtlvEffect_GetWork()) {
        static VecFx32 last;
        VecFx32 eye, target;
        BtlvCamera_GetPosTarget(BtlvEffect_GetCamera(), &eye, &target);
        if (SDL_abs(eye.x - last.x) + SDL_abs(eye.y - last.y) + SDL_abs(eye.z - last.z) > 0x800) {
            SDL_Log("Battle world camera: eye (%.1f, %.1f, %.1f) target (%.1f, %.1f, %.1f)", eye.x / 4096.0f,
                    eye.y / 4096.0f, eye.z / 4096.0f, target.x / 4096.0f, target.y / 4096.0f, target.z / 4096.0f);
            last = eye;
        }
    }
    scene.frameValid = true;
    PcBwDebug_Draw(scene.snapshot, &scene.layout, &scene.place);
}

const PcBwFrame *PcBattleWorld_Frame(void) {
    return scene.frameValid ? &scene.frame : NULL;
}
