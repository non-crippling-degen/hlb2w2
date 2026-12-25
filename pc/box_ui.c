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
#include "ui_theme.h"
#include "ui_widgets.h"

// The PC Box keeps the game's own tray, party and menus, which the keys drive as they did the lower screen. The port
// frames them and draws what the upper screen showed, the Pokémon under the cursor, beside them.
// It stands in the left column of the standard's panel (pc/UI_DESIGN.md, section 13), under the bar that names the
// box: on the 384 by 216 canvas, which is the panel's (66.7, 146.7, 620, 466.7).
const PcViewport PcBoxUi_Scene = { 20, 44, 186, 140 };

static MsgData *itemNames, *abilityNames, *natureNames, *moveNames;
static StrBuf *boxName;
// The box's own arrows on the lower screen, which a click on the port's or a turn of the wheel taps
enum { ARROW_Y = 28, ARROW_LEFT_X = 16, ARROW_RIGHT_X = 151, OWNER_BOX = 1 };
static int owner;
// A tap asked for by an event, made when the game next reads its input: the arrow, and for how many ticks more
static unsigned tapX, tapTicks;

Uint16 PcBoxUi_FilterKeys(Uint16 keys) {
    if (tapTicks && PcBoxUi_IsActive()) {
        tapTicks--;
        PcBoot_Tap(tapX, ARROW_Y);
    } else
        tapTicks = 0;
    return keys;
}

bool PcBoxUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    Box2NativeState state;
    if (!PcBoxUi_IsActive() || !Box2Main_GetNativeState(&state))
        return false;
    // Another box is one tap on the game's own arrow, so whatever it allows at the moment is what happens
    if (event->type == SDL_EVENT_MOUSE_WHEEL && event->wheel.y != 0) {
        tapX = event->wheel.y > 0 ? ARROW_LEFT_X : ARROW_RIGHT_X;
        tapTicks = 3;
        return true;
    }
    if (event->type != SDL_EVENT_MOUSE_BUTTON_DOWN || event->button.button != SDL_BUTTON_LEFT)
        return false;
    PcUiAction action = PcUi_PointerAction(video, event, &owner, OWNER_BOX);
    if (action.kind != PC_UI_ACTION_CUSTOM)
        return false; // the tray's own picture takes the click, as a touch
    tapX = action.value ? ARROW_RIGHT_X : ARROW_LEFT_X;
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

// The frame around the tray, in place of the console's: the port's panel everywhere but over the box's name and
// its wallpaper, which stay the game's, with a place marked for each of the thirty Pokémon. It lies over the
// wallpaper and under the game's own frames, windows and sprites.
static void TrayFrame(void) {
    enum { LEFT = 6, RIGHT = 162, NAME_TOP = 18, NAME_BOTTOM = 39, TRAY_TOP = 40, TRAY_BOTTOM = 162 };
    const float depth = -0.40f;
    BoxFill(0, 0, 256, NAME_TOP, depth, PC_UI_PANEL, 1);
    BoxFill(0, NAME_BOTTOM, 256, TRAY_TOP, depth, PC_UI_PANEL, 1);
    BoxFill(0, TRAY_BOTTOM, 256, 192, depth, PC_UI_PANEL, 1);
    BoxFill(0, NAME_TOP, LEFT, TRAY_BOTTOM, depth, PC_UI_PANEL, 1);
    BoxFill(RIGHT, NAME_TOP, 256, TRAY_BOTTOM, depth, PC_UI_PANEL, 1);
    // A line of the accent round the tray, and a quieter one round the name
    BoxFill(LEFT, TRAY_TOP, RIGHT, TRAY_TOP + 1, -0.41f, PcUi_Category()->accent, 1);
    BoxFill(LEFT, TRAY_BOTTOM - 1, RIGHT, TRAY_BOTTOM, -0.41f, PcUi_Category()->accent, 1);
    BoxFill(LEFT, TRAY_TOP, LEFT + 1, TRAY_BOTTOM, -0.41f, PcUi_Category()->accent, 1);
    BoxFill(RIGHT - 1, TRAY_TOP, RIGHT, TRAY_BOTTOM, -0.41f, PcUi_Category()->accent, 1);
    BoxFill(LEFT, NAME_TOP, RIGHT, NAME_TOP + 1, -0.41f, PC_UI_PANEL_LINE, 1);
    BoxFill(LEFT, NAME_BOTTOM - 1, RIGHT, NAME_BOTTOM, -0.41f, PC_UI_PANEL_LINE, 1);
    // Each place is where the game puts its Pokémon and takes its touch: 24 pixels square from (12, 40)
    for (unsigned i = 0; i < 30; i++) {
        float x = 12 + (i % 6) * 24.0f, y = 40 + (i / 6) * 24.0f;
        BoxFill(x + 1, y + 1, x + 23, y + 23, -0.41f, PC_UI_PURE_BLACK, 0.16f);
        BoxFill(x + 1, y + 22, x + 23, y + 23, -0.42f, PC_UI_PURE_WHITE, 0.22f);
        BoxFill(x + 22, y + 1, x + 23, y + 23, -0.42f, PC_UI_PURE_WHITE, 0.22f);
    }
    // The empty side of the frame, where the party and the menus come in
    BoxFill(RIGHT + 6, NAME_TOP, RIGHT + 7, TRAY_BOTTOM, -0.41f, PC_UI_PANEL_LINE, 1);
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
        BoxPanel(x, y, x + 88, y + 120, PC_UI_PANEL, PcUi_Category()->accent, -0.46f);
        for (unsigned i = 0; i < 6; i++) {
            float left = x + places[i][0] - 16, top = y + places[i][1] - 13;
            if (top + 26 <= 192 && left + 32 <= 256)
                BoxFill(left, top, left + 32, top + 26, -0.47f, PC_UI_PANEL_RAISED, 1);
        }
    }
    for (unsigned i = 0; i < state->menuCount && state->menuX < 32; i++) {
        float top = (2 + 3 * (6 - state->menuCount + i)) * 8.0f;
        x = state->menuX * 8.0f;
        BoxPanel(x, top + 1, x + 88, top + 23, PC_UI_PANEL_RAISED, state->menuArrow[i] ? PC_UI_PANEL_LINE : PcUi_Category()->accent,
                 -0.46f);
        BoxText(font, state->msgData, state->menuMsg[i], x, top, x + 88, top + 24);
    }
    if (state->buttons && !state->message) {
        u32 id = state->buttons & BOX2_NATIVE_BUTTON_BOX_LIST ? BtlPokeparamBoxMainSaveInit_Text_BoxList
               : state->mode == BOX2_MODE_BATTLE_BOX          ? BtlPokeparamBoxMainSaveInit_Text_BattleBox
                                                              : BtlPokeparamBoxMainSaveInit_Text_Party;
        BoxPanel(0, 169, 96, 191, PC_UI_PANEL_RAISED, PcUi_Category()->accent, -0.46f);
        BoxText(font, state->msgData, id, 0, 168, 96, 192);
    }
    if (state->message) {
        float left = (state->messageX - 1) * 8.0f, top = (state->messageY - 1) * 8.0f;
        float right = left + (state->messageWidth + 2) * 8.0f, bottom = top + (state->messageHeight + 2) * 8.0f;
        BoxPanel(left, top, right, bottom, PC_UI_PANEL, PC_UI_PANEL_LINE, -0.48f);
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
                     chosen ? PcUi_Category()->pale : PC_UI_PANEL_LINE, -0.48f);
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
    PcUi_CutPanel(left, y, right - left, bar.height, 6, PC_UI_PANEL_RAISED, 1, PC_UI_PANEL_LINE, 1, -0.40f);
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

bool PcBoxUi_Draw(void) {
    Font *font;
    Box2NativeInfo shown;
    if (!PcBoxUi_IsActive())
        return false;
    bool has = Box2Main_GetNativeInfo(&font, &shown);
    if (!font || !PcUi_Begin())
        return false;
    PcGx.battle_ui = true; // drawn over the scene, which stays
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
    // The game keeps a few of its marks above its screen; nothing of them is to show over the canvas there
    float bounds[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, bounds);
    PcUi_Fill(bounds[0], bounds[1], bounds[2] - bounds[0], frame.panel.y - bounds[1], -0.48f, PC_UI_CANVAS, 1);
    TrayFrame();
    if (known) {
        BoxWindows(font, &state);
        BoxBar(font, &state);
    }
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
