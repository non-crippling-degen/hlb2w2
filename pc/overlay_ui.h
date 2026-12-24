#ifndef POKEBW2_PC_OVERLAY_UI_H
#define POKEBW2_PC_OVERLAY_UI_H
#include "video.h"
// What the DS drew on its lower screen beside a scene that stays in view: the field's menu, the question of the naming
// screen and the text and answers of the first Pokémon's choice, drawn over that scene instead.
bool PcOverlayUi_CGearRunning(void);
bool PcOverlayUi_IsActive(void);
bool PcOverlayUi_HasStarterPrompt(void);
bool PcOverlayUi_ShopOpen(void);
bool PcOverlayUi_Draw(void);
bool PcOverlayUi_HandleEvent(PcVideo *video, const SDL_Event *event);
Uint16 PcOverlayUi_FilterKeys(Uint16 keys);
#endif
