#include "scene_speech.h"

#include <SDL3/SDL.h>
#include <string.h>

#include "app/pokedex_registration.h"
#include "boot.h"
#include "demo/egg_demo.h"
#include "demo/evolution_demo.h"
#include "field/battle_lose_message.h"
#include "field/game_clear_save.h"
#include "gfl/key.h"
#include "gfl/proc.h"
#include "gx_backend.h"
#include "nitro/host_gx.h"
#include "naming_ui.h"
#include "registration_ui.h"
#include "start_ui.h"

// Colours of the message windows' tiles: the letters, their shadow, the paper
enum { INK = 1, SHADE = 2, PAPER = 15 };
enum { TILE = 8, LINE = 16, WIDEST = 256, TALLEST = 120 };

// Where each scene has its window, in tiles of the upper screen
typedef struct {
    const GameProcFunctions *process;
    u8 layer, x, y, width, height;
    PcDialogueStyle style;
    // A message that is there all at once and waits for a key from the first
    bool page;
} SceneWindow;
static const SceneWindow windows[] = {
    { &EVOLUTION_DEMO_PROC_FUNCTIONS, 1, 1, 19, 30, 4, PC_DIALOGUE_SPEECH, false },
    { &EGG_DEMO_PROC_FUNCTIONS, 1, 1, 19, 30, 4, PC_DIALOGUE_SPEECH, false },
    { &POKEDEX_REGISTRATION_PROC_FUNCTIONS, 3, 1, 19, 30, 4, PC_DIALOGUE_SPEECH, false },
    { &BATTLE_LOSE_MESSAGE_PROC_FUNCTIONS, 0, 2, 7, 27, 15, PC_DIALOGUE_SYSTEM, true },
    { &GAME_CLEAR_SAVE_PROC_FUNCTIONS, 0, 2, 18, 27, 4, PC_DIALOGUE_SYSTEM, false },
};

static const SceneWindow *Scene(void) {
    const GameProcFunctions *process = GCTX_ProcMgrCurrentFunctions();
    // The name entry runs inside the hatching, on the same screen's memory; a registration that is over has no window
    if (PcNamingUi_IsActive() || PcRegistration_Leaving())
        return NULL;
    for (u32 i = 0; i < SDL_arraysize(windows); i++)
        if (windows[i].process == process)
            return &windows[i];
    return NULL;
}

// The colour numbers of some tiles of a 16-colour layer, as the screen has them now; false while the layer is off
static bool ReadTiles(unsigned engine, unsigned layer, u32 x, u32 y, u32 width, u32 height, u8 *out) {
    const u32 display = engine ? PcGxSubDisplay : PcGxMainDisplay;
    if (!(display & (1u << (8 + layer))))
        return false;
    const u32 control = PcGxRegisters[engine].halves[4 + layer];
    const u32 screens = ((control >> 8) & 31) * 0x800 + (engine ? 0 : ((display >> 27) & 7) * 0x10000);
    const u32 tiles = ((control >> 2) & 15) * 0x4000 + (engine ? 0 : ((display >> 24) & 7) * 0x10000);
    for (u32 row = 0; row < height * TILE; row++)
        for (u32 column = 0; column < width * TILE; column++) {
            u16 entry;
            memcpy(&entry, PcGxBackground[engine] + screens + ((y + row / TILE) * 32 + x + column / TILE) * 2, sizeof(entry));
            const u32 at = tiles + (entry & 0x3ffu) * 32 + row % TILE * 4 + column % TILE / 2;
            const u8 pair = at < sizeof(PcGxBackground[engine]) ? PcGxBackground[engine][at] : 0;
            out[row * width * TILE + column] = column & 1 ? pair >> 4 : pair & 15;
        }
    return true;
}

// The game's arrow at the window's foot, while a page waits to be read on (src/system/app_keycursor.c): 10 by 7, in one of
// three places a pixel apart. Its first row is nine pixels of shadow and one of ink, which no text has there. It is taken out.
static bool TakeArrow(u8 *pixels, u32 width, u32 height) {
    for (u32 frame = 0; frame < 3; frame++) {
        u8 *row = pixels + (height - 9 + frame + 1) * width + width - 11;
        u32 shades = 0;
        while (shades < 9 && row[shades] == SHADE)
            shades++;
        if (shades < 9 || row[9] != INK)
            continue;
        for (u32 y = height - 9 + frame; y < SDL_min(height, height - 2 + frame); y++)
            memset(pixels + y * width + width - 11, PAPER, 10);
        return true;
    }
    return false;
}

// The hourglass in the window's last two by two tiles, while the game is busy (src/system/time_icon.c). It is taken out.
static bool TakeHourglass(u8 *pixels, u32 width, u32 height) {
    bool found = false;
    for (u32 y = height - 16; y < height; y++)
        for (u32 x = width - 16; x < width; x++) {
            found |= pixels[y * width + x] != PAPER;
            pixels[y * width + x] = PAPER;
        }
    return found;
}

bool PcSceneSpeech_IsActive(void) {
    return Scene() != NULL;
}

bool PcSceneSpeech_Read(PcDialogueSpec *spec) {
    static u8 pixels[WIDEST * TALLEST];
    static PcDialoguePicture picture;
    const SceneWindow *scene = Scene();
    if (!scene || !ReadTiles(0, scene->layer, scene->x, scene->y, scene->width, scene->height, pixels))
        return false;
    const u32 width = scene->width * TILE, height = scene->height * TILE;
    // Its paper is there as soon as the window is; text never reaches the last pixel of its first row
    if (pixels[width - 1] != PAPER)
        return false;
    const bool busy = scene->process == &GAME_CLEAR_SAVE_PROC_FUNCTIONS && TakeHourglass(pixels, width, height);
    const bool waiting = scene->page || TakeArrow(pixels, width, height);
    u32 lines = scene->page ? 1 : height / LINE;
    for (u32 i = 0; i < width * height; i++) {
        if (pixels[i] == PAPER)
            pixels[i] = 0;
        else if (pixels[i])
            lines = SDL_max(lines, i / width / LINE + 1);
    }
    picture = (PcDialoguePicture){ .pixels = pixels, .stride = width, .width = width, .lines = SDL_min(lines, height / LINE) };
    *spec = (PcDialogueSpec){ .font = PcStartUi_HostFont(), .style = scene->style, .picture = &picture, .open = true, .waiting = waiting,
                              .busy = busy, .middle = scene->style == PC_DIALOGUE_SYSTEM, .click = { PC_UI_ACTION_KEY, PAD_BUTTON_A } };
    return true;
}

unsigned PcSceneSpeech_HiddenLayers(void) {
    // After a lost battle the screen is the message's alone, but the battle's other layers are still on, with what the
    // battle left in their memory: the game clears that by its address on the console
    if (GCTX_ProcMgrCurrentFunctions() == &BATTLE_LOSE_MESSAGE_PROC_FUNCTIONS)
        return 15;
    PcDialogueSpec spec;
    return PcSceneSpeech_Read(&spec) ? 1u << Scene()->layer : 0;
}

// Where each scene has its two answers, in tiles: a line of text in each of two buttons on the lower screen, which take a
// touch, or the two lines of a small list on the upper one, which has its cursor in front of them, in mark pixels
typedef struct {
    u8 engine, layer, x, y[2], width;
    u8 ink, mark;
} SceneAnswers;
// The middle of each button, down, in pixels: the same in both scenes with buttons
enum { ANSWER_FIRST = 56, ANSWER_SECOND = 104 };

static const SceneAnswers *Answers(void) {
    static const SceneAnswers learn = { 1, 1, 0, { 7, 13 }, 32, 15, 0 }, nickname = { 1, 2, 0, { 6, 12 }, 32, INK, 0 },
                              hatched = { 0, 1, 24, { 13, 15 }, 7, INK, 14 };
    const SceneWindow *scene = Scene();
    return !scene                                                   ? NULL
           : scene->process == &EVOLUTION_DEMO_PROC_FUNCTIONS       ? &learn
           : scene->process == &POKEDEX_REGISTRATION_PROC_FUNCTIONS ? &nickname
           : scene->process == &EGG_DEMO_PROC_FUNCTIONS             ? &hatched
                                                                    : NULL;
}

// The buttons' cursor is the four corners of a frame, the lower screen's only sprites
static int ButtonCursor(void) {
    int cursor = -1, top = 192;
    for (u32 i = 0; i < 128 && (PcGxSubDisplay & (1u << 12)); i++) {
        GXOamAttr sprite;
        memcpy(&sprite, PcGx2D[1].oam + i * sizeof(sprite), sizeof(sprite));
        if (sprite.rsMode != 2 && sprite.y < top) {
            top = sprite.y;
            cursor = top >= 64;
        }
    }
    return cursor;
}

bool PcSceneSpeech_Choices(PcDialogueChoices *choices) {
    static u8 pixels[2][WIDEST * LINE];
    static PcDialoguePicture pictures[2];
    const SceneAnswers *answers = Answers();
    if (!answers)
        return false;
    const u32 width = answers->width * TILE;
    int cursor = answers->mark ? -1 : ButtonCursor();
    for (u32 row = 0; row < 2; row++) {
        if (!ReadTiles(answers->engine, answers->layer, answers->x, answers->y[row], answers->width, LINE / TILE, pixels[row]))
            return false;
        u32 left = width, right = 0;
        for (u32 i = 0; i < width * LINE; i++) {
            u8 *pixel = &pixels[row][i];
            *pixel = *pixel == answers->ink ? INK : *pixel == SHADE ? SHADE : 0;
            if (*pixel && i % width < answers->mark) {
                cursor = (int)row;
            } else if (*pixel) {
                left = SDL_min(left, i % width);
                right = SDL_max(right, i % width + 1);
            }
        }
        if (left >= right)
            return false;
        pictures[row] = (PcDialoguePicture){ .pixels = pixels[row] + left, .stride = width, .width = right - left, .lines = 1 };
    }
    *choices = (PcDialogueChoices){ .font = PcStartUi_HostFont(), .count = 2, .cursor = cursor, .pictures = pictures };
    return true;
}

bool PcSceneSpeech_Touch(int row) {
    const SceneAnswers *answers = Answers();
    if (!answers || answers->mark)
        return false;
    PcBoot_Tap(128, row ? ANSWER_SECOND : ANSWER_FIRST);
    return true;
}
