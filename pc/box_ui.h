#ifndef POKEBW2_PC_BOX_UI_H
#define POKEBW2_PC_BOX_UI_H

#include "video.h"

bool PcBoxUi_IsActive(void);
// Where the game's own box screen goes on the canvas
extern const PcViewport PcBoxUi_Scene;
bool PcBoxUi_Draw(void);
Uint16 PcBoxUi_FilterKeys(Uint16 keys);
// A click on the port's arrows, or the wheel, goes to the box beside this one
bool PcBoxUi_HandleEvent(PcVideo *video, const SDL_Event *event);

#endif
