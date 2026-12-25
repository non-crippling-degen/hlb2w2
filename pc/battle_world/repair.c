// The field's camera looks down from the south, and the maps were modelled for it alone. A battle's low camera sees
// what it never did. Each repair is a row of the table below, and assets/battle_world/repairs.tsv adds rows by hand:
// lines of "MODEL RULE" (a building's number, then hide, single or double; # starts a comment).
#include "world.h"
#include <SDL3/SDL.h>

// Faces that were never modelled leave holes: draw every face from both sides, so a wall seen from behind shows its
// own picture instead of the sky through it.
static void BothSides(PcBwSnapshot *snapshot, PcBwObject *object) {
    for (u32 i = 0; i < object->vertexCount; i++)
        snapshot->vertices[object->firstVertex + i].polygon |= 0xc0;
}

static void Hide(PcBwSnapshot *snapshot, PcBwObject *object) {
    (void)snapshot;
    object->flags |= PC_BW_OBJECT_HIDDEN;
}

static void Keep(PcBwSnapshot *snapshot, PcBwObject *object) {
    (void)snapshot;
    (void)object;
}

typedef void Repair(PcBwSnapshot *snapshot, PcBwObject *object);
static const struct {
    const char *name;
    Repair *run;
} rules[] = { { "double", BothSides }, { "hide", Hide }, { "single", Keep } };

enum { BY_HAND_MAX = 256 };
static struct {
    u32 model;
    Repair *run;
} byHand[BY_HAND_MAX];
static u32 byHandCount;
static bool loaded;

static void Load(void) {
    loaded = true;
    char path[1024];
    SDL_snprintf(path, sizeof(path), "%sassets/battle_world/repairs.tsv", SDL_GetBasePath());
    char *text = SDL_LoadFile(path, NULL);
    for (char *line = text; line && *line && byHandCount < BY_HAND_MAX;) {
        char *end = SDL_strchr(line, '\n');
        unsigned model;
        char rule[16];
        if (*line != '#' && SDL_sscanf(line, "%u %15s", &model, rule) == 2) {
            for (u32 i = 0; i < SDL_arraysize(rules); i++) {
                if (!SDL_strcmp(rule, rules[i].name)) {
                    byHand[byHandCount].model = model;
                    byHand[byHandCount++].run = rules[i].run;
                }
            }
        }
        line = end ? end + 1 : NULL;
    }
    SDL_free(text);
}

void PcBwRepair_Run(PcBwSnapshot *snapshot) {
    if (!loaded)
        Load();
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        PcBwObject *object = &snapshot->objects[i];
        Repair *run = BothSides;
        for (u32 row = 0; object->kind == PC_BW_BUILDING && row < byHandCount; row++)
            if (byHand[row].model == object->model)
                run = byHand[row].run;
        run(snapshot, object);
    }
}
