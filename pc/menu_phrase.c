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

static Font *font;
static PcUiInput input;
static PcUiRepeat repeat;
// searchRow is the row of letters the cursor left for the buttons
static u32 wordStart, searchRow;
// The pages of words turned so far, and where the last one seen began
static u32 wordTurns, wordPage;
// The letters to a row, and the first of the three buttons beside them as the game numbers it
enum { LETTER_COLUMNS = 7, SEARCH_BUTTONS = 0xfc };
static void DrawPhrase(PMSInputNativeState *state) {
    font = state->font;
    bool trainer = PMSSelect_IsNativeRunning();
    PcUiMenuFrame frame = PcUiFrame_Panel(font, trainer ? "TRAINER" : "MAIL", "PHRASES",
                                          state->phase == PMS_NATIVE_EDIT         ? "EDIT PHRASE"
                                          : state->phase == PMS_NATIVE_CATEGORIES ? "CATEGORIES"
                                                                                  : "WORDS",
                                          trainer ? PC_UI_CATEGORY_TRAINER : PC_UI_CATEGORY_MAIL,
                                          "Arrows: Browse   {SELECT}: Categories/search   {L}/{R}: Word pages");
    // Section 13: two columns, each a panel. What follows was laid out 58 lower; the drawing origin lifts it, and
    // the columns' edges are taken from the frame.
    PcUiFrame_SubPanel(frame.left);
    PcUiFrame_SubPanel(frame.right);
    const float lx = frame.left.x + PC_UI_SPACE_LG, lw = frame.left.width - 2 * PC_UI_SPACE_LG, lr = lx + lw;
    const float rx = frame.right.x + PC_UI_SPACE_LG, rw = frame.right.width - 2 * PC_UI_SPACE_LG, rr = rx + rw;
    PcUi_Origin(0, -58);
    PcUi_LineLabel(font, state->mode == PMSI_MODE_SENTENCE ? "MESSAGE PREVIEW" : "CHOOSE A WORD", lx + 6, 177, lr,
                   PC_UI_DEFAULT_COLOR, PC_UI_TEXT_SECTION);
    if (state->mode == PMSI_MODE_SENTENCE)
        PcUi_RoleParagraph(font, state->preview, lx + 6, 220, lr, 304, PC_UI_INK, PC_UI_TEXT_BODY);
    else
        PcUi_LineText(font, state->words[0], lx + 6, 222, lr, PC_UI_INK, PC_UI_TEXT_CARD_TITLE);
    StrBuf *label = GFL_StrBufCreate(256, HEAPID_USER);
    if (state->phase == PMS_NATIVE_EDIT) {
        for (u32 i = 0; i < state->editCount && i < 2; i++) {
            float y = 335 + i * 65;
            PcUi_SkinControl(PC_MENU_LIGHT_ROW, (PcUiRect){ lx, y, lw, 50 },
                             !state->buttonFocused && state->editCursor == i, (PcUiAction){ PC_UI_ACTION_ROW, i });
            char title[32];
            SDL_snprintf(title, sizeof(title), "Word %u", i + 1);
            PcUi_LineLabel(font, title, lx + 18, y + 10, lx + 180, PC_UI_INK, PC_UI_TEXT_BODY);
            if (state->words[i][0] == 0xffff)
                PcUi_LineLabel(font, "Choose a word…", lx + 205, y + 10, lr - 19, PC_UI_INK, PC_UI_TEXT_BODY);
            else
                PcUi_LineText(font, state->words[i], lx + 205, y + 10, lr - 19, PC_UI_INK, PC_UI_TEXT_BODY);
        }
        if (state->mode == PMSI_MODE_SENTENCE && !state->fixedSentence) {
            PcUi_LineLabel(font, "Left / Right: Change the sentence", lx + 18, 517, lr, PC_UI_INK, PC_UI_TEXT_BODY);
        }
        PcUi_LineLabel(font, state->complete ? "READY TO USE" : "FILL IN THE WORDS", rx, 182, rr, PcUi_Category()->accent,
                       PC_UI_TEXT_BODY);
        PcUi_LineLabel(font, "Choose a highlighted", rx, 237, rr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        PcUi_LineLabel(font, "word to edit it.", rx, 270, rr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        const char *buttons[] = { "Use this phrase", "Cancel" };
        for (u32 i = 0; i < 2; i++) {
            bool selected = state->buttonFocused && state->button == i;
            PcUi_ButtonLabel(font, buttons[i], (PcUiRect){ rx, 492 + i * 48, rw, 36 }, selected,
                             (PcUiAction){ PC_UI_ACTION_CUSTOM, i });
        }
    } else if (state->phase == PMS_NATIVE_CATEGORIES) {
        u32 count = state->categoryMode ? PMSIInitial_GetCount() : 12;
        u32 columns = state->categoryMode ? LETTER_COLUMNS : 3;
        float width = SDL_floorf((lw - (columns - 1) * 8) / columns);
        for (u32 i = 0; i < count; i++) {
            float x = lx + (i % columns) * (width + 8), y = 322 + (i / columns) * 55;
            bool enabled = PMSInput_GetNativeCategory(i, label);
            PcUi_SkinControl(PC_MENU_LIGHT_ROW, (PcUiRect){ x, y, width, 46 }, state->category == i,
                             (PcUiAction){ enabled ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, i });
            PcUi_BoxText(font, GFL_StrBufGetStringPtr(label), (PcUiRect){ x, y, width, 46 }, 8,
                         enabled ? PC_UI_INK : PC_UI_DISABLED, PC_UI_TEXT_STAT_VALUE);
        }
        PcUi_LineLabel(font, state->categoryMode ? "SEARCH WORDS" : "WORD CATEGORIES", rx, 182, rr, PcUi_Category()->accent,
                       PC_UI_TEXT_BODY);
        if (state->categoryMode) {
            PMSInput_GetSearchInputStr(PMSInput_GetNativeWork(), label);
            PcUi_LineText(font, GFL_StrBufGetStringPtr(label), rx, 237, rr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_VALUE);
            const char *buttons[] = { "Search", "Erase letter", "Back" };
            for (u32 i = 0; i < 3; i++) {
                bool selected = state->category == SEARCH_BUTTONS + i;
                PcUi_ButtonLabel(font, buttons[i], (PcUiRect){ rx, 420 + i * 48, rw, 36 }, selected,
                                 (PcUiAction){ PC_UI_ACTION_ROW, SEARCH_BUTTONS + i });
            }
        } else {
            PcUi_LineLabel(font, PcUi_Hint("{SELECT}: Search by letter"), rx, 237, rr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
            PcUi_LineLabel(font, PcUi_Hint("{B}: Return to phrase"), rx, 285, rr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        }
    } else {
        if (state->cursor < state->count) {
            if (state->cursor < wordStart)
                wordStart = state->cursor;
            if (state->cursor >= wordStart + 12)
                wordStart = state->cursor - 10;
        }
        wordStart &= ~1u;
        for (u32 row = 0; row < 12 && wordStart + row < state->count; row++) {
            u32 index = wordStart + row;
            float wordWidth = SDL_floorf((lw - 8) / 2), x = lx + (row % 2) * (wordWidth + 8), y = 310 + (row / 2) * 48;
            PMSInput_GetCategoryWord(PMSInput_GetNativeWork(), index, label);
            PcUi_SkinControl(PC_MENU_LIGHT_ROW, (PcUiRect){ x, y, wordWidth, 44 }, state->cursor == index,
                             (PcUiAction){ PC_UI_ACTION_ROW, index });
            PcUi_LineText(font, GFL_StrBufGetStringPtr(label), x + 15, y + 9, x + wordWidth - 15, PC_UI_INK, PC_UI_TEXT_BODY);
        }
        char count[64];
        SDL_snprintf(count, sizeof(count), "%u %s", state->count, state->count == 1 ? "WORD" : "WORDS");
        PcUi_LineLabel(font, count, rx, 182, rr, PcUi_Category()->accent, PC_UI_TEXT_BODY);
        PcUi_LineLabel(font, PcUi_Hint("{A}: Use selected word"), rx, 246, rr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        PcUi_LineLabel(font, PcUi_Hint("{B}: Back to categories"), rx, 286, rr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        PcUi_LineLabel(font, PcUi_Hint("{L}/{R}: Previous/next page"), rx, 326, rr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_LABEL);
    }
    GFL_StrBufFree(label);
    PcUi_Origin(0, 0);
    // A jump of more than the one row that moving the cursor scrolls by is a page
    if (SDL_abs((int)wordStart - (int)wordPage) > 2)
        wordTurns++;
    wordPage = wordStart;
    PcUiFrame_Page(state->phase | state->categoryMode << 8 | wordTurns << 16, frame.content);
}

static void Sync(const PMSInputNativeState *state) {
    PcUiInput_Sync(&input, PMSInput_GetNativeWork(), state->phase | (state->categoryMode << 8));
}
void PcMenuPhrase_Reset(void) {
    input = (PcUiInput){ 0 };
    repeat = (PcUiRepeat){ 0 };
    wordStart = searchRow = wordTurns = wordPage = 0;
}
bool PcMenuPhrase_Draw(void) {
    PMSInputNativeState state;
    if (!PMSInput_GetNativeState(&state))
        return false;
    Sync(&state);
    PcUi_BeginControls(input.owner, input.phase);
    DrawPhrase(&state);
    return true;
}
bool PcMenuPhrase_HandleEvent(PcVideo *video, const SDL_Event *event) {
    PMSInputNativeState state;
    if (!PMSInput_GetNativeState(&state))
        return false;
    Sync(&state);
    return PcUiInput_Event(&input, video, event);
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
            const u32 first = (button || searchRow ? button + 1 : 0) * LETTER_COLUMNS;
            to = steps & PAD_KEY_LEFT ? first + SDL_min((u32)LETTER_COLUMNS, count - first) - 1 : first;
        } else
            to = SEARCH_BUTTONS + PcUi_GridMove(button, 3, 1, steps);
    } else {
        const u32 column = at % LETTER_COLUMNS, row = at / LETTER_COLUMNS;
        const u32 last = SDL_min((u32)LETTER_COLUMNS, count - row * LETTER_COLUMNS) - 1;
        if (across && column == (steps & PAD_KEY_LEFT ? 0 : last)) {
            searchRow = row;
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
Uint16 PcMenuPhrase_FilterKeys(Uint16 keys) {
    PMSInputNativeState state;
    if (!PMSInput_GetNativeState(&state))
        return keys;
    Sync(&state);
    Uint16 pressed;
    PcUiAction action;
    keys = PcUiInput_Read(&input, keys, &pressed, &action);
    const Uint16 steps = PcUiRepeat_Read(&repeat, keys);
    if (state.phase == PMS_NATIVE_WORDS) {
        // Two words to a row; the game stops at the list's ends
        keys &= ~PAD_PLUS_KEY_MASK;
        if (steps && state.ready)
            MoveTo(state.cursor, PcUi_GridMove(state.cursor < state.count ? state.cursor : 0, state.count, 2, steps));
    } else if (state.phase == PMS_NATIVE_CATEGORIES && state.categoryMode) {
        keys &= ~PAD_PLUS_KEY_MASK;
        if (steps && state.ready)
            MoveSearch(&state, steps);
    } else if (state.phase == PMS_NATIVE_EDIT && state.mode == PMSI_MODE_WORD)
        keys = (keys & ~PAD_PLUS_KEY_MASK) | WordKeys(&state, steps);
    else if (state.phase == PMS_NATIVE_EDIT && state.mode == PMSI_MODE_SENTENCE)
        // Left and right change the sentence, and are left as they are
        keys = (keys & ~(PAD_KEY_UP | PAD_KEY_DOWN)) | (steps & (PAD_KEY_UP | PAD_KEY_DOWN));
    else
        // The game repeats by its own timing: it is given each of the port's steps as a press instead
        keys = (keys & ~PAD_PLUS_KEY_MASK) | steps;
    if (action.kind == PC_UI_ACTION_ROW) {
        if (PMSInput_SelectNative(action.value))
            keys |= PAD_BUTTON_A;
        else if (state.ready && state.phase == PMS_NATIVE_EDIT && (u32)action.value < state.editCount)
            // A clicked word's categories open with no key, and so unheard
            PcUi_Sound(PC_UI_SOUND_CHOOSE);
    }
    if (action.kind == PC_UI_ACTION_CUSTOM) {
        PMSInput_NativeConfirm(action.value != 0);
        // The game sounds these only for its own keys and touches
        if (state.ready && state.phase == PMS_NATIVE_EDIT)
            PcUi_Sound(action.value ? PC_UI_SOUND_BACK : state.complete ? PC_UI_SOUND_CHOOSE : PC_UI_SOUND_REFUSE);
    }
    GCTX_HIDSetUsingTouch(FALSE);
    return keys;
}
