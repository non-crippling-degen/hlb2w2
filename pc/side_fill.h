#ifndef POKEBW2_PC_SIDE_FILL_H
#define POKEBW2_PC_SIDE_FILL_H

#include <SDL3/SDL.h>

// What stands beside a picture that keeps the console's shape on a wider screen: the logo and opening films, the
// boot screens and the credits. Dark facets of the port's own drawing, which go dark and light with the picture and fall
// away to black against its edges. Nothing of the picture is drawn here.
// across and down say how much of the frame's width and height the picture takes, about its middle
void PcSideFill_Draw(Uint64 tick, float across, float down);

#endif
