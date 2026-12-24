#ifndef POKEBW2_PC_NAMING_UI_H
#define POKEBW2_PC_NAMING_UI_H
#include "video.h"

// The name entry, drawn and driven here from the game's own keyboard: what shows is its name, its keys and its cursor,
// and every press goes through the choice it makes of a touch.
bool PcNamingUi_IsActive(void);
bool PcNamingUi_HandleEvent(PcVideo *video, const SDL_Event *event);
// What the game's pad reads while a name is entered: the controller and the arrow keys, since the letters are typed
Uint16 PcNamingUi_Pad(void);
bool PcNamingUi_Draw(void);
#endif
