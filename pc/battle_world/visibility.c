// What goes from a battle's map. Nothing is cut: an object goes whole, once, for the whole battle, and only when a
// camera that holds still, or the waiting one at the ends of its way, stands in it or cannot see a Pokémon past it.
// A tree goes also when it fills a good part of what a camera sees, and anything that looms at the side of a view that is held.
// The ground never goes; the placement search has already paid dearly for a place where the ground is in the way.
#include "world.h"
#include <SDL3/SDL.h>
#include <math.h>

static bool Inside(const PcBwObject *object, const float at[3], float margin) {
    return at[0] > object->min[0] - margin && at[0] < object->max[0] + margin && at[1] > object->min[1] - margin &&
           at[1] < object->max[1] + margin && at[2] > object->min[2] - margin && at[2] < object->max[2] + margin;
}

// Whether a tree stands so near a camera that it takes up a good part of the picture. It is at the side, where no line to
// a Pokémon or toward the picture's middle meets it.
static bool Fills(const PcBwObject *tree, const PcBwView *view) {
    // How far the picture goes to each side, a unit before the camera
    const float side = 0.5f;
    const float x = (tree->min[0] + tree->max[0]) / 2 - view->from[0], z = (tree->min[2] + tree->max[2]) / 2 - view->from[2];
    const float half = (tree->max[0] - tree->min[0] + tree->max[2] - tree->min[2]) / 4;
    const float wayX = view->target[0] - view->from[0], wayZ = view->target[2] - view->from[2];
    const float length = SDL_max(sqrtf(wayX * wayX + wayZ * wayZ), 0.01f);
    const float ahead = (x * wayX + z * wayZ) / length, across = fabsf(x * wayZ - z * wayX) / length;
    // Whole, it would be nearly half as wide as the picture, and at least a tenth of the picture is covered. From further off
    // it stays, or a row would have gaps
    return ahead > 0 && ahead < 4.5f * half && (across - half) / ahead < side - 0.1f;
}

// How far before a camera something is so near that only a piece of it is seen: as a share of the way to the nearest Pokémon,
// for anything, and for a low thing of a few squares, whose foot is then under the panels
static const float nearAll = 0.27f, nearSmall = 0.62f;

// Takes out what looms at the side of a view that is held: of a mast right by the camera one leg leans into the picture, and
// of a sign the top alone comes up from its lower edge
static u32 ClearLooming(PcBwSnapshot *snapshot, PcBwIndex *index, const PcBwLayout *layout, const PcBwPlacement *place, u32 eye) {
    enum { COLUMNS = 8, ROWS = 6, LINES = COLUMNS * ROWS, COVERS = 2 };
    const float small = 3 * PC_BW_TILE;
    PcBwView view;
    float lead[3], ways[LINES][3], forward[3], length = 0, toLead = 0;
    u32 hidden = 0;
    PcBwPlace_View(layout, place, eye, &view);
    PcBwPlace_BodyPoint(layout, place, 0, 0, lead);
    for (int i = 0; i < 3; i++)
        forward[i] = view.target[i] - view.from[i], length += forward[i] * forward[i];
    length = sqrtf(length);
    for (int i = 0; i < 3; i++)
        forward[i] /= length, toLead += forward[i] * (lead[i] - view.from[i]);
    const float flat = SDL_max(sqrtf(forward[0] * forward[0] + forward[2] * forward[2]), 0.01f);
    const float side[3] = { forward[2] / flat, 0, -forward[0] / flat };
    const float rise[3] = { -forward[1] * forward[0] / flat, flat, -forward[1] * forward[2] / flat };
    for (int line = 0; line < LINES; line++) {
        const float across = ((line % COLUMNS + 0.5f) / COLUMNS * 2 - 1) * 0.6f, up = 0.22f - (line / COLUMNS + 0.5f) / ROWS * 0.6f;
        for (int i = 0; i < 3; i++)
            ways[line][i] = (forward[i] + across * side[i] + up * rise[i]) * toLead;
    }
    const float low = (view.from[1] + place->ground) / 2;
    PcBwIndex_SkipTerrain(index, true);
    // The longer lines first: one that meets nothing meets nothing nearer either
    bool idle[LINES] = { false };
    for (int pass = 0; pass < 2; pass++) {
        u32 hits[LINES], met = 0;
        for (int line = 0; line < LINES; line++) {
            float to[3];
            for (int i = 0; i < 3; i++)
                to[i] = view.from[i] + ways[line][i] * (pass ? nearAll : nearSmall);
            idle[line] = idle[line] || !PcBwIndex_Crossed(index, view.from, to, &hits[met]);
            met += !idle[line];
        }
        for (u32 i = 0; i < met; i++) {
            PcBwObject *object = &snapshot->objects[hits[i]];
            u32 covers = 0;
            for (u32 j = 0; j < met; j++)
                covers += hits[j] == hits[i];
            if (covers < COVERS || object->flags & PC_BW_OBJECT_HIDDEN ||
                (!pass && (object->max[1] > low || SDL_max(object->max[0] - object->min[0], object->max[2] - object->min[2]) > small)))
                continue;
            object->flags |= PC_BW_OBJECT_HIDDEN;
            hidden++;
        }
    }
    PcBwIndex_SkipTerrain(index, false);
    return hidden;
}

static u32 ClearLine(PcBwSnapshot *snapshot, PcBwIndex *index, const float from[3], const float to[3]) {
    u32 hit, hidden = 0;
    // Each successful iteration removes one whole prop from subsequent queries.
    // The ground may lie on the same line, before it or behind it, and is not what is looked for.
    PcBwIndex_SkipTerrain(index, true);
    while (PcBwIndex_Crossed(index, from, to, &hit)) {
        snapshot->objects[hit].flags |= PC_BW_OBJECT_HIDDEN;
        hidden++;
    }
    PcBwIndex_SkipTerrain(index, false);
    return hidden;
}

// What stands within a building that went goes with it: a house's door is a model of its own
static u32 ClearDoors(PcBwSnapshot *snapshot) {
    const float margin = 2;
    u32 hidden = 0;
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *house = &snapshot->objects[i];
        if (house->kind != PC_BW_BUILDING || !(house->flags & PC_BW_OBJECT_HIDDEN) || (house->flags & PC_BW_OBJECT_ADDED))
            continue;
        for (u32 j = 0; j < snapshot->objectCount; j++) {
            PcBwObject *object = &snapshot->objects[j];
            if (object->kind == PC_BW_TERRAIN || (object->flags & PC_BW_OBJECT_HIDDEN))
                continue;
            const float width = object->max[0] - object->min[0], depth = object->max[2] - object->min[2];
            const float whole = (house->max[0] - house->min[0]) * (house->max[2] - house->min[2]);
            if (width * depth < whole / 2 && Inside(house, object->min, margin) && Inside(house, object->max, margin)) {
                object->flags |= PC_BW_OBJECT_HIDDEN;
                hidden++;
            }
        }
    }
    return hidden;
}

// A board between two posts goes with them and they with it, or what is left would hang from nothing: pieces of a block's mesh
// that touch, one of them well over the ground
static u32 ClearHanging(PcBwSnapshot *snapshot) {
    const float gap = 1, hangs = 4;
    u32 hidden = 0;
    for (bool more = true; more;) {
        more = false;
        for (u32 i = 0; i < snapshot->objectCount; i++) {
            const PcBwObject *gone = &snapshot->objects[i];
            if (!(gone->flags & PC_BW_OBJECT_HIDDEN) || gone->flags & PC_BW_OBJECT_ADDED || gone->kind != PC_BW_BUILDING ||
                gone->model < PC_BW_PIECE)
                continue;
            const float ground = PcBwGrid_Height(&snapshot->grid, (gone->min[0] + gone->max[0]) / 2, (gone->min[2] + gone->max[2]) / 2,
                                                 gone->min[1]);
            for (u32 j = 0; j < snapshot->objectCount; j++) {
                PcBwObject *object = &snapshot->objects[j];
                if (object->flags & (PC_BW_OBJECT_HIDDEN | PC_BW_OBJECT_ADDED) || object->kind != PC_BW_BUILDING ||
                    object->model < PC_BW_PIECE || (gone->min[1] < ground + hangs) == (object->min[1] < ground + hangs))
                    continue;
                bool apart = false;
                for (int axis = 0; axis < 3; axis++)
                    apart |= gone->min[axis] > object->max[axis] + gap || object->min[axis] > gone->max[axis] + gap;
                if (apart)
                    continue;
                object->flags |= PC_BW_OBJECT_HIDDEN;
                hidden++;
                more = true;
            }
        }
    }
    return hidden;
}

u32 PcBwVisibility_Clear(PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place, PcBwIndex *index) {
    u32 hidden = 0;
    const float lens = PcBwLayout_Margin(layout, 4);
    PcBwView views[PC_BW_EYES];
    const u32 eyeCount = layout->eyeCount + layout->driftCount;
    for (u32 eye = 0; eye < eyeCount; eye++)
        PcBwPlace_View(layout, place, eye, &views[eye]);
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        PcBwObject *object = &snapshot->objects[i];
        if (object->kind == PC_BW_TERRAIN || (object->flags & PC_BW_OBJECT_HIDDEN))
            continue;
        bool goes = false;
        for (u32 eye = 0; eye < eyeCount && !goes; eye++)
            goes = Inside(object, views[eye].from, lens) || (object->flags & PC_BW_OBJECT_TREE && Fills(object, &views[eye]));
        // A Pokémon stands in it
        for (u32 slot = 0; slot < layout->slotCount && !goes; slot++) {
            float battle[3] = { layout->slots[slot][0],
                                layout->slots[slot][1] + layout->bodyHeight / 2 +
                                    (slot >= layout->ownCount ? place->foeLift : 0),
                                layout->slots[slot][2] },
                  at[3];
            PcBwPlace_ToMap(layout, place, battle, at);
            goes = Inside(object, at, layout->bodyHalfWidth / layout->scale / 2);
        }
        if (goes) {
            object->flags |= PC_BW_OBJECT_HIDDEN;
            hidden++;
        }
    }
    for (u32 eye = 0; eye < eyeCount; eye++) {
        const PcBwView *view = &views[eye];
        const bool drifts = eye >= layout->eyeCount;
        // The waiting camera passes by: what is only at the side of its view stays, or a fence would lose one length. At a
        // larger scale it is nearer to all of it, and a tree at the side would fill half the picture
        for (u32 ray = 0; ray < (drifts && !PcBwLayout_Larger(layout) ? 1 : PC_BW_LENS_RAYS); ray++)
            hidden += ClearLine(snapshot, index, view->from, view->nearPoint[ray]);
        if (eye >= 2 && !drifts) {
            float near[3];
            for (int i = 0; i < 3; i++)
                near[i] = view->from[i] + (view->target[i] - view->from[i]) * 0.9f;
            hidden += ClearLine(snapshot, index, view->from, near);
            continue;
        }
        for (u32 slot = 0; slot < layout->slotCount; slot++)
            for (u32 point = 0; point < PC_BW_BODY_POINTS; point++) {
                float to[3];
                if (drifts && slot != 0 && slot != layout->ownCount)
                    continue;
                PcBwPlace_BodyPoint(layout, place, slot, point, to);
                hidden += ClearLine(snapshot, index, view->from, to);
            }
    }
    for (u32 eye = 0; eye < 2; eye++)
        hidden += ClearLooming(snapshot, index, layout, place, eye);
    hidden += ClearDoors(snapshot);
    return hidden + ClearHanging(snapshot);
}

u32 PcBwVisibility_Decide(PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place) {
    PcBwIndex *index = PcBwIndex_Create(snapshot);
    if (!index)
        return 0;
    u32 hidden = PcBwVisibility_Clear(snapshot, layout, place, index);
    PcBwIndex_Destroy(index);
    return hidden;
}
