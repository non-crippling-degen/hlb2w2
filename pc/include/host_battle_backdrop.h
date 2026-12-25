#ifndef POKEBW2_HOST_BATTLE_BACKDROP_H
#define POKEBW2_HOST_BATTLE_BACKDROP_H
#include "types.h"
// True while a battle is staged on the field map it started on; the battle view then leaves out its stage discs.
BOOL PcBattleBackdrop_Active(void);
// The battle view calls these around its own arena model, which stays behind the map as its sky and far ground.
void PcBattleBackdrop_ArenaBegin(void);
void PcBattleBackdrop_ArenaEnd(void);
// From the field, when a battle is about to leave it: the map is read while it is still loaded. rule is the
// setup's battle style. Then once the battle is over.
void PcBattleWorld_Begin(u32 rule, BOOL trainer);
void PcBattleWorld_End(void);
// Whether the host lays its own shadows on the map, or wants none: the battle view then leaves its own out
BOOL PcBattleWorld_HidesGameShadows(void);
#endif
