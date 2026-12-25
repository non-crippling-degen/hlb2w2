// What goes from a battle's map. Nothing is cut: an object goes whole, once, for the whole battle, and only when a
// camera that holds still stands in it or cannot see a Pokémon past it. The ground never goes; the placement search
// has already paid dearly for a place where the ground is in the way.
#include "world.h"
#include <SDL3/SDL.h>

static bool Inside(const PcBwObject *object, const float at[3], float margin) {
    return at[0] > object->min[0] - margin && at[0] < object->max[0] + margin && at[1] > object->min[1] - margin &&
           at[1] < object->max[1] + margin && at[2] > object->min[2] - margin && at[2] < object->max[2] + margin;
}

u32 PcBwVisibility_Decide(PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place) {
    u32 hidden = 0;
    // The still cameras, and the close-up each side's first Pokémon gets when it is spoken of
    float eyes[PC_BW_EYES][3], looks[PC_BW_EYES][3];
    u32 eyeCount = layout->eyeCount;
    for (u32 eye = 0; eye < eyeCount; eye++) {
        float from[3] = { layout->eyes[eye][0][0], layout->eyes[eye][0][1], layout->eyes[eye][0][2] };
        float to[3] = { layout->eyes[eye][1][0], layout->eyes[eye][1][1], layout->eyes[eye][1][2] };
        if (to[2] < -4) {
            from[1] += place->foeLift;
            to[1] += place->foeLift;
        }
        PcBwPlace_ToMap(layout, place, from, eyes[eye]);
        PcBwPlace_ToMap(layout, place, to, looks[eye]);
    }
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        PcBwObject *object = &snapshot->objects[i];
        if (object->kind == PC_BW_TERRAIN || (object->flags & PC_BW_OBJECT_HIDDEN))
            continue;
        bool goes = false;
        for (u32 eye = 0; eye < eyeCount && !goes; eye++)
            goes = Inside(object, eyes[eye], 4);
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
    // The command camera's lines to each Pokémon: whatever object crosses one goes, until none does
    PcBwIndex *index = PcBwIndex_Create(snapshot);
    if (!index)
        return hidden;
    for (u32 slot = 0; slot < layout->slotCount; slot++) {
        for (int point = 0; point < 3; point++) {
            static const float heights[3] = { 0.15f, 0.5f, 0.95f };
            float battle[3] = { layout->slots[slot][0],
                                layout->slots[slot][1] + heights[point] * layout->bodyHeight +
                                    (slot >= layout->ownCount ? place->foeLift : 0),
                                layout->slots[slot][2] },
                  to[3];
            PcBwPlace_ToMap(layout, place, battle, to);
            u32 hit;
            for (int tries = 0; tries < 16 && PcBwIndex_Crossed(index, eyes[0], to, &hit); tries++) {
                if (snapshot->objects[hit].kind == PC_BW_TERRAIN)
                    break;
                snapshot->objects[hit].flags |= PC_BW_OBJECT_HIDDEN;
                hidden++;
            }
        }
    }
    // Along the camera's way: what stands between a view and what it looks at, in the near third, goes too
    for (u32 eye = 1; eye < eyeCount; eye++) {
        float near[3];
        for (int i = 0; i < 3; i++)
            near[i] = eyes[eye][i] + (looks[eye][i] - eyes[eye][i]) * (eye >= 2 ? 0.9f : 0.34f);
        u32 hit;
        for (int tries = 0; tries < 16 && PcBwIndex_Crossed(index, eyes[eye], near, &hit); tries++) {
            if (snapshot->objects[hit].kind == PC_BW_TERRAIN)
                break;
            snapshot->objects[hit].flags |= PC_BW_OBJECT_HIDDEN;
            hidden++;
        }
    }
    PcBwIndex_Destroy(index);
    return hidden;
}
