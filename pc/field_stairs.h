#ifndef POKEBW2_PC_FIELD_STAIRS_H
#define POKEBW2_PC_FIELD_STAIRS_H
#include "types.h"

// The field's stairs given real steps made of the game's own picture. A flight is a slope with its steps painted on.
// Each gets as many treads and risers as are painted, with the light half of a painted step on the tread and the dark
// half on the riser, which is shaded too, and is closed at its sides. Where the flight does not come down toward the
// camera its treads show the whole step. What is beside it stays. A slope that winds, or
// whose picture does not lie square on it, is left as it is. Only the drawing changes: the player walks the slope.
// POKEBW2_FIELD_STAIRS=0 leaves the game's slopes.

// A texture of the model about to be drawn, by its name
void PcFieldStairs_NoteTexture(const char name[16], u32 texture);
// Around the drawing of that model. Begin returns the frame's first vertex of it, for End.
u32 PcFieldStairs_Begin(void);
void PcFieldStairs_End(u32 first);
// What End does to the vertices from first on. projection is the scene's, up the world's in the camera's space.
void PcFieldStairs_Give(u32 first, const float projection[4][4], const float up[3]);
#endif
