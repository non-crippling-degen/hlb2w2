#include "ui_input.h"
#include "gfl/key.h"
#include "settings.h"
#include "ui_components.h"

// How a key becomes a button in a menu, in this order and nowhere else:
//   1. the host's own keys, which no binding changes: Enter confirms, Escape goes back, the arrows move
//      (PcUi_EventKey);
//   2. what the player bound, first or second key (PcSettings_Key);
//   3. the menu shortcuts below, for a key the player has bound to nothing: T, A and D stand for START, SELECT and
//      Y, so that a menu can be worked with one hand whatever START and SELECT are bound to.
// A key the player bound is never taken by a shortcut. Hints are named by the same rule (PcUi_MenuKeyLabel), so a
// hint and the key that acts cannot disagree. Key events and held-key polling both come through here
// (PcUi_MenuEventKey, PcUi_KeyboardPad), so one press is one button whichever way a screen reads it.
//
// A screen's own keys (Tab for the next page, V for the back view and the like) are the host's too, but only while
// the player has given the key no button: PcUi_HostShortcut. They are never also a button.
typedef struct {
    SDL_Scancode key;
    Uint16 button;
} KeyButton;
static const KeyButton hostKeys[] = { { SDL_SCANCODE_RETURN, PAD_BUTTON_A }, { SDL_SCANCODE_ESCAPE, PAD_BUTTON_B },
                                      { SDL_SCANCODE_UP, PAD_KEY_UP },       { SDL_SCANCODE_DOWN, PAD_KEY_DOWN },
                                      { SDL_SCANCODE_LEFT, PAD_KEY_LEFT },   { SDL_SCANCODE_RIGHT, PAD_KEY_RIGHT } };
static const KeyButton shortcuts[] = { { SDL_SCANCODE_T, PAD_BUTTON_START },
                                       { SDL_SCANCODE_A, PAD_BUTTON_SELECT },
                                       { SDL_SCANCODE_D, PAD_BUTTON_Y } };

static Uint16 ButtonIn(const KeyButton *keys, size_t count, SDL_Scancode code) {
    for (size_t i = 0; i < count; i++)
        if (keys[i].key == code)
            return keys[i].button;
    return 0;
}
static Uint16 HostButton(SDL_Scancode code) {
    return ButtonIn(hostKeys, SDL_arraysize(hostKeys), code);
}
static Uint16 ShortcutButton(SDL_Scancode code) {
    return ButtonIn(shortcuts, SDL_arraysize(shortcuts), code);
}

// The host's own key, else what the player bound
static Uint16 GameButton(SDL_Scancode code) {
    const Uint16 host = HostButton(code);
    return host ? host : PcSettings_Key(code);
}
// The same, else a menu's shortcut
static Uint16 MenuButton(SDL_Scancode code) {
    const Uint16 button = GameButton(code);
    return button ? button : ShortcutButton(code);
}

Uint16 PcUi_EventKey(const SDL_Event *event) {
    if (event->type == SDL_EVENT_MOUSE_WHEEL) {
        const float turn = PcSettings_Get()->invertWheel ? -event->wheel.y : event->wheel.y;
        return turn > 0 ? PAD_KEY_UP : turn < 0 ? PAD_KEY_DOWN : 0;
    }
    return event->type == SDL_EVENT_KEY_DOWN && !event->key.repeat ? GameButton(event->key.scancode) : 0;
}

Uint16 PcUi_MenuEventKey(const SDL_Event *event) {
    const Uint16 button = PcUi_EventKey(event);
    if (button || event->type != SDL_EVENT_KEY_DOWN || event->key.repeat)
        return button;
    return ShortcutButton(event->key.scancode);
}

bool PcUi_KeyFree(SDL_Scancode code) {
    return code && !MenuButton(code);
}

bool PcUi_HostShortcut(const SDL_Event *event, SDL_Scancode code) {
    return event->type == SDL_EVENT_KEY_DOWN && !event->key.repeat && event->key.scancode == code && PcUi_KeyFree(code);
}

const char *PcUi_BindingRefusal(SDL_Scancode code, Uint16 button) {
    // The host's own keys keep their work in every menu, so a binding that would never act there, or that would take
    // a key the host needs, is not accepted
    switch (code) {
    case SDL_SCANCODE_ESCAPE:
        return "Escape always goes back. Choose another key.";
    case SDL_SCANCODE_F2:
    case SDL_SCANCODE_F3:
    case SDL_SCANCODE_F10:
    case SDL_SCANCODE_F12:
        return "F2, F3, F10 and F12 are the host's own keys. Choose another key.";
    case SDL_SCANCODE_RETURN:
        return button == PAD_BUTTON_START || button == PAD_BUTTON_A ? NULL : "Enter confirms in every menu: only A or START can have it.";
    case SDL_SCANCODE_UP:
        return button == PAD_KEY_UP ? NULL : "The arrows move in every menu: Up can only be Up.";
    case SDL_SCANCODE_DOWN:
        return button == PAD_KEY_DOWN ? NULL : "The arrows move in every menu: Down can only be Down.";
    case SDL_SCANCODE_LEFT:
        return button == PAD_KEY_LEFT ? NULL : "The arrows move in every menu: Left can only be Left.";
    case SDL_SCANCODE_RIGHT:
        return button == PAD_KEY_RIGHT ? NULL : "The arrows move in every menu: Right can only be Right.";
    default:
        return NULL;
    }
}

const char *PcUi_MenuKeyLabel(Uint16 button) {
    // A key bound to the button that a menu does not keep for itself
    const PcSettings *settings = PcSettings_Get();
    for (unsigned pass = 0; pass < 2; pass++)
        for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++) {
            SDL_Scancode code = (SDL_Scancode)(pass ? settings->alternate[i] : settings->keys[i]);
            if (code && !HostButton(code) && PcSettings_Key(code) == button)
                return PcSettings_CodeLabel(code);
        }
    // The host's own key for it
    if (button == PAD_BUTTON_A)
        return PcSettings_CodeLabel(SDL_SCANCODE_RETURN);
    if (button == PAD_BUTTON_B)
        return PcSettings_CodeLabel(SDL_SCANCODE_ESCAPE);
    // Its shortcut, while that key is bound to nothing
    for (unsigned i = 0; i < SDL_arraysize(shortcuts); i++)
        if (shortcuts[i].button == button && !PcSettings_Key(shortcuts[i].key))
            return PcSettings_CodeLabel(shortcuts[i].key);
    return "-";
}

Uint16 PcUi_KeyboardPad(bool menu) {
    if (!menu)
        return PcSettings_Keyboard() | PcSettings_Gamepad();
    // Every key held goes the way a key event of it would: the host's own are read whatever is bound, so that Enter
    // confirms in a menu even when START has another key
    int count = 0;
    const bool *down = SDL_GetKeyboardState(&count);
    Uint16 buttons = PcSettings_MenuGamepad();
    for (int code = SDL_SCANCODE_UNKNOWN + 1; code < count; code++)
        if (down[code])
            buttons |= MenuButton((SDL_Scancode)code);
    return buttons;
}

void PcUiInput_Sync(PcUiInput *input, const void *owner, unsigned phase) {
    if (input->owner == owner && input->phase == phase)
        return;
    PcUiInput fresh = { .owner = owner, .phase = phase, .carried = PC_UI_KEYS_CARRIED };
    // A new phase of the same owner drops what is pending and keeps what is held: a held page key must not become a
    // fresh press merely because that page changed
    if (input->owner == owner) {
        fresh.previousKeys = input->previousKeys;
        fresh.carried = input->carried;
    }
    *input = fresh;
}

bool PcUiInput_Event(PcUiInput *input, PcVideo *video, const SDL_Event *event) {
    input->pendingKeys |= PcUi_MenuEventKey(event);
    switch (event->type) {
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_MOUSE_WHEEL:
        return true;
    case SDL_EVENT_MOUSE_BUTTON_DOWN: {
        if (event->button.button != SDL_BUTTON_LEFT)
            return false;
        const PcUiAction clicked = PcUi_PointerAction(video, event, input->owner, input->phase);
        if (clicked.kind == PC_UI_ACTION_KEY)
            input->pendingKeys |= clicked.value;
        else if (clicked.kind != PC_UI_ACTION_NONE)
            input->action = clicked;
        return true;
    }
    default:
        return false;
    }
}

Uint16 PcUiInput_Read(PcUiInput *input, Uint16 keys, Uint16 *pressed, PcUiAction *action) {
    // What was down when the owner took over stays out until it is let go; what an event brought since is the
    // owner's own
    input->carried &= keys;
    const Uint16 given = (keys & ~input->carried) | input->pendingKeys;
    *pressed = given & ~input->previousKeys;
    *action = input->action;
    input->previousKeys = given;
    input->pendingKeys = 0;
    input->action = (PcUiAction){ 0 };
    return given;
}

Uint16 PcUiRepeat_Read(PcUiRepeat *repeat, Uint16 keys) {
    const Uint16 all = PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT;
    const Uint16 directions = keys & all, pressed = directions & ~repeat->previous;
    repeat->held = directions && !pressed && directions == (repeat->previous & all) ? repeat->held + 1 : 0;
    repeat->previous = keys;
    return pressed ? pressed : PcUi_RepeatHeld(repeat->held) ? directions : 0;
}

int PcUi_GridMove(int cursor, int count, int columns, Uint16 directions) {
    if (count <= 0)
        return cursor;
    const int column = cursor % columns, row = cursor / columns;
    const int rows = (count - column + columns - 1) / columns, width = SDL_min(columns, count - row * columns);
    if (directions & PAD_KEY_DOWN)
        return (row + 1) % rows * columns + column;
    if (directions & PAD_KEY_UP)
        return (row + rows - 1) % rows * columns + column;
    if (directions & PAD_KEY_RIGHT)
        return row * columns + (column + 1) % width;
    if (directions & PAD_KEY_LEFT)
        return row * columns + (column + width - 1) % width;
    return cursor;
}

static bool walkUnderWay;
void PcUiWalk_BeginTick(void) {
    walkUnderWay = false;
}
bool PcUiWalk_UnderWay(void) {
    return walkUnderWay;
}
void PcUiWalk_Mute(void) {
    walkUnderWay = true;
}

static Uint16 WalkKeys(PcUiWalk *walk, int cursor, Uint16 keys, Uint16 back, Uint16 forward) {
    if (walk->target < 0) {
        walk->phase = walk->waited = 0;
        return keys;
    }
    // A cursor that will not move is let be
    if (walk->waited > 40) {
        walk->target = -1;
        return keys;
    }
    keys &= ~(PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT | PAD_BUTTON_A | PAD_BUTTON_B);
    // Each step is a press held for two ticks and let go for two, which the game reads once whether it looks every
    // tick or every other.
    if (cursor == walk->target) {
        if (walk->phase % 4 >= 2) {
            walk->phase++;
            return keys;
        }
        walk->target = -1;
        return walk->stay ? keys : keys | PAD_BUTTON_A;
    }
    walk->waited = cursor == walk->from ? walk->waited + 1 : 0;
    walk->from = cursor;
    return walk->phase++ % 4 < 2 ? keys | (cursor < walk->target ? forward : back) : keys;
}

Uint16 PcUiWalk_Keys(PcUiWalk *walk, int cursor, Uint16 keys, Uint16 back, Uint16 forward) {
    keys = WalkKeys(walk, cursor, keys, back, forward);
    walkUnderWay |= walk->target >= 0;
    return keys;
}
