#ifndef POKEBW2_PC_LINK_UI_H
#define POKEBW2_PC_LINK_UI_H

#include "video.h"

// Unova Link, drawn by the port from the game's own windows, list and questions
bool PcLinkUi_IsActive(void);
bool PcLinkUi_Draw(void);
bool PcLinkUi_HandleEvent(PcVideo *video, const SDL_Event *event);
Uint16 PcLinkUi_FilterKeys(Uint16 keys);

#endif
