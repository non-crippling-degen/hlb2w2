#include "field_windows.h"

#include <SDL3/SDL.h>

#include "dialogue_window.h"
#include "field/field.h"
#include "field/field_msgbg.h"
#include "field/talkmsgwin.h"
#include "gfl/bmp.h"
#include "gfl/bg_sys.h"
#include "gfl/bmpwin.h"
#include "gx_backend.h"
#include "save/save_control.h"
#include "system/game_data.h"
#include "system/game_system.h"
#include "system/printsys.h"
#include "ui_draw.h"
#include "ui_motion.h"
#include "ui_space.h"
#include "ui_theme.h"

enum { ACROSS = 32, DOWN = 24, TILE = 8, WINDOWS = 8, MARGIN = 24, MONEY_WIDTH = 288, MONEY_HEIGHT = 76, TALK_WINDOWS = 32 };
// The colour both message palettes give a window's ground
enum { GROUND = 15, TALK_PALETTE = 11 };

// The frames of the field's message layers (src/ov036/field_msgbg.c), as they stand in a layer's
// map: palette, flips and tile of the corners, the top edge and the left edge
typedef struct {
    u8 layer;
    u16 corner, top, topRight, left, bottomLeft;
} FrameTiles;
static const FrameTiles frames[] = {
    { 1, 0xa001, 0xa002, 0xa003, 0xa004, 0xa007 },  // a window of the first layer
    { 2, 0xd001, 0xd002, 0xd003, 0xd004, 0xd007 },  // and of the second
    { 1, 0xd024, 0xd025, 0xd029, 0xd02a, 0xd030 },  // a list's
    { 2, 0xd024, 0xd025, 0xd029, 0xd02a, 0xd030 },
};

typedef struct {
    u8 layer;
    // In tiles, the frame included
    int x, y, width, height;
    // The colour it is filled with, by its last pixel
    u8 fill;
    // A crowd's call: its print is the talk window's bitmap, which the game keeps off its layer. NULL for the others.
    const u8 *call;
} Window;
static Window windows[WINDOWS];
static u32 windowCount;
static bool moneyShown;

static u8 TilePixel(const u8 *tile, int x, int y) {
    return (tile[y * 4 + x / 2] >> (x & 1 ? 4 : 0)) & 15;
}
static u8 Pixel(u8 layer, u16 entry, int x, int y) {
    if (entry & 0x400)
        x = TILE - 1 - x;
    if (entry & 0x800)
        y = TILE - 1 - y;
    return TilePixel((const u8 *)GFL_BGSysGetBGCharAddress(layer) + (entry & 0x3ff) * 32, x, y);
}

static bool WindowAt(const FrameTiles *frame, const u16 *screen, int left, int top, Window *window) {
    int right = left + 1, bottom = top + 1;
    while (right < ACROSS && screen[top * ACROSS + right] == frame->top)
        right++;
    while (bottom < DOWN && screen[bottom * ACROSS + left] == frame->left)
        bottom++;
    if (right == ACROSS || bottom == DOWN || right == left + 1 || bottom == top + 1 || screen[top * ACROSS + right] != frame->topRight ||
        screen[bottom * ACROSS + left] != frame->bottomLeft)
        return false;
    *window = (Window){ frame->layer, left, top, right + 1 - left, bottom + 1 - top,
                        Pixel(frame->layer, screen[(bottom - 1) * ACROSS + right - 1], TILE - 1, TILE - 1), NULL };
    return true;
}

static void Blank(const Window *window) {
    GFL_BGSysFillScrArea(window->layer, 0, (u8)window->x, (u8)window->y, (u8)window->width, (u8)window->height, 0);
}

// Off the layers as they are shown. The game's own copy of a layer keeps them, where they are found again.
static void Hide(const Window *money) {
    static u16 kept[ACROSS * DOWN];
    for (u8 layer = 1; layer <= 2; layer++) {
        u16 *screen = GFL_BGSysIsScrHeapExists(layer);
        if (!screen)
            continue;
        SDL_memcpy(kept, screen, sizeof(kept));
        for (u32 i = 0; i < windowCount; i++)
            if (windows[i].layer == layer)
                Blank(&windows[i]);
        if (money && money->layer == layer)
            Blank(money);
        GFL_BGSysLoadScr(layer);
        SDL_memcpy(screen, kept, sizeof(kept));
    }
}

void PcFieldWindows_Prepare(bool show) {
    windowCount = 0;
    moneyShown = false;
    if (!show)
        return;
    MoneyWin *money = Field_GetMoneyWin(GSYS_GetField(g_GameSystem));
    Window own = { 0 };
    if (money) {
        BmpWin *window = MsgBGPrinter_GetMsgWinBmpWin(money);
        own = (Window){ .layer = BmpWin_GetBGIndex(window), .x = BmpWin_GetPosX(window) - 1, .y = BmpWin_GetPosY(window) - 1,
                        .width = BmpWin_GetSizeX(window) + 2, .height = BmpWin_GetSizeY(window) + 2 };
        moneyShown = true;
    }
    for (u32 kind = 0; kind < SDL_arraysize(frames); kind++) {
        const u16 *screen = GFL_BGSysIsScrHeapExists(frames[kind].layer);
        for (int at = 0; screen && at < ACROSS * DOWN && windowCount < WINDOWS; at++) {
            const int x = at % ACROSS, y = at / ACROSS;
            if (screen[at] == frames[kind].corner && !(money && own.layer == frames[kind].layer && own.x == x && own.y == y) &&
                WindowAt(&frames[kind], screen, x, y, &windows[windowCount]))
                windowCount++;
        }
    }
    if (money || windowCount)
        Hide(money ? &own : NULL);
    for (u32 i = ACTOR_MSG_WIN_COUNT; i < TALK_WINDOWS && windowCount < WINDOWS; i++) {
        TalkMsgWinNativeState state;
        PrintStreamNativeState print;
        if (!TalkMsgWin_GetNativeState(i, &state) || state.shape || !state.stream)
            continue;
        PrintStream_GetNativeState(state.stream, &print);
        windows[windowCount++] = (Window){ BmpWin_GetBGIndex(print.window), BmpWin_GetPosX(print.window) - 1, BmpWin_GetPosY(print.window) - 1,
                                           BmpWin_GetSizeX(print.window) + 2, BmpWin_GetSizeY(print.window) + 2, GROUND,
                                           GFL_BitmapGetPixelData(state.bitmap) };
    }
}

bool PcFieldWindows_Any(void) {
    return moneyShown || windowCount;
}

bool PcFieldWindows_HoldsSprite(void) {
    for (u32 i = 0; i < windowCount; i++)
        if (windows[i].fill != GROUND)
            return true;
    return false;
}

// Its print goes into the screen's own picture at the console's place, everything but its ground
static void CopyPrint(const Window *window) {
    const u16 *screen = GFL_BGSysIsScrHeapExists(window->layer);
    const u16 *colours = (const u16 *)PcGx2D[0].background_palette;
    u16 *picture = (u16 *)(PcUiTextures + PC_UI_PICTURE_BASE);
    for (int y = (window->y + 1) * TILE; y < (window->y + window->height - 1) * TILE; y++)
        for (int x = (window->x + 1) * TILE; x < (window->x + window->width - 1) * TILE; x++) {
            const u16 entry = screen[y / TILE * ACROSS + x / TILE];
            const int place = (y / TILE - window->y - 1) * (window->width - 2) + x / TILE - window->x - 1;
            const u8 pixel = window->call ? TilePixel(window->call + place * 32, x % TILE, y % TILE) : Pixel(window->layer, entry, x % TILE, y % TILE);
            const u32 palette = window->call ? TALK_PALETTE : entry >> 12;
            picture[y * PC_UI_PICTURE_SIDE + x] = !pixel || pixel == window->fill ? 0 : (u16)(colours[palette * 16 + pixel] | 0x8000);
        }
}

static void DrawWindow(const Window *window) {
    const float scale = PC_DIALOGUE_SCALE * TILE, left = (PC_UI_WIDTH - ACROSS * scale) / 2;
    const PcUiRect rect = { left + window->x * scale, window->y * scale, window->width * scale, window->height * scale };
    PcDialogue_Panel(rect, !window->call);
    CopyPrint(window);
    PcUi_Quad(rect.x + scale, rect.y + scale, rect.width - 2 * scale, rect.height - 2 * scale, -0.6f, 1, 1, 1, PcUi_PictureTexture(),
              (float)(window->x + 1) * TILE, (float)(window->y + 1) * TILE, (float)(window->width - 2) * TILE,
              (float)(window->height - 2) * TILE);
}

float PcFieldWindows_MoneyWidth(void) {
    return moneyShown ? MONEY_WIDTH : 0;
}

static float DrawMoney(Font *font, float speechFoot) {
    char digits[16];
    u16 text[16];
    u32 length = 0;
    SDL_snprintf(digits, sizeof(digits), "%u", (unsigned)getCash(getTrainerCardDataBlkAddress(GSYS_GetGameData(g_GameSystem))));
    for (; digits[length]; length++)
        text[length] = (u16)digits[length];
    // The game's font has its money's sign in the dollar's place
    static const u16 sign[] = { '$' };
    PcDialogue_Begin();
    const float right = PcDialogue_Right(), y = speechFoot > PC_DIALOGUE_NO_FOOT ? speechFoot + PC_UI_SPACE_SM : PcDialogue_Edge(true);
    float capTop, capBottom;
    PcDialogueText_Capital(font, &capTop, &capBottom);
    const float line = y + (MONEY_HEIGHT - (capBottom - capTop) * PC_DIALOGUE_SCALE) / 2 - capTop * PC_DIALOGUE_SCALE;
    PcDialogue_Panel((PcUiRect){ right - MONEY_WIDTH, y, MONEY_WIDTH, MONEY_HEIGHT }, true);
    PcDialogueText_Draw(font, sign, 1, right - MONEY_WIDTH + MARGIN, line, PC_UI_ACCENT, PC_UI_SYSTEM_SHADOW, -0.6f);
    PcDialogueText_Draw(font, text, length, right - MARGIN - PcDialogueText_Width(font, text, length), line, PC_UI_SYSTEM_INK,
                        PC_UI_SYSTEM_SHADOW, -0.6f);
    PcDialogue_End();
    return y + MONEY_HEIGHT;
}

float PcFieldWindows_Draw(Font *font, float speechFoot) {
    // Section 17: each comes up as it opens, known by its place
    for (u32 i = 0; i < windowCount; i++) {
        const float shown = PcUi_Shown(windows, (unsigned)(windows[i].y * ACROSS + windows[i].x), 0, PC_UI_MOTION_PANEL);
        const PcUiMotion motion = PcUi_MotionBegin();
        DrawWindow(&windows[i]);
        PcUi_MotionEnd(motion, 0, (1 - shown) * PC_UI_MOTION_TRAVEL, shown);
    }
    if (!moneyShown || !font)
        return speechFoot;
    const float shown = PcUi_Shown(&moneyShown, 0, 0, PC_UI_MOTION_PANEL);
    const PcUiMotion motion = PcUi_MotionBegin();
    const float foot = DrawMoney(font, speechFoot);
    PcUi_MotionEnd(motion, (1 - shown) * PC_UI_MOTION_TRAVEL, 0, shown);
    return foot;
}
