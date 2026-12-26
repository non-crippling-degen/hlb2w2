#ifndef POKEBW2_PC_XTRANSCEIVER_UI_H
#define POKEBW2_PC_XTRANSCEIVER_UI_H
#include "video.h"
// The Xtransceiver on one screen: the call fills the view, and what the lower screen listed (the persons to call, the
// topics to pick) is drawn over it.
bool PcXtransceiverUi_IsActive(void);
// Draws the whole call, its pictures included: nothing else of the console's screens shows beside it
void PcXtransceiverUi_Draw(void);
bool PcXtransceiverUi_HandleEvent(PcVideo *video, const SDL_Event *event);
Uint16 PcXtransceiverUi_FilterKeys(Uint16 keys);
#endif
