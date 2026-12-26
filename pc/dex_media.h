#ifndef POKEBW2_PC_DEX_MEDIA_H
#define POKEBW2_PC_DEX_MEDIA_H
#include "types.h"
#include <stdbool.h>

// How many Pokémon it holds at once
enum { PC_DEX_MEDIA_POKEMON = 6 };
void PcDexMedia_Free(void);
void PcDexMedia_Update(void);
void PcDexMedia_SetPokemon(unsigned slot, u16 species, u32 form, u32 sex, u32 rare, u32 personality, bool egg,
                           bool back);
void PcDexMedia_Play(bool play);
bool PcDexMedia_DrawPokemon(unsigned slot, float center, float floor, float width, float height);
// One of several standing together: scale times the game's size, in front of whatever is less near than depth (from there
// to 0.02 behind), its colours darkened to light of theirs. Their reflections are behind them all, at -0.40 to -0.38.
bool PcDexMedia_DrawOnStage(unsigned slot, float center, float floor, float scale, float depth, float light);
const u16 *PcDexMedia_Map(void);
void PcDexMedia_HighlightArea(u16 *pixels, u16 animation, int left, int top, u32 color);

#endif
