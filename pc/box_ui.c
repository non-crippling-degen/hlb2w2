#include "box_ui.h"
#include "app/box2.h"
#include "app/box2_main.h"
#include "constants/arc.h"
#include "constants/text_banks.h"
#include "gfl/key.h"
#include "gfl/msg.h"
#include "boot.h"
#include "gfl/proc.h"
#include "gfl/str.h"
#include "save/box.h"
#include "system/app_taskmenu.h"
#include "text/system/btl_pokeparam_box_main_save_init.h"
#include "gx_backend.h"
#include "menu_skin.h"
#include "ui_assets.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_frame.h"
#include "ui_space.h"
#include "app/box2_obj.h"
#include "app/box_search.h"
#include "system/poke_icon.h"
#include "gfl/arc_util.h"
#include "ui_theme.h"
#include "ui_widgets.h"

// The PC Box keeps the game's own tray, party and menus, which the keys drive as they did the lower screen. The port
// frames them and draws what the upper screen showed, the Pokémon under the cursor, beside them.
// It stands in the left column of the standard's panel (pc/UI_DESIGN.md, section 13), under the bar that names the
// box: on the 384 by 216 canvas, which is the panel's (63.3, 150, 623.3, 466.7). Nothing of
// the game's screen is shown there: the rectangle is where a pointer is read as a touch, and where the port draws.
const PcViewport PcBoxUi_Scene = { 19, 45, 187, 140 };

static MsgData *itemNames, *abilityNames, *natureNames, *moveNames;
static StrBuf *boxName;
// The box's own arrows on the lower screen, which a click on the port's or a turn of the wheel taps
enum { ARROW_Y = 28, ARROW_LEFT_X = 16, ARROW_RIGHT_X = 151, OWNER_BOX = 1, OWNER_SEARCH };
static int owner;
// A tap asked for by an event, made when the game next reads its input: the arrow, and for how many ticks more
static unsigned tapX, tapY = ARROW_Y, tapTicks;
// A click on one of the search's controls is a tap where the game has it: its place is the action's value
enum { TAP_ACTION = 0x10000 };
static PcUiAction TapAction(unsigned x, unsigned y) {
    return (PcUiAction){ PC_UI_ACTION_CUSTOM, (int)(TAP_ACTION | x | y << 8) };
}

Uint16 PcBoxUi_FilterKeys(Uint16 keys) {
    if (tapTicks && (PcBoxUi_IsActive() || PcBoxUi_SearchActive())) {
        tapTicks--;
        PcBoot_Tap(tapX, tapY);
    } else
        tapTicks = 0;
    return keys;
}

bool PcBoxUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    Box2NativeState state;
    BoxSearchNativeState search;
    if (BoxSearch_GetNativeState(&search)) {
        // The search is the port's own panel: a click is a tap on the game's control, and nothing else of the
        // pointer reaches the game's screen, which is not what is shown
        if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN && event->button.button == SDL_BUTTON_LEFT) {
            PcUiAction action = PcUi_PointerAction(video, event, &owner, OWNER_SEARCH);
            if (action.kind == PC_UI_ACTION_CUSTOM && (action.value & TAP_ACTION)) {
                tapX = action.value & 0xff;
                tapY = (action.value >> 8) & 0xff;
                tapTicks = 3;
            }
        }
        return event->type == SDL_EVENT_MOUSE_BUTTON_DOWN || event->type == SDL_EVENT_MOUSE_BUTTON_UP ||
               event->type == SDL_EVENT_MOUSE_MOTION;
    }
    if (!PcBoxUi_IsActive() || !Box2Main_GetNativeState(&state))
        return false;
    // Another box is one tap on the game's own arrow, so whatever it allows at the moment is what happens
    if (event->type == SDL_EVENT_MOUSE_WHEEL && event->wheel.y != 0) {
        tapX = event->wheel.y > 0 ? ARROW_LEFT_X : ARROW_RIGHT_X;
        tapY = ARROW_Y;
        tapTicks = 3;
        return true;
    }
    if (event->type != SDL_EVENT_MOUSE_BUTTON_DOWN || event->button.button != SDL_BUTTON_LEFT)
        return false;
    PcUiAction action = PcUi_PointerAction(video, event, &owner, OWNER_BOX);
    if (action.kind != PC_UI_ACTION_CUSTOM)
        return false; // the tray's own picture takes the click, as a touch
    tapX = action.value ? ARROW_RIGHT_X : ARROW_LEFT_X;
    tapY = ARROW_Y;
    tapTicks = 3;
    return true;
}

// The lower screen's pixels on the port's grid: the box keeps the console's layout, which is what lets every touch
// and drag land where the game expects it.
static float BoxX(float x) {
    return (PcBoxUi_Scene.x + x * PcBoxUi_Scene.width / 256) * PC_UI_WIDTH / PC_CANVAS_WIDTH;
}
static float BoxY(float y) {
    return (PcBoxUi_Scene.y + y * PcBoxUi_Scene.height / 192) * PC_UI_HEIGHT / PC_CANVAS_HEIGHT;
}
static void BoxFill(float left, float top, float right, float bottom, float depth, u32 color, float alpha) {
    PcUi_Fill(BoxX(left), BoxY(top), BoxX(right) - BoxX(left), BoxY(bottom) - BoxY(top), depth, color, alpha);
}

// One of the game's sprites, if it is shown and on the lower screen (the game parks some beside it)
static bool Actor(u32 id, Box2NativeActor *actor) {
    return Box2Main_GetNativeActor(id, actor) && actor->x > -24 && actor->x < 280 && actor->y > -24 && actor->y < 200;
}

static PcUiRect BoxRect(float left, float top, float right, float bottom) {
    return (PcUiRect){ BoxX(left), BoxY(top), BoxX(right) - BoxX(left), BoxY(bottom) - BoxY(top) };
}

// The tray: a panel with a cell for each of the thirty places, where the game puts its Pokémon and takes its touch:
// 24 of its pixels square from (12, 40)
static void TrayFrame(void) {
    // The box's wallpaper is the game's own picture, drawn behind (pc/boot.c); the panel covers it everywhere but in
    // the tray, and the cells lie over it
    const float depth = -0.39f;
    BoxFill(-8, -8, 264, 36, depth, PC_UI_PANEL, 1);
    BoxFill(-8, 164, 264, 200, depth, PC_UI_PANEL, 1);
    BoxFill(-8, 34, 6, 166, depth, PC_UI_PANEL, 1);
    BoxFill(162, 34, 264, 166, depth, PC_UI_PANEL, 1);
    PcUiRect tray = BoxRect(6, 36, 162, 164);
    PcUi_Fill(tray.x, tray.y, tray.width, 2, -0.40f, PcUi_Category()->accent, 1);
    PcUi_Fill(tray.x, tray.y + tray.height - 2, tray.width, 2, -0.40f, PcUi_Category()->accent, 1);
    PcUi_Fill(tray.x, tray.y, 2, tray.height, -0.40f, PcUi_Category()->accent, 1);
    PcUi_Fill(tray.x + tray.width - 2, tray.y, 2, tray.height, -0.40f, PcUi_Category()->accent, 1);
    for (unsigned i = 0; i < 30; i++) {
        float x = 12 + (i % 6) * 24.0f, y = 40 + (i / 6) * 24.0f;
        PcUiRect cell = BoxRect(x + 1, y + 1, x + 23, y + 23);
        PcUi_CutPanel(cell.x, cell.y, cell.width, cell.height, 5, PC_UI_PANEL, 0.45f, PC_UI_PANEL_LINE, 1, -0.40f);
    }
}

// The Pokémon. Each is one of the game's own icons, drawn where the game has it at the moment (in its cell, under
// the pointer while it is dragged, on its way while two change places, sliding while the box changes) from the
// picture the game gave that icon, at twice its size.
static u16 iconColors[4 * 16];
static bool iconColorsLoaded;
static void Icons(void) {
    if (!iconColorsLoaded) {
        NNSG2dPaletteData *palette;
        void *file = GFL_G2DIOReadNCLR(ARCID_POKEICON, PokeIcon_GetPaletteFile(), &palette, HEAPID_SYSTEM);
        if (file) {
            SDL_memcpy(iconColors, palette->pRawData, SDL_min(sizeof(iconColors), (size_t)palette->szByte));
            GFL_HeapFree(file);
        }
        iconColorsLoaded = true;
    }
    u16 *picture = (u16 *)(PcUiTextures + PC_UI_PICTURE_BASE);
    u32 shown = 0;
    u16 *atlas = (u16 *)(PcUiTextures + PC_UI_ATLAS_BASE);
    // A box is changing while several of the tray's icons are between its columns (one alone is a Pokémon held)
    u32 between = 0;
    for (u32 id = BOX2_ACTOR_POKEICON; id < BOX2_ACTOR_POKEICON + 60; id++) {
        Box2NativeActor actor;
        if (Actor(id, &actor) && actor.chars && actor.y >= 36 && actor.y <= 164 && (actor.x - 24) % 24 != 0)
            between++;
    }
    const bool sliding = between >= 3;
    for (u32 id = BOX2_ACTOR_POKEICON; id < BOX2_ACTOR_POKEICON + 66; id++) {
        Box2NativeActor actor;
        if (!Actor(id, &actor) || !actor.chars)
            continue;
        // A box sliding away leaves by the tray's left edge: its Pokémon are not drawn past it, over the panel
        if (actor.x < 10)
            continue;
        // ...and one sliding in comes by its right edge: a Pokémon of the tray (the first sixty icons) is not drawn
        // past it either. The party's and a held one's are free to be anywhere.
        if (id < BOX2_ACTOR_POKEICON + 60 && actor.x > 158 && actor.y >= 36 && actor.y <= 164 && sliding)
            continue;
        const u16 *colors = iconColors + (actor.palette & 3) * 16;
        // The screen's own picture holds 64 of them; the game has 66 icons (two boxes' worth and the party), so the
        // last two go where the party's icons are kept on other screens
        bool spare = shown >= 64;
        u32 tx = spare ? 32 + (shown - 64) * 32 : (shown % 8) * 32, ty = spare ? 160 : (shown / 8) * 32;
        u16 *target = spare ? atlas : picture;
        u32 stride = spare ? PC_UI_ATLAS_WIDTH : 256;
        PcUi_DecodeIconTiles(actor.chars, colors, 32, target + ty * stride + tx, stride);
        // The game's icon stands 4 of its pixels above its place's middle
        PcUi_Quad(BoxX(actor.x) - 32, BoxY(actor.y + 4) - 36, 64, 64, -0.45f, 1, 1, 1, spare ? PcUi_FontTexture() : PcUi_PictureTexture(),
                  tx, ty, 32, 32);
        shown++;
    }
}

static void BoxPanel(float left, float top, float right, float bottom, u32 fill, u32 border, float depth);
static void BoxText(Font *font, MsgData *messages, u32 id, float left, float top, float right, float bottom);

// The game's fixed sprites, as the port's own controls where the game has them: the three ways of moving, the
// buttons of the bottom row, the cursor, the dots round a range and the box list's small boxes
static void Fixed(Font *font, const Box2NativeState *state) {
    // Test aid: POKEBW2_TEST_BOX_ACTORS=1 lists, every 200 frames, which of the game's sprites are shown and where
    static unsigned frames;
    if (SDL_getenv("POKEBW2_TEST_BOX_ACTORS") && ++frames % 200 == 0) {
        char line[1024] = "";
        for (u32 id = 0; id < BOX2_ACTOR_MAX; id++) {
            Box2NativeActor shown;
            if (id >= BOX2_ACTOR_POKEICON && id < BOX2_ACTOR_POKEICON + 66)
                continue;
            if (Box2Main_GetNativeActor(id, &shown))
                SDL_snprintf(line + SDL_strlen(line), sizeof(line) - SDL_strlen(line), " %u(%d,%d,%u)", id, shown.x, shown.y, shown.sequence);
        }
        SDL_Log("Box actors:%s | party %d,%d menu %d x%u buttons %u pick %u mode %u", line, state->partyX, state->partyY, state->menuX,
                state->menuCount, state->buttons, state->pickState, state->moveMode);
    }
    static const char *const ways[] = { "SINGLE", "QUICK", "RANGE" };
    Box2NativeActor actor;
    for (u32 i = 0; i < 3; i++)
        if (Actor(9 + i, &actor)) {
            PcUiRect tab = BoxRect(actor.x - 24, actor.y - 7, actor.x + 24, actor.y + 7);
            PcUi_Plate(PC_MENU_TAB, tab.x, tab.y, tab.width, tab.height, state->moveMode == i);
            PcUi_BoxLabel(font, ways[i], tab, 4, state->moveMode == i ? PC_UI_WHITE : PC_UI_MUTED, PC_UI_TEXT_CAPTION);
        }
    static const struct {
        u8 id;
        const char *label;
    } buttons[] = { { 30, "FIND" }, { 7, "CLOSE" }, { 6, "BACK" }, { 8, "LIST" } };
    for (u32 i = 0; i < SDL_arraysize(buttons); i++)
        if (Actor(buttons[i].id, &actor)) {
            PcUiRect button = BoxRect(actor.x + 1, actor.y + 2, actor.x + 23, actor.y + 22);
            PcUi_Plate(PC_MENU_BUTTON, button.x, button.y, button.width, button.height, 0);
            PcUi_BoxLabel(font, buttons[i].label, button, 2, PC_UI_WHITE, PC_UI_TEXT_KEY_HINT);
        }
    for (u32 i = 0; i < 6; i++)
        if (Actor(BOX2_ACTOR_TRAY_ICON + i, &actor) && actor.y >= 14 && actor.y <= 168) {
            char number[8];
            PcUiRect box = BoxRect(actor.x - 14, actor.y - 14, actor.x + 14, actor.y + 14);
            bool current = actor.tray == state->tray;
            PcUi_CutPanel(box.x, box.y, box.width, box.height, 6, current ? PcUi_Category()->deep : PC_UI_PANEL_RAISED, 1,
                          current ? PcUi_Category()->pale : PC_UI_PANEL_LINE, 2, -0.50f);
            SDL_snprintf(number, sizeof(number), "%u", actor.tray + 1);
            PcUi_BoxLabel(font, number, box, 2, PC_UI_WHITE, PC_UI_TEXT_BODY);
            // Its name, under it
            if (!boxName)
                boxName = GFL_StrBufCreate(24, HEAPID_SYSTEM);
            loadBoxNameToStrbuf(state->boxes, actor.tray, boxName);
            PcUi_BoxText(font, GFL_StrBufGetStringPtr(boxName), (PcUiRect){ box.x - 20, box.y + box.height - 2, box.width + 40, 18 }, 0,
                         current ? PC_UI_WHITE : PC_UI_MUTED, PC_UI_TEXT_KEY_HINT);
        }
    // The six markings, when the game has them up: a panel behind them, each lit while it is set
    static const char *const marks[] = { "●", "▲", "■", "♥", "★", "◆" };
    if (Actor(15, &actor) && actor.y < 192) {
        Box2NativeActor last;
        if (Actor(20, &last)) {
            PcUiRect panel = BoxRect(actor.x - 20, actor.y - 18, last.x + 20, last.y + 18);
            PcUi_CutPanel(panel.x, panel.y, panel.width, panel.height, 6, PC_UI_PANEL, 1, PcUi_Category()->accent, 2, -0.50f);
        }
        // The two answers the game keeps under them, 88 by 24 of its pixels each
        const float answersTop = actor.y + 64;
        if (answersTop + 48 <= 192) {
            BoxPanel(168, answersTop + 1, 256, answersTop + 23, PC_UI_PANEL_RAISED, PcUi_Category()->accent, -0.50f);
            BoxText(font, state->msgData, BtlPokeparamBoxMainSaveInit_Text_Confirm, 168, answersTop, 256, answersTop + 24);
            BoxPanel(168, answersTop + 25, 256, answersTop + 47, PC_UI_PANEL_RAISED, PC_UI_PANEL_LINE, -0.50f);
            BoxText(font, state->msgData, BtlPokeparamBoxMainSaveInit_Text_Cancel_3, 168, answersTop + 24, 256, answersTop + 48);
        }
        for (u32 i = 0; i < 6; i++)
            if (Actor(15 + i, &actor)) {
                PcUiRect mark = BoxRect(actor.x - 12, actor.y - 10, actor.x + 12, actor.y + 10);
                PcUi_Plate(PC_MENU_BUTTON, mark.x, mark.y, mark.width, mark.height, actor.sequence & 1);
                PcUi_BoxLabel(font, marks[i], mark, 2, actor.sequence & 1 ? PC_UI_WHITE : PC_UI_MUTED, PC_UI_TEXT_BODY);
            }
    }
    for (u32 i = 0; i < 16; i++)
        if (Actor(BOX2_ACTOR_RANGE_DOT + i, &actor))
            PcUi_Fill(BoxX(actor.x) - 3, BoxY(actor.y) - 3, 6, 6, -0.47f, PcUi_Category()->pale, 1);
    if (Actor(BOX2_ACTOR_ITEM_ICON, &actor) && actor.item)
        PcUi_ItemIcon(actor.item, 0, BoxX(actor.x) - 24, BoxY(actor.y) - 24, 48);
    // The cursor: a pointer over the place it is on, cut in steps
    if (Actor(BOX2_ACTOR_CURSOR, &actor) && actor.y >= 36) {
        float x = BoxX(actor.x), y = BoxY(actor.y);
        for (int step = 0; step < 6; step++) {
            PcUi_Fill(x - 3 - step * 3, y - 30 + (5 - step) * 4 - 2, 6 + step * 6, 6, -0.475f, PC_UI_BORDER, 1);
            PcUi_Fill(x - 1 - step * 3, y - 30 + (5 - step) * 4, 2 + step * 6, 4, -0.48f, PcUi_Category()->pale, 1);
        }
    }
}

// A panel of the port's over one of the game's on the lower screen, given in its pixels and kept inside it
static void BoxPanel(float left, float top, float right, float bottom, u32 fill, u32 border, float depth) {
    right = SDL_min(right, 256);
    bottom = SDL_min(bottom, 192);
    if (right - left < 8 || bottom - top < 8)
        return;
    PcUi_CutPanel(BoxX(left), BoxY(top), BoxX(right) - BoxX(left), BoxY(bottom) - BoxY(top), 6, fill, 1, border, 2,
                  depth);
}
static void BoxText(Font *font, MsgData *messages, u32 id, float left, float top, float right, float bottom) {
    u16 text[48];
    if (right > 256 || bottom > 192)
        return; // still sliding in
    GFL_MsgDataLoadRawStr(messages, id, text, SDL_arraysize(text));
    PcUi_BoxText(font, text, (PcUiRect){ BoxX(left), BoxY(top), BoxX(right) - BoxX(left), BoxY(bottom) - BoxY(top) }, 0,
                 PC_UI_WHITE, PC_UI_TEXT_BUTTON);
}

// What the game has up over the tray, drawn where it draws them so that its touches still land: the party's frame
// with a place for each of the six, the menu's buttons, the wide button of the bottom row, the message and the
// answers to a question. The game's own pictures of these lie underneath.
static void BoxWindows(Font *font, const Box2NativeState *state) {
    // Where the party's Pokémon sit in their frame, which is eleven tiles by fifteen
    static const u8 places[6][2] = { { 24, 20 }, { 64, 28 }, { 24, 52 }, { 64, 60 }, { 24, 84 }, { 64, 92 } };
    float x = state->partyX * 8.0f, y = state->partyY * 8.0f;
    // The game keeps the frame between columns 2 and 21: at column 0 it has not been put anywhere yet
    if (state->partyX >= 2 && y < 192 && x < 256) {
        BoxPanel(x, y, x + 88, y + 120, PC_UI_PANEL, PcUi_Category()->accent, -0.42f);
        for (unsigned i = 0; i < 6; i++) {
            float left = x + places[i][0] - 16, top = y + places[i][1] - 13;
            if (top + 26 <= 192 && left + 32 <= 256)
                BoxFill(left, top, left + 32, top + 26, -0.43f, PC_UI_PANEL_RAISED, 1);
        }
    }
    for (unsigned i = 0; i < state->menuCount && state->menuX < 32; i++) {
        float top = (2 + 3 * (6 - state->menuCount + i)) * 8.0f;
        x = state->menuX * 8.0f;
        // Still sliding in: a row is drawn once all of it is on the screen, not as an empty piece of one
        if (x + 88 > 256)
            break;
        BoxPanel(x, top + 1, x + 88, top + 23, PC_UI_PANEL_RAISED, state->menuArrow[i] ? PC_UI_PANEL_LINE : PcUi_Category()->accent,
                 -0.50f);
        BoxText(font, state->msgData, state->menuMsg[i], x, top, x + 88, top + 24);
    }
    if (state->buttons && !state->message) {
        u32 id = state->buttons & BOX2_NATIVE_BUTTON_BOX_LIST ? BtlPokeparamBoxMainSaveInit_Text_BoxList
               : state->mode == BOX2_MODE_BATTLE_BOX          ? BtlPokeparamBoxMainSaveInit_Text_BattleBox
                                                              : BtlPokeparamBoxMainSaveInit_Text_Party;
        BoxPanel(0, 169, 96, 191, PC_UI_PANEL_RAISED, PcUi_Category()->accent, -0.50f);
        BoxText(font, state->msgData, id, 0, 168, 96, 192);
    }
    if (state->message) {
        float left = (state->messageX - 1) * 8.0f, top = (state->messageY - 1) * 8.0f;
        float right = left + (state->messageWidth + 2) * 8.0f, bottom = top + (state->messageHeight + 2) * 8.0f;
        BoxPanel(left, top, right, bottom, PC_UI_PANEL, PC_UI_PANEL_LINE, -0.52f);
        PcUi_RoleParagraph(font, state->message, BoxX(left) + 18, BoxY(top) + 10, BoxX(SDL_min(right, 256)) - 18,
                           BoxY(SDL_min(bottom, 192)), PC_UI_WHITE, PC_UI_TEXT_BODY);
    }
    AppTaskMenuNativeState answers;
    if (state->yesNo && AppTaskMenu_GetNativeState(state->yesNo, &answers)) {
        // The answers stand in rows of three tiles above the bottom right corner at (32, 18)
        for (u32 i = 0; i < answers.count; i++) {
            float top = (18 - 3 * (answers.count - i)) * 8.0f;
            bool chosen = i == answers.cursor;
            BoxPanel(192, top + 1, 256, top + 23, chosen ? PcUi_Category()->deep : PC_UI_PANEL_RAISED,
                     chosen ? PcUi_Category()->pale : PC_UI_PANEL_LINE, -0.54f);
            PcUi_BoxText(font, answers.labels[i],
                         (PcUiRect){ BoxX(192), BoxY(top), BoxX(256) - BoxX(192), BoxY(top + 24) - BoxY(top) }, 0, PC_UI_WHITE,
                         PC_UI_TEXT_BUTTON);
        }
    }
}

// Which box, of how many, what it is called and how full it is, with arrows to the boxes beside it
static void BoxBar(Font *font, const Box2NativeState *state) {
    char text[48];
    if (!boxName)
        boxName = GFL_StrBufCreate(24, HEAPID_SYSTEM);
    loadBoxNameToStrbuf(state->boxes, state->tray, boxName);
    // The bar over the tray: the left column's width, 36 high
    const PcUiRect bar = { PC_UI_MENU_PANEL_LEFT + PC_UI_MENU_PADDING, PC_UI_MENU_PANEL_TOP + PC_UI_MENU_HEADER + 2 + PC_UI_SPACE_MD,
                           PC_UI_MENU_LEFT_WIDTH, 36 };
    const float y = bar.y;
    for (int side = 0; side < 2; side++) {
        PcUiRect rect = { side ? bar.x + bar.width - 44 : bar.x, y, 44, bar.height };
        PcUi_CutPanel(rect.x, rect.y, rect.width, rect.height, 6, PC_UI_PANEL_RAISED, 1, PcUi_Category()->accent, 2, -0.40f);
        PcUi_Control(PcUi_CutShape(rect, 6), (PcUiAction){ PC_UI_ACTION_CUSTOM, side });
        // A pointer cut in steps, to the left or to the right
        for (unsigned i = 0; i < 4; i++) {
            float x = side ? rect.x + 15 + i * 4 : rect.x + 27 - i * 4;
            PcUi_Fill(x, rect.y + 6 + i * 3, 4, 24 - i * 6, -0.43f, PC_UI_WHITE, 1);
        }
    }
    const float left = bar.x + 44 + PC_UI_SPACE_SM, right = bar.x + bar.width - 44 - PC_UI_SPACE_SM;
    // The game's cursor on the box's name (over its tray, where the port has this bar): the bar is lit
    Box2NativeActor cursor;
    bool named = Actor(BOX2_ACTOR_CURSOR, &cursor) && cursor.y < 36;
    PcUi_CutPanel(left, y, right - left, bar.height, 6, PC_UI_PANEL_RAISED, 1, named ? PcUi_Category()->pale : PC_UI_PANEL_LINE,
                  named ? 2 : 1, -0.40f);
    SDL_snprintf(text, sizeof(text), "%u / %u", state->tray + 1, state->trayMax);
    PcUi_LineLabel(font, text, left + 16, y + 9, left + 100, PcUi_Category()->accent, PC_UI_TEXT_LABEL);
    PcUi_LineText(font, GFL_StrBufGetStringPtr(boxName), left + 104, y + 6, right - 90, PC_UI_WHITE, PC_UI_TEXT_BODY);
    SDL_snprintf(text, sizeof(text), "%u/30", (unsigned)howManyPokesInGeneralAreInBox(state->boxes, state->tray));
    PcUi_RightLabel(font, text, right - 90, y + 9, right - 12, y + bar.height, PC_UI_MUTED, PC_UI_TEXT_LABEL);
}

bool PcBoxUi_IsActive(void) {
    return GCTX_ProcMgrCurrentFunctions() == &BOX2_PROC_FUNCTIONS;
}

static const char *const modes[] = { "DEPOSIT", "WITHDRAW", "MOVE POKÉMON", "MOVE ITEMS", "BATTLE BOX", "DREAM WORLD" };

static void Name(Font *font, MsgData *names, u32 index, const char *label, float y) {
    u16 text[64];
    PcUi_LineLabel(font, label, 814, y + 4, 930, PC_UI_MUTED, PC_UI_TEXT_LABEL);
    if (index) {
        GFL_MsgDataLoadRawStr(names, index, text, SDL_arraysize(text));
        PcUi_LineText(font, text, 936, y, 1232, PC_UI_WHITE, PC_UI_TEXT_BODY);
    } else {
        PcUi_LineLabel(font, "None", 936, y, 1232, PC_UI_MUTED, PC_UI_TEXT_BODY);
    }
}

bool PcBoxUi_SearchActive(void) {
    BoxSearchNativeState search;
    return BoxSearch_GetNativeState(&search);
}

// The search (FIND): the game's own, which the keys drive as they did, drawn as the port's panel from what the game
// says each of its windows holds. At the left the six things a Pokémon can be asked for, each with what is asked
// now, and RESET, ON and OFF under them; at the right the list of the one being chosen, or what the game says about
// the row the cursor is on.
bool PcBoxUi_DrawSearch(void) {
    static const char *const marks[] = { "●", "▲", "■", "♥", "★", "◆" };
    BoxSearchNativeState search;
    if (!BoxSearch_GetNativeState(&search) || !search.font || !PcUi_Begin())
        return false;
    Font *font = search.font;
    PcGx.battle_ui = false;
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "PC BOX", "FIND POKÉMON", search.search.active ? "FILTER ON" : "FILTER OFF",
                                          PC_UI_CATEGORY_BOX, NULL);
    PcUi_BeginControls(&owner, OWNER_SEARCH);
    const bool list = search.listMode != 0;
    const float rowHeight = 48, stride = 56;
    for (u32 i = 0; i < 6; i++) {
        PcUiRect row = { frame.left.x, frame.left.y + i * stride, frame.left.width, rowHeight };
        bool selected = search.menuPos == i;
        PcUi_SkinControl(PC_MENU_ROW, row, selected, list ? (PcUiAction){ PC_UI_ACTION_NONE, 0 } : TapAction(188, 12 + 24 * i));
        u32 ink = selected ? PC_UI_INK : PC_UI_WHITE;
        PcUi_BoxText(font, search.text[1 + i][0], (PcUiRect){ row.x + PC_UI_SPACE_LG, row.y, 200, row.height }, 0,
                     selected ? PC_UI_INK : PC_UI_MUTED, PC_UI_TEXT_LABEL);
        if (i < 5) {
            PcUi_BoxText(font, search.text[7 + i][0], (PcUiRect){ row.x + 240, row.y, row.width - 256, row.height }, 0, ink,
                         PC_UI_TEXT_BODY);
            continue;
        }
        for (u32 mark = 0; mark < 6; mark++) {
            bool on = (search.search.marks >> mark) & 1;
            PcUi_BoxLabel(font, marks[mark], (PcUiRect){ row.x + 240 + mark * 44.0f, row.y, 40, row.height }, 0,
                          on ? (selected ? PC_UI_INK : PcUi_Category()->pale) : PC_UI_DISABLED, PC_UI_TEXT_BODY);
        }
    }
    static const struct {
        const char *label;
        u8 x;
    } buttons[] = { { "RESET", 48 }, { "ON", 128 }, { "OFF", 208 } };
    const float buttonsTop = frame.left.y + 6 * stride + PC_UI_SPACE_MD, buttonWidth = (frame.left.width - 2 * PC_UI_SPACE_MD) / 3;
    for (u32 i = 0; i < 3; i++) {
        PcUiRect button = { frame.left.x + i * (buttonWidth + PC_UI_SPACE_MD), buttonsTop, buttonWidth, 44 };
        bool lit = i == 1 ? search.search.active : i == 2 ? !search.search.active : false;
        PcUi_CenteredButtonLabel(font, buttons[i].label, button, search.menuPos == 6 + i && !list, !list,
                                 list ? (PcUiAction){ PC_UI_ACTION_NONE, 0 } : TapAction(buttons[i].x, 154));
        if (lit)
            PcUi_Fill(button.x + 12, button.y + button.height - 6, button.width - 24, 3, -0.45f, PcUi_Category()->pale, 1);
    }
    PcUiFrame_SubPanel(frame.right);
    const float left = frame.right.x + PC_UI_SPACE_LG, right = frame.right.x + frame.right.width - PC_UI_SPACE_LG;
    float y = frame.right.y + PC_UI_SPACE_MD;
    if (list) {
        char counter[24];
        PcUi_LineText(font, search.text[15][0], left, y, right - 120, PcUi_Category()->accent, PC_UI_TEXT_LABEL);
        SDL_snprintf(counter, sizeof(counter), "%d / %u", search.scroll + search.cursor + 1, search.listCount);
        PcUi_RightLabel(font, counter, right - 120, y, right, y + 24, PC_UI_MUTED, PC_UI_TEXT_LABEL);
        y += 32;
        for (u32 shown = 0; shown < search.listRows; shown++) {
            u16 text[48];
            BOOL gray, current;
            u32 index = (u32)search.scroll + shown;
            if (!BoxSearch_GetNativeRow(index, text, SDL_arraysize(text), &gray, &current))
                break;
            PcUiRect row = { left, y + shown * 46.0f, right - left, 42 };
            bool selected = (int)shown == search.cursor;
            PcUi_SkinControl(PC_MENU_ROW, row, selected, TapAction(148, 12 + 24 * shown));
            u32 ink = gray ? PC_UI_DISABLED : selected ? PC_UI_INK : PC_UI_WHITE;
            if (search.listMode - 1 == 5) {
                // The markings: each row is one of the six, lit while it is asked for
                PcUi_BoxLabel(font, marks[index % 6], (PcUiRect){ row.x + 44, row.y, 40, row.height }, 0,
                              current ? (selected ? PC_UI_INK : PcUi_Category()->pale) : PC_UI_DISABLED, PC_UI_TEXT_BODY);
                PcUi_BoxLabel(font, current ? "ON" : "OFF", (PcUiRect){ row.x + 110, row.y, 120, row.height }, 0, ink,
                              PC_UI_TEXT_LABEL);
            } else
                PcUi_BoxText(font, text, (PcUiRect){ row.x + 44, row.y, row.width - 60, row.height }, 0, ink, PC_UI_TEXT_BODY);
            // What is asked for now carries the category's mark at its left
            if (current && search.listMode - 1 != 5)
                PcUi_Fill(row.x + 16, row.y + 15, 12, 12, -0.45f, selected ? PC_UI_INK : PcUi_Category()->pale, 1);
        }
        y += 7 * 46.0f + PC_UI_SPACE_SM;
    }
    // What the game says about where the cursor is, in its two blocks
    const float bottom = frame.right.y + frame.right.height - PC_UI_SPACE_MD;
    PcUi_RoleParagraph(font, search.text[14][0], left, y, right, bottom, PC_UI_WHITE, PC_UI_TEXT_BODY);
    if (search.text[14][1][0] != 0xffff)
        PcUi_RoleParagraph(font, search.text[14][1], left, y + 84, right, bottom, PC_UI_MUTED, PC_UI_TEXT_BODY);
    float hints = PcUiFrame_DirectionHintAt(font, "Move", PC_UI_FOOTER_HINT_LEFT, PC_UI_FOOTER_HINT_CENTER) + PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_A, list ? "Choose" : "Select", hints, PC_UI_FOOTER_HINT_CENTER) + PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_B, "Back", hints, PC_UI_FOOTER_HINT_CENTER) + PC_UI_KEY_GROUP_GAP;
    if (list)
        PcUiFrame_ButtonHintAt(font, PAD_BUTTON_SELECT, "Clear", hints, PC_UI_FOOTER_HINT_CENTER);
    return true;
}

bool PcBoxUi_Draw(void) {
    Font *font;
    Box2NativeInfo shown;
    if (!PcBoxUi_IsActive())
        return false;
    bool has = Box2Main_GetNativeInfo(&font, &shown);
    if (!font || !PcUi_Begin())
        return false;
    PcGx.battle_ui = false; // the whole screen is the port's
    if (!itemNames) {
        itemNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ITEM_NAMES, HEAPID_SYSTEM);
        abilityNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ABILITY_NAMES, HEAPID_SYSTEM);
        natureNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_NATURES, HEAPID_SYSTEM);
        moveNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_MOVE_NAMES, HEAPID_SYSTEM);
    }
    // Section 13: the tray, with the bar that names its box, is the left column; the Pokémon under the cursor is
    // the right. The PC Box is teal.
    Box2NativeState state;
    bool known = Box2Main_GetNativeState(&state);
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "PC BOX", known && state.mode < SDL_arraysize(modes) ? modes[state.mode] : "STORAGE",
                                          NULL, PC_UI_CATEGORY_BOX, NULL);
    PcUi_BeginControls(&owner, OWNER_BOX);
    TrayFrame();
    if (known) {
        BoxWindows(font, &state);
        BoxBar(font, &state);
        Fixed(font, &state);
    }
    Icons();
    // The game reads these keys itself, so the hints name the ones the player bound
    float hints = PcUiFrame_DirectionHintAt(font, "Move", PC_UI_FOOTER_HINT_LEFT, PC_UI_FOOTER_HINT_CENTER) + PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_A, "Select", hints, PC_UI_FOOTER_HINT_CENTER) + PC_UI_KEY_GROUP_GAP;
    PcUiFrame_ButtonHintAt(font, PAD_BUTTON_B, "Back", hints, PC_UI_FOOTER_HINT_CENTER);

    PcUiFrame_SubPanel(frame.right);
    // The block was laid out in (790, 89, 466, 549); it stands in the middle of the right column
    PcUi_Origin(frame.right.x + (frame.right.width - 466) / 2 - 790, frame.right.y - 89 + 4);
    if (!has) {
        PcUi_RoleCenteredLabel(font, "No Pokémon selected", 800, 340, 1246, 380, PC_UI_MUTED, PC_UI_TEXT_BODY);
        PcUi_Origin(0, 0);
        return true;
    }
    const Box2PokeInfo *info = &shown.info;
    char level[16];
    SDL_snprintf(level, sizeof(level), "Lv.%u", info->level);
    PcUi_LineText(font, shown.name, 814, 104, 1120, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
    if (!info->egg) {
        PcUi_RightLabel(font, level, 1120, 106, 1232, 142, PC_UI_WHITE, PC_UI_TEXT_BODY);
        if (info->sexPut && info->sex < 2)
            PcUi_BattleGender(info->sex, 1100, 112, 20);
    }
    // The upper screen's large picture is not drawn here, so the Pokémon's icon stands in for it
    PcUi_PokemonIcon((PartyPkm *)info->pkm, 0, 927, 168, 192);
    if (info->egg) {
        PcUi_Origin(0, 0);
        return true;
    }
    bool two = info->type2 != info->type1;
    PcUi_TypeBadge(info->type1, 0, 6, two ? 925 : 975, 384, 96, 26);
    if (two)
        PcUi_TypeBadge(info->type2, 1, 6, 1027, 384, 96, 26);
    Name(font, itemNames, info->item, "ITEM", 426);
    Name(font, abilityNames, info->ability, "ABILITY", 460);
    PcUi_LineLabel(font, "NATURE", 814, 498, 930, PC_UI_MUTED, PC_UI_TEXT_LABEL);
    u16 nature[32];
    GFL_MsgDataLoadRawStr(natureNames, info->nature, nature, SDL_arraysize(nature));
    PcUi_LineText(font, nature, 936, 494, 1232, PC_UI_WHITE, PC_UI_TEXT_BODY);
    for (u32 i = 0; i < 4; i++) {
        if (!info->moveId[i])
            continue;
        u16 move[64];
        GFL_MsgDataLoadRawStr(moveNames, info->moveId[i], move, SDL_arraysize(move));
        PcUi_LineText(font, move, 814 + (i & 1) * 216, 542 + (i >> 1) * 38, 1016 + (i & 1) * 216, PC_UI_WHITE,
                      PC_UI_TEXT_BODY);
    }
    PcUi_Origin(0, 0);
    return true;
}
