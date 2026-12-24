#include "settings.h"
#include "gfl/key.h"
#include "nitro/host_card.h"
#include "save/config.h"

#define DEFAULT_KEYS                                                                                                  \
    SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT, SDL_SCANCODE_Z, SDL_SCANCODE_X,        \
        SDL_SCANCODE_S, SDL_SCANCODE_A, SDL_SCANCODE_Q, SDL_SCANCODE_W, SDL_SCANCODE_RETURN, SDL_SCANCODE_BACKSPACE
#define DEFAULT_BUTTONS                                                                                               \
    SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN, SDL_GAMEPAD_BUTTON_DPAD_LEFT,                           \
        SDL_GAMEPAD_BUTTON_DPAD_RIGHT, SDL_GAMEPAD_BUTTON_SOUTH, SDL_GAMEPAD_BUTTON_EAST, SDL_GAMEPAD_BUTTON_NORTH,   \
        SDL_GAMEPAD_BUTTON_WEST, SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER,                 \
        SDL_GAMEPAD_BUTTON_START, SDL_GAMEPAD_BUTTON_BACK
// The settings start as the defaults: the save that holds them is only opened once the title screen is passed, and
// the keys and buttons have to work before that.
static PcSettings current = { .vsync = 1,
                              .frameLimit = 1,
                              .volume = 10,
                              .controller = 1,
                              .deadzone = 2,
                              .leftStick = 1,
                              .keys = { DEFAULT_KEYS },
                              .controllerButtons = { DEFAULT_BUTTONS } };
static const Uint16 buttons[PC_SETTINGS_KEYS] = { PAD_KEY_UP,   PAD_KEY_DOWN, PAD_KEY_LEFT,     PAD_KEY_RIGHT,
                                                  PAD_BUTTON_A, PAD_BUTTON_B, PAD_BUTTON_X,     PAD_BUTTON_Y,
                                                  PAD_BUTTON_L, PAD_BUTTON_R, PAD_BUTTON_START, PAD_BUTTON_SELECT };
static const Uint16 defaultKeys[PC_SETTINGS_KEYS] = { DEFAULT_KEYS };
static const Uint16 defaultButtons[PC_SETTINGS_KEYS] = { DEFAULT_BUTTONS };
// The connected pads and the one in use, with everything the game asks about them. Listing the pads allocates, so it
// is done when something changes (a pad comes, goes or is remapped, or the settings change) and never while polling.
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
void PcSettings_Defaults(PcSettings *settings) {
    *settings =
        (PcSettings){ .vsync = 1, .frameLimit = 1, .volume = 10, .controller = 1, .deadzone = 2, .leftStick = 1 };
    SDL_memcpy(settings->keys, defaultKeys, sizeof(defaultKeys));
    SDL_memcpy(settings->controllerButtons, defaultButtons, sizeof(defaultButtons));
}
const PcSettings *PcSettings_Get(void) {
    return &current;
}
static bool Valid(const PcSettings *s) {
    if (s->leftStick > 1 || s->controllerCustom > 1 || s->controllerGuid[32])
        return false;
    if (!s->controllerGuid[0] && (s->controllerSlot || s->controllerPathHash))
        return false;
    if (s->controllerGuid[0]) {
        if (SDL_strlen(s->controllerGuid) != 32)
            return false;
        for (unsigned i = 0; i < 32; i++)
            if (!SDL_isxdigit(s->controllerGuid[i]))
                return false;
    }
    for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++) {
        if (s->controllerButtons[i] >= SDL_GAMEPAD_BUTTON_COUNT)
            return false;
        for (unsigned j = 0; j < i; j++)
            if (s->controllerButtons[i] == s->controllerButtons[j])
                return false;
    }
    if (s->fullscreen > 1 || s->resolution > 3 || s->vsync > 1 || s->frameLimit > 4 || s->volume > 10)
        return false;
    if (s->antialiasing > 2 || s->integerScale > 1 || s->controller > 1 || s->deadzone > 5 || s->invertWheel > 1 ||
        s->spriteFilter > 1)
        return false;
    if (s->gameValid > 1 || s->textSpeed > 3 || s->battleScene > 1 || s->battleStyle > 1 || s->saveBeforeIR > 1 ||
        s->sound > 1)
        return false;
    for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++) {
        if (!s->keys[i] || s->keys[i] >= SDL_SCANCODE_COUNT || s->keys[i] == SDL_SCANCODE_ESCAPE)
            return false;
        for (unsigned j = 0; j < i; j++)
            if (s->keys[i] == s->keys[j])
                return false;
    }
    for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++) {
        if (s->alternate[i] >= SDL_SCANCODE_COUNT || s->alternate[i] == SDL_SCANCODE_ESCAPE)
            return false;
        if (!s->alternate[i])
            continue;
        for (unsigned j = 0; j < PC_SETTINGS_KEYS; j++)
            if (s->alternate[i] == s->keys[j] || (i != j && s->alternate[i] == s->alternate[j]))
                return false;
    }
    return true;
}
void PcSettings_Load(void) {
    Uint8 data[PC_SETTINGS_RECORD_SIZE];
    PcSettings_Defaults(&current);
    if (!PcCard_ReadSettings(data, sizeof(data)) || data[0] < 1 || data[0] > 4)
        return;
    PcSettings loaded = {
        .fullscreen = data[1], .resolution = data[2], .vsync = data[3], .frameLimit = data[4], .volume = data[5]
    };
    for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++)
        loaded.keys[i] = data[8 + 2 * i] | (Uint16)data[9 + 2 * i] << 8;
    loaded.gameValid = data[32];
    loaded.textSpeed = data[33];
    loaded.battleScene = data[34];
    loaded.battleStyle = data[35];
    loaded.saveBeforeIR = data[36];
    loaded.sound = data[37];
    loaded.controller = 1;
    loaded.deadzone = 2;
    loaded.leftStick = 1;
    SDL_memcpy(loaded.controllerButtons, defaultButtons, sizeof(defaultButtons));
    if (data[0] >= 2) {
        loaded.antialiasing = data[38];
        loaded.integerScale = data[39];
        loaded.controller = data[40];
        loaded.deadzone = data[41];
        loaded.invertWheel = data[42];
        loaded.spriteFilter = data[43];
        for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++)
            loaded.alternate[i] = data[48 + 2 * i] | (Uint16)data[49 + 2 * i] << 8;
    }
    if (data[0] >= 3) {
        loaded.leftStick = data[72];
        for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++)
            loaded.controllerButtons[i] = data[73 + i];
        SDL_memcpy(loaded.controllerGuid, data + 85, sizeof(loaded.controllerGuid));
    }
    // Buttons that were chosen stay as they are. A record from before the mark existed has it clear, and its buttons
    // were chosen if they are not the ones every record began with.
    loaded.controllerCustom = SDL_memcmp(loaded.controllerButtons, defaultButtons, sizeof(defaultButtons)) != 0;
    if (data[0] >= 4) {
        loaded.controllerSlot = data[118];
        for (unsigned i = 0; i < 8; i++)
            loaded.controllerPathHash |= (Uint64)data[119 + i] << (i * 8);
        loaded.controllerCustom |= data[127];
    }
    if (Valid(&loaded)) {
        current = loaded;
        controller.listed = false;
    }
}
bool PcSettings_Save(const PcSettings *settings) {
    if (!Valid(settings))
        return SDL_SetError("Invalid settings");
    Uint8 data[PC_SETTINGS_RECORD_SIZE] = {
        4, settings->fullscreen, settings->resolution, settings->vsync, settings->frameLimit, settings->volume
    };
    for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++) {
        data[8 + 2 * i] = settings->keys[i] & 255;
        data[9 + 2 * i] = settings->keys[i] >> 8;
    }
    data[32] = settings->gameValid;
    data[33] = settings->textSpeed;
    data[34] = settings->battleScene;
    data[35] = settings->battleStyle;
    data[36] = settings->saveBeforeIR;
    data[37] = settings->sound;
    data[38] = settings->antialiasing;
    data[39] = settings->integerScale;
    data[40] = settings->controller;
    data[41] = settings->deadzone;
    data[42] = settings->invertWheel;
    data[43] = settings->spriteFilter;
    for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++) {
        data[48 + 2 * i] = settings->alternate[i] & 255;
        data[49 + 2 * i] = settings->alternate[i] >> 8;
    }
    data[72] = settings->leftStick;
    for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++)
        data[73 + i] = settings->controllerButtons[i];
    SDL_memcpy(data + 85, settings->controllerGuid, sizeof(settings->controllerGuid));
    data[118] = settings->controllerSlot;
    for (unsigned i = 0; i < 8; i++)
        data[119 + i] = settings->controllerPathHash >> (i * 8);
    data[127] = settings->controllerCustom;
    if (!PcCard_WriteSettings(data, sizeof(data)))
        return false;
    current = *settings;
    controller.listed = false;
    return true;
}
bool PcSettings_ApplyVideo(PcVideo *video, const PcSettings *settings) {
    static const int sizes[][2] = { { 1280, 720 }, { 1600, 900 }, { 1920, 1080 }, { 2560, 1440 } };
    if (!Valid(settings))
        return SDL_SetError("Invalid display settings");
    SDL_GPUSampleCount samples = settings->antialiasing == 2   ? SDL_GPU_SAMPLECOUNT_4
                                 : settings->antialiasing == 1 ? SDL_GPU_SAMPLECOUNT_2
                                                               : SDL_GPU_SAMPLECOUNT_1;
    if (!SDL_GPUTextureSupportsSampleCount(video->device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, samples) ||
        !SDL_GPUTextureSupportsSampleCount(video->device, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, samples))
        return SDL_SetError("This GPU does not support the selected multisampling mode");
    SDL_GPUPresentMode mode = settings->vsync ? SDL_GPU_PRESENTMODE_VSYNC : SDL_GPU_PRESENTMODE_IMMEDIATE;
    if (!SDL_WindowSupportsGPUPresentMode(video->device, video->window, mode))
        return SDL_SetError("This display does not support the selected VSync mode");
    if (!SDL_SetGPUSwapchainParameters(video->device, video->window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode))
        return false;
    if (!SDL_SetWindowFullscreen(video->window, settings->fullscreen))
        return false;
    if (!settings->fullscreen &&
        !SDL_SetWindowSize(video->window, sizes[settings->resolution][0], sizes[settings->resolution][1]))
        return false;
    return true;
}
void PcSettings_LimitFrame(Uint64 start) {
    static const unsigned rates[] = { 0, 60, 120, 144, 240 };
    unsigned rate = rates[current.frameLimit];
    if (!rate)
        return;
    Uint64 target = start + SDL_NS_PER_SECOND / rate, now = SDL_GetTicksNS();
    if (target > now)
        SDL_DelayPrecise(target - now);
}
Uint16 PcSettings_Key(SDL_Scancode code) {
    for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++)
        if (current.keys[i] == code || (code && current.alternate[i] == code))
            return buttons[i];
    return 0;
}
Uint16 PcSettings_Keyboard(void) {
    const bool *keys = SDL_GetKeyboardState(NULL);
    Uint16 pad = keys[SDL_SCANCODE_ESCAPE] ? PAD_BUTTON_B : 0;
    for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++)
        if ((current.keys[i] && keys[current.keys[i]]) || (current.alternate[i] && keys[current.alternate[i]]))
            pad |= buttons[i];
    return pad;
}

BOOL PcSettings_InstantText(void) {
    return current.gameValid && current.textSpeed == 3;
}

void PcSettings_ApplyGame(Config *config) {
    if (!current.gameValid)
        return;
    // Instant is the host's own speed; the save keeps Fast.
    Config_SetTextSpeed(config, SDL_min(current.textSpeed, 2));
    Config_SetBattleScene(config, current.battleScene);
    Config_SetBattleStyle(config, current.battleStyle);
    Config_SetSaveBeforeIR(config, current.saveBeforeIR);
    Config_SetSoundFlags(config, current.sound);
}

PcViewport PcSettings_Viewport(Uint32 width, Uint32 height) {
    PcViewport viewport = PcViewport_Fit(width, height);
    if (current.integerScale) {
        unsigned scale = SDL_min(width / PC_CANVAS_WIDTH, height / PC_CANVAS_HEIGHT);
        if (scale) {
            viewport.width = PC_CANVAS_WIDTH * scale;
            viewport.height = PC_CANVAS_HEIGHT * scale;
            viewport.x = (width - viewport.width) / 2;
            viewport.y = (height - viewport.height) / 2;
        }
    }
    return viewport;
}
static bool GuidMatches(const Pad *pad, const PcSettings *settings) {
    return !settings->controllerGuid[0] || !SDL_strcmp(pad->guid, settings->controllerGuid);
}
static const Pad *PreferredController(const PcSettings *settings) {
    unsigned slot = 0;
    const Pad *matched = NULL, *fallback = NULL;
    for (const Pad *pad = controller.pads; pad < controller.pads + controller.count; pad++) {
        if (!GuidMatches(pad, settings))
            continue;
        slot++;
        if (!fallback && (!settings->controllerSlot || slot == settings->controllerSlot))
            fallback = pad;
        if (settings->controllerPathHash) {
            if (pad->path == settings->controllerPathHash) {
                matched = pad;
                if (slot == settings->controllerSlot)
                    return matched;
            }
        } else if (pad == fallback)
            return pad;
    }
    return matched ? matched : fallback;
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
    const Uint16 *source = settings->controllerCustom ? settings->controllerButtons : defaultButtons;
    SDL_memcpy(bound, source, sizeof(defaultButtons));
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
    const Pad *preferred = PreferredController(&current);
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
    PcSettings_Buttons(&current, controller.game);
    PcSettings_Buttons(&(PcSettings){ 0 }, controller.menu);
}
void PcSettings_InputEvent(const SDL_Event *event) {
    if (event->type == SDL_EVENT_GAMEPAD_ADDED || event->type == SDL_EVENT_GAMEPAD_REMOVED ||
        event->type == SDL_EVENT_GAMEPAD_REMAPPED)
        controller.listed = false;
    if (event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN ||
        (event->type == SDL_EVENT_GAMEPAD_AXIS_MOTION && SDL_abs(event->gaxis.value) > 16000))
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
void PcSettings_CycleController(PcSettings *settings, int direction) {
    PcSettings_Controller();
    const Pad *pads = controller.pads, *preferred = PreferredController(settings);
    int count = controller.count;
    int selected = settings->controllerGuid[0] && preferred ? (int)(preferred - pads) + 1 : 0;
    selected = (selected + count + 1 + direction) % (count + 1);
    SDL_zero(settings->controllerGuid);
    settings->controllerSlot = 0;
    settings->controllerPathHash = 0;
    if (!selected)
        return;
    SDL_memcpy(settings->controllerGuid, pads[selected - 1].guid, sizeof(settings->controllerGuid));
    for (int i = 0; i < selected; i++)
        if (GuidMatches(&pads[i], settings))
            settings->controllerSlot++;
    // The path tells two pads of one model apart, unless they share it
    settings->controllerPathHash = pads[selected - 1].path;
    for (int i = 0; i < count && settings->controllerPathHash; i++)
        if (i != selected - 1 && GuidMatches(&pads[i], settings) && pads[i].path == settings->controllerPathHash)
            settings->controllerPathHash = 0;
}
const char *PcSettings_ControllerName(const PcSettings *settings) {
    if (!settings->controllerGuid[0])
        return "Automatic";
    PcSettings_Controller();
    const Pad *preferred = PreferredController(settings);
    if (!preferred)
        return "Disconnected";
    unsigned matching = 0, slot = 0;
    for (const Pad *pad = controller.pads; pad < controller.pads + controller.count; pad++) {
        matching += GuidMatches(pad, settings);
        if (pad == preferred)
            slot = matching;
    }
    if (matching < 2)
        return preferred->name;
    static char named[80];
    SDL_snprintf(named, sizeof(named), "%s #%u", preferred->name, slot);
    return named;
}
bool PcSettings_UsingController(void) {
    // Test aid: POKEBW2_TEST_PAD_HINTS=1 shows the controller's marks without a button having been pressed.
    static int shown = -1;
    if (shown < 0)
        shown = SDL_getenv("POKEBW2_TEST_PAD_HINTS") != NULL;
    return (usingController || shown) && current.controller && controller.pad;
}
const char *PcSettings_ControllerMark(Uint16 padButton) {
    unsigned index = 0;
    while (index < PC_SETTINGS_KEYS && buttons[index] != padButton)
        index++;
    if (index == PC_SETTINGS_KEYS || !controller.pad)
        return NULL;
    switch (controller.menu[index]) {
    case SDL_GAMEPAD_BUTTON_SOUTH:
    case SDL_GAMEPAD_BUTTON_EAST:
    case SDL_GAMEPAD_BUTTON_WEST:
    case SDL_GAMEPAD_BUTTON_NORTH: {
        // One letter fits the round mark; the four shapes do not have one
        static const char *const shapes[] = { "X", "O", "Sq", "Tr" };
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
const char *PcSettings_ButtonName(unsigned button) {
    switch (button) {
    case SDL_GAMEPAD_BUTTON_SOUTH:
    case SDL_GAMEPAD_BUTTON_EAST:
    case SDL_GAMEPAD_BUTTON_WEST:
    case SDL_GAMEPAD_BUTTON_NORTH:
        // The pad in use says what its own buttons are called
        return controller.names[button];
    case SDL_GAMEPAD_BUTTON_BACK:
        return "Back / View";
    case SDL_GAMEPAD_BUTTON_START:
        return "Start / Menu";
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER:
        return "LB / L1";
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER:
        return "RB / R1";
    case SDL_GAMEPAD_BUTTON_DPAD_UP:
        return "D-pad Up";
    case SDL_GAMEPAD_BUTTON_DPAD_DOWN:
        return "D-pad Down";
    case SDL_GAMEPAD_BUTTON_DPAD_LEFT:
        return "D-pad Left";
    case SDL_GAMEPAD_BUTTON_DPAD_RIGHT:
        return "D-pad Right";
    default: {
        const char *name = SDL_GetGamepadStringForButton(button);
        return name ? name : "Unknown";
    }
    }
}
static Uint16 ControllerPad(bool menu) {
    SDL_Gamepad *pad = current.controller ? PcSettings_Controller() : NULL;
    if (!pad)
        return 0;
    const Uint16 *mapping = menu ? controller.menu : controller.game;
    Uint16 held = 0;
    for (unsigned i = 0; i < PC_SETTINGS_KEYS; i++)
        if (SDL_GetGamepadButton(pad, (SDL_GamepadButton)mapping[i]))
            held |= buttons[i];
    if (!menu && !current.leftStick)
        return held;
    int deadzone = (current.deadzone + 1) * 32767 / 10;
    int x = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX), y = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
    if (x < -deadzone)
        held |= PAD_KEY_LEFT;
    if (x > deadzone)
        held |= PAD_KEY_RIGHT;
    if (y < -deadzone)
        held |= PAD_KEY_UP;
    if (y > deadzone)
        held |= PAD_KEY_DOWN;
    return held;
}
Uint16 PcSettings_Gamepad(void) {
    return ControllerPad(false);
}
Uint16 PcSettings_MenuGamepad(void) {
    return ControllerPad(true);
}
