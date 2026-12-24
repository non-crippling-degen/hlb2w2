#ifndef POKEBW2_HOST_BATTLE_BACKDROP_H
#define POKEBW2_HOST_BATTLE_BACKDROP_H
#include "types.h"
// True while a battle is staged on the field map it started on; the battle view then leaves out its stage discs.
BOOL PcBattleBackdrop_Active(void);
// The battle view calls these around its own arena model, which stays behind the map as its sky and far ground.
void PcBattleBackdrop_ArenaBegin(void);
void PcBattleBackdrop_ArenaEnd(void);
#endif
