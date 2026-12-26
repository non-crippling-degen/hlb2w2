// Places fixed by hand: assets/battle_world/placements.tsv. A row names a zone, a rectangle of its grid squares
// (the player's square at the encounter must lie in it), and what to do there:
//   ZONE X0 Z0 X1 Z1 original            the game's own background, always
//   ZONE X0 Z0 X1 Z1 angle DEGREES       search as usual, but face this way (0 north, 90 west)
//   ZONE X0 Z0 X1 Z1 spot X Z DEGREES    stand the player's Pokémon on this square, facing this way
//   ZONE X0 Z0 X1 Z1 rock             a trainer's battle here bears ground before a passing view at any scale
// The first row that matches wins; # starts a comment.
#include "world.h"
#include <SDL3/SDL.h>
#include <math.h>

typedef struct {
    u32 zone;
    int x0, z0, x1, z1;
    PcBwOverride what;
} Row;
static Row *rows;
static u32 rowCount;
static bool loaded;

void PcBwOverride_Free(void) {
    SDL_free(rows);
    rows = NULL;
    rowCount = 0;
    loaded = false;
}

static void Load(void) {
    loaded = true;
    char path[1024];
    SDL_snprintf(path, sizeof(path), "%sassets/battle_world/placements.tsv", SDL_GetBasePath());
    char *text = SDL_LoadFile(path, NULL);
    for (char *line = text; line && *line;) {
        char *end = SDL_strchr(line, '\n');
        Row row = { .what = { .found = true } };
        char mode[16];
        float a = 0, b = 0, c = 0;
        int fields = *line == '#' ? 0
                                  : SDL_sscanf(line, "%u %d %d %d %d %15s %f %f %f", &row.zone, &row.x0, &row.z0, &row.x1,
                                               &row.z1, mode, &a, &b, &c);
        bool okay = fields >= 6;
        if (okay && !SDL_strcmp(mode, "original"))
            row.what.original = true;
        else if (okay && !SDL_strcmp(mode, "rock"))
            row.what = (PcBwOverride){ .bearsGround = true };
        else if (okay && !SDL_strcmp(mode, "angle") && fields >= 7) {
            row.what.hasAngle = true;
            row.what.angle = a * 3.14159265f / 180;
        } else if (okay && !SDL_strcmp(mode, "spot") && fields >= 9) {
            row.what.hasSpot = row.what.hasAngle = true;
            row.what.x = (a + 0.5f) * PC_BW_TILE;
            row.what.z = (b + 0.5f) * PC_BW_TILE;
            row.what.angle = c * 3.14159265f / 180;
        } else
            okay = false;
        if (okay) {
            Row *grown = SDL_realloc(rows, (rowCount + 1) * sizeof(*rows));
            if (!grown)
                break;
            rows = grown;
            rows[rowCount++] = row;
        }
        line = end ? end + 1 : NULL;
    }
    SDL_free(text);
}

PcBwOverride PcBwOverride_Find(const PcBwEncounter *encounter) {
    if (!loaded)
        Load();
    int x = (int)floorf(encounter->player[0] / PC_BW_TILE), z = (int)floorf(encounter->player[2] / PC_BW_TILE);
    for (u32 i = 0; i < rowCount; i++)
        if ((encounter->trainer || !rows[i].what.bearsGround) && rows[i].zone == encounter->zone && x >= rows[i].x0 && x <= rows[i].x1 && z >= rows[i].z0 && z <= rows[i].z1)
            return rows[i].what;
    return (PcBwOverride){ 0 };
}
