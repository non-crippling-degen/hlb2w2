#include "../ui_components.h"
#include "../ui_input.h"
#include "../settings.h"
#include "check.h"
#include "gfl/key.h"
#include <stdio.h>
#include <string.h>

static PcUiAction pointerAction;
static const void *pointerOwner;
static unsigned pointerPhase;
static bool keyboard[SDL_SCANCODE_COUNT];

const bool *SDL_GetKeyboardState(int *count) {
    if (count)
        *count = SDL_SCANCODE_COUNT;
    return keyboard;
}

PcUiAction PcUi_PointerAction(PcVideo *video, const SDL_Event *event, const void *owner, unsigned phase) {
    (void)video;
    (void)event;
    CHECK(owner == pointerOwner && phase == pointerPhase);
    return pointerAction;
}

// One tick of an owner's input: the keys held, and what it is given of them
typedef struct {
    Uint16 held, given, pressed;
} Tick;

static void Ticks(PcUiInput *input, const Tick *ticks, unsigned count) {
    for (unsigned i = 0; i < count; i++) {
        Uint16 pressed;
        PcUiAction action;
        CHECK(PcUiInput_Read(input, ticks[i].held, &pressed, &action) == ticks[i].given);
        CHECK(pressed == ticks[i].pressed && action.kind == PC_UI_ACTION_NONE);
    }
}
#define TICKS(input, ...)                                                                                              \
    Ticks(input, (const Tick[]){ __VA_ARGS__ }, sizeof((const Tick[]){ __VA_ARGS__ }) / sizeof(Tick))

static void Ownership(void) {
    int owner = 0, nextOwner = 0;
    PcUiInput input = { 0 };
    PcUiInput_Sync(&input, &owner, 1);
    input.pendingKeys = PAD_BUTTON_A;
    input.action = (PcUiAction){ PC_UI_ACTION_ROW, 3 };
    PcUiInput_Sync(&input, &owner, 1);
    Uint16 pressed;
    PcUiAction action;
    // R was already down when this owner took over: it is not its key. A came by an event since: it is.
    CHECK(PcUiInput_Read(&input, PAD_BUTTON_R, &pressed, &action) == PAD_BUTTON_A && pressed == PAD_BUTTON_A);
    CHECK(action.kind == PC_UI_ACTION_ROW && action.value == 3);
    // Still held: still not its key, however long
    for (int tick = 0; tick < 100; tick++)
        TICKS(&input, { PAD_BUTTON_R, 0, 0 });
    // Let go and pressed again: a press like any other; another key pressed meanwhile was never carried
    TICKS(&input, { PAD_BUTTON_B, PAD_BUTTON_B, PAD_BUTTON_B }, { PAD_BUTTON_R, PAD_BUTTON_R, PAD_BUTTON_R },
          { PAD_BUTTON_R, PAD_BUTTON_R, 0 });
    // A new phase of the same owner: what is held stays held and is no new press; what was pending is dropped
    input.pendingKeys = PAD_BUTTON_A;
    input.action = (PcUiAction){ PC_UI_ACTION_ROW, 5 };
    PcUiInput_Sync(&input, &owner, 2);
    TICKS(&input, { PAD_BUTTON_R, PAD_BUTTON_R, 0 });
    // Another owner: nothing pending or held from the one before reaches it, the confirming key least of all
    input.pendingKeys = PAD_BUTTON_A;
    input.action = (PcUiAction){ PC_UI_ACTION_TAB, 1 };
    PcUiInput_Sync(&input, &nextOwner, 2);
    TICKS(&input, { PAD_BUTTON_A | PAD_BUTTON_R, 0, 0 }, { PAD_BUTTON_A, 0, 0 }, { 0, 0, 0 },
          { PAD_BUTTON_A, PAD_BUTTON_A, PAD_BUTTON_A }, { 0, 0, 0 });
}

// What Settings may not bind: the host's own keys to anything, Enter to anything but A or START, an arrow to
// anything but its own direction; everything else to anything
static void Refusals(void) {
    static const struct {
        SDL_Scancode key;
        Uint16 button;
        bool refused;
    } cases[] = {
        { SDL_SCANCODE_ESCAPE, PAD_BUTTON_B, true },          { SDL_SCANCODE_F10, PAD_BUTTON_X, true },
        { SDL_SCANCODE_F2, PAD_BUTTON_A, true },              { SDL_SCANCODE_F12, PAD_BUTTON_START, true },
        { SDL_SCANCODE_RETURN, PAD_BUTTON_START, false },     { SDL_SCANCODE_RETURN, PAD_BUTTON_A, false },
        { SDL_SCANCODE_RETURN, PAD_BUTTON_B, true },          { SDL_SCANCODE_RETURN, PAD_BUTTON_SELECT, true },
        { SDL_SCANCODE_UP, PAD_KEY_UP, false },               { SDL_SCANCODE_UP, PAD_KEY_DOWN, true },
        { SDL_SCANCODE_LEFT, PAD_BUTTON_L, true },            { SDL_SCANCODE_RIGHT, PAD_KEY_RIGHT, false },
        { SDL_SCANCODE_A, PAD_BUTTON_Y, false },              { SDL_SCANCODE_BACKSPACE, PAD_BUTTON_SELECT, false },
        { SDL_SCANCODE_TAB, PAD_BUTTON_R, false },            { SDL_SCANCODE_SPACE, PAD_BUTTON_A, false },
    };
    for (unsigned i = 0; i < SDL_arraysize(cases); i++)
        CHECK((PcUi_BindingRefusal(cases[i].key, cases[i].button) != NULL) == cases[i].refused);
    // The defaults themselves are all allowed
    for (unsigned slot = 0; slot < PC_SETTINGS_KEYS; slot++)
        CHECK(!PcUi_BindingRefusal((SDL_Scancode)PcSettings_Get()->keys[slot], PcSettings_SlotButton(slot)) || slot == 8 || slot == 6);
}

// Hints name the key that acts: a bound key the menu does not keep for itself, else the host's, else a shortcut
static void Hints(void) {
    static const struct {
        Uint16 button;
        const char *label;
    } hints[] = {
        { PAD_BUTTON_Y, "A" }, { PAD_BUTTON_L, "D" }, { PAD_BUTTON_X, "F" }, { PAD_BUTTON_R, "W" },
        { PAD_BUTTON_SELECT, "Bksp" }, { PAD_BUTTON_A, "Z" }, { PAD_BUTTON_B, "X" },
        // START is bound to Enter, which confirms in a menu: its hint is the shortcut that does give START there
        { PAD_BUTTON_START, "T" },
    };
    for (unsigned i = 0; i < SDL_arraysize(hints); i++)
        CHECK(!strcmp(PcUi_MenuKeyLabel(hints[i].button), hints[i].label));
    // Outside menus the binding is the binding
    CHECK(PcSettings_Key(SDL_SCANCODE_RETURN) == PAD_BUTTON_START && !strcmp(PcSettings_KeyLabel(PAD_BUTTON_START), "Enter"));
}

static SDL_Event KeyDown(SDL_Scancode code) {
    SDL_Event event = { .key = { .type = SDL_EVENT_KEY_DOWN } };
    event.key.scancode = code;
    return event;
}

// A screen's own keys: free while bound to nothing, not while bound, never a host key or a shortcut's key
static void ScreenKeys(void) {
    static const SDL_Scancode free[] = { SDL_SCANCODE_TAB, SDL_SCANCODE_V, SDL_SCANCODE_Q };
    static const SDL_Scancode taken[] = { SDL_SCANCODE_D, SDL_SCANCODE_F,  SDL_SCANCODE_RETURN,
                                          SDL_SCANCODE_T, SDL_SCANCODE_UP, SDL_SCANCODE_UNKNOWN };
    for (unsigned i = 0; i < SDL_arraysize(free); i++)
        CHECK(PcUi_KeyFree(free[i]));
    for (unsigned i = 0; i < SDL_arraysize(taken); i++)
        CHECK(!PcUi_KeyFree(taken[i]));
    SDL_Event event = KeyDown(SDL_SCANCODE_V);
    CHECK(PcUi_HostShortcut(&event, SDL_SCANCODE_V) && !PcUi_HostShortcut(&event, SDL_SCANCODE_TAB));
    event.key.repeat = true;
    CHECK(!PcUi_HostShortcut(&event, SDL_SCANCODE_V));
    event = KeyDown(SDL_SCANCODE_D);
    CHECK(!PcUi_HostShortcut(&event, SDL_SCANCODE_D));
}

// Held keys and key events give the same button for every key there is: one resolver. Enter and Escape are read when
// held whatever is bound (START has Enter here; with START moved away Enter still confirms).
static void OneResolver(void) {
    keyboard[SDL_SCANCODE_ESCAPE] = true;
    CHECK(PcUi_KeyboardPad(false) & PAD_BUTTON_B);
    keyboard[SDL_SCANCODE_ESCAPE] = false;
    for (int code = 1; code < SDL_SCANCODE_COUNT; code++) {
        const SDL_Event event = KeyDown((SDL_Scancode)code);
        const Uint16 byEvent = PcUi_MenuEventKey(&event);
        keyboard[code] = true;
        CHECK(PcUi_KeyboardPad(true) == byEvent);
        keyboard[code] = false;
    }
    keyboard[SDL_SCANCODE_RETURN] = true;
    CHECK(PcUi_KeyboardPad(true) == PAD_BUTTON_A);
    keyboard[SDL_SCANCODE_RETURN] = false;
    static const struct {
        SDL_Scancode key;
        Uint16 button;
    } bindings[] = { { SDL_SCANCODE_RETURN, PAD_BUTTON_A }, { SDL_SCANCODE_Z, PAD_BUTTON_A },
                     { SDL_SCANCODE_ESCAPE, PAD_BUTTON_B }, { SDL_SCANCODE_X, PAD_BUTTON_B },
                     // A is the player's key for Y (the default): the shortcut for SELECT does not take it
                     { SDL_SCANCODE_A, PAD_BUTTON_Y },      { SDL_SCANCODE_BACKSPACE, PAD_BUTTON_SELECT },
                     // D was bound to L for this run (POKEBW2_TEST_REBIND): the shortcut for Y does not take it,
                     // and Q, which L had, is bound to nothing now
                     { SDL_SCANCODE_D, PAD_BUTTON_L },      { SDL_SCANCODE_Q, 0 },
                     // T is bound to nothing: its shortcut stands. Tab is a screen's own key, never a button
                     { SDL_SCANCODE_T, PAD_BUTTON_START },  { SDL_SCANCODE_W, PAD_BUTTON_R },
                     { SDL_SCANCODE_TAB, 0 },               { SDL_SCANCODE_F, PAD_BUTTON_X },
                     { SDL_SCANCODE_S, 0 } };
    for (unsigned i = 0; i < SDL_arraysize(bindings); i++) {
        SDL_Event event = KeyDown(bindings[i].key);
        CHECK(PcUi_MenuEventKey(&event) == bindings[i].button);
        event.key.repeat = true;
        CHECK(!PcUi_MenuEventKey(&event));
        keyboard[bindings[i].key] = true;
        CHECK(PcUi_KeyboardPad(true) == bindings[i].button);
        CHECK(PcUi_KeyboardPad(true) == bindings[i].button);
        keyboard[bindings[i].key] = false;
        CHECK(!PcUi_KeyboardPad(true));
    }
}

// A held direction: at once, nothing for the delay, then every step
static void Timing(void) {
    unsigned moves = 0;
    for (unsigned held = 0; held < 60; held++)
        moves += PcUi_RepeatDue(held);
    CHECK(PcUi_RepeatDue(0) && !PcUi_RepeatDue(1) && !PcUi_RepeatDue(PC_UI_REPEAT_DELAY - 1) && PcUi_RepeatDue(PC_UI_REPEAT_DELAY));
    CHECK(moves == 1 + (60 - PC_UI_REPEAT_DELAY + PC_UI_REPEAT_STEP - 1) / PC_UI_REPEAT_STEP && !PcUi_RepeatHeld(0));
}

// The wheel moves up and down, and a click takes what stands under it in the owner's current phase
static void Pointer(void) {
    SDL_Event event = { .wheel = { .type = SDL_EVENT_MOUSE_WHEEL } };
    CHECK(!PcUi_MenuEventKey(&event));
    event.wheel.y = 1;
    CHECK(PcUi_MenuEventKey(&event) == PAD_KEY_UP);
    event.wheel.y = -1;
    CHECK(PcUi_MenuEventKey(&event) == PAD_KEY_DOWN);

    int owner = 0;
    PcUiInput input = { 0 };
    PcUiInput_Sync(&input, &owner, 2);
    pointerOwner = &owner;
    pointerPhase = 2;
    Uint16 pressed;
    PcUiAction action;
    event = (SDL_Event){ .button = { .type = SDL_EVENT_MOUSE_BUTTON_DOWN, .button = SDL_BUTTON_LEFT } };
    pointerAction = (PcUiAction){ PC_UI_ACTION_ROW, 4 };
    CHECK(PcUiInput_Event(&input, NULL, &event));
    CHECK(!PcUiInput_Read(&input, 0, &pressed, &action));
    CHECK(action.kind == PC_UI_ACTION_ROW && action.value == 4);
    pointerAction = (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A };
    CHECK(PcUiInput_Event(&input, NULL, &event));
    CHECK(PcUiInput_Read(&input, 0, &pressed, &action) == PAD_BUTTON_A);
    CHECK(pressed == PAD_BUTTON_A && action.kind == PC_UI_ACTION_NONE);
    event.button.button = SDL_BUTTON_RIGHT;
    CHECK(!PcUiInput_Event(&input, NULL, &event));
    // A key's event is the owner's, and its key is given at the next read only
    event = KeyDown(SDL_SCANCODE_RETURN);
    CHECK(PcUiInput_Event(&input, NULL, &event));
    CHECK(PcUiInput_Read(&input, 0, &pressed, &action) == PAD_BUTTON_A);
    CHECK(!PcUiInput_Read(&input, 0, &pressed, &action) && !pressed);
    event = (SDL_Event){ .motion = { .type = SDL_EVENT_MOUSE_MOTION } };
    CHECK(!PcUiInput_Event(&input, NULL, &event));
}

static void Walks(void) {
    // A click on a row walks the game's cursor there with the game's own keys and then confirms. A stand-in list
    // that reads a press when a key goes down, as the game's lists do, ends on the row, confirmed once.
    PcUiWalk walk = { .target = 5 };
    int cursor = 1, confirmed = 0;
    Uint16 before = 0;
    for (unsigned tick = 0; tick < 60; tick++) {
        // The player's own keys are held back while the walk is under way
        Uint16 given = PcUiWalk_Keys(&walk, cursor, PAD_BUTTON_B | PAD_KEY_UP, PAD_KEY_UP, PAD_KEY_DOWN);
        Uint16 down = given & ~before;
        before = given;
        if (walk.target >= 0 || confirmed == 0)
            CHECK(!(given & PAD_BUTTON_B) || walk.target < 0);
        if (down & PAD_KEY_DOWN)
            cursor++;
        if (down & PAD_KEY_UP && walk.target >= 0)
            cursor--;
        if (down & PAD_BUTTON_A)
            confirmed++;
        if (walk.target < 0)
            break;
    }
    CHECK(cursor == 5 && confirmed == 1 && walk.target < 0);
    // Backwards too
    walk = (PcUiWalk){ .target = 0 };
    before = 0;
    confirmed = 0;
    for (unsigned tick = 0; tick < 60 && walk.target >= 0; tick++) {
        Uint16 given = PcUiWalk_Keys(&walk, cursor, 0, PAD_KEY_UP, PAD_KEY_DOWN);
        Uint16 down = given & ~before;
        before = given;
        cursor -= (down & PAD_KEY_UP) != 0;
        confirmed += (down & PAD_BUTTON_A) != 0;
    }
    CHECK(cursor == 0 && confirmed == 1);
    // A walk that only moves confirms nothing
    walk = (PcUiWalk){ .target = 2, .stay = true };
    before = 0;
    confirmed = 0;
    for (unsigned tick = 0; tick < 60 && walk.target >= 0; tick++) {
        Uint16 given = PcUiWalk_Keys(&walk, cursor, 0, PAD_KEY_UP, PAD_KEY_DOWN);
        Uint16 down = given & ~before;
        before = given;
        cursor += (down & PAD_KEY_DOWN) != 0;
        confirmed += (down & PAD_BUTTON_A) != 0;
    }
    CHECK(cursor == 2 && confirmed == 0 && walk.target < 0);
    // A cursor that will not move is given up on, without a confirmation, and the keys are the player's again
    walk = (PcUiWalk){ .target = 3 };
    confirmed = 0;
    for (unsigned tick = 0; tick < 200 && walk.target >= 0; tick++)
        confirmed += (PcUiWalk_Keys(&walk, 0, 0, PAD_KEY_UP, PAD_KEY_DOWN) & PAD_BUTTON_A) != 0;
    CHECK(walk.target < 0 && confirmed == 0);
    CHECK(PcUiWalk_Keys(&walk, 0, PAD_BUTTON_B, PAD_KEY_UP, PAD_KEY_DOWN) == PAD_BUTTON_B);
    // The steps of a walk are not heard; a new tick starts with none
    PcUiWalk_BeginTick();
    CHECK(!PcUiWalk_UnderWay());
    walk = (PcUiWalk){ .target = 1 };
    PcUiWalk_Keys(&walk, 0, 0, PAD_KEY_UP, PAD_KEY_DOWN);
    CHECK(PcUiWalk_UnderWay());
    PcUiWalk_BeginTick();
    CHECK(!PcUiWalk_UnderWay());
}

static void Repeats(void) {
    // A direction acts at once, then after the delay; what was held when the screen opened is no press
    PcUiRepeat repeat = { 0 };
    CHECK(PcUiRepeat_Read(&repeat, PAD_KEY_DOWN) == PAD_KEY_DOWN);
    unsigned steps = 0;
    for (unsigned tick = 1; tick <= PC_UI_REPEAT_DELAY + PC_UI_REPEAT_STEP; tick++)
        steps += PcUiRepeat_Read(&repeat, PAD_KEY_DOWN) == PAD_KEY_DOWN;
    CHECK(steps == 2);
    CHECK(PcUiRepeat_Read(&repeat, PAD_KEY_DOWN | PAD_KEY_LEFT) == PAD_KEY_LEFT);
    CHECK(PcUiRepeat_Read(&repeat, PAD_BUTTON_A) == 0);
    repeat = (PcUiRepeat){ .previous = PC_UI_KEYS_CARRIED };
    CHECK(PcUiRepeat_Read(&repeat, PAD_KEY_UP) == 0);
    CHECK(PcUiRepeat_Read(&repeat, 0) == 0 && PcUiRepeat_Read(&repeat, PAD_KEY_UP) == PAD_KEY_UP);
}

static void Grids(void) {
    // A list goes round, and left and right do nothing in it
    CHECK(PcUi_GridMove(4, 5, 1, PAD_KEY_DOWN) == 0 && PcUi_GridMove(0, 5, 1, PAD_KEY_UP) == 4);
    CHECK(PcUi_GridMove(2, 5, 1, PAD_KEY_LEFT) == 2 && PcUi_GridMove(2, 5, 1, PAD_KEY_RIGHT) == 2);
    // Five entries in two columns: 0 1 / 2 3 / 4
    CHECK(PcUi_GridMove(3, 5, 2, PAD_KEY_DOWN) == 1 && PcUi_GridMove(1, 5, 2, PAD_KEY_UP) == 3);
    CHECK(PcUi_GridMove(4, 5, 2, PAD_KEY_DOWN) == 0 && PcUi_GridMove(0, 5, 2, PAD_KEY_UP) == 4);
    CHECK(PcUi_GridMove(1, 5, 2, PAD_KEY_RIGHT) == 0 && PcUi_GridMove(2, 5, 2, PAD_KEY_LEFT) == 3);
    CHECK(PcUi_GridMove(4, 5, 2, PAD_KEY_RIGHT) == 4 && PcUi_GridMove(0, 0, 2, PAD_KEY_DOWN) == 0);
}

int main(void) {
    // L on D and X on F for the whole run: bindings the shortcuts must give way to
    SDL_setenv_unsafe("POKEBW2_TEST_REBIND", "8:D,6:F", 1);
    OneResolver();
    Ownership();
    Refusals();
    Hints();
    ScreenKeys();
    Timing();
    Pointer();
    Walks();
    Repeats();
    Grids();
    puts("Menu input: owner/phase isolation, held-key edges and key bindings pass");
    return 0;
}
