#include "app/pms_input.h"
#include "app/pms_select.h"
#include "app/pmsi_initial_data.h"
#include "constants/sound.h"
#include "gfl/heap.h"
#include "gfl/key.h"
#include "gfl/sound.h"
#include "gfl/str.h"
#include "gfl/ui.h"
#include "menu_apps.h"
#include "system/pmsi_param.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_widgets.h"
#include <math.h>

// The letters to a row, and the first of the three buttons beside them as the game numbers it
enum { LETTER_COLUMNS = 7, SEARCH_BUTTONS = 0xfc };
// How many of the words are shown, two to a row
enum { WORDS_SHOWN = 12 };

static struct {
    PcUiInput input;
    PcUiRepeat repeat;
    // searchRow is the row of letters the cursor left for the buttons
    u32 wordStart, searchRow;
} phrase;

static bool State(PMSInputNativeState *state) {
    if (!PMSInput_GetNativeState(state))
        return false;
    PcUiInput_Sync(&phrase.input, PMSInput_GetNativeWork(), state->phase | (state->categoryMode << 8));
    return true;
}

// The two columns, each by its left edge and width, and a string for what each phase asks the game for
typedef struct {
    float lx, lw, rx, rw;
    StrBuf *label;
} Page;

// A line of the right column
static void Note(Font *font, const Page *page, const char *text, float y, u32 color, PcUiTextRole role) {
    PcUi_LineLabel(font, text, page->rx, y, page->rx + page->rw, color, role);
}

// The phrase's words, to be chosen one at a time, and Use and Cancel
static void DrawEdit(const PMSInputNativeState *state, const Page *page) {
    Font *font = state->font;
    const float lx = page->lx, lr = lx + page->lw;
    for (u32 i = 0; i < state->editCount && i < SDL_arraysize(state->words); i++) {
        const float y = 335 + i * 65;
        PcUi_SkinControl(PC_MENU_LIGHT_ROW, (PcUiRect){ lx, y, page->lw, 50 },
                         !state->buttonFocused && state->editCursor == i, (PcUiAction){ PC_UI_ACTION_ROW, i });
        char title[32];
        SDL_snprintf(title, sizeof(title), "Word %u", i + 1);
        PcUi_LineLabel(font, title, lx + 18, y + 10, lx + 180, PC_UI_INK, PC_UI_TEXT_BODY);
        if (state->words[i][0] == 0xffff)
            PcUi_LineLabel(font, "Choose a word…", lx + 205, y + 10, lr - 19, PC_UI_INK, PC_UI_TEXT_BODY);
        else
            PcUi_LineText(font, state->words[i], lx + 205, y + 10, lr - 19, PC_UI_INK, PC_UI_TEXT_BODY);
    }
    if (state->mode == PMSI_MODE_SENTENCE && !state->fixedSentence)
        PcUi_LineLabel(font, "Left / Right: Change the sentence", lx + 18, 517, lr, PC_UI_INK, PC_UI_TEXT_BODY);
    Note(font, page, state->complete ? "READY TO USE" : "FILL IN THE WORDS", 182, PcUi_Category()->accent,
         PC_UI_TEXT_BODY);
    Note(font, page, "Choose a highlighted", 237, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    Note(font, page, "word to edit it.", 270, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    static const char *const labels[] = { "Use this phrase", "Cancel" };
    for (u32 i = 0; i < SDL_arraysize(labels); i++)
        PcUi_ButtonLabel(font, labels[i], (PcUiRect){ page->rx, 492 + i * 48, page->rw, 36 },
                         state->buttonFocused && state->button == i, (PcUiAction){ PC_UI_ACTION_CUSTOM, i });
}

// The word categories, or the letters to search by
static void DrawCategories(const PMSInputNativeState *state, const Page *page) {
    Font *font = state->font;
    const u32 count = state->categoryMode ? PMSIInitial_GetCount() : 12;
    const u32 columns = state->categoryMode ? LETTER_COLUMNS : 3;
    const float width = floorf((page->lw - (columns - 1) * 8) / columns);
    for (u32 i = 0; i < count; i++) {
        const PcUiRect cell = { page->lx + (i % columns) * (width + 8), 322 + (i / columns) * 55, width, 46 };
        const bool enabled = PMSInput_GetNativeCategory(i, page->label);
        PcUi_SkinControl(PC_MENU_LIGHT_ROW, cell, state->category == i,
                         (PcUiAction){ enabled ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, i });
        PcUi_BoxText(font, GFL_StrBufGetStringPtr(page->label), cell, 8, enabled ? PC_UI_INK : PC_UI_DISABLED,
                     PC_UI_TEXT_STAT_VALUE);
    }
    Note(font, page, state->categoryMode ? "SEARCH WORDS" : "WORD CATEGORIES", 182, PcUi_Category()->accent,
         PC_UI_TEXT_BODY);
    if (!state->categoryMode) {
        Note(font, page, PcUi_Hint("{SELECT}: Search by letter"), 237, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        Note(font, page, PcUi_Hint("{B}: Return to phrase"), 285, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        return;
    }
    PMSInput_GetSearchInputStr(PMSInput_GetNativeWork(), page->label);
    PcUi_LineText(font, GFL_StrBufGetStringPtr(page->label), page->rx, 237, page->rx + page->rw, PC_UI_DEFAULT_COLOR,
                  PC_UI_TEXT_VALUE);
    static const char *const labels[] = { "Search", "Erase letter", "Back" };
    for (u32 i = 0; i < SDL_arraysize(labels); i++)
        PcUi_ButtonLabel(font, labels[i], (PcUiRect){ page->rx, 420 + i * 48, page->rw, 36 },
                         state->category == SEARCH_BUTTONS + i,
                         (PcUiAction){ PC_UI_ACTION_ROW, SEARCH_BUTTONS + i });
}

// The words of a category, two to a row, scrolled to hold the cursor
static void DrawWords(const PMSInputNativeState *state, const Page *page) {
    Font *font = state->font;
    if (state->cursor < state->count) {
        if (state->cursor < phrase.wordStart)
            phrase.wordStart = state->cursor;
        if (state->cursor >= phrase.wordStart + WORDS_SHOWN)
            phrase.wordStart = state->cursor - (WORDS_SHOWN - 2);
    }
    phrase.wordStart &= ~1u;
    const float width = floorf((page->lw - 8) / 2);
    for (u32 slot = 0; slot < WORDS_SHOWN && phrase.wordStart + slot < state->count; slot++) {
        const u32 index = phrase.wordStart + slot;
        const float x = page->lx + (slot % 2) * (width + 8), y = 310 + (slot / 2) * 48;
        PMSInput_GetCategoryWord(PMSInput_GetNativeWork(), index, page->label);
        PcUi_SkinControl(PC_MENU_LIGHT_ROW, (PcUiRect){ x, y, width, 44 }, state->cursor == index,
                         (PcUiAction){ PC_UI_ACTION_ROW, index });
        PcUi_LineText(font, GFL_StrBufGetStringPtr(page->label), x + 15, y + 9, x + width - 15, PC_UI_INK,
                      PC_UI_TEXT_BODY);
    }
    char count[64];
    SDL_snprintf(count, sizeof(count), "%u %s", state->count, state->count == 1 ? "WORD" : "WORDS");
    Note(font, page, count, 182, PcUi_Category()->accent, PC_UI_TEXT_BODY);
    Note(font, page, PcUi_Hint("{A}: Use selected word"), 246, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    Note(font, page, PcUi_Hint("{B}: Back to categories"), 286, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    Note(font, page, PcUi_Hint("{L}/{R}: Previous/next page"), 326, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_LABEL);
}

static void DrawPhrase(const PMSInputNativeState *state) {
    static const struct {
        const char *title;
        void (*draw)(const PMSInputNativeState *state, const Page *page);
    } pages[] = { [PMS_NATIVE_EDIT] = { "EDIT PHRASE", DrawEdit },
                  [PMS_NATIVE_CATEGORIES] = { "CATEGORIES", DrawCategories },
                  [PMS_NATIVE_WORDS] = { "WORDS", DrawWords } };
    Font *font = state->font;
    const bool trainer = PMSSelect_IsNativeRunning();
    PcUiMenuFrame frame = PcUiFrame_Panel(font, trainer ? "TRAINER" : "MAIL", "PHRASES", pages[state->phase].title,
                                          trainer ? PC_UI_CATEGORY_TRAINER : PC_UI_CATEGORY_MAIL,
                                          "Arrows: Browse   {SELECT}: Categories/search   {L}/{R}: Word pages");
    // Section 13: two columns, each a panel. What follows was laid out 58 lower; the drawing origin lifts it, and
    // the columns' edges are taken from the frame.
    PcUiFrame_SubPanel(frame.left);
    PcUiFrame_SubPanel(frame.right);
    Page page = { .lx = frame.left.x + PC_UI_SPACE_LG,
                  .lw = frame.left.width - 2 * PC_UI_SPACE_LG,
                  .rx = frame.right.x + PC_UI_SPACE_LG,
                  .rw = frame.right.width - 2 * PC_UI_SPACE_LG };
    const float lr = page.lx + page.lw;
    PcUi_Origin(0, -58);
    const bool sentence = state->mode == PMSI_MODE_SENTENCE;
    PcUi_LineLabel(font, sentence ? "MESSAGE PREVIEW" : "CHOOSE A WORD", page.lx + 6, 177, lr, PC_UI_DEFAULT_COLOR,
                   PC_UI_TEXT_SECTION);
    if (sentence)
        PcUi_RoleParagraph(font, state->preview, page.lx + 6, 220, lr, 304, PC_UI_INK, PC_UI_TEXT_BODY);
    else
        PcUi_LineText(font, state->words[0], page.lx + 6, 222, lr, PC_UI_INK, PC_UI_TEXT_CARD_TITLE);
    page.label = GFL_StrBufCreate(256, HEAPID_USER);
    pages[state->phase].draw(state, &page);
    GFL_StrBufFree(page.label);
    PcUi_Origin(0, 0);
}

void PcMenuPhrase_Reset(void) {
    SDL_zero(phrase);
}

bool PcMenuPhrase_Draw(void) {
    PMSInputNativeState state;
    if (!State(&state))
        return false;
    PcUi_BeginControls(phrase.input.owner, phrase.input.phase);
    DrawPhrase(&state);
    return true;
}

bool PcMenuPhrase_HandleEvent(PcVideo *video, const SDL_Event *event) {
    PMSInputNativeState state;
    return State(&state) && PcUiInput_Event(&phrase.input, video, event);
}

static void MoveTo(u32 from, u32 to) {
    if (to != from && PMSInput_SelectNative(to))
        GFL_SndSEPlay(SEQ_SE_SELECT1);
}
// Search by letter, as drawn: seven letters to a row (the game's own moves are for the console's ten) and Search,
// Erase and Back in a column at their right, each level with a row
static void MoveSearch(const PMSInputNativeState *state, Uint16 steps) {
    const u32 count = PMSIInitial_GetCount(), at = state->category;
    const bool across = !(steps & (PAD_KEY_UP | PAD_KEY_DOWN));
    u32 to;
    if (at >= SEARCH_BUTTONS) {
        const u32 button = at - SEARCH_BUTTONS;
        if (across) {
            const u32 first = (button || phrase.searchRow ? button + 1 : 0) * LETTER_COLUMNS;
            to = steps & PAD_KEY_LEFT ? first + SDL_min((u32)LETTER_COLUMNS, count - first) - 1 : first;
        } else
            to = SEARCH_BUTTONS + PcUi_GridMove(button, 3, 1, steps);
    } else {
        const u32 column = at % LETTER_COLUMNS, row = at / LETTER_COLUMNS;
        const u32 last = SDL_min((u32)LETTER_COLUMNS, count - row * LETTER_COLUMNS) - 1;
        if (across && column == (steps & PAD_KEY_LEFT ? 0 : last)) {
            phrase.searchRow = row;
            to = SEARCH_BUTTONS + (row ? row - 1 : 0);
        } else
            to = PcUi_GridMove(at, count, LETTER_COLUMNS, steps);
    }
    MoveTo(at, to);
}
// One word at the left, Use and Cancel in a column at its right. The game has one run of all three for up and down, so
// each press is given to it as the key that goes where it should.
static Uint16 WordKeys(const PMSInputNativeState *state, Uint16 steps) {
    const bool across = steps & (PAD_KEY_LEFT | PAD_KEY_RIGHT);
    if (!steps)
        return 0;
    if (!state->buttonFocused)
        return across ? PAD_KEY_DOWN : 0;
    // From Use, down is Cancel and up is the word; from Cancel, up is Use and down is the word
    return (state->button == 0) != across ? PAD_KEY_DOWN : PAD_KEY_UP;
}

// The keys as the game is to get them; where the port's layout is not the game's, it moves the cursor itself
static Uint16 SteerKeys(const PMSInputNativeState *state, Uint16 keys) {
    const Uint16 steps = PcUiRepeat_Read(&phrase.repeat, keys);
    if (state->phase == PMS_NATIVE_WORDS) {
        // Two words to a row; the game stops at the list's ends
        if (steps && state->ready)
            MoveTo(state->cursor,
                   PcUi_GridMove(state->cursor < state->count ? state->cursor : 0, state->count, 2, steps));
        return keys & ~PAD_PLUS_KEY_MASK;
    }
    if (state->phase == PMS_NATIVE_CATEGORIES && state->categoryMode) {
        if (steps && state->ready)
            MoveSearch(state, steps);
        return keys & ~PAD_PLUS_KEY_MASK;
    }
    if (state->phase == PMS_NATIVE_EDIT && state->mode == PMSI_MODE_WORD)
        return (keys & ~PAD_PLUS_KEY_MASK) | WordKeys(state, steps);
    if (state->phase == PMS_NATIVE_EDIT && state->mode == PMSI_MODE_SENTENCE)
        // Left and right change the sentence, and are left as they are
        return (keys & ~(PAD_KEY_UP | PAD_KEY_DOWN)) | (steps & (PAD_KEY_UP | PAD_KEY_DOWN));
    // The game repeats by its own timing: it is given each of the port's steps as a press instead
    return (keys & ~PAD_PLUS_KEY_MASK) | steps;
}

// Does what was clicked; true when the game is then to be told to confirm it
static bool Click(const PMSInputNativeState *state, PcUiAction action) {
    const bool editing = state->ready && state->phase == PMS_NATIVE_EDIT;
    if (action.kind == PC_UI_ACTION_ROW) {
        if (PMSInput_SelectNative(action.value))
            return true;
        // A clicked word's categories open with no key, and so unheard
        if (editing && (u32)action.value < state->editCount)
            PcUi_Sound(PC_UI_SOUND_CHOOSE);
    } else if (action.kind == PC_UI_ACTION_CUSTOM) {
        PMSInput_NativeConfirm(action.value != 0);
        // The game sounds these only for its own keys and touches
        if (editing)
            PcUi_Sound(action.value     ? PC_UI_SOUND_BACK
                       : state->complete ? PC_UI_SOUND_CHOOSE
                                        : PC_UI_SOUND_REFUSE);
    }
    return false;
}

Uint16 PcMenuPhrase_FilterKeys(Uint16 keys) {
    PMSInputNativeState state;
    if (!State(&state))
        return keys;
    Uint16 pressed;
    PcUiAction action;
    keys = PcUiInput_Read(&phrase.input, keys, &pressed, &action);
    keys = SteerKeys(&state, keys);
    if (Click(&state, action))
        keys |= PAD_BUTTON_A;
    GCTX_HIDSetUsingTouch(FALSE);
    return keys;
}
