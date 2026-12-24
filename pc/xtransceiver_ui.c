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

enum { ROWS_X = 852, ROWS_Y = 96, ROW_WIDTH = 416, ROW_HEIGHT = 46, ROW_STEP = 52 };
static Uint16 pendingKeys;
static int pendingRow = -1;

bool PcXtransceiverUi_IsActive(void) {
    return GCTX_ProcMgrCurrentFunctions() == &XTRANSCEIVER_PROC_FUNCTIONS;
}

Uint16 PcXtransceiverUi_FilterKeys(Uint16 keys) {
    if (!PcXtransceiverUi_IsActive()) {
        pendingKeys = 0;
        pendingRow = -1;
        return keys;
    }
    // There is no touch screen to go back to, so the cursor always shows and the first key already acts.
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
    PcUi_RoleCenteredText(font, text, rect.x + 16, rect.y + 7, rect.x + rect.width - 16, rect.y + rect.height, color,
                          PC_UI_TEXT_VALUE);
}

bool PcXtransceiverUi_Draw(void) {
    if (!PcXtransceiverUi_IsActive())
        return false;
    LocalTvtCallSelectNativeState list;
    LocalTvtMenuNativeState menu;
    bool hasMenu = LocalTvtMenu_GetNativeState(&menu);
    bool hasList = !hasMenu && LocalTvtCallSelect_GetNativeState(&list);
    if ((!hasMenu && !hasList) || !PcUi_Begin())
        return false;
    PcGx.battle_ui = true; // the rows go over the call, which stays on screen
    PcUi_BeginControls(&pendingRow, 0);
    if (hasMenu) {
        for (u32 i = 0; i < menu.count; i++)
            TextRow(menu.font, menu.items[i], i, menu.selected == (int)i, PC_UI_WHITE,
                    (PcUiAction){ PC_UI_ACTION_ROW, (int)i });
        return true;
    }
    u32 row = 0;
    for (u32 i = 0; i < list.count; i++, row++)
        TextRow(list.font, list.names[i], row, list.cursor == (int)i,
                list.disabled[i]   ? PC_UI_DISABLED
                : list.selected[i] ? PC_UI_CYAN
                                   : PC_UI_WHITE,
                (PcUiAction){ list.disabled[i] ? PC_UI_ACTION_NONE : PC_UI_ACTION_ROW, (int)i });
    // Under the persons: the prompt until one is picked, then the button that makes the call.
    if (list.callShown)
        TextRow(list.font, list.call, row, list.cursor == (int)list.count, PC_UI_WHITE,
                (PcUiAction){ PC_UI_ACTION_ROW, (int)list.count });
    else
        PcUi_RoleCenteredText(list.font, list.prompt, ROWS_X, Row(row).y + 7, ROWS_X + ROW_WIDTH,
                              Row(row).y + ROW_HEIGHT, PC_UI_WHITE, PC_UI_TEXT_VALUE);
    row++;
    PcUiRect back = Row(row);
    PcUi_SkinControl(PC_MENU_BUTTON, back, false, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_B });
    PcUi_RoleCenteredLabel(list.font, "Back", back.x + 16, back.y + 7, back.x + back.width - 16, back.y + back.height,
                           PC_UI_WHITE, PC_UI_TEXT_VALUE);
    return true;
}
