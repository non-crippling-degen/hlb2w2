#include "overlay_ui.h"
#include "app/psel.h"
#include "field/field.h"
#include "field/field_menu.h"
#include "field/field_msgbg.h"
#include "field/subscreen.h"
#include "gfl/key.h"
#include "gfl/proc.h"
#include "gfl/rtc_cache.h"
#include "gx_backend.h"
#include "party_view.h"
#include "settings.h"
#include "system/game_data.h"
#include "ui_frame.h"
#include "system/app_taskmenu.h"
#include "system/bmp_menulist.h"
#include "system/game_system.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_widgets.h"

typedef enum { LAYER_NONE, LAYER_FIELD_MENU, LAYER_STARTER, LAYER_CGEAR, LAYER_CHOICE } Overlay;
static Uint16 pendingKeys;
static int pendingRow = -1;
static bool cgearOpen;
// The row a list of choices has its cursor on, where the field's 4:3 screen puts it on the wide one
static PcUiRect choiceRow;
static bool choiceShown;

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
    if (process == &FIELDMAP_PROC_FUNCS && choiceShown)
        return LAYER_CHOICE;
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

Uint16 PcOverlayUi_FilterKeys(Uint16 keys) {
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
    Overlay overlay = Current();
    if (overlay == LAYER_NONE || event->type != SDL_EVENT_MOUSE_BUTTON_DOWN ||
        event->button.button != SDL_BUTTON_LEFT)
        return false;
    PcUiAction action = PcUi_PointerAction(video, event, &pendingRow, overlay);
    if (overlay == LAYER_CGEAR) {
        if (action.kind == PC_UI_ACTION_CUSTOM)
            cgearOpen = false;
        return action.kind == PC_UI_ACTION_CUSTOM;
    }
    if (action.kind == PC_UI_ACTION_ROW)
        pendingRow = action.value;
    else if (action.kind == PC_UI_ACTION_KEY)
        pendingKeys |= action.value;
    return true;
}

static void Button(Font *font, const u16 *text, PcUiRect rect, bool selected, PcUiAction action) {
    PcUi_SkinControl(PC_MENU_BUTTON, rect, selected, action);
    PcUi_RoleCenteredText(font, text, rect.x + 12, rect.y + (rect.height - 32) / 2, rect.x + rect.width - 12,
                          rect.y + rect.height, PC_UI_WHITE, PC_UI_TEXT_VALUE);
}

// A box of text, as tall as its lines need
static void TextBox(Font *font, const u16 *text, PcUiRect rect) {
    PcMenuSkin_Add(PC_BATTLE_ACTION, rect.x, rect.y, rect.width, rect.height, 0);
    PcUi_RoleParagraph(font, text, rect.x + 20, rect.y + 12, rect.x + rect.width - 20, rect.y + rect.height - 8,
                       PC_UI_WHITE, PC_UI_TEXT_VALUE);
}

static void DrawFieldMenu(void) {
    FieldMenuNativeState menu;
    if (!FieldMenu_GetNativeState(&menu))
        return;
    PcMenuSkin_Add(PC_MENU_FIELD_SHADE, 0, 0, PC_UI_WIDTH, PC_UI_HEIGHT, 0);
    float y = 54;
    for (u32 slot = 0; slot < 6; slot++) {
        if (menu.items[slot] == FIELD_MENU_ITEM_NONE)
            continue;
        int extension = menu.cursor == slot ? 18 : 0;
        PcUiRect rect = { 916 - extension, y, 346 + extension, 88 };
        PcUi_SkinControl(PC_MENU_FIELD_COMMAND, rect, menu.cursor == slot,
                         (PcUiAction){ PC_UI_ACTION_ROW, (int)slot });
        int item = menu.items[slot];
        if (item == FIELD_MENU_ITEM_POKEMON && g_GameSystem) {
            GameData *data = GSYS_GetGameData(g_GameSystem);
            PokeParty *party = data ? GameData_GetParty(data) : NULL;
            if (party)
                PcPartyView_DrawPreview(menu.font, party);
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
            PcMenuSkin_Add(shared ? PC_BATTLE_ICON : PC_MENU_FIELD_ICON, rect.x + 16, rect.y + 16, 56, 56, index);
        }
        PcUi_RoleText(menu.font, menu.names[slot], rect.x + (icon ? 92 : 28), y + 27, 1215, y + 75, PC_UI_WHITE,
                      PC_UI_TEXT_CARD_TITLE);
        y += 98;
    }
    float right = PcUiFrame_DirectionHint(menu.font, "Move", 440, 699) - PC_UI_KEY_GROUP_GAP;
    right = PcUiFrame_KeyHint(menu.font, "Z", "Open", right, 699, 28, PAD_BUTTON_A) - PC_UI_KEY_GROUP_GAP;
    PcUiFrame_KeyHint(menu.font, "X", "Close", right, 699, 28, PAD_BUTTON_B);
}

bool PcOverlayUi_HasStarterPrompt(void) {
    const u16 *text;
    Font *font;
    AppTaskMenu *yesNo;
    AppTaskMenuNativeState answers;
    return Current() == LAYER_STARTER && Psel_GetNativeState(&text, &font, &yesNo) && text[0] != 0xffff &&
           (!yesNo || (AppTaskMenu_GetNativeState(yesNo, &answers) && answers.count));
}

static void DrawStarter(void) {
    const u16 *text;
    Font *font;
    AppTaskMenu *yesNo;
    AppTaskMenuNativeState answers;
    if (!Psel_GetNativeState(&text, &font, &yesNo))
        return;
    if (text[0] != 0xffff)
        TextBox(font, text, (PcUiRect){ 792, 414, 464, 108 });
    if (!yesNo || !AppTaskMenu_GetNativeState(yesNo, &answers))
        return;
    for (u32 i = 0; i < answers.count; i++)
        Button(font, answers.labels[i], (PcUiRect){ 792, 530 + i * 58, 464, 50 }, answers.cursor == i,
               (PcUiAction){ answers.ready ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, (int)i });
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

bool PcOverlayUi_Draw(void) {
    if (cgearOpen && !PcOverlayUi_CGearRunning())
        cgearOpen = false;
    // Asked once a tick: the list counts the asking down from its last frame of input
    u8 bg;
    int row[4];
    choiceShown = BmpMenuList_GetNativeCursor(&bg, row) && bg < 4;
    if (choiceShown)
        choiceRow = (PcUiRect){ 160 + row[0] * 3.75f, row[1] * 3.75f, row[2] * 3.75f, row[3] * 3.75f };
    Overlay overlay = Current();
    if (overlay == LAYER_NONE || !PcUi_Begin())
        return false;
    PcGx.battle_ui = true; // drawn over the scene, which stays
    PcUi_BeginControls(&pendingRow, overlay);
    if (overlay == LAYER_FIELD_MENU)
        DrawFieldMenu();
    else if (overlay == LAYER_STARTER)
        DrawStarter();
    else if (overlay == LAYER_CGEAR)
        DrawCGear();
    else {
        // The chosen row: a pale wash over it, which leaves its text dark, inside a strong line
        PcUiRect r = { choiceRow.x - 6, choiceRow.y - 4, choiceRow.width + 12, choiceRow.height + 10 };
        PcUi_Solid(r.x, r.y, r.width, r.height, 0x35c8ee, 0.28f);
        PcUi_Solid(r.x, r.y, r.width, 4, 0x0fa9d8, 1);
        PcUi_Solid(r.x, r.y + r.height - 4, r.width, 4, 0x0fa9d8, 1);
        PcUi_Solid(r.x, r.y, 4, r.height, 0x0fa9d8, 1);
        PcUi_Solid(r.x + r.width - 4, r.y, 4, r.height, 0x0fa9d8, 1);
    }
    return true;
}
