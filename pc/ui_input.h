#ifndef POKEBW2_PC_UI_INPUT_H
#define POKEBW2_PC_UI_INPUT_H

#include "ui_layout.h"
#include "video.h"

typedef struct {
    const void *owner;
    unsigned phase;
    Uint16 pendingKeys, previousKeys;
    PcUiAction action;
} PcUiInput;
void PcUiInput_Sync(PcUiInput *input, const void *owner, unsigned phase);
bool PcUiInput_Event(PcUiInput *input, PcVideo *video, const SDL_Event *event);
Uint16 PcUiInput_Read(PcUiInput *input, Uint16 keys, Uint16 *pressed, PcUiAction *action);
// A click on a row of a list whose cursor the game keeps: the cursor is walked there with the game's own keys and
// then confirmed, so the list and its limits stay the game's. target is the row asked for, or -1 for none.
typedef struct {
    int target, from;
    unsigned phase, waited;
} PcUiWalk;
// The keys to give the game this tick: the player's, or the walk's while one is under way. cursor is where the game
// has it now; back and forward are the keys that move it to a lower and a higher row.
Uint16 PcUiWalk_Keys(PcUiWalk *walk, int cursor, Uint16 keys, Uint16 back, Uint16 forward);
Uint16 PcUi_EventKey(const SDL_Event *event);
// A key of a menu: the host's own keys, then the player's bindings, then the menu shortcuts for keys bound to
// nothing (pc/ui_input.c says which). PcUi_MenuKeyLabel names the key that gives a button by the same rule, for hints.
Uint16 PcUi_MenuEventKey(const SDL_Event *event);
const char *PcUi_MenuKeyLabel(Uint16 button);
Uint16 PcUi_KeyboardPad(bool menu);

#endif
