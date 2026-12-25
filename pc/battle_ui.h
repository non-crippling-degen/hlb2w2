#ifndef POKEBW2_PC_BATTLE_UI_H
#define POKEBW2_PC_BATTLE_UI_H

#include "video.h"

bool PcBattleUi_IsActive(void);
// Called every game tick. Outside a battle it leaves both as they are.
void PcBattleUi_Projection(float *scale, float *shift);
bool PcBattleUi_Draw(void);
bool PcBattleUi_HandleEvent(PcVideo *video, const SDL_Event *event);
Uint16 PcBattleUi_FilterKeys(Uint16 keys);
// Whether the level-up panel was drawn in the last battle frame
bool PcBattleUi_LevelUpShown(void);

#endif
