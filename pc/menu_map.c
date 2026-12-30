#include "app/townmap.h"
#include "constants/sound.h"
#include "dex_media.h"
#include "gfl/key.h"
#include "gfl/sound.h"
#include "gx_backend.h"
#include "menu_apps.h"
#include "ui_frame.h"
#include "ui_widgets.h"
#include <math.h>

// The picture is 256 by 168 of the game's pixels. The list at its side shows LIST_ROWS of the places.
enum { PLACES = 85, MAP_WIDTH = 256, MAP_HEIGHT = 168, LIST_ROWS = 6 };
static const float mapScale = 2.3f;

// A place that can be chosen, and where it is on the map in the game's pixels
typedef struct {
    u32 place;
    SDL_FPoint at;
} Choice;

static struct {
    PcUiInput input;
    PcUiRepeat repeat;
    Choice choices[PLACES];
    u32 count, cursor, listStart;
} map;

static bool State(TownMapNativeState *state) {
    if (!TownMap_GetNativeState(state))
        return false;
    PcUiInput_Sync(&map.input, state->font, state->mode | (state->ready << 8));
    return true;
}

// The places shown, or in Fly those of them one can fly to, and which of them the game has chosen
static void ListChoices(const TownMapNativeState *state) {
    map.count = 0;
    for (u32 i = 0; i < state->count; i++) {
        TownMapNativePlace place;
        if (!TownMap_GetNativePlace(i, &place) || !place.visible ||
            (state->mode != TOWNMAP_MODE_VIEW && !place.canFly))
            continue;
        if (i == state->selected)
            map.cursor = map.count;
        if (map.count < PLACES)
            map.choices[map.count++] = (Choice){ i, { place.x, place.y } };
    }
    if (map.cursor >= map.count)
        map.cursor = 0;
}

// Half the side of a place's hit area, in the frame's pixels: 12, or less where another place stands so near that the
// two would overlap; each then has its half of the way between them
static float Reach(const Choice *of) {
    float reach = 12;
    for (u32 i = 0; i < map.count; i++) {
        const SDL_FPoint at = map.choices[i].at;
        const float apart = SDL_max(fabsf(at.x - of->at.x), fabsf(at.y - of->at.y));
        if (&map.choices[i] != of && apart > 0)
            reach = SDL_min(reach, apart * mapScale / 2);
    }
    return SDL_max(reach, 4);
}

static void Frame(float x, float y) {
    PcUi_Solid(x - 8, y - 8, 16, 2, PC_UI_PURE_WHITE, 1);
    PcUi_Solid(x - 8, y + 6, 16, 2, PC_UI_PURE_WHITE, 1);
    PcUi_Solid(x - 8, y - 6, 2, 12, PC_UI_PURE_WHITE, 1);
    PcUi_Solid(x + 6, y - 6, 2, 12, PC_UI_PURE_WHITE, 1);
}

static void DrawRegion(const TownMapNativeState *state, float left, float width) {
    const float mapX = left + floorf((width - MAP_WIDTH * mapScale) / 2), mapY = 215;
    PcUi_LineLabel(state->font, "UNOVA REGION", left + 6, 174, left + width, PC_UI_INK, PC_UI_TEXT_CARD_TITLE);
    const u16 *pixels = PcDexMedia_Map();
    if (pixels) {
        SDL_memcpy(PcUiTextures + PC_UI_PICTURE_BASE, pixels, 256 * 256 * sizeof(u16));
        PcUi_Quad(mapX, mapY, MAP_WIDTH * mapScale, MAP_HEIGHT * mapScale, -0.4f, 1, 1, 1, PcUi_PictureTexture(), 0, 0,
                  MAP_WIDTH, MAP_HEIGHT);
    }
    // The choices are in the places' own order, so one walk goes through both
    u32 row = 0;
    for (u32 i = 0; i < state->count; i++) {
        while (row < map.count && map.choices[row].place < i)
            row++;
        TownMapNativePlace place;
        if (!TownMap_GetNativePlace(i, &place) || !place.visible)
            continue;
        const float x = mapX + place.x * mapScale, y = mapY + place.y * mapScale;
        if (y > mapY + MAP_HEIGHT * mapScale)
            continue;
        PcUi_Solid(x - 3, y - 3, 6, 6, place.canFly ? PC_UI_ACCENT : PC_UI_MUTED, 1);
        if (state->ready && row < map.count && map.choices[row].place == i) {
            const float reach = Reach(&map.choices[row]);
            PcUi_Control((PcUiShape){ .rect = { x - reach, y - reach, 2 * reach, 2 * reach } },
                         (PcUiAction){ PC_UI_ACTION_ROW, row });
        }
        if (i == state->selected)
            Frame(x, y);
    }
}

// The list of the choices, and under it what the game says of the chosen place
static void DrawPlaces(const TownMapNativeState *state, float left, float width) {
    Font *font = state->font;
    const float right = left + width;
    PcUi_LineLabel(font, state->mode == TOWNMAP_MODE_VIEW ? "LOCATIONS" : "AVAILABLE FLIGHTS", left, 180, right,
                   PcUi_Category()->accent, PC_UI_TEXT_BODY);
    map.listStart = PcUi_ListStart(map.listStart, map.cursor, LIST_ROWS, map.count);
    TownMapNativePlace place;
    for (u32 row = 0; row < LIST_ROWS && map.listStart + row < map.count; row++) {
        const u32 index = map.listStart + row;
        TownMap_GetNativePlace(map.choices[index].place, &place);
        PcUi_Button(font, place.name, (PcUiRect){ left, 224 + row * 44, width, 36 }, index == map.cursor,
                    (PcUiAction){ state->ready ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, index });
    }
    if (state->selected >= state->count)
        return;
    TownMap_GetNativePlace(state->selected, &place);
    PcUi_RoleParagraph(font, place.description, left, 503, right, 596, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
    PcUi_LineLabel(font, place.canFly ? PcUi_Hint("{A}: Fly here") : "Not available for Fly", left, 603, right,
                   place.canFly ? PcUi_Category()->accent : PC_UI_MUTED, PC_UI_TEXT_STAT_VALUE);
}

void PcMenuMap_Reset(void) {
    SDL_zero(map);
}

bool PcMenuMap_Draw(void) {
    TownMapNativeState state;
    if (!State(&state))
        return false;
    PcUi_BeginControls(map.input.owner, map.input.phase);
    ListChoices(&state);
    PcUiMenuFrame frame = PcUiFrame_Panel(state.font, "UNOVA", state.mode == TOWNMAP_MODE_VIEW ? "TOWN MAP" : "FLY",
                                          NULL, PC_UI_CATEGORY_VERSION,
                                          "Click a destination   Up/Down: Browse   {A}: Fly   {B}: Back");
    // Section 13: two columns, each a panel. What follows was laid out 58 lower; the drawing origin lifts it, and
    // the columns' edges are taken from the frame.
    PcUiFrame_SubPanel(frame.left);
    PcUiFrame_SubPanel(frame.right);
    PcUi_Origin(0, -58);
    DrawRegion(&state, frame.left.x + PC_UI_SPACE_LG, frame.left.width - 2 * PC_UI_SPACE_LG);
    DrawPlaces(&state, frame.right.x + PC_UI_SPACE_LG, frame.right.width - 2 * PC_UI_SPACE_LG);
    PcUi_Origin(0, 0);
    return true;
}

bool PcMenuMap_HandleEvent(PcVideo *video, const SDL_Event *event) {
    TownMapNativeState state;
    return State(&state) && PcUiInput_Event(&map.input, video, event);
}

// The row a click or a step asks for, or -1
static int Asked(const TownMapNativeState *state, Uint16 steps, PcUiAction action) {
    if (steps) {
        // The list marks a row the game may not have selected (in Fly, standing where one cannot fly to): the first
        // press takes that row
        if (map.choices[map.cursor].place != state->selected)
            return map.cursor;
        if (steps & (PAD_KEY_UP | PAD_KEY_LEFT))
            return (map.cursor + map.count - 1) % map.count;
        if (steps & (PAD_KEY_DOWN | PAD_KEY_RIGHT))
            return (map.cursor + 1) % map.count;
    }
    return action.kind == PC_UI_ACTION_ROW ? action.value : -1;
}

Uint16 PcMenuMap_FilterKeys(Uint16 keys) {
    TownMapNativeState state;
    if (!State(&state))
        return keys;
    Uint16 pressed;
    PcUiAction action;
    keys = PcUiInput_Read(&map.input, keys, &pressed, &action);
    ListChoices(&state);
    const Uint16 steps = PcUiRepeat_Read(&map.repeat, keys);
    if (map.count && state.ready) {
        const int row = Asked(&state, steps, action);
        if (row >= 0 && (u32)row < map.count && TownMap_SetNativePlace(map.choices[row].place) &&
            map.choices[row].place != state.selected)
            GFL_SndSEPlay(SEQ_SE_SELECT1);
    }
    return keys & ~(PAD_PLUS_KEY_MASK | PAD_BUTTON_SELECT);
}
