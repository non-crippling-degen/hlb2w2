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
    double placeMs;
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

// The battle view's own places (btlv_mcss.c's default positions) and cameras (btlv_camera.c), in battle units
static void Layout(PcBwLayout *layout, u32 rule, bool trainer) {
    static const float single[2][3] = { { 0.5f, 0.4f, 7 }, { 0.3f, 0.4f, -10 } };
    static const float doubles[4][3] = { { -1.6875f, 0.4f, 6.375f }, { 2.5f, 0.4f, 7.625f },
                                         { 2.425f, 0.4f, -10.375f }, { -2.2f, 0.4f, -11.5625f } };
    static const float triple[6][3] = { { -4, 0.4f, 7 },       { 0.75f, 0.4f, 4.75f }, { 5.1875f, 0.4f, 6.1875f },
                                        { 4.5f, 0.4f, -12 },   { 0.7375f, 0.4f, -9 },  { -4.3875f, 0.4f, -12 } };
    static const float rotation[6][3] = { { 0, 0.4f, 7 },  { -4.33f, 0.4f, 14.5f },  { 4.33f, 0.4f, 14.5f },
                                          { 0, 0.4f, -8 }, { 4.33f, 0.4f, -15.5f }, { -4.33f, 0.4f, -15.5f } };
    const float(*slots)[3] = rule == PC_BW_DOUBLE ? doubles : rule == PC_BW_TRIPLE ? triple : rule == PC_BW_ROTATION ? rotation : single;
    SDL_zerop(layout);
    layout->slotCount = rule == PC_BW_SINGLE ? 2 : rule == PC_BW_DOUBLE ? 4 : 6;
    layout->ownCount = layout->slotCount / 2;
    SDL_memcpy(layout->slots, slots, layout->slotCount * sizeof(layout->slots[0]));
    // Eidos's measure for Black and White, whose maps and battle view these are: 0.18 battle units to a map unit,
    // which makes a grid square 2.88 wide and puts the two sides of a single battle six squares apart.
    layout->scale = 0.18f;
    const char *scale = SDL_getenv("POKEBW2_BATTLE_WORLD_SCALE");
    if (scale && SDL_atof(scale) > 0.01)
        layout->scale = (float)SDL_atof(scale);
    // The camera's way, read from the game's camera through whole battles (POKEBW2_BATTLE_WORLD_CAMERA=1): the
    // command view; the view the opening pulls back to; where the opening starts, beside the wild Pokémon or before
    // the trainer, who stands behind the foe's line; the close-up of the foe that moves use; and the views halfway
    // along the opening's two legs.
    static const float command[2][3] = { { 6.7f, 6.7f, 17.3f }, { 0, 2.6f, 0 } };
    static const float pulledBack[2][3] = { { 16.7f, 7.7f, 33.3f }, { 6, 4.6f, 16 } };
    static const float wildStart[2][3] = { { 16.8f, 7.2f, -2.9f }, { -0.1f, 2.9f, -10.4f } };
    static const float trainerStart[2][3] = { { 10.8f, 5.5f, -24.2f }, { 0.3f, 3.5f, -24.8f } };
    static const float foeZoom[2][3] = { { 6.6f, 6.9f, 6.9f }, { -0.1f, 2.9f, -10.4f } };
    const float(*start)[3] = trainer ? trainerStart : wildStart;
    SDL_memcpy(layout->eyes[0], command, sizeof(command));
    SDL_memcpy(layout->eyes[1], pulledBack, sizeof(pulledBack));
    SDL_memcpy(layout->eyes[2], start, sizeof(command));
    SDL_memcpy(layout->eyes[3], foeZoom, sizeof(foeZoom));
    for (int end = 0; end < 2; end++)
        for (int i = 0; i < 3; i++) {
            layout->eyes[4][end][i] = (start[end][i] + pulledBack[end][i]) / 2;
            layout->eyes[5][end][i] = (pulledBack[end][i] + command[end][i]) / 2;
        }
    static const float weights[6] = { 1, 0.8f, 0.8f, 0.6f, 0.35f, 0.5f };
    SDL_memcpy(layout->eyeWeights, weights, sizeof(weights));
    layout->eyeCount = 6;
    layout->bodyHeight = 3.2f;
    layout->bodyHalfWidth = 1.5f;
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
    float ownZ = layout->slots[0][2], foeZ = layout->slots[layout->ownCount][2];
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
                    float along = SDL_clamp((ownZ - out->clip[2]) / (ownZ - foeZ), 0.0f, 1.0f);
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

static int SDLCALL Work(void *unused) {
    (void)unused;
    Uint64 start = SDL_GetPerformanceCounter();
    PcBwSnapshot *snapshot = scene.snapshot;
    PcBwRepair_Run(snapshot);
    PcBwOverride fixed = PcBwOverride_Find(&snapshot->encounter);
    bool cached = false;
    for (u32 i = 0; i < CACHE && !cached; i++) {
        if (cache[i].used && SameEncounter(&cache[i].encounter, &snapshot->encounter)) {
            scene.place = cache[i].place;
            cache[i].used = ++cacheClock;
            cached = true;
        }
    }
    if (fixed.found && fixed.original) {
        SDL_zero(scene.place);
        scene.place.unfit = scene.place.overridden = true;
    } else if (cached) {
        cacheHits++;
    } else {
        cacheMisses++;
        PcBwPlace_Solve(snapshot, &scene.layout, &fixed, &scene.place);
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
        scene.hidden = PcBwVisibility_Decide(snapshot, &scene.layout, &scene.place);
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
}

void PcBattleWorld_Audit(void) {
    PcBwSnapshot *snapshot = PcBwCapture_Take(PC_BW_SINGLE, false);
    if (!snapshot)
        return;
    PcBwRepair_Run(snapshot);
    const PcBwGrid *grid = &snapshot->grid;
    u32 encounters = 0;
    for (int i = 0; i < grid->width * grid->depth; i++)
        encounters += (grid->tiles[i] & PC_BW_TILE_ENCOUNTER) != 0;
    int step = encounters ? 2 : 4;
    for (u32 rule = PC_BW_SINGLE; rule <= PC_BW_DOUBLE; rule++) {
        PcBwLayout layout;
        Layout(&layout, rule, false);
        u32 spots = 0, unfit = 0, hidden = 0;
        double cost = 0, milliseconds = 0;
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
                    snapshot->encounter.environment = water ? PC_BW_SURF : PC_BW_LAND;
                    snapshot->encounter.rule = (u8)rule;
                    PcBwPlacement place;
                    PcBwPlace_Solve(snapshot, &layout, NULL, &place);
                    spots++;
                    milliseconds += place.solveMs;
                    if (place.unfit) {
                        unfit++;
                        continue;
                    }
                    cost += place.cost;
                    hidden += PcBwVisibility_Decide(snapshot, &layout, &place);
                    for (u32 i = 0; i < snapshot->objectCount; i++)
                        snapshot->objects[i].flags &= ~PC_BW_OBJECT_HIDDEN;
                    PcBwRepair_Run(snapshot);
                    if (place.cost > worst.cost) {
                        worst = place;
                        SDL_memcpy(worstAt, snapshot->encounter.player, sizeof(worstAt));
                        worstAt[1] = snapshot->encounter.facing * 57.29578f;
                    }
                }
            }
        }
        SDL_Log("Battle world audit: zone %u %s: %u places from %s squares, %u unfit, mean cost %.0f, %.2f objects left "
                "out a battle, %.1f ms a search; worst %.0f from square (%d, %d) facing %.0f",
                (unsigned)snapshot->encounter.zone, rule ? "double" : "single", (unsigned)spots,
                encounters ? "encounter" : "open", (unsigned)unfit, spots > unfit ? cost / (spots - unfit) : 0,
                spots > unfit ? (double)hidden / (spots - unfit) : 0, spots ? milliseconds / spots : 0, worst.cost,
                (int)floorf(worstAt[0] / PC_BW_TILE), (int)floorf(worstAt[2] / PC_BW_TILE), worstAt[1]);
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
