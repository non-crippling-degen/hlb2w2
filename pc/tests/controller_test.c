// The controller in use: its layout by make, chosen buttons, coming and going, and what polling it costs.
#include "../settings.h"
#include "check.h"
#include "gfl/backup_card.h"
#include "gfl/key.h"
#include "nitro/host_card.h"
#include <stdio.h>
#include <stdlib.h>

enum { SOUTH = SDL_GAMEPAD_BUTTON_SOUTH, EAST, WEST, NORTH };
enum { SLOT_A = 4, SLOT_B, SLOT_X, SLOT_Y };
static unsigned long allocations;
static void *Count(size_t size) {
    allocations++;
    return malloc(size);
}
static void *CountCleared(size_t count, size_t size) {
    allocations++;
    return calloc(count, size);
}
static void *CountResized(void *memory, size_t size) {
    allocations++;
    return realloc(memory, size);
}
static void Release(void *memory) {
    free(memory);
}
// Events reach the settings as the game's own loop delivers them
static void Pump(void) {
    SDL_Event event;
    while (SDL_PollEvent(&event))
        PcSettings_InputEvent(&event);
}
static SDL_JoystickID Attach(Uint16 vendor, Uint16 product, const char *name) {
    SDL_VirtualJoystickDesc description = { 0 };
    SDL_INIT_INTERFACE(&description);
    description.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    description.naxes = SDL_GAMEPAD_AXIS_COUNT;
    description.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    description.button_mask = (1u << SDL_GAMEPAD_BUTTON_COUNT) - 1;
    description.axis_mask = (1u << SDL_GAMEPAD_AXIS_COUNT) - 1;
    description.vendor_id = vendor;
    description.product_id = product;
    description.name = name;
    SDL_JoystickID id = SDL_AttachVirtualJoystick(&description);
    Pump();
    return id;
}
static SDL_JoystickID Nintendo(void) {
    return Attach(0x057e, 0x2009, "Regression pad N");
}
static SDL_JoystickID Xbox(void) {
    return Attach(0x045e, 0x02ea, "Regression pad X");
}
static SDL_JoystickID Sony(void) {
    return Attach(0x054c, 0x0ce6, "Regression pad S");
}
static void Detach(SDL_JoystickID id) {
    CHECK(SDL_DetachVirtualJoystick(id));
    Pump();
}
// What the game and the port's menus see with one of the pad in use's buttons held
static Uint16 game, menu;
static void Hold(unsigned button) {
    SDL_Joystick *joystick = SDL_GetGamepadJoystick(PcSettings_Controller());
    CHECK(joystick && SDL_SetJoystickVirtualButton(joystick, (Uint8)button, true));
    Pump();
    game = PcSettings_Gamepad();
    menu = PcSettings_MenuGamepad();
    CHECK(SDL_SetJoystickVirtualButton(joystick, (Uint8)button, false));
    Pump();
}
static bool Marked(Uint16 button, const char *mark) {
    const char *shown = PcSettings_ControllerMark(button);
    return shown && !SDL_strcmp(shown, mark);
}
static bool Layout(const PcSettings *settings, Uint16 a, Uint16 b, Uint16 x, Uint16 y) {
    Uint16 bound[PC_SETTINGS_KEYS];
    PcSettings_Buttons(settings, bound);
    for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++)
        for (unsigned j = 0; j < i; j++)
            if (bound[i] == bound[j])
                return false;
    return bound[SLOT_A] == a && bound[SLOT_B] == b && bound[SLOT_X] == x && bound[SLOT_Y] == y;
}
static void Reload(const PcSettings *settings) {
    CHECK(PcSettings_Save(settings));
    PcSettings_Load();
}
int main(void) {
    CHECK(SDL_SetMemoryFunctions(Count, CountCleared, CountResized, Release));
    // Only the pads this test makes: the ones plugged into the machine are left out
    SDL_SetHint(SDL_HINT_JOYSTICK_HIDAPI, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_MFI, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_IOKIT, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    CHECK(SDL_Init(SDL_INIT_GAMEPAD));
    char path[256];
    SDL_snprintf(path, sizeof(path), "controller-test-%llu.sav", (unsigned long long)SDL_GetPerformanceCounter());
    CHECK(PcCard_OpenBackup(path));
    PcSettings_Load();
    Pump();
    CHECK(!PcSettings_Controller() && !PcSettings_Gamepad() && !PcSettings_UsingController());
    CHECK(!PcSettings_ControllerMark(PAD_BUTTON_A));

    // A Nintendo pad: A on the right and B below, in the game, in the menus and in what the hints say
    SDL_JoystickID nintendo = Nintendo();
    CHECK(nintendo && PcSettings_Controller() && SDL_GetGamepadID(PcSettings_Controller()) == nintendo);
    CHECK(!PcSettings_Get()->controllerCustom && Layout(PcSettings_Get(), EAST, SOUTH, NORTH, WEST));
    Hold(EAST);
    CHECK(game == PAD_BUTTON_A && menu == PAD_BUTTON_A && PcSettings_UsingController());
    Hold(SOUTH);
    CHECK(game == PAD_BUTTON_B && menu == PAD_BUTTON_B);
    Hold(NORTH);
    CHECK(game == PAD_BUTTON_X && menu == PAD_BUTTON_X);
    Hold(WEST);
    CHECK(game == PAD_BUTTON_Y && menu == PAD_BUTTON_Y);
    CHECK(Marked(PAD_BUTTON_A, "A") && Marked(PAD_BUTTON_B, "B") && Marked(PAD_BUTTON_X, "X"));
    CHECK(Marked(PAD_BUTTON_Y, "Y") && Marked(PAD_BUTTON_START, "+") && Marked(PAD_BUTTON_L, "L"));
    CHECK(!SDL_strcmp(PcSettings_ButtonName(EAST), "A / East"));
    CHECK(!SDL_strcmp(PcSettings_ButtonName(SOUTH), "B / South"));
    SDL_Event key = { .key = { .type = SDL_EVENT_KEY_DOWN } };
    PcSettings_InputEvent(&key);
    CHECK(!PcSettings_UsingController());

    // Polling and the hints neither look for pads nor allocate
    unsigned long before = allocations;
    unsigned held = 0;
    for (unsigned i = 0; i < 1000; i++) {
        held |= PcSettings_Gamepad() | PcSettings_MenuGamepad();
        held |= PcSettings_UsingController();
        held |= PcSettings_ControllerMark(PAD_BUTTON_A) == NULL;
        held |= PcSettings_ButtonName(EAST) == NULL || PcSettings_Controller() == NULL;
    }
    CHECK(!held && allocations == before);

    // Choosing a button moves that one and the one it displaces, as the settings show them, and nothing else
    PcSettings draft = *PcSettings_Get();
    CHECK(PcSettings_ButtonSlot(&draft, EAST) == SLOT_A && PcSettings_ButtonSlot(&draft, SOUTH) == SLOT_B);
    PcSettings_BindButton(&draft, SLOT_X, EAST);
    CHECK(draft.controllerCustom && Layout(&draft, NORTH, SOUTH, EAST, WEST));
    Reload(&draft);
    CHECK(PcSettings_Get()->controllerCustom && Layout(PcSettings_Get(), NORTH, SOUTH, EAST, WEST));
    Hold(EAST);
    CHECK(game == PAD_BUTTON_X && menu == PAD_BUTTON_A);
    Hold(SOUTH);
    CHECK(game == PAD_BUTTON_B && menu == PAD_BUTTON_B);
    CHECK(Marked(PAD_BUTTON_A, "A"));
    // A button that no slot has displaces nothing
    PcSettings_BindButton(&draft, SLOT_B, SDL_GAMEPAD_BUTTON_LEFT_STICK);
    CHECK(Layout(&draft, NORTH, SDL_GAMEPAD_BUTTON_LEFT_STICK, EAST, WEST));
    CHECK(PcSettings_ButtonSlot(&draft, SOUTH) == -1);
    draft = *PcSettings_Get();

    // Chosen buttons stay where they are when the pad goes, comes back or gives way to another make
    Detach(nintendo);
    CHECK(!PcSettings_Controller() && !PcSettings_Gamepad() && !PcSettings_MenuGamepad());
    CHECK(!PcSettings_UsingController() && !PcSettings_ControllerMark(PAD_BUTTON_A));
    CHECK(Layout(PcSettings_Get(), NORTH, SOUTH, EAST, WEST));
    SDL_JoystickID xbox = Xbox();
    CHECK(xbox && xbox != nintendo && PcSettings_Controller());
    CHECK(SDL_GetGamepadID(PcSettings_Controller()) == xbox);
    CHECK(Layout(PcSettings_Get(), NORTH, SOUTH, EAST, WEST));
    Hold(NORTH);
    CHECK(game == PAD_BUTTON_A && menu == PAD_BUTTON_X);

    // Restoring the defaults gives each make its own: A below on an Xbox pad and on a PlayStation one
    PcSettings_Defaults(&draft);
    CHECK(!draft.controllerCustom);
    Reload(&draft);
    CHECK(Layout(PcSettings_Get(), SOUTH, EAST, NORTH, WEST));
    Hold(SOUTH);
    CHECK(game == PAD_BUTTON_A && menu == PAD_BUTTON_A);
    Hold(EAST);
    CHECK(game == PAD_BUTTON_B && menu == PAD_BUTTON_B);
    CHECK(Marked(PAD_BUTTON_A, "A") && Marked(PAD_BUTTON_B, "B") && Marked(PAD_BUTTON_L, "LB"));
    CHECK(!SDL_strcmp(PcSettings_ButtonName(SOUTH), "A / South"));
    Detach(xbox);
    SDL_JoystickID sony = Sony();
    CHECK(sony && PcSettings_Controller() && Layout(PcSettings_Get(), SOUTH, EAST, NORTH, WEST));
    Hold(SOUTH);
    CHECK(game == PAD_BUTTON_A && menu == PAD_BUTTON_A);
    CHECK(Marked(PAD_BUTTON_A, PC_PAD_CROSS) && Marked(PAD_BUTTON_B, PC_PAD_CIRCLE) && Marked(PAD_BUTTON_R, "R1"));
    CHECK(!SDL_strcmp(PcSettings_ButtonName(SOUTH), "Cross / South"));

    // With two pads the first is used until the other is picked, and the layout follows the pick
    nintendo = Nintendo();
    CHECK(nintendo && SDL_GetGamepadID(PcSettings_Controller()) == sony);
    draft = *PcSettings_Get();
    char guid[33];
    SDL_GUIDToString(SDL_GetGamepadGUIDForID(nintendo), guid, sizeof(guid));
    for (unsigned i = 0; i < 3 && SDL_strcmp(draft.controllerGuid, guid); i++)
        PcSettings_CycleController(&draft, 1);
    CHECK(!SDL_strcmp(draft.controllerGuid, guid));
    CHECK(!SDL_strcmp(PcSettings_ControllerName(&draft), "Regression pad N"));
    Reload(&draft);
    CHECK(SDL_GetGamepadID(PcSettings_Controller()) == nintendo && Layout(PcSettings_Get(), EAST, SOUTH, NORTH, WEST));
    Hold(EAST);
    CHECK(game == PAD_BUTTON_A && menu == PAD_BUTTON_A);
    // The picked pad going away leaves no pad in use, and its return brings it back
    Detach(nintendo);
    CHECK(!PcSettings_Controller() && !SDL_strcmp(PcSettings_ControllerName(PcSettings_Get()), "Disconnected"));
    nintendo = Nintendo();
    CHECK(PcSettings_Controller() && SDL_GetGamepadID(PcSettings_Controller()) == nintendo);
    Hold(EAST);
    CHECK(game == PAD_BUTTON_A);

    // A below can be chosen on a Nintendo pad too, and is kept: B takes the button A gives up
    CHECK(PcSettings_ButtonSlot(&draft, SOUTH) == SLOT_B);
    PcSettings_BindButton(&draft, SLOT_A, SOUTH);
    CHECK(draft.controllerCustom && Layout(&draft, SOUTH, EAST, NORTH, WEST));
    Reload(&draft);
    CHECK(PcSettings_Get()->controllerCustom && Layout(PcSettings_Get(), SOUTH, EAST, NORTH, WEST));
    Hold(SOUTH);
    CHECK(game == PAD_BUTTON_A && menu == PAD_BUTTON_B);

    // A record written before chosen buttons were marked: untouched buttons follow the pad, changed ones are kept
    Uint8 record[PC_SETTINGS_RECORD_SIZE];
    CHECK(PcCard_ReadSettings(record, sizeof(record)) && record[0] == 4 && record[127] == 1);
    record[127] = 0;
    CHECK(PcCard_WriteSettings(record, sizeof(record)));
    PcSettings_Load();
    CHECK(!PcSettings_Get()->controllerCustom && Layout(PcSettings_Get(), EAST, SOUTH, NORTH, WEST));
    record[73 + SLOT_X] = WEST;
    record[73 + SLOT_Y] = NORTH;
    CHECK(PcCard_WriteSettings(record, sizeof(record)));
    PcSettings_Load();
    CHECK(PcSettings_Get()->controllerCustom && Layout(PcSettings_Get(), SOUTH, EAST, WEST, NORTH));
    record[0] = 3;
    CHECK(PcCard_WriteSettings(record, sizeof(record)));
    PcSettings_Load();
    CHECK(PcSettings_Get()->controllerCustom && Layout(PcSettings_Get(), SOUTH, EAST, WEST, NORTH));

    PcSettings_CloseInput();
    Detach(nintendo);
    Detach(sony);
    CHECK(!PcSettings_Controller());
    PcCard_CloseBackup();
    CHECK(SDL_RemovePath(path));
    SDL_Quit();
    return 0;
}
