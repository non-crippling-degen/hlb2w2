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

// The cursor's places as the game numbers them: three phrases, the word, and the two commands
enum { PHRASES = 3, WORD = 3, FINISH = 4, CANCEL = 5 };

static struct {
    PcUiInput input;
    PcUiRepeat repeat;
    // leftAt is the row the cursor left the phrases from
    u32 actionStart, leftAt;
} mail;

static MailSysWork *Work(void) {
    MailSysWork *work = MailSys_GetNativeWork();
    if (work)
        PcUiInput_Sync(&mail.input, work, work->phase);
    return work;
}

static void DrawReader(const MailSysWork *work) {
    PcUiMenuFrame frame = PcUiFrame_Panel(work->font, "MAIL", "READ", NULL, PC_UI_CATEGORY_MAIL, NULL);
    PcUiFrame_Footer(work->font, "{A} or {B}: Return", NULL, false, false);
    PcMail paper = { work->edit->design, { { 0 } }, work->edit->word, GFL_StrBufGetStringPtr(work->edit->name),
                     PC_UI_WHITE };
    SDL_memcpy(paper.sentences, work->edit->words, sizeof(paper.sentences));
    PcMailPaper_DrawReading(work->font, &paper, frame.content);
}

// One of the sheet's lines, which can be chosen while the game is writing
static void Line(const MailSysWork *work, u32 at, PcUiRect rect) {
    const bool writing = work->phase == MAIL_PHASE_WRITE;
    PcUi_SkinControl(PC_MENU_LIGHT_ROW, rect, writing && work->cursor == at,
                     (PcUiAction){ writing ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, at });
}

// The left column: whose Mail it is, its three phrases and its word
static void DrawSheet(const MailSysWork *work, float left, float width) {
    Font *font = work->font;
    const float right = left + width;
    PcUi_LineLabel(font, "From", left + 6, 181, left + 100, PC_UI_INK_MUTED, PC_UI_TEXT_BODY);
    PcUi_LineText(font, GFL_StrBufGetStringPtr(work->edit->name), left + 108, 178, right - 16, PC_UI_INK,
                  PC_UI_TEXT_CARD_TITLE);
    for (u32 i = 0; i < PHRASES; i++) {
        const float y = 244 + i * 91;
        Line(work, i, (PcUiRect){ left, y, width, 76 });
        if (!PMSData_IsNotEmpty(&work->edit->words[i])) {
            PcUi_LineLabel(font, "Choose a phrase…", left + 19, y + 18, right - 19, PC_UI_INK_MUTED, PC_UI_TEXT_BODY);
            continue;
        }
        StrBuf *phrase = PMSData_ToString(&work->edit->words[i], HEAPID_USER);
        PcUi_RoleParagraph(font, GFL_StrBufGetStringPtr(phrase), left + 19, y + 13, right - 19, y + 73, PC_UI_INK,
                           PC_UI_TEXT_BODY);
        GFL_StrBufFree(phrase);
    }
    PcUi_LineLabel(font, "Word", left + 19, 552, left + 140, PC_UI_INK_MUTED, PC_UI_TEXT_BODY);
    Line(work, WORD, (PcUiRect){ left + 157, 541, width - 157, 50 });
    StrBuf *word = GFL_StrBufCreate(64, HEAPID_USER);
    loadSayingToString(work->edit->word, word, HEAPID_USER);
    if (work->edit->word == PMS_WORD_NULL)
        PcUi_LineLabel(font, "Choose a word…", left + 178, 553, right - 19, PC_UI_INK, PC_UI_TEXT_BODY);
    else
        PcUi_LineText(font, GFL_StrBufGetStringPtr(word), left + 178, 553, right - 19, PC_UI_INK, PC_UI_TEXT_BODY);
    GFL_StrBufFree(word);
}

// The right column while the game says or asks something
static void DrawReply(const MailSysWork *work, float left, float width) {
    const float right = left + width;
    PcUi_RoleParagraph(work->font, work->nativeMessage, left, 192, right, 437, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    if (work->menu)
        PcMenu_Actions(work->font, work->menu, &mail.actionStart, (PcUiRect){ left, 492, width, 36 }, 2);
    else
        PcUi_LineLabel(work->font, PcUi_Hint("{A}: Continue"), left, 560, right, PcUi_Category()->accent,
                       PC_UI_TEXT_BODY);
}

// And while it is being written: what to do, and the two commands
static void DrawCommands(const MailSysWork *work, float left, float width) {
    Font *font = work->font;
    const float right = left + width;
    PcUi_LineLabel(font, "YOUR MESSAGE", left, 183, right, PcUi_Category()->accent, PC_UI_TEXT_BODY);
    PcUi_LineLabel(font, "Choose three phrases", left, 235, right, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    PcUi_LineLabel(font, "and a word for this Mail.", left, 267, right, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    PcUi_LineLabel(font, "The Mail is attached", left, 331, right, PC_UI_MUTED, PC_UI_TEXT_BODY);
    PcUi_LineLabel(font, "when you finish writing.", left, 363, right, PC_UI_MUTED, PC_UI_TEXT_BODY);
    static const char *const labels[] = { "Finish writing", "Cancel" };
    for (u32 i = 0; i < SDL_arraysize(labels); i++)
        PcUi_ButtonLabel(font, labels[i], (PcUiRect){ left, 492 + i * 48, width, 36 }, work->cursor == FINISH + i,
                         (PcUiAction){ PC_UI_ACTION_ROW, FINISH + i });
}

static void DrawWriter(const MailSysWork *work) {
    PcUiMenuFrame frame = PcUiFrame_Panel(work->font, "MAIL", "WRITE", NULL, PC_UI_CATEGORY_MAIL,
                                          "Arrows: Choose a line   {A}: Edit   {START}: Finish");
    // Section 13: two columns, each a panel. What follows was laid out 58 lower; the drawing origin lifts it, and
    // the columns' edges are taken from the frame.
    PcUiFrame_SubPanel(frame.left);
    PcUiFrame_SubPanel(frame.right);
    PcUi_Origin(0, -58);
    DrawSheet(work, frame.left.x + PC_UI_SPACE_LG, frame.left.width - 2 * PC_UI_SPACE_LG);
    const float left = frame.right.x + PC_UI_SPACE_LG, width = frame.right.width - 2 * PC_UI_SPACE_LG;
    if (work->phase > MAIL_PHASE_WRITE)
        DrawReply(work, left, width);
    else
        DrawCommands(work, left, width);
    PcUi_Origin(0, 0);
}

void PcMenuMail_Reset(void) {
    SDL_zero(mail);
    PcMailPaper_Free();
}

bool PcMenuMail_Draw(void) {
    const MailSysWork *work = Work();
    if (!work)
        return false;
    PcUi_BeginControls(mail.input.owner, mail.input.phase);
    const bool reading = work->initialPhase == MAIL_PHASE_VIEW;
    // A Mail being read, or a message with nothing to answer, is left by a click anywhere in the panel
    if (reading || (work->phase > MAIL_PHASE_WRITE && !work->menu))
        PcUi_Control((PcUiShape){ .rect = PcUiFrame_MenuLayout().content },
                     (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
    if (reading)
        DrawReader(work);
    else
        DrawWriter(work);
    return true;
}

bool PcMenuMail_HandleEvent(PcVideo *video, const SDL_Event *event) {
    return Work() && PcUiInput_Event(&mail.input, video, event);
}

// The three phrases and the word are one column and the two commands another, the word level with Cancel; the game
// runs all six as one list
static void MoveCursor(const MailSysWork *work, Uint16 steps) {
    const u32 at = work->cursor;
    u32 to;
    if (steps & (PAD_KEY_UP | PAD_KEY_DOWN))
        to = at < FINISH ? PcUi_GridMove(at, FINISH, 1, steps) : FINISH + PcUi_GridMove(at - FINISH, 2, 1, steps);
    else if (at < FINISH) {
        mail.leftAt = at;
        to = at == WORD ? CANCEL : FINISH;
    } else
        to = at == CANCEL ? WORD : SDL_min(mail.leftAt, (u32)PHRASES - 1);
    if (MailSys_SetNativeCursor(to))
        GFL_SndSEPlay(SEQ_SE_DECIDE1);
}

// Does what was clicked; true when the game is then to be told to confirm it
static bool Click(const MailSysWork *work, PcUiAction action) {
    if (action.kind == PC_UI_ACTION_ROW)
        return MailSys_SetNativeCursor(action.value);
    AppTaskMenuNativeState menu;
    if (action.kind != PC_UI_ACTION_MENU || !AppTaskMenu_GetNativeState(work->menu, &menu) || !menu.ready ||
        (u32)action.value >= menu.count)
        return false;
    AppTaskMenu_SetCursorPos(work->menu, action.value);
    return true;
}

Uint16 PcMenuMail_FilterKeys(Uint16 keys) {
    const MailSysWork *work = Work();
    if (!work)
        return keys;
    Uint16 pressed;
    PcUiAction action;
    keys = PcUiInput_Read(&mail.input, keys, &pressed, &action);
    const Uint16 steps = PcUiRepeat_Read(&mail.repeat, keys);
    // Any key closes a Mail that is being read
    if (work->initialPhase != MAIL_PHASE_VIEW) {
        keys &= ~PAD_PLUS_KEY_MASK;
        if (work->phase != MAIL_PHASE_WRITE)
            // The game's menu repeats by its own timing: it is given each of the port's steps as a press instead
            keys |= steps;
        else if (steps)
            MoveCursor(work, steps);
    }
    if (Click(work, action))
        keys |= PAD_BUTTON_A;
    return keys;
}
