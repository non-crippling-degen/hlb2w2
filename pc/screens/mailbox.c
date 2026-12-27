// The PC's mailbox: the page's ten places for Mail at the left, and at the right the Mail in hand on its own paper, with
// what can be done with it under it. A Mail being read has the paper large.
#include "app/mailbox_local.h"
#include "boot.h"
#include "gfl/key.h"
#include "gfl/ui.h"
#include "mail_paper.h"
#include "menu_apps.h"
#include "pml/item.h"
#include "screens.h"
#include "system/pms_word.h"
#include "ui_frame.h"
#include "ui_motion.h"

enum { COLUMNS = 2, ROWS = 5, TABS = 2, GAP = PC_UI_SPACE_SM, CELL_TOP = PC_UI_TAB_HEIGHT + GAP, NO_MAIL = 0xff };
static PcUiInput input;

static const void *Owner(void) {
    u32 state;
    return MailBox_GetNativeWork(&state);
}
static void Reset(void) {
    input = (PcUiInput){ 0 };
    PcMailPaper_Free();
}
static bool Reading(const MailBoxWork *work, u32 state) {
    return state == MAILBOX_STATE_READ_MAIL || state == MAILBOX_STATE_CLOSE_MAIL ||
           (state == MAILBOX_STATE_PRESS_RETURN && work->nextState == MAILBOX_STATE_CLOSE_MAIL);
}
// The game's menu is there in these two states and no other
static AppTaskMenu *Menu(const MailBoxWork *work, u32 state) {
    return state == MAILBOX_STATE_WAIT_MENU || state == MAILBOX_STATE_WAIT_YES_NO ? work->view->menu : NULL;
}
static bool Speaking(const MailBoxWork *work, u32 state) {
    switch (state) {
    case MAILBOX_STATE_WAIT_MESSAGE:
    case MAILBOX_STATE_CREATE_MENU:
    case MAILBOX_STATE_WAIT_MENU:
    case MAILBOX_STATE_ASK_ERASE:
    case MAILBOX_STATE_WAIT_YES_NO:
    case MAILBOX_STATE_ERASE_NOTICE:
    case MAILBOX_STATE_ASK_GIVE:
        return true;
    // The party list opens over the question
    case MAILBOX_STATE_WAIT_WIPE:
        return work->nextState == MAILBOX_STATE_START_CHILD;
    }
    return false;
}

// Whether what is said is about a Mail whose message is gone already: its paper is in work->item, and is no more in the list
static bool Erased(const MailBoxWork *work, u32 state) {
    switch (state) {
    case MAILBOX_STATE_WAIT_MESSAGE:
        return work->nextState == MAILBOX_STATE_ERASE_NOTICE || work->nextState == MAILBOX_STATE_ASK_GIVE ||
               work->nextState == MAILBOX_STATE_BACK_TO_LIST;
    case MAILBOX_STATE_ERASE_NOTICE:
    case MAILBOX_STATE_ASK_GIVE:
        return true;
    case MAILBOX_STATE_WAIT_YES_NO:
        return work->view->yesNoIndex == 1;
    case MAILBOX_STATE_WAIT_WIPE:
        return work->nextState == MAILBOX_STATE_START_CHILD && work->childProc == MAILBOX_CHILD_PARTY_ASK;
    }
    return false;
}

// The game's list has the men's names in blue and the women's in red
static u32 WriterColor(const MailData *mail) {
    return MailData_GetTrainerGender(mail) ? PC_UI_SYSTEM_RED : PC_UI_SYSTEM_BLUE;
}
static PcMail Written(MailData *mail) {
    PcMail written = { MailData_GetDesign(mail), { { 0 } }, MailData_GetStampWord(mail), MailData_GetTrainerName(mail), WriterColor(mail) };
    for (u8 i = 0; i < PC_MAIL_SENTENCES; i++)
        written.sentences[i] = *MailData_GetMessage(mail, i);
    return written;
}
static PcMail Blank(u32 design) {
    static const u16 nobody[] = { 0xffff };
    PcMail blank = { design, { { 0 } }, PMS_WORD_NULL, nobody, PC_UI_WHITE };
    for (u32 i = 0; i < PC_MAIL_SENTENCES; i++)
        PMSData_Clear(&blank.sentences[i]);
    return blank;
}

// What moves, by piece
enum { MOTION_PLACE = 0x100, MOTION_PAPER = 0x200, MOTION_SPOKEN = 0x300, MOTION_ANSWER = 0x400, MOTION_ABOUT = 0x500, MOTION_READ = 0x600 };

// What is drawn since from comes up out of x and y, after the pieces before it
static void Rise(PcUiMotion from, unsigned part, unsigned order, float x, float y) {
    const float shown = PcUi_Shown(&input, part, SDL_min(order, 8u) * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
    PcUi_MotionEnd(from, (1 - shown) * x, (1 - shown) * y, shown);
}

static void DrawList(const MailBoxWork *work, u32 state, PcUiRect area, u32 cursor, u32 first) {
    const MailBoxView *view = work->view;
    const bool choosing = state == MAILBOX_STATE_SELECT_MAIL;
    for (u32 page = 0; page < TABS; page++) {
        char label[16];
        SDL_snprintf(label, sizeof(label), "PAGE %u", page + 1);
        const bool other = choosing && page != work->page && page <= view->maxPage;
        PcUi_Tab(work->font, label, PcUi_TabRect(area, TABS, page), page == work->page,
                 (PcUiAction){ other ? PC_UI_ACTION_TAB : PC_UI_ACTION_NONE, (int)page });
    }
    const PcUiRect grid = { area.x, area.y + CELL_TOP, area.width, area.height - CELL_TOP };
    PcUiFrame_Page(work->page, grid);
    const PcUiRect cell = { grid.x, grid.y, (grid.width - GAP) / COLUMNS, SDL_floorf((grid.height - (ROWS - 1) * GAP) / ROWS) };
    for (u32 i = 0; i < MAILBOX_PAGE_SIZE; i++) {
        const PcUiRect rect = PcUi_GridRect(cell, GAP, i % COLUMNS, i / COLUMNS);
        const u32 index = view->pageMails[first + i];
        MailData *mail = index == NO_MAIL ? NULL : view->mails[index];
        const unsigned part = MOTION_PLACE + i + (work->page << 16);
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUi_SkinControl(PC_MENU_ROW, rect, i == cursor, (PcUiAction){ choosing && mail ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, (int)i });
        if (!mail) {
            Rise(motion, part, i / COLUMNS, -PC_UI_MOTION_TRAVEL, 0);
            continue;
        }
        const float middle = rect.y + rect.height / 2, left = rect.x + 2 * PC_UI_SPACE_SM + 64, right = rect.x + rect.width - PC_UI_SPACE_MD;
        const float nameScale = PcUi_Style(PC_UI_TEXT_CARD_TITLE)->scale;
        PcMailPaper_Icon(MailData_GetDesign(mail), i, rect.x + PC_UI_SPACE_LG, middle - 24, 64);
        PcUi_LineText(work->font, MailData_GetTrainerName(mail), left, PcUi_RoleLineTop(work->font, PC_UI_TEXT_CARD_TITLE, nameScale, middle - 15), right,
                      WriterColor(mail), PC_UI_TEXT_CARD_TITLE);
        PcMailPaper_Name(work->font, MailData_GetDesign(mail), left,
                         PcUi_RoleLineTop(work->font, PC_UI_TEXT_LABEL, PcUi_Style(PC_UI_TEXT_LABEL)->scale, middle + 17), right,
                         i == cursor ? PC_UI_WHITE : PC_UI_MUTED, PC_UI_TEXT_LABEL);
        Rise(motion, part, i / COLUMNS, -PC_UI_MOTION_TRAVEL, 0);
    }
}

// Under the paper: what the game says or asks and its answers side by side, or else what the paper is
static void DrawBelow(const MailBoxWork *work, u32 state, PcUiRect box, MailData *mail, u32 index) {
    const float left = box.x + PC_UI_SPACE_LG, right = box.x + box.width - PC_UI_SPACE_LG, bottom = box.y + box.height - PC_UI_SPACE_MD;
    PcUiFrame_SubPanel(box);
    PcUiMotion motion = PcUi_MotionBegin();
    if (Speaking(work, state)) {
        const bool waits = state == MAILBOX_STATE_WAIT_MESSAGE && work->view->waitForInput;
        PcUi_RoleParagraph(work->font, GFL_StrBufGetStringPtr(work->view->strbuf), left, box.y + PC_UI_SPACE_MD, right, bottom - 38,
                           PC_UI_WHITE, PC_UI_TEXT_BODY);
        // The prompt comes up with the words; the answers, which come later, on their own
        if (waits && !Menu(work, state))
            PcUi_LineLabel(work->font, PcUi_Hint("{A}: Continue"), left, bottom - 28, right, PcUi_Category()->accent, PC_UI_TEXT_BODY);
        Rise(motion, MOTION_SPOKEN, 0, 0, PC_UI_MOTION_TRAVEL);
        AppTaskMenuNativeState menu;
        if (Menu(work, state) && AppTaskMenu_GetNativeState(Menu(work, state), &menu)) {
            for (u32 i = 0; i < menu.count; i++) {
                const PcUiRect answer = PcUi_TabRect((PcUiRect){ left, bottom - PC_UI_TAB_HEIGHT, right - left, 0 }, menu.count, i);
                motion = PcUi_MotionBegin();
                PcUi_SkinControl(PC_MENU_BUTTON, answer, i == menu.cursor, (PcUiAction){ menu.ready ? PC_UI_ACTION_MENU : PC_UI_ACTION_NONE, (int)i });
                PcUi_BoxText(work->font, menu.labels[i], answer, PC_UI_SPACE_SM, PC_UI_WHITE, PC_UI_TEXT_BUTTON);
                Rise(motion, MOTION_ANSWER + i, i, 0, PC_UI_MOTION_TRAVEL);
            }
        }
        return;
    }
    if (!mail) {
        PcUi_LineLabel(work->font, work->view->mailCount ? "NO MAIL HERE" : "THE MAILBOX IS EMPTY", left, box.y + PC_UI_SPACE_MD, right, PC_UI_WHITE,
                       PC_UI_TEXT_CARD_TITLE);
        PcUi_LineLabel(work->font, "Mail taken from a Pokémon can be kept here.", left, box.y + PC_UI_SPACE_MD + 44, right, PC_UI_SECONDARY, PC_UI_TEXT_BODY);
        Rise(motion, MOTION_ABOUT + (NO_MAIL << 16), 0, 0, 0);
        return;
    }
    PcMailPaper_Name(work->font, MailData_GetDesign(mail), left, box.y + PC_UI_SPACE_SM, right, PcUi_Category()->pale, PC_UI_TEXT_CARD_TITLE);
    PcMailPaper_About(work->font, MailData_GetDesign(mail), left, box.y + 46, right, bottom);
    Rise(motion, MOTION_ABOUT + (index << 16), 0, 0, 0);
}

static bool Draw(void) {
    u32 state;
    const MailBoxWork *work = MailBox_GetNativeWork(&state);
    if (!work)
        return false;
    const MailBoxView *view = work->view;
    PcUiInput_Sync(&input, work, state);
    PcUi_BeginControls(input.owner, input.phase);
    if (state == MAILBOX_STATE_WAIT_MESSAGE && view->waitForInput)
        PcUi_Control((PcUiShape){ .rect = PcUiFrame_MenuLayout().content }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
    const u32 cursor = CursorMove_GetPos(view->cursor), first = work->page * MAILBOX_PAGE_SIZE;
    const u32 index = first + cursor < MAIL_COUNT && cursor < MAILBOX_PAGE_SIZE ? view->pageMails[first + cursor] : NO_MAIL;
    MailData *mail = index == NO_MAIL ? NULL : view->mails[index];
    const bool reading = mail && Reading(work, state), erased = Erased(work, state);
    const bool speaking = Speaking(work, state) && !Menu(work, state);
    char counter[16];
    SDL_snprintf(counter, sizeof(counter), "%u / %u", view->mailCount, MAIL_COUNT);
    PcUiMenuFrame frame = PcUiFrame_Panel(work->font, "MAILBOX", reading ? "READ" : NULL, reading ? NULL : counter, PC_UI_CATEGORY_MAIL,
                                          reading || speaking           ? NULL
                                          : Menu(work, state)           ? "Left/Right: Choose   {A}: Select   {B}: Back"
                                                                        : "Arrows: Browse   {A}: Select   {B}: Back   {X}: Close");
    if (reading) {
        PcUiFrame_Footer(work->font, "{A} or {B}: Return", NULL, false, false);
        const PcMail written = Written(mail);
        PcUi_Control((PcUiShape){ .rect = frame.content }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
        const PcUiMotion motion = PcUi_MotionBegin();
        PcMailPaper_DrawReading(work->font, &written, frame.content);
        Rise(motion, MOTION_READ, 0, 0, PC_UI_MOTION_TRAVEL);
        return true;
    }
    if (speaking && state == MAILBOX_STATE_WAIT_MESSAGE && view->waitForInput)
        PcUiFrame_Footer(work->font, "{A}: Continue", NULL, false, false);
    DrawList(work, state, frame.left, erased ? MAILBOX_PAGE_SIZE : cursor, first);
    // The console's screen twice its size, and under it what is left of the column
    const PcUiRect paper = { frame.right.x, frame.right.y, frame.right.width, 384 };
    const float below = paper.y + paper.height + GAP;
    // Another Mail's paper, or the envelope in its place, comes up anew
    const PcUiMotion motion = PcUi_MotionBegin();
    if (mail || erased) {
        const PcMail written = erased ? Blank(PML_ItemGetMailID(work->item)) : Written(mail);
        PcMailPaper_Draw(work->font, &written, paper);
    } else
        PcMailPaper_DrawEnvelope(paper);
    Rise(motion, MOTION_PAPER + ((mail || erased ? index : NO_MAIL) << 16), 0, PC_UI_MOTION_TRAVEL, 0);
    DrawBelow(work, state, (PcUiRect){ paper.x, below, paper.width, frame.right.y + frame.right.height - below }, mail, index);
    return true;
}

static Uint16 Filter(Uint16 keys) {
    u32 state;
    const MailBoxWork *work = MailBox_GetNativeWork(&state);
    if (!work)
        return keys;
    PcUiInput_Sync(&input, work, state);
    Uint16 pressed;
    PcUiAction action;
    keys = PcUiInput_Read(&input, keys, &pressed, &action);
    const bool menu = Menu(work, state) != NULL;
    // The answers stand side by side here and one under another in the game's menu
    if (menu && keys & PAD_KEY_LEFT)
        keys = (Uint16)((keys & ~PAD_KEY_LEFT) | PAD_KEY_UP);
    if (menu && keys & PAD_KEY_RIGHT)
        keys = (Uint16)((keys & ~PAD_KEY_RIGHT) | PAD_KEY_DOWN);
    if (keys)
        GCTX_HIDSetUsingTouch(FALSE);
    // A click is a touch of the console's screen where the same thing stands (src/ov215/mb_ui.c, mb_main.c)
    if (action.kind == PC_UI_ACTION_ROW && state == MAILBOX_STATE_SELECT_MAIL)
        PcBoot_Tap(action.value % COLUMNS ? 192 : 64, 16 + 32 * (unsigned)(action.value / COLUMNS));
    if (action.kind == PC_UI_ACTION_TAB && state == MAILBOX_STATE_SELECT_MAIL)
        PcBoot_Tap(action.value ? 44 : 20, 180);
    if (action.kind == PC_UI_ACTION_MENU && menu)
        PcBoot_Tap(208, ((state == MAILBOX_STATE_WAIT_MENU ? 12 : 8) + 3 * (unsigned)action.value) * 8 + 12);
    return keys;
}
static bool Event(PcVideo *video, const SDL_Event *event) {
    u32 state;
    const MailBoxWork *work = MailBox_GetNativeWork(&state);
    if (!work)
        return false;
    PcUiInput_Sync(&input, work, state);
    return PcUiInput_Event(&input, video, event);
}
const PcScreen PcScreenMailbox = { .owner = Owner, .reset = Reset, .draw = Draw, .filter = Filter, .event = Event };
