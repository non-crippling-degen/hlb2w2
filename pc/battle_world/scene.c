// Runs a battle's map from the encounter to the battle's end: the capture on the game's thread, the placement and
// everything after it on a worker with the snapshot to itself, and each battle frame's view for the renderer.
#include "world.h"
#include "../settings.h"
#include "host_battle_backdrop.h"
#include "battle/btlv_camera.h"
#include "battle/btlv_effect.h"
#include "battle/btlv_mcss.h"
#include "nnsys/g3d.h"
#include <SDL3/SDL.h>
#include <math.h>

static struct {
    PcBwSnapshot *snapshot;
    PcBwLayout layout;
    PcBwPlacement place;
    SDL_Thread *worker;
    bool ready, standing;
    // The placed map
    PcGxVertex *vertices;
    u32 vertexCount;
    PcBwDraw *draws;
    u32 drawCount, hidden;
    // What was wrong with the search's own choice, and how many places were judged before one could be shown
    PcBwVerdict verdict;
    u32 tries;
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

// The battle view's measures for a rule; POKEBW2_BATTLE_WORLD_SCALE=K tries another scale
static void Layout(PcBwLayout *layout, u32 rule, bool trainer) {
    PcBwLayout_For(layout, rule, trainer);
    const char *scale = SDL_getenv("POKEBW2_BATTLE_WORLD_SCALE");
    if (scale && SDL_atof(scale) > 0.01)
        layout->scale = (float)SDL_atof(scale);
}

static int Pipeline(const PcGxVertex *vertex) {
    unsigned format = (vertex->texture >> 26) & 7;
    bool blend = vertex->color[3] < 1 || format == 1 || format == 6;
    return blend ? ((vertex->polygon & 0x800) ? 2 : 1) : 0;
}

// The map moved under the battle. Where the foe's ground is higher or lower than the player's, the map leans between
// the two sides so that each stands on its own ground at the height the battle view puts it.
static bool PlaceMap(void) {
    const PcBwSnapshot *snapshot = scene.snapshot;
    const PcBwLayout *layout = &scene.layout;
    u32 count = 0;
    for (u32 i = 0; i < snapshot->objectCount; i++)
        if (!(snapshot->objects[i].flags & PC_BW_OBJECT_HIDDEN))
            count += snapshot->objects[i].vertexCount;
    scene.vertices = SDL_malloc((count + 3) * sizeof(*scene.vertices));
    scene.draws = SDL_malloc((count / 3 + 1) * sizeof(*scene.draws));
    if (!scene.vertices || !scene.draws)
        return false;
    PcBwGroundSpan span = PcBwLayout_GroundSpan(layout);
    scene.vertexCount = scene.drawCount = 0;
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
                for (u32 corner = 0; corner < 3; corner++) {
                    PcGxVertex *out = &scene.vertices[scene.vertexCount + corner];
                    *out = snapshot->vertices[v + corner];
                    PcBwPlace_ToBattle(layout, &scene.place, snapshot->vertices[v + corner].clip, out->clip);
                    float along = SDL_clamp((span.ownZ - out->clip[2]) / (span.ownZ - span.foeZ), 0.0f, 1.0f);
                    out->clip[1] -= scene.place.foeLift * along * along * (3 - 2 * along);
                    out->clip[3] = 1;
                }
                PcBwDraw *last = scene.drawCount ? &scene.draws[scene.drawCount - 1] : NULL;
                if (last && last->pipeline == pipeline)
                    last->count += 3;
                else
                    scene.draws[scene.drawCount++] = (PcBwDraw){ scene.vertexCount, 3, (u8)pipeline };
                scene.vertexCount += 3;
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
    PcBwRepair_Run(snapshot);
    PcBwOverride fixed = PcBwOverride_Find(&snapshot->encounter);
    bool cached = false;
    for (u32 i = 0; i < CACHE && !fixed.found; i++) {
        if (cache[i].used && SameEncounter(&cache[i].encounter, &snapshot->encounter)) {
            scene.place = cache[i].place;
            // The tile can be the same while the loaded geometry has changed.
            cached = PcBwValidate_Reuse(snapshot, &scene.layout, &scene.place, &scene.hidden, &scene.verdict);
            cache[i].used = cached ? ++cacheClock : 0;
            if (cached)
                scene.tries = 1;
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
        PcBwValidate_Settle(snapshot, &scene.layout, &fixed, &scene.place, &scene.hidden, &scene.verdict, &scene.tries);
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
        PcBwSea_Extend(snapshot, &scene.place, scene.seaward, &scene.seaLevel);
        PcBwGrass_Stand(snapshot, &scene.layout, &scene.place);
        scene.standing = PlaceMap();
    }
    scene.placeMs = (double)(SDL_GetPerformanceCounter() - start) * 1000.0 / (double)SDL_GetPerformanceFrequency();
    return 0;
}

static void Join(void) {
    if (!scene.worker)
        return;
    SDL_WaitThread(scene.worker, NULL);
    scene.worker = NULL;
    scene.ready = true;
    scene.generation++;
    PcBwDebug_Report(scene.snapshot, &scene.layout, &scene.place);
    SDL_Log("Battle world: zone %u, %u objects, %u triangles; capture %.1f ms, placing %.1f ms (search %.1f ms over %u "
            "places, cache %u hits %u misses); %s, cost %.0f, %u objects left out",
            (unsigned)scene.snapshot->encounter.zone, (unsigned)scene.snapshot->objectCount,
            (unsigned)(scene.snapshot->vertexCount / 3), scene.snapshot->captureMs, scene.placeMs,
            scene.place.solveMs, (unsigned)scene.place.searched, (unsigned)cacheHits, (unsigned)cacheMisses,
            scene.standing ? (scene.place.overridden ? "placed by hand" : "placed") : "the game's own background",
            scene.place.cost, (unsigned)scene.hidden);
    if (scene.verdict.faults) {
        char faults[160] = "";
        for (u32 fault = 0; fault < PC_BW_FAULT_COUNT; fault++)
            if (scene.verdict.faults & (1u << fault))
                SDL_snprintf(faults + SDL_strlen(faults), sizeof(faults) - SDL_strlen(faults), " %s;", PcBwValidate_Name(fault));
        SDL_Log("Battle world: the first place could not be shown (%s command view %.0f%% empty); %s after %u places",
                faults, scene.verdict.empty[0] * 100, scene.standing ? "another was taken" : "none could",
                (unsigned)scene.tries);
    }
    if (SDL_getenv("POKEBW2_BATTLE_WORLD_DEBUG") && scene.tries)
        SDL_Log("Battle world: empty share of each view at the first place: %.2f %.2f %.2f %.2f %.2f %.2f",
                scene.verdict.empty[0], scene.verdict.empty[1], scene.verdict.empty[2], scene.verdict.empty[3],
                scene.verdict.empty[4], scene.verdict.empty[5]);
}

void PcBattleWorld_End(void) {
    Join();
    PcBwSnapshot_Free(scene.snapshot);
    SDL_free(scene.vertices);
    SDL_free(scene.draws);
    u32 generation = scene.generation;
    SDL_zero(scene);
    scene.generation = generation;
}

void PcBattleWorld_Shutdown(void) {
    PcBattleWorld_End();
    PcBwOverride_Free();
}

// Test aid. Places a battle from every encounter square of the loaded map (every few open squares where it has none)
// with each of the four facings, for every rule, wild and against a trainer, and judges each place apart from the
// search (validate.c). A line for each rule and kind says how many squares were tried, how many the search itself
// gave up on, how many of its choices could not be shown and why, by Pokémon and by camera, and how many of those
// another place saved.
void PcBattleWorld_Audit(void) {
    PcBwSnapshot *snapshot = PcBwCapture_Take(PC_BW_SINGLE, false);
    if (!snapshot)
        return;
    PcBwRepair_Run(snapshot);
    const PcBwGrid *grid = &snapshot->grid;
    static const char *const rules[] = { "single", "double", "triple", "rotation" };
    static const char *const grounds[] = { "land", "water", "cave", "indoor" };
    u8 environment = snapshot->encounter.environment;
    u32 encounters = 0;
    for (int i = 0; i < grid->width * grid->depth; i++)
        encounters += (grid->tiles[i] & PC_BW_TILE_ENCOUNTER) != 0;
    int step = encounters ? 2 : 4;
    for (u32 variant = 0; variant < 8; variant++) {
        u32 rule = variant / 2;
        bool trainer = variant & 1;
        PcBwLayout layout;
        Layout(&layout, rule, trainer);
        u32 spots = 0, unfit = 0, invalid = 0, saved = 0, hidden = 0, onWater = 0, lostOnLand = 0;
        u32 byFault[PC_BW_FAULT_COUNT] = { 0 }, byEye[PC_BW_EYES] = { 0 }, bySlot[PC_BW_MAX_SLOTS] = { 0 };
        double cost = 0, milliseconds = 0, slowest = 0;
        PcBwPlacement worst = { 0 };
        float worstAt[3] = { 0 };
        for (int row = 2; row < grid->depth - 2; row += step) {
            for (int column = 2; column < grid->width - 2; column += step) {
                u8 tile = grid->tiles[row * grid->width + column];
                bool water = (tile & PC_BW_TILE_KIND) == PC_BW_WATER;
                if (encounters ? !(tile & PC_BW_TILE_ENCOUNTER) : (tile & PC_BW_TILE_KIND) != PC_BW_FLOOR)
                    continue;
                for (int facing = 0; facing < 4; facing++) {
                    snapshot->encounter.player[0] = grid->originX + (column + 0.5f) * PC_BW_TILE;
                    snapshot->encounter.player[1] = grid->heights[row * grid->width + column];
                    snapshot->encounter.player[2] = grid->originZ + (row + 0.5f) * PC_BW_TILE;
                    snapshot->encounter.facing = facing * 1.5707963f;
                    snapshot->encounter.environment = water ? PC_BW_SURF : environment == PC_BW_SURF ? PC_BW_LAND : environment;
                    snapshot->encounter.rule = (u8)rule;
                    snapshot->encounter.trainer = trainer;
                    PcBwPlacement place;
                    PcBwVerdict first;
                    u32 gone = 0, tries = 0;
                    bool stands = PcBwValidate_Settle(snapshot, &layout, NULL, &place, &gone, &first, &tries);
                    for (u32 i = 0; i < snapshot->objectCount; i++)
                        snapshot->objects[i].flags &= ~PC_BW_OBJECT_HIDDEN;
                    PcBwRepair_Run(snapshot);
                    spots++;
                    onWater += water;
                    milliseconds += place.solveMs;
                    slowest = SDL_max(slowest, place.solveMs);
                    lostOnLand += !stands && !water;
                    if (!tries) {
                        unfit++;
                        continue;
                    }
                    if (first.faults) {
                        invalid++;
                        saved += stands;
                        for (u32 fault = 0; fault < PC_BW_FAULT_COUNT; fault++)
                            byFault[fault] += (first.faults >> fault) & 1;
                        for (u32 eye = 0; eye < layout.eyeCount; eye++)
                            byEye[eye] += first.eyes[eye] != 0;
                        for (u32 slot = 0; slot < layout.slotCount; slot++)
                            bySlot[slot] += first.slots[slot] != 0;
                    }
                    if (!stands)
                        continue;
                    cost += place.cost;
                    hidden += gone;
                    if (place.cost > worst.cost) {
                        worst = place;
                        SDL_memcpy(worstAt, snapshot->encounter.player, sizeof(worstAt));
                        worstAt[1] = snapshot->encounter.facing * 57.29578f;
                    }
                }
            }
        }
        u32 standing = spots - unfit - (invalid - saved);
        SDL_Log("Battle world audit: zone %u %s %s %s: %u places from %s squares (%u on water), %u unfit, %u invalid "
                "(%u saved by another place), %u on the game's background (%u of them from land), mean cost %.0f, %.2f objects left out a "
                "battle, %.1f ms a search (slowest %.1f); worst %.0f from square (%d, %d) facing %.0f",
                (unsigned)snapshot->encounter.zone, grounds[environment & 3], rules[rule], trainer ? "trainer" : "wild",
                (unsigned)spots, encounters ? "encounter" : "open", (unsigned)onWater, (unsigned)unfit,
                (unsigned)invalid, (unsigned)saved, (unsigned)(spots - standing), (unsigned)lostOnLand, standing ? cost / standing : 0,
                standing ? (double)hidden / standing : 0, spots ? milliseconds / spots : 0, slowest, worst.cost,
                (int)floorf(worstAt[0] / PC_BW_TILE), (int)floorf(worstAt[2] / PC_BW_TILE), worstAt[1]);
        if (invalid) {
            char line[512] = "";
            for (u32 fault = 0; fault < PC_BW_FAULT_COUNT; fault++)
                if (byFault[fault])
                    SDL_snprintf(line + SDL_strlen(line), sizeof(line) - SDL_strlen(line), " %s %u;",
                                 PcBwValidate_Name(fault), (unsigned)byFault[fault]);
            SDL_snprintf(line + SDL_strlen(line), sizeof(line) - SDL_strlen(line), " by Pokemon");
            for (u32 slot = 0; slot < layout.slotCount; slot++)
                SDL_snprintf(line + SDL_strlen(line), sizeof(line) - SDL_strlen(line), " %u", (unsigned)bySlot[slot]);
            SDL_snprintf(line + SDL_strlen(line), sizeof(line) - SDL_strlen(line), "; by camera");
            for (u32 eye = 0; eye < layout.eyeCount; eye++)
                if (byEye[eye])
                    SDL_snprintf(line + SDL_strlen(line), sizeof(line) - SDL_strlen(line), " %s %u",
                                 PcBwLayout_EyeName(&layout, eye, trainer), (unsigned)byEye[eye]);
            SDL_Log("Battle world audit: zone %u %s %s invalid:%s", (unsigned)snapshot->encounter.zone, rules[rule],
                    trainer ? "trainer" : "wild", line);
        }
    }
    PcBwSnapshot_Free(snapshot);
}

void PcBattleWorld_NewFrame(void) {
    scene.frameValid = false;
}

void PcBattleWorld_Begin(u32 rule, BOOL trainer) {
    PcBattleWorld_End();
    const char *value = SDL_getenv("POKEBW2_REAL_MAP_BATTLES");
    if (PcSettings_Get()->battleBackground || (value && !SDL_strcmp(value, "0")))
        return;
    scene.snapshot = PcBwCapture_Take(rule, trainer != FALSE);
    if (!scene.snapshot)
        return;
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
    frame->draws = scene.draws;
    frame->drawCount = scene.drawCount;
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
        }
    }
    if (light->fog) {
        SDL_memcpy(frame->fog, light->fogColor, sizeof(light->fogColor));
        frame->fog[3] = 1;
        frame->fogRange[0] = light->fogNear;
        frame->fogRange[1] = light->fogFar;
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
    // follows a lunge, a switch and a faint, shrinks under one that leaves the ground, and goes when the sprite does.
    // Original leaves the game's own.
    unsigned quality = ShadowQuality();
    if (quality >= 2 && BtlvEffect_GetWork()) {
        const PcBwLayout *layout = &scene.layout;
        BtlvMcss *sprites = BtlvEffect_GetMcss();
        for (int position = 0; position < BTLV_MCSS_POS_TRAINER && frame->shadowCount < 8; position++) {
            VecFx32 at;
            if (!sprites || !BtlvMcss_GetNativePos(sprites, position, &at))
                continue;
            float height = SDL_max(at.y / 4096.0f - layout->slots[0][1], 0.0f);
            float *shadow = frame->shadows[frame->shadowCount++];
            shadow[0] = at.x / 4096.0f;
            shadow[1] = layout->slots[0][1];
            shadow[2] = at.z / 4096.0f;
            shadow[3] = 1.35f / (1 + height * 0.25f);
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
