#ifndef POKEBW2_PC_SIDE_FILL_H
#define POKEBW2_PC_SIDE_FILL_H

#include <SDL3/SDL.h>

// What stands beside a picture that keeps the console's shape on a wider screen: the logo and opening films, the
// boot screens, the introduction and the credits. Dark facets of the port's own drawing, which go dark and light
// with the picture and fall away to black against its edges. Nothing of the picture is drawn here.
// enlarged says how many times its place on the canvas the picture is drawn at
void PcSideFill_Draw(Uint64 tick, float enlarged);

#endif
