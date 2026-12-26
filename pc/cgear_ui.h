#ifndef POKEBW2_PC_CGEAR_UI_H
#define POKEBW2_PC_CGEAR_UI_H
#include "video.h"
// The C-Gear, the field's lower screen, as a panel over the field: its power switch with the game's own question, the way
// to the Pass Powers, and the Funfest Mission under way. It is opened by the player and takes the keys while it is up.
bool PcCGear_IsOpen(void);
// Opens it or puts it away; does nothing where the field has no C-Gear or something is going on
void PcCGear_Toggle(void);
// Closes it when what it stands on has gone. Once a tick, before it is drawn.
void PcCGear_Update(void);
void PcCGear_Draw(void);
bool PcCGear_HandleEvent(PcVideo *video, const SDL_Event *event);
// The field's keys: SELECT opens the panel, which then keeps them all to itself
Uint16 PcCGear_FilterKeys(Uint16 keys);
#endif
