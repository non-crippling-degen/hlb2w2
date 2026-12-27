#ifndef POKEBW2_PC_ABILITY_BANNER_H
#define POKEBW2_PC_ABILITY_BANNER_H

#include "types.h"
#include "struct_decls.h"

// The banners of the abilities that act in a battle, one a side (pc/UI_DESIGN.md, section 10): slanted, in the colours of
// the Pokémon's own types, with its icon breaking out of it. bottom is what the player's stands on. The game decides when
// one is up and makes its sound.
void PcAbilityBanner_Draw(Font *font, float bottom);

#endif
