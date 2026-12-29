// The settings store: where each setting lies in the save's record and the host file, what older records become,
// what is refused, and which pad is used.
#include "../settings.h"
#include "check.h"
#include "gfl/backup_card.h"
#include "gfl/key.h"
#include "nitro/host_card.h"
#include "save/config.h"
#include <stdio.h>

static const PcSettings *Now(void) {
    return PcSettings_Get();
}
static void Reopen(const char *save) {
    PcCard_CloseBackup();
    CHECK(PcCard_OpenBackup(save));
    PcSettings_Load();
}
static void Put(const char *path, const char *bytes, size_t size, const char *more) {
    SDL_IOStream *file = SDL_IOFromFile(path, "wb");
    CHECK(file && SDL_WriteIO(file, bytes, size) == size);
    CHECK(SDL_WriteIO(file, more, strlen(more)) == strlen(more) && SDL_CloseIO(file));
}
// The record as it is stored, changed in place and loaded again
static void Record(Uint8 record[PC_SETTINGS_RECORD_SIZE]) {
    CHECK(PcCard_ReadSettings(record, PC_SETTINGS_RECORD_SIZE));
}
static void LoadRecord(const Uint8 record[PC_SETTINGS_RECORD_SIZE]) {
    CHECK(PcCard_WriteSettings(record, PC_SETTINGS_RECORD_SIZE));
    PcSettings_Load();
}

static void Defaults(void) {
    // The keys and buttons are bound before any save is opened: the title screen comes first.
    CHECK(Now()->keys[4] == SDL_SCANCODE_Z && Now()->keys[10] == SDL_SCANCODE_RETURN);
    CHECK(Now()->controllerButtons[4] == SDL_GAMEPAD_BUTTON_SOUTH && Now()->leftStick);
    CHECK(Now()->controllerButtons[10] == SDL_GAMEPAD_BUTTON_START);
    CHECK(Now()->volume == 10 && Now()->musicVolume == 10 && Now()->effectVolume == 10 && Now()->cryVolume == 10);
    CHECK(Now()->vsync && Now()->frameLimit == 1 && Now()->controller && Now()->deadzone == 2);
    CHECK(Now()->hud && Now()->quitConfirm && Now()->fastForward == 2 && Now()->shadowQuality == 2);
    CHECK(Now()->uiScale == 2 && !Now()->fullscreen && !Now()->textSpeed && !Now()->gameValid);
}

// The game's picture in windows of two sizes, with whole-number scaling on
static void Viewports(void) {
    static const struct {
        Uint32 width, height;
        float x, y, shownWidth, shownHeight;
    } windows[] = { { 1280, 720, 64, 36, 1152, 648 }, { 320, 180, 0, 0, 320, 180 } };
    for (unsigned i = 0; i < SDL_arraysize(windows); i++) {
        const PcViewport shown = PcSettings_Viewport(windows[i].width, windows[i].height);
        CHECK(shown.x == windows[i].x && shown.y == windows[i].y);
        CHECK(shown.width == windows[i].shownWidth && shown.height == windows[i].shownHeight);
    }
    const PcViewport wide = PcSettings_Viewport(1280, 720);
    float column, line;
    CHECK(PcViewport_MapPointer(wide, 640, 360, &column, &line) && column == 192 && line == 108);
    CHECK(!PcViewport_MapPointer(wide, 63, 360, &column, &line));
}

// Saves and host files are read by every later version, so each setting is held to its byte and its name
static void Layout(void) {
    char save[256], host[256];
    unsigned long long stamp = (unsigned long long)SDL_GetPerformanceCounter();
    SDL_snprintf(save, sizeof(save), "layout-test-%llu.sav", stamp);
    SDL_snprintf(host, sizeof(host), "layout-test-%llu.cfg", stamp);
    CHECK(PcCard_OpenBackup(save));
    PcSettings s;
    PcSettings_Defaults(&s);
    CHECK(PcSettings_Save(&s));
    PcSettings_OpenHostFile(host);
    s.fullscreen = 2, s.resolution = 3, s.vsync = 0, s.frameLimit = 4, s.volume = 9;
    s.gameValid = 1, s.textSpeed = 3, s.battleScene = 1, s.battleStyle = 1, s.saveBeforeIR = 1, s.sound = 1;
    s.antialiasing = 2, s.integerScale = 1, s.controller = 0, s.deadzone = 5, s.invertWheel = 1, s.spriteFilter = 1;
    s.leftStick = 0, s.controllerSlot = 2, s.controllerPathHash = UINT64_C(0x0807060504030201);
    SDL_memcpy(s.controllerGuid, "00112233445566778899aabbccddeeff", 33);
    s.controllerCustom = 1;
    for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++) {
        s.keys[i] = (Uint16)(0x104 + i);
        s.alternate[i] = (Uint16)(0x04 + i);
        s.controllerButtons[i] = (Uint16)(PC_SETTINGS_KEYS - 1 - i);
    }
    s.musicVolume = 1, s.effectVolume = 2, s.cryVolume = 3, s.muteUnfocused = 1, s.pauseUnfocused = 1;
    s.backgroundInput = 1, s.reducedMotion = 1, s.highContrast = 1, s.showFps = 1, s.hud = 0, s.quitConfirm = 0;
    s.fastForward = 8, s.profile = 7, s.battleBackground = 1, s.shadowQuality = 3, s.uiScale = 4;
    CHECK(PcSettings_Save(&s));

    Uint8 expected[PC_SETTINGS_RECORD_SIZE] = { 4, 1, 3, 0, 4, 9 };
    SDL_memcpy(expected + 32, (const Uint8[]){ 1, 3, 1, 1, 1, 1, 2, 1, 0, 5, 1, 1 }, 12);
    for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++) {
        expected[8 + 2 * i] = (Uint8)(4 + i);
        expected[9 + 2 * i] = 1;
        expected[48 + 2 * i] = (Uint8)(4 + i);
        expected[73 + i] = (Uint8)(PC_SETTINGS_KEYS - 1 - i);
    }
    SDL_memcpy(expected + 85, s.controllerGuid, 33);
    SDL_memcpy(expected + 118, (const Uint8[]){ 2, 1, 2, 3, 4, 5, 6, 7, 8, 1 }, 10);
    Uint8 record[PC_SETTINGS_RECORD_SIZE];
    Record(record);
    CHECK(!SDL_memcmp(record, expected, sizeof(expected)));

    // The host file's record has none of the game's options and keeps which kind of fullscreen apart
    SDL_memset(expected + 32, 0, 6);
    char whole[1024];
    int length = SDL_snprintf(whole, sizeof(whole), "# pokebw2-pc host settings\nversion=1\nrecord=");
    for (unsigned i = 0; i < 128; i++)
        length += SDL_snprintf(whole + length, sizeof(whole) - length, "%02x", expected[i]);
    SDL_snprintf(whole + length, sizeof(whole) - length,
                 "\nmusic=1\neffects=2\ncries=3\nmute_unfocused=1\npause_unfocused=1\nbackground_input=1\n"
                 "reduced_motion=1\nhigh_contrast=1\nshow_fps=1\nhud=0\nquit_confirm=0\nfast_forward=8\n"
                 "window_mode=2\nprofile=7\nbattle_background=1\nshadow_quality=3\nui_scale=4\n");
    char *text = SDL_LoadFile(host, NULL);
    CHECK(text && !SDL_strcmp(text, whole));
    SDL_free(text);
    PcCard_CloseBackup();
    PcSettings_OpenHostFile(NULL);
    remove(save);
    remove(host);
}

// Saved, and read back from where it was saved
static void Commit(const PcSettings *wanted) {
    CHECK(PcSettings_Save(wanted));
    PcSettings_Load();
}
// Rewrites the newest record as an older version would have left it, with rubbish where that version had nothing
static void AsVersion(Uint8 version, unsigned from, unsigned length) {
    Uint8 record[PC_SETTINGS_RECORD_SIZE];
    Record(record);
    record[0] = version;
    SDL_memset(record + from, 255, length);
    LoadRecord(record);
}
// Spoils the newest of the records kept at the end of the save, leaving the console's own half erased
static void SpoilNewest(const char *path) {
    enum { CONSOLE = 512 * 1024, RECORD_STRIDE = 272 };
    Uint8 *bytes = SDL_malloc(CONSOLE);
    SDL_IOStream *file = SDL_IOFromFile(path, "r+b");
    CHECK(bytes && file && SDL_ReadIO(file, bytes, CONSOLE) == CONSOLE);
    for (unsigned at = 0; at < CONSOLE; at++)
        CHECK(bytes[at] == 0xff);
    SDL_free(bytes);
    CHECK(SDL_SeekIO(file, CONSOLE + RECORD_STRIDE + 20, SDL_IO_SEEK_SET) >= 0);
    CHECK(SDL_WriteIO(file, "???", 3) == 3 && SDL_CloseIO(file));
}
static void CheckKept(void) {
    const PcSettings *s = Now();
    CHECK(s->volume == 3 && s->frameLimit == 3 && s->textSpeed == 2 && s->antialiasing == 2);
    CHECK(s->invertWheel == 1 && s->spriteFilter == 1 && s->alternate[4] == SDL_SCANCODE_F12);
}

// What a save keeps and how a damaged one falls back
static void SaveRecords(const char *path) {
    CHECK(PcCard_OpenBackup(path));
    PcSettings_Load();
    CHECK(Now()->volume == 10 && Now()->keys[4] == SDL_SCANCODE_Z);
    PcSettings wanted = *Now();
    wanted.gameValid = 1, wanted.textSpeed = 2, wanted.volume = 3, wanted.frameLimit = 3;
    wanted.antialiasing = 2, wanted.integerScale = 1, wanted.spriteFilter = 1, wanted.invertWheel = 1;
    wanted.alternate[4] = SDL_SCANCODE_F12;
    CHECK(PcSettings_Save(&wanted));
    Reopen(path);
    CheckKept();
    CHECK(PcSettings_Key(SDL_SCANCODE_F12) == PAD_BUTTON_A);
    Viewports();
    Config game = { 0 };
    PcSettings_ApplyGame(&game);
    CHECK(Config_GetTextSpeed(&game) == 2);

    // The newest record damaged: the one committed before it comes back
    PcSettings louder = wanted;
    louder.volume = 6;
    CHECK(PcSettings_Save(&louder));
    PcCard_CloseBackup();
    SpoilNewest(path);
    CHECK(PcCard_OpenBackup(path));
    PcSettings_Load();
    CheckKept();

    // Keys that clash are refused, and the console's own flash still takes a write beside the records
    PcSettings clash = wanted;
    clash.keys[0] = clash.keys[1];
    CHECK(!PcSettings_Save(&clash));
    CheckKept();
    unsigned char written = 0x5a, read = 0;
    CHECK(writeFlashWaitSuccess(8, &written, 1, NULL));
    CHECK(readFlashWaitSuccess(8, &read, 1, NULL) && read == written);
    PcSettings_Load();
    CheckKept();
}

// What older records become
static void OldVersions(void) {
    // Version two has its display and input settings and takes the standard buttons
    AsVersion(2, 72, 46);
    CHECK(Now()->leftStick && !Now()->controllerGuid[0]);
    CHECK(Now()->controllerButtons[5] == SDL_GAMEPAD_BUTTON_EAST);
    CheckKept();
    // Version one keeps its keys and has safe values for everything newer
    AsVersion(1, 0, 0);
    CHECK(Now()->controller && Now()->deadzone == 2 && !Now()->antialiasing && !Now()->alternate[4]);
    // Version four names one device; an older record's bytes there are ignored
    PcSettings named = *Now();
    SDL_strlcpy(named.controllerGuid, "00112233445566778899aabbccddeeff", sizeof(named.controllerGuid));
    named.controllerSlot = 2;
    named.controllerPathHash = UINT64_C(0x1122334455667788);
    Commit(&named);
    CHECK(Now()->controllerSlot == 2 && Now()->controllerPathHash == named.controllerPathHash);
    AsVersion(3, 118, 9);
    CHECK(!Now()->controllerSlot && !Now()->controllerPathHash);
}

static SDL_JoystickID AttachPad(void) {
    SDL_VirtualJoystickDesc description;
    SDL_INIT_INTERFACE(&description);
    description.type = SDL_JOYSTICK_TYPE_GAMEPAD;
    description.name = "Settings regression controller";
    description.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
    description.button_mask = (1u << description.nbuttons) - 1;
    description.naxes = SDL_GAMEPAD_AXIS_COUNT;
    description.axis_mask = (1u << description.naxes) - 1;
    const SDL_JoystickID id = SDL_AttachVirtualJoystick(&description);
    CHECK(id && SDL_IsGamepad(id));
    return id;
}
static void Guid(SDL_JoystickID id, char guid[33]) {
    SDL_GUIDToString(SDL_GetGamepadGUIDForID(id), guid, 33);
}
// What the game and the menus read with one button of the pad held
static void Holding(SDL_Joystick *joystick, SDL_GamepadButton button, Uint16 game, Uint16 menu) {
    CHECK(SDL_SetJoystickVirtualButton(joystick, button, true));
    SDL_UpdateJoysticks();
    CHECK(PcSettings_Gamepad() == game && PcSettings_MenuGamepad() == menu);
    CHECK(SDL_SetJoystickVirtualButton(joystick, button, false));
    SDL_UpdateJoysticks();
}
static void Tilted(SDL_Joystick *joystick, Sint16 x, Uint16 game, Uint16 menu) {
    CHECK(SDL_SetJoystickVirtualAxis(joystick, SDL_GAMEPAD_AXIS_LEFTX, x));
    SDL_UpdateJoysticks();
    CHECK(PcSettings_Gamepad() == game && PcSettings_MenuGamepad() == menu);
}

// What is read from the pad in use, under the save that SaveRecords left open
static void Reading(SDL_JoystickID id, SDL_Joystick *joystick) {
    PcSettings wanted = *Now();
    Guid(id, wanted.controllerGuid);
    Commit(&wanted);
    CHECK(!SDL_strcmp(Now()->controllerGuid, wanted.controllerGuid));
    CHECK(!SDL_strcmp(PcSettings_ControllerName(&wanted), "Settings regression controller"));
    const SDL_Event plugged = { .gdevice = { .type = SDL_EVENT_GAMEPAD_ADDED, .which = id } };
    PcSettings_InputEvent(&plugged);
    Holding(joystick, SDL_GAMEPAD_BUTTON_SOUTH, PAD_BUTTON_A, PAD_BUTTON_A);
    Holding(joystick, SDL_GAMEPAD_BUTTON_EAST, PAD_BUTTON_B, PAD_BUTTON_B);
    // Chosen buttons count in the game; the menus keep the pad's own
    wanted.controllerButtons[4] = SDL_GAMEPAD_BUTTON_EAST;
    wanted.controllerButtons[5] = SDL_GAMEPAD_BUTTON_SOUTH;
    wanted.controllerCustom = 1;
    Commit(&wanted);
    Holding(joystick, SDL_GAMEPAD_BUTTON_EAST, PAD_BUTTON_A, PAD_BUTTON_B);
    Tilted(joystick, 5000, 0, 0);
    Tilted(joystick, 20000, PAD_KEY_RIGHT, PAD_KEY_RIGHT);
    wanted.leftStick = 0;
    CHECK(PcSettings_Save(&wanted));
    Tilted(joystick, 20000, 0, PAD_KEY_RIGHT);
    wanted.controller = 0;
    CHECK(PcSettings_Save(&wanted));
    Tilted(joystick, 20000, 0, 0);
    wanted.controller = 1;
    CHECK(PcSettings_Save(&wanted));
    // Two slots on one button, and a GUID with no end, are refused
    PcSettings wrong = wanted;
    wrong.controllerButtons[0] = wrong.controllerButtons[1];
    CHECK(!PcSettings_Save(&wrong));
    wrong = *Now();
    SDL_memset(wrong.controllerGuid, 'x', sizeof(wrong.controllerGuid));
    CHECK(!PcSettings_Save(&wrong));
}

// Two pads of one model: the chosen one is told apart, and keeps being when its path is unknown
static void Twins(SDL_JoystickID first) {
    const SDL_JoystickID second = AttachPad();
    char one[33], two[33];
    Guid(first, one);
    Guid(second, two);
    CHECK(second != first && !SDL_strcmp(one, two));
    PcSettings wanted = *Now();
    SDL_zero(wanted.controllerGuid);
    wanted.controllerSlot = 0;
    wanted.controllerPathHash = 0;
    // Stepping on from Automatic reaches each pad in the order SDL lists them
    int count = 0, steps = 1;
    SDL_JoystickID *listed = SDL_GetGamepads(&count);
    while (steps <= count && listed[steps - 1] != second)
        steps++;
    SDL_free(listed);
    CHECK(steps <= count);
    while (steps--)
        PcSettings_CycleController(&wanted, 1);
    CHECK(!SDL_strcmp(wanted.controllerGuid, two));
    CHECK(SDL_strstr(PcSettings_ControllerName(&wanted), " #"));
    Commit(&wanted);
    CHECK(SDL_GetGamepadID(PcSettings_Controller()) == second);
    wanted.controllerPathHash = UINT64_MAX;
    Commit(&wanted);
    CHECK(SDL_GetGamepadID(PcSettings_Controller()) == second);
    CHECK(SDL_DetachVirtualJoystick(second));
}
static void CheckGone(void) {
    CHECK(!PcSettings_Controller());
    CHECK(!SDL_strcmp(PcSettings_ControllerName(Now()), "Disconnected"));
}
static void Controllers(void) {
    const SDL_JoystickID id = AttachPad();
    SDL_Joystick *joystick = SDL_OpenJoystick(id);
    CHECK(joystick);
    Reading(id, joystick);
    Twins(id);
    CheckGone();
    PcSettings_CloseInput();
    SDL_CloseJoystick(joystick);
    CHECK(SDL_DetachVirtualJoystick(id));
    CheckGone();
}

// The host file: in force before any save, written from a save's settings the first time, and from then on the last
// word on everything but the game's own options.
static void HostFile(void) {
    char save[256], other[256], host[256];
    unsigned long long stamp = (unsigned long long)SDL_GetPerformanceCounter();
    SDL_snprintf(save, sizeof(save), "host-test-%llu.sav", stamp);
    SDL_snprintf(other, sizeof(other), "host-test-%llu-b.sav", stamp);
    SDL_snprintf(host, sizeof(host), "host-test-%llu.cfg", stamp);
    // A save with settings and no host file yet: the host file is written from it, and the save is not touched
    CHECK(PcCard_OpenBackup(save));
    PcSettings_Load();
    PcSettings draft = *Now();
    draft.volume = 4;
    draft.keys[4] = SDL_SCANCODE_K;
    draft.gameValid = 1;
    draft.textSpeed = 1;
    CHECK(PcSettings_Save(&draft));
    PcCard_CloseBackup();
    PcSettings_OpenHostFile(host);
    CHECK(Now()->musicVolume == 10 && Now()->fastForward == 2 && Now()->hud == 1);
    Reopen(save);
    CHECK(Now()->volume == 4 && Now()->keys[4] == SDL_SCANCODE_K);
    CHECK(Now()->gameValid && Now()->textSpeed == 1);
    // New host preferences go to the host file with the rest
    draft = *Now();
    draft.musicVolume = 3;
    draft.reducedMotion = 1;
    draft.fullscreen = 2;
    draft.fastForward = 6;
    draft.volume = 7;
    CHECK(PcSettings_Save(&draft));
    PcCard_CloseBackup();
    // A new session: the host's settings before any save is opened, and none of the game's
    PcSettings_OpenHostFile(host);
    CHECK(Now()->volume == 7 && Now()->musicVolume == 3 && Now()->reducedMotion);
    CHECK(Now()->fullscreen == 2 && Now()->fastForward == 6);
    CHECK(Now()->keys[4] == SDL_SCANCODE_K && !Now()->gameValid);
    // Another save, with nothing saved in it: the host's settings hold, the game's are that save's (none)
    Reopen(other);
    CHECK(Now()->volume == 7 && Now()->musicVolume == 3 && !Now()->gameValid);
    // The first save again: its own game options, the host's everything else
    Reopen(save);
    CHECK(Now()->gameValid && Now()->textSpeed == 1 && Now()->volume == 7);
    PcCard_CloseBackup();
    // A damaged host file is not used, and the defaults stand until a save says otherwise
    Put(host, "record=zz\n", 10, "music=99\n");
    PcSettings_OpenHostFile(host);
    CHECK(Now()->musicVolume == 3); // what was in force stays in force
    // It is set aside, not written over
    char aside[300];
    SDL_snprintf(aside, sizeof(aside), "%s.invalid", host);
    CHECK(SDL_GetPathInfo(aside, NULL) && !SDL_GetPathInfo(host, NULL));
    remove(aside);
    // One value out of range does not lose the save that was being played
    PcSettings chosen = *Now();
    chosen.profile = 7;
    CHECK(PcSettings_Save(&chosen));
    size_t size;
    char *text = SDL_LoadFile(host, &size);
    chosen.profile = 0;
    CHECK(text && PcSettings_Save(&chosen) && Now()->profile == 0);
    Put(host, text, size, "music=99\n");
    SDL_free(text);
    PcSettings_OpenHostFile(host);
    CHECK(Now()->profile == 7);
    // The save that is opened then keeps it: a save's record never names a save
    CHECK(PcCard_OpenBackup(save));
    PcSettings_Load();
    CHECK(Now()->profile == 7);
    PcCard_CloseBackup();
    remove(aside);
    PcSettings_OpenHostFile(NULL);
    remove(save);
    remove(other);
    remove(host);
}

int main(void) {
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    CHECK(SDL_Init(SDL_INIT_GAMEPAD));
    Defaults();
    char path[256];
    SDL_snprintf(path, sizeof(path), "settings-test-%llu.sav", (unsigned long long)SDL_GetPerformanceCounter());
    SaveRecords(path);
    OldVersions();
    Controllers();
    PcCard_CloseBackup();
    CHECK(SDL_RemovePath(path));
    Layout();
    HostFile();
    SDL_Quit();
    return 0;
}
