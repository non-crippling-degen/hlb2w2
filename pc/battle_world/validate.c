// Whether a place can be shown. The search (placement.c) weighs what a place would show wrong and takes the
// cheapest; this judges the place it took, by its own tests, as the picture would be: every Pokémon on drawn ground
// of the right kind, no camera under the ground anywhere on its way or right behind something, the Pokémon in view of the command camera, and
// no view that is mostly nothing (past the edge of the loaded map, or through the sides a room was never given).
// It shares the grid and the triangle index with the search and none of its costs, so the audit can count what the
// search called fit and was not.
#include "world.h"
#include <SDL3/SDL.h>
#include <math.h>

static const char *const names[PC_BW_FAULT_COUNT] = { "in a wall",       "off the map", "wrong ground", "another level",
                                                      "no ground drawn", "out of sight", "camera buried", "lens blocked",
                                                      "empty view",      "index unavailable" };

const char *PcBwValidate_Name(u32 fault) {
    return fault < PC_BW_FAULT_COUNT ? names[fault] : "?";
}

// How far a level may differ before it is another level (placement.c's stepLimit)
static const float stepLimit = 20;
// How much of a view may show nothing: the view the commands are chosen in, and the views the camera passes through
// Under a roof the nothing is black; in the open it is sky past the edge of the loaded map, which a view can bear
// more of
static const float emptyCommand[2] = { 0.3f, 0.12f }, emptyPassing[2] = { 0.6f, 0.4f };

// How many of the lines through a view's lens (PcBwPlace_View) may meet something that stays
static const int blockedCommand = 2, blockedPassing = 4;

static bool GroundDrawn(PcBwIndex *index, const float at[3]) {
    static const float around[5][2] = { { 0, 0 }, { 4, 0 }, { -4, 0 }, { 0, 4 }, { 0, -4 } };
    for (int i = 0; i < 5; i++) {
        float above[3] = { at[0] + around[i][0], at[1] + 24, at[2] + around[i][1] };
        float below[3] = { above[0], at[1] - 24, above[2] };
        if (PcBwIndex_Crossed(index, above, below, NULL))
            return true;
    }
    return false;
}

// The share of a camera's view in which nothing is drawn. Out of doors the sky is something: only a line that
// would have met the ground counts. In a room or a cave there is no sky, and every empty line counts.
static float Empty(PcBwIndex *index, const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place,
                   const float eye[3], const float look[3]) {
    // The wide view is raised to clear the panels along the bottom (PcBattleUi_Projection), so it shows more below
    // what the camera looks at than above it
    static const float across[5] = { -0.55f, -0.275f, 0, 0.275f, 0.55f }, up[4] = { -0.42f, -0.28f, -0.14f, 0.1f };
    const float reach = 90;
    bool roofless = snapshot->encounter.environment == PC_BW_INDOOR || snapshot->encounter.environment == PC_BW_CAVE;
    float forward[3] = { look[0] - eye[0], look[1] - eye[1], look[2] - eye[2] };
    float length = sqrtf(forward[0] * forward[0] + forward[1] * forward[1] + forward[2] * forward[2]);
    float flat = sqrtf(forward[0] * forward[0] + forward[2] * forward[2]);
    if (length < 1e-3f || flat < 1e-3f)
        return 0;
    for (int i = 0; i < 3; i++)
        forward[i] /= length;
    float side[3] = { forward[2] * length / flat, 0, -forward[0] * length / flat };
    float rise[3] = { side[1] * forward[2] - side[2] * forward[1], side[2] * forward[0] - side[0] * forward[2],
                      side[0] * forward[1] - side[1] * forward[0] };
    if (rise[1] < 0)
        for (int i = 0; i < 3; i++)
            rise[i] = -rise[i];
    float from[3];
    PcBwPlace_ToMap(layout, place, eye, from);
    u32 lines = 0, empty = 0;
    for (int row = 0; row < 4; row++) {
        for (int column = 0; column < 5; column++) {
            float way[3], end[3], to[3];
            for (int i = 0; i < 3; i++)
                way[i] = forward[i] + across[column] * side[i] + up[row] * rise[i];
            float far = reach;
            if (!roofless) {
                // Where this line meets the level the battle stands on, if it does within reach
                float ground = layout->slots[0][1];
                if (way[1] > -0.02f || (eye[1] - ground) / -way[1] > reach)
                    continue;
                far = (eye[1] - ground) / -way[1] + 6;
            }
            for (int i = 0; i < 3; i++)
                end[i] = eye[i] + way[i] * far;
            PcBwPlace_ToMap(layout, place, end, to);
            lines++;
            if (!PcBwIndex_Crossed(index, from, to, NULL))
                empty++;
        }
    }
    return lines ? (float)empty / lines : 0;
}

static u32 Judge(const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place,
                 PcBwVerdict *verdict, PcBwIndex *index) {
    SDL_zerop(verdict);
    const PcBwGrid *grid = &snapshot->grid;
    if (!index) {
        verdict->faults = 1u << PC_BW_FAULT_INDEX;
        return verdict->faults;
    }
    PcBwIndex_SkipBlank(index, true);
    bool water = snapshot->encounter.environment == PC_BW_SURF;
    bool rotation = snapshot->encounter.rule == PC_BW_ROTATION;
    bool roofless = snapshot->encounter.environment == PC_BW_INDOOR || snapshot->encounter.environment == PC_BW_CAVE;
    PcBwView command, turns;
    float sideGround[2] = { place->ground, place->ground + place->foeLift / layout->scale };
    PcBwPlace_View(layout, place, 0, &command);
    if (rotation)
        PcBwPlace_View(layout, place, PC_BW_EYE_TURNS, &turns);
    for (u32 slot = 0; slot < layout->slotCount; slot++) {
        float at[3];
        bool foe = slot >= layout->ownCount;
        PcBwPlace_ToMap(layout, place, layout->slots[slot], at);
        u8 kind = PcBwGrid_Tile(grid, at[0], at[2]) & PC_BW_TILE_KIND;
        u32 faults = 0;
        if (kind == PC_BW_WALL)
            faults |= 1u << PC_BW_FAULT_SLOT_WALL;
        else if (kind == PC_BW_OUTSIDE)
            faults |= 1u << PC_BW_FAULT_SLOT_OFF_MAP;
        else if ((kind == PC_BW_WATER) != water)
            faults |= 1u << PC_BW_FAULT_SLOT_GROUND;
        float ground = PcBwGrid_Height(grid, at[0], at[2], sideGround[foe]);
        if (fabsf(ground - sideGround[foe]) > stepLimit)
            faults |= 1u << PC_BW_FAULT_SLOT_LEVEL;
        float feet[3] = { at[0], ground, at[2] };
        if (!GroundDrawn(index, feet))
            faults |= 1u << PC_BW_FAULT_SLOT_FLOOR;
        // On water the surface itself lies over the height the grid gives
        if (!water) {
            float middle[3] = { layout->slots[slot][0],
                                layout->slots[slot][1] + layout->bodyHeight / 2 + (foe ? place->foeLift : 0),
                                layout->slots[slot][2] },
                  to[3];
            u32 hit;
            PcBwPlace_ToMap(layout, place, middle, to);
            // Of the foe's two that wait their turn in a rotation battle one is outside the command view, and its
            // turns are played in a view of the two leads
            bool lead = slot == 0 || slot == layout->ownCount;
            bool unseen = (!rotation || lead || !foe) && PcBwIndex_Crossed(index, command.from, to, &hit) &&
                          snapshot->objects[hit].kind == PC_BW_TERRAIN;
            unseen |= rotation && lead && PcBwIndex_Crossed(index, turns.from, to, &hit) &&
                      snapshot->objects[hit].kind == PC_BW_TERRAIN;
            if (unseen)
                faults |= 1u << PC_BW_FAULT_SLOT_UNSEEN;
        }
        verdict->slots[slot] = faults;
        verdict->faults |= faults;
    }
    for (u32 eye = 0; eye < layout->eyeCount; eye++) {
        float from[3] = { layout->eyes[eye][0][0], layout->eyes[eye][0][1], layout->eyes[eye][0][2] };
        float look[3] = { layout->eyes[eye][1][0], layout->eyes[eye][1][1], layout->eyes[eye][1][2] };
        // A view of the foe's side stands on the foe's ground
        if (look[2] < -4) {
            from[1] += place->foeLift;
            look[1] += place->foeLift;
        }
        float at[3];
        PcBwPlace_ToMap(layout, place, from, at);
        u32 faults = 0;
        if ((PcBwGrid_Tile(grid, at[0], at[2]) & PC_BW_TILE_KIND) != PC_BW_OUTSIDE &&
            at[1] < PcBwGrid_Height(grid, at[0], at[2], place->ground) + 1 / layout->scale)
            faults |= 1u << PC_BW_FAULT_EYE_BURIED;
        bool held = eye == 0 || eye == PC_BW_EYE_TURNS;
        PcBwView view;
        PcBwPlace_View(layout, place, eye, &view);
        int blocked = 0;
        for (int ray = 0; ray < PC_BW_LENS_RAYS; ray++)
            blocked += PcBwIndex_Crossed(index, view.from, view.nearPoint[ray], NULL);
        if (blocked > (held ? blockedCommand : blockedPassing))
            faults |= 1u << PC_BW_FAULT_EYE_BLOCKED;
        verdict->empty[eye] = Empty(index, snapshot, layout, place, from, look);
        if (verdict->empty[eye] > (held ? emptyCommand : emptyPassing)[roofless])
            faults |= 1u << PC_BW_FAULT_VOID;
        verdict->eyes[eye] = faults;
        verdict->faults |= faults;
    }
    return verdict->faults;
}

u32 PcBwValidate_Run(const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place,
                     PcBwVerdict *verdict) {
    PcBwVerdict local;
    PcBwIndex *index = PcBwIndex_Create(snapshot);
    u32 faults = Judge(snapshot, layout, place, verdict ? verdict : &local, index);
    if (index)
        PcBwIndex_Destroy(index);
    return faults;
}

static void ShowAll(PcBwSnapshot *snapshot) {
    for (u32 i = 0; i < snapshot->objectCount; i++)
        snapshot->objects[i].flags &= ~PC_BW_OBJECT_HIDDEN;
    PcBwRepair_Run(snapshot);
}

// Hidden flags are read at query time. One index serves both visibility and validation.
bool PcBwValidate_Reuse(PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place,
                        u32 *hidden, PcBwVerdict *verdict) {
    PcBwIndex *index = PcBwIndex_Create(snapshot);
    *hidden = index ? PcBwVisibility_Clear(snapshot, layout, place, index) : 0;
    u32 faults = Judge(snapshot, layout, place, verdict, index);
    if (!index)
        return false;
    PcBwIndex_Destroy(index);
    if (!faults || place->overridden)
        return true;
    ShowAll(snapshot);
    *hidden = 0;
    return false;
}

bool PcBwValidate_Settle(PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwOverride *fixed,
                         PcBwPlacement *place, u32 *hidden, PcBwVerdict *first, u32 *tries) {
    enum { ALTERNATES = 6 };
    PcBwPlacement found;
    PcBwVerdict verdict;
    u32 gone = 0, judged = 0;
    PcBwPlace_Solve(snapshot, layout, fixed, &found);
    *place = found;
    if (first)
        SDL_zerop(first);
    if (hidden)
        *hidden = 0;
    if (tries)
        *tries = 0;
    if (found.unfit)
        return false;
    for (u32 next = 0; judged <= ALTERNATES; judged++) {
        bool accepted = PcBwValidate_Reuse(snapshot, layout, place, &gone, &verdict);
        if (first && !judged)
            *first = verdict;
        if (accepted) {
            if (hidden)
                *hidden = gone;
            if (tries)
                *tries = judged + 1;
            return true;
        }
        if (verdict.faults & (1u << PC_BW_FAULT_INDEX)) {
            judged++;
            break;
        }
        // The next best of what the search tried that has no hard fault of its own. The first of the list is the
        // place just judged.
        bool another = false;
        for (next = SDL_max(next, 1u); next < found.triedCount && !another; next++) {
            PcBwPlacement tried = { .x = found.tried[next].x, .z = found.tried[next].z, .angle = found.tried[next].angle };
            PcBwPlace_Evaluate(snapshot, layout, &tried);
            if (tried.hard)
                continue;
            double solveMs = place->solveMs;
            *place = tried;
            place->searched = found.searched;
            place->triedCount = found.triedCount;
            place->solveMs = solveMs;
            SDL_memcpy(place->tried, found.tried, sizeof(found.tried));
            another = true;
        }
        if (!another) {
            judged++;
            break;
        }
    }
    *place = found;
    place->unfit = true;
    if (tries)
        *tries = judged;
    return false;
}
