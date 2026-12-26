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
// Whether any of a figure shows in the scene: its feet at footX, footY and the top of its head at headY, in drawable
// pixels, and a third of its height to either side
bool PcSpeakerPoint_Shows(float footX, float footY, float headY, PcViewport scene);
// The tail of a dialogue window from left to left + width: a short pointer, rise tall. Its base, baseWidth wide on
// the window's upper edge, stands under the speaker, inset from the window's ends (clear of the cut corners). Its
// tip is the speaker's own place across whenever the base can stand under it; when the speaker is past the window's
// straight edge the tip leans towards them by no more than the rise, and stays inside what can be seen. One rule the
// whole way across: nothing jumps as the speaker moves. Gives the tip and the middle of the base.
void PcSpeakerPoint_Tail(float speakerX, float left, float width, float inset, float baseWidth, float rise, float visibleLeft,
                         float visibleRight, float *tipX, float *baseX);
// One row of the tail, a triangle from its base (baseX wide baseWidth at baseY) to its tip: where the row at y
// starts and ends. False outside the tail.
bool PcSpeakerPoint_TailRow(float baseX, float baseWidth, float baseY, float tipX, float tipY, float y, float *from, float *to);


// Who speaks. The game hands its balloon a point beside the speaker (the actor's place plus an offset chosen by
// where they stand on its screen), not the actor; nothing the port may read names the actor. So: the actor nearest
// that point, counting height a quarter, no farther than PC_SPEAKER_REACH; another actor before the player, who
// stands beside whoever they talk to; and, once chosen, the same actor for as long as the point stays where it was
// from them (heldOffset, the point less the actor's place when chosen), give or take PC_SPEAKER_HOLD, so that a
// passer-by does not take the tail mid-sentence. held is the index of the actor chosen before, or -1.
// Returns the index, or -1 when nobody is near (the tail then goes to the point itself).
#define PC_SPEAKER_REACH 40.0f
#define PC_SPEAKER_HOLD 24.0f
typedef struct {
    float position[3];
    bool player;
} PcSpeakerCandidate;
int PcSpeakerPoint_Choose(const float target[3], const PcSpeakerCandidate *actors, int count, int held, const float heldOffset[3]);

#endif
