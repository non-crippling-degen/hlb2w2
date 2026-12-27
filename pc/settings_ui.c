#include "settings_ui.h"
#include "app/config_panel.h"
#include "gfl/key.h"
#include "gfl/sound.h"
#include "save/config.h"
#include "settings.h"
#include "ui_components.h"
#include "ui_frame.h"
#include "ui_motion.h"

enum {
    CATEGORY_GAME,
    CATEGORY_GRAPHICS,
    CATEGORY_AUDIO,
    CATEGORY_KEYBOARD,
    CATEGORY_CONTROLLER,
    CATEGORY_ACCESSIBILITY,
    CATEGORY_COUNT
};
static const char *const categories[] = {
    "Game", "Graphics", "Audio", "Keys & Mouse", "Controller", "Accessibility"
};
static const char *const gameLabels[] = { "Text speed",    "Battle animations",  "Battle style",       "Save before IR",
                                          "Fast-forward",  "Location bar",       "Ask before quitting" };
static const char *const audioLabels[] = { "Master volume", "Music",        "Sound effects",
                                           "Pokémon cries", "Sound output", "Out of focus" };
static const char *const accessLabels[] = { "Text speed", "Reduced motion", "High contrast", "Frame rate display" };
enum { GAME_ROWS = 4 };
static const char *const graphicsLabels[] = { "Display mode",       "Window resolution",   "VSync",
                                              "3D anti-aliasing",   "Integer scaling",     "2D sprite filtering",
                                              "Battle backgrounds", "Battle shadows",      "Interface scale" };
static const char *const keyLabels[] = { "Move up",       "Move down",      "Move left", "Move right",
                                         "Confirm",       "Back / Run",     "Open menu", "Registered item",
                                         "Left shoulder", "Right shoulder", "Start",     "Select" };
static struct {
    PcUiInput input;
    PcSettings draft;
    Uint8 game[4], savedGame[4], sound, savedSound;
    unsigned category, row, page, column;
    bool mousePage, controllerBindings;
    int conflict;
    Uint16 candidate;
    int binding;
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
// The game's own options need a loaded game's configuration to change
static bool GameRow(unsigned row) {
    return (ui.category == CATEGORY_GAME && row < GAME_ROWS) || (ui.category == CATEGORY_AUDIO && row == 4) ||
           (ui.category == CATEGORY_ACCESSIBILITY && row == 0);
}
static void Close(void) {
    PcUi_Sound(PC_UI_SOUND_CLOSE);
    if (host.open) {
        host.open = false;
        ui.initialized = false;
    } else
        ConfigPanel_CloseNative();
}

void PcSettingsUi_Reset(void) {
    SDL_zero(ui);
    ui.binding = -1;
    ui.conflict = -1;
}
static unsigned Phase(void) {
    return ui.category | (ui.page << 3) | ((unsigned)ui.mousePage << 4) | ((unsigned)(ui.conflict >= 0) << 5) |
           ((unsigned)ui.controllerBindings << 6);
}
static bool State(ConfigPanelNativeState *state) {
    if (host.open)
        *state = (ConfigPanelNativeState){ host.font, NULL };
    else if (!ConfigPanel_GetNativeState(state))
        return false;
    if (!ui.initialized) {
        PcVideo *video = ui.video;
        PcSettingsUi_Reset();
        ui.video = video;
        ui.initialized = true;
        ui.draft = *PcSettings_Get();
        if (state->config) {
            ui.game[0] = PcSettings_InstantText() ? 3 : Config_GetTextSpeed(state->config);
            ui.game[1] = Config_GetBattleScene(state->config);
            ui.game[2] = Config_GetBattleStyle(state->config);
            ui.game[3] = Config_GetSaveBeforeIR(state->config);
            ui.sound = getSoundFlags(state->config);
        } else {
            // Without a game they are shown as the game starts them, and cannot be changed
            ui.game[0] = 1;
            ui.game[3] = 1;
            ui.category = CATEGORY_GRAPHICS;
        }
        SDL_memcpy(ui.savedGame, ui.game, sizeof(ui.game));
        ui.savedSound = ui.sound;
        ui.sidebar = true;
    }
    PcUiInput_Sync(&ui.input, state->font, Phase());
    return true;
}
static bool Dirty(void) {
    const PcSettings *saved = PcSettings_Get();
    return ui.draft.fullscreen != saved->fullscreen || ui.draft.resolution != saved->resolution ||
           ui.draft.vsync != saved->vsync ||
           ui.draft.volume != saved->volume || ui.draft.antialiasing != saved->antialiasing ||
           ui.draft.integerScale != saved->integerScale || ui.draft.spriteFilter != saved->spriteFilter ||
           ui.draft.battleBackground != saved->battleBackground || ui.draft.shadowQuality != saved->shadowQuality || ui.draft.uiScale != saved->uiScale ||
           ui.draft.controller != saved->controller || ui.draft.deadzone != saved->deadzone ||
           ui.draft.leftStick != saved->leftStick || ui.draft.controllerSlot != saved->controllerSlot ||
           ui.draft.controllerPathHash != saved->controllerPathHash ||
           SDL_strcmp(ui.draft.controllerGuid, saved->controllerGuid) ||
           ui.draft.controllerCustom != saved->controllerCustom ||
           SDL_memcmp(ui.draft.controllerButtons, saved->controllerButtons, sizeof(ui.draft.controllerButtons)) ||
           ui.draft.invertWheel != saved->invertWheel || ui.draft.musicVolume != saved->musicVolume ||
           ui.draft.effectVolume != saved->effectVolume || ui.draft.cryVolume != saved->cryVolume ||
           ui.draft.muteUnfocused != saved->muteUnfocused || ui.draft.pauseUnfocused != saved->pauseUnfocused ||
           ui.draft.reducedMotion != saved->reducedMotion || ui.draft.highContrast != saved->highContrast ||
           ui.draft.showFps != saved->showFps || ui.draft.hud != saved->hud ||
           ui.draft.quitConfirm != saved->quitConfirm || ui.draft.fastForward != saved->fastForward ||
           SDL_memcmp(ui.draft.alternate, saved->alternate, sizeof(ui.draft.alternate)) ||
           SDL_memcmp(ui.draft.keys, saved->keys, sizeof(ui.draft.keys)) ||
           SDL_memcmp(ui.game, ui.savedGame, sizeof(ui.game)) || ui.sound != ui.savedSound;
}
static unsigned RowCount(void) {
    static const unsigned counts[] = { 7, 9, 6, 6, 4, 4 };
    if (ui.category == CATEGORY_CONTROLLER && ui.controllerBindings)
        return 6;
    return ui.category == CATEGORY_KEYBOARD && ui.mousePage ? 1 : counts[ui.category];
}
static bool Bindings(void) {
    return (ui.category == CATEGORY_KEYBOARD && !ui.mousePage) ||
           (ui.category == CATEGORY_CONTROLLER && ui.controllerBindings);
}
static bool HasPages(void) {
    return ui.category == CATEGORY_KEYBOARD || ui.category == CATEGORY_CONTROLLER;
}
// Where the cursor's numbers for the footer's buttons start: after the rows and the button that turns the bindings
static unsigned Footer(void) {
    return RowCount() + Bindings();
}
// The values along a scale, which a held direction may run through
static bool Slider(unsigned row) {
    return (ui.category == CATEGORY_GAME && row == 4) || (ui.category == CATEGORY_GRAPHICS && row == 8) ||
           (ui.category == CATEGORY_AUDIO && row < 4) ||
           (ui.category == CATEGORY_CONTROLLER && !ui.controllerBindings && row == 3);
}
static const char *Label(unsigned row) {
    switch (ui.category) {
    case CATEGORY_GAME:
        return gameLabels[row];
    case CATEGORY_GRAPHICS:
        return graphicsLabels[row];
    case CATEGORY_AUDIO:
        return audioLabels[row];
    case CATEGORY_KEYBOARD:
        return ui.mousePage ? "Mouse wheel direction" : keyLabels[row + ui.page * 6];
    case CATEGORY_CONTROLLER:
        if (ui.controllerBindings)
            return keyLabels[row + ui.page * 6];
        return (const char *const[]){ "Controller input", "Preferred device", "Left stick movement",
                                      "Stick deadzone" }[row];
    case CATEGORY_ACCESSIBILITY:
        return accessLabels[row];
    default:
        return "Controller";
    }
}
static void Value(unsigned row, char *value, size_t size) {
    static const char *const speed[] = { "Slow", "Normal", "Fast", "Instant" };
    static const char *const resolutions[] = { "1280 x 720", "1600 x 900", "1920 x 1080", "2560 x 1440" };
    const char *text = "";
    switch (ui.category) {
    case CATEGORY_GAME:
        if (row == 4) {
            SDL_snprintf(value, size, "%ux speed", ui.draft.fastForward);
            return;
        }
        if (row == 5)
            text = ui.draft.hud ? "Shown" : "Hidden";
        else if (row == 6)
            text = ui.draft.quitConfirm ? "On" : "Off";
        else if (row == 0)
            text = speed[SDL_min(ui.game[0], 3)];
        else if (row == 2)
            text = ui.game[2] ? "Set" : "Shift";
        else
            text = ui.game[row] ? (row == 1 ? "Off" : "On") : (row == 1 ? "On" : "Off");
        break;
    case CATEGORY_GRAPHICS:
        if (row == 0)
            text = (const char *const[]){ "Windowed", "Borderless", "Fullscreen" }[ui.draft.fullscreen];
        if (row == 1)
            text = resolutions[ui.draft.resolution];
        if (row == 2)
            text = ui.draft.vsync ? "On" : "Off";
        if (row == 3) {
            const char *aa[] = { "Off", "2x MSAA", "4x MSAA" };
            text = aa[ui.draft.antialiasing];
        }
        if (row == 4)
            text = ui.draft.integerScale ? "On" : "Off";
        if (row == 5)
            text = ui.draft.spriteFilter ? "Linear" : "Nearest";
        if (row == 6)
            text = ui.draft.battleBackground ? "Original" : "Real map";
        if (row == 7)
            text = (const char *const[]){ "Off", "Original", "Soft", "Sharp" }[ui.draft.shadowQuality];
        if (row == 8)
            text = (const char *const[]){ "80%", "90%", "100%", "110%", "125%" }[ui.draft.uiScale];
        break;
    case CATEGORY_AUDIO:
        if (row < 4) {
            const Uint8 volumes[] = { ui.draft.volume, ui.draft.musicVolume, ui.draft.effectVolume,
                                      ui.draft.cryVolume };
            SDL_snprintf(value, size, "%u%%", volumes[row] * 10);
            return;
        }
        if (row == 4)
            text = ui.sound ? "Mono" : "Stereo";
        else
            text = ui.draft.pauseUnfocused ? "Pause game" : ui.draft.muteUnfocused ? "Mute" : "Keep playing";
        break;
    case CATEGORY_KEYBOARD:
        text = ui.draft.invertWheel ? "Reversed" : "Normal";
        break;
    case CATEGORY_CONTROLLER:
        if (!row)
            text = ui.draft.controller ? "On" : "Off";
        else if (row == 1)
            text = PcSettings_ControllerName(&ui.draft);
        else if (row == 2)
            text = ui.draft.leftStick ? "On" : "Off";
        else {
            SDL_snprintf(value, size, "%u%%", (ui.draft.deadzone + 1) * 10);
            return;
        }
        break;
    case CATEGORY_ACCESSIBILITY:
        if (row == 0)
            text = speed[SDL_min(ui.game[0], 3)];
        else if (row == 1)
            text = ui.draft.reducedMotion ? "On" : "Off";
        else if (row == 2)
            text = ui.draft.highContrast ? "On" : "Off";
        else
            text = ui.draft.showFps ? "On" : "Off";
        break;
    default:
        break;
    }
    SDL_strlcpy(value, text, size);
}
// The sound is what the act is heard as if it changes the value
static void Change(int delta, PcUiSound sound) {
    unsigned row = ui.row;
    Uint8 *value = NULL;
    unsigned count = 2;
    if (host.open && GameRow(row)) {
        SDL_strlcpy(ui.message, "This is one of the game's own options: load a game to change it.", sizeof(ui.message));
        PcUi_Sound(PC_UI_SOUND_REFUSE);
        return;
    }
    switch (ui.category) {
    case CATEGORY_GAME:
        if (row == 4) {
            // 2 to 8 times
            ui.draft.fastForward = (Uint8)(2 + (ui.draft.fastForward - 2 + 7 + delta) % 7);
        } else if (row == 5)
            value = &ui.draft.hud;
        else if (row == 6)
            value = &ui.draft.quitConfirm;
        else {
            value = &ui.game[row];
            count = row ? 2 : 4;
        }
        break;
    case CATEGORY_GRAPHICS:
        if (row == 0) {
            value = &ui.draft.fullscreen;
            count = 3;
        }
        if (row == 1) {
            value = &ui.draft.resolution;
            count = 4;
        }
        if (row == 2)
            value = &ui.draft.vsync;
        if (row == 3) {
            value = &ui.draft.antialiasing;
            count = 3;
        }
        if (row == 4)
            value = &ui.draft.integerScale;
        if (row == 5)
            value = &ui.draft.spriteFilter;
        if (row == 6)
            value = &ui.draft.battleBackground;
        if (row == 7) {
            value = &ui.draft.shadowQuality;
            count = 4;
        }
        if (row == 8) {
            value = &ui.draft.uiScale;
            count = PC_UI_SCALES;
        }
        break;
    case CATEGORY_CONTROLLER:
        if (ui.controllerBindings) {
            ui.binding = row + ui.page * 6;
            ui.column = 0;
        } else if (row == 1) {
            // With no other device there is nothing to go on to
            PcSettings was;
            SDL_memcpy(&was, &ui.draft, sizeof(was));
            PcSettings_CycleController(&ui.draft, delta);
            if (!SDL_memcmp(&was, &ui.draft, sizeof(was)))
                sound = PC_UI_SOUND_REFUSE;
        } else {
            value = row == 0 ? &ui.draft.controller : row == 2 ? &ui.draft.leftStick : &ui.draft.deadzone;
            count = row == 3 ? 6 : 2;
        }
        break;
    case CATEGORY_AUDIO:
        if (row == 5) {
            // Keep playing, mute, pause the game
            unsigned mode = ui.draft.pauseUnfocused ? 2 : ui.draft.muteUnfocused ? 1 : 0;
            mode = (mode + 3 + (unsigned)delta) % 3;
            ui.draft.muteUnfocused = mode == 1;
            ui.draft.pauseUnfocused = mode == 2;
        } else {
            value = (Uint8 *const[]){ &ui.draft.volume, &ui.draft.musicVolume, &ui.draft.effectVolume,
                                      &ui.draft.cryVolume, &ui.sound }[row];
            count = row == 4 ? 2 : 11;
        }
        break;
    case CATEGORY_KEYBOARD:
        if (ui.mousePage)
            value = &ui.draft.invertWheel;
        else
            ui.binding = row + ui.page * 6 + ui.column * PC_SETTINGS_KEYS;
        break;
    case CATEGORY_ACCESSIBILITY:
        value = (Uint8 *const[]){ &ui.game[0], &ui.draft.reducedMotion, &ui.draft.highContrast,
                                  &ui.draft.showFps }[row];
        count = row ? 2 : 4;
        break;
    default:
        break;
    }
    if (value)
        *value = (*value + count + delta) % count;
    PcUi_Sound(sound);
    ui.message[0] = 0;
    ui.confirmClose = false;
}
static void Apply(ConfigPanelNativeState *state) {
    if (!ui.video) {
        SDL_strlcpy(ui.message, "Use Enter or click Apply.", sizeof(ui.message));
        PcUi_Sound(PC_UI_SOUND_REFUSE);
        return;
    }
    if (state->config) {
        ui.draft.gameValid = 1;
        ui.draft.textSpeed = ui.game[0];
        ui.draft.battleScene = ui.game[1];
        ui.draft.battleStyle = ui.game[2];
        ui.draft.saveBeforeIR = ui.game[3];
        ui.draft.sound = ui.sound;
    }
    const PcSettings *saved = PcSettings_Get();
    bool displayChanged = ui.draft.fullscreen != saved->fullscreen || ui.draft.resolution != saved->resolution ||
                          ui.draft.vsync != saved->vsync || ui.draft.antialiasing != saved->antialiasing;
    if ((displayChanged && !PcSettings_ApplyVideo(ui.video, &ui.draft)) || !PcSettings_Save(&ui.draft)) {
        SDL_strlcpy(ui.message, SDL_GetError(), sizeof(ui.message));
        if (displayChanged)
            PcSettings_ApplyVideo(ui.video, PcSettings_Get());
        PcUi_Sound(PC_UI_SOUND_REFUSE);
        return;
    }
    if (state->config) {
        Config_SetTextSpeed(state->config, SDL_min(ui.game[0], 2));
        Config_SetBattleScene(state->config, ui.game[1]);
        Config_SetBattleStyle(state->config, ui.game[2]);
        Config_SetSaveBeforeIR(state->config, ui.game[3]);
        Config_SetSoundFlags(state->config, ui.sound);
        GFL_SndSetStereo(ui.sound == 0);
    }
    SDL_memcpy(ui.savedGame, ui.game, sizeof(ui.game));
    ui.savedSound = ui.sound;
    ui.confirmClose = false;
    SDL_strlcpy(ui.message, "Settings saved.", sizeof(ui.message));
    PcUi_Sound(PC_UI_SOUND_CHOOSE);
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
static void FinishBinding(bool swap) {
    PcUi_Sound(swap ? PC_UI_SOUND_CHOOSE : PC_UI_SOUND_BACK);
    if (swap && ui.category == CATEGORY_CONTROLLER) {
        PcSettings_BindButton(&ui.draft, ui.binding, ui.candidate);
        ui.confirmClose = false;
    } else if (swap) {
        if (ui.conflict >= 0) {
            if (ui.conflict < PC_SETTINGS_KEYS && !*Binding(ui.binding)) {
                SDL_strlcpy(ui.message, "A primary binding cannot be cleared. Choose another key.", sizeof(ui.message));
                ui.conflict = -1;
                PcUi_Sound(PC_UI_SOUND_REFUSE);
                return;
            }
            *Binding(ui.conflict) = *Binding(ui.binding);
        }
        *Binding(ui.binding) = ui.candidate;
        ui.confirmClose = false;
    }
    ui.binding = ui.conflict = -1;
    ui.input.previousKeys = 0xffff;
    ui.input.pendingKeys = 0;
    ui.repeat.previous = PC_UI_KEYS_CARRIED;
}
static void Action(PcUiAction action, ConfigPanelNativeState *state) {
    if (ui.conflict >= 0) {
        if (action.kind == PC_UI_ACTION_CUSTOM && (action.value == 6 || action.value == 7))
            FinishBinding(action.value == 6);
        return;
    }
    if (ui.binding >= 0) {
        if (action.kind == PC_UI_ACTION_CUSTOM && action.value == 7)
            FinishBinding(false);
        return;
    }
    if (action.kind == PC_UI_ACTION_MARK) {
        ui.column = action.value / PC_SETTINGS_KEYS;
        ui.row = action.value % PC_SETTINGS_KEYS - ui.page * 6;
        ui.sidebar = false;
        ui.binding = action.value;
        PcUi_Sound(PC_UI_SOUND_CHOOSE);
    } else if (action.kind == PC_UI_ACTION_TAB) {
        if (ui.category != (unsigned)action.value)
            PcUi_Sound(PC_UI_SOUND_PAGE);
        ui.category = action.value;
        ui.row = 0;
        ui.sidebar = false;
        ui.confirmClose = false;
    } else if (action.kind == PC_UI_ACTION_ROW) {
        ui.row = action.value;
        ui.sidebar = false;
        Change(1, PC_UI_SOUND_CHOOSE);
    } else if (action.kind == PC_UI_ACTION_CUSTOM) {
        if (action.value == 0)
            Apply(state);
        if (action.value == 1) {
            if (Dirty())
                PcUi_Sound(PC_UI_SOUND_CHOOSE);
            ui.draft = *PcSettings_Get();
            SDL_memcpy(ui.game, ui.savedGame, sizeof(ui.game));
            ui.sound = ui.savedSound;
            ui.message[0] = 0;
            ui.confirmClose = false;
        }
        if (action.value == 2) {
            PcUi_Sound(PC_UI_SOUND_CHOOSE);
            PcSettings game = ui.draft;
            PcSettings_Defaults(&ui.draft);
            ui.draft.gameValid = game.gameValid;
            ui.draft.textSpeed = game.textSpeed;
            ui.draft.battleScene = game.battleScene;
            ui.draft.battleStyle = game.battleStyle;
            ui.draft.saveBeforeIR = game.saveBeforeIR;
            ui.draft.sound = game.sound;
            // Which save is played is not a setting of this screen, and the defaults do not change it
            ui.draft.profile = game.profile;
            ui.game[0] = 1;
            ui.game[1] = 0;
            ui.game[2] = 0;
            ui.game[3] = 1;
            ui.sound = 0;
            ui.message[0] = 0;
            ui.confirmClose = false;
        }
        if (action.value == 4 || action.value == 5) {
            if (ui.mousePage != (action.value == 5))
                PcUi_Sound(PC_UI_SOUND_PAGE);
            ui.mousePage = action.value == 5;
            ui.row = 0;
        }
        if (action.value == 8 || action.value == 9) {
            if (ui.controllerBindings != (action.value == 9))
                PcUi_Sound(PC_UI_SOUND_PAGE);
            ui.controllerBindings = action.value == 9;
            ui.row = ui.page = ui.column = 0;
        }
        if (action.value == 3) {
            PcUi_Sound(PC_UI_SOUND_PAGE);
            ui.page ^= 1;
            ui.row = 0;
        }
    }
}
Uint16 PcSettingsUi_FilterKeys(Uint16 keys) {
    ConfigPanelNativeState state;
    if (!State(&state))
        return keys;
    Uint16 pressed;
    PcUiAction action;
    const Uint16 moves = PcUiRepeat_Read(&ui.repeat, PcUiInput_Read(&ui.input, keys, &pressed, &action));
    if (ui.conflict >= 0) {
        if (pressed & PAD_BUTTON_A)
            FinishBinding(true);
        else if (pressed & PAD_BUTTON_B)
            FinishBinding(false);
        else
            Action(action, &state);
        return 0;
    }
    if (ui.binding >= 0) {
        // A key is awaited from the keyboard, so a pad's Back is free to give it up
        if (ui.category == CATEGORY_KEYBOARD && (pressed & PAD_BUTTON_B))
            FinishBinding(false);
        else
            Action(action, &state);
        return 0;
    }
    Action(action, &state);
    if (pressed & PAD_BUTTON_B) {
        if (Dirty() && !ui.confirmClose) {
            ui.confirmClose = true;
            SDL_strlcpy(ui.message, "Unsaved changes. Press Back again to discard, or Apply.", sizeof(ui.message));
            PcUi_Sound(PC_UI_SOUND_OPEN);
        } else
            Close();
    }
    if (pressed & (PAD_BUTTON_L | PAD_BUTTON_R)) {
        ui.category = (ui.category + CATEGORY_COUNT + ((pressed & PAD_BUTTON_L) ? -1 : 1)) % CATEGORY_COUNT;
        ui.row = 0;
        ui.sidebar = false;
        PcUi_Sound(PC_UI_SOUND_PAGE);
    }
    if (ui.category == CATEGORY_CONTROLLER && (pressed & PAD_BUTTON_X)) {
        PcUi_Sound(PC_UI_SOUND_PAGE);
        ui.controllerBindings = !ui.controllerBindings;
        ui.row = ui.page = ui.column = 0;
    }
    if (ui.category == CATEGORY_CONTROLLER && ui.controllerBindings && (pressed & PAD_BUTTON_SELECT)) {
        PcUi_Sound(PC_UI_SOUND_PAGE);
        ui.page ^= 1;
        ui.row = 0;
    }
    const unsigned count = RowCount(), footer = Footer();
    // One ring: the kinds, the pages' tabs where there are any, the rows, and the footer's buttons as one row
    if (moves & (PAD_KEY_UP | PAD_KEY_DOWN)) {
        const bool up = moves & PAD_KEY_UP;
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
    if (moves & (PAD_KEY_LEFT | PAD_KEY_RIGHT)) {
        const int step = (moves & PAD_KEY_LEFT) ? -1 : 1;
        const bool fresh = pressed & (PAD_KEY_LEFT | PAD_KEY_RIGHT);
        if (ui.sidebar) {
            // Tabs do not repeat
            if (fresh && ui.pageTabs) {
                const int other = ui.category == CATEGORY_KEYBOARD ? (ui.mousePage ? 4 : 5)
                                                                   : (ui.controllerBindings ? 8 : 9);
                Action((PcUiAction){ PC_UI_ACTION_CUSTOM, other }, &state);
            } else if (fresh) {
                ui.category = (ui.category + CATEGORY_COUNT + step) % CATEGORY_COUNT;
                ui.row = 0;
                PcUi_Sound(PC_UI_SOUND_PAGE);
            }
        } else if (ui.row >= footer) {
            ui.row = footer + (ui.row - footer + 3 + step) % 3;
            PcUi_Sound(PC_UI_SOUND_MOVE);
        } else if (ui.row < count) {
            if (ui.category == CATEGORY_KEYBOARD && !ui.mousePage) {
                ui.column ^= 1;
                PcUi_Sound(PC_UI_SOUND_MOVE);
            }
            // A controller binding has no value to step through, and only A may start waiting for a button
            else if (!Bindings() && (fresh || Slider(ui.row)))
                Change(step, PC_UI_SOUND_MOVE);
        }
    }
    if (pressed & PAD_BUTTON_A) {
        if (ui.sidebar) {
            ui.sidebar = false;
            PcUi_Sound(PC_UI_SOUND_CHOOSE);
        } else if (ui.row < count)
            Change(1, PC_UI_SOUND_CHOOSE);
        else if (ui.row < footer) {
            // The cursor stays on the button, to turn back with
            ui.page ^= 1;
            PcUi_Sound(PC_UI_SOUND_PAGE);
        } else
            Action((PcUiAction){ PC_UI_ACTION_CUSTOM, (int)(ui.row - footer) }, &state);
    }
    return 0;
}
bool PcSettingsUi_BindingPad(void) {
    ConfigPanelNativeState state;
    return State(&state) && ui.category == CATEGORY_CONTROLLER && ui.binding >= 0;
}
bool PcSettingsUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    ConfigPanelNativeState state;
    if (!State(&state))
        return false;
    ui.video = video;
    if (ui.category == CATEGORY_CONTROLLER && ui.binding >= 0 && ui.conflict < 0 &&
        event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN) {
        SDL_Gamepad *controller = PcSettings_Controller();
        if (!controller || event->gbutton.which != SDL_GetGamepadID(controller))
            return true;
        ui.candidate = event->gbutton.button;
        ui.conflict = PcSettings_ButtonSlot(&ui.draft, ui.candidate);
        if (ui.conflict == ui.binding)
            ui.conflict = -1;
        ui.input.previousKeys = 0xffff;
        ui.input.pendingKeys = 0;
        if (ui.conflict < 0)
            FinishBinding(true);
        else
            PcUi_Sound(PC_UI_SOUND_OPEN);
        return true;
    }
    if (event->type == SDL_EVENT_KEY_DOWN && !event->key.repeat) {
        if (ui.conflict >= 0) {
            if (event->key.scancode == SDL_SCANCODE_RETURN)
                FinishBinding(true);
            if (event->key.scancode == SDL_SCANCODE_ESCAPE)
                FinishBinding(false);
            return true;
        }
        if (ui.binding >= 0) {
            SDL_Scancode key = event->key.scancode;
            if (key == SDL_SCANCODE_ESCAPE) {
                FinishBinding(false);
                return true;
            }
            if (ui.category == CATEGORY_CONTROLLER)
                return true;
            // A key the host keeps for itself is refused, with the reason, and the row goes on waiting
            const char *refusal = key > SDL_SCANCODE_UNKNOWN && key < SDL_SCANCODE_COUNT
                                      ? PcUi_BindingRefusal(key, PcSettings_SlotButton((unsigned)ui.binding % PC_SETTINGS_KEYS))
                                      : NULL;
            if (refusal) {
                SDL_strlcpy(ui.message, refusal, sizeof(ui.message));
                PcUi_Sound(PC_UI_SOUND_REFUSE);
                return true;
            }
            if (key > SDL_SCANCODE_UNKNOWN && key < SDL_SCANCODE_COUNT) {
                ui.candidate = key;
                ui.conflict = -1;
                for (unsigned i = 0; i < PC_SETTINGS_KEYS * 2; i++)
                    if ((int)i != ui.binding && *Binding(i) == key) {
                        ui.conflict = i;
                        break;
                    }
                if (ui.conflict < 0)
                    FinishBinding(true);
                else
                    PcUi_Sound(PC_UI_SOUND_OPEN);
            }
            return true;
        }
        if (event->key.scancode == SDL_SCANCODE_DELETE && ui.category == CATEGORY_KEYBOARD && !ui.mousePage &&
            ui.row < 6 && ui.column) {
            if (ui.draft.alternate[ui.row + ui.page * 6])
                PcUi_Sound(PC_UI_SOUND_BACK);
            ui.draft.alternate[ui.row + ui.page * 6] = 0;
            ui.confirmClose = false;
            return true;
        }
        if (event->key.scancode == SDL_SCANCODE_TAB) {
            ui.sidebar = !ui.sidebar;
            ui.pageTabs = false;
            PcUi_Sound(PC_UI_SOUND_MOVE);
            return true;
        }
        if (event->key.scancode == SDL_SCANCODE_PAGEDOWN || event->key.scancode == SDL_SCANCODE_PAGEUP) {
            if (ui.category == CATEGORY_KEYBOARD || (ui.category == CATEGORY_CONTROLLER && ui.controllerBindings)) {
                ui.page ^= 1;
                PcUi_Sound(PC_UI_SOUND_PAGE);
            }
            return true;
        }
    }
    return PcUiInput_Event(&ui.input, video, event);
}
// A value is lit for a moment when it changes
static void ValueLight(unsigned part, const char *value, PcUiRect rect) {
    const float light = PcUi_Changed(&ui.draft, part, SDL_crc32(0, value, SDL_strlen(value)), PC_UI_MOTION_FLASH);
    if (light > 0)
        PcUi_Fill(rect.x + 2, rect.y + 2, rect.width - 4, rect.height - 4, -0.425f, PcUi_Category()->pale, light * 0.4f);
}

static void Help(Font *font) {
    const char *lines[5] = { "", "", "", "", "" };
    if (ui.category == CATEGORY_GRAPHICS) {
        const char *help[][5] = { { "Use the entire display or", "play in a resizable window.",
                                    "Fullscreen uses the desktop", "resolution." },
                                  { "Choose the window size.", "The widescreen interface", "scales with the window.",
                                    "Fullscreen uses desktop size." },
                                  { "Synchronize drawing with", "the display to avoid tearing.",
                                    "Without it a picture shows", "sooner, but may tear." } };
        for (unsigned i = 0; i < 5; i++)
            lines[i] = help[SDL_min(ui.row, 2)][i];
        if (ui.row == 3) {
            lines[0] = "Smooth polygon edges while";
            lines[1] = "keeping native menus crisp.";
            lines[2] = "Choose 2x or 4x multisampling.";
            lines[3] = "";
        }
        if (ui.row == 4) {
            lines[0] = "Use whole-number scaling of";
            lines[1] = "the 384 x 216 game canvas.";
            lines[2] = "Unused window space is black.";
            lines[3] = "Small windows use fit scaling.";
        }
        if (ui.row == 5) {
            lines[0] = "Choose nearest or linear";
            lines[1] = "filtering for hardware 2D";
            lines[2] = "sprites. Native menus and";
            lines[3] = "text remain crisp.";
        }
        if (ui.row == 6) {
            lines[0] = "Real map: battles take place";
            lines[1] = "where they began. Original:";
            lines[2] = "the game's own backgrounds,";
            lines[3] = "also used where no map fits.";
        }
        if (ui.row == 7) {
            lines[0] = "On the real map: no shadows,";
            lines[1] = "the game's own, or soft or";
            lines[2] = "sharp ones that lie on the";
            lines[3] = "ground under each Pokémon.";
        }
        if (ui.row == 8) {
            lines[0] = "How large the port's own";
            lines[1] = "windows, menus and text are.";
            lines[2] = "";
            lines[3] = "";
        }
    } else if (ui.category == CATEGORY_KEYBOARD) {
        lines[0] = "Select a binding, then press";
        lines[1] = "a key. Escape cancels.";
        lines[2] = "Conflicts ask before swapping.";
        lines[3] = "Menus keep Enter, Esc, arrows.";
        lines[4] = "Page Up / Down: more bindings.";
        if (ui.mousePage) {
            lines[0] = "Choose normal or reversed";
            lines[1] = "wheel navigation for menus.";
            lines[2] = "Pointer movement and clicks";
            lines[3] = "follow the displayed canvas.";
            lines[4] = "";
        }
    } else if (ui.category == CATEGORY_CONTROLLER) {
        lines[0] = ui.controllerBindings ? "Select an action, then press" : "Choose a device, then Apply.";
        lines[1] = ui.controllerBindings ? "a button. Escape cancels." : "The preview shows live input.";
        lines[2] = "Menus: A confirm, B back.";
        lines[3] = "Y: Device / Bindings tab.";
        lines[4] = ui.controllerBindings ? "View: next bindings page." : "LB / RB: change category.";
    } else if (ui.category == CATEGORY_AUDIO) {
        lines[0] = "Music, sound effects and";
        lines[1] = "cries each have a volume";
        lines[2] = "under the master volume.";
        lines[3] = "Apply to hear your changes.";
        if (ui.row == 5) {
            lines[0] = "What the game does while";
            lines[1] = "another window has focus:";
            lines[2] = "keep playing, fall silent,";
            lines[3] = "or stand still and silent.";
        }
    } else if (ui.category == CATEGORY_ACCESSIBILITY && ui.row && ui.row < RowCount()) {
        const char *help[][4] = { { "Menus open and close at", "once, and the title screen's", "drifting lights hold still.", "" },
                                  { "Stronger outlines on the", "selected control, which is", "also marked with an arrow.", "" },
                                  { "Shows drawn frames a second", "and the time a frame takes,", "in the corner of the screen.", "" } };
        for (unsigned i = 0; i < 4; i++)
            lines[i] = help[ui.row - 1][i];
    } else if (ui.category == CATEGORY_GAME && ui.row >= GAME_ROWS && ui.row < 7) {
        const char *help[][4] = { { "How fast the game runs while", "Space is held. Left Shift", "doubles it. Music keeps", "its tempo." },
                                  { "A slim bar over the field with", "the place and the time. F2", "hides it and brings it back.", "" },
                                  { "Closing the window asks", "first, so unsaved progress is", "not lost to a slip.", "" } };
        for (unsigned i = 0; i < 4; i++)
            lines[i] = help[ui.row - GAME_ROWS][i];
    } else {
        lines[0] = "Adjust the original game's";
        lines[1] = "options. Apply changes here,";
        lines[2] = "to save these preferences";
        lines[3] = "alongside your game data.";
    }
    for (unsigned i = 0; i < 5; i++)
        if (lines[i])
            PcUi_LineLabel(font, lines[i], 890, 465 + i * 24, 1235, PC_UI_INK, PC_UI_TEXT_LABEL);
}
bool PcSettingsUi_Draw(void) {
    ConfigPanelNativeState state;
    if (!State(&state))
        return false;
    Font *font = state.font;
    PcUi_BeginControls(font, Phase());
    // Section 13: the six kinds of setting are tabs across the content; under them the left column holds the
    // settings themselves and the right what the one in hand does. The blocks keep their own measures and are
    // stood inside the columns by the drawing origin. Settings take the version's colour.
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "SETTINGS", "OPTIONS", ui.message[0] ? ui.message : Dirty() ? "Unsaved changes" : "All changes applied",
                                          PC_UI_CATEGORY_VERSION, NULL);
    enum { TAB_HEIGHT = 36 };
    for (unsigned i = 0; i < CATEGORY_COUNT; i++) {
        const PcUiRect tab = PcUi_TabRect(frame.content, CATEGORY_COUNT, i);
        PcUi_Tab(font, categories[i], tab, i == ui.category, (PcUiAction){ PC_UI_ACTION_TAB, i });
        // While the keys move among the kinds, the one in view is underlined
        if (i == ui.category && ui.sidebar && !ui.pageTabs)
            PcUi_Fill(PcUi_Glide(&ui.sidebar, 0, tab.x, PC_UI_MOTION_PANEL) + 8, tab.y + TAB_HEIGHT + 2, tab.width - 16, 2, -0.42f, PcUi_Category()->pale, 1);
    }
    const float columnsTop = frame.content.y + TAB_HEIGHT + PC_UI_SPACE_MD;
    const PcUiRect leftPanel = { frame.left.x, columnsTop, frame.left.width, frame.content.y + frame.content.height - columnsTop };
    const PcUiRect rightPanel = { frame.right.x, columnsTop, frame.right.width, leftPanel.height };
    PcUiFrame_SubPanel(leftPanel);
    PcUiFrame_SubPanel(rightPanel);
    const unsigned page = ui.category | ui.page << 4 | (unsigned)ui.mousePage << 5 | (unsigned)ui.controllerBindings << 6;
    PcUiFrame_Page(page, (PcUiRect){ frame.content.x, columnsTop, frame.content.width, leftPanel.height });
    // The settings' block was laid out from x = 312 and y = 160; it starts 16 inside the left panel
    const float mainX = leftPanel.x + (leftPanel.width - 510) / 2 - 312, mainY = leftPanel.y + PC_UI_SPACE_SM - 160;
    // What stands beside it was laid out from x = 876; it is centred in the right panel
    const float sideX = rightPanel.x + (rightPanel.width - 369) / 2 - 876, sideY = mainY;
    PcUi_Origin(mainX, mainY);
    if (ui.category != CATEGORY_KEYBOARD && ui.category != CATEGORY_CONTROLLER)
        PcUi_LineLabel(font, ui.category == CATEGORY_GRAPHICS ? "DISPLAY" : "PREFERENCES", 325, 176, 800, PC_UI_WHITE,
                       PC_UI_TEXT_BUTTON);
    bool controller = ui.category == CATEGORY_CONTROLLER;
    bool bindings = Bindings();
    if (controller) {
        PcUi_CenteredButtonLabel(font, "Device", (PcUiRect){ 312, 160, 248, 38 }, !ui.controllerBindings, true,
                                 (PcUiAction){ PC_UI_ACTION_CUSTOM, 8 });
        PcUi_CenteredButtonLabel(font, "Bindings", (PcUiRect){ 574, 160, 248, 38 }, ui.controllerBindings, true,
                                 (PcUiAction){ PC_UI_ACTION_CUSTOM, 9 });
        if (bindings) {
            PcUi_LineLabel(font, "Action", 328, 210, 520, PC_UI_INK, PC_UI_TEXT_LABEL);
            PcUi_LineCenteredLabel(font, "Button", 542, 210, 805, PC_UI_INK, PC_UI_TEXT_LABEL);
        }
    }
    if (ui.category == CATEGORY_KEYBOARD) {
        PcUi_CenteredButtonLabel(font, "Bindings", (PcUiRect){ 312, 160, 248, 38 }, !ui.mousePage, true,
                                 (PcUiAction){ PC_UI_ACTION_CUSTOM, 4 });
        PcUi_CenteredButtonLabel(font, "Mouse", (PcUiRect){ 574, 160, 248, 38 }, ui.mousePage, true,
                                 (PcUiAction){ PC_UI_ACTION_CUSTOM, 5 });
        if (bindings) {
            PcUi_LineLabel(font, "Action", 328, 210, 520, PC_UI_INK, PC_UI_TEXT_LABEL);
            PcUi_LineCenteredLabel(font, "Primary", 542, 210, 665, PC_UI_INK, PC_UI_TEXT_LABEL);
            PcUi_LineCenteredLabel(font, "Alternate", 682, 210, 805, PC_UI_INK, PC_UI_TEXT_LABEL);
        }
    }
    if (ui.sidebar && ui.pageTabs) {
        const bool second = controller ? ui.controllerBindings : ui.mousePage;
        PcUi_Fill(PcUi_Glide(&ui.pageTabs, ui.category, second ? 582 : 320, PC_UI_MOTION_PANEL), 200, 232, 2, -0.42f,
                  PcUi_Category()->pale, 1);
    }
    for (unsigned i = 0; i < RowCount(); i++) {
        // The rows come from the left one after another; a part is a page's row
        const unsigned part = page << 8 | i;
        const float shown = PcUi_Shown(&ui.row, part, SDL_min(i, 8u) * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
        const PcUiMotion motion = PcUi_MotionBegin();
        if (bindings) {
            PcUiRect rect = { 312, 245 + i * 51, 510, 46 };
            PcUi_Plate(PC_MENU_LIGHT_ROW, rect.x, rect.y, rect.width, rect.height, !ui.sidebar && ui.row == i);
            PcUi_LineLabel(font, Label(i), 328, rect.y + 12, 528, PC_UI_INK, PC_UI_TEXT_LABEL);
            for (unsigned column = 0; column < (controller ? 1 : 2); column++) {
                unsigned slot = i + ui.page * 6 + column * PC_SETTINGS_KEYS;
                const char *label =
                    ui.binding == (int)slot ? (controller ? "Press button..." : "Press key...") : BindingName(slot);
                const PcUiRect button = { 542 + column * 140, rect.y + 5, controller ? 272 : 132, 36 };
                PcUi_CenteredButtonLabel(font, label, button,
                                         !ui.sidebar && ui.row == i && (controller || ui.column == column), true,
                                         (PcUiAction){ PC_UI_ACTION_MARK, slot });
                ValueLight(part | column << 16, BindingName(slot), button);
            }
            PcUi_MotionEnd(motion, (shown - 1) * PC_UI_MOTION_TRAVEL, 0, shown);
            continue;
        }
        bool graphics = ui.category == CATEGORY_GRAPHICS;
        if (graphics && i == 3) {
            // The band of the panel's first heading, drawn behind the text as that one is.
            PcUi_Fill(312, 325, 510, 30, -0.38f, PcUi_Category()->dark, 1);
            PcUi_LineLabel(font, "IMAGE QUALITY", 325, 332, 800, PC_UI_WHITE, PC_UI_TEXT_BUTTON);
        }
        // Seven rows fill the panel at the closer spacing
        bool close = graphics || RowCount() > 6;
        // Nine rows of graphics: three of the display, then six of the picture, closer still
        PcUiRect rect = { 312, graphics ? 211 + i * 38 + (i >= 3 ? 38 : 0) : 211 + i * (close ? 57 : 59), 510,
                          graphics ? 34 : close ? 44 : 50 };
        PcUi_SkinControl(PC_MENU_LIGHT_ROW, rect, !ui.sidebar && ui.row == i, (PcUiAction){ PC_UI_ACTION_ROW, i });
        bool unavailable = host.open && GameRow(i);
        PcUi_RoleLabel(font, Label(i), rect.x + 16, rect.y + SDL_floorf((rect.height - 22) / 2), 592, rect.y + rect.height, unavailable ? PC_UI_DISABLED : PC_UI_INK,
                       PC_UI_TEXT_LABEL);
        const PcUiRect plate = { 610, rect.y + (rect.height - (graphics ? 28 : 36)) / 2, 204, graphics ? 28 : 36 };
        PcUi_Plate(PC_MENU_BUTTON, plate.x, plate.y, plate.width, plate.height, 0);
        char value[64];
        Value(i, value, sizeof(value));
        ValueLight(part, value, plate);
        PcUi_BoxLabel(font, unavailable ? "In game" : value, plate, PC_UI_SPACE_SM, unavailable ? PC_UI_DISABLED : PC_UI_WHITE,
                      PC_UI_TEXT_LABEL);
        PcUi_MotionEnd(motion, (shown - 1) * PC_UI_MOTION_TRAVEL, 0, shown);
    }
    if (bindings)
        PcUi_CenteredButtonLabel(font, ui.page ? "Previous bindings" : "More bindings", (PcUiRect){ 550, 576, 272, 40 },
                                 !ui.sidebar && ui.row == RowCount(), true, (PcUiAction){ PC_UI_ACTION_CUSTOM, 3 });
    PcUi_Origin(sideX, sideY);
    if (bindings) {
        unsigned slot = SDL_min(ui.row, 5) + ui.page * 6 + ui.column * PC_SETTINGS_KEYS;
        if (controller)
            slot = SDL_min(ui.row, 5) + ui.page * 6;
        const char *label = ui.conflict >= 0
                                ? (controller ? PcSettings_ButtonName(ui.candidate) : SDL_GetScancodeName(ui.candidate))
                                : BindingName(slot);
        PcUi_Plate(PC_MENU_BUTTON, 938, 190, 248, 100, ui.binding >= 0);
        PcUi_LineCenteredLabel(font, label, 950, 220, 1170, ui.binding >= 0 ? PC_UI_INK : PC_UI_WHITE,
                               PC_UI_TEXT_HERO_VALUE);
    }
    if (controller && !bindings) {
        SDL_Gamepad *pad = PcSettings_Controller();
        PcUi_Plate(PC_MENU_BUTTON, 876, 163, 369, 140, 0);
        PcUi_LineCenteredLabel(font, pad ? SDL_GetGamepadName(pad) : "NO CONTROLLER CONNECTED", 890, 177, 1235,
                               PC_UI_WHITE, PC_UI_TEXT_LABEL);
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
    PcUi_LineCenteredLabel(font,
                           ui.conflict >= 0  ? "CONFIRM SWAP"
                           : ui.binding >= 0 ? (controller ? "PRESS A BUTTON" : "PRESS A KEY")
                           : bindings        ? "SELECT A BINDING"
                           : controller      ? "LIVE INPUT"
                                             : "PERSONALIZE YOUR GAME",
                           890, 319, 1235, PC_UI_WHITE, PC_UI_TEXT_BUTTON);
    const char *heading = ui.conflict >= 0   ? "CONFLICT PREVIEW"
                          : ui.row < RowCount() ? Label(ui.row)
                          : ui.row < Footer()   ? "MORE BINDINGS"
                                                : "APPLY CHANGES";
    PcUi_LineLabel(font, heading, 890, 405, 1235, PC_UI_CYAN, PC_UI_TEXT_BUTTON);
    if (ui.conflict >= 0) {
        const float shown = PcUi_Shown(&ui.conflict, 0, 0, PC_UI_MOTION_PANEL);
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUi_LineLabel(font, controller ? "BUTTON ALREADY ASSIGNED" : "KEY ALREADY ASSIGNED", 890, 465, 1235, PC_UI_INK,
                       PC_UI_TEXT_BUTTON);
        PcUi_LineLabel(font, keyLabels[ui.conflict % PC_SETTINGS_KEYS], 890, 500, 1235, PC_UI_INK, PC_UI_TEXT_LABEL);
        PcUi_CenteredButtonLabel(font, "Swap", (PcUiRect){ 890, 545, 155, 42 }, true, true,
                                 (PcUiAction){ PC_UI_ACTION_CUSTOM, 6 });
        PcUi_CenteredButtonLabel(font, "Cancel", (PcUiRect){ 1065, 545, 170, 42 }, false, true,
                                 (PcUiAction){ PC_UI_ACTION_CUSTOM, 7 });
        PcUi_MotionEnd(motion, (1 - shown) * PC_UI_MOTION_TRAVEL, 0, shown);
    } else {
        Help(font);
        if (ui.binding >= 0)
            PcUi_CenteredButtonLabel(font, "Cancel", (PcUiRect){ 1065, 585, 170, 32 }, false, true,
                                     (PcUiAction){ PC_UI_ACTION_CUSTOM, 7 });
    }
    PcUi_Origin(0, 0);
    const char *buttons[] = { "Apply", "Revert", "Restore defaults" };
    // The screen's own actions: compact buttons, 36 high and 8 apart, at y = 650 between the panel (to 648) and the
    // footer's strip (688), the group centred on the screen. The hints stay on the strip.
    static const float buttonWidths[3] = { 170, 170, 208 };
    float buttonLeft = (PC_UI_WIDTH - (buttonWidths[0] + buttonWidths[1] + buttonWidths[2] + 2 * PC_UI_SPACE_SM)) / 2;
    for (unsigned i = 0; i < 3; i++) {
        PcUi_CenteredButtonLabel(font, buttons[i], (PcUiRect){ buttonLeft, 650, buttonWidths[i], 36 },
                                 !ui.sidebar && ui.row == Footer() + i, true, (PcUiAction){ PC_UI_ACTION_CUSTOM, i });
        buttonLeft += buttonWidths[i] + PC_UI_SPACE_SM;
    }
    // The footer's groups stand at the left, one after another (the settings take these keys themselves, whatever
    // the game's are bound to)
    float hints = PcUiFrame_KeyHintAt(font, "Enter", "Select", PcUiFrame_FooterLeft(), PcUiFrame_FooterCenter(), 64, PAD_BUTTON_A) + PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_KeyHintAt(font, "Esc", "Back", hints, PcUiFrame_FooterCenter(), 44, PAD_BUTTON_B) + PC_UI_KEY_GROUP_GAP;
    PcUiFrame_KeyHintAt(font, "Tab", "Categories", hints, PcUiFrame_FooterCenter(), 42, 0);
    return true;
}
