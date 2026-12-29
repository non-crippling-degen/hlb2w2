#ifndef POKEBW2_PC_SETTINGS_UI_H
#define POKEBW2_PC_SETTINGS_UI_H
#include "settings.h"
#include "struct_decls.h"

// Every setting that lies in one byte of PcSettings, and after them the two rows of the screen that stand for more
// than one field
enum {
    PC_SETTING_MUSIC,
    PC_SETTING_EFFECTS,
    PC_SETTING_CRIES,
    PC_SETTING_MUTE_UNFOCUSED,
    PC_SETTING_PAUSE_UNFOCUSED,
    PC_SETTING_BACKGROUND_INPUT,
    PC_SETTING_REDUCED_MOTION,
    PC_SETTING_HIGH_CONTRAST,
    PC_SETTING_SHOW_FPS,
    PC_SETTING_HUD,
    PC_SETTING_QUIT_CONFIRM,
    PC_SETTING_FAST_FORWARD,
    PC_SETTING_FULLSCREEN,
    PC_SETTING_PROFILE,
    PC_SETTING_BATTLE_BACKGROUND,
    PC_SETTING_SHADOWS,
    PC_SETTING_UI_SCALE,
    PC_SETTING_RESOLUTION,
    PC_SETTING_VSYNC,
    PC_SETTING_FRAME_LIMIT,
    PC_SETTING_VOLUME,
    PC_SETTING_GAME_VALID,
    PC_SETTING_TEXT_SPEED,
    PC_SETTING_BATTLE_SCENE,
    PC_SETTING_BATTLE_STYLE,
    PC_SETTING_SAVE_BEFORE_IR,
    PC_SETTING_SOUND,
    PC_SETTING_ANTIALIASING,
    PC_SETTING_INTEGER_SCALE,
    PC_SETTING_CONTROLLER,
    PC_SETTING_DEADZONE,
    PC_SETTING_INVERT_WHEEL,
    PC_SETTING_SPRITE_FILTER,
    PC_SETTING_LEFT_STICK,
    PC_SETTING_CONTROLLER_SLOT,
    PC_SETTING_CONTROLLER_CUSTOM,
    PC_SETTING_UNFOCUSED,
    PC_SETTING_DEVICE,
    PC_SETTING_COUNT
};
enum {
    // One of the game's own options: kept with the save, not the host file, and changed only with a game loaded
    PC_SETTING_GAME = 1,
    // A value along a scale, which a held direction runs through
    PC_SETTING_SLIDER = 2,
    // The window has to be set up again when it changes
    PC_SETTING_DISPLAY = 4,
    // A row of the screen with no byte of its own
    PC_SETTING_COMPOSITE = 8,
};
typedef struct {
    // Its byte in PcSettings, its name in the host file (or NULL), and its byte in the save's record with the first
    // version of the record that has it (0 for none)
    size_t offset;
    const char *name;
    Uint8 at, since;
    // The range, the value before anything is chosen, and what Restore defaults gives a game option
    Uint8 low, high, initial, start;
    Uint8 flags;
    // On the screen: a value is shown by its word in choices, or else as (value + base) * unit in format
    const char *label;
    const char *const *choices;
    const char *format;
    Uint8 unit, base;
    const char *help[4];
} PcSettingSpec;
const PcSettingSpec *PcSettings_Spec(unsigned id);
// Every field alike
bool PcSettings_Same(const PcSettings *a, const PcSettings *b);
void PcSettings_CopyGameOptions(PcSettings *to, const PcSettings *from);
// What the Bindings pages call the game button of a slot (0 to PC_SETTINGS_KEYS - 1)
const char *PcSettings_SlotName(unsigned slot);

void PcSettingsUi_Reset(void);
// The settings without a game: opened from the main menu with its font, the host's own settings can be changed and
// the game's are shown but held. Back closes it.
void PcSettingsUi_OpenHost(Font *font);
bool PcSettingsUi_HostOpen(void);
// Whether the next button of the pad is to be bound, whatever else it does
bool PcSettingsUi_BindingPad(void);
bool PcSettingsUi_Draw(void);
Uint16 PcSettingsUi_FilterKeys(Uint16 keys);
bool PcSettingsUi_HandleEvent(PcVideo *video, const SDL_Event *event);
#endif
