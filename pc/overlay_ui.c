#include "speaker_point.h"
#include "field/field_camera.h"
#include "field/field_actor.h"
#include "dialogue_text.h"
#include "system/printsys.h"
#include "gfl/bg_sys.h"
#include "gfl/bmpwin.h"
#include "field/talkmsgwin.h"
#include "gfl/bmp.h"
#include "ui_space.h"
#include "overlay_ui.h"
#include "app/psel.h"
#include "constants/species.h"
#include "constants/types.h"
#include "field/field.h"
#include "field/field_menu.h"
#include "constants/arc.h"
#include "constants/text_banks.h"
#include "field/field_msgbg.h"
#include "field/player_state.h"
#include "field/zone.h"
#include "gfl/msg.h"
#include "system/wipe.h"
#include "field/scrcmd_shop.h"
#include "field/subscreen.h"
#include "gfl/key.h"
#include "gfl/proc.h"
#include "gfl/rtc_cache.h"
#include "gx_backend.h"
#include "party_view.h"
#include "settings.h"
#include "start_ui.h"
#include "system/game_data.h"
#include "ui_frame.h"
#include "system/app_taskmenu.h"
#include "system/bmp_menulist.h"
#include "system/game_system.h"
#include "ui_assets.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_widgets.h"

typedef enum {
    LAYER_NONE,
    LAYER_FIELD_MENU,
    LAYER_STARTER,
    LAYER_CGEAR,
    LAYER_CHOICE,
    LAYER_SHOP,
    LAYER_BAR,
    LAYER_LEAVE
} Overlay;
static Uint16 pendingKeys;
static int pendingRow = -1;
static bool cgearOpen;
// The row a list of choices has its cursor on, where the field's 4:3 screen puts it on the wide one
static PcUiRect choiceRow;
static bool choiceShown;
// Its rows: the one the cursor is on, how many show and how far apart, for clicks on the others
static int choiceCursor, choiceCount;
// Where the speech window's top is while one shows (the frame's bottom otherwise): the choices stand over it
static float speechTop;
static float choiceStride;
// The shop's menu, read once a tick
static ShopNativeState shop;
static bool shopOpen;
// The field's bar, hidden for the session by the host's key, and the place it names
static bool barHidden;
static u16 barPlace[64];
static u32 barZone = 0xffffffff;
// The frame-rate display and the question before leaving
static bool statsToggled;
static float statsRate, statsTime;
static bool leaving;
static unsigned leaveCursor;
static PcHostAnswer leaveAnswer;
static Uint16 leavePrevious;
enum { LEAVE_STAY, LEAVE_TITLE, LEAVE_QUIT, LEAVE_ANSWERS };

// The bar shows while the player walks about: not in a script, a conversation or a cutscene, which run as events,
// and not while the place's own banner is up.
static bool BarShown(void) {
    if (barHidden || !PcSettings_Get()->hud || GCTX_ProcMgrCurrentFunctions() != &FIELDMAP_PROC_FUNCS || !g_GameSystem)
        return false;
    Field *field = GSYS_GetField(g_GameSystem);
    int wipe;
    float progress;
    return field && Field_CheckMapLoadFinished(field) && !GSYS_CheckNowEvent(g_GameSystem) &&
           !FieldPlaceName_IsNativeActive(Field_GetPlaceName(field)) && !GFL_WipeGetHostState(&wipe, &progress);
}

bool PcOverlayUi_CGearRunning(void) {
    if (GCTX_ProcMgrCurrentFunctions() != &FIELDMAP_PROC_FUNCS || !g_GameSystem || FieldMenu_IsOpenNative())
        return false;
    Field *field = GSYS_GetField(g_GameSystem);
    if (!field || !Field_CheckMapLoadFinished(field) || !Field_GetSubscreen(field))
        return false;
    u32 screen = FieldSubscreen_GetScreenID(Field_GetSubscreen(field));
    return screen == FLD_SUBSCREEN_ID_DEFAULT || screen == FLD_SUBSCREEN_ID_CGEAR_WELCOME;
}

static Overlay Current(void) {
    const GameProcFunctions *process = GCTX_ProcMgrCurrentFunctions();
    if (process == &FIELDMAP_PROC_FUNCS && FieldMenu_IsOpenNative())
        return LAYER_FIELD_MENU;
    if (process == &PselProcFunctions)
        return LAYER_STARTER;
    if ((cgearOpen || SDL_getenv("POKEBW2_TEST_CGEAR")) && PcOverlayUi_CGearRunning())
        return LAYER_CGEAR;
    if (process == &FIELDMAP_PROC_FUNCS && shopOpen)
        return LAYER_SHOP;
    if (process == &FIELDMAP_PROC_FUNCS && choiceShown)
        return LAYER_CHOICE;
    if (BarShown())
        return LAYER_BAR;
    return LAYER_NONE;
}

// The field's menu and the first Pokémon's choice took touches on the lower screen, which is no longer shown.
bool PcOverlayUi_IsActive(void) {
    Overlay overlay = Current();
    return overlay == LAYER_FIELD_MENU || overlay == LAYER_STARTER;
}

// Keep native slot IDs for activation, but walk the visible rows in display order.
static Uint16 FieldKeys(Uint16 keys, bool active) {
    static int previousStep;
    static unsigned held;
    const Uint16 arrows = PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT;
    int step = keys & (PAD_KEY_DOWN | PAD_KEY_RIGHT) ? 1 : keys & (PAD_KEY_UP | PAD_KEY_LEFT) ? -1 : 0;
    FieldMenuNativeState open;
    if (active && FieldMenu_GetNativeState(&open) && open.cursor >= 6) {
        // Never leave the cursor on the corner button, which is not drawn
        for (u32 slot = 0; slot < 6; slot++) {
            if (open.items[slot] != FIELD_MENU_ITEM_NONE) {
                FieldMenu_SetNativeCursor(slot);
                break;
            }
        }
    }
    if (!active || !step || pendingRow >= 0) {
        previousStep = 0;
        return active ? keys & ~arrows : keys;
    }
    if (step != previousStep)
        held = 0;
    previousStep = step;
    if (held == 0 || (held >= 20 && held % 5 == 0)) {
        FieldMenuNativeState menu;
        if (FieldMenu_GetNativeState(&menu) && menu.cursor < 7) {
            // The seventh slot is the lower screen's own corner button, which has no place here: B closes the menu
            int slot = (int)menu.cursor % 6;
            for (int tries = 0; tries < 6; tries++) {
                slot = (slot + step + 6) % 6;
                if (menu.items[slot] != FIELD_MENU_ITEM_NONE)
                    break;
            }
            FieldMenu_SetNativeCursor((u32)slot);
        }
    }
    held++;
    return keys & ~arrows;
}

// The choice screen updates twice for each reading of the keys, so its answers would step twice for one press.
static Uint16 StarterKeys(Uint16 keys) {
    static Uint16 previous;
    Uint16 pressed = keys & ~previous;
    previous = keys;
    const u16 *text;
    Font *font;
    AppTaskMenu *yesNo = NULL;
    AppTaskMenuNativeState answers;
    if (!Psel_GetNativeState(&text, &font, &yesNo) || !yesNo || !AppTaskMenu_GetNativeState(yesNo, &answers) ||
        !answers.count)
        return keys;
    int step = pressed & PAD_KEY_DOWN ? 1 : pressed & PAD_KEY_UP ? -1 : 0;
    if (step && answers.ready)
        AppTaskMenu_SetCursorPos(yesNo, (answers.cursor + answers.count + step) % answers.count);
    return keys & ~(PAD_KEY_UP | PAD_KEY_DOWN);
}

// A click on a row of the shop's list, or on one of its answers, walks the game's own cursor there and confirms.
static Uint16 ShopKeys(Uint16 keys) {
    static PcUiWalk walk = { .target = -1 };
    // Nothing to walk to while an amount is chosen or a message is up
    if (shop.choosing || (shop.message && !shop.asking))
        pendingRow = -1;
    if (pendingRow >= 0 && walk.target != pendingRow)
        walk = (PcUiWalk){ .target = pendingRow };
    if (pendingRow < 0)
        walk.target = -1;
    keys = PcUiWalk_Keys(&walk, shop.asking ? shop.answer : shop.top + shop.row, keys, PAD_KEY_UP, PAD_KEY_DOWN);
    if (walk.target < 0)
        pendingRow = -1;
    return keys;
}

void PcOverlayUi_ToggleBar(void) {
    barHidden = !barHidden;
}
void PcOverlayUi_SetFrameStats(float framesPerSecond, float milliseconds) {
    statsRate = framesPerSecond;
    statsTime = milliseconds;
}
void PcOverlayUi_ToggleFrameStats(void) {
    statsToggled = !statsToggled;
}
void PcOverlayUi_AskLeave(void) {
    // Asked a second time, the window's close button is the answer
    if (leaving)
        leaveAnswer = PC_HOST_QUIT;
    leaving = true;
    // Nothing clicked or pressed before the question was asked is an answer to it
    pendingRow = -1;
    pendingKeys = 0;
    leaveCursor = LEAVE_STAY;
    leavePrevious = 0xffff;
}
bool PcOverlayUi_Leaving(void) {
    return leaving;
}
PcHostAnswer PcOverlayUi_TakeAnswer(void) {
    PcHostAnswer answer = leaveAnswer;
    leaveAnswer = PC_HOST_STAY;
    return answer;
}
static void AnswerLeave(unsigned answer) {
    leaving = false;
    leaveAnswer = answer == LEAVE_QUIT ? PC_HOST_QUIT : answer == LEAVE_TITLE ? PC_HOST_TITLE : PC_HOST_STAY;
}

Uint16 PcOverlayUi_FilterKeys(Uint16 keys) {
    if (leaving) {
        // The question takes every key, and the game sees none of them
        Uint16 pressed = (keys | pendingKeys) & ~leavePrevious;
        leavePrevious = keys;
        pendingKeys = 0;
        if (pressed & PAD_KEY_LEFT)
            leaveCursor = (leaveCursor + LEAVE_ANSWERS - 1) % LEAVE_ANSWERS;
        if (pressed & PAD_KEY_RIGHT)
            leaveCursor = (leaveCursor + 1) % LEAVE_ANSWERS;
        if (pressed & PAD_BUTTON_B)
            AnswerLeave(LEAVE_STAY);
        else if (pressed & PAD_BUTTON_A)
            AnswerLeave(leaveCursor);
        else if (pendingRow >= 0)
            AnswerLeave((unsigned)pendingRow);
        pendingRow = -1;
        return 0;
    }
    Overlay overlay = Current();
    if (overlay == LAYER_FIELD_MENU) {
        keys |= pendingKeys;
        pendingKeys = 0;
    }
    keys = FieldKeys(keys, overlay == LAYER_FIELD_MENU);
    if (overlay == LAYER_STARTER)
        keys = StarterKeys(keys);
    if (overlay == LAYER_NONE) {
        pendingKeys = 0;
        pendingRow = -1;
        return keys;
    }
    keys |= pendingKeys;
    pendingKeys = 0;
    if (overlay == LAYER_SHOP)
        return ShopKeys(keys);
    if (overlay == LAYER_BAR) {
        pendingRow = -1;
        return keys;
    }
    if (overlay == LAYER_CHOICE) {
        // A clicked row: the list's own cursor is walked to it and confirmed, as in the shop
        static PcUiWalk walk = { .target = -1 };
        if (pendingRow >= 0 && walk.target != pendingRow)
            walk = (PcUiWalk){ .target = pendingRow };
        if (pendingRow < 0)
            walk.target = -1;
        keys = PcUiWalk_Keys(&walk, choiceCursor, keys, PAD_KEY_UP, PAD_KEY_DOWN);
        if (walk.target < 0)
            pendingRow = -1;
        return keys;
    }
    if (pendingRow >= 0) {
        const u16 *text;
        Font *font;
        AppTaskMenu *yesNo = NULL;
        if (overlay == LAYER_FIELD_MENU)
            FieldMenu_SetNativeCursor((u32)pendingRow);
        else if (overlay == LAYER_STARTER && Psel_GetNativeState(&text, &font, &yesNo) && yesNo)
            AppTaskMenu_SetCursorPos(yesNo, (u32)pendingRow);
        keys |= PAD_BUTTON_A;
        pendingRow = -1;
    }
    return keys;
}

bool PcOverlayUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    if (event->type == SDL_EVENT_KEY_DOWN && event->key.scancode == SDL_SCANCODE_C &&
        !PcSettings_Key(SDL_SCANCODE_C) && PcOverlayUi_CGearRunning()) {
        if (!event->key.repeat)
            cgearOpen = !cgearOpen;
        return true;
    }
    if (leaving) {
        if (event->type != SDL_EVENT_MOUSE_BUTTON_DOWN || event->button.button != SDL_BUTTON_LEFT)
            return event->type == SDL_EVENT_MOUSE_BUTTON_DOWN || event->type == SDL_EVENT_MOUSE_WHEEL;
        PcUiAction answer = PcUi_PointerAction(video, event, &pendingRow, LAYER_LEAVE);
        if (answer.kind == PC_UI_ACTION_ROW)
            pendingRow = answer.value;
        return true;
    }
    Overlay overlay = Current();
    // The wheel moves the cursor of a list and changes an amount, as the arrows do
    if (event->type == SDL_EVENT_MOUSE_WHEEL && (overlay == LAYER_SHOP || overlay == LAYER_CHOICE)) {
        pendingKeys |= PcUi_EventKey(event);
        return true;
    }
    if (overlay == LAYER_NONE || event->type != SDL_EVENT_MOUSE_BUTTON_DOWN ||
        event->button.button != SDL_BUTTON_LEFT)
        return false;
    PcUiAction action = PcUi_PointerAction(video, event, &pendingRow, overlay);
    if (overlay == LAYER_BAR) {
        // Only the bar's own hints take a click: the rest of the screen is the field's
        if (action.kind == PC_UI_ACTION_KEY)
            pendingKeys |= action.value;
        return action.kind == PC_UI_ACTION_KEY;
    }
    if (overlay == LAYER_CGEAR) {
        if (action.kind == PC_UI_ACTION_CUSTOM)
            cgearOpen = false;
        return action.kind == PC_UI_ACTION_CUSTOM;
    }
    if (overlay == LAYER_FIELD_MENU && action.kind == PC_UI_ACTION_CUSTOM) {
        PcOverlayUi_AskLeave();
        return true;
    }
    if (action.kind == PC_UI_ACTION_ROW)
        pendingRow = action.value;
    else if (action.kind == PC_UI_ACTION_KEY)
        pendingKeys |= action.value;
    else if (overlay == LAYER_SHOP && shop.message && !shop.asking && !shop.choosing)
        pendingKeys |= PAD_BUTTON_A; // a click anywhere reads on, as it does for any message
    return true;
}

static void DrawFieldMenu(void) {
    FieldMenuNativeState menu;
    if (!FieldMenu_GetNativeState(&menu))
        return;
    // The shade covers the scene; the commands hold to its right edge, the party to its left, the hints to the
    // bottom corners
    float bounds[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, bounds);
    PcMenuSkin_Add(PC_MENU_FIELD_SHADE, bounds[0], bounds[1], bounds[2] - bounds[0], bounds[3] - bounds[1], 0);
    PcUiAnchor before = PcUiSpace_Anchor(PC_UI_ANCHOR_RIGHT);
    // The commands come in from the right as the menu opens: a menu's 140 ms and 12 pixels, by the clock
    static Uint64 opened, lastDrawn;
    Uint64 now = SDL_GetTicks();
    if (now - lastDrawn > 250)
        opened = now;
    lastDrawn = now;
    float slide = (1 - PcUi_Ease(opened, PC_UI_MOTION_MENU_OPEN)) * PC_UI_MOTION_TRAVEL;
    // Section 9: a column 360 wide, 16 from the right edge, of buttons 80 high and 8 apart, its middle on the
    // middle of what is above the footer's strip. Six commands start at 84. Selection changes no geometry.
    enum { COMMAND_WIDTH = 360, COMMAND_HEIGHT = 80, COMMAND_GAP = 8, COMMAND_MARGIN = 16 };
    unsigned commands = 0;
    for (u32 slot = 0; slot < 6; slot++)
        commands += menu.items[slot] != FIELD_MENU_ITEM_NONE;
    float y = commands ? (PC_UI_FOOTER_BAR_TOP - (commands * COMMAND_HEIGHT + (commands - 1) * COMMAND_GAP)) / 2.0f : 0;
    for (u32 slot = 0; slot < 6; slot++) {
        if (menu.items[slot] == FIELD_MENU_ITEM_NONE)
            continue;
        PcUiRect rect = { PC_UI_WIDTH - COMMAND_MARGIN - COMMAND_WIDTH + slide, y, COMMAND_WIDTH, COMMAND_HEIGHT };
        PcUi_SkinControl(PC_MENU_FIELD_COMMAND, rect, menu.cursor == slot,
                         (PcUiAction){ PC_UI_ACTION_ROW, (int)slot });
        int item = menu.items[slot];
        if (item == FIELD_MENU_ITEM_POKEMON && g_GameSystem) {
            GameData *data = GSYS_GetGameData(g_GameSystem);
            PokeParty *party = data ? GameData_GetParty(data) : NULL;
            if (party) {
                PcUiSpace_Anchor(PC_UI_ANCHOR_LEFT);
                PcPartyView_DrawPreview(menu.font, party);
                PcUiSpace_Anchor(PC_UI_ANCHOR_RIGHT);
            }
        }
        bool shared = item == FIELD_MENU_ITEM_POKEMON || item == FIELD_MENU_ITEM_BAG;
        bool icon = shared || item == FIELD_MENU_ITEM_POKEDEX || item == FIELD_MENU_ITEM_TRAINER_CARD ||
                    item == FIELD_MENU_ITEM_SAVE || item == FIELD_MENU_ITEM_OPTIONS;
        if (icon) {
            unsigned index = item == FIELD_MENU_ITEM_POKEMON        ? 18
                             : item == FIELD_MENU_ITEM_BAG          ? 17
                             : item == FIELD_MENU_ITEM_POKEDEX      ? 0
                             : item == FIELD_MENU_ITEM_TRAINER_CARD ? 1
                             : item == FIELD_MENU_ITEM_SAVE         ? 2
                                                                    : 3;
            // 44 by 44, 20 from the button's left edge, centred down
            PcMenuSkin_Add(shared ? PC_BATTLE_ICON : PC_MENU_FIELD_ICON, rect.x + 20, rect.y + (COMMAND_HEIGHT - 44) / 2.0f, 44, 44, index);
        }
        // Every label starts 84 from its button's left edge, centred down on its capitals
        float labelScale = PcUi_Style(PC_UI_TEXT_CARD_TITLE)->scale;
        float labelTop = PcUi_RoleLineTop(menu.font, PC_UI_TEXT_CARD_TITLE, labelScale, rect.y + COMMAND_HEIGHT / 2.0f);
        PcUi_RoleText(menu.font, menu.names[slot], rect.x + 84, labelTop, rect.x + COMMAND_WIDTH - 40,
                      labelTop + 16 * labelScale + 1, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
        y += COMMAND_HEIGHT + COMMAND_GAP;
    }
    PcUiSpace_Anchor(PC_UI_ANCHOR_BOTTOM_LEFT);
    float hints = PcUiFrame_DirectionHintAt(menu.font, "Move", PC_UI_FOOTER_HINT_LEFT, PC_UI_FOOTER_HINT_CENTER) + PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_ButtonHintAt(menu.font, PAD_BUTTON_A, "Open", hints, PC_UI_FOOTER_HINT_CENTER) + PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_ButtonHintAt(menu.font, PAD_BUTTON_B, "Close", hints, PC_UI_FOOTER_HINT_CENTER) + PC_UI_KEY_GROUP_GAP;
    // Leaving for the title screen, or leaving altogether, is asked about first; its group follows the others
    float leave = PcUiFrame_KeyHintAt(menu.font, "F10", "Title screen / Quit", hints, PC_UI_FOOTER_HINT_CENTER, 44, 0);
    PcUi_Control((PcUiShape){ .rect = { hints, PC_UI_FOOTER_HINT_CENTER - PC_UI_KEY_HEIGHT / 2, leave - hints, PC_UI_KEY_HEIGHT } },
                 (PcUiAction){ PC_UI_ACTION_CUSTOM, 0 });
    PcUiSpace_Anchor(before);
}

// The game's own shop windows and sprites are left out of the picture while this draws the shop.
bool PcOverlayUi_ShopOpen(void) {
    return Current() == LAYER_SHOP;
}

static void DrawShop(void) {
    static const char *const titles[] = { "POKÉ MART", "BATTLE POINTS", "MOVE TUTOR" };
    static const char *const funds[] = { "MONEY", "BP", "SHARDS" };
    // The game's fonts draw the dollar sign as the Pokémon dollar's
    const char *sign = shop.currency ? "" : "$";
    Font *font = shop.font;
    char text[32];
    PcMenuSkin_Add(PC_MENU_FIELD_SHADE, 0, 0, PC_UI_WIDTH, PC_UI_HEIGHT, 0);
    PcMenuSkin_Add(PC_BATTLE_ACTION, 24, 40, 320, 52, 0);
    PcUi_RoleLabel(font, titles[shop.currency], 44, 50, 330, 90, PC_UI_CYAN, PC_UI_TEXT_CARD_TITLE);
    PcMenuSkin_Add(PC_BATTLE_ACTION, 24, 100, 320, 52, 0);
    PcUi_RoleLabel(font, funds[shop.currency], 44, 114, 180, 146, PC_UI_MUTED, PC_UI_TEXT_LABEL);
    SDL_snprintf(text, sizeof(text), "%s%u", sign, (unsigned)shop.balance);
    PcUi_RightLabel(font, text, 180, 108, 326, 148, PC_UI_WHITE, PC_UI_TEXT_VALUE);

    // The game's list keeps seven rows on screen
    u32 cursor = shop.top + shop.row;
    for (u32 i = 0; i < 7 && shop.top + i < shop.count; i++) {
        u32 entry = shop.top + i;
        bool selected = entry == cursor, cancel = entry == (u32)shop.count - 1;
        PcUiRect rect = { 796, 40 + i * 64.0f, 460, 60 };
        // A row takes clicks only while the list is being browsed
        bool browsing = !shop.message && !shop.choosing && !shop.asking;
        PcUi_SkinControl(PC_BATTLE_MOVE, rect, selected,
                         (PcUiAction){ browsing ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, (int)entry });
        PcUi_RoleText(font, shop.labels[entry], rect.x + 20, rect.y + 14, rect.x + 330, rect.y + 52,
                      cancel ? PC_UI_MUTED : PC_UI_WHITE, PC_UI_TEXT_VALUE);
        if (cancel)
            continue;
        SDL_snprintf(text, sizeof(text), "%s%u", sign, (unsigned)shop.prices[entry]);
        PcUi_RightLabel(font, text, rect.x + 330, rect.y + 14, rect.x + 440, rect.y + 52,
                        shop.prices[entry] > shop.balance ? PC_UI_DANGER : PC_UI_WHITE, PC_UI_TEXT_VALUE);
    }
    if (shop.top) {
        PcUi_RoleCenteredLabel(font, "▲", 796, 14, 1256, 40, PC_UI_CYAN, PC_UI_TEXT_LABEL);
        PcUi_Control((PcUiShape){ .rect = { 796, 10, 460, 30 } }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_KEY_UP });
    }
    if (shop.top + 7 < shop.count) {
        PcUi_RoleCenteredLabel(font, "▼", 796, 486, 1256, 512, PC_UI_CYAN, PC_UI_TEXT_LABEL);
        PcUi_Control((PcUiShape){ .rect = { 796, 484, 460, 30 } }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_KEY_DOWN });
    }

    PcMenuSkin_Add(PC_BATTLE_NOTICE, 0, 570, PC_UI_WIDTH, 150, 1);
    u32 item = shop.message ? shop.item : cursor < (u32)shop.count - 1 ? shop.items[cursor] : 0;
    float left = 30;
    if (item && shop.listMode != 2) {
        PcUi_ItemIcon(item, 6, 26, 584, 80);
        left = 118;
    }
    if (shop.message) {
        PcUi_RoleParagraph(font, shop.message, left, 592, 820, 664, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_VALUE);
    } else if (item) {
        u16 info[512];
        GFL_MsgDataLoadRawStr(shop.info, item, info, SDL_arraysize(info));
        PcUi_RoleParagraph(font, info, left, 586, 1250, 670, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    }
    if (shop.choosing) {
        PcMenuSkin_Add(PC_BATTLE_ACTION, 848, 582, 400, 88, 1);
        SDL_snprintf(text, sizeof(text), "x %02d", shop.amount);
        PcUi_RoleLabel(font, text, 872, 606, 1000, 650, PC_UI_INK, PC_UI_TEXT_CARD_TITLE);
        SDL_snprintf(text, sizeof(text), "%s%u", sign, (unsigned)(shop.price * shop.amount));
        PcUi_RightLabel(font, text, 1000, 606, 1226, 650, PC_UI_INK, PC_UI_TEXT_CARD_TITLE);
    } else if (shop.asking) {
        static const char *const answers[] = { "Yes", "No" };
        for (u32 i = 0; i < 2; i++) {
            PcUi_SkinControl(PC_BATTLE_ACTION, (PcUiRect){ 848, 582 + i * 46, 400, 42 }, shop.answer == i ? 1 : 4,
                             (PcUiAction){ PC_UI_ACTION_ROW, (int)i });
            PcUi_BoxLabel(font, answers[i], (PcUiRect){ 848, 582 + i * 46, 400, 42 }, 22,
                          shop.answer == i ? PC_UI_INK : PC_UI_WHITE, PC_UI_TEXT_VALUE);
        }
    }
    float hints = PcUiFrame_DirectionHintAt(font, shop.choosing ? "Amount" : "Browse", PC_UI_FOOTER_HINT_LEFT, PC_UI_FOOTER_HINT_CENTER) +
                  PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_A, shop.choosing ? "Buy" : "Select", hints, PC_UI_FOOTER_HINT_CENTER) +
            PC_UI_KEY_GROUP_GAP;
    PcUiFrame_ButtonHintAt(font, PAD_BUTTON_B, "Back", hints, PC_UI_FOOTER_HINT_CENTER);
}

// A slim bar along the top of the field: where the player is, the time, and the keys of the two things the lower
// screen was for. Nothing the port cannot do is shown on it.
static void DrawBar(void) {
    FieldMsgBG *printer = Field_GetMsgBGSys(GSYS_GetField(g_GameSystem));
    Font *font = printer ? MsgBGPrinter_GetFont(printer) : NULL;
    if (!font)
        return;
    u32 zone = PlayerState_GetZoneID(GSYS_GetPlayerState(g_GameSystem));
    if (zone != barZone) {
        barZone = zone;
        barPlace[0] = 0xffff;
        // Join Avenue's name is the player's own, kept elsewhere; the bar leaves it out
        if (!IsZoneJoinAvenue((u16)zone) && !IsZoneJoinAvenueSubZone((u16)zone)) {
            MsgData *names = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_PLACE_NAMES, HEAPID_USER);
            GFL_MsgDataLoadRawStr(names, ZoneData_GetPlaceNameID((u16)zone), barPlace, SDL_arraysize(barPlace));
            GFL_MsgDataFree(names);
        }
    }
    RTCDate date;
    RTCTime time;
    char clock[16];
    RTC_GetCachedDateTime(&date, &time);
    SDL_snprintf(clock, sizeof(clock), "%02u:%02u", time.hour, time.minute);
    bool contrast = PcSettings_Get()->highContrast != 0;
    // The bar spans the scene whatever its shape: the place at the top left, the clock in the middle, the hints
    // at the top right
    float bounds[4];
    PcUiAnchor before = PcUiSpace_Anchor(PC_UI_ANCHOR_TOP_LEFT);
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_TOP_LEFT, bounds);
    // 36 high (section 8): the panel's colour over the scene, with a thin edge of the version's accent
    enum { BAR = 36 };
    PcUi_Fill(bounds[0], 0, bounds[2] - bounds[0], BAR - 2, -0.40f, PC_UI_PANEL, contrast ? 1 : 0.78f);
    PcUi_Fill(bounds[0], BAR - 2, bounds[2] - bounds[0], 2, -0.40f, PC_UI_ACCENT_DEEP, 1);
    // The pointer of the port's headings, cut in steps; the place's name from 12 in, centred on the bar
    for (unsigned i = 0; i < 4; i++)
        PcUi_Fill(PC_UI_EDGE_MARGIN + i * 3.0f, 8 + i * 3.0f, 3, 20 - i * 6.0f, -0.42f, PC_UI_ACCENT, 1);
    float placeScale = PcUi_Style(PC_UI_TEXT_VALUE)->scale;
    float placeTop = PcUi_RoleLineTop(font, PC_UI_TEXT_VALUE, placeScale, BAR / 2.0f);
    PcUi_RoleText(font, barPlace, PC_UI_EDGE_MARGIN + 24, placeTop, 520, placeTop + 16 * placeScale + 1, PC_UI_WHITE,
                  PC_UI_TEXT_VALUE);
    PcUiSpace_Anchor(PC_UI_ANCHOR_TOP);
    // The clock, centred on the scene's middle whatever stands beside it
    PcUi_CutPanel(576, 0, 128, BAR, 8, PC_UI_PANEL_RAISED, 1, PC_UI_ACCENT, 2, -0.42f);
    PcUi_BoxLabel(font, clock, (PcUiRect){ 576, 0, 128, BAR }, 4, PC_UI_WHITE, PC_UI_TEXT_VALUE);
    PcUiSpace_Anchor(PC_UI_ANCHOR_TOP_RIGHT);
    float right = PcUiFrame_ButtonHint(font, PAD_BUTTON_X, "Menu", PC_UI_WIDTH - PC_UI_EDGE_MARGIN, BAR / 2.0f) - PC_UI_KEY_GROUP_GAP;
    PcUiFrame_ButtonHint(font, PAD_BUTTON_Y, "Item", right, BAR / 2.0f);
    PcUiSpace_Anchor(before);
}

void PcOverlayUi_DrawHost(void) {
    bool stats = (PcSettings_Get()->showFps != 0) != statsToggled;
    if (!stats && !leaving)
        return;
    // Whatever drew before this began the frame's text; the host's begins it only if nothing did
    if (!PcUi_Started() && !PcUi_Begin())
        return;
    PcUi_FrontText(true);
    Font *font = PcStartUi_HostFont();
    if (stats) {
        char text[48];
        SDL_snprintf(text, sizeof(text), "%.0f FPS  %.1f ms", statsRate, statsTime);
        PcUi_Solid(1084, 44, 186, 26, PC_UI_PANEL, 0.85f);
        PcUi_Fill(1084, 44, 3, 26, -0.62f, PC_UI_ACCENT, 1);
        PcUi_AlignedLabel(font, text, 1094, 47, 1264, 70, PC_UI_WHITE, 1.3f, PC_UI_FONT_BOLD, 0);
    }
    if (!leaving)
        return;
    static const char *const answers[LEAVE_ANSWERS] = { "STAY", "TITLE SCREEN", "QUIT" };
    PcGx.battle_ui = true;
    PcUi_BeginControls(&pendingRow, LAYER_LEAVE);
    float scene[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, scene);
    PcUi_Solid(scene[0], scene[1], scene[2] - scene[0], scene[3] - scene[1], PC_UI_PURE_BLACK, 0.62f);
    // In front of everything, the text included, so these are drawn nearer than the text of what is underneath
    // Section 16's window (PcUi_ModalLayout); three answers need 780 across
    const PcUiModal modal = PcUi_ModalLayout(780, 1, LEAVE_ANSWERS);
    PcUi_CutPanel(modal.panel.x, modal.panel.y, modal.panel.width, modal.panel.height, 10, PC_UI_PANEL, 1, PC_UI_ACCENT, 2, -0.63f);
    PcUi_FrontText(true);
    PcUi_BoxLabel(font, "Leave the game?", modal.title, 0, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
    PcUi_BoxLabel(font, "Anything since the last save will be lost.", modal.lines[0], 0, PC_UI_MUTED, PC_UI_TEXT_LABEL);
    for (unsigned i = 0; i < LEAVE_ANSWERS; i++) {
        PcUiRect rect = modal.buttons[i];
        bool chosen = leaveCursor == i;
        PcUi_CutPanel(rect.x, rect.y, rect.width, rect.height, 6, chosen ? PC_UI_ACCENT_DEEP : PC_UI_BUTTON, 1,
                      chosen ? PC_UI_ACCENT_PALE : PC_UI_PANEL_LINE, 2, -0.65f);
        PcUi_Control(PcUi_CutShape(rect, 6), (PcUiAction){ PC_UI_ACTION_ROW, (int)i });
        PcUi_BoxLabel(font, answers[i], rect, 16, PC_UI_WHITE, PC_UI_TEXT_BUTTON);
    }
}

bool PcOverlayUi_HasStarterPrompt(void) {
    const u16 *text;
    Font *font;
    AppTaskMenu *yesNo;
    AppTaskMenuNativeState answers;
    return Current() == LAYER_STARTER && Psel_GetNativeState(&text, &font, &yesNo) && text[0] != 0xffff &&
           (!yesNo || (AppTaskMenu_GetNativeState(yesNo, &answers) && answers.count));
}

// Which of the three the game's own line names, by the Pokémon's name as the game spells it: 0 to 2, or the one
// named last while the line is a question about it. -1 before any was named.
static int starterChoice = -1;
static int StarterChoice(const u16 *text) {
    static const u16 species[3] = { SPECIES_SNIVY, SPECIES_TEPIG, SPECIES_OSHAWOTT };
    static MsgData *names;
    if (!names)
        names = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_SPECIES_NAMES, HEAPID_SYSTEM);
    for (int i = 0; i < 3; i++) {
        u16 name[16];
        GFL_MsgDataLoadRawStr(names, species[i], name, SDL_arraysize(name));
        for (u32 at = 0; text[at] != 0xffff && name[0] != 0xffff; at++) {
            u32 length = 0;
            while (name[length] != 0xffff && text[at + length] == name[length])
                length++;
            if (name[length] == 0xffff)
                return starterChoice = i;
        }
    }
    return starterChoice;
}

// The choice of the first Pokémon: the case fills the screen, and what the lower screen said stands in a panel
// under the three balls, in the colour of the one the cursor is on.
static void DrawStarter(void) {
    static const u16 species[3] = { SPECIES_SNIVY, SPECIES_TEPIG, SPECIES_OSHAWOTT };
    static const u8 types[3] = { TYPE_GRASS, TYPE_FIRE, TYPE_WATER };
    static const u32 accents[3] = { PC_UI_TYPE_GRASS, PC_UI_TYPE_FIRE, PC_UI_TYPE_WATER };
    // Where the three balls rest across the screen, in the middle part that the console showed
    static const float ballX[3] = { 330, 640, 950 };
    const PcUiRect panel = { 64, 552, 1152, 120 };
    const u16 *text;
    Font *font;
    AppTaskMenu *yesNo;
    AppTaskMenuNativeState answers;
    if (!Psel_GetNativeState(&text, &font, &yesNo)) {
        starterChoice = -1;
        return;
    }
    bool asking = yesNo && AppTaskMenu_GetNativeState(yesNo, &answers) && answers.count;
    if (text[0] == 0xffff && !asking)
        return;
    int choice = StarterChoice(text);
    u32 accent = choice >= 0 ? accents[choice] : PC_UI_ACCENT;
    PcUi_CutPanel(panel.x, panel.y, panel.width, panel.height, 10, PC_UI_PANEL, 0.94f, PC_UI_PANEL_LINE, 2, -0.40f);
    PcUi_Fill(panel.x + 2, panel.y + 12, 6, panel.height - 14, -0.42f, accent, 1);
    PcUi_Fill(panel.x + 12, panel.y + 2, panel.width - 24, 2, -0.42f, accent, 1);
    float textLeft = panel.x + 28, textRight = asking ? panel.x + panel.width - 16 - 2 * 168 - 12 - 16
                                                      : panel.x + panel.width - 16;
    if (choice >= 0) {
        static MsgData *names;
        u16 name[16];
        if (!names)
            names = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_SPECIES_NAMES, HEAPID_SYSTEM);
        GFL_MsgDataLoadRawStr(names, species[choice], name, SDL_arraysize(name));
        float scale = PcUi_Style(PC_UI_TEXT_CARD_TITLE)->scale;
        float top = PcUi_RoleLineTop(font, PC_UI_TEXT_CARD_TITLE, scale, panel.y + 36);
        PcUi_RoleText(font, name, textLeft, top, textLeft + 300, top + 16 * scale + 1, PC_UI_WHITE,
                      PC_UI_TEXT_CARD_TITLE);
        float width = PcUi_RoleTextWidth(font, name, PC_UI_TEXT_CARD_TITLE);
        PcUi_TypeBadge(types[choice], 0, 6, textLeft + width + 16, panel.y + 23, 96, 26);
        // Over the ball it belongs to, in its colour: a pointer cut in steps, in place of the console's hand
        if (!asking)
            for (unsigned i = 0; i < 6; i++)
                PcUi_Fill(ballX[choice] - 18 + i * 3, 168 + i * 4, 36 - i * 6, 4, -0.42f, i ? accent : PC_UI_WHITE, 1);
    }
    if (text[0] != 0xffff)
        PcUi_RoleParagraph(font, text, textLeft, panel.y + (choice >= 0 ? 62 : 40), textRight, panel.y + panel.height - 8,
                           choice >= 0 ? PC_UI_MUTED : PC_UI_WHITE, PC_UI_TEXT_BODY);
    for (u32 i = 0; asking && i < answers.count && i < 2; i++) {
        PcUiRect rect = { panel.x + panel.width - 16 - (2 - i) * 168 - (1 - i) * 12 + 0.0f, panel.y + 34, 168, 52 };
        bool chosen = answers.cursor == i;
        PcUi_CutPanel(rect.x, rect.y, rect.width, rect.height, 6, chosen ? PC_UI_ACCENT_DEEP : PC_UI_PANEL_RAISED, 1,
                      chosen ? PC_UI_ACCENT_PALE : PC_UI_PANEL_LINE, 2, -0.43f);
        PcUi_Control(PcUi_CutShape(rect, 6),
                     (PcUiAction){ answers.ready ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, (int)i });
        PcUi_BoxText(font, answers.labels[i], rect, 12, PC_UI_WHITE, PC_UI_TEXT_VALUE);
    }
    // The keys, as the player bound them
    PcMenuSkin_Add(PC_MENU_FOOTER, 0, PC_UI_FOOTER_BAR_TOP, PC_UI_WIDTH, PC_UI_FOOTER_BAR_HEIGHT, 0);
    float hints = PC_UI_FOOTER_HINT_LEFT;
    if (asking) {
        hints = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_A, "Select", hints, PC_UI_FOOTER_HINT_CENTER) + PC_UI_KEY_GROUP_GAP;
        PcUiFrame_ButtonHintAt(font, PAD_BUTTON_B, "Cancel", hints, PC_UI_FOOTER_HINT_CENTER);
    } else {
        hints = PcUiFrame_SidewaysHintAt(font, "Choose", hints, PC_UI_FOOTER_HINT_CENTER) + PC_UI_KEY_GROUP_GAP;
        PcUiFrame_ButtonHintAt(font, PAD_BUTTON_A, "Select", hints, PC_UI_FOOTER_HINT_CENTER);
    }
}

static void DrawCGear(void) {
    FieldMsgBG *printer = Field_GetMsgBGSys(GSYS_GetField(g_GameSystem));
    Font *font = printer ? MsgBGPrinter_GetFont(printer) : NULL;
    bool on = GSYS_IsCGearOn(g_GameSystem);
    RTCDate date;
    RTCTime time;
    char clock[16];
    RTC_GetCachedDateTime(&date, &time);
    SDL_snprintf(clock, sizeof(clock), "%02u:%02u", time.hour, time.minute);

    const int x = PC_UI_WIDTH - 464, y = 40;
    PcMenuSkin_Add(PC_MENU_CGEAR, x, y, 440, 450, 0);
    PcUi_RoleLabel(font, "C-GEAR", x + 76, y + 16, x + 191, y + 56, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
    PcUi_RoleCenteredLabel(font, clock, x + 241, y + 16, x + 425, y + 54, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
    PcUi_RoleCenteredLabel(font, "POWER", x + 170, y + 197, x + 270, y + 225, PC_UI_MUTED, PC_UI_TEXT_LABEL);
    PcUi_RoleCenteredLabel(font, on ? "ON" : "OFF", x + 170, y + 233, x + 270, y + 268,
                           on ? PC_UI_CYAN : PC_UI_MUTED, PC_UI_TEXT_VALUE);

    // Communication services are unavailable on this host. Only Close is interactive.
    static const char *const labels[] = { "IR", "WIRELESS", "RADAR", "ONLINE" };
    for (unsigned i = 0; i < SDL_arraysize(labels); i++) {
        int cx = x + (i % 2 ? 346 : 94);
        int top = y + (i < 2 ? 154 : 306);
        PcUi_RoleCenteredLabel(font, labels[i], cx - 34, top, cx + 34, top + 28, PC_UI_MUTED, PC_UI_TEXT_LABEL);
    }
    PcUi_RoleLabel(font, "Wireless unavailable", x + 20, y + 407, x + 280, y + 441, PC_UI_MUTED, PC_UI_TEXT_LABEL);
    PcUi_CenteredButtonLabel(font, "Close", (PcUiRect){ x + 290, y + 398, 125, 38 }, false, true,
                             (PcUiAction){ PC_UI_ACTION_CUSTOM, 0 });
}

// Overworld speech (pc/UI_DESIGN.md, section 14). The words are the game's own: it goes on printing them into its
// window's bitmap, a letter at a time, scrolling and clearing as it always did, and that bitmap is what stands in the
// port's window, at the size of the dialogue role. The window is the port's: x = 112, 1056 wide, 24 above the bottom,
// at least 120 high, padding 24 across and 16 down, a border of 3 and an inner edge of 2, corners cut by 12, and a
// pointer on its upper edge under whoever speaks.
enum { SPEECH_LEFT = 112, SPEECH_WIDTH = 1056, SPEECH_BOTTOM_GAP = 24, SPEECH_MIN_HEIGHT = 156, SPEECH_PAD_X = 40, SPEECH_PAD_Y = 24, SPEECH_CUT = 16 };
// What is to be said: the talk windows that are open, then the system windows that are printing
typedef struct {
    PrintStream *stream;
    BmpWin *window;
    GFLBitmap *bitmap;
    bool system, hasTarget, open;
    // The point of the field the game attached the balloon to
    const VecFx32 *target;
    // A sign's page: where its words start and end, how far out of sight it is (0 in place, 1 hidden)
    bool sign, waitingPage;
    const u16 *from, *to;
    float slide;
} Speech;
static u32 Speeches(Speech *out, u32 max) {
    u32 count = 0;
    if (GCTX_ProcMgrCurrentFunctions() != &FIELDMAP_PROC_FUNCS)
        return 0;
    for (u32 i = 0; i < 32 && count < max; i++) {
        TalkMsgWinNativeState state;
        if (TalkMsgWin_GetNativeState(i, &state))
            out[count++] = (Speech){ .stream = state.stream, .bitmap = state.bitmap, .hasTarget = state.hasTarget != 0 && state.target,
                                     .open = state.opening >= 8, .target = state.target };
    }
    PrintStream *streams[4];
    BmpWin *windows[4];
    u32 systems = MsgBGPrinter_GetNativeSysWins(streams, windows, 4);
    for (u32 i = 0; i < systems && count < max; i++)
        out[count++] = (Speech){ .stream = streams[i], .window = windows[i], .system = true, .open = true };
    // A sign: two lines of its text a page, printed at once
    SignMsgWinNativeState sign;
    if (count < max && MsgBGPrinter_GetNativeSign(&sign)) {
        Speech say = { .window = sign.window, .system = true, .sign = true, .open = sign.text != NULL, .waitingPage = sign.waiting != 0,
                       .slide = (float)sign.scroll / (float)sign.hiddenScroll };
        const u16 *p = sign.text;
        for (u32 line = 0; p && *p != 0xffff && line < sign.firstLine + 2; p++) {
            if (line == sign.firstLine && !say.from)
                say.from = p;
            if (*p == 0xfffe)
                line++;
            say.to = p + 1;
        }
        if (!say.from)
            say.from = say.to;
        out[count++] = say;
    }
    return count;
}
static bool SpeechShown(void) {
    Speech speech[4];
    return Speeches(speech, 4) != 0;
}

// The words now in a stream's window, without its commands, on one line: the port breaks the lines itself
static u32 SpeechWords(const u16 *from, const u16 *to, u16 *out, u8 *tint, u32 max, bool keepLines) {
    u32 length = 0;
    u8 colour = 0;
    const u16 command = GFL_StrCmdGetIdentChar();
    for (const u16 *p = from; p < to && *p != 0xffff && length + 1 < max;) {
        if (*p == command) {
            // The colour command: its number, or the window's own ink again (0, or 0xff)
            if (GFL_StrCmdGetCommandCategory(p) == STRCMD_CATEGORY_COLOR && GFL_StrCmdGetCommandIndex(p) == 0) {
                u16 wanted = GFL_WordSetGetCommandParameter(p, 0);
                colour = wanted >= 0xff ? 0 : (u8)wanted;
            }
            p = GFL_StrCmdSkipCommand(p);
            continue;
        }
        if (*p == 0xfffe && keepLines) {
            // A sign's lines are its own: the break is kept
            tint[length] = colour;
            out[length++] = 0xfffe;
        } else if (*p == 0xfffe) {
            if (length && out[length - 1] != ' ') {
                tint[length] = colour;
                out[length++] = ' ';
            }
        } else {
            tint[length] = colour;
            out[length++] = *p;
        }
        p++;
    }
    out[length] = 0xffff;
    return length;
}

static float SpeechSpan(Font *font, u16 *words, u32 from, u32 to) {
    return PcDialogueText_Width(font, words + from, to - from);
}

// Breaks words into lines no wider than width, by measured widths: at spaces, and inside a word only when the word
// alone is wider than a line. Each line is where it starts and how long it is; returns how many lines
enum { SPEECH_LINES = 8, SPEECH_SHOWN = 3 };
typedef struct {
    u32 start, length;
} SpeechLine;
static u32 SpeechWrap(Font *font, u16 *words, u32 length, float width, SpeechLine lines[SPEECH_LINES]) {
    u32 count = 0, start = 0;
    while (start < length && count < SPEECH_LINES) {
        u32 end = start, next = length;
        bool found = false;
        for (u32 i = start; i <= length; i++) {
            if (i != length && words[i] != ' ' && words[i] != 0xfffe)
                continue;
            if (SpeechSpan(font, words, start, i) > width)
                break;
            end = i;
            next = i + 1;
            found = true;
            if (i != length && words[i] == 0xfffe)
                break;
        }
        if (!found) {
            // One word wider than the line: as many of its characters as fit, at least one
            end = start + 1;
            while (end < length && words[end] != ' ' && words[end] != 0xfffe && SpeechSpan(font, words, start, end + 1) <= width)
                end++;
            next = end < length && (words[end] == ' ' || words[end] == 0xfffe) ? end + 1 : end;
        }
        lines[count++] = (SpeechLine){ start, end - start };
        start = next;
    }
    return count;
}

// The words of a colour command keep their colour, letter and shadow: red, blue and green as pairs for the pale
// window; on the dark system panel light letters over its one shadow. A number the game's messages do not use takes
// the accent
static void SpeechInk(u8 colour, bool system, u32 *ink, u32 *shadow) {
    static const u32 pale[][2] = { { PC_UI_DIALOGUE_INK, PC_UI_DIALOGUE_SHADOW },
                                   { PC_UI_SPEECH_RED, PC_UI_SPEECH_RED_SHADOW },
                                   { PC_UI_SPEECH_BLUE, PC_UI_SPEECH_BLUE_SHADOW },
                                   { PC_UI_SPEECH_GREEN, PC_UI_SPEECH_GREEN_SHADOW } };
    static const u32 dark[] = { PC_UI_SYSTEM_INK, PC_UI_SYSTEM_RED, PC_UI_SYSTEM_BLUE, PC_UI_SYSTEM_GREEN };
    if (colour > 3) {
        *ink = PC_UI_ACCENT;
        *shadow = system ? PC_UI_SYSTEM_SHADOW : PC_UI_DIALOGUE_SHADOW;
    } else {
        *ink = system ? dark[colour] : pale[colour][0];
        *shadow = system ? PC_UI_SYSTEM_SHADOW : pale[colour][1];
    }
}

// One line, a run of one colour at a time, from the top left of its glyphs' cells
static void SpeechLineText(Font *font, u16 *words, const u8 *tint, SpeechLine line, float x, float y, bool system) {
    u32 at = line.start, end = line.start + line.length;
    while (at < end) {
        u32 stop = at + 1, ink, shadow;
        while (stop < end && tint[stop] == tint[at])
            stop++;
        SpeechInk(tint[at], system, &ink, &shadow);
        PcDialogueText_Draw(font, words + at, stop - at, x, y, ink, shadow, -0.6f);
        x += PcDialogueText_Width(font, words + at, stop - at);
        at = stop;
    }
}

// Where the one who speaks stands across the group's logical space. The game attaches its balloon to a point beside
// the speaker, chosen by the column of the screen they stand in; the pointer goes to the speaker: the actor nearest
// that point, through the field's camera and projection as they are this frame, the port's widening of the
// projection and the scene's rectangle, to the group's own units. Nothing here knows a screen size.
static bool SpeakerPoint(const VecFx32 *attached, float *x, float *y) {
    Field *field = GSYS_GetField(g_GameSystem);
    FieldCamera *fieldCamera = field ? Field_GetCameraSystem(field) : NULL;
    MMSys *actors = field ? Field_GetActorSystem(field) : NULL;
    if (!fieldCamera || !actors || !attached)
        return false;
    VecFx32 place = *attached, at;
    fx32 nearest = FX32_CONST(40);
    FieldActor *actor = NULL;
    u32 index = 0;
    while (NextActor(actors, &actor, &index)) {
        CopyActorWPos(actor, &at);
        fx32 dx = at.x - attached->x, dz = at.z - attached->z, dy = at.y - attached->y;
        fx32 far = (dx < 0 ? -dx : dx) + (dz < 0 ? -dz : dz) + (dy < 0 ? -dy : dy) / 4;
        if (far < nearest) {
            nearest = far;
            place = at;
        }
    }
    GFL_G3DCameraFlush(FieldCamera_GetG3DCamera(fieldCamera));
    float camera[12], projection[16], clip, clipY;
    for (int i = 0; i < 12; i++)
        camera[i] = NNS_G3dGlb.cameraMtx.m[i / 3][i % 3] / 4096.0f;
    for (int i = 0; i < 16; i++)
        projection[i] = NNS_G3dGlb.projMtx.m[i / 4][i % 4] / 4096.0f;
    const float world[3] = { place.x / 4096.0f, place.y / 4096.0f, place.z / 4096.0f };
    // The speaker's own middle, where they stand on the ground: the tail ends at their feet and covers none of them
    if (!PcSpeakerPoint_Clip(camera, projection, world, &clip, &clipY))
        return false;
    const PcUiSpace *space = PcUiSpace_Get();
    PcUiSpace_ToLogical(space, PcUiSpace_Current(), PcSpeakerPoint_Pixel(clip, space->scene, PcGx.projection_scale_x),
                        PcSpeakerPoint_PixelY(clipY, space->scene, PcGx.projection_scale_y), x, y);
    return true;
}

static void DrawSpeech(void) {
    static u16 words[4][600];
    static u8 tint[4][600];
    Speech speech[4];
    u32 count = Speeches(speech, 4);
    FieldMsgBG *printer = Field_GetMsgBGSys(GSYS_GetField(g_GameSystem));
    Font *font = printer ? MsgBGPrinter_GetFont(printer) : NULL;
    if (!font)
        return;
    const float pitch = PC_DIALOGUE_PITCH;
    float capTop, capBottom;
    PcDialogueText_Capital(font, &capTop, &capBottom);
    PcUiAnchor before = PcUiSpace_Anchor(PC_UI_ANCHOR_BOTTOM);
    // The window never passes what the group can show: at 125 % the frame is narrower than 1056 and its margins
    float bounds[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_BOTTOM, bounds);
    const float width = SDL_min((float)SPEECH_WIDTH, bounds[2] - bounds[0] - 2 * PC_UI_SPACE_LG);
    const float left = (bounds[0] + bounds[2] - width) / 2;
    float bottom = PC_UI_HEIGHT - SPEECH_BOTTOM_GAP;
    speechTop = PC_UI_HEIGHT;
    for (u32 i = 0; i < count; i++) {
        const Speech *say = &speech[i];
        // The game's own picture of the window is kept off its screen
        if (say->window) {
            u8 bg = BmpWin_GetBGIndex(say->window);
            int y = SDL_max(BmpWin_GetPosY(say->window) - 2, 0), rows = SDL_min(BmpWin_GetSizeY(say->window) + 4, 24 - y);
            GFL_BGSysFillScrArea(bg, 0, 0, (u8)y, 32, (u8)rows, 0);
            GFL_BGSysLoadScr(bg);
        }
        SpeechLine lines[SPEECH_LINES];
        u32 lineCount = 0;
        bool waiting = false;
        const u16 *from = say->from, *to = say->to;
        waiting = say->waitingPage;
        if (say->stream) {
            PrintStreamNativeState state;
            PrintStream_GetNativeState(say->stream, &state);
            waiting = state.state == PRINT_STREAM_PAUSED;
            from = state.page, to = state.cursor;
        }
        if (from) {
            u32 length = SpeechWords(from, to, words[i], tint[i], SDL_arraysize(words[i]), say->sign);
            lineCount = SpeechWrap(font, words[i], length, width - 2 * SPEECH_PAD_X, lines);
        }
        // As tall as its lines need, the last three of them when there are more
        u32 first = lineCount > SPEECH_SHOWN ? lineCount - SPEECH_SHOWN : 0, shown = lineCount - first;
        const float height = SDL_max((float)SPEECH_MIN_HEIGHT, SDL_max(shown, 2u) * pitch + 2 * SPEECH_PAD_Y);
        // The block of lines (two at least, so that a first line does not move when a second is printed): from the
        // first line's capitals to the last line's foot, centred in the window
        const float capHeight = (capBottom - capTop) * PC_DIALOGUE_SCALE;
        const float blockTop = (height - ((SDL_max(shown, 2u) - 1) * pitch + capHeight)) / 2;
        // A sign slides up from under the frame as the game's did
        const float y = bottom - height + say->slide * (height + SPEECH_BOTTOM_GAP + PC_UI_SPACE_LG);
        if (say->sign)
            PcUi_Fill(left + 6, y + 10, 5, height - 20, -0.46f, PC_UI_ACCENT, 1);
        if (say->system) {
            // System text: a dark panel
            PcUi_CutPanel(left, y, width, height, SPEECH_CUT, PC_UI_PANEL_LINE, 1, PC_UI_BORDER, 3, -0.44f);
            PcUi_CutPanel(left + 3, y + 3, width - 6, height - 6, SPEECH_CUT - 2, PC_UI_PANEL, 1, PC_UI_PANEL_LINE, 2, -0.45f);
        } else {
            PcUi_CutPanel(left, y, width, height, SPEECH_CUT, PC_UI_SPEECH_EDGE, 1, PC_UI_SPEECH_BORDER, 3, -0.44f);
            PcUi_CutPanel(left + 3, y + 3, width - 6, height - 6, SPEECH_CUT - 2, PC_UI_SPEECH_PAPER, 1, PC_UI_SPEECH_EDGE, 2, -0.45f);
        }
        // The pointer: under the speaker, kept inside the window's straight edge; the field's 4:3 picture is the
        // middle 960 of the frame
        float speakerX, speakerY;
        if (say->hasTarget && SpeakerPoint(say->target, &speakerX, &speakerY)) {
            // The tail, as the game draws it: a triangle from a base 16 of the game's pixels wide, 64 in from the
            // window's end on the speaker's side, to the speaker; here in rows of 4, of the window's border (3), edge
            // (2) and paper, the outline as thick across the slant as on the window. Its tip is the speaker's middle,
            // 8 under where they stand, never lower than 16 over the window. At its base its
            // paper and edge take the place of the window's top line, so that no line crosses it.
            const float baseWidth = 16 * PC_DIALOGUE_SCALE;
            float tip, base;
            PcSpeakerPoint_Tail(speakerX, left, width, 64 * PC_DIALOGUE_SCALE, baseWidth, bounds[0], bounds[2], &tip, &base);
            const float tipY = SDL_clamp(speakerY + 8, bounds[1] + 8, y - 16), rise = y - tipY;
            const float leftLean = (tip - (base - baseWidth / 2)) / rise, rightLean = (tip - (base + baseWidth / 2)) / rise;
            const float leftBorder = 3 * SDL_sqrtf(1 + leftLean * leftLean), rightBorder = 3 * SDL_sqrtf(1 + rightLean * rightLean);
            const float leftEdge = 2 * SDL_sqrtf(1 + leftLean * leftLean), rightEdge = 2 * SDL_sqrtf(1 + rightLean * rightLean);
            for (float row = y - 4; row > tipY - 8; row -= 4) {
                float from, to;
                if (!PcSpeakerPoint_TailRow(base, baseWidth, y, tip, tipY, SDL_max(row + 2, tipY), &from, &to))
                    continue;
                PcUi_Fill(from, row, to - from, 4, -0.46f, PC_UI_SPEECH_BORDER, 1);
                if (to - from > leftBorder + rightBorder)
                    PcUi_Fill(from + leftBorder, row, to - from - leftBorder - rightBorder, 4, -0.465f, PC_UI_SPEECH_EDGE, 1);
                if (to - from > leftBorder + rightBorder + leftEdge + rightEdge)
                    PcUi_Fill(from + leftBorder + leftEdge, row, to - from - leftBorder - rightBorder - leftEdge - rightEdge, 4, -0.47f,
                              PC_UI_SPEECH_PAPER, 1);
            }
            PcUi_Fill(base - baseWidth / 2 + leftBorder, y, baseWidth - leftBorder - rightBorder, 3, -0.465f, PC_UI_SPEECH_EDGE, 1);
            PcUi_Fill(base - baseWidth / 2 + leftBorder + leftEdge, y, baseWidth - leftBorder - rightBorder - leftEdge - rightEdge, 5, -0.47f,
                      PC_UI_SPEECH_PAPER, 1);
            // The diagnostic view (POKEBW2_UI_DEBUG_SPEAKER): a line down the speaker's projected middle, a mark on
            // the tip, and how far apart they are
            if (SDL_getenv("POKEBW2_UI_DEBUG_SPEAKER")) {
                static float logged = -1e9f;
                char text[64];
                PcUi_Fill(speakerX - 0.5f, bounds[1], 1, y - bounds[1], -0.69f, PC_UI_DEBUG_HIT, 1);
                PcUi_Fill(tip - 6, tipY, 12, 1, -0.69f, PC_UI_DEBUG_TEXT, 1);
                PcUi_Fill(tip - 0.5f, tipY - 6, 1, 12, -0.69f, PC_UI_DEBUG_TEXT, 1);
                SDL_snprintf(text, sizeof(text), "speaker %.1f  tip %.1f  error %.1f", speakerX, tip, tip - speakerX);
                PcUi_LineLabel(font, text, left + 8, y - 70, left + width, PC_UI_DEBUG_FOOTER, PC_UI_TEXT_CAPTION);
                if (SDL_fabsf(speakerX - logged) > 0.05f) {
                    SDL_Log("Speaker check: speaker %.2f tip %.2f base %.2f error %.2f", speakerX, tip, base, tip - speakerX);
                    logged = speakerX;
                }
            }
        }
        const float textTop = y + blockTop - capTop * PC_DIALOGUE_SCALE;
        for (u32 line = 0; say->open && line < shown; line++)
            SpeechLineText(font, words[i], tint[i], lines[first + line], left + SPEECH_PAD_X, textTop + line * pitch, say->system);
        // Waiting for the confirming key: a mark at the lower right, which blinks
        if (waiting && PcUi_Blink(500))
            for (int step = 0; step < 4; step++)
                PcUi_Fill(left + width - SPEECH_PAD_X - 4 + step * 4, y + height - SPEECH_PAD_Y - 4 + step * 4, 28 - step * 8, 4, -0.47f,
                          say->system ? PC_UI_ACCENT : PC_UI_DIALOGUE_INK, 1);
        // A click on the window is the confirming key, as a tap on it was
        PcUi_Control(PcUi_CutShape((PcUiRect){ left, y, width, height }, SPEECH_CUT), (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
        speechTop = y;
        bottom = y - PC_UI_SPACE_SM;
    }
    PcUiSpace_Anchor(before);
}

// A choice's row is one line of dialogue high; its words start 40 in, after the mark
enum { CHOICE_ROW = 60, CHOICE_LEFT = 40 };
static u32 ChoiceLength(const u16 *text) {
    u32 length = 0;
    while (text[length] != 0xffff)
        length++;
    return length;
}

// The choices (section 14): 240 to 400 wide by their longest answer, rows of 48, padding 16 across and 8 down, at
// the speech window's right end and 16 over it (16 from the frame's bottom where there is none). The row in hand is
// pale, with dark words, a leading mark and a clear border.
static void DrawChoices(void) {
    const u16 *labels[16];
    BOOL isLabel[16];
    Font *font = NULL;
    int count = SDL_min(choiceCount, 16);
    float longest = 0;
    for (int i = 0; i < count; i++) {
        labels[i] = BmpMenuList_GetNativeOption(i, &isLabel[i], &font);
        if (labels[i] && font)
            longest = SDL_max(longest, PcDialogueText_Width(font, labels[i], ChoiceLength(labels[i])));
    }
    if (!font || !count)
        return;
    BmpMenuList_HideNative();
    PcUiAnchor before = PcUiSpace_Anchor(PC_UI_ANCHOR_BOTTOM);
    // Inside what the group shows at this interface scale, whether or not a speech window stands under it: across,
    // within the speech window's span; down, from 16 under the field's bar to 16 over the speech window (or the
    // frame's bottom). The rows that do not fit are reached by moving: the row in hand is always among those shown.
    float bounds[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_BOTTOM, bounds);
    const float span = SDL_min((float)SPEECH_WIDTH, bounds[2] - bounds[0] - 2 * PC_UI_SPACE_LG);
    const float bottom = SDL_min(speechTop, (float)PC_UI_HEIGHT) - PC_UI_SPACE_LG;
    const float top = bounds[1] + 36 + PC_UI_SPACE_LG;
    int fit = (int)((bottom - top - 2 * PC_UI_SPACE_SM) / CHOICE_ROW);
    fit = SDL_clamp(fit, 1, count);
    static int first;
    if (choiceCursor < first)
        first = choiceCursor;
    if (choiceCursor >= first + fit)
        first = choiceCursor - fit + 1;
    first = SDL_clamp(first, 0, count - fit);
    // As wide as the longest answer shown needs: the mark's 28, the answer, 24 after it; never wider than the span
    const float width = SDL_clamp(longest + CHOICE_LEFT + 24 + 12, 240.0f, SDL_min(640.0f, span)), height = fit * (float)CHOICE_ROW + 2 * PC_UI_SPACE_SM;
    float capTop, capBottom;
    PcDialogueText_Capital(font, &capTop, &capBottom);
    const float x = (bounds[0] + bounds[2] + span) / 2 - width;
    const float y = bottom - height;
    PcUi_CutPanel(x, y, width, height, SPEECH_CUT, PC_UI_SPEECH_EDGE, 1, PC_UI_SPEECH_BORDER, 3, -0.44f);
    PcUi_CutPanel(x + 3, y + 3, width - 6, height - 6, SPEECH_CUT - 2, PC_UI_SPEECH_PAPER, 1, PC_UI_SPEECH_EDGE, 2, -0.45f);
    for (int k = 0; k < fit; k++) {
        int i = first + k;
        const PcUiRect row = { x + 6, y + PC_UI_SPACE_SM + k * (float)CHOICE_ROW, width - 12, CHOICE_ROW };
        bool selected = i == choiceCursor;
        if (selected) {
            PcUi_CutPanel(row.x, row.y + 2, row.width, row.height - 4, 6, PC_UI_ACCENT_PALE, 1, PC_UI_ACCENT_DEEP, 2, -0.46f);
            PcUi_Fill(row.x + 8, row.y + 14, 6, row.height - 28, -0.47f, PC_UI_ACCENT_DEEP, 1);
        }
        // Left-aligned after the mark, its capitals centred in the row; words longer than the widest row are cut
        // and end in three dots, at their full size
        if (labels[i]) {
            static u16 cut[96];
            const u16 *words = labels[i];
            u32 length = ChoiceLength(words);
            const float room = row.width - (CHOICE_LEFT - 6) - 24;
            if (PcDialogueText_Width(font, words, length) > room) {
                length = SDL_min(length, (u32)SDL_arraysize(cut) - 4);
                SDL_memcpy(cut, words, length * sizeof(u16));
                do {
                    length--;
                    cut[length] = cut[length + 1] = cut[length + 2] = '.';
                } while (length > 1 && PcDialogueText_Width(font, cut, length + 3) > room);
                words = cut;
                length += 3;
            }
            const float capHeight = (capBottom - capTop) * PC_DIALOGUE_SCALE;
            PcDialogueText_Draw(font, words, length, x + CHOICE_LEFT, row.y + (row.height - capHeight) / 2 - capTop * PC_DIALOGUE_SCALE,
                                isLabel[i] ? PC_UI_DIALOGUE_MUTED : PC_UI_DIALOGUE_INK,
                                isLabel[i] ? PC_UI_DIALOGUE_MUTED_SHADOW : PC_UI_DIALOGUE_SHADOW, -0.6f);
        }
        if (!isLabel[i])
            PcUi_Control(PcUi_CutShape(row, 6), (PcUiAction){ PC_UI_ACTION_ROW, i });
    }
    // More above or below, in the port's rows or in the game's own list: a mark at that edge
    int gameTop = 0, gameTotal = count;
    BmpMenuList_GetNativeScroll(&gameTop, &gameTotal);
    for (int end = 0; end < 2; end++)
        if (end ? first + fit < count || gameTop + count < gameTotal : first > 0 || gameTop > 0)
            for (int step = 0; step < 3; step++)
                PcUi_Fill(x + width / 2 - 9 + step * 3, end ? y + height - 9 + step * 2 - 4 : y + 9 - step * 2, 18 - step * 6, 2, -0.47f,
                          PC_UI_ACCENT_DEEP, 1);
    PcUiSpace_Anchor(before);
}

bool PcOverlayUi_Draw(void) {
    if (cgearOpen && !PcOverlayUi_CGearRunning())
        cgearOpen = false;
    // Asked once a tick: the list counts the asking down from its last frame of input
    u8 bg;
    int row[4];
    int stride;
    choiceShown = BmpMenuList_GetNativeCursor(&bg, row) && bg < 4 &&
                  BmpMenuList_GetNativeRows(&choiceCursor, &choiceCount, &stride);
    if (choiceShown) {
        choiceRow = (PcUiRect){ 160 + row[0] * 3.75f, row[1] * 3.75f, row[2] * 3.75f, row[3] * 3.75f };
        choiceStride = stride * 3.75f;
    }
    shopOpen = ScrcmdShop_GetNativeState(&shop);
    Overlay overlay = Current();
    bool speech = (overlay == LAYER_NONE || overlay == LAYER_BAR || overlay == LAYER_CHOICE) && SpeechShown();
    if ((overlay == LAYER_NONE && !speech) || !PcUi_Begin())
        return false;
    PcGx.battle_ui = true; // drawn over the scene, which stays
    PcUi_BeginControls(&pendingRow, overlay);
    speechTop = PC_UI_HEIGHT;
    if (speech)
        DrawSpeech();
    if (overlay == LAYER_NONE)
        return false;
    if (overlay == LAYER_FIELD_MENU)
        DrawFieldMenu();
    else if (overlay == LAYER_STARTER)
        DrawStarter();
    else if (overlay == LAYER_CGEAR)
        DrawCGear();
    else if (overlay == LAYER_SHOP)
        DrawShop();
    else if (overlay == LAYER_BAR) {
        DrawBar();
        // The bar is only a strip of the field's own frame, which goes on being drawn as it was
        return false;
    } else {
        DrawChoices();
    }
    return true;
}
