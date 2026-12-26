#ifndef POKEBW2_PC_SCENERY_H
#define POKEBW2_PC_SCENERY_H

// The game's places were modelled for a 4:3 picture and end just past its sides. What a wider window shows beyond
// them is made here, from descriptions that hold none of the game's data: places, measures and what to do there.
//   scenery.c   runs the parts, once for each new picture of the field
//   edges.c     the ground past the map's loaded blocks: the block beside it, turned over about their common side
//   pictures.c  far country on standing pictures: each turned over about its ends, or drawn out
// The work is done on the picture just drawn and not on the models as they are loaded: a model is a packed list for
// the geometry engine, whose coordinates end at its own box, in a buffer cut to the game's largest; and one model
// serves many places. A part either changes the picture's own triangles or has the game's renderer draw a loaded
// model once more, so the season, the hour's light and moving water come along by themselves.
// Map space is the field's: x east, y up, z south, 16 units to a square, 512 to a block of the map.

#include "../gx_backend.h"
#include "field/field.h"
#include <stdbool.h>

enum { PC_SCENERY_SQUARE = 16 };

// The picture's camera, to go between a vertex's clip[] and map space
typedef struct {
    float rotation[3][3], translation[3];
    // The projection's terms, the wide scene's included: a perspective one, looking down -z
    float across, up, shiftY, depth, depthOffset;
} PcSceneryView;
static inline void PcSceneryView_EyeToMap(const PcSceneryView *view, const float eye[3], float map[3]) {
    const float from[3] = { eye[0] - view->translation[0], eye[1] - view->translation[1], eye[2] - view->translation[2] };
    // The rotation's inverse is its transpose
    for (int i = 0; i < 3; i++)
        map[i] = from[0] * view->rotation[i][0] + from[1] * view->rotation[i][1] + from[2] * view->rotation[i][2];
}
static inline void PcSceneryView_ToMap(const PcSceneryView *view, const float clip[4], float map[3]) {
    const float eye[3] = { clip[0] / view->across, (clip[1] - clip[3] * view->shiftY) / view->up, -clip[3] };
    PcSceneryView_EyeToMap(view, eye, map);
}
static inline void PcSceneryView_ToClip(const PcSceneryView *view, const float map[3], float clip[4]) {
    float eye[3];
    for (int i = 0; i < 3; i++)
        eye[i] = map[0] * view->rotation[0][i] + map[1] * view->rotation[1][i] + map[2] * view->rotation[2][i] + view->translation[i];
    clip[0] = eye[0] * view->across;
    clip[1] = eye[1] * view->up - eye[2] * view->shiftY;
    clip[2] = eye[2] * view->depth + view->depthOffset;
    clip[3] = -eye[2];
}

// Everything below runs on a new picture of the field, before it is kept to be shown again: what is added is kept
// with it, and stands still when the picture does.
void PcScenery_Draw(void);

void PcScenery_Stop(void);

void PcSceneryEdges_Stop(void);
void PcSceneryEdges_Draw(Field *field, const PcSceneryView *view, u32 zone);
// count: the picture's own vertices, ahead of those that were added
void PcSceneryPictures_CarryOn(const PcSceneryView *view, u32 zone, u32 count);
// Whether a triangle in map space is a piece of one of the zone's pictures
bool PcSceneryPictures_Has(u32 zone, float corners[3][3]);
#endif
