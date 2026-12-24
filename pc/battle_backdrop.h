#ifndef POKEBW2_PC_BATTLE_BACKDROP_H
#define POKEBW2_PC_BATTLE_BACKDROP_H

#include "gx_backend.h"
#include "host_battle_backdrop.h"

// Battles staged on the field map the player was standing on. POKEBW2_REAL_MAP_BATTLES=0 goes back to the arenas.
// Called for each complete field frame while the field's textures are still in VRAM.
void PcBattleBackdrop_CaptureField(const PcGxVertex *vertices, u32 count);
// Called for each battle frame; puts the saved map, seen through the battle camera, ahead of the battle's geometry.
void PcBattleBackdrop_Compose(void);

#endif
