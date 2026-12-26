// Test aid (POKEBW2_TEST_BATTLE_AUDIT): how often a zone's battles would fall back to the game's own background, and why.
// The whole zone is gone through sixteen squares a side at a time, each with the chunks the game would have loaded
// round a player who stands there. In each, a battle is placed from a third of the encounter squares (a seventh of the open
// ones in a zone with none), facing one of the four ways, as a battle begun there would be, and judged by validate.c.
// 1 tries the single battles, wild and against a trainer, and the wild double ones of dark grass, 2 every rule, wild and
// against a trainer, 3 as 1 but from every encounter square, facing all four ways.
#include "world.h"
#include "field/field.h"
#include "field/field_g3d_mapper.h"
#include "field/field_internal.h"
#include "field/field_map.h"
#include "system/game_data.h"
#include "system/game_system.h"
#include <SDL3/SDL.h>
#include <math.h>

enum { CELL = 16, EXAMPLES = 4 };
typedef struct {
    // Placed; not shown; of those, by the search alone; another place taken than the search's own first
    u32 places, lost, unfit, moved;
    // Taken at each of PcBwScales
    u32 scales[PC_BW_SCALES];
    u32 faults[PC_BW_FAULT_COUNT];
    double cost, milliseconds, slowest, hidden;
    struct {
        int x, z, facing;
    } examples[EXAMPLES];
} Tally;

static void Place(PcBwSnapshot *snapshot, PcBwLayout *layout, int x, int z, int facing, Tally *tally) {
    PcBwPlacement place;
    PcBwVerdict first;
    u32 gone = 0, tries = 0;
    Uint64 start = SDL_GetPerformanceCounter();
    char why[640];
    bool stands = PcBwValidate_SettleScales(snapshot, layout, NULL, &place, &gone, &first, &tries, why, sizeof(why));
    double took = (double)(SDL_GetPerformanceCounter() - start) * 1000.0 / (double)SDL_GetPerformanceFrequency();
    for (u32 i = 0; i < snapshot->objectCount; i++)
        snapshot->objects[i].flags &= ~PC_BW_OBJECT_HIDDEN;
    PcBwRepair_Run(snapshot);
    tally->milliseconds += took;
    tally->slowest = SDL_max(tally->slowest, took);
    tally->places++;
    if (stands) {
        tally->cost += place.cost;
        tally->hidden += gone;
        tally->moved += tries > 1;
        for (u32 scale = 0; scale < PC_BW_SCALES; scale++)
            tally->scales[scale] += place.scale == PcBwScales[scale];
        return;
    }
    if (tally->lost < EXAMPLES) {
        tally->examples[tally->lost].x = x;
        tally->examples[tally->lost].z = z;
        tally->examples[tally->lost].facing = facing * 90;
    }
    tally->lost++;
    tally->unfit += !place.judged;
    // The commonest fault of what was refused stands for the place
    u32 most = 0;
    for (u32 fault = 1; fault < PC_BW_FAULT_COUNT; fault++)
        if (place.refused[fault] > place.refused[most])
            most = fault;
    tally->faults[most]++;
}

static void Report(u32 zone, const char *ground, const char *rule, bool trainer, const Tally *tally) {
    if (!tally->places)
        return;
    char why[256] = "", where[128] = "";
    for (u32 fault = 0; fault < PC_BW_FAULT_COUNT; fault++)
        if (tally->faults[fault])
            SDL_snprintf(why + SDL_strlen(why), sizeof(why) - SDL_strlen(why), " %s %u;", PcBwValidate_Name(fault),
                         (unsigned)tally->faults[fault]);
    for (u32 i = 0; i < SDL_min(tally->lost, EXAMPLES); i++)
        SDL_snprintf(where + SDL_strlen(where), sizeof(where) - SDL_strlen(where), " %d,%d,%d", tally->examples[i].x,
                     tally->examples[i].z, tally->examples[i].facing);
    u32 standing = tally->places - tally->lost;
    SDL_Log("Battle world audit: zone %u %s %s %s: %u places, %u on the game's background (%u found no place), %u moved to a "
            "later choice, %u/%u/%u at each scale, mean cost %.0f, %.2f objects left out, %.1f ms a battle (slowest %.1f);%s%s%s",
            (unsigned)zone, ground, rule, trainer ? "trainer" : "wild", (unsigned)tally->places, (unsigned)tally->lost,
            (unsigned)tally->unfit, (unsigned)tally->moved, (unsigned)tally->scales[0],
            (unsigned)tally->scales[1], (unsigned)tally->scales[2], standing ? tally->cost / standing : 0,
            standing ? tally->hidden / standing : 0, tally->milliseconds / tally->places, tally->slowest, why,
            tally->lost ? " at" : "", where);
}

void PcBattleWorld_Audit(void) {
    static const char *const rules[] = { "single", "double", "triple", "rotation" };
    static const char *const grounds[] = { "land", "water", "cave", "indoor" };
    Field *field = GSYS_GetField(g_GameSystem);
    FieldG3DMapper *mapper = Field_GetG3DMapper(field);
    MapMatrix *matrix = GetMapMatrixSystem(GSYS_GetGameData(g_GameSystem));
    const int how = SDL_atoi(SDL_getenv("POKEBW2_TEST_BATTLE_AUDIT"));
    const bool all = how == 2, every = how == 3;
    const u32 zone = Field_GetPlayerStateZoneID(field);
    const VecFx32 home = mapper->playerPos;
    static Tally tallies[2][8];
    SDL_zeroa(tallies);
    u8 environment = PC_BW_LAND;
    const int cells = mapper->chunkSpan / 4096 / (CELL * PC_BW_TILE);
    // A zone with no encounter square at all is gone through a second time for its open ones
    for (int open = 0; open < 2 && !tallies[0][0].places && !tallies[1][0].places; open++)
        for (int cell = 0; cell < matrix->width * cells * matrix->height * cells; cell++) {
            const int column = cell % (matrix->width * cells), row = cell / (matrix->width * cells);
            const int chunk = row / cells * matrix->width + column / cells;
            if (matrix->zoneIds[chunk] != zone || matrix->chunkIds[chunk] == FIELD_CHUNK_DAT_NONE)
                continue;
            const VecFx32 middle = { (column * CELL + CELL / 2) * PC_BW_TILE * FX32_ONE, home.y,
                                     (row * CELL + CELL / 2) * PC_BW_TILE * FX32_ONE };
            FieldG3DMapper_SetPlayerPos(mapper, &middle);
            FieldG3DMapper_UpdateSync(mapper);
            const float at[3] = { middle.x / 4096.0f, middle.y / 4096.0f, middle.z / 4096.0f };
            const char *why;
            PcBwSnapshot *snapshot = PcBwCapture_Take(PC_BW_SINGLE, false, at, &why);
            if (!snapshot)
                continue;
            environment = snapshot->encounter.environment;
            bool seaward[PC_BW_BEARINGS];
            float seaLevel;
            PcBwSea_Level(snapshot);
            PcBwRepair_Run(snapshot);
            PcBwSea_Extend(snapshot, seaward, &seaLevel);
            const PcBwGrid *grid = &snapshot->grid;
            for (int z = row * CELL; z < (row + 1) * CELL; z++)
                for (int x = column * CELL; x < (column + 1) * CELL; x++) {
                    PcBwEncounter *encounter = &snapshot->encounter;
                    const float place[3] = { (x + 0.5f) * PC_BW_TILE, 0, (z + 0.5f) * PC_BW_TILE };
                    const u8 tile = PcBwGrid_Tile(grid, place[0], place[2]), kind = tile & PC_BW_TILE_KIND;
                    if (every ? !(tile & PC_BW_TILE_ENCOUNTER) || kind == PC_BW_WALL : open ? kind != PC_BW_FLOOR || (x + z * 2) % 7
                             : !(tile & PC_BW_TILE_ENCOUNTER) || kind == PC_BW_WALL || (x + z * 2) % 3)
                        continue;
                    const bool water = kind == PC_BW_WATER;
                    SDL_memcpy(encounter->player, place, sizeof(place));
                    encounter->player[1] = PcBwGrid_Height(grid, place[0], place[2], at[1]);
                    encounter->environment = water ? PC_BW_SURF : environment == PC_BW_SURF ? PC_BW_LAND : environment;
                    for (u32 turn = 0; turn < (every ? 32 : 8); turn++) {
                        const u32 variant = turn & 7;
                        // Nothing on the water is met two at a time
                        if (!all && (variant > 2 || (water && variant == 2)))
                            continue;
                        const int facing = (x / 3 + z + turn / 8) & 3;
                        encounter->facing = facing * SDL_PI_F / 2;
                        PcBwLayout layout;
                        PcBwLayout_For(&layout, variant / 2, variant & 1);
                        encounter->rule = (u8)(variant / 2);
                        encounter->trainer = variant & 1;
                        layout.bearsGround = PcBwOverride_Find(encounter).bearsGround;
                        Place(snapshot, &layout, x, z, facing, &tallies[water][variant]);
                    }
                }
            PcBwSnapshot_Free(snapshot);
        }
    FieldG3DMapper_SetPlayerPos(mapper, &home);
    FieldG3DMapper_UpdateSync(mapper);
    for (u32 water = 0; water < 2; water++)
        for (u32 variant = 0; variant < 8; variant++)
            Report(zone, grounds[water ? PC_BW_SURF : environment & 3], rules[variant / 2], variant & 1, &tallies[water][variant]);
    SDL_Log("Battle world audit: zone %u done", (unsigned)zone);
}
