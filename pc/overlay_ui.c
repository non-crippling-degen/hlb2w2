#include "overlay_ui.h"
#include "app/name_entry.h"
#include "app/psel.h"
#include "field/field_menu.h"
#include "gfl/key.h"
#include "gfl/proc.h"
#include "gx_backend.h"
#include "system/app_taskmenu.h"
#include "system/game_system.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_widgets.h"

typedef enum { LAYER_NONE, LAYER_FIELD_MENU, LAYER_NAMING, LAYER_STARTER } Overlay;
static Uint16 pendingKeys;
static int pendingRow = -1;

static Overlay Current(void) {
    const GameProcFunctions *process = GCTX_ProcMgrCurrentFunctions();
    if (process == &FIELDMAP_PROC_FUNCS && FieldMenu_IsOpenNative())
        return LAYER_FIELD_MENU;
    if (process == &NAME_ENTRY_PROC_FUNCTIONS)
        return LAYER_NAMING;
    if (process == &PselProcFunctions)
        return LAYER_STARTER;
    return LAYER_NONE;
}

// The field's menu and the first Pokémon's choice took touches on the lower screen, which is no longer shown.
bool PcOverlayUi_IsActive(void) {
    Overlay overlay = Current();
    return overlay == LAYER_FIELD_MENU || overlay == LAYER_STARTER;
}

Uint16 PcOverlayUi_FilterKeys(Uint16 keys) {
    Overlay overlay = Current();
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
    Overlay overlay = Current();
    if (overlay == LAYER_NONE || overlay == LAYER_NAMING || event->type != SDL_EVENT_MOUSE_BUTTON_DOWN ||
        event->button.button != SDL_BUTTON_LEFT)
        return false;
    PcUiAction action = PcUi_PointerAction(video, event, &pendingRow, overlay);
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
    // Two columns of three, as the game lays its items out, and the button that closes the menu under them
    for (u32 slot = 0; slot < 6; slot++) {
        if (menu.items[slot] == FIELD_MENU_ITEM_NONE)
            continue;
        Button(menu.font, menu.names[slot], (PcUiRect){ 772 + (slot % 2) * 250, 96 + (slot / 2) * 58, 244, 50 },
               menu.cursor == slot, (PcUiAction){ PC_UI_ACTION_ROW, (int)slot });
    }
    PcUiRect close = { 772, 96 + 3 * 58, 494, 50 };
    PcUi_SkinControl(PC_MENU_BUTTON, close, menu.cursor == 6, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_B });
    PcUi_RoleCenteredLabel(menu.font, "Close", close.x + 12, close.y + 9, close.x + close.width - 12,
                           close.y + close.height, PC_UI_WHITE, PC_UI_TEXT_VALUE);
}

static void DrawStarter(void) {
    const u16 *text;
    Font *font;
    AppTaskMenu *yesNo;
    AppTaskMenuNativeState answers;
    if (!Psel_GetNativeState(&text, &font, &yesNo))
        return;
    if (text[0] != 0xffff)
        TextBox(font, text, (PcUiRect){ 820, 420, 440, 104 });
    if (!yesNo || !AppTaskMenu_GetNativeState(yesNo, &answers))
        return;
    for (u32 i = 0; i < answers.count; i++)
        Button(font, answers.labels[i], (PcUiRect){ 820, 532 + i * 58, 440, 50 }, answers.cursor == i,
               (PcUiAction){ answers.ready ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, (int)i });
}

static void DrawNaming(void) {
    const u16 *text;
    Font *font;
    if (NameEntry_GetNativePrompt(&text, &font) && text[0] != 0xffff)
        TextBox(font, text, (PcUiRect){ 24, 96, 380, 104 });
}

bool PcOverlayUi_Draw(void) {
    Overlay overlay = Current();
    if (overlay == LAYER_NONE || !PcUi_Begin())
        return false;
    PcGx.battle_ui = true; // drawn over the scene, which stays
    PcUi_BeginControls(&pendingRow, overlay);
    if (overlay == LAYER_FIELD_MENU)
        DrawFieldMenu();
    else if (overlay == LAYER_STARTER)
        DrawStarter();
    else
        DrawNaming();
    return true;
}
