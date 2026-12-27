#include "constants/sound.h"
#include "field/mailsys.h"
#include "gfl/heap.h"
#include "gfl/key.h"
#include "gfl/sound.h"
#include "gfl/str.h"
#include "mail_paper.h"
#include "menu_apps.h"
#include "system/app_taskmenu.h"
#include "system/pms_word.h"
#include "ui_frame.h"
#include "ui_widgets.h"

static Font *font;
static PcUiInput input;
static PcUiRepeat repeat;
// leftAt is the row the cursor left the phrases from
static u32 actionStart, leftAt;
static void DrawMail(MailSysWork *wk) {
    font = wk->font;
    if (wk->initialPhase == MAIL_PHASE_VIEW) {
        PcUiMenuFrame reader = PcUiFrame_Panel(font, "MAIL", "READ", NULL, PC_UI_CATEGORY_MAIL, NULL);
        PcUiFrame_Footer(font, "{A} or {B}: Return", NULL, false, false);
        PcMail mail = { wk->edit->design, { { 0 } }, wk->edit->word, GFL_StrBufGetStringPtr(wk->edit->name), PC_UI_WHITE };
        SDL_memcpy(mail.sentences, wk->edit->words, sizeof(mail.sentences));
        PcMailPaper_DrawReading(font, &mail, reader.content);
        return;
    }
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "MAIL", "WRITE", NULL, PC_UI_CATEGORY_MAIL,
                                          "Arrows: Choose a line   {A}: Edit   {START}: Finish");
    // Section 13: two columns, each a panel. What follows was laid out 58 lower; the drawing origin lifts it, and
    // the columns' edges are taken from the frame.
    // The right column turns from what to write to what the game asks, and back
    PcUiFrame_Page(wk->phase > MAIL_PHASE_WRITE, frame.right);
    PcUiFrame_SubPanel(frame.left);
    PcUiFrame_SubPanel(frame.right);
    const float lx = frame.left.x + PC_UI_SPACE_LG, lw = frame.left.width - 2 * PC_UI_SPACE_LG, lr = lx + lw;
    const float rx = frame.right.x + PC_UI_SPACE_LG, rw = frame.right.width - 2 * PC_UI_SPACE_LG, rr = rx + rw;
    PcUi_Origin(0, -58);
    PcUi_LineLabel(font, "From", lx + 6, 181, lx + 100, PC_UI_INK_MUTED, PC_UI_TEXT_BODY);
    PcUi_LineText(font, GFL_StrBufGetStringPtr(wk->edit->name), lx + 108, 178, lr - 16, PC_UI_INK, PC_UI_TEXT_CARD_TITLE);
    for (u32 i = 0; i < 3; i++) {
        float y = 244 + i * 91;
        PcUi_SkinControl(PC_MENU_LIGHT_ROW, (PcUiRect){ lx, y, lw, 76 },
                         wk->cursor == i && wk->phase == MAIL_PHASE_WRITE,
                         (PcUiAction){ wk->phase == MAIL_PHASE_WRITE ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, i });
        if (PMSData_IsNotEmpty(&wk->edit->words[i])) {
            StrBuf *text = PMSData_ToString(&wk->edit->words[i], HEAPID_USER);
            PcUi_RoleParagraph(font, GFL_StrBufGetStringPtr(text), lx + 19, y + 13, lr - 19, y + 73, PC_UI_INK, PC_UI_TEXT_BODY);
            GFL_StrBufFree(text);
        } else
            PcUi_LineLabel(font, "Choose a phrase…", lx + 19, y + 18, lr - 19, PC_UI_INK_MUTED, PC_UI_TEXT_BODY);
    }
    PcUi_LineLabel(font, "Word", lx + 19, 552, lx + 140, PC_UI_INK_MUTED, PC_UI_TEXT_BODY);
    PcUi_SkinControl(PC_MENU_LIGHT_ROW, (PcUiRect){ lx + 157, 541, lw - 157, 50 },
                     wk->cursor == 3 && wk->phase == MAIL_PHASE_WRITE,
                     (PcUiAction){ wk->phase == MAIL_PHASE_WRITE ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, 3 });
    StrBuf *word = GFL_StrBufCreate(64, HEAPID_USER);
    loadSayingToString(wk->edit->word, word, HEAPID_USER);
    if (wk->edit->word == PMS_WORD_NULL)
        PcUi_LineLabel(font, "Choose a word…", lx + 178, 553, lr - 19, PC_UI_INK, PC_UI_TEXT_BODY);
    else
        PcUi_LineText(font, GFL_StrBufGetStringPtr(word), lx + 178, 553, lr - 19, PC_UI_INK, PC_UI_TEXT_BODY);
    GFL_StrBufFree(word);
    if (wk->phase > MAIL_PHASE_WRITE) {
        PcUi_RoleParagraph(font, wk->nativeMessage, rx, 192, rr, 437, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        if (wk->menu)
            PcMenu_Actions(font, wk->menu, &actionStart, (PcUiRect){ rx, 492, rw, 36 }, 2);
        else
            PcUi_LineLabel(font, PcUi_Hint("{A}: Continue"), rx, 560, rr, PcUi_Category()->accent, PC_UI_TEXT_BODY);
    } else {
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
    }
    PcUi_Origin(0, 0);
}

static void Sync(MailSysWork *work) {
    PcUiInput_Sync(&input, work, work->phase);
}
void PcMenuMail_Reset(void) {
    input = (PcUiInput){ 0 };
    repeat = (PcUiRepeat){ 0 };
    actionStart = leftAt = 0;
    PcMailPaper_Free();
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
// The three phrases and the word are one column and the two commands another, the word level with Cancel; the game
// runs all six as one list
static void MoveCursor(const MailSysWork *work, Uint16 steps) {
    const u32 at = work->cursor;
    u32 to;
    if (steps & (PAD_KEY_UP | PAD_KEY_DOWN))
        to = at < 4 ? PcUi_GridMove(at, 4, 1, steps) : 4 + PcUi_GridMove(at - 4, 2, 1, steps);
    else if (at < 4) {
        leftAt = at;
        to = at == 3 ? 5 : 4;
    } else
        to = at == 5 ? 3 : leftAt < 3 ? leftAt : 2;
    if (MailSys_SetNativeCursor(to))
        GFL_SndSEPlay(SEQ_SE_DECIDE1);
}
Uint16 PcMenuMail_FilterKeys(Uint16 keys) {
    MailSysWork *work = MailSys_GetNativeWork();
    if (!work)
        return keys;
    Sync(work);
    Uint16 pressed;
    PcUiAction action;
    keys = PcUiInput_Read(&input, keys, &pressed, &action);
    const Uint16 steps = PcUiRepeat_Read(&repeat, keys);
    // Any key closes a Mail that is being read
    if (work->initialPhase != MAIL_PHASE_VIEW) {
        keys &= ~PAD_PLUS_KEY_MASK;
        if (work->phase != MAIL_PHASE_WRITE)
            // The game's menu repeats by its own timing: it is given each of the port's steps as a press instead
            keys |= steps;
        else if (steps)
            MoveCursor(work, steps);
    }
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
