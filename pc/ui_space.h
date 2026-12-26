#ifndef POKEBW2_PC_UI_SPACE_H
#define POKEBW2_PC_UI_SPACE_H

#include "layout.h"
#include <stdbool.h>
#include <stdint.h>

// The one transform between what the port draws and the pixels of the window. Drawing, text, the skins' pictures,
// the pointer, hit shapes and clipping all go through it, so they cannot disagree.
//
// Three rectangles of the drawable, in pixels:
//   scene  what a real-time 3D scene fills: the whole drawable, kept between 4:3 and 12:5, which covers every
//          "21:9" display (bars only beyond those)
//   frame  the 16:9 design frame, fitted inside the scene and centred: the game's own 2D picture (384 x 216) and
//          every full-screen menu (1280 x 720 logical pixels). It is never scaled by the UI scale and never cut.
//   and the scene again, for what is anchored: a group of controls drawn in the design frame's coordinates and
//   held to an edge or corner of the scene, scaled by the UI scale about that anchor. A group anchored at the
//   bottom right keeps its distance from the bottom right corner at any window shape and any scale.
typedef enum {
    PC_UI_ANCHOR_FRAME,
    PC_UI_ANCHOR_TOP_LEFT,
    PC_UI_ANCHOR_TOP,
    PC_UI_ANCHOR_TOP_RIGHT,
    PC_UI_ANCHOR_LEFT,
    PC_UI_ANCHOR_CENTER,
    PC_UI_ANCHOR_RIGHT,
    PC_UI_ANCHOR_BOTTOM_LEFT,
    PC_UI_ANCHOR_BOTTOM,
    PC_UI_ANCHOR_BOTTOM_RIGHT,
    PC_UI_ANCHOR_COUNT
} PcUiAnchor;

enum { PC_UI_SPACE_WIDTH = 1280, PC_UI_SPACE_HEIGHT = 720, PC_UI_SCALES = 5 };

typedef struct {
    uint32_t pixelWidth, pixelHeight;
    PcViewport scene, frame;
    // Pixels to a logical pixel in the frame, and the UI scale (0.8 to 1.25) anchored groups are drawn at
    float unit, scale;
} PcUiSpace;

// The UI scale of a setting, counted from 0: 80, 90, 100, 110 and 125 percent
float PcUiSpace_ScaleOf(unsigned setting);
// The space of a drawable. integerScale keeps the frame at a whole multiple of 384 x 216.
PcUiSpace PcUiSpace_Make(uint32_t pixelWidth, uint32_t pixelHeight, float scale, bool integerScale);
// The space everything draws in this frame, and the group it draws in
void PcUiSpace_Set(PcUiSpace space);
const PcUiSpace *PcUiSpace_Get(void);
// Returns the anchor that was in force, so that a screen can put it back
PcUiAnchor PcUiSpace_Anchor(PcUiAnchor anchor);
PcUiAnchor PcUiSpace_Current(void);

// A logical point of an anchored group to drawable pixels, and back
void PcUiSpace_ToPixels(const PcUiSpace *space, PcUiAnchor anchor, float x, float y, float *pixelX, float *pixelY);
void PcUiSpace_ToLogical(const PcUiSpace *space, PcUiAnchor anchor, float pixelX, float pixelY, float *x, float *y);
// Pixels to a logical pixel for a group
float PcUiSpace_PixelsPerUnit(const PcUiSpace *space, PcUiAnchor anchor);
// The part of a group's coordinates that is on the screen: left, top, right, bottom. For the frame this is wider
// than 0..1280 on a wide window and taller than 0..720 on a tall one.
void PcUiSpace_Visible(const PcUiSpace *space, PcUiAnchor anchor, float bounds[4]);
// A logical rectangle as whole pixels of the drawable, cut to the drawable, for clipping
PcViewport PcUiSpace_ClipRect(const PcUiSpace *space, PcUiAnchor anchor, float x, float y, float width, float height);
// A logical point of a group in clip space of the scene, where the port's own pass is drawn
void PcUiSpace_ToClip(const PcUiSpace *space, PcUiAnchor anchor, float x, float y, float *clipX, float *clipY);
// The scene's width over its height
float PcUiSpace_SceneAspect(const PcUiSpace *space);
// How many times its place in the frame the game's own 4:3 picture can be drawn at where a scene is that picture alone:
// to the scene's height in a window less wide than 16:9, whose 4:3 it fills. 1 in a wider one.
float PcUiSpace_PictureScale(const PcUiSpace *space);
// A point of the drawable in the game's own picture (384 x 216, the frame). False outside it.
bool PcUiSpace_ToCanvas(const PcUiSpace *space, float pixelX, float pixelY, float *canvasX, float *canvasY);
// A position in clip space of the frame, as the game's 2D layers are drawn, in clip space of the scene
void PcUiSpace_FrameClipToScene(const PcUiSpace *space, float *clipX, float *clipY);

#endif
