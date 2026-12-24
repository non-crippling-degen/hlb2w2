#ifndef POKEBW2_PC_TALK_FRAME_H
#define POKEBW2_PC_TALK_FRAME_H
#include "types.h"

// The frames of the field's message windows, drawn here in place of the game's: a heavy black line, a grey one inside
// it and corners cut in steps. They are loaded over the game's tiles once it has loaded its own, and use colours its
// palettes already have, so every window keeps its place, its text and its behaviour.
//
// The speech balloon's frame, whose tiles follow firstChar: a corner, the join with the tail, the top and the left
void PcTalkFrame_LoadTalk(u8 bg, u16 firstChar);
// A system message box's nine tiles: dark is the field's own box, light the one with the balloon's colours
void PcTalkFrame_LoadSystem(u8 bg, u16 firstChar, BOOL light);
// The four corners of the list windows' frame, the one choices are offered in
void PcTalkFrame_LoadList(u8 bg, u16 firstChar);
#endif
