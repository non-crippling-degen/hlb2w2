#ifndef POKEBW2_PC_SCREENS_POKESTAR_SET_H
#define POKEBW2_PC_SCREENS_POKESTAR_SET_H
#include "../video.h"
#include "types.h"
#include "struct_decls.h"

// The lines to choose from and the scenario while a movie is filmed, for the battle's screens
void PcPokestar_OverlayLoaded(u32 overlayId, bool loaded);
// Asked as the battle reads the keys: true when they are the page's own
bool PcPokestar_SetPageInput(void);
bool PcPokestar_DrawSetPage(Font *font);
bool PcPokestar_SetPageEvent(PcVideo *video, const SDL_Event *event);

#endif
