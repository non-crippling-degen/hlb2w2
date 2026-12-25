#include "field/mailsys.h"
#include "gfl/heap.h"
#include "gfl/key.h"
#include "gfl/str.h"
#include "menu_apps.h"
#include "system/app_taskmenu.h"
#include "system/pms_word.h"
#include "ui_frame.h"
#include "ui_widgets.h"

static Font *font;
static PcUiInput input;
static u32 actionStart;
static void DrawMail(MailSysWork *wk) {
    font = wk->font;
    bool write = wk->initialPhase == MAIL_PHASE_WRITE;
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "MAIL", write ? "WRITE" : "READ", NULL, PC_UI_CATEGORY_MAIL,
                                          write ? "Up/Down: Choose a line   {A}: Edit   {START}: Finish"
                                                : "{A} or {B}: Return to Pokémon");
    // Section 13: two columns, each a panel. What follows was laid out 58 lower; the drawing origin lifts it, and
    // the columns' edges are taken from the frame.
    PcUiFrame_SubPanel(frame.left);
    PcUiFrame_SubPanel(frame.right);
    const float lx = frame.left.x + PC_UI_SPACE_LG, lw = frame.left.width - 2 * PC_UI_SPACE_LG, lr = lx + lw;
    const float rx = frame.right.x + PC_UI_SPACE_LG, rw = frame.right.width - 2 * PC_UI_SPACE_LG, rr = rx + rw;
    PcUi_Origin(0, -58);
    PcUi_LineLabel(font, "From", lx + 6, 181, lx + 100, PC_UI_INK_MUTED, PC_UI_TEXT_BODY);
    PcUi_LineText(font, GFL_StrBufGetStringPtr(wk->edit->name), lx + 108, 178, lr - 16, PC_UI_INK, PC_UI_TEXT_CARD_TITLE);
    for (u32 i = 0; i < 3; i++) {
        float y = 244 + i * 91;
        if (write)
            PcUi_SkinControl(PC_MENU_LIGHT_ROW, (PcUiRect){ lx, y, lw, 76 },
                             wk->cursor == i && wk->phase == MAIL_PHASE_WRITE,
                             (PcUiAction){ wk->phase == MAIL_PHASE_WRITE ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, i });
        if (PMSData_IsNotEmpty(&wk->edit->words[i])) {
            StrBuf *text = PMSData_ToString(&wk->edit->words[i], HEAPID_USER);
            PcUi_RoleParagraph(font, GFL_StrBufGetStringPtr(text), lx + 19, y + 13, lr - 19, y + 73, PC_UI_INK, PC_UI_TEXT_BODY);
            GFL_StrBufFree(text);
        } else
            PcUi_LineLabel(font, write ? "Choose a phrase…" : "—", lx + 19, y + 18, lr - 19, PC_UI_INK_MUTED, PC_UI_TEXT_BODY);
    }
    PcUi_LineLabel(font, "Word", lx + 19, 552, lx + 140, PC_UI_INK_MUTED, PC_UI_TEXT_BODY);
    if (write)
        PcUi_SkinControl(PC_MENU_LIGHT_ROW, (PcUiRect){ lx + 157, 541, lw - 157, 50 },
                         wk->cursor == 3 && wk->phase == MAIL_PHASE_WRITE,
                         (PcUiAction){ wk->phase == MAIL_PHASE_WRITE ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, 3 });
    StrBuf *word = GFL_StrBufCreate(64, HEAPID_USER);
    loadSayingToString(wk->edit->word, word, HEAPID_USER);
    if (wk->edit->word == PMS_WORD_NULL)
        PcUi_LineLabel(font, write ? "Choose a word…" : "—", lx + 178, 553, lr - 19, PC_UI_INK, PC_UI_TEXT_BODY);
    else
        PcUi_LineText(font, GFL_StrBufGetStringPtr(word), lx + 178, 553, lr - 19, PC_UI_INK, PC_UI_TEXT_BODY);
    GFL_StrBufFree(word);
    if (wk->phase > MAIL_PHASE_WRITE) {
        PcUi_RoleParagraph(font, wk->nativeMessage, rx, 192, rr, 437, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        if (wk->menu)
            PcMenu_Actions(font, wk->menu, &actionStart, (PcUiRect){ rx, 492, rw, 36 }, 2);
        else
            PcUi_LineLabel(font, PcUi_Hint("{A}: Continue"), rx, 560, rr, PcUi_Category()->accent, PC_UI_TEXT_BODY);
    } else if (write) {
        PcUi_LineLabel(font, "YOUR MESSAGE", rx, 183, rr, PcUi_Category()->accent, PC_UI_TEXT_BODY);
        PcUi_LineLabel(font, "Choose three phrases", rx, 235, rr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        PcUi_LineLabel(font, "and a word for this Mail.", rx, 267, rr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        PcUi_LineLabel(font, "The Mail is attached", rx, 331, rr, PC_UI_MUTED, PC_UI_TEXT_BODY);
        PcUi_LineLabel(font, "when you finish writing.", rx, 363, rr, PC_UI_MUTED, PC_UI_TEXT_BODY);
        const char *buttons[] = { "Finish writing", "Cancel" };
        for (u32 i = 0; i < 2; i++) {
            PcUi_ButtonLabel(font, buttons[i], (PcUiRect){ rx, 492 + i * 48, rw, 36 }, wk->cursor == i + 4,
                             (PcUiAction){ PC_UI_ACTION_ROW, i + 4 });
        }
    } else {
        PcUi_LineLabel(font, "POKÉMON MAIL", rx, 183, rr, PcUi_Category()->accent, PC_UI_TEXT_BODY);
        PcUi_LineLabel(font, "A message from", rx, 246, rr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        PcUi_LineText(font, GFL_StrBufGetStringPtr(wk->edit->name), rx, 282, rr, PC_UI_DEFAULT_COLOR,
                      PC_UI_TEXT_VALUE);
        PcUi_LineLabel(font, PcUi_Hint("{A}: Return"), rx, 560, rr, PC_UI_MUTED, PC_UI_TEXT_BODY);
    }
    PcUi_Origin(0, 0);
}

static void Sync(MailSysWork *work) {
    PcUiInput_Sync(&input, work, work->phase);
}
void PcMenuMail_Reset(void) {
    input = (PcUiInput){ 0 };
    actionStart = 0;
}
bool PcMenuMail_Draw(void) {
    MailSysWork *work = MailSys_GetNativeWork();
    if (!work)
        return false;
    Sync(work);
    PcUi_BeginControls(input.owner, input.phase);
    if (work->initialPhase == MAIL_PHASE_VIEW || (work->phase > MAIL_PHASE_WRITE && !work->menu))
        PcUi_Control((PcUiShape){ .rect = PcUiFrame_MenuLayout().content }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
    DrawMail(work);
    return true;
}
bool PcMenuMail_HandleEvent(PcVideo *video, const SDL_Event *event) {
    MailSysWork *work = MailSys_GetNativeWork();
    if (!work)
        return false;
    Sync(work);
    return PcUiInput_Event(&input, video, event);
}
Uint16 PcMenuMail_FilterKeys(Uint16 keys) {
    MailSysWork *work = MailSys_GetNativeWork();
    if (!work)
        return keys;
    Sync(work);
    Uint16 pressed;
    PcUiAction action;
    keys = PcUiInput_Read(&input, keys, &pressed, &action);
    if (action.kind == PC_UI_ACTION_ROW && MailSys_SetNativeCursor(action.value))
        keys |= PAD_BUTTON_A;
    if (action.kind == PC_UI_ACTION_MENU) {
        AppTaskMenuNativeState state;
        if (AppTaskMenu_GetNativeState(work->menu, &state) && state.ready && (u32)action.value < state.count) {
            AppTaskMenu_SetCursorPos(work->menu, action.value);
            keys |= PAD_BUTTON_A;
        }
    }
    return keys;
}
