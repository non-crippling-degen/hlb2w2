#include "app/townmap.h"
#include "constants/sound.h"
#include "dex_media.h"
#include "gfl/key.h"
#include "gfl/sound.h"
#include "gx_backend.h"
#include "menu_apps.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_widgets.h"

static Font *font;
static PcUiInput input;
static PcUiRepeat repeat;
static u32 mapPlaces[85], mapCount, mapCursor, mapStart;
// Where each of them is on the map, in the game's pixels
static SDL_FPoint mapPoints[85];
static void RefreshMapPlaces(const TownMapNativeState *state) {
    mapCount = 0;
    for (u32 i = 0; i < state->count; i++) {
        TownMapNativePlace place;
        if (TownMap_GetNativePlace(i, &place) && place.visible && (state->mode == TOWNMAP_MODE_VIEW || place.canFly)) {
            if (i == state->selected)
                mapCursor = mapCount;
            if (mapCount < SDL_arraysize(mapPlaces)) {
                mapPoints[mapCount] = (SDL_FPoint){ place.x, place.y };
                mapPlaces[mapCount++] = i;
            }
        }
    }
    if (mapCursor >= mapCount)
        mapCursor = 0;
}

// Half the side of a place's hit area, in the frame's pixels: 12, or less where another place stands so near that the
// two would overlap; each then has its half of the way between them
static float MapReach(u32 row, float scale) {
    float reach = 12;
    for (u32 i = 0; i < mapCount; i++) {
        const float apart = SDL_max(SDL_fabsf(mapPoints[i].x - mapPoints[row].x), SDL_fabsf(mapPoints[i].y - mapPoints[row].y));
        if (i != row && apart > 0)
            reach = SDL_min(reach, apart * scale / 2);
    }
    return SDL_max(reach, 4);
}

static void DrawMap(TownMapNativeState *state) {
    font = state->font;
    RefreshMapPlaces(state);
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "UNOVA", state->mode == TOWNMAP_MODE_VIEW ? "TOWN MAP" : "FLY", NULL,
                                          PC_UI_CATEGORY_VERSION,
                                          "Click a destination   Up/Down: Browse   {A}: Fly   {B}: Back");
    // Section 13: two columns, each a panel. What follows was laid out 58 lower; the drawing origin lifts it, and
    // the columns' edges are taken from the frame.
    PcUiFrame_SubPanel(frame.left);
    PcUiFrame_SubPanel(frame.right);
    const float lx = frame.left.x + PC_UI_SPACE_LG, lw = frame.left.width - 2 * PC_UI_SPACE_LG, lr = lx + lw;
    const float rx = frame.right.x + PC_UI_SPACE_LG, rw = frame.right.width - 2 * PC_UI_SPACE_LG, rr = rx + rw;
    PcUi_Origin(0, -58);
    // The map, 256 by 168 of the game's pixels, as large as the column holds it
    const float mapScale = 2.3f, mapX = lx + SDL_floorf((lw - 256 * mapScale) / 2), mapY = 215;
    PcUi_LineLabel(font, "UNOVA REGION", lx + 6, 174, lr, PC_UI_INK, PC_UI_TEXT_CARD_TITLE);
    const u16 *pixels = PcDexMedia_Map();
    if (pixels) {
        SDL_memcpy(PcUiTextures + PC_UI_PICTURE_BASE, pixels, 256 * 256 * sizeof(u16));
        u32 texture = PcUi_PictureTexture();
        PcUi_Quad(mapX, mapY, 256 * mapScale, 168 * mapScale, -0.4f, 1, 1, 1, texture, 0, 0, 256, 168);
    }
    for (u32 i = 0; i < state->count; i++) {
        TownMapNativePlace place;
        if (!TownMap_GetNativePlace(i, &place) || !place.visible)
            continue;
        float x = mapX + place.x * mapScale, y = mapY + place.y * mapScale;
        if (y > mapY + 168 * mapScale)
            continue;
        u32 color = place.canFly ? PC_UI_ACCENT : PC_UI_MUTED;
        PcUi_Solid(x - 3, y - 3, 6, 6, color, 1);
        for (u32 row = 0; state->ready && row < mapCount; row++)
            if (mapPlaces[row] == i) {
                const float reach = MapReach(row, mapScale);
                PcUi_Control((PcUiShape){ .rect = { x - reach, y - reach, 2 * reach, 2 * reach } }, (PcUiAction){ PC_UI_ACTION_ROW, row });
            }
        if (i == state->selected) {
            // The marker glides from the place it was at
            x = PcUi_Glide(mapPoints, 0, x, PC_UI_MOTION_VALUE);
            y = PcUi_Glide(mapPoints, 1, y, PC_UI_MOTION_VALUE);
            PcUi_Solid(x - 8, y - 8, 16, 2, PC_UI_PURE_WHITE, 1);
            PcUi_Solid(x - 8, y + 6, 16, 2, PC_UI_PURE_WHITE, 1);
            PcUi_Solid(x - 8, y - 6, 2, 12, PC_UI_PURE_WHITE, 1);
            PcUi_Solid(x + 6, y - 6, 2, 12, PC_UI_PURE_WHITE, 1);
        }
    }
    PcUi_LineLabel(font, state->mode == TOWNMAP_MODE_VIEW ? "LOCATIONS" : "AVAILABLE FLIGHTS", rx, 180, rr,
                   PcUi_Category()->accent, PC_UI_TEXT_BODY);
    mapStart = PcUi_ListStart(mapStart, mapCursor, 6, mapCount);
    for (u32 row = 0; row < 6 && mapStart + row < mapCount; row++) {
        TownMapNativePlace place;
        u32 index = mapStart + row;
        TownMap_GetNativePlace(mapPlaces[index], &place);
        PcUi_Button(font, place.name, (PcUiRect){ rx, 224 + row * 44, rw, 36 }, index == mapCursor,
                    (PcUiAction){ state->ready ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, index });
    }
    if (state->selected < state->count) {
        TownMapNativePlace place;
        TownMap_GetNativePlace(state->selected, &place);
        // Another place's words fade in
        const float changed = PcUi_Changed(mapPlaces, 0, state->selected, PC_UI_MOTION_PANEL);
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUi_RoleParagraph(font, place.description, rx, 503, rr, 596, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
        PcUi_LineLabel(font, place.canFly ? PcUi_Hint("{A}: Fly here") : "Not available for Fly", rx, 603, rr,
                       place.canFly ? PcUi_Category()->accent : PC_UI_MUTED, PC_UI_TEXT_STAT_VALUE);
        PcUi_MotionEnd(motion, 0, 0, 1 - changed);
    }
    PcUi_Origin(0, 0);
}

static void Sync(const TownMapNativeState *state) {
    PcUiInput_Sync(&input, state->font, state->mode | (state->ready << 8));
}
void PcMenuMap_Reset(void) {
    input = (PcUiInput){ 0 };
    repeat = (PcUiRepeat){ 0 };
    mapCount = mapCursor = mapStart = 0;
}
bool PcMenuMap_Draw(void) {
    TownMapNativeState state;
    if (!TownMap_GetNativeState(&state))
        return false;
    Sync(&state);
    PcUi_BeginControls(input.owner, input.phase);
    DrawMap(&state);
    return true;
}
bool PcMenuMap_HandleEvent(PcVideo *video, const SDL_Event *event) {
    TownMapNativeState state;
    if (!TownMap_GetNativeState(&state))
        return false;
    Sync(&state);
    return PcUiInput_Event(&input, video, event);
}
Uint16 PcMenuMap_FilterKeys(Uint16 keys) {
    TownMapNativeState state;
    if (!TownMap_GetNativeState(&state))
        return keys;
    Sync(&state);
    Uint16 pressed;
    PcUiAction action;
    keys = PcUiInput_Read(&input, keys, &pressed, &action);
    RefreshMapPlaces(&state);
    const Uint16 steps = PcUiRepeat_Read(&repeat, keys);
    int row = action.kind == PC_UI_ACTION_ROW ? action.value : -1;
    if (mapCount && state.ready) {
        if (steps & (PAD_KEY_DOWN | PAD_KEY_RIGHT))
            row = (mapCursor + 1) % mapCount;
        if (steps & (PAD_KEY_UP | PAD_KEY_LEFT))
            row = (mapCursor + mapCount - 1) % mapCount;
        // The list marks a row the game may not have selected (in Fly, standing where one cannot fly to): the first
        // press takes that row
        if (steps && mapPlaces[mapCursor] != state.selected)
            row = mapCursor;
        if (row >= 0 && (u32)row < mapCount && TownMap_SetNativePlace(mapPlaces[row]) && mapPlaces[row] != state.selected)
            GFL_SndSEPlay(SEQ_SE_SELECT1);
    }
    return keys & ~(PAD_PLUS_KEY_MASK | PAD_BUTTON_SELECT);
}
