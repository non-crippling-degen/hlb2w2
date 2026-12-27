#ifndef POKEBW2_PC_UI_ASSETS_H
#define POKEBW2_PC_UI_ASSETS_H

#include <SDL3/SDL_rect.h>
#include <stdbool.h>

#include "types.h"
#include "struct_decls.h"

// A picture of the game's 4-bit tiles, 32 across (four tiles a row) and rows high, in the sixteen colours given, as
// the port's 16-bit pixels: colour 0 is nothing. out is stride wide. The one decoder of icons (items, ribbons,
// Pokémon in menus, the party and the Box).
void PcUi_DecodeIconTiles(const u8 *tiles, const u16 *colors, u32 rows, u16 *out, u32 stride);
void PcUi_ItemIcon(u32 item, u32 slot, float x, float y, float size);
void PcUi_RibbonIcon(u32 chars, u32 palette, u32 slot, float x, float y, float size);
void PcUi_SpeciesIcon(u32 species, u32 form, u32 sex, u32 slot, float x, float y, float size);
void PcUi_PokemonIcon(PartyPkm *pkm, u32 slot, float x, float y, float size);
// Which picture of the icons' archive a Pokémon has, which of its palettes, and its sex: the game reads files to tell
typedef struct {
    u32 icon, palette, sex;
} PcUiPokemonFacts;
PcUiPokemonFacts PcUi_PokemonFacts(BoxPkm *box);
// As PML_MoveGetParam, which opens a file each time it is asked outside a battle: for what is asked every tick
u32 PcUi_MoveParam(u32 move, u32 param);
// As PML_UtilGetPkmLvExp, which opens one too
u32 PcUi_LevelExp(u32 species, u32 form, u32 level);
// The species' front picture, trimmed to what shows of it: its middle at center, its feet on floor, scale times the
// game's size. One at a time, in the screen's own picture.
void PcUi_PokemonPicture(u32 species, float center, float floor, float scale, float depth);
// The same of one Pokémon as it is, twice to four times the game's size: the most that keeps it within room each way
void PcUi_PokemonFront(u32 species, u32 form, u32 sex, bool rare, bool egg, float center, float floor, float room, float depth);
// The same picture for a screen that draws it itself: at the corner of the screen's own picture, of which shown is what
// is not empty. False if there is none.
bool PcUi_LoadPokemonFront(u32 species, u32 form, u32 sex, bool rare, SDL_Rect *shown);
void PcUi_BattleGender(u32 sex, float x, float y, float height);

void PcUi_TypeBadge(u32 type, u32 slot, u32 language, float x, float y, float width, float height);
void PcUi_CenteredTypeBadge(u32 type, u32 slot, u32 language, float x, float y, float width, float height);

#endif
