#ifndef POKEBW2_PC_SETTINGS_H
#define POKEBW2_PC_SETTINGS_H
#include "ui_space.h"
#include "host_settings.h"
#include "video.h"

enum { PC_SETTINGS_KEYS = 12, PC_SETTINGS_RECORD_SIZE = 256 };
typedef struct {
    Uint8 fullscreen, resolution, vsync, frameLimit, volume;
    Uint8 gameValid, textSpeed, battleScene, battleStyle, saveBeforeIR, sound;
    Uint16 keys[PC_SETTINGS_KEYS], alternate[PC_SETTINGS_KEYS];
    Uint8 antialiasing, integerScale, controller, deadzone, invertWheel, spriteFilter;
    // The pad's buttons by place. They count only once the player has chosen some (controllerCustom); until then
    // each pad gets its own layout, see PcSettings_Buttons.
    Uint16 controllerButtons[PC_SETTINGS_KEYS];
    Uint8 controllerCustom;
    char controllerGuid[33];
    Uint8 leftStick;
    Uint8 controllerSlot;
    Uint64 controllerPathHash;
    // The host's own preferences, kept in the host file alone and never in a save. fullscreen is 0 for a window, 1
    // for a borderless window over the desktop and 2 for a display mode of its own.
    Uint8 musicVolume, effectVolume, cryVolume;
    Uint8 muteUnfocused, pauseUnfocused, backgroundInput;
    Uint8 reducedMotion, highContrast, showFps, hud, quitConfirm;
    // How many times the game's speed the fast-forward key gives, 2 to 8
    Uint8 fastForward;
    // Which of the saves is played, counted from 0
    Uint8 profile;
    // Where battles are shown: 0 on the map they began on, 1 on the game's own backgrounds. And the shadow under
    // each Pokémon there: 0 none, 1 the game's own, 2 soft and 3 sharp ones that lie on the map's ground.
    Uint8 battleBackground, shadowQuality;
    // How large the controls held to the screen's edges are drawn: 0 to 4 for 80, 90, 100, 110 and 125 percent
    Uint8 uiScale;
} PcSettings;
void PcSettings_Defaults(PcSettings *settings);
const PcSettings *PcSettings_Get(void);
void PcSettings_Load(void);
// The host file holds everything here that is not the game's own options, so that it is in force from the first
// frame and for every save. path is where it is kept, or NULL for none (the settings then live in the save alone, as
// they did). A host file that does not exist yet is written the first time a save with settings is loaded, from
// that save's: the save itself is left as it is.
void PcSettings_OpenHostFile(const char *path);
bool PcSettings_Save(const PcSettings *settings);
bool PcSettings_ApplyVideo(PcVideo *video, const PcSettings *settings);
Uint16 PcSettings_Key(SDL_Scancode code);
Uint16 PcSettings_Keyboard(void);
// A short name for the key that a DS button is bound to in play ("Z", "Enter", "Bksp"), or "-" for none.
const char *PcSettings_KeyLabel(Uint16 padButton);
// What a key is called on a hint: "Enter", "Bksp", or the key's own name; "-" for none
const char *PcSettings_CodeLabel(SDL_Scancode code);
// The game button of a row of the Bindings page (0 to PC_SETTINGS_KEYS - 1)
Uint16 PcSettings_SlotButton(unsigned slot);
Uint16 PcSettings_Gamepad(void);
Uint16 PcSettings_MenuGamepad(void);
SDL_Gamepad *PcSettings_Controller(void);
void PcSettings_CycleController(PcSettings *settings, int direction);
const char *PcSettings_ControllerName(const PcSettings *settings);
const char *PcSettings_ButtonName(unsigned button);
// The pad's buttons that these settings put the console's twelve on: the ones the player chose, or else the layout
// of the pad in use. That layout has A below and B on the right, except on a pad whose right-hand button is the one
// marked A, where the two keep the console's own places.
void PcSettings_Buttons(const PcSettings *settings, Uint16 bound[PC_SETTINGS_KEYS]);
// The slot that has one of the pad's buttons, or -1, and putting a slot on a button: the slot that had the button
// takes the one given up, and no other slot moves.
int PcSettings_ButtonSlot(const PcSettings *settings, Uint16 button);
void PcSettings_BindButton(PcSettings *settings, unsigned slot, Uint16 button);
// Whether the last thing pressed was on the controller, and the mark on the pad of the button that a DS button is on
// in the menus ("A", "+", "L"), or NULL for one without a mark. Neither looks for controllers.
// The marks of a pad whose face buttons are shapes. They are not text: PcUiFrame_KeyHint draws the shape.
#define PC_PAD_CROSS "\x01"
#define PC_PAD_CIRCLE "\x02"
#define PC_PAD_SQUARE "\x03"
#define PC_PAD_TRIANGLE "\x04"
bool PcSettings_UsingController(void);
const char *PcSettings_ControllerMark(Uint16 padButton);
// The pad's own button for leaving the game, as F10 is the keyboard's: a click of the right stick, or of the left one
// where the player has put a game button on the right. Its name on a hint, or NULL when both are taken, and whether an
// event is a press of it.
const char *PcSettings_LeaveMark(void);
bool PcSettings_LeavePressed(const SDL_Event *event);
void PcSettings_InputEvent(const SDL_Event *event);
void PcSettings_CloseInput(void);
// The drawable's space with the player's UI scale and whole-multiple setting: see ui_space.h
PcUiSpace PcSettings_Space(Uint32 width, Uint32 height);
// The frame of that space: where the game's own picture is shown
PcViewport PcSettings_Viewport(Uint32 width, Uint32 height);
#endif
