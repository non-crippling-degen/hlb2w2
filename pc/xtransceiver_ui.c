#include "xtransceiver_ui.h"
#include "app/local_tvt/local_tvt_callselect.h"
#include "app/local_tvt/local_tvt_util.h"
#include "app/xtransceiver.h"
#include "gfl/key.h"
#include "gfl/proc.h"
#include "gfl/ui.h"
#include "gx_backend.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_widgets.h"

enum { ROWS_X = 958, ROWS_Y = 174, ROW_WIDTH = 312, ROW_HEIGHT = 52, ROW_STEP = 58 };
// The same viewport drives the live party image, touch mapping and surrounding frame.
const PcViewport PcXtransceiverUi_PartyView = { 231, 36, 144, 108 };
static Uint16 pendingKeys;
static int pendingRow = -1;

bool PcXtransceiverUi_IsActive(void) {
    return GCTX_ProcMgrCurrentFunctions() == &XTRANSCEIVER_PROC_FUNCTIONS;
}

Uint16 PcXtransceiverUi_FilterKeys(Uint16 keys) {
    if (!PcXtransceiverUi_IsActive() || LocalTvtPokeSelect_IsNativeActive()) {
        pendingKeys = 0;
        pendingRow = -1;
        return keys;
    }
    // Native rows always show their cursor. The live picker handles its own touch mode.
    GCTX_HIDSetUsingTouch(FALSE);
    keys |= pendingKeys;
    pendingKeys = 0;
    if (pendingRow >= 0) {
        LocalTvtMenuNativeState menu;
        LocalTvtCallSelectNativeState list;
        if (LocalTvtMenu_GetNativeState(&menu))
            LocalTvtMenu_SetNativeSelected(pendingRow);
        else if (LocalTvtCallSelect_GetNativeState(&list))
            LocalTvtCallSelect_SetNativeCursor(pendingRow);
        keys |= PAD_BUTTON_A;
        pendingRow = -1;
    }
    return keys;
}

bool PcXtransceiverUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    if (!PcXtransceiverUi_IsActive() || event->type != SDL_EVENT_MOUSE_BUTTON_DOWN ||
        event->button.button != SDL_BUTTON_LEFT)
        return false;
    if (LocalTvtPokeSelect_IsNativeActive())
        return false;
    PcUiAction action = PcUi_PointerAction(video, event, &pendingRow, 0);
    if (action.kind == PC_UI_ACTION_ROW)
        pendingRow = action.value;
    else if (action.kind == PC_UI_ACTION_KEY)
        pendingKeys |= action.value;
    return true;
}

static PcUiRect Row(u32 row) {
    return (PcUiRect){ ROWS_X, ROWS_Y + row * ROW_STEP, ROW_WIDTH, ROW_HEIGHT };
}

static void TextRow(Font *font, const u16 *text, u32 row, bool selected, u32 color, PcUiAction action) {
    PcUiRect rect = Row(row);
    PcUi_SkinControl(PC_MENU_BUTTON, rect, selected, action);
    PcUi_RoleCenteredText(font, text, rect.x + 16, rect.y + 11, rect.x + rect.width - 16, rect.y + rect.height, color,
                          PC_UI_TEXT_VALUE);
}

bool PcXtransceiverUi_Draw(void) {
    if (!PcXtransceiverUi_IsActive())
        return false;
    if (LocalTvtPokeSelect_IsNativeActive()) {
        PcViewport v = PcXtransceiverUi_PartyView;
        PcGx.battle_ui = true;
        PcUi_BeginControls(&pendingRow, 1);
        PcMenuSkin_Add(PC_MENU_CALL_PARTY, v.x * PC_UI_WIDTH / PC_CANVAS_WIDTH - 12,
                       v.y * PC_UI_HEIGHT / PC_CANVAS_HEIGHT - 12, v.width * PC_UI_WIDTH / PC_CANVAS_WIDTH + 24,
                       v.height * PC_UI_HEIGHT / PC_CANVAS_HEIGHT + 24, 0);
        return true;
    }
    LocalTvtCallSelectNativeState list;
    LocalTvtMenuNativeState menu;
    bool hasMenu = LocalTvtMenu_GetNativeState(&menu);
    bool hasList = !hasMenu && LocalTvtCallSelect_GetNativeState(&list);
    if ((!hasMenu && !hasList) || !PcUi_Begin())
        return false;
    PcGx.battle_ui = true; // the rows go over the call, which stays on screen
    PcUi_BeginControls(&pendingRow, 0);
    Font *font = hasMenu ? menu.font : list.font;
    PcMenuSkin_Add(PC_MENU_CALL_HEADER, ROWS_X, ROWS_Y - 64, ROW_WIDTH, 56, 0);
    PcUi_RoleLabel(font, "Xtransceiver", ROWS_X + 49, ROWS_Y - 47, ROWS_X + 175, ROWS_Y - 10, PC_UI_WHITE,
                   PC_UI_TEXT_BUTTON);
    PcUi_RoleLabel(font, hasMenu ? "TOPICS" : "CONTACTS", ROWS_X + 205, ROWS_Y - 47, ROWS_X + 301, ROWS_Y - 10,
                   PC_UI_MUTED, PC_UI_TEXT_LABEL);
    if (hasMenu) {
        for (u32 i = 0; i < menu.count; i++)
            TextRow(menu.font, menu.items[i], i, menu.selected == (int)i, PC_UI_WHITE,
                    (PcUiAction){ PC_UI_ACTION_ROW, (int)i });
        return true;
    }
    u32 row = 0;
    for (u32 i = 0; i < list.count; i++, row++)
        TextRow(list.font, list.names[i], row, list.cursor == (int)i,
                list.disabled[i]   ? PC_UI_MUTED
                : list.selected[i] ? PC_UI_WARNING
                                   : PC_UI_WHITE,
                (PcUiAction){ list.disabled[i] ? PC_UI_ACTION_NONE : PC_UI_ACTION_ROW, (int)i });
    // The prompt becomes a Call button once a contact is selected.
    if (list.callShown)
        TextRow(list.font, list.call, row, list.cursor == (int)list.count, PC_UI_WHITE,
                (PcUiAction){ PC_UI_ACTION_ROW, (int)list.count });
    else {
        PcMenuSkin_Add(PC_BATTLE_ACTION, ROWS_X, Row(row).y, ROW_WIDTH, ROW_HEIGHT, 0);
        PcUi_RoleCenteredText(list.font, list.prompt, ROWS_X, Row(row).y + 11, ROWS_X + ROW_WIDTH,
                              Row(row).y + ROW_HEIGHT, PC_UI_WHITE, PC_UI_TEXT_VALUE);
    }
    row++;
    PcUiRect back = Row(row);
    PcUi_SkinControl(PC_MENU_BUTTON, back, false, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_B });
    PcUi_RoleCenteredLabel(list.font, "Back", back.x + 16, back.y + 11, back.x + back.width - 16, back.y + back.height,
                           PC_UI_WHITE, PC_UI_TEXT_VALUE);
    return true;
}
