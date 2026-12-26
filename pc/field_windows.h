#ifndef POKEBW2_PC_FIELD_WINDOWS_H
#define POKEBW2_PC_FIELD_WINDOWS_H
#include "dialogue_text.h"

// The game's other small windows over the field: the money, and every framed window on the field's two message layers
// that the port has no words of its own for (the survey's board, the C-Gear's warning, a crowd's calls, a Pokémon shown
// to the player). The money is written by the port. The others are found on the layers by their frames and stand where the
// game put them: the port's panel, and on it the game's own print, enlarged as the dialogue's letters are.

// Before the console's layers are drawn: finds the windows, once those the port draws otherwise (speech, choices) are off
// the layers, and takes them off the screen. show is false while none belongs on it.
void PcFieldWindows_Prepare(bool show);
bool PcFieldWindows_Any(void);
// Whether one of them has a sprite of the game's on it, which then goes over the port's panel
bool PcFieldWindows_HoldsSprite(void);
// How wide the money is, which stands at the right end under a message window at the top; 0 when it does not show
float PcFieldWindows_MoneyWidth(void);
// speechFoot is the lower edge of a message window at the top of the frame, PC_DIALOGUE_NO_FOOT without one. Returns the
// lower edge of what stands at the top right now, which the choices keep under.
float PcFieldWindows_Draw(Font *font, float speechFoot);

#endif
