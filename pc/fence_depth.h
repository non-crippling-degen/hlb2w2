#ifndef POKEBW2_PC_FENCE_DEPTH_H
#define POKEBW2_PC_FENCE_DEPTH_H
#include "types.h"

// The field's fences given a body made of the game's own picture. A fence is an upright card with a strip lying along
// its top. The solid texels of the card are its posts, its top rail and what is between them; each gets a thickness of
// its own (the table in fence_depth.c), with the picture on its front and back, and sides in the colour of the texel at
// the edge. The rail's top shows the strip's texels in its light, in the strip's place. Lattices (fence_art.h) and strips of light are left as they are.
// POKEBW2_FIELD_FENCES=0 leaves the game's cards.

// A texture of the model about to be drawn, by its name
void PcFenceDepth_NoteTexture(const char name[16], u32 texture);
// Around the drawing of that model. Begin returns the frame's first vertex of it, for End.
u32 PcFenceDepth_Begin(void);
void PcFenceDepth_End(u32 first);
// What End does to the vertices from first on. projection is the scene's, up the world's in the camera's space.
void PcFenceDepth_Give(u32 first, const float projection[4][4], const float up[3]);
#endif
