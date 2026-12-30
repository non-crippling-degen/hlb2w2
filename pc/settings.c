#include "gfl/key.h"
#include "nitro/host_card.h"
#include "save.h"
#include "save/config.h"
#include "settings_ui.h"
#include <stddef.h>
#include <stdlib.h>

enum { RECORD_VERSION = 4, RECORD_USED = 128 };
// Where the record keeps what is more than one byte: the keys, two bytes each, the pad's buttons, one each, the
// device's GUID and the hash of its path
enum { AT_KEYS = 8, AT_ALTERNATE = 48, AT_BUTTONS = 73, AT_GUID = 85, AT_PATH = 119 };

// The twelve game buttons in the order of the Bindings pages, with what each starts on
static const struct {
    Uint16 button, key, pad;
    const char *name;
} slots[PC_SETTINGS_KEYS] = {
    { PAD_KEY_UP, SDL_SCANCODE_UP, SDL_GAMEPAD_BUTTON_DPAD_UP, "Move up" },
    { PAD_KEY_DOWN, SDL_SCANCODE_DOWN, SDL_GAMEPAD_BUTTON_DPAD_DOWN, "Move down" },
    { PAD_KEY_LEFT, SDL_SCANCODE_LEFT, SDL_GAMEPAD_BUTTON_DPAD_LEFT, "Move left" },
    { PAD_KEY_RIGHT, SDL_SCANCODE_RIGHT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT, "Move right" },
    { PAD_BUTTON_A, SDL_SCANCODE_Z, SDL_GAMEPAD_BUTTON_SOUTH, "Confirm" },
    { PAD_BUTTON_B, SDL_SCANCODE_X, SDL_GAMEPAD_BUTTON_EAST, "Back / Run" },
    { PAD_BUTTON_X, SDL_SCANCODE_S, SDL_GAMEPAD_BUTTON_NORTH, "Open menu" },
    { PAD_BUTTON_Y, SDL_SCANCODE_A, SDL_GAMEPAD_BUTTON_WEST, "Registered item" },
    { PAD_BUTTON_L, SDL_SCANCODE_Q, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, "Left shoulder" },
    { PAD_BUTTON_R, SDL_SCANCODE_W, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, "Right shoulder" },
    { PAD_BUTTON_START, SDL_SCANCODE_RETURN, SDL_GAMEPAD_BUTTON_START, "Start" },
    { PAD_BUTTON_SELECT, SDL_SCANCODE_BACKSPACE, SDL_GAMEPAD_BUTTON_BACK, "Select" },
};

static const char *const offOn[] = { "Off", "On" };
static const char *const onOff[] = { "On", "Off" };
static const char *const hidden[] = { "Hidden", "Shown" };
static const char *const speeds[] = { "Slow", "Normal", "Fast", "Instant" };
static const char *const styles[] = { "Shift", "Set" };
static const char *const sounds[] = { "Stereo", "Mono" };
static const char *const unfocused[] = { "Keep playing", "Mute", "Pause game" };
static const char *const windows[] = { "Windowed", "Borderless", "Fullscreen" };
static const char *const resolutions[] = { "1280 x 720", "1600 x 900", "1920 x 1080", "2560 x 1440" };
static const char *const samplings[] = { "Off", "2x MSAA", "4x MSAA" };
static const char *const filters[] = { "Nearest", "Linear" };
static const char *const backgrounds[] = { "Real map", "Original" };
static const char *const shadows[] = { "Off", "Original", "Soft", "Sharp" };
static const char *const scales[] = { "80%", "90%", "100%", "110%", "125%" };
static const char *const directions[] = { "Normal", "Reversed" };

#define FIELD(member) .offset = offsetof(PcSettings, member)
static const PcSettingSpec specs[PC_SETTING_COUNT] = {
    [PC_SETTING_MUSIC] = { FIELD(musicVolume), "music", .high = 10, .initial = 10, .flags = PC_SETTING_SLIDER,
                           .label = "Music", .format = "%u%%", .unit = 10 },
    [PC_SETTING_EFFECTS] = { FIELD(effectVolume), "effects", .high = 10, .initial = 10, .flags = PC_SETTING_SLIDER,
                             .label = "Sound effects", .format = "%u%%", .unit = 10 },
    [PC_SETTING_CRIES] = { FIELD(cryVolume), "cries", .high = 10, .initial = 10, .flags = PC_SETTING_SLIDER,
                           .label = "Pok\u00e9mon cries", .format = "%u%%", .unit = 10 },
    [PC_SETTING_MUTE_UNFOCUSED] = { FIELD(muteUnfocused), "mute_unfocused", .high = 1 },
    [PC_SETTING_PAUSE_UNFOCUSED] = { FIELD(pauseUnfocused), "pause_unfocused", .high = 1 },
    [PC_SETTING_BACKGROUND_INPUT] = { FIELD(backgroundInput), "background_input", .high = 1 },
    [PC_SETTING_REDUCED_MOTION] = { FIELD(reducedMotion), "reduced_motion", .high = 1, .label = "Reduced motion",
                                    .choices = offOn,
                                    .help = { "Menus open and close at", "once, and the title screen's",
                                              "drifting lights hold still.", "" } },
    [PC_SETTING_HIGH_CONTRAST] = { FIELD(highContrast), "high_contrast", .high = 1, .label = "High contrast",
                                   .choices = offOn,
                                   .help = { "Stronger outlines on the", "selected control, which is",
                                             "also marked with an arrow.", "" } },
    [PC_SETTING_SHOW_FPS] = { FIELD(showFps), "show_fps", .high = 1, .label = "Frame rate display", .choices = offOn,
                              .help = { "Shows drawn frames a second", "and the time a frame takes,",
                                        "in the corner of the screen.", "" } },
    [PC_SETTING_HUD] = { FIELD(hud), "hud", .high = 1, .initial = 1, .label = "Location bar", .choices = hidden,
                         .help = { "A slim bar over the field with", "the place and the time. F2",
                                   "hides it and brings it back.", "" } },
    [PC_SETTING_QUIT_CONFIRM] = { FIELD(quitConfirm), "quit_confirm", .high = 1, .initial = 1,
                                  .label = "Ask before quitting", .choices = offOn,
                                  .help = { "Closing the window asks", "first, so unsaved progress is",
                                            "not lost to a slip.", "" } },
    [PC_SETTING_FAST_FORWARD] = { FIELD(fastForward), "fast_forward", .low = 2, .high = 8, .initial = 2,
                                  .flags = PC_SETTING_SLIDER, .label = "Fast-forward", .format = "%ux speed",
                                  .unit = 1,
                                  .help = { "How fast the game runs while", "Space is held. Left Shift",
                                            "doubles it. Music keeps", "its tempo." } },
    // The record knows only a window or not: see Encode
    [PC_SETTING_FULLSCREEN] = { FIELD(fullscreen), "window_mode", .at = 1, .since = 1, .high = 2,
                                .flags = PC_SETTING_DISPLAY, .label = "Display mode", .choices = windows,
                                .help = { "Use the entire display or", "play in a resizable window.",
                                          "Fullscreen uses the desktop", "resolution." } },
    [PC_SETTING_PROFILE] = { FIELD(profile), "profile", .high = PC_SAVE_PROFILES - 1 },
    [PC_SETTING_BATTLE_BACKGROUND] = { FIELD(battleBackground), "battle_background", .high = 1,
                                       .label = "Battle backgrounds", .choices = backgrounds,
                                       .help = { "Real map: battles take place", "where they began. Original:",
                                                 "the game's own backgrounds,", "also used where no map fits." } },
    [PC_SETTING_SHADOWS] = { FIELD(shadowQuality), "shadow_quality", .high = 3, .initial = 2,
                             .label = "Battle shadows", .choices = shadows,
                             .help = { "On the real map: no shadows,", "the game's own, or soft or",
                                       "sharp ones that lie on the", "ground under each Pok\u00e9mon." } },
    [PC_SETTING_UI_SCALE] = { FIELD(uiScale), "ui_scale", .high = PC_UI_SCALES - 1, .initial = 2,
                              .flags = PC_SETTING_SLIDER, .label = "Interface scale", .choices = scales,
                              .help = { "How large the port's own", "windows, menus and text are.", "", "" } },
    [PC_SETTING_RESOLUTION] = { FIELD(resolution), .at = 2, .since = 1, .high = 3, .flags = PC_SETTING_DISPLAY,
                                .label = "Window resolution", .choices = resolutions,
                                .help = { "Choose the window size.", "The widescreen interface",
                                          "scales with the window.", "Fullscreen uses desktop size." } },
    [PC_SETTING_VSYNC] = { FIELD(vsync), .at = 3, .since = 1, .high = 1, .initial = 1, .flags = PC_SETTING_DISPLAY,
                           .label = "VSync", .choices = offOn,
                           .help = { "Synchronize drawing with", "the display to avoid tearing.",
                                     "Without it a picture shows", "sooner, but may tear." } },
    [PC_SETTING_FRAME_LIMIT] = { FIELD(frameLimit), .at = 4, .since = 1, .high = 4, .initial = 1 },
    [PC_SETTING_VOLUME] = { FIELD(volume), .at = 5, .since = 1, .high = 10, .initial = 10, .flags = PC_SETTING_SLIDER,
                            .label = "Master volume", .format = "%u%%", .unit = 10 },
    [PC_SETTING_GAME_VALID] = { FIELD(gameValid), .at = 32, .since = 1, .high = 1, .flags = PC_SETTING_GAME },
    [PC_SETTING_TEXT_SPEED] = { FIELD(textSpeed), .at = 33, .since = 1, .high = 3, .start = 1,
                                .flags = PC_SETTING_GAME, .label = "Text speed", .choices = speeds },
    [PC_SETTING_BATTLE_SCENE] = { FIELD(battleScene), .at = 34, .since = 1, .high = 1, .flags = PC_SETTING_GAME,
                                  .label = "Battle animations", .choices = onOff },
    [PC_SETTING_BATTLE_STYLE] = { FIELD(battleStyle), .at = 35, .since = 1, .high = 1, .flags = PC_SETTING_GAME,
                                  .label = "Battle style", .choices = styles },
    [PC_SETTING_SAVE_BEFORE_IR] = { FIELD(saveBeforeIR), .at = 36, .since = 1, .high = 1, .start = 1,
                                    .flags = PC_SETTING_GAME, .label = "Save before IR", .choices = offOn },
    [PC_SETTING_SOUND] = { FIELD(sound), .at = 37, .since = 1, .high = 1, .flags = PC_SETTING_GAME,
                           .label = "Sound output", .choices = sounds },
    [PC_SETTING_ANTIALIASING] = { FIELD(antialiasing), .at = 38, .since = 2, .high = 2, .flags = PC_SETTING_DISPLAY,
                                  .label = "3D anti-aliasing", .choices = samplings,
                                  .help = { "Smooth polygon edges while", "keeping native menus crisp.",
                                            "Choose 2x or 4x multisampling.", "" } },
    [PC_SETTING_INTEGER_SCALE] = { FIELD(integerScale), .at = 39, .since = 2, .high = 1, .label = "Integer scaling",
                                   .choices = offOn,
                                   .help = { "Use whole-number scaling of", "the 384 x 216 game canvas.",
                                             "Unused window space is black.", "Small windows use fit scaling." } },
    [PC_SETTING_CONTROLLER] = { FIELD(controller), .at = 40, .since = 2, .high = 1, .initial = 1,
                                .label = "Controller input", .choices = offOn },
    [PC_SETTING_DEADZONE] = { FIELD(deadzone), .at = 41, .since = 2, .high = 5, .initial = 2,
                              .flags = PC_SETTING_SLIDER, .label = "Stick deadzone", .format = "%u%%", .unit = 10,
                              .base = 1 },
    [PC_SETTING_INVERT_WHEEL] = { FIELD(invertWheel), .at = 42, .since = 2, .high = 1,
                                  .label = "Mouse wheel direction", .choices = directions },
    [PC_SETTING_SPRITE_FILTER] = { FIELD(spriteFilter), .at = 43, .since = 2, .high = 1,
                                   .label = "2D sprite filtering", .choices = filters,
                                   .help = { "Choose nearest or linear", "filtering for hardware 2D",
                                             "sprites. Native menus and", "text remain crisp." } },
    [PC_SETTING_LEFT_STICK] = { FIELD(leftStick), .at = 72, .since = 3, .high = 1, .initial = 1,
                                .label = "Left stick movement", .choices = offOn },
    [PC_SETTING_CONTROLLER_SLOT] = { FIELD(controllerSlot), .at = 118, .since = 4, .high = 255 },
    [PC_SETTING_CONTROLLER_CUSTOM] = { FIELD(controllerCustom), .at = 127, .since = 4, .high = 1 },
    [PC_SETTING_UNFOCUSED] = { .flags = PC_SETTING_COMPOSITE, .high = 2, .label = "Out of focus", .choices = unfocused,
                               .help = { "What the game does while", "another window has focus:",
                                         "keep playing, fall silent,", "or stand still and silent." } },
    [PC_SETTING_DEVICE] = { .flags = PC_SETTING_COMPOSITE, .label = "Preferred device" },
};

const PcSettingSpec *PcSettings_Spec(unsigned id) {
    return &specs[id];
}
const char *PcSettings_SlotName(unsigned slot) {
    return slots[slot].name;
}
static bool Stored(const PcSettingSpec *spec) {
    return !(spec->flags & PC_SETTING_COMPOSITE);
}
static Uint8 *Byte(PcSettings *settings, const PcSettingSpec *spec) {
    return (Uint8 *)settings + spec->offset;
}
static Uint8 Value(const PcSettings *settings, const PcSettingSpec *spec) {
    return ((const Uint8 *)settings)[spec->offset];
}

void PcSettings_Defaults(PcSettings *settings) {
    SDL_zerop(settings);
    for (const PcSettingSpec *spec = specs; spec < specs + PC_SETTING_COUNT; spec++)
        if (Stored(spec))
            *Byte(settings, spec) = spec->initial;
    for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++) {
        settings->keys[i] = slots[i].key;
        settings->controllerButtons[i] = slots[i].pad;
    }
}
// The settings in force. They start as the defaults: the save that holds them is only opened once the title screen is
// passed, and the keys and buttons have to work before that.
static PcSettings *Current(void) {
    static PcSettings current;
    static bool filled;
    if (!filled) {
        PcSettings_Defaults(&current);
        filled = true;
    }
    return &current;
}
const PcSettings *PcSettings_Get(void) {
    return Current();
}
bool PcSettings_Same(const PcSettings *a, const PcSettings *b) {
    for (const PcSettingSpec *spec = specs; spec < specs + PC_SETTING_COUNT; spec++)
        if (Stored(spec) && Value(a, spec) != Value(b, spec))
            return false;
    return !SDL_memcmp(a->keys, b->keys, sizeof(a->keys)) &&
           !SDL_memcmp(a->alternate, b->alternate, sizeof(a->alternate)) &&
           !SDL_memcmp(a->controllerButtons, b->controllerButtons, sizeof(a->controllerButtons)) &&
           !SDL_strcmp(a->controllerGuid, b->controllerGuid) && a->controllerPathHash == b->controllerPathHash;
}
void PcSettings_CopyGameOptions(PcSettings *to, const PcSettings *from) {
    for (const PcSettingSpec *spec = specs; spec < specs + PC_SETTING_COUNT; spec++)
        if (spec->flags & PC_SETTING_GAME)
            *Byte(to, spec) = Value(from, spec);
}

// No device, or one named by all 32 digits of its GUID
static bool ValidDevice(const PcSettings *s) {
    if (s->controllerGuid[32])
        return false;
    if (!s->controllerGuid[0])
        return !s->controllerSlot && !s->controllerPathHash;
    for (unsigned i = 0; i < 32; i++)
        if (!SDL_isxdigit((unsigned char)s->controllerGuid[i]))
            return false;
    return true;
}
// Each key opens one game button: every primary one is set, an alternate may be empty, none is Escape or used twice
static bool ValidKeys(const PcSettings *s) {
    Uint16 codes[2 * PC_SETTINGS_KEYS];
    SDL_memcpy(codes, s->keys, sizeof(s->keys));
    SDL_memcpy(codes + PC_SETTINGS_KEYS, s->alternate, sizeof(s->alternate));
    for (unsigned i = 0; i < SDL_arraysize(codes); i++) {
        if (!codes[i]) {
            if (i < PC_SETTINGS_KEYS)
                return false;
            continue;
        }
        if (codes[i] >= SDL_SCANCODE_COUNT || codes[i] == SDL_SCANCODE_ESCAPE)
            return false;
        for (unsigned j = 0; j < i; j++)
            if (codes[i] == codes[j])
                return false;
    }
    return true;
}
static bool Valid(const PcSettings *s) {
    for (const PcSettingSpec *spec = specs; spec < specs + PC_SETTING_COUNT; spec++)
        if (Stored(spec) && (Value(s, spec) < spec->low || Value(s, spec) > spec->high))
            return false;
    for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++) {
        if (s->controllerButtons[i] >= SDL_GAMEPAD_BUTTON_COUNT)
            return false;
        for (unsigned j = 0; j < i; j++)
            if (s->controllerButtons[i] == s->controllerButtons[j])
                return false;
    }
    return ValidDevice(s) && ValidKeys(s);
}

static void PutNumber(Uint8 *at, Uint64 value, unsigned bytes) {
    for (unsigned i = 0; i < bytes; i++)
        at[i] = (Uint8)(value >> (8 * i));
}
static Uint64 TakeNumber(const Uint8 *at, unsigned bytes) {
    Uint64 value = 0;
    for (unsigned i = 0; i < bytes; i++)
        value |= (Uint64)at[i] << (8 * i);
    return value;
}
// A record as the save keeps it, into settings that already hold the host's own preferences. What an older version
// does not have takes its default.
static bool Decode(const Uint8 *data, PcSettings *out) {
    const unsigned version = data[0];
    if (version < 1 || version > RECORD_VERSION)
        return false;
    PcSettings loaded = *out;
    for (const PcSettingSpec *spec = specs; spec < specs + PC_SETTING_COUNT; spec++)
        if (spec->since)
            *Byte(&loaded, spec) = version >= spec->since ? data[spec->at] : spec->initial;
    bool chosen = false;
    for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++) {
        loaded.keys[i] = (Uint16)TakeNumber(data + AT_KEYS + 2 * i, 2);
        loaded.alternate[i] = version >= 2 ? (Uint16)TakeNumber(data + AT_ALTERNATE + 2 * i, 2) : 0;
        loaded.controllerButtons[i] = version >= 3 ? data[AT_BUTTONS + i] : slots[i].pad;
        chosen = chosen || loaded.controllerButtons[i] != slots[i].pad;
    }
    SDL_zero(loaded.controllerGuid);
    if (version >= 3)
        SDL_memcpy(loaded.controllerGuid, data + AT_GUID, sizeof(loaded.controllerGuid));
    loaded.controllerPathHash = version >= 4 ? TakeNumber(data + AT_PATH, 8) : 0;
    // Buttons that were chosen stay as they are. A record from before the mark existed has it clear, and its buttons
    // were chosen if they are not the ones every record began with.
    loaded.controllerCustom |= chosen;
    if (!Valid(&loaded))
        return false;
    *out = loaded;
    return true;
}
static void Encode(const PcSettings *settings, Uint8 data[PC_SETTINGS_RECORD_SIZE]) {
    SDL_memset(data, 0, PC_SETTINGS_RECORD_SIZE);
    data[0] = RECORD_VERSION;
    for (const PcSettingSpec *spec = specs; spec < specs + PC_SETTING_COUNT; spec++)
        if (spec->since)
            data[spec->at] = Value(settings, spec);
    // A save's record knows a window and fullscreen; which kind of fullscreen is the host file's to say
    data[specs[PC_SETTING_FULLSCREEN].at] = settings->fullscreen != 0;
    for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++) {
        PutNumber(data + AT_KEYS + 2 * i, settings->keys[i], 2);
        PutNumber(data + AT_ALTERNATE + 2 * i, settings->alternate[i], 2);
        data[AT_BUTTONS + i] = (Uint8)settings->controllerButtons[i];
    }
    SDL_memcpy(data + AT_GUID, settings->controllerGuid, sizeof(settings->controllerGuid));
    PutNumber(data + AT_PATH, settings->controllerPathHash, 8);
}

static char *hostPath;
static bool hostLoaded;
// The pads and the one in use, see below
enum { PADS = 16 };
typedef struct {
    SDL_JoystickID id;
    char guid[33], name[64];
    Uint64 path;
} Pad;
static struct {
    bool listed;
    int count;
    Pad pads[PADS];
    SDL_Gamepad *pad;
    bool nintendo, sony;
    // What is printed on the four face buttons, and the bindings in force in the game and in the port's own menus
    const char *marks[4];
    char names[4][24];
    Uint16 game[PC_SETTINGS_KEYS], menu[PC_SETTINGS_KEYS];
} controller = { .names = { "A / South", "B / East", "X / West", "Y / North" } };
static bool usingController;
static void Apply(const PcSettings *settings) {
    *Current() = *settings;
    controller.listed = false;
}

// The host file: lines of name=value. The record is the save's own, in hexadecimal, so both are read by one reader.
static bool WriteHostFile(const PcSettings *settings) {
    if (!hostPath)
        return true;
    Uint8 data[PC_SETTINGS_RECORD_SIZE];
    PcSettings host = *settings;
    PcSettings_CopyGameOptions(&host, &(PcSettings){ 0 });
    Encode(&host, data);
    char text[2048];
    size_t length = (size_t)SDL_snprintf(text, sizeof(text), "# pokebw2-pc host settings\nversion=1\nrecord=");
    for (unsigned i = 0; i < RECORD_USED; i++)
        length += (size_t)SDL_snprintf(text + length, sizeof(text) - length, "%02x", data[i]);
    for (const PcSettingSpec *spec = specs; spec < specs + PC_SETTING_COUNT; spec++)
        if (spec->name)
            length += (size_t)SDL_snprintf(text + length, sizeof(text) - length, "\n%s=%u", spec->name,
                                           Value(settings, spec));
    text[length++] = '\n';
    // Written beside the file and moved over it, so a failed write leaves the old one whole
    char *temporary = NULL;
    if (SDL_asprintf(&temporary, "%s.tmp", hostPath) < 0)
        return false;
    bool saved = SDL_SaveFile(temporary, text, length);
    if (saved) {
        PcCard_SyncFile(temporary);
        saved = SDL_RenamePath(temporary, hostPath);
    }
    if (!saved)
        SDL_RemovePath(temporary);
    SDL_free(temporary);
    return saved;
}
// What follows "name=" on the last line that starts so, or NULL. A line shorter than least does not count.
static const char *HostValue(const char *text, const char *name, size_t least) {
    const size_t length = SDL_strlen(name);
    const char *found = NULL;
    for (const char *line = text; line;) {
        const char *end = SDL_strchr(line, '\n');
        const size_t width = end ? (size_t)(end - line) : SDL_strlen(line);
        if (width > length + least && !SDL_strncmp(line, name, length) && line[length] == '=')
            found = line + length + 1;
        line = end ? end + 1 : NULL;
    }
    return found;
}
// The record first, then the named lines over it, whichever order the file has them in
static bool ReadHostFile(const char *text, PcSettings *loaded) {
    PcSettings_Defaults(loaded);
    bool record = false;
    const char *hex = HostValue(text, "record", 2 * RECORD_USED);
    if (hex) {
        Uint8 data[PC_SETTINGS_RECORD_SIZE] = { 0 };
        for (unsigned i = 0; i < RECORD_USED; i++) {
            const char byte[3] = { hex[i * 2], hex[i * 2 + 1], 0 };
            data[i] = (Uint8)SDL_strtoul(byte, NULL, 16);
        }
        record = Decode(data, loaded);
    }
    for (const PcSettingSpec *spec = specs; spec < specs + PC_SETTING_COUNT; spec++) {
        const char *value = spec->name ? HostValue(text, spec->name, 0) : NULL;
        // Anything too large for the field is kept too large, for the check to refuse
        if (value)
            *Byte(loaded, spec) = (Uint8)SDL_min(SDL_strtoul(value, NULL, 10), 255ul);
    }
    PcSettings_CopyGameOptions(loaded, &(PcSettings){ 0 });
    return record && Valid(loaded);
}

void PcSettings_OpenHostFile(const char *path) {
    SDL_free(hostPath);
    hostPath = path ? SDL_strdup(path) : NULL;
    hostLoaded = false;
    char *text = hostPath ? SDL_LoadFile(hostPath, NULL) : NULL;
    if (!text)
        return;
    PcSettings loaded;
    const bool good = ReadHostFile(text, &loaded);
    SDL_free(text);
    // A file that cannot be read as a whole is not used and what was in force stands, but for the save that was
    // being played: another save is not opened in its place. The file is set aside before one is written over it.
    if (!good) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Host settings in %s are not valid; using the defaults", hostPath);
        if (loaded.profile < PC_SAVE_PROFILES)
            Current()->profile = loaded.profile;
        char *aside = NULL;
        if (SDL_asprintf(&aside, "%s.invalid", hostPath) >= 0)
            SDL_RenamePath(hostPath, aside);
        SDL_free(aside);
        return;
    }
    Apply(&loaded);
    hostLoaded = true;
}

void PcSettings_Load(void) {
    Uint8 data[PC_SETTINGS_RECORD_SIZE];
    PcSettings loaded;
    PcSettings_Defaults(&loaded);
    const bool saved = PcCard_ReadSettings(data, sizeof(data)) && Decode(data, &loaded);
    // Which save is played is never in a save's record: it is the one that was opened
    loaded.profile = Current()->profile;
    if (hostLoaded) {
        // The host file has the last word on everything but the game's own options
        PcSettings host = *Current();
        PcSettings_CopyGameOptions(&host, &loaded);
        loaded = host;
    } else if (saved && hostPath) {
        hostLoaded = WriteHostFile(&loaded);
        if (!hostLoaded)
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Writing host settings to %s: %s", hostPath, SDL_GetError());
    }
    Apply(&loaded);
}
bool PcSettings_Save(const PcSettings *settings) {
    if (!Valid(settings))
        return SDL_SetError("Invalid settings");
    Uint8 data[PC_SETTINGS_RECORD_SIZE];
    Encode(settings, data);
    // A save that has no file yet is not given one to hold settings the host file keeps anyway: it would look like
    // an empty saved game.
    if ((!hostPath || PcCard_HasFile()) && !PcCard_WriteSettings(data, sizeof(data)))
        return false;
    if (!WriteHostFile(settings)) {
        // The host file has the last word at the next start, so settings it does not hold are not saved
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Writing host settings to %s: %s", hostPath, SDL_GetError());
        return false;
    }
    hostLoaded = hostLoaded || hostPath;
    Apply(settings);
    return true;
}
bool PcSettings_ApplyVideo(PcVideo *video, const PcSettings *settings) {
    static const int sizes[][2] = { { 1280, 720 }, { 1600, 900 }, { 1920, 1080 }, { 2560, 1440 } };
    static const SDL_GPUSampleCount counts[] = { SDL_GPU_SAMPLECOUNT_1, SDL_GPU_SAMPLECOUNT_2, SDL_GPU_SAMPLECOUNT_4 };
    static const SDL_GPUTextureFormat formats[] = { SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                                    SDL_GPU_TEXTUREFORMAT_D32_FLOAT };
    if (!Valid(settings))
        return SDL_SetError("Invalid display settings");
    for (unsigned i = 0; i < SDL_arraysize(formats); i++)
        if (!SDL_GPUTextureSupportsSampleCount(video->device, formats[i], counts[settings->antialiasing]))
            return SDL_SetError("This GPU does not support the selected multisampling mode");
    const SDL_GPUPresentMode mode = settings->vsync ? SDL_GPU_PRESENTMODE_VSYNC : SDL_GPU_PRESENTMODE_IMMEDIATE;
    if (!SDL_WindowSupportsGPUPresentMode(video->device, video->window, mode))
        return SDL_SetError("This display does not support the selected VSync mode");
    // A display mode of its own is the desktop's, taken whole; a borderless window needs none
    const SDL_DisplayMode *own =
        settings->fullscreen == 2 ? SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(video->window)) : NULL;
    const int *size = sizes[settings->resolution];
    return SDL_SetGPUSwapchainParameters(video->device, video->window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode) &&
           SDL_SetWindowFullscreenMode(video->window, own) &&
           SDL_SetWindowFullscreen(video->window, settings->fullscreen != 0) &&
           (settings->fullscreen || SDL_SetWindowSize(video->window, size[0], size[1]));
}

// Test aid: POKEBW2_TEST_REBIND="4:F,8:1" binds, for the run, the game's button of that index (the order of the
// Bindings page: 0 to 3 the arrows, 4 A, 5 B, 6 X, 7 Y, 8 L, 9 R, 10 Start, 11 Select) to the named key
static void TestRebind(void) {
    static bool done;
    const char *value = SDL_getenv("POKEBW2_TEST_REBIND");
    if (done || !value)
        return;
    done = true;
    while (*value) {
        char name[32];
        unsigned index = (unsigned)SDL_strtoul(value, (char **)&value, 10), length = 0;
        if (*value == ':')
            value++;
        while (*value && *value != ',' && length + 1 < sizeof(name))
            name[length++] = *value++;
        name[length] = 0;
        SDL_Scancode code = SDL_GetScancodeFromName(name);
        if (index < PC_SETTINGS_KEYS && code != SDL_SCANCODE_UNKNOWN) {
            Current()->keys[index] = (Uint16)code;
            Current()->alternate[index] = 0;
        }
        if (*value == ',')
            value++;
    }
}

Uint16 PcSettings_SlotButton(unsigned slot) {
    return slot < PC_SETTINGS_KEYS ? slots[slot].button : 0;
}
// The slot of a game button, or PC_SETTINGS_KEYS
static unsigned SlotOf(Uint16 padButton) {
    unsigned slot = 0;
    while (slot < PC_SETTINGS_KEYS && slots[slot].button != padButton)
        slot++;
    return slot;
}
Uint16 PcSettings_Key(SDL_Scancode code) {
    TestRebind();
    const PcSettings *current = Current();
    for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++)
        if (current->keys[i] == code || (code && current->alternate[i] == code))
            return slots[i].button;
    return 0;
}
const char *PcSettings_CodeLabel(SDL_Scancode code) {
    static const struct {
        SDL_Scancode code;
        const char *label;
    } names[] = { { SDL_SCANCODE_RETURN, "Enter" },  { SDL_SCANCODE_BACKSPACE, "Bksp" }, { SDL_SCANCODE_ESCAPE, "Esc" },
                  { SDL_SCANCODE_SPACE, "Space" },   { SDL_SCANCODE_TAB, "Tab" },        { SDL_SCANCODE_UP, "Up" },
                  { SDL_SCANCODE_DOWN, "Down" },     { SDL_SCANCODE_LEFT, "Left" },      { SDL_SCANCODE_RIGHT, "Right" },
                  { SDL_SCANCODE_LSHIFT, "Shift" },  { SDL_SCANCODE_RSHIFT, "RShift" },  { SDL_SCANCODE_LCTRL, "Ctrl" },
                  { SDL_SCANCODE_RCTRL, "RCtrl" },   { SDL_SCANCODE_DELETE, "Del" } };
    for (unsigned n = 0; n < SDL_arraysize(names); n++)
        if (names[n].code == code)
            return names[n].label;
    const char *name = code ? SDL_GetScancodeName(code) : "";
    return *name ? name : "-";
}
const char *PcSettings_KeyLabel(Uint16 padButton) {
    TestRebind();
    const unsigned slot = SlotOf(padButton);
    if (slot == PC_SETTINGS_KEYS)
        return "-";
    const Uint16 key = Current()->keys[slot];
    return PcSettings_CodeLabel(key ? key : Current()->alternate[slot]);
}
Uint16 PcSettings_Keyboard(void) {
    const bool *down = SDL_GetKeyboardState(NULL);
    const PcSettings *current = Current();
    Uint16 held = down[SDL_SCANCODE_ESCAPE] ? PAD_BUTTON_B : 0;
    // Scancode 0 is no key and is never down
    for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++)
        if (down[current->keys[i]] || down[current->alternate[i]])
            held |= slots[i].button;
    return held;
}

BOOL PcSettings_InstantText(void) {
    return Current()->gameValid && Current()->textSpeed == 3;
}

void PcSettings_ApplyGame(Config *config) {
    const PcSettings *current = Current();
    if (current->gameValid) {
        // Instant is the host's own speed; the save keeps Fast.
        Config_SetTextSpeed(config, current->textSpeed > 2 ? 2 : current->textSpeed);
        Config_SetBattleScene(config, current->battleScene);
        Config_SetBattleStyle(config, current->battleStyle);
        Config_SetSaveBeforeIR(config, current->saveBeforeIR);
        Config_SetSoundFlags(config, current->sound);
    }
}

PcUiSpace PcSettings_Space(Uint32 width, Uint32 height) {
    // Test aid: POKEBW2_TEST_UI_SCALE=0..4 stands in for the Interface scale setting
    const char *test = SDL_getenv("POKEBW2_TEST_UI_SCALE");
    unsigned scale = test ? (unsigned)SDL_clamp(SDL_atoi(test), 0, PC_UI_SCALES - 1) : Current()->uiScale;
    return PcUiSpace_Make(width, height, PcUiSpace_ScaleOf(scale), Current()->integerScale != 0);
}
PcViewport PcSettings_Viewport(Uint32 width, Uint32 height) {
    return PcSettings_Space(width, height).frame;
}

// The connected pads and the one in use, with everything the game asks about them. Listing the pads allocates, so it
// is done when something changes (a pad comes, goes or is remapped, or the settings change) and never while polling.
// The listed pads of the chosen model, or all of them when none is chosen
static unsigned Matching(const PcSettings *settings, const Pad *found[PADS]) {
    unsigned count = 0;
    for (int i = 0; i < controller.count; i++)
        if (!settings->controllerGuid[0] || !SDL_strcmp(controller.pads[i].guid, settings->controllerGuid))
            found[count++] = &controller.pads[i];
    return count;
}
// The pad at the chosen place among those of its model, unless the chosen path is another's
static const Pad *PreferredController(const PcSettings *settings) {
    const Pad *found[PADS];
    const unsigned count = Matching(settings, found);
    const unsigned place = settings->controllerSlot ? settings->controllerSlot - 1u : 0;
    const Pad *there = place < count ? found[place] : NULL;
    const Uint64 path = settings->controllerPathHash;
    if (!path || (there && settings->controllerSlot && there->path == path))
        return there;
    for (unsigned i = count; i--;)
        if (found[i]->path == path)
            return found[i];
    return there;
}
static const char *Mark(SDL_GamepadButtonLabel label) {
    static const char *const marks[] = { [SDL_GAMEPAD_BUTTON_LABEL_A] = "A",
                                         [SDL_GAMEPAD_BUTTON_LABEL_B] = "B",
                                         [SDL_GAMEPAD_BUTTON_LABEL_X] = "X",
                                         [SDL_GAMEPAD_BUTTON_LABEL_Y] = "Y",
                                         [SDL_GAMEPAD_BUTTON_LABEL_CROSS] = "Cross",
                                         [SDL_GAMEPAD_BUTTON_LABEL_CIRCLE] = "Circle",
                                         [SDL_GAMEPAD_BUTTON_LABEL_SQUARE] = "Square",
                                         [SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE] = "Triangle" };
    return (unsigned)label < SDL_arraysize(marks) ? marks[label] : NULL;
}
void PcSettings_Buttons(const PcSettings *settings, Uint16 bound[PC_SETTINGS_KEYS]) {
    for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++)
        bound[i] = settings->controllerCustom ? settings->controllerButtons[i] : slots[i].pad;
    if (!settings->controllerCustom && controller.nintendo) {
        bound[4] = SDL_GAMEPAD_BUTTON_EAST;
        bound[5] = SDL_GAMEPAD_BUTTON_SOUTH;
    }
}
int PcSettings_ButtonSlot(const PcSettings *settings, Uint16 button) {
    Uint16 bound[PC_SETTINGS_KEYS];
    PcSettings_Buttons(settings, bound);
    for (int i = 0; i < PC_SETTINGS_KEYS; i++)
        if (bound[i] == button)
            return i;
    return -1;
}
void PcSettings_BindButton(PcSettings *settings, unsigned slot, Uint16 button) {
    // The first chosen button fixes the whole layout as it stands, so that nothing else moves
    Uint16 bound[PC_SETTINGS_KEYS];
    PcSettings_Buttons(settings, bound);
    int other = PcSettings_ButtonSlot(settings, button);
    if (other >= 0)
        bound[other] = bound[slot];
    bound[slot] = button;
    SDL_memcpy(settings->controllerButtons, bound, sizeof(bound));
    settings->controllerCustom = 1;
}
static void ListControllers(void) {
    static const char *const places[] = { "South", "East", "West", "North" };
    static const char *const letters[] = { "A", "B", "X", "Y" };
    int count = 0;
    SDL_JoystickID *ids = SDL_GetGamepads(&count);
    controller.count = SDL_min(count, PADS);
    for (int i = 0; i < controller.count; i++) {
        Pad *pad = &controller.pads[i];
        const char *name = SDL_GetGamepadNameForID(ids[i]), *path = SDL_GetGamepadPathForID(ids[i]);
        pad->id = ids[i];
        SDL_GUIDToString(SDL_GetGamepadGUIDForID(ids[i]), pad->guid, sizeof(pad->guid));
        SDL_strlcpy(pad->name, name ? name : "Unknown controller", sizeof(pad->name));
        pad->path = 0;
        if (path && *path) {
            pad->path = UINT64_C(14695981039346656037);
            for (; *path; path++)
                pad->path = (pad->path ^ (unsigned char)*path) * UINT64_C(1099511628211);
        }
    }
    SDL_free(ids);
    controller.listed = true;
    const Pad *preferred = PreferredController(Current());
    if (controller.pad && (!preferred || !SDL_GamepadConnected(controller.pad) ||
                           SDL_GetGamepadID(controller.pad) != preferred->id)) {
        SDL_CloseGamepad(controller.pad);
        controller.pad = NULL;
    }
    if (!controller.pad && preferred)
        controller.pad = SDL_OpenGamepad(preferred->id);
    for (unsigned i = 0; i < 4; i++) {
        controller.marks[i] =
            controller.pad ? Mark(SDL_GetGamepadButtonLabel(controller.pad, (SDL_GamepadButton)i)) : NULL;
        SDL_snprintf(controller.names[i], sizeof(controller.names[i]), "%s / %s",
                     controller.marks[i] ? controller.marks[i] : letters[i], places[i]);
    }
    SDL_GamepadButtonLabel south =
        controller.pad ? SDL_GetGamepadButtonLabel(controller.pad, SDL_GAMEPAD_BUTTON_SOUTH) : 0;
    controller.nintendo = south == SDL_GAMEPAD_BUTTON_LABEL_B;
    controller.sony = south == SDL_GAMEPAD_BUTTON_LABEL_CROSS;
    PcSettings_Buttons(Current(), controller.game);
    PcSettings_Buttons(&(PcSettings){ 0 }, controller.menu);
}
void PcSettings_InputEvent(const SDL_Event *event) {
    if (event->type == SDL_EVENT_GAMEPAD_ADDED || event->type == SDL_EVENT_GAMEPAD_REMOVED ||
        event->type == SDL_EVENT_GAMEPAD_REMAPPED)
        controller.listed = false;
    if (event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
        (event->type == SDL_EVENT_GAMEPAD_AXIS_MOTION && abs(event->gaxis.value) > 16000))
        usingController = true;
    else if (event->type == SDL_EVENT_KEY_DOWN || event->type == SDL_EVENT_MOUSE_BUTTON_DOWN)
        usingController = false;
}
void PcSettings_CloseInput(void) {
    SDL_CloseGamepad(controller.pad);
    controller.pad = NULL;
    controller.listed = false;
}
SDL_Gamepad *PcSettings_Controller(void) {
    // A pad that has gone is dropped here even if its event was never delivered
    if (!controller.listed || (controller.pad && !SDL_GamepadConnected(controller.pad)))
        ListControllers();
    return controller.pad;
}
// The choices go round: automatic, then each pad listed
void PcSettings_CycleController(PcSettings *settings, int direction) {
    PcSettings_Controller();
    const Pad *preferred = settings->controllerGuid[0] ? PreferredController(settings) : NULL;
    const int choices = controller.count + 1;
    const int chosen = ((preferred ? (int)(preferred - controller.pads) + 1 : 0) + choices + direction) % choices;
    SDL_zero(settings->controllerGuid);
    settings->controllerSlot = 0;
    settings->controllerPathHash = 0;
    if (!chosen)
        return;
    const Pad *pad = &controller.pads[chosen - 1], *found[PADS];
    SDL_memcpy(settings->controllerGuid, pad->guid, sizeof(settings->controllerGuid));
    const unsigned count = Matching(settings, found);
    // The path tells two pads of one model apart, unless they share it
    settings->controllerPathHash = pad->path;
    for (unsigned i = 0; i < count; i++)
        if (found[i] == pad)
            settings->controllerSlot = (Uint8)(i + 1);
        else if (found[i]->path == pad->path)
            settings->controllerPathHash = 0;
}
const char *PcSettings_ControllerName(const PcSettings *settings) {
    if (!settings->controllerGuid[0])
        return "Automatic";
    PcSettings_Controller();
    const Pad *preferred = PreferredController(settings), *found[PADS];
    if (!preferred)
        return "Disconnected";
    const unsigned count = Matching(settings, found);
    if (count < 2)
        return preferred->name;
    unsigned place = 0;
    while (found[place] != preferred)
        place++;
    static char named[80];
    SDL_snprintf(named, sizeof(named), "%s #%u", preferred->name, place + 1);
    return named;
}
bool PcSettings_UsingController(void) {
    // Test aid: POKEBW2_TEST_PAD_HINTS=1 shows the controller's marks without a button having been pressed,
    // on a pad of SDL's own making when none is attached.
    static int shown = -1;
    if (shown < 0) {
        shown = SDL_getenv("POKEBW2_TEST_PAD_HINTS") != NULL;
        if (shown && !controller.pad) {
            SDL_VirtualJoystickDesc pad;
            SDL_INIT_INTERFACE(&pad);
            pad.type = SDL_JOYSTICK_TYPE_GAMEPAD;
            pad.naxes = SDL_GAMEPAD_AXIS_COUNT;
            pad.nbuttons = SDL_GAMEPAD_BUTTON_COUNT;
            SDL_AttachVirtualJoystick(&pad);
        }
    }
    return (usingController || shown) && Current()->controller && controller.pad;
}
const char *PcSettings_ControllerMark(Uint16 padButton) {
    const unsigned index = SlotOf(padButton);
    if (index == PC_SETTINGS_KEYS || !controller.pad)
        return NULL;
    switch (controller.menu[index]) {
    case SDL_GAMEPAD_BUTTON_SOUTH:
    case SDL_GAMEPAD_BUTTON_EAST:
    case SDL_GAMEPAD_BUTTON_WEST:
    case SDL_GAMEPAD_BUTTON_NORTH: {
        // A pad with the four shapes has no letters: these stand for the shapes, which the hint draws
        static const char *const shapes[] = { PC_PAD_CROSS, PC_PAD_CIRCLE, PC_PAD_SQUARE, PC_PAD_TRIANGLE };
        return controller.sony ? shapes[controller.menu[index]] : controller.marks[controller.menu[index]];
    }
    case SDL_GAMEPAD_BUTTON_START:
        return controller.nintendo ? "+" : "St";
    case SDL_GAMEPAD_BUTTON_BACK:
        return controller.nintendo ? "-" : "Sel";
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
        return controller.nintendo ? "L" : controller.sony ? "L1" : "LB";
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
        return controller.nintendo ? "R" : controller.sony ? "R1" : "RB";
    default:
        return NULL;
    }
}
static SDL_GamepadButton LeaveButton(void) {
    return PcSettings_ButtonSlot(Current(), SDL_GAMEPAD_BUTTON_RIGHT_STICK) < 0  ? SDL_GAMEPAD_BUTTON_RIGHT_STICK
           : PcSettings_ButtonSlot(Current(), SDL_GAMEPAD_BUTTON_LEFT_STICK) < 0 ? SDL_GAMEPAD_BUTTON_LEFT_STICK
                                                                                : SDL_GAMEPAD_BUTTON_INVALID;
}
const char *PcSettings_LeaveMark(void) {
    SDL_GamepadButton button = LeaveButton();
    return button == SDL_GAMEPAD_BUTTON_RIGHT_STICK ? "R3" : button == SDL_GAMEPAD_BUTTON_LEFT_STICK ? "L3" : NULL;
}
bool PcSettings_LeavePressed(const SDL_Event *event) {
    return event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && Current()->controller &&
           (SDL_GamepadButton)event->gbutton.button == LeaveButton();
}
const char *PcSettings_ButtonName(unsigned button) {
    static const char *const names[SDL_GAMEPAD_BUTTON_COUNT] = {
        [SDL_GAMEPAD_BUTTON_BACK] = "Back / View",       [SDL_GAMEPAD_BUTTON_START] = "Start / Menu",
        [SDL_GAMEPAD_BUTTON_LEFT_SHOULDER] = "LB / L1",  [SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER] = "RB / R1",
        [SDL_GAMEPAD_BUTTON_DPAD_UP] = "D-pad Up",       [SDL_GAMEPAD_BUTTON_DPAD_DOWN] = "D-pad Down",
        [SDL_GAMEPAD_BUTTON_DPAD_LEFT] = "D-pad Left",   [SDL_GAMEPAD_BUTTON_DPAD_RIGHT] = "D-pad Right",
    };
    // The pad in use says what its own face buttons are called
    if (button < SDL_arraysize(controller.names))
        return controller.names[button];
    const char *name = button < SDL_arraysize(names) && names[button] ? names[button]
                                                                      : SDL_GetGamepadStringForButton(button);
    return name ? name : "Unknown";
}
// What the pad in use holds, through the game's bindings or the menus'. The menus always have the left stick.
static Uint16 ControllerPad(bool menu) {
    static const struct {
        SDL_GamepadAxis axis;
        int sign;
        Uint16 button;
    } stick[] = { { SDL_GAMEPAD_AXIS_LEFTX, -1, PAD_KEY_LEFT },
                  { SDL_GAMEPAD_AXIS_LEFTX, 1, PAD_KEY_RIGHT },
                  { SDL_GAMEPAD_AXIS_LEFTY, -1, PAD_KEY_UP },
                  { SDL_GAMEPAD_AXIS_LEFTY, 1, PAD_KEY_DOWN } };
    const PcSettings *current = Current();
    SDL_Gamepad *pad = current->controller ? PcSettings_Controller() : NULL;
    if (!pad)
        return 0;
    const Uint16 *bound = menu ? controller.menu : controller.game;
    Uint16 held = 0;
    for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++)
        if (SDL_GetGamepadButton(pad, (SDL_GamepadButton)bound[i]))
            held |= slots[i].button;
    const int deadzone = (current->deadzone + 1) * 32767 / 10;
    for (unsigned i = 0; i < SDL_arraysize(stick) && (menu || current->leftStick); i++)
        if (SDL_GetGamepadAxis(pad, stick[i].axis) * stick[i].sign > deadzone)
            held |= stick[i].button;
    return held;
}
Uint16 PcSettings_Gamepad(void) {
    return ControllerPad(false);
}
Uint16 PcSettings_MenuGamepad(void) {
    return ControllerPad(true);
}
