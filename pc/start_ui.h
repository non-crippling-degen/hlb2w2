#ifndef POKEBW2_PC_START_UI_H
#define POKEBW2_PC_START_UI_H

#include "struct_decls.h"
#include "video.h"

// The title screen's prompt, over the game's own scene: any key, button or click answers it
bool PcTitleUi_IsActive(void);
// The game's font, kept by the port for what it draws where the game has none loaded
Font *PcStartUi_HostFont(void);
bool PcTitleUi_Draw(void);
// The menu after the title screen, drawn whole by the port from the game's own menu, with the host's settings and a
// way out of the game added to it
bool PcStartUi_Draw(void);
bool PcStartUi_HandleEvent(PcVideo *video, const SDL_Event *event);
Uint16 PcStartUi_FilterKeys(Uint16 keys);
// Whether the list of saves is open, which reads the pad as its hints name it, and whether a save is being named, when
// every key is a letter's
bool PcStartUi_SavesOpen(void);
bool PcStartUi_Naming(void);
// Whether Exit Game was chosen since this was last asked
bool PcStartUi_ExitRequested(void);
// Whether the game is to start again at its menu, for another save or for a kept copy of this one put back: then
// save is the file and number the copy, or 0 for none.
bool PcStartUi_RestartRequested(char save[1024], unsigned *number);

#endif
