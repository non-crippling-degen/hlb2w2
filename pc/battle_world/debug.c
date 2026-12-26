// For developers. POKEBW2_BATTLE_WORLD_DEBUG=1 logs each battle's placement in full and draws a summary over the
// battle; POKEBW2_BATTLE_WORLD_DUMP=DIRECTORY also writes a picture of the map from above for each battle:
//   grid squares   grey floor, dark wall, blue water, green where encounters happen, black outside
//   yellow frames  the bounds of each building and prop; red frames, the ones left out of the battle
//   white lines    the edges of the map's chunks
//   cyan dots      the places the search liked best, brighter the cheaper
//   white cross    where the encounter was; magenta, each Pokémon; orange, the cameras and their views
#include "world.h"
#include "../ui_draw.h"
#include <SDL3/SDL.h>
#include <math.h>

static const char *const partNames[PC_BW_COST_COUNT] = { "tile",  "level", "between",  "sight",
                                                         "lens",  "room",  "distance", "turn" };
static bool Enabled(void) {
    static int enabled = -1;
    if (enabled < 0)
        enabled = SDL_getenv("POKEBW2_BATTLE_WORLD_DEBUG") != NULL || SDL_getenv("POKEBW2_BATTLE_WORLD_DUMP") != NULL;
    return enabled;
}

enum { PIXELS = 8 };
typedef struct {
    u8 *rgb;
    int width, height;
    const PcBwGrid *grid;
} Picture;

static void Dot(Picture *picture, float x, float z, int radius, u32 color) {
    int px = (int)((x - picture->grid->originX) / PC_BW_TILE * PIXELS);
    int pz = (int)((z - picture->grid->originZ) / PC_BW_TILE * PIXELS);
    for (int dz = -radius; dz <= radius; dz++)
        for (int dx = -radius; dx <= radius; dx++) {
            int ax = px + dx, az = pz + dz;
            if (ax < 0 || az < 0 || ax >= picture->width || az >= picture->height)
                continue;
            u8 *at = picture->rgb + (az * picture->width + ax) * 3;
            at[0] = (u8)(color >> 16);
            at[1] = (u8)(color >> 8);
            at[2] = (u8)color;
        }
}

static void Line(Picture *picture, float x0, float z0, float x1, float z1, u32 color) {
    int steps = (int)(SDL_max(fabsf(x1 - x0), fabsf(z1 - z0)) / PC_BW_TILE * PIXELS) + 1;
    for (int i = 0; i <= steps; i++)
        Dot(picture, x0 + (x1 - x0) * i / steps, z0 + (z1 - z0) * i / steps, 0, color);
}

static void Frame(Picture *picture, const float min[3], const float max[3], u32 color) {
    Line(picture, min[0], min[2], max[0], min[2], color);
    Line(picture, max[0], min[2], max[0], max[2], color);
    Line(picture, max[0], max[2], min[0], max[2], color);
    Line(picture, min[0], max[2], min[0], min[2], color);
}

static void Dump(const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place) {
    const char *directory = SDL_getenv("POKEBW2_BATTLE_WORLD_DUMP");
    const PcBwGrid *grid = &snapshot->grid;
    if (!directory || !grid->width)
        return;
    Picture picture = { NULL, grid->width * PIXELS, grid->depth * PIXELS, grid };
    picture.rgb = SDL_calloc((size_t)(picture.width * picture.height), 3);
    if (!picture.rgb)
        return;
    float low = 1e30f, high = -1e30f;
    for (int i = 0; i < grid->width * grid->depth; i++) {
        if ((grid->tiles[i] & PC_BW_TILE_KIND) == PC_BW_OUTSIDE)
            continue;
        low = fminf(low, grid->heights[i]);
        high = fmaxf(high, grid->heights[i]);
    }
    for (int row = 0; row < grid->depth; row++) {
        for (int column = 0; column < grid->width; column++) {
            u8 tile = grid->tiles[row * grid->width + column];
            // Higher ground is lighter
            float shade = high > low ? 0.6f + 0.4f * (grid->heights[row * grid->width + column] - low) / (high - low) : 1;
            u32 base = (tile & PC_BW_TILE_KIND) == PC_BW_OUTSIDE ? 0x000000
                       : (tile & PC_BW_TILE_KIND) == PC_BW_WALL  ? 0x403838
                       : (tile & PC_BW_TILE_KIND) == PC_BW_WATER ? 0x3060c0
                       : (tile & PC_BW_TILE_ENCOUNTER)           ? 0x40a040
                                                                 : 0x909090;
            u32 color = ((u32)(((base >> 16) & 255) * shade) << 16) | ((u32)(((base >> 8) & 255) * shade) << 8) |
                        (u32)((base & 255) * shade);
            for (int y = 0; y < PIXELS - 1; y++)
                for (int x = 0; x < PIXELS - 1; x++) {
                    u8 *at = picture.rgb + ((row * PIXELS + y) * picture.width + column * PIXELS + x) * 3;
                    at[0] = (u8)(color >> 16);
                    at[1] = (u8)(color >> 8);
                    at[2] = (u8)color;
                }
        }
    }
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        Frame(&picture, object->min, object->max,
              object->kind == PC_BW_TERRAIN ? 0xffffff : (object->flags & PC_BW_OBJECT_HIDDEN) ? 0xff2020 : 0xe0d020);
    }
    for (u32 i = place->triedCount; i > 0; i--) {
        u32 fade = 255 - (i - 1) * 180 / SDL_max(place->triedCount, 1u);
        Dot(&picture, place->tried[i - 1].x, place->tried[i - 1].z, 1, (fade << 8) | fade);
    }
    const float *player = snapshot->encounter.player;
    Line(&picture, player[0] - 10, player[2], player[0] + 10, player[2], 0xffffff);
    Line(&picture, player[0], player[2] - 10, player[0], player[2] + 10, 0xffffff);
    if (!place->unfit) {
        for (u32 slot = 0; slot < layout->slotCount; slot++) {
            float at[3];
            PcBwPlace_ToMap(layout, place, layout->slots[slot], at);
            Dot(&picture, at[0], at[2], 2, 0xff40ff);
        }
        for (u32 eye = 0; eye < layout->eyeCount; eye++) {
            float from[3], to[3];
            PcBwPlace_ToMap(layout, place, layout->eyes[eye][0], from);
            PcBwPlace_ToMap(layout, place, layout->eyes[eye][1], to);
            Dot(&picture, from[0], from[2], 2, 0xff9020);
            // The edges of what it sees, 18 degrees to each side, drawn out to five times its target's distance
            for (int side = -1; side <= 1; side += 2) {
                float dx = to[0] - from[0], dz = to[2] - from[2], c = cosf(side * 0.31f), s = sinf(side * 0.31f);
                Line(&picture, from[0], from[2], from[0] + (dx * c - dz * s) * 5, from[2] + (dx * s + dz * c) * 5,
                     0xff9020);
            }
        }
    }
    static unsigned number;
    char path[1024];
    SDL_snprintf(path, sizeof(path), "%s/battle-world-%03u-zone%u.ppm", directory, number++,
                 (unsigned)snapshot->encounter.zone);
    SDL_IOStream *file = SDL_IOFromFile(path, "wb");
    if (file) {
        SDL_IOprintf(file, "P6\n%d %d\n255\n", picture.width, picture.height);
        SDL_WriteIO(file, picture.rgb, (size_t)(picture.width * picture.height * 3));
        SDL_CloseIO(file);
    }
    SDL_free(picture.rgb);
}

// What stands near a battle, to tell what still is a picture (thin: its least width over the ground, whichever way it
// is measured) or hangs in the air
static void ListObjects(const PcBwSnapshot *snapshot, const PcBwPlacement *place) {
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        const float x = (object->min[0] + object->max[0]) / 2, z = (object->min[2] + object->max[2]) / 2;
        if (object->kind == PC_BW_TERRAIN || hypotf(x - place->x, z - place->z) > 16 * PC_BW_TILE)
            continue;
        float thin = 1e30f;
        for (int turn = 0; turn < 16; turn++) {
            const float c = cosf(turn * SDL_PI_F / 16), s = sinf(turn * SDL_PI_F / 16);
            float low = 1e30f, high = -1e30f;
            for (u32 v = object->firstVertex; v < object->firstVertex + object->vertexCount; v++) {
                const float along = snapshot->vertices[v].clip[0] * c + snapshot->vertices[v].clip[2] * s;
                low = fminf(low, along);
                high = fmaxf(high, along);
            }
            thin = fminf(thin, high - low);
        }
        SDL_Log("Battle world: near: %s %s model %u, (%.0f, %.0f, %.0f)-(%.0f, %.0f, %.0f), %u triangles, thin %.1f, over the "
                "ground %.1f%s%s",
                object->model >= PC_BW_PIECE ? "piece" : object->kind == PC_BW_ACTOR ? "actor" : "building",
                *object->name ? object->name : "-", (unsigned)object->model, object->min[0], object->min[1], object->min[2],
                object->max[0], object->max[1], object->max[2], (unsigned)(object->vertexCount / 3), thin,
                object->min[1] - PcBwGrid_Height(&snapshot->grid, x, z, object->min[1]),
                object->flags & PC_BW_OBJECT_ADDED ? ", made" : "", object->flags & PC_BW_OBJECT_HIDDEN ? ", left out" : "");
    }
}

void PcBwDebug_Report(const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place) {
    if (!Enabled() || !snapshot)
        return;
    const PcBwEncounter *encounter = &snapshot->encounter;
    SDL_Log("Battle world: encounter at (%.0f, %.0f, %.0f) square (%d, %d) facing %.0f deg; zone %u season %u "
            "period %u weather %u environment %u rule %u %s",
            encounter->player[0], encounter->player[1], encounter->player[2],
            (int)floorf(encounter->player[0] / PC_BW_TILE), (int)floorf(encounter->player[2] / PC_BW_TILE),
            encounter->facing * 57.29578f, (unsigned)encounter->zone, encounter->season, encounter->timeZone,
            encounter->weather, encounter->environment, encounter->rule, encounter->trainer ? "trainer" : "wild");
    SDL_Log("Battle world: placed at (%.0f, %.0f) square (%d, %d) facing %.1f deg, ground %.1f, foe lift %.2f, scale "
            "%.2f, cost %.1f%s%s",
            place->x, place->z, (int)floorf(place->x / PC_BW_TILE), (int)floorf(place->z / PC_BW_TILE),
            place->angle * 57.29578f, place->ground, place->foeLift, layout->scale, place->cost, place->unfit ? " UNFIT" : "",
            place->overridden ? " (by hand)" : "");
    char line[256] = "";
    for (int i = 0; i < PC_BW_COST_COUNT; i++)
        SDL_snprintf(line + SDL_strlen(line), sizeof(line) - SDL_strlen(line), " %s %.1f", partNames[i],
                     place->parts[i]);
    SDL_Log("Battle world: cost parts:%s", line);
    for (u32 i = 0; i < place->triedCount && i < 8; i++)
        SDL_Log("Battle world: candidate %u: (%.0f, %.0f) %.1f deg cost %.1f", (unsigned)i, place->tried[i].x,
                place->tried[i].z, place->tried[i].angle * 57.29578f, place->tried[i].cost);
    u32 hidden = 0, bytes = snapshot->vertexCapacity * sizeof(PcGxVertex) + PC_GX_TEX_BYTES + PC_GX_PLTT_BYTES;
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        if (object->flags & PC_BW_OBJECT_HIDDEN) {
            hidden++;
            SDL_Log("Battle world: left out: object %u (model %u) bounds (%.0f, %.0f, %.0f)-(%.0f, %.0f, %.0f)",
                    (unsigned)i, (unsigned)object->model, object->min[0], object->min[1], object->min[2],
                    object->max[0], object->max[1], object->max[2]);
        }
    }
    SDL_Log("Battle world: %u objects (%u left out), %u vertices, about %u KB held for the battle; textures and "
            "palettes are a copy of the game's at the encounter, drawn from buffers of their own",
            (unsigned)snapshot->objectCount, (unsigned)hidden, (unsigned)snapshot->vertexCount,
            (unsigned)(bytes / 1024));
    ListObjects(snapshot, place);
    Dump(snapshot, layout, place);
}

void PcBwDebug_Draw(const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place) {
    if (!SDL_getenv("POKEBW2_BATTLE_WORLD_DEBUG") || !snapshot || !PcUi_Started())
        return;
    char text[176];
    SDL_snprintf(text, sizeof(text), "zone %u  spot %d,%d  %.0f deg  scale %.2f  cost %.0f  %u obj  %u tri  cap %.1f ms  solve %.1f ms",
                 (unsigned)snapshot->encounter.zone, (int)floorf(place->x / PC_BW_TILE),
                 (int)floorf(place->z / PC_BW_TILE), place->angle * 57.29578f, layout->scale, place->cost,
                 (unsigned)snapshot->objectCount, (unsigned)(snapshot->vertexCount / 3), snapshot->captureMs,
                 place->solveMs);
    PcUi_Fill(8, 40, 760, 22, -0.69f, 0x000000, 0.6f);
    PcUi_FrontText(true);
    PcUi_Label(NULL, text, 14, 43, 760, 62, 0xffffff, 1);
    PcUi_FrontText(false);
}
