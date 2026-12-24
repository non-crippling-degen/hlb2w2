#ifndef POKEBW2_PC_SETTINGS_H
#define POKEBW2_PC_SETTINGS_H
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
} PcSettings;
void PcSettings_Defaults(PcSettings *settings);
const PcSettings *PcSettings_Get(void);
void PcSettings_Load(void);
bool PcSettings_Save(const PcSettings *settings);
bool PcSettings_ApplyVideo(PcVideo *video, const PcSettings *settings);
void PcSettings_LimitFrame(Uint64 start);
Uint16 PcSettings_Key(SDL_Scancode code);
Uint16 PcSettings_Keyboard(void);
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
bool PcSettings_UsingController(void);
const char *PcSettings_ControllerMark(Uint16 padButton);
void PcSettings_InputEvent(const SDL_Event *event);
void PcSettings_CloseInput(void);
PcViewport PcSettings_Viewport(Uint32 width, Uint32 height);
#endif
