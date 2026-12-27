#ifndef POKEBW2_PC_SETTINGS_UI_H
#define POKEBW2_PC_SETTINGS_UI_H
#include "struct_decls.h"
#include "video.h"
void PcSettingsUi_Reset(void);
// The settings without a game: opened from the main menu with its font, the host's own settings can be changed and
// the game's are shown but held. Back closes it.
void PcSettingsUi_OpenHost(Font *font);
bool PcSettingsUi_HostOpen(void);
// Whether the next button of the pad is to be bound, whatever else it does
bool PcSettingsUi_BindingPad(void);
bool PcSettingsUi_Draw(void);
Uint16 PcSettingsUi_FilterKeys(Uint16 keys);
bool PcSettingsUi_HandleEvent(PcVideo *video, const SDL_Event *event);
#endif
