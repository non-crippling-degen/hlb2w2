// Whether a place can be shown. The search (placement.c) weighs what a place would show wrong and takes the
// cheapest; this judges the place it took, by its own tests, as the picture would be: every Pokémon on drawn ground
// of the right kind, no camera under the ground anywhere on its way or right behind something, the Pokémon in view of the command camera, and
// no view that is mostly nothing (past the edge of the loaded map, or through the sides a room was never given).
// It shares the grid and the triangle index with the search and none of its costs, so the audit can count what the
// search called fit and was not.
#include "shapes.h"
#include <SDL3/SDL.h>
#include <math.h>

static const char *const names[PC_BW_FAULT_COUNT] = { "in a wall",       "off the map", "wrong ground", "another level",
                                                      "no ground drawn", "out of sight", "camera buried", "lens blocked",
                                                      "empty view",      "view hidden",  "index unavailable" };

const char *PcBwValidate_Name(u32 fault) {
    return fault < PC_BW_FAULT_COUNT ? names[fault] : "?";
}

void PcBwValidate_Reason(const PcBwPlacement *place, char *text, size_t size) {
    if (place->judged)
        SDL_snprintf(text, size, "none of the %u places judged could be shown (", (unsigned)place->judged);
    else if (place->searched)
        SDL_snprintf(text, size, "none of the %u places searched holds the battle (", (unsigned)place->searched);
    else {
        SDL_strlcpy(text, "no open ground near", size);
        return;
    }
    bool said[PC_BW_FAULT_COUNT] = { false };
    for (int n = 0;; n++) {
        u32 most = PC_BW_FAULT_COUNT;
        for (u32 fault = 0; fault < PC_BW_FAULT_COUNT; fault++)
            if (!said[fault] && place->refused[fault] && (most == PC_BW_FAULT_COUNT || place->refused[fault] > place->refused[most]))
                most = fault;
        size_t length = SDL_strlen(text);
        if (most == PC_BW_FAULT_COUNT) {
            SDL_strlcat(text, ")", size);
            return;
        }
        said[most] = true;
        SDL_snprintf(text + length, size - length, "%s%s %u", n ? ", " : "", names[most], (unsigned)place->refused[most]);
    }
}

// How far a level may differ before it is another level (placement.c's stepLimit)
static const float stepLimit = 20;
// How much of a view may show nothing: the view the commands are chosen in, and the views the camera passes through
// Under a roof the nothing is black; in the open it is sky past the edge of the loaded map, which a view can bear
// more of
static const float emptyCommand[2] = { 0.3f, 0.12f }, emptyPassing[2] = { 0.6f, 0.4f };

// A command view with more black than this is taken only when none of so many places that can be shown has less
static const float darkCommand = 0.1f;
enum { DARK_TRIES = 8 };

// How many of the lines through a view's lens (PcBwPlace_View) may meet something that stays
static const int blockedCommand = 2, blockedPassing = 4;

// How much of a view that is held may be taken up by the ground's walls: a bank or a shelf at the picture's side is scenery, and
// what takes up over half of it hides the scene. A wall right at the lens is no more than a blank surface, and may take up less
static const float walledMost = 0.5f, blankMost = 0.3f;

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
            if (!roofless) {
                // Only a line that comes down to the level the battle stands on within reach: past that it may still
                // meet lower ground, over a ledge
                float ground = layout->slots[0][1];
                if (way[1] > -0.02f || (eye[1] - ground) / -way[1] > reach)
                    continue;
            }
            for (int i = 0; i < 3; i++)
                end[i] = eye[i] + way[i] * reach;
            PcBwPlace_ToMap(layout, place, end, to);
            lines++;
            if (!PcBwIndex_Crossed(index, from, to, NULL))
                empty++;
        }
    }
    return lines ? (float)empty / lines : 0;
}

// Whether the ground's walls, not two thirds of the way to the nearest Pokémon, take up too much of a held view: the command view
// or the one the player's Pokémon is sent out in. No line to a Pokémon meets a bank or a stair's flank there, and it still hides
// the scene. A thing that stands so near is scenery, or goes (visibility.c).
static bool Walled(PcBwIndex *index, const PcBwLayout *layout, const PcBwPlacement *place) {
    enum { COLUMNS = 8, ROWS = 5 };
    // How far these are looked for, as shares of the way to that Pokémon, and how high over the ground
    const float near = 0.62f, lens = 0.2f, over = PC_BW_TILE;
    for (u32 eye = 0; eye < 2; eye++) {
        PcBwView view;
        float lead[3], forward[3], length = 0, toLead = 0;
        PcBwPlace_View(layout, place, eye, &view);
        PcBwPlace_BodyPoint(layout, place, 0, 0, lead);
        for (int i = 0; i < 3; i++) {
            forward[i] = view.target[i] - view.from[i];
            length += forward[i] * forward[i];
        }
        length = sqrtf(length);
        for (int i = 0; i < 3; i++) {
            forward[i] /= length;
            toLead += forward[i] * (lead[i] - view.from[i]);
        }
        const float flat = fmaxf(sqrtf(forward[0] * forward[0] + forward[2] * forward[2]), 0.01f);
        const float side[3] = { forward[2] / flat, 0, -forward[0] / flat };
        const float rise[3] = { -forward[1] * forward[0] / flat, flat, -forward[1] * forward[2] / flat };
        u32 met = 0, blank = 0;
        for (int line = 0; line < COLUMNS * ROWS; line++) {
            const float across = ((line % COLUMNS + 0.5f) / COLUMNS * 2 - 1) * 0.58f, up = 0.2f - (line / COLUMNS + 0.5f) / ROWS * 0.5f;
            float way[3], to[3], close[3], reach = toLead * near;
            for (int i = 0; i < 3; i++)
                way[i] = forward[i] + across * side[i] + up * rise[i];
            // The ground itself is seen from no nearer than it lies
            if (way[1] < 0)
                reach = fminf(reach, fmaxf(view.from[1] - place->ground - over, 0) / -way[1]);
            for (int i = 0; i < 3; i++) {
                to[i] = view.from[i] + way[i] * reach;
                close[i] = view.from[i] + way[i] * fminf(reach, toLead * lens);
            }
            if (!PcBwIndex_Crossed(index, view.from, to, NULL))
                continue;
            met++;
            blank += PcBwIndex_Crossed(index, view.from, close, NULL);
            if (met > walledMost * COLUMNS * ROWS || blank > blankMost * COLUMNS * ROWS)
                return true;
        }
    }
    return false;
}

// Whether the ground alone blocks the lens of a view: no matter what goes, such a place cannot be shown
static bool Grounded(PcBwIndex *index, const PcBwLayout *layout, const PcBwPlacement *place) {
    for (u32 eye = 0; eye < layout->eyeCount; eye++) {
        PcBwView view;
        PcBwPlace_View(layout, place, eye, &view);
        int blocked = 0;
        for (int ray = 0; ray < PC_BW_LENS_RAYS; ray++)
            blocked += PcBwIndex_Crossed(index, view.from, view.nearPoint[ray], NULL);
        if (blocked > (eye == 0 || eye == PC_BW_EYE_TURNS ? blockedCommand : blockedPassing))
            return true;
    }
    return false;
}

// Whether the ground, which cannot go, stands between a camera and what it is there to show: the two leads for the view
// the Pokémon are sent out in and for the waiting camera, what it looks at for the opening's start and the close-up of the foe
static bool Hides(PcBwIndex *index, const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place,
                  u32 eye, const PcBwView *view) {
    float to[2][3];
    const bool leads = eye == 1 || eye >= layout->eyeCount;
    u32 count = leads ? 2 : eye == 2 || eye == 3 ? 1 : 0, hit;
    PcBwPlace_BodyPoint(layout, place, 0, 1, to[0]);
    PcBwPlace_BodyPoint(layout, place, layout->ownCount, 1, to[1]);
    if (!leads)
        SDL_memcpy(to[0], view->target, sizeof(to[0]));
    for (u32 i = 0; i < count; i++)
        if (PcBwIndex_Crossed(index, view->from, to[i], &hit) && snapshot->objects[hit].kind == PC_BW_TERRAIN)
            return true;
    return false;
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
        if (Hides(index, snapshot, layout, place, eye, &view))
            faults |= 1u << PC_BW_FAULT_VIEW_HIDDEN;
        verdict->empty[eye] = Empty(index, snapshot, layout, place, from, look);
        if (verdict->empty[eye] > (held ? emptyCommand : emptyPassing)[roofless])
            faults |= 1u << PC_BW_FAULT_VOID;
        if (!eye && roofless) {
            PcBwIndex_SkipBlack(index, true);
            verdict->dark = Empty(index, snapshot, layout, place, from, look);
            PcBwIndex_SkipBlack(index, false);
        }
        verdict->eyes[eye] = faults;
        verdict->faults |= faults;
    }
    PcBwIndex_OnlyTerrain(index, true);
    if (Walled(index, layout, place))
        verdict->faults |= 1u << PC_BW_FAULT_EYE_BLOCKED;
    PcBwIndex_OnlyTerrain(index, false);
    // Where a larger scale is needed the walls are near, and the waiting camera would slide behind one: wherever it
    // turns back it has to see both leads past the ground
    for (u32 eye = layout->eyeCount; eye < layout->eyeCount + layout->driftCount && PcBwLayout_Larger(layout); eye++) {
        PcBwView view;
        PcBwPlace_View(layout, place, eye, &view);
        u32 hit;
        int blocked = 0;
        for (int ray = 0; ray < PC_BW_LENS_RAYS; ray++)
            blocked += PcBwIndex_Crossed(index, view.from, view.nearPoint[ray], &hit) &&
                       snapshot->objects[hit].kind == PC_BW_TERRAIN;
        if (blocked > blockedCommand || Hides(index, snapshot, layout, place, eye, &view))
            verdict->faults |= 1u << PC_BW_FAULT_VIEW_HIDDEN;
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

// What is borne for want of better. A larger scale than the battle's own is no reason to bear anything: a view that ground
// hides there has rock across the lens for much of the battle (Reversal Mountain's ledges), and the game's own background
// is the better picture.
static u32 Borne(const PcBwLayout *layout) {
    return layout->scaleFixed || layout->bearsGround || !PcBwLayout_Larger(layout) ? 1u << PC_BW_FAULT_VIEW_HIDDEN : 0;
}

// Whether a place can be shown; verdict->faults then has nothing worse than PC_BW_FAULT_VIEW_HIDDEN.
// Hidden flags are read at query time. One index serves the search's costs, visibility and validation.
static bool Shown(PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place, PcBwIndex *index,
                  u32 *hidden, PcBwVerdict *verdict) {
    if (index)
        PcBwIndex_SkipBlank(index, false);
    *hidden = index ? PcBwVisibility_Clear(snapshot, layout, place, index) : 0;
    u32 faults = Judge(snapshot, layout, place, verdict, index);
    if (index && (!(faults & ~Borne(layout)) || place->overridden))
        return true;
    ShowAll(snapshot);
    *hidden = 0;
    return false;
}

// Stands a flat picture that leans back toward the field's camera, a log in a marsh or a stump, upright and turned to the
// command view: from any other side it would lie on the air. Its texels become square, its foot stays where it is.
static void FaceBattle(PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place) {
    PcBwView view;
    PcBwPlace_View(layout, place, 0, &view);
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        PcBwObject *object = &snapshot->objects[i];
        if (object->kind != PC_BW_BUILDING || object->flags & (PC_BW_OBJECT_HIDDEN | PC_BW_OBJECT_ADDED) || object->vertexCount != 6)
            continue;
        PcGxVertex *v = &snapshot->vertices[object->firstVertex];
        PcBwCard card, other;
        if (!PcBwCard_Read(v, &card) || !PcBwCard_Read(v + 3, &other))
            continue;
        const float texel = hypotf(card.across[0], card.across[2]), back = hypotf(card.down[0], card.down[2]);
        float apart = 0;
        for (int axis = 0; axis < 3; axis++)
            apart += fabsf(card.across[axis] - other.across[axis]) + fabsf(card.down[axis] - other.down[axis]);
        // Level along its foot, and leaning by more than a sixth of a right angle and less than five
        if (apart > 0.01f || fabsf(card.across[1]) > 0.05f * texel || back < -0.27f * card.down[1] || back > -3.7f * card.down[1])
            continue;
        // The lowest row with something in it; a picture without a clear edge is a slope or a roof
        const int left = (int)fminf(card.from[0], other.from[0]), right = (int)fmaxf(card.to[0], other.to[0]);
        const int top = (int)fminf(card.from[1], other.from[1]);
        int row = (int)fmaxf(card.to[1], other.to[1]) - 1, clear = 0;
        for (int y = top; y <= row; y++)
            clear += PcBwTexels_Alpha(snapshot, v->texture, left, y) < 128;
        for (bool found = false; !found && row > top; row -= !found)
            for (int x = left; x < right && !found; x++)
                found = PcBwTexels_Alpha(snapshot, v->texture, x, row) >= 128;
        if (clear * 2 < (int)fmaxf(card.to[1], other.to[1]) - top)
            continue;
        const float middle = (left + right) / 2.0f, foot = (float)row + 1;
        float at[3];
        PcBwCard_At(&card, middle, foot, at);
        float across[2] = { view.from[2] - at[2], at[0] - view.from[0] };
        const float length = fmaxf(hypotf(across[0], across[1]), 0.01f) * (across[0] * card.across[0] + across[1] * card.across[2] < 0 ? -1 : 1);
        for (int corner = 0; corner < 6; corner++) {
            const float along = (v[corner].uv[0] - middle) * texel / length;
            v[corner].clip[0] = at[0] + across[0] * along;
            v[corner].clip[1] = at[1] + (foot - v[corner].uv[1]) * texel;
            v[corner].clip[2] = at[2] + across[1] * along;
        }
        for (int axis = 0; axis < 3; axis++) {
            object->min[axis] = 1e30f;
            object->max[axis] = -1e30f;
            for (int corner = 0; corner < 6; corner++) {
                object->min[axis] = fminf(object->min[axis], v[corner].clip[axis]);
                object->max[axis] = fmaxf(object->max[axis], v[corner].clip[axis]);
            }
        }
    }
}

bool PcBwValidate_Reuse(PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place,
                        u32 *hidden, PcBwVerdict *verdict) {
    PcBwIndex *index = PcBwIndex_Create(snapshot);
    bool shown = Shown(snapshot, layout, place, index, hidden, verdict);
    PcBwIndex_Destroy(index);
    if (shown)
        FaceBattle(snapshot, layout, place);
    return shown;
}

bool PcBwValidate_Settle(PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwOverride *fixed,
                         PcBwPlacement *place, u32 *hidden, PcBwVerdict *first, u32 *tries) {
    // The near search's choice, for the report should nothing be shown
    PcBwPlacement choice;
    // The best place that can be shown but for a view the ground hides, for want of one without
    PcBwPlacement spare;
    bool spared = false;
    // The one with the least black in its command view, while others are looked at
    PcBwPlacement dim;
    float darkest = 1;
    bool dimmed = false;
    PcBwVerdict verdict;
    u32 searched = 0, judged = 0, unplaced[PC_BW_FAULT_COUNT] = { 0 }, refused[PC_BW_FAULT_COUNT] = { 0 };
    double solveMs = 0;
    if (first)
        SDL_zerop(first);
    if (hidden)
        *hidden = 0;
    PcBwIndex *index = PcBwIndex_Create(snapshot);
    for (int far = 0; far < 2 && index && !dimmed; far++) {
        PcBwPlacement found;
        PcBwPlace_SolveWithin(snapshot, layout, fixed, far ? PC_BW_NEAR_TILES + 1 : 0, far ? PC_BW_FAR_TILES : PC_BW_NEAR_TILES, &found);
        found.searched = searched += found.searched;
        found.solveMs = solveMs += found.solveMs;
        for (u32 fault = 0; fault < PC_BW_FAULT_COUNT; fault++)
            unplaced[fault] += found.refused[fault];
        if (!far)
            choice = found;
        // The next best after the choice. The first of the list is that choice; those with a hard fault are at its end, a million up.
        for (u32 next = 0; next < SDL_max(found.triedCount, 1u) && !found.unfit && !(dimmed && judged >= DARK_TRIES); next++) {
            *place = found;
            if (next) {
                if (found.tried[next].cost >= 1e6f)
                    break;
                place->x = found.tried[next].x, place->z = found.tried[next].z, place->angle = found.tried[next].angle;
                PcBwPlace_EvaluateWith(snapshot, layout, place, NULL);
            }
            u32 gone;
            bool shown = false;
            // Most places by a high wall need no more than this
            PcBwIndex_SkipBlank(index, true);
            PcBwIndex_OnlyTerrain(index, true);
            const bool walled = !place->overridden && (Grounded(index, layout, place) || Walled(index, layout, place));
            PcBwIndex_OnlyTerrain(index, false);
            if (walled) {
                SDL_zero(verdict);
                verdict.faults = 1u << PC_BW_FAULT_EYE_BLOCKED;
            } else {
                if (next)
                    PcBwPlace_EvaluateWith(snapshot, layout, place, index);
                shown = Shown(snapshot, layout, place, index, &gone, &verdict);
            }
            if (first && !judged)
                *first = verdict;
            judged++;
            if (shown && !place->overridden && verdict.faults) {
                if (!spared)
                    spare = *place;
                spared = true;
                ShowAll(snapshot);
            } else if (shown && !place->overridden && verdict.dark > darkCommand) {
                if (!dimmed || verdict.dark < darkest) {
                    dim = *place;
                    darkest = verdict.dark;
                }
                dimmed = true;
                ShowAll(snapshot);
            } else if (shown) {
                if (hidden)
                    *hidden = gone;
                if (tries)
                    *tries = judged;
                PcBwIndex_Destroy(index);
                FaceBattle(snapshot, layout, place);
                return true;
            }
            for (u32 fault = 0; fault < PC_BW_FAULT_COUNT; fault++)
                refused[fault] += (verdict.faults >> fault) & 1;
        }
    }
    if (tries)
        *tries = judged;
    if (spared || dimmed) {
        u32 gone;
        *place = dimmed ? dim : spare;
        Shown(snapshot, layout, place, index, &gone, &verdict);
        if (hidden)
            *hidden = gone;
        PcBwIndex_Destroy(index);
        FaceBattle(snapshot, layout, place);
        return true;
    }
    if (index)
        *place = choice;
    else {
        SDL_zerop(place);
        refused[PC_BW_FAULT_INDEX] = judged = 1;
    }
    PcBwIndex_Destroy(index);
    place->unfit = true;
    place->searched = searched;
    place->solveMs = solveMs;
    place->judged = judged;
    SDL_memcpy(place->refused, judged ? refused : unplaced, sizeof(place->refused));
    return false;
}

bool PcBwValidate_SettleScales(PcBwSnapshot *snapshot, PcBwLayout *layout, const PcBwOverride *fixed,
                               PcBwPlacement *place, u32 *hidden, PcBwVerdict *first, u32 *tries, char *why, size_t size) {
    const float own = layout->scale;
    // What was found at the first scale, for the report should none do
    PcBwPlacement choice;
    u32 searched = 0;
    double solveMs = 0;
    *why = 0;
    for (u32 next = 0;;) {
        const bool found = PcBwValidate_Settle(snapshot, layout, fixed, place, hidden, first, tries);
        place->scale = layout->scale;
        searched += place->searched;
        solveMs += place->solveMs;
        if (!found) {
            char reason[192];
            PcBwValidate_Reason(place, reason, sizeof(reason));
            const size_t length = SDL_strlen(why);
            if (!length)
                choice = *place;
            SDL_snprintf(why + length, size - length, "%sat %.2f %s", length ? "; " : "", layout->scale, reason);
        }
        while (next < PC_BW_SCALES && PcBwScales[next] <= layout->scale)
            next++;
        if (found || layout->scaleFixed || next == PC_BW_SCALES) {
            if (!found) {
                *place = choice;
                PcBwLayout_SetScale(layout, own);
            }
            place->searched = searched;
            place->solveMs = solveMs;
            return found;
        }
        PcBwLayout_SetScale(layout, PcBwScales[next]);
    }
}
