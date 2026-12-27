#ifndef POKEBW2_PC_UI_INPUT_H
#define POKEBW2_PC_UI_INPUT_H

#include "ui_layout.h"
#include "video.h"

typedef struct {
    const void *owner;
    unsigned phase;
    Uint16 pendingKeys, previousKeys;
    // Keys that were already down when this owner took over: they are not its keys until they have been let go
    Uint16 carried;
    PcUiAction action;
} PcUiInput;
// For a screen that keeps its own previous keys: what to set them to when it opens, so that a key held from the
// screen before is not a press in this one (every key counts as already down until it is seen up), and how long
// a direction counts as held (not due again until the repeat delay)
enum { PC_UI_KEYS_CARRIED = 0xffff, PC_UI_HELD_CARRIED = 1 };
// A new owner starts with every key carried (see above); a new phase of the same owner keeps what is held.
void PcUiInput_Sync(PcUiInput *input, const void *owner, unsigned phase);
bool PcUiInput_Event(PcUiInput *input, PcVideo *video, const SDL_Event *event);
Uint16 PcUiInput_Read(PcUiInput *input, Uint16 keys, Uint16 *pressed, PcUiAction *action);
// A click on a row of a list whose cursor the game keeps: the cursor is walked there with the game's own keys and
// then confirmed, so the list and its limits stay the game's. target is the row asked for, or -1 for none.
typedef struct {
    int target, from;
    unsigned phase, waited;
    // Only moves there, and confirms nothing
    bool stay;
} PcUiWalk;
// The keys to give the game this tick: the player's, or the walk's while one is under way. cursor is where the game
// has it now; back and forward are the keys that move it to a lower and a higher row.
Uint16 PcUiWalk_Keys(PcUiWalk *walk, int cursor, Uint16 keys, Uint16 back, Uint16 forward);
// How a held direction repeats, the same in every screen of the port: at once, then again every PC_UI_REPEAT_STEP
// ticks once it has been held PC_UI_REPEAT_DELAY. held is how many ticks the same directions have been down (0 on
// the tick they go down). A screen counts its own held ticks; the timing is only here.
enum { PC_UI_REPEAT_DELAY = 20, PC_UI_REPEAT_STEP = 5 };
static inline bool PcUi_RepeatHeld(unsigned held) {
    return held >= PC_UI_REPEAT_DELAY && held % PC_UI_REPEAT_STEP == 0;
}
static inline bool PcUi_RepeatDue(unsigned held) {
    return held == 0 || PcUi_RepeatHeld(held);
}
// The directions that act this tick: pressed ones at once, held ones by the timing above. A screen keeps one PcUiRepeat
// and gives it the keys of every tick; { .previous = PC_UI_KEYS_CARRIED } when it opens leaves out what is still held.
typedef struct {
    Uint16 previous;
    unsigned held;
} PcUiRepeat;
Uint16 PcUiRepeat_Read(PcUiRepeat *repeat, Uint16 keys);
// Where a direction takes the cursor among entries drawn in reading order, columns to a row; a list is one column. Up and
// down go round their own column, left and right round their own row, and neither ever stops on an empty place.
int PcUi_GridMove(int cursor, int count, int columns, Uint16 directions);
// While a walk is under way its steps are not the player's and are not to be heard (pc/audio.c). BeginTick comes before
// the screens read the tick's keys.
void PcUiWalk_BeginTick(void);
bool PcUiWalk_UnderWay(void);
// For a screen that walks the cursor its own way
void PcUiWalk_Mute(void);
Uint16 PcUi_EventKey(const SDL_Event *event);
// A key of a menu: the host's own keys, then the player's bindings, then the menu shortcuts for keys bound to
// nothing (pc/ui_input.c says which). PcUi_MenuKeyLabel names the key that gives a button by the same rule, for hints.
Uint16 PcUi_MenuEventKey(const SDL_Event *event);
const char *PcUi_MenuKeyLabel(Uint16 button);
// Why a key cannot be bound to a button, or NULL if it can: the host's own keys (Escape, F2, F3, F10, F12) can be
// bound to nothing, Enter only to A or START, an arrow only to its own direction. The Settings screen asks before
// it takes a key.
const char *PcUi_BindingRefusal(SDL_Scancode code, Uint16 button);
// A screen's own key (Tab, V, ...): true for a fresh press of it while the player has bound the key to nothing and
// no menu rule takes it. A screen never tests a scancode any other way.
bool PcUi_KeyFree(SDL_Scancode code);
bool PcUi_HostShortcut(const SDL_Event *event, SDL_Scancode code);
Uint16 PcUi_KeyboardPad(bool menu);

#endif
