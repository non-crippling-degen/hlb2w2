#ifndef PC_SPEAKER_POINT_H
#define PC_SPEAKER_POINT_H

#include <stdbool.h>

#include "ui_space.h"

// Where a point of the field stands across the drawable, by the same steps as the field's picture is drawn with:
// the game's camera and projection (made for 4:3, row vectors as the console has them), the scale the port puts on
// the projection so that a wide scene is not stretched, and the scene's own rectangle of the drawable.

// The point's place in the game's own clip space: across, -1 at the left of its 4:3 picture and 1 at the right; up,
// -1 at the bottom and 1 at the top. camera is four rows of three (rotation, then translation), projection four
// rows of four. False behind the camera.
bool PcSpeakerPoint_Clip(const float camera[12], const float projection[16], const float world[3], float *clipX, float *clipY);
// That place in drawable pixels: from the middle of the scene, by the scaled half of the scene's width or height
float PcSpeakerPoint_Pixel(float clipX, PcViewport scene, float projectionScaleX);
float PcSpeakerPoint_PixelY(float clipY, PcViewport scene, float projectionScaleY);
// The tail of a dialogue window from left to left + width, as the game draws it: its base, baseWidth wide, stands
// inset from the window's left end when the speaker is in the window's left half and from its right end otherwise
// (the game's 64 and 16 of its pixels), and its tip is the speaker, held inside what can be seen. Gives the tip and
// the middle of the base.
void PcSpeakerPoint_Tail(float speakerX, float left, float width, float inset, float baseWidth, float visibleLeft,
                         float visibleRight, float *tipX, float *baseX);
// One row of the tail, a triangle from its base (baseX wide baseWidth at baseY) to its tip: where the row at y
// starts and ends. False outside the tail.
bool PcSpeakerPoint_TailRow(float baseX, float baseWidth, float baseY, float tipX, float tipY, float y, float *from, float *to);

#endif
