#ifndef POKEBW2_PC_DEX_SKIN_H
#define POKEBW2_PC_DEX_SKIN_H

#include "ui_space.h"
#include "video.h"

// Begins to make the pictures, once and before PcDexSkin_Init, which waits for them
void PcDexSkin_Prepare(void);
bool PcDexSkin_Init(PcVideo *video);
void PcDexSkin_Destroy(PcVideo *video);

#endif
