#include "settings_ui.h"
#include "app/config_panel.h"
#include "gfl/key.h"
#include "gfl/sound.h"
#include "save/config.h"
#include "ui_components.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include <math.h>

enum {
    CATEGORY_GAME,
    CATEGORY_GRAPHICS,
    CATEGORY_AUDIO,
    CATEGORY_KEYBOARD,
    CATEGORY_CONTROLLER,
    CATEGORY_ACCESSIBILITY,
    CATEGORY_COUNT
};
// What the screen's buttons ask for: the first three are the footer's, in its order
enum {
    DO_APPLY,
    DO_REVERT,
    DO_DEFAULTS,
    DO_MORE_BINDINGS,
    DO_KEY_BINDINGS,
    DO_MOUSE,
    DO_SWAP,
    DO_CANCEL,
    DO_PAD_DEVICE,
    DO_PAD_BINDINGS,
};
// A page of Bindings shows half the slots; a keyboard slot past the twelve is an alternate
enum { BINDING_ROWS = PC_SETTINGS_KEYS / 2, FOOTER_BUTTONS = 3, HELP_LINES = 5 };

static const Uint8 gameRows[] = { PC_SETTING_TEXT_SPEED,     PC_SETTING_BATTLE_SCENE, PC_SETTING_BATTLE_STYLE,
                                  PC_SETTING_SAVE_BEFORE_IR, PC_SETTING_FAST_FORWARD, PC_SETTING_HUD,
                                  PC_SETTING_QUIT_CONFIRM };
static const Uint8 graphicsRows[] = { PC_SETTING_FULLSCREEN,    PC_SETTING_RESOLUTION,    PC_SETTING_VSYNC,
                                      PC_SETTING_ANTIALIASING,  PC_SETTING_INTEGER_SCALE, PC_SETTING_SPRITE_FILTER,
                                      PC_SETTING_BATTLE_BACKGROUND, PC_SETTING_SHADOWS,   PC_SETTING_UI_SCALE };
static const Uint8 audioRows[] = { PC_SETTING_VOLUME, PC_SETTING_MUSIC, PC_SETTING_EFFECTS,
                                   PC_SETTING_CRIES,  PC_SETTING_SOUND, PC_SETTING_UNFOCUSED };
static const Uint8 mouseRows[] = { PC_SETTING_INVERT_WHEEL };
static const Uint8 deviceRows[] = { PC_SETTING_CONTROLLER, PC_SETTING_DEVICE, PC_SETTING_LEFT_STICK,
                                    PC_SETTING_DEADZONE };
static const Uint8 accessRows[] = { PC_SETTING_TEXT_SPEED, PC_SETTING_REDUCED_MOTION, PC_SETTING_HIGH_CONTRAST,
                                    PC_SETTING_SHOW_FPS };

// What stands beside a row that says nothing of its own
static const char *const generalHelp[HELP_LINES] = { "Adjust the original game's", "options. Apply changes here,",
                                                     "to save these preferences", "alongside your game data." };
// On the footer's buttons the display's page still speaks of VSync
static const char *const displayHelp[HELP_LINES] = { "Synchronize drawing with", "the display to avoid tearing.",
                                                     "Without it a picture shows", "sooner, but may tear." };
static const char *const audioHelp[HELP_LINES] = { "Music, sound effects and", "cries each have a volume",
                                                   "under the master volume.", "Apply to hear your changes." };
static const char *const keyHelp[HELP_LINES] = { "Select a binding, then press", "a key. Escape cancels.",
                                                 "Conflicts ask before swapping.", "Menus keep Enter, Esc, arrows.",
                                                 "Page Up / Down: more bindings." };
static const char *const mouseHelp[HELP_LINES] = { "Choose normal or reversed", "wheel navigation for menus.",
                                                   "Pointer movement and clicks", "follow the displayed canvas." };
static const char *const deviceHelp[HELP_LINES] = { "Choose a device, then Apply.", "The preview shows live input.",
                                                    "Menus: A confirm, B back.", "Y: Device / Bindings tab.",
                                                    "LB / RB: change category." };
static const char *const buttonHelp[HELP_LINES] = { "Select an action, then press", "a button. Escape cancels.",
                                                    "Menus: A confirm, B back.", "Y: Device / Bindings tab.",
                                                    "View: next bindings page." };

typedef struct {
    // The settings down the page, or NULL for a page of bindings
    const Uint8 *rows;
    unsigned count;
    const char *const *help;
} Page;
#define PAGE(rows, help) { rows, SDL_arraysize(rows), help }
// A kind of setting: one page, or two under tabs of their own, whose buttons ask for action and the one after it
static const struct {
    const char *title;
    const char *tabs[2];
    int action;
    Page pages[2];
} categories[CATEGORY_COUNT] = {
    [CATEGORY_GAME] = { "Game", .pages = { PAGE(gameRows, generalHelp) } },
    [CATEGORY_GRAPHICS] = { "Graphics", .pages = { PAGE(graphicsRows, displayHelp) } },
    [CATEGORY_AUDIO] = { "Audio", .pages = { PAGE(audioRows, audioHelp) } },
    [CATEGORY_KEYBOARD] = { "Keys & Mouse",
                            { "Bindings", "Mouse" },
                            DO_KEY_BINDINGS,
                            { { NULL, BINDING_ROWS, keyHelp }, PAGE(mouseRows, mouseHelp) } },
    [CATEGORY_CONTROLLER] = { "Controller",
                              { "Device", "Bindings" },
                              DO_PAD_DEVICE,
                              { PAGE(deviceRows, deviceHelp), { NULL, BINDING_ROWS, buttonHelp } } },
    [CATEGORY_ACCESSIBILITY] = { "Accessibility", .pages = { PAGE(accessRows, generalHelp) } },
};

static struct {
    PcUiInput input;
    // What the screen shows, and its game options as they were opened or last applied
    PcSettings draft, opened;
    unsigned category, row, column;
    // Which half of the bindings is shown, and which of its two pages each kind is on
    unsigned page;
    bool second[CATEGORY_COUNT];
    // The slot waiting for a key or button, the slot that already has what was pressed, and that key or button
    int binding, conflict;
    Uint16 candidate;
    // The cursor is on a strip of tabs: the kinds, or with pageTabs the two pages under Keys & Mouse and Controller
    bool sidebar, pageTabs, initialized, confirmClose;
    PcUiRepeat repeat;
    PcVideo *video;
    char message[256];
} ui;
// Opened from the main menu, before any game is loaded: the host's settings alone, with the menu's font
static struct {
    bool open;
    Font *font;
} host;

void PcSettingsUi_OpenHost(Font *font) {
    host.open = true;
    host.font = font;
    ui.initialized = false;
}
bool PcSettingsUi_HostOpen(void) {
    return host.open;
}
void PcSettingsUi_Reset(void) {
    SDL_zero(ui);
    ui.binding = -1;
    ui.conflict = -1;
}

static const Page *CurrentPage(void) {
    return &categories[ui.category].pages[ui.second[ui.category]];
}
static bool Bindings(void) {
    return !CurrentPage()->rows;
}
static bool HasPages(void) {
    return categories[ui.category].tabs[0];
}
// Where the cursor's numbers for the footer's buttons start: after the rows and the button that turns the bindings
static unsigned Footer(void) {
    return CurrentPage()->count + Bindings();
}
static const char *Label(unsigned row) {
    const Page *page = CurrentPage();
    return page->rows ? PcSettings_Spec(page->rows[row])->label : PcSettings_SlotName(row + ui.page * BINDING_ROWS);
}
static void Say(const char *message) {
    SDL_strlcpy(ui.message, message, sizeof(ui.message));
}
static void Refuse(const char *message) {
    Say(message);
    PcUi_Sound(PC_UI_SOUND_REFUSE);
}
// The draft has been changed: what was said about it no longer holds
static void Edited(void) {
    ui.message[0] = 0;
    ui.confirmClose = false;
}

static unsigned Phase(void) {
    return ui.category | (ui.page << 3) | ((unsigned)ui.second[CATEGORY_KEYBOARD] << 4) |
           ((unsigned)(ui.conflict >= 0) << 5) | ((unsigned)ui.second[CATEGORY_CONTROLLER] << 6);
}
static void Open(const Config *config) {
    PcVideo *video = ui.video;
    PcSettingsUi_Reset();
    ui.video = video;
    ui.initialized = true;
    ui.draft = *PcSettings_Get();
    if (config) {
        ui.draft.textSpeed = PcSettings_InstantText() ? 3 : Config_GetTextSpeed(config);
        ui.draft.battleScene = Config_GetBattleScene(config);
        ui.draft.battleStyle = Config_GetBattleStyle(config);
        ui.draft.saveBeforeIR = Config_GetSaveBeforeIR(config);
        ui.draft.sound = getSoundFlags(config);
    } else
        // The game's options cannot be changed, so the screen does not open on them
        ui.category = CATEGORY_GRAPHICS;
    ui.opened = ui.draft;
    ui.sidebar = true;
}
static bool State(ConfigPanelNativeState *state) {
    if (host.open)
        *state = (ConfigPanelNativeState){ host.font, NULL };
    else if (!ConfigPanel_GetNativeState(state))
        return false;
    if (!ui.initialized)
        Open(state->config);
    PcUiInput_Sync(&ui.input, state->font, Phase());
    return true;
}
static void Close(void) {
    PcUi_Sound(PC_UI_SOUND_CLOSE);
    if (host.open) {
        host.open = false;
        ui.initialized = false;
    } else
        ConfigPanel_CloseNative();
}
static bool Dirty(void) {
    PcSettings saved = *PcSettings_Get();
    PcSettings_CopyGameOptions(&saved, &ui.opened);
    return !PcSettings_Same(&ui.draft, &saved);
}

// A setting's value in the draft. What the game does out of focus is one row over two fields.
static unsigned Get(unsigned id) {
    if (id == PC_SETTING_UNFOCUSED)
        return ui.draft.pauseUnfocused ? 2 : ui.draft.muteUnfocused ? 1 : 0;
    return ((const Uint8 *)&ui.draft)[PcSettings_Spec(id)->offset];
}
static void Set(unsigned id, unsigned value) {
    if (id == PC_SETTING_UNFOCUSED) {
        ui.draft.muteUnfocused = value == 1;
        ui.draft.pauseUnfocused = value == 2;
    } else
        ((Uint8 *)&ui.draft)[PcSettings_Spec(id)->offset] = (Uint8)value;
}
static void Value(unsigned id, char *text, size_t size) {
    const PcSettingSpec *spec = PcSettings_Spec(id);
    if (id == PC_SETTING_DEVICE)
        SDL_strlcpy(text, PcSettings_ControllerName(&ui.draft), size);
    else if (spec->choices)
        SDL_strlcpy(text, spec->choices[SDL_min(Get(id), spec->high)], size);
    else
        SDL_snprintf(text, size, spec->format, (Get(id) + spec->base) * spec->unit);
}
// The game's own options need a loaded game's configuration to change
static bool Held(unsigned id) {
    return host.open && (PcSettings_Spec(id)->flags & PC_SETTING_GAME);
}
// Steps the row in hand, or waits for its binding. The sound is what the act is heard as.
static void Change(int delta, PcUiSound sound) {
    const Page *page = CurrentPage();
    if (!page->rows) {
        if (ui.category == CATEGORY_CONTROLLER)
            ui.column = 0;
        ui.binding = (int)(ui.row + ui.page * BINDING_ROWS + ui.column * PC_SETTINGS_KEYS);
    } else if (Held(page->rows[ui.row])) {
        Refuse("This is one of the game's own options: load a game to change it.");
        return;
    } else if (page->rows[ui.row] == PC_SETTING_DEVICE) {
        // With no other device there is nothing to go on to
        const PcSettings was = ui.draft;
        PcSettings_CycleController(&ui.draft, delta);
        if (PcSettings_Same(&was, &ui.draft))
            sound = PC_UI_SOUND_REFUSE;
    } else {
        const unsigned id = page->rows[ui.row];
        const PcSettingSpec *spec = PcSettings_Spec(id);
        const unsigned range = spec->high - spec->low + 1u;
        Set(id, spec->low + (Get(id) - spec->low + range + (unsigned)delta) % range);
    }
    PcUi_Sound(sound);
    Edited();
}

static bool DisplayChanged(const PcSettings *next) {
    for (unsigned id = 0; id < PC_SETTING_COUNT; id++) {
        const PcSettingSpec *spec = PcSettings_Spec(id);
        if ((spec->flags & PC_SETTING_DISPLAY) &&
            ((const Uint8 *)next)[spec->offset] != ((const Uint8 *)PcSettings_Get())[spec->offset])
            return true;
    }
    return false;
}
static void Apply(const ConfigPanelNativeState *state) {
    if (!ui.video) {
        Refuse("Use Enter or click Apply.");
        return;
    }
    PcSettings next = ui.draft;
    if (state->config)
        next.gameValid = 1;
    const bool display = DisplayChanged(&next);
    if ((display && !PcSettings_ApplyVideo(ui.video, &next)) || !PcSettings_Save(&next)) {
        Say(SDL_GetError());
        if (display)
            PcSettings_ApplyVideo(ui.video, PcSettings_Get());
        PcUi_Sound(PC_UI_SOUND_REFUSE);
        return;
    }
    ui.draft = ui.opened = next;
    if (state->config) {
        PcSettings_ApplyGame(state->config);
        GFL_SndSetStereo(next.sound == 0);
    }
    ui.confirmClose = false;
    Say("Settings saved.");
    PcUi_Sound(PC_UI_SOUND_CHOOSE);
}
static void Revert(void) {
    if (Dirty())
        PcUi_Sound(PC_UI_SOUND_CHOOSE);
    ui.draft = *PcSettings_Get();
    PcSettings_CopyGameOptions(&ui.draft, &ui.opened);
    Edited();
}
// Which save is played is not a setting of this screen, and the defaults do not change it. Without a game its options
// stay as they are saved.
static void RestoreDefaults(const Config *config) {
    PcUi_Sound(PC_UI_SOUND_CHOOSE);
    PcSettings next;
    PcSettings_Defaults(&next);
    PcSettings_CopyGameOptions(&next, &ui.draft);
    next.profile = ui.draft.profile;
    ui.draft = next;
    for (unsigned id = 0; config && id < PC_SETTING_COUNT; id++)
        if ((PcSettings_Spec(id)->flags & PC_SETTING_GAME) && id != PC_SETTING_GAME_VALID)
            Set(id, PcSettings_Spec(id)->start);
    Edited();
}

static Uint16 *Binding(unsigned slot) {
    return slot < PC_SETTINGS_KEYS ? &ui.draft.keys[slot] : &ui.draft.alternate[slot - PC_SETTINGS_KEYS];
}
static const char *BindingName(unsigned slot) {
    if (ui.category == CATEGORY_CONTROLLER) {
        // The pad's own layout until the player has chosen a button
        Uint16 buttons[PC_SETTINGS_KEYS];
        PcSettings_Buttons(&ui.draft, buttons);
        return PcSettings_ButtonName(buttons[slot]);
    }
    return *Binding(slot) ? SDL_GetScancodeName(*Binding(slot)) : "Unbound";
}
// What is held now was pressed for the binding and is not a press for the screen
static void CarryKeys(void) {
    ui.input.previousKeys = 0xffff;
    ui.input.pendingKeys = 0;
}
static void FinishBinding(bool swap) {
    PcUi_Sound(swap ? PC_UI_SOUND_CHOOSE : PC_UI_SOUND_BACK);
    if (swap && ui.category == CATEGORY_CONTROLLER) {
        PcSettings_BindButton(&ui.draft, ui.binding, ui.candidate);
        ui.confirmClose = false;
    } else if (swap) {
        if (ui.conflict >= 0) {
            if (ui.conflict < PC_SETTINGS_KEYS && !*Binding(ui.binding)) {
                ui.conflict = -1;
                Refuse("A primary binding cannot be cleared. Choose another key.");
                return;
            }
            *Binding(ui.conflict) = *Binding(ui.binding);
        }
        *Binding(ui.binding) = ui.candidate;
        ui.confirmClose = false;
    }
    ui.binding = ui.conflict = -1;
    CarryKeys();
    ui.repeat.previous = PC_UI_KEYS_CARRIED;
}
// What was pressed for the slot is taken at once, or waits for the swap to be confirmed
static void Offer(Uint16 candidate, int taken) {
    ui.candidate = candidate;
    ui.conflict = taken == ui.binding ? -1 : taken;
    if (ui.conflict < 0)
        FinishBinding(true);
    else
        PcUi_Sound(PC_UI_SOUND_OPEN);
}

static void ShowCategory(unsigned category) {
    ui.category = category;
    ui.row = 0;
}
static void StepCategory(int step) {
    ShowCategory((ui.category + CATEGORY_COUNT + step) % CATEGORY_COUNT);
    PcUi_Sound(PC_UI_SOUND_PAGE);
}
static void ShowPage(unsigned category, bool second) {
    if (ui.second[category] != second)
        PcUi_Sound(PC_UI_SOUND_PAGE);
    ui.second[category] = second;
    ui.row = 0;
    if (category == CATEGORY_CONTROLLER)
        ui.page = ui.column = 0;
}
static void TurnBindings(void) {
    PcUi_Sound(PC_UI_SOUND_PAGE);
    ui.page ^= 1;
    ui.row = 0;
}
static void Do(int what, const ConfigPanelNativeState *state) {
    switch (what) {
    case DO_APPLY:
        Apply(state);
        break;
    case DO_REVERT:
        Revert();
        break;
    case DO_DEFAULTS:
        RestoreDefaults(state->config);
        break;
    case DO_MORE_BINDINGS:
        TurnBindings();
        break;
    case DO_KEY_BINDINGS:
    case DO_MOUSE:
        ShowPage(CATEGORY_KEYBOARD, what == DO_MOUSE);
        break;
    case DO_PAD_DEVICE:
    case DO_PAD_BINDINGS:
        ShowPage(CATEGORY_CONTROLLER, what == DO_PAD_BINDINGS);
        break;
    default:
        break;
    }
}
// A click
static void Action(PcUiAction action, const ConfigPanelNativeState *state) {
    if (ui.binding >= 0 || ui.conflict >= 0) {
        // Only the question's own buttons answer while a binding is open
        if (action.kind == PC_UI_ACTION_CUSTOM &&
            (action.value == DO_CANCEL || (action.value == DO_SWAP && ui.conflict >= 0)))
            FinishBinding(action.value == DO_SWAP);
        return;
    }
    if (action.kind == PC_UI_ACTION_MARK) {
        ui.column = action.value / PC_SETTINGS_KEYS;
        ui.row = action.value % PC_SETTINGS_KEYS - ui.page * BINDING_ROWS;
        ui.sidebar = false;
        ui.binding = action.value;
        PcUi_Sound(PC_UI_SOUND_CHOOSE);
    } else if (action.kind == PC_UI_ACTION_TAB) {
        if (ui.category != (unsigned)action.value)
            PcUi_Sound(PC_UI_SOUND_PAGE);
        ShowCategory(action.value);
        ui.sidebar = false;
        ui.confirmClose = false;
    } else if (action.kind == PC_UI_ACTION_ROW) {
        ui.row = action.value;
        ui.sidebar = false;
        Change(1, PC_UI_SOUND_CHOOSE);
    } else if (action.kind == PC_UI_ACTION_CUSTOM)
        Do(action.value, state);
}

static void Back(void) {
    if (Dirty() && !ui.confirmClose) {
        ui.confirmClose = true;
        Say("Unsaved changes. Press Back again to discard, or Apply.");
        PcUi_Sound(PC_UI_SOUND_OPEN);
    } else
        Close();
}
// One ring: the kinds, the pages' tabs where there are any, the rows, and the footer's buttons as one row
static void MoveVertically(bool up) {
    const unsigned footer = Footer();
    PcUi_Sound(PC_UI_SOUND_MOVE);
    if (ui.sidebar && ui.pageTabs) {
        ui.pageTabs = false;
        ui.sidebar = up;
        ui.row = 0;
    } else if (ui.sidebar) {
        if (!up && HasPages())
            ui.pageTabs = true;
        else {
            ui.sidebar = false;
            ui.row = up ? footer : 0;
        }
    } else if (up ? ui.row == 0 : ui.row >= footer) {
        ui.sidebar = true;
        ui.pageTabs = up && HasPages();
        ui.row = 0;
    } else if (up)
        ui.row = SDL_min(ui.row, footer) - 1;
    else
        ui.row++;
}
static void MoveSideways(int step, bool fresh) {
    const unsigned footer = Footer();
    if (ui.sidebar) {
        // Tabs do not repeat
        if (fresh && ui.pageTabs)
            ShowPage(ui.category, !ui.second[ui.category]);
        else if (fresh)
            StepCategory(step);
    } else if (ui.row >= footer) {
        ui.row = footer + (ui.row - footer + FOOTER_BUTTONS + step) % FOOTER_BUTTONS;
        PcUi_Sound(PC_UI_SOUND_MOVE);
    } else if (ui.row < CurrentPage()->count) {
        if (!Bindings()) {
            // A held direction runs along a scale and steps nothing else
            if (fresh || (PcSettings_Spec(CurrentPage()->rows[ui.row])->flags & PC_SETTING_SLIDER))
                Change(step, PC_UI_SOUND_MOVE);
        } else if (ui.category == CATEGORY_KEYBOARD) {
            ui.column ^= 1;
            PcUi_Sound(PC_UI_SOUND_MOVE);
        }
        // A controller binding has no value to step through, and only A may start waiting for a button
    }
}
static void Confirm(const ConfigPanelNativeState *state) {
    if (ui.sidebar) {
        ui.sidebar = false;
        PcUi_Sound(PC_UI_SOUND_CHOOSE);
    } else if (ui.row < CurrentPage()->count)
        Change(1, PC_UI_SOUND_CHOOSE);
    else if (ui.row < Footer()) {
        // The cursor stays on the button, to turn back with
        ui.page ^= 1;
        PcUi_Sound(PC_UI_SOUND_PAGE);
    } else
        Action((PcUiAction){ PC_UI_ACTION_CUSTOM, (int)(ui.row - Footer()) }, state);
}
static void Navigate(Uint16 pressed, Uint16 moves, const ConfigPanelNativeState *state) {
    if (pressed & PAD_BUTTON_B)
        Back();
    if (pressed & (PAD_BUTTON_L | PAD_BUTTON_R)) {
        StepCategory((pressed & PAD_BUTTON_L) ? -1 : 1);
        ui.sidebar = false;
    }
    if (ui.category == CATEGORY_CONTROLLER && (pressed & PAD_BUTTON_X))
        ShowPage(CATEGORY_CONTROLLER, !ui.second[CATEGORY_CONTROLLER]);
    if (ui.category == CATEGORY_CONTROLLER && Bindings() && (pressed & PAD_BUTTON_SELECT))
        TurnBindings();
    if (moves & (PAD_KEY_UP | PAD_KEY_DOWN))
        MoveVertically(moves & PAD_KEY_UP);
    if (moves & (PAD_KEY_LEFT | PAD_KEY_RIGHT))
        MoveSideways((moves & PAD_KEY_LEFT) ? -1 : 1, pressed & (PAD_KEY_LEFT | PAD_KEY_RIGHT));
    if (pressed & PAD_BUTTON_A)
        Confirm(state);
}
Uint16 PcSettingsUi_FilterKeys(Uint16 keys) {
    ConfigPanelNativeState state;
    if (!State(&state))
        return keys;
    Uint16 pressed;
    PcUiAction action;
    const Uint16 moves = PcUiRepeat_Read(&ui.repeat, PcUiInput_Read(&ui.input, keys, &pressed, &action));
    if (ui.conflict >= 0) {
        if (pressed & (PAD_BUTTON_A | PAD_BUTTON_B))
            FinishBinding(pressed & PAD_BUTTON_A);
        else
            Action(action, &state);
    } else if (ui.binding >= 0) {
        // A key is awaited from the keyboard, so a pad's Back is free to give it up
        if (ui.category == CATEGORY_KEYBOARD && (pressed & PAD_BUTTON_B))
            FinishBinding(false);
        else
            Action(action, &state);
    } else {
        Action(action, &state);
        Navigate(pressed, moves, &state);
    }
    return 0;
}
bool PcSettingsUi_BindingPad(void) {
    ConfigPanelNativeState state;
    return State(&state) && ui.category == CATEGORY_CONTROLLER && ui.binding >= 0;
}

static void CapturePad(const SDL_GamepadButtonEvent *event) {
    SDL_Gamepad *controller = PcSettings_Controller();
    if (!controller || event->which != SDL_GetGamepadID(controller))
        return;
    CarryKeys();
    Offer(event->button, PcSettings_ButtonSlot(&ui.draft, event->button));
}
static void CaptureKey(SDL_Scancode key) {
    if (key <= SDL_SCANCODE_UNKNOWN || key >= SDL_SCANCODE_COUNT)
        return;
    // A key the host keeps for itself is refused, with the reason, and the row goes on waiting
    const char *refusal = PcUi_BindingRefusal(key, PcSettings_SlotButton((unsigned)ui.binding % PC_SETTINGS_KEYS));
    if (refusal) {
        Refuse(refusal);
        return;
    }
    int taken = -1;
    for (unsigned slot = 0; taken < 0 && slot < 2 * PC_SETTINGS_KEYS; slot++)
        if ((int)slot != ui.binding && *Binding(slot) == key)
            taken = (int)slot;
    Offer(key, taken);
}
// The keys the screen reads for itself; false leaves the key to the shared input
static bool KeyPressed(SDL_Scancode key) {
    if (ui.conflict >= 0) {
        if (key == SDL_SCANCODE_RETURN || key == SDL_SCANCODE_ESCAPE)
            FinishBinding(key == SDL_SCANCODE_RETURN);
    } else if (ui.binding >= 0) {
        if (key == SDL_SCANCODE_ESCAPE)
            FinishBinding(false);
        else if (ui.category != CATEGORY_CONTROLLER)
            CaptureKey(key);
    } else if (key == SDL_SCANCODE_DELETE && ui.category == CATEGORY_KEYBOARD && Bindings() && ui.row < BINDING_ROWS &&
               ui.column) {
        Uint16 *alternate = &ui.draft.alternate[ui.row + ui.page * BINDING_ROWS];
        if (*alternate)
            PcUi_Sound(PC_UI_SOUND_BACK);
        *alternate = 0;
        ui.confirmClose = false;
    } else if (key == SDL_SCANCODE_TAB) {
        ui.sidebar = !ui.sidebar;
        ui.pageTabs = false;
        PcUi_Sound(PC_UI_SOUND_MOVE);
    } else if (key == SDL_SCANCODE_PAGEDOWN || key == SDL_SCANCODE_PAGEUP) {
        if (ui.category == CATEGORY_KEYBOARD || (ui.category == CATEGORY_CONTROLLER && Bindings())) {
            ui.page ^= 1;
            PcUi_Sound(PC_UI_SOUND_PAGE);
        }
    } else
        return false;
    return true;
}
bool PcSettingsUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    ConfigPanelNativeState state;
    if (!State(&state))
        return false;
    ui.video = video;
    if (ui.category == CATEGORY_CONTROLLER && ui.binding >= 0 && ui.conflict < 0 &&
        event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        CapturePad(&event->gbutton);
        return true;
    }
    if (event->type == SDL_EVENT_KEY_DOWN && !event->key.repeat && KeyPressed(event->key.scancode))
        return true;
    return PcUiInput_Event(&ui.input, video, event);
}

// The six kinds of setting are tabs across the content (UI_DESIGN section 13)
enum { TAB_HEIGHT = 36 };
static void DrawCategories(Font *font, PcUiRect content) {
    for (unsigned i = 0; i < CATEGORY_COUNT; i++) {
        const PcUiRect tab = PcUi_TabRect(content, CATEGORY_COUNT, i);
        PcUi_Tab(font, categories[i].title, tab, i == ui.category, (PcUiAction){ PC_UI_ACTION_TAB, i });
        // While the keys move among the kinds, the one in view is underlined
        if (i == ui.category && ui.sidebar && !ui.pageTabs)
            PcUi_Fill(tab.x + 8, tab.y + TAB_HEIGHT + 2, tab.width - 16, 2, -0.42f, PcUi_Category()->pale, 1);
    }
}
// What heads the left column: a heading, or the two pages' tabs and the columns of the bindings
static void DrawHead(Font *font) {
    if (!HasPages()) {
        PcUi_LineLabel(font, ui.category == CATEGORY_GRAPHICS ? "DISPLAY" : "PREFERENCES", 325, 176, 800, PC_UI_WHITE,
                       PC_UI_TEXT_BUTTON);
        return;
    }
    const bool second = ui.second[ui.category];
    for (int i = 0; i < 2; i++)
        PcUi_CenteredButtonLabel(font, categories[ui.category].tabs[i], (PcUiRect){ 312 + i * 262, 160, 248, 38 },
                                 second == i, true,
                                 (PcUiAction){ PC_UI_ACTION_CUSTOM, categories[ui.category].action + i });
    if (Bindings()) {
        PcUi_LineLabel(font, "Action", 328, 210, 520, PC_UI_INK, PC_UI_TEXT_LABEL);
        if (ui.category == CATEGORY_CONTROLLER)
            PcUi_LineCenteredLabel(font, "Button", 542, 210, 805, PC_UI_INK, PC_UI_TEXT_LABEL);
        else {
            PcUi_LineCenteredLabel(font, "Primary", 542, 210, 665, PC_UI_INK, PC_UI_TEXT_LABEL);
            PcUi_LineCenteredLabel(font, "Alternate", 682, 210, 805, PC_UI_INK, PC_UI_TEXT_LABEL);
        }
    }
    if (ui.sidebar && ui.pageTabs)
        PcUi_Fill(second ? 582 : 320, 200, 232, 2, -0.42f, PcUi_Category()->pale, 1);
}
static void DrawBindingRow(Font *font, unsigned row) {
    const bool controller = ui.category == CATEGORY_CONTROLLER;
    const PcUiRect rect = { 312, 245 + row * 51, 510, 46 };
    const bool chosen = !ui.sidebar && ui.row == row;
    PcUi_Plate(PC_MENU_LIGHT_ROW, rect.x, rect.y, rect.width, rect.height, chosen);
    PcUi_LineLabel(font, Label(row), 328, rect.y + 12, 528, PC_UI_INK, PC_UI_TEXT_LABEL);
    for (unsigned column = 0; column < (controller ? 1 : 2); column++) {
        const unsigned slot = row + ui.page * BINDING_ROWS + column * PC_SETTINGS_KEYS;
        const char *label =
            ui.binding == (int)slot ? (controller ? "Press button..." : "Press key...") : BindingName(slot);
        const PcUiRect button = { 542 + column * 140, rect.y + 5, controller ? 272 : 132, 36 };
        PcUi_CenteredButtonLabel(font, label, button, chosen && (controller || ui.column == column), true,
                                 (PcUiAction){ PC_UI_ACTION_MARK, slot });
    }
}
static void DrawSettingRow(Font *font, unsigned row) {
    const unsigned id = CurrentPage()->rows[row];
    // Nine rows of graphics: three of the display, then six of the picture under a heading, closer still. Seven rows
    // fill the panel at the closer spacing.
    const bool graphics = ui.category == CATEGORY_GRAPHICS;
    const bool close = CurrentPage()->count > 6;
    if (graphics && row == 3) {
        // The band of the panel's first heading, drawn behind the text as that one is.
        PcUi_Fill(312, 325, 510, 30, -0.38f, PcUi_Category()->dark, 1);
        PcUi_LineLabel(font, "IMAGE QUALITY", 325, 332, 800, PC_UI_WHITE, PC_UI_TEXT_BUTTON);
    }
    const PcUiRect rect = { 312, graphics ? 211 + row * 38 + (row >= 3 ? 38 : 0) : 211 + row * (close ? 57 : 59), 510,
                            graphics ? 34
                            : close  ? 44
                                     : 50 };
    PcUi_SkinControl(PC_MENU_LIGHT_ROW, rect, !ui.sidebar && ui.row == row, (PcUiAction){ PC_UI_ACTION_ROW, row });
    const bool held = Held(id);
    PcUi_RoleLabel(font, Label(row), rect.x + 16, rect.y + floorf((rect.height - 22) / 2), 592,
                   rect.y + rect.height, held ? PC_UI_DISABLED : PC_UI_INK, PC_UI_TEXT_LABEL);
    const float height = graphics ? 28 : 36;
    const PcUiRect plate = { 610, rect.y + (rect.height - height) / 2, 204, height };
    PcUi_Plate(PC_MENU_BUTTON, plate.x, plate.y, plate.width, plate.height, 0);
    char value[64];
    Value(id, value, sizeof(value));
    PcUi_BoxLabel(font, held ? "In game" : value, plate, PC_UI_SPACE_SM, held ? PC_UI_DISABLED : PC_UI_WHITE,
                  PC_UI_TEXT_LABEL);
}
static void DrawRows(Font *font) {
    for (unsigned row = 0; row < CurrentPage()->count; row++)
        if (Bindings())
            DrawBindingRow(font, row);
        else
            DrawSettingRow(font, row);
    if (Bindings())
        PcUi_CenteredButtonLabel(font, ui.page ? "Previous bindings" : "More bindings",
                                 (PcUiRect){ 550, 576, 272, 40 }, !ui.sidebar && ui.row == CurrentPage()->count, true,
                                 (PcUiAction){ PC_UI_ACTION_CUSTOM, DO_MORE_BINDINGS });
}
// The binding in hand, or what was just pressed for it
static void DrawPreview(Font *font) {
    const bool controller = ui.category == CATEGORY_CONTROLLER;
    const unsigned slot = SDL_min(ui.row, BINDING_ROWS - 1) + ui.page * BINDING_ROWS +
                          (controller ? 0 : ui.column * PC_SETTINGS_KEYS);
    const char *label = ui.conflict < 0 ? BindingName(slot)
                        : controller    ? PcSettings_ButtonName(ui.candidate)
                                        : SDL_GetScancodeName(ui.candidate);
    PcUi_Plate(PC_MENU_BUTTON, 938, 190, 248, 100, ui.binding >= 0);
    PcUi_LineCenteredLabel(font, label, 950, 220, 1170, ui.binding >= 0 ? PC_UI_INK : PC_UI_WHITE,
                           PC_UI_TEXT_HERO_VALUE);
}
static void DrawLiveInput(Font *font) {
    SDL_Gamepad *pad = PcSettings_Controller();
    PcUi_Plate(PC_MENU_BUTTON, 876, 163, 369, 140, 0);
    PcUi_LineCenteredLabel(font, pad ? SDL_GetGamepadName(pad) : "NO CONTROLLER CONNECTED", 890, 177, 1235, PC_UI_WHITE,
                           PC_UI_TEXT_LABEL);
    char axes[80];
    SDL_snprintf(axes, sizeof(axes), "Left stick  X %d%%  Y %d%%",
                 pad ? SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX) * 100 / 32768 : 0,
                 pad ? SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY) * 100 / 32768 : 0);
    PcUi_LineCenteredLabel(font, axes, 890, 218, 1235, PC_UI_WHITE, PC_UI_TEXT_LABEL);
    const char *held = "No buttons pressed";
    for (unsigned i = 0; pad && i < SDL_GAMEPAD_BUTTON_COUNT; i++)
        if (SDL_GetGamepadButton(pad, i)) {
            held = PcSettings_ButtonName(i);
            break;
        }
    PcUi_LineCenteredLabel(font, held, 890, 259, 1235, PC_UI_CYAN, PC_UI_TEXT_BUTTON);
}
static void DrawHelp(Font *font) {
    const Page *page = CurrentPage();
    const char *const *lines = page->help;
    unsigned count = HELP_LINES;
    if (page->rows && ui.row < page->count) {
        const PcSettingSpec *spec = PcSettings_Spec(page->rows[ui.row]);
        if (spec->help[0]) {
            lines = spec->help;
            count = SDL_arraysize(spec->help);
        }
    }
    for (unsigned i = 0; i < count; i++)
        if (lines[i])
            PcUi_LineLabel(font, lines[i], 890, 465 + i * 24, 1235, PC_UI_INK, PC_UI_TEXT_LABEL);
}
// The right column: what the row in hand is and does, or the swap that is asked about
static void DrawSide(Font *font) {
    const bool controller = ui.category == CATEGORY_CONTROLLER, bindings = Bindings();
    if (bindings)
        DrawPreview(font);
    else if (controller)
        DrawLiveInput(font);
    PcUi_LineCenteredLabel(font,
                           ui.conflict >= 0  ? "CONFIRM SWAP"
                           : ui.binding >= 0 ? (controller ? "PRESS A BUTTON" : "PRESS A KEY")
                           : bindings        ? "SELECT A BINDING"
                           : controller      ? "LIVE INPUT"
                                             : "PERSONALIZE YOUR GAME",
                           890, 319, 1235, PC_UI_WHITE, PC_UI_TEXT_BUTTON);
    const char *heading = ui.conflict >= 0                 ? "CONFLICT PREVIEW"
                          : ui.row < CurrentPage()->count ? Label(ui.row)
                          : ui.row < Footer()              ? "MORE BINDINGS"
                                                           : "APPLY CHANGES";
    PcUi_LineLabel(font, heading, 890, 405, 1235, PC_UI_CYAN, PC_UI_TEXT_BUTTON);
    if (ui.conflict >= 0) {
        PcUi_LineLabel(font, controller ? "BUTTON ALREADY ASSIGNED" : "KEY ALREADY ASSIGNED", 890, 465, 1235, PC_UI_INK,
                       PC_UI_TEXT_BUTTON);
        PcUi_LineLabel(font, PcSettings_SlotName(ui.conflict % PC_SETTINGS_KEYS), 890, 500, 1235, PC_UI_INK,
                       PC_UI_TEXT_LABEL);
        PcUi_CenteredButtonLabel(font, "Swap", (PcUiRect){ 890, 545, 155, 42 }, true, true,
                                 (PcUiAction){ PC_UI_ACTION_CUSTOM, DO_SWAP });
        PcUi_CenteredButtonLabel(font, "Cancel", (PcUiRect){ 1065, 545, 170, 42 }, false, true,
                                 (PcUiAction){ PC_UI_ACTION_CUSTOM, DO_CANCEL });
        return;
    }
    DrawHelp(font);
    if (ui.binding >= 0)
        PcUi_CenteredButtonLabel(font, "Cancel", (PcUiRect){ 1065, 585, 170, 32 }, false, true,
                                 (PcUiAction){ PC_UI_ACTION_CUSTOM, DO_CANCEL });
}
static void DrawFooter(Font *font) {
    // The screen's own actions: compact buttons, 36 high and 8 apart, at y = 650 between the panel (to 648) and the
    // footer's strip (688), the group centred on the screen. The hints stay on the strip.
    static const struct {
        const char *label;
        float width;
    } buttons[FOOTER_BUTTONS] = { { "Apply", 170 }, { "Revert", 170 }, { "Restore defaults", 208 } };
    float left = (PC_UI_WIDTH - (170 + 170 + 208 + 2 * PC_UI_SPACE_SM)) / 2.0f;
    for (unsigned i = 0; i < FOOTER_BUTTONS; i++) {
        PcUi_CenteredButtonLabel(font, buttons[i].label, (PcUiRect){ left, 650, buttons[i].width, 36 },
                                 !ui.sidebar && ui.row == Footer() + i, true,
                                 (PcUiAction){ PC_UI_ACTION_CUSTOM, i });
        left += buttons[i].width + PC_UI_SPACE_SM;
    }
    // The footer's groups stand at the left, one after another (the settings take these keys themselves, whatever
    // the game's are bound to)
    float hints = PcUiFrame_KeyHintAt(font, "Enter", "Select", PcUiFrame_FooterLeft(), PcUiFrame_FooterCenter(), 64,
                                      PAD_BUTTON_A) +
                  PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_KeyHintAt(font, "Esc", "Back", hints, PcUiFrame_FooterCenter(), 44, PAD_BUTTON_B) +
            PC_UI_KEY_GROUP_GAP;
    PcUiFrame_KeyHintAt(font, "Tab", "Categories", hints, PcUiFrame_FooterCenter(), 42, 0);
}
bool PcSettingsUi_Draw(void) {
    ConfigPanelNativeState state;
    if (!State(&state))
        return false;
    Font *font = state.font;
    PcUi_BeginControls(font, Phase());
    // Under the tabs the left column holds the settings themselves and the right what the one in hand does. The
    // blocks keep their own measures and are stood inside the columns by the drawing origin. Settings take the
    // version's colour.
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "SETTINGS", "OPTIONS",
                                          ui.message[0] ? ui.message
                                          : Dirty()     ? "Unsaved changes"
                                                        : "All changes applied",
                                          PC_UI_CATEGORY_VERSION, NULL);
    DrawCategories(font, frame.content);
    const float columnsTop = frame.content.y + TAB_HEIGHT + PC_UI_SPACE_MD;
    const PcUiRect leftPanel = { frame.left.x, columnsTop, frame.left.width,
                                 frame.content.y + frame.content.height - columnsTop };
    const PcUiRect rightPanel = { frame.right.x, columnsTop, frame.right.width, leftPanel.height };
    PcUiFrame_SubPanel(leftPanel);
    PcUiFrame_SubPanel(rightPanel);
    // The settings' block was laid out from x = 312 and y = 160; it starts 16 inside the left panel
    const float mainX = leftPanel.x + (leftPanel.width - 510) / 2 - 312, mainY = leftPanel.y + PC_UI_SPACE_SM - 160;
    // What stands beside it was laid out from x = 876; it is centred in the right panel
    const float sideX = rightPanel.x + (rightPanel.width - 369) / 2 - 876;
    PcUi_Origin(mainX, mainY);
    DrawHead(font);
    DrawRows(font);
    PcUi_Origin(sideX, mainY);
    DrawSide(font);
    PcUi_Origin(0, 0);
    DrawFooter(font);
    return true;
}
