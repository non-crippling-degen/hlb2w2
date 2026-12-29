// The field's camera looks down from the south, and the maps were modelled for it alone. A battle's low camera sees
// what it never did. assets/battle_world/repairs.tsv says what is done for each thing by its name, one to a line (# starts
// a comment); a thing without a line has its faces drawn from both sides and is otherwise as the field has it:
//   model NAME hide|single|double          leave a building out, or draw its faces from one side or from both
//   model|texture NAME BUILDER [AMOUNT [WITH...]]
//                                          make a body of it (rebuild.c): a building by its model's name, a piece of a
//                                          block's mesh by its texture's; WITH, the textures that go with it
#include "shapes.h"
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
// By the number of its builder (shapes.h)
static const char *const builders[] = { "tree", "fence", "boulder", "close", "stand", "stretch" };

enum { BY_HAND_MAX = 128 };
static struct {
    PcBwName model;
    Repair *run;
} byHand[BY_HAND_MAX];
static PcBwRule rebuilt[BY_HAND_MAX];
static u32 byHandCount, rebuiltCount;
static bool loaded;

// Of the tree by that name, whose own row stands before this one
static void ReadTiers(const char *line) {
    PcBwName name;
    char shape[16];
    PcBwTiers tiers = { 0 };
    int fields = SDL_sscanf(line, "tiers %16s %15s %f %f %f %f %f %f %f", name, shape, &tiers.top, &tiers.lip[0], &tiers.lip[1],
                            &tiers.lip[2], &tiers.lip[3], &tiers.lip[4], &tiers.lip[5]);
    tiers.pointed = fields > 1 && !SDL_strcmp(shape, "pointed");
    tiers.count = (u32)SDL_max(fields - 3, 0);
    for (u32 i = 0; i < rebuiltCount; i++)
        if (!SDL_strcmp(rebuilt[i].name, name))
            rebuilt[i].tiers = tiers;
}

static void ReadRow(const char *line) {
    if (!SDL_strncmp(line, "tiers ", 6)) {
        ReadTiers(line);
        return;
    }
    PcBwRule rule = { 0 };
    char kind[16], what[16];
    float amount = 0;
    if (SDL_sscanf(line, "%15s %16s %15s %f %16s %16s %16s %16s", kind, rule.name, what, &amount, rule.with[0], rule.with[1],
                   rule.with[2], rule.with[3]) < 3)
        return;
    rule.texture = !SDL_strcmp(kind, "texture");
    rule.amount = amount;
    for (u32 i = 0; i < SDL_arraysize(rules) && !rule.texture; i++)
        if (!SDL_strcmp(what, rules[i].name) && byHandCount < BY_HAND_MAX) {
            SDL_memcpy(byHand[byHandCount].model, rule.name, sizeof(rule.name));
            byHand[byHandCount++].run = rules[i].run;
        }
    for (u32 i = 0; i < SDL_arraysize(builders); i++)
        if (!SDL_strcmp(what, builders[i]) && rebuiltCount < BY_HAND_MAX) {
            rule.builder = (PcBwBuilder)i;
            rebuilt[rebuiltCount++] = rule;
        }
}

static void Load(void) {
    loaded = true;
    char path[1024];
    SDL_snprintf(path, sizeof(path), "%sassets/battle_world/repairs.tsv", SDL_GetBasePath());
    char *text = SDL_LoadFile(path, NULL);
    for (char *line = text; line && *line;) {
        char *end = SDL_strchr(line, '\n');
        if (end)
            *end = 0;
        if (*line != '#')
            ReadRow(line);
        line = end ? end + 1 : NULL;
    }
    SDL_free(text);
}

void PcBwRepair_Run(PcBwSnapshot *snapshot) {
    if (!loaded)
        Load();
    if (!snapshot->rebuilt) {
        PcBwRebuild_Ground(snapshot, rebuilt, rebuiltCount);
        PcBwRebuild_Run(snapshot, rebuilt, rebuiltCount);
        PcBwBacks_Run(snapshot);
    }
    snapshot->rebuilt = true;
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        PcBwObject *object = &snapshot->objects[i];
        Repair *run = BothSides;
        for (u32 row = 0; object->kind == PC_BW_BUILDING && object->model < PC_BW_PIECE && row < byHandCount; row++)
            if (!SDL_strcmp(byHand[row].model, object->name))
                run = byHand[row].run;
        run(snapshot, object);
    }
}
