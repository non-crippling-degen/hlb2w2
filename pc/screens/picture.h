#ifndef POKEBW2_PC_SCREENS_PICTURE_H
#define POKEBW2_PC_SCREENS_PICTURE_H
#include "../ui_input.h"
#include "struct_decls.h"

// What the screens that show one picture of the game's share (boards.c, diplomas.c): the game's own picture as it
// stands on its upper screen, drawn large on a ground of the port's that fills the window. Everything goes dark and
// light with the game's own fade.

// Where a picture can be: all that shows of the window over the footer
PcUiRect PcPicture_Room(void);
// The place of the game's picture, 256 by 192, in the middle of a rectangle, as large as it goes with a margin
PcUiRect PcPicture_Fit(PcUiRect room, float margin);
// A part of the game's background layers (one bit each), in its pixels, as if it had not been scrolled down
void PcPicture_Layers(unsigned layers, SDL_FRect source, PcUiRect place, float depth);
// The game's sprites, on a picture at place
void PcPicture_Objects(PcUiRect place, float depth);
// A soft shadow on the ground under something, falling down and to the right
void PcPicture_Shadow(PcUiRect rect, float depth);
// How dark the game's fade is now, 0 to 1
float PcPicture_Dark(void);
// Ends the drawing: a click anywhere is the A button, the footer, and the fade over all of it. hint may be NULL
void PcPicture_End(Font *font, const char *hint);

bool PcPicture_Event(PcUiInput *input, const void *owner, PcVideo *video, const SDL_Event *event);
Uint16 PcPicture_Keys(PcUiInput *input, const void *owner, Uint16 keys);
#endif
