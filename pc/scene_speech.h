#ifndef PC_SCENE_SPEECH_H
#define PC_SCENE_SPEECH_H

#include "dialogue_window.h"

// The words of the short scenes that print into a window of their own (section 14 of pc/UI_DESIGN.md): a Pokémon that
// evolves, an Egg that hatches, the nickname of a Pokémon just caught, a lost battle, and saving after the ending. None of
// them lets anyone ask for its text, so it is read where the console shows it: the letters' pixels in the window's tiles.
// They are the game's own glyphs, and pc/dialogue_window.c draws them in its window at the size of all dialogue.

// One of these scenes is running: a click is a key or an answer, never a touch on the console's lower screen
bool PcSceneSpeech_IsActive(void);
// The message on the console's screen, or false. What it points at stays good until the next call.
bool PcSceneSpeech_Read(PcDialogueSpec *spec);
// The layers of the upper screen the port's window stands in for
unsigned PcSceneSpeech_HiddenLayers(void);
// The two answers a scene offers, or false; the cursor is -1 while the game shows none
bool PcSceneSpeech_Choices(PcDialogueChoices *choices);
// Takes an answer as a touch on its button, or false where they are a list, whose cursor is to be moved
bool PcSceneSpeech_Touch(int row);

#endif
