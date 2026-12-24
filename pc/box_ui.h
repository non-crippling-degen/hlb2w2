#ifndef POKEBW2_PC_BOX_UI_H
#define POKEBW2_PC_BOX_UI_H

#include "video.h"

bool PcBoxUi_IsActive(void);
// Where the game's own box screen goes on the canvas
extern const PcViewport PcBoxUi_Scene;
bool PcBoxUi_Draw(void);

#endif
