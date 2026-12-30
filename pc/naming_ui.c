#include "naming_ui.h"
#include "app/name_entry.h"
#include "gfl/key.h"
#include "gfl/proc.h"
#include "gx_backend.h"
#include "party_view.h"
#include "settings.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_widgets.h"
#include <math.h>

// What a click or a key asks of the keyboard: a position on it, or one of these
enum { PRESS_KIND = 1000, PRESS_CHAR = 2000 };
static int presses[32];
static unsigned pressCount;
static SDL_Window *typing;
static int owner;
// Arrows clicked in the footer, read once with the pad, and the name being entered: presses queued for one name are
// never fed to the next
static Uint16 clickedPad;
// The pad of the tick before: all of it held while no name is entered, so that what is still down then is not a press
static Uint16 previousPad = PC_UI_KEYS_CARRIED;
static const void *session;
// The keys as they were last drawn, row by row from the keyboards' tabs down to OK, and the one the cursor is on. The
// port lays the characters out in rows of its own, so it keeps the cursor too: the game's stays where it was.
typedef struct {
    PcUiRect rect;
    int press;
    u8 row;
} NamingKey;
static NamingKey keys[112];
static unsigned keyCount, cursor;
static u32 shownKeyboard = ~0u;
// Where a move up or down left the cursor, and the place across the screen it is following: rows differ in their widths,
// and a run of moves goes back to its own column after a wide key
static unsigned landed = ~0u;
static float column;

static void AddKey(PcUiRect rect, int press, unsigned row) {
    if (keyCount < SDL_arraysize(keys))
        keys[keyCount++] = (NamingKey){ rect, press, (u8)row };
}
// The key of a row that stands nearest under or over a place across the screen
static int NearestInRow(unsigned row, float x) {
    int best = -1;
    for (unsigned i = 0; i < keyCount; i++) {
        float middle = keys[i].rect.x + keys[i].rect.width / 2;
        if (keys[i].row == row && (best < 0 || fabsf(middle - x) <
                                                   fabsf(keys[best].rect.x + keys[best].rect.width / 2 - x)))
            best = (int)i;
    }
    return best;
}
static void MoveCursor(Uint16 direction) {
    if (!keyCount)
        return;
    cursor = SDL_min(cursor, keyCount - 1);
    unsigned row = keys[cursor].row, rows = keys[keyCount - 1].row + 1;
    if (direction & (PAD_KEY_LEFT | PAD_KEY_RIGHT)) {
        // Along the row, and round its ends
        unsigned first = cursor, last = cursor;
        while (first && keys[first - 1].row == row)
            first--;
        while (last + 1 < keyCount && keys[last + 1].row == row)
            last++;
        if (direction & PAD_KEY_LEFT)
            cursor = cursor == first ? last : cursor - 1;
        else
            cursor = cursor == last ? first : cursor + 1;
        landed = ~0u;
        return;
    }
    if (cursor != landed)
        column = keys[cursor].rect.x + keys[cursor].rect.width / 2;
    int next = NearestInRow((row + (direction & PAD_KEY_UP ? rows - 1 : 1)) % rows, column);
    if (next >= 0)
        cursor = landed = (unsigned)next;
}
static void CursorTo(int press) {
    for (unsigned i = 0; i < keyCount; i++)
        if (keys[i].press == press)
            cursor = i;
}

// The game's keyboard as it stands, while the name entry is what runs
static bool Read(NameEntryNativeState *state) {
    return GCTX_ProcMgrCurrentFunctions() == &NAME_ENTRY_PROC_FUNCTIONS && NameEntry_GetNativeState(state);
}
bool PcNamingUi_IsActive(void) {
    NameEntryNativeState state;
    return Read(&state);
}

static void Press(int press) {
    if (pressCount < SDL_arraysize(presses))
        presses[pressCount++] = press;
}
static void PressNextKeyboard(const NameEntryNativeState *state) {
    Press(PRESS_KIND + NAME_ENTRY_KEY_TYPE + (int)((state->keyboard + 1) % 4));
}

bool PcNamingUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    NameEntryNativeState state;
    if (!Read(&state))
        return false;
    if (event->type == SDL_EVENT_TEXT_INPUT) {
        const char *text = event->text.text;
        while (*text) {
            Uint32 c = SDL_StepUTF8(&text, NULL);
            if (c && c < 0xffff && NameEntry_HasNativeChar((u16)c))
                Press(PRESS_CHAR + (int)c);
        }
        return true;
    }
    if (event->type == SDL_EVENT_KEY_DOWN) {
        switch (event->key.scancode) {
        case SDL_SCANCODE_RETURN:
        case SDL_SCANCODE_KP_ENTER:
            if (!event->key.repeat)
                Press(PRESS_KIND + NAME_ENTRY_KEY_OK);
            break;
        case SDL_SCANCODE_BACKSPACE:
        case SDL_SCANCODE_DELETE:
            Press(PRESS_KIND + NAME_ENTRY_KEY_BACKSPACE);
            break;
        case SDL_SCANCODE_TAB:
            if (!event->key.repeat && !state.locked)
                PressNextKeyboard(&state);
            break;
        default:
            break;
        }
        return true;
    }
    if (event->type != SDL_EVENT_MOUSE_BUTTON_DOWN || event->button.button != SDL_BUTTON_LEFT)
        return false;
    PcUiAction action = PcUi_PointerAction(video, event, &owner, 0);
    if (action.kind == PC_UI_ACTION_CUSTOM) {
        Press(action.value);
        CursorTo(action.value);
    }
    else if (action.kind == PC_UI_ACTION_KEY) {
        // The footer's hints are the pad's buttons: each does here what the button does
        if (action.value == PAD_BUTTON_START)
            Press(PRESS_KIND + NAME_ENTRY_KEY_OK);
        else if (action.value == PAD_BUTTON_B)
            Press(PRESS_KIND + NAME_ENTRY_KEY_BACKSPACE);
        else if (action.value == PAD_BUTTON_SELECT && !state.locked)
            PressNextKeyboard(&state);
        else if (action.value == PAD_BUTTON_A && cursor < keyCount)
            Press(keys[cursor].press);
        else
            clickedPad |= (Uint16)action.value & (PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT);
    }
    return true;
}

// The pad as the game's keyboard is to read it. The arrows and the button that types move and press the port's own
// cursor, so the game sees neither; what erases, changes the keyboard and jumps to OK it still reads itself.
Uint16 PcNamingUi_Pad(void) {
    static unsigned held;
    const bool *down = SDL_GetKeyboardState(NULL);
    Uint16 pad = PcSettings_MenuGamepad() | clickedPad;
    clickedPad = 0;
    if (down[SDL_SCANCODE_UP])
        pad |= PAD_KEY_UP;
    if (down[SDL_SCANCODE_DOWN])
        pad |= PAD_KEY_DOWN;
    if (down[SDL_SCANCODE_LEFT])
        pad |= PAD_KEY_LEFT;
    if (down[SDL_SCANCODE_RIGHT])
        pad |= PAD_KEY_RIGHT;
    const Uint16 arrows = PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT;
    Uint16 pressed = pad & ~previousPad;
    // A held arrow goes on after a moment, as the game's cursor did
    held = (pad & arrows) && (pad & arrows) == (previousPad & arrows) ? held + 1 : 0;
    if (PcUi_RepeatHeld(held))
        pressed |= pad & arrows;
    previousPad = pad;
    // One move, also with two arrows down
    for (Uint16 direction = PAD_KEY_RIGHT; direction <= PAD_KEY_DOWN; direction <<= 1)
        if (pressed & direction) {
            const unsigned was = cursor;
            MoveCursor(direction);
            // The game sees no arrow, so the port's cursor is the port's to sound
            if (cursor != was)
                PcUi_Sound(PC_UI_SOUND_MOVE);
            break;
        }
    if ((pressed & PAD_BUTTON_A) && cursor < keyCount)
        Press(keys[cursor].press);
    if (pressed & PAD_BUTTON_START)
        CursorTo(PRESS_KIND + NAME_ENTRY_KEY_OK);
    return pad & ~(arrows | PAD_BUTTON_A);
}

// One press a frame, once the keyboard takes input again
static void Feed(const NameEntryNativeState *state) {
    if (!pressCount || !state->ready)
        return;
    int press = presses[0];
    SDL_memmove(presses, presses + 1, --pressCount * sizeof(presses[0]));
    if (press >= PRESS_CHAR)
        NameEntry_PressNativeChar((u16)(press - PRESS_CHAR));
    else if (press >= PRESS_KIND) {
        NameEntry_PressNativeKind(press - PRESS_KIND);
        // The keys change under a new page and the name is over after OK: what was queued behind either was aimed
        // at keys that are no longer there
        if (press - PRESS_KIND != NAME_ENTRY_KEY_BACKSPACE)
            pressCount = 0;
    } else
        NameEntry_PressNativeKey(press % 32, press / 32);
}

// A key with what it says in its middle, lit while the cursor is on it. Every key is one of the cursor's places.
static void Key(Font *font, const char *label, const u16 *text, PcUiRect rect, unsigned look, int press,
                PcUiTextRole role, unsigned row) {
    if (keyCount == cursor && look != 2)
        look = 1;
    AddKey(rect, press, row);
    PcUi_SkinControl(PC_MENU_NAMING_KEY, rect, look, (PcUiAction){ PC_UI_ACTION_CUSTOM, press });
    if (label)
        PcUi_BoxLabel(font, label, rect, 6, PC_UI_WHITE, role);
    else if (text)
        PcUi_BoxText(font, text, rect, 4, PC_UI_WHITE, role);
}

// No name is entered: nothing of the last one is left for the next
static void Forget(void) {
    if (typing)
        SDL_StopTextInput(typing);
    typing = NULL;
    pressCount = 0;
    clickedPad = 0;
    previousPad = PC_UI_KEYS_CARRIED;
    session = NULL;
    keyCount = 0;
    shownKeyboard = ~0u;
}

// Section 11's numbers, from pc/ui_theme.h: everything stands between the same two edges
enum { LEFT = PC_UI_KEYBOARD_LEFT, RIGHT = PC_UI_KEYBOARD_RIGHT, GAP = PC_UI_KEYBOARD_GAP };

// What is being named, how much of it is filled, the picture of a Pokémon being named and the game's question
static void DrawHeader(const NameEntryNativeState *state, float contentLeft) {
    static const char *const titles[] = { "YOUR NAME", "NICKNAME",        "BOX NAME", "RIVAL'S NAME", "FRIEND'S NAME",
                                          "GREETING",  "THANKS",          "MESSAGE",  "AVENUE NAME",  "TITLE",
                                          "PHRASE",    "PASSWORD",        "ID",       "PHRASE",       "MESSAGE",
                                          "MESSAGE",   "NICKNAME" };
    Font *font = state->font;
    const PcUiRect header = { PC_UI_KEYBOARD_LEFT, PC_UI_KEYBOARD_PANEL_TOP, RIGHT - LEFT, PC_UI_KEYBOARD_HEADER };
    const float tabMiddle = PC_UI_KEYBOARD_TAB_TOP + PC_UI_KEYBOARD_TAB_HEIGHT / 2.0f;
    u32 mode = state->param->mode;
    // The header: what is being named 16 in from the panel's edge, how much of it is filled 16 from the other
    float headerScale = PcUi_Style(PC_UI_TEXT_SECTION)->scale;
    float headerTop = PcUi_RoleLineTop(font, PC_UI_TEXT_SECTION, headerScale, header.y + header.height / 2);
    PcUi_RoleLabel(font, mode < SDL_arraysize(titles) ? titles[mode] : "NAME", header.x, headerTop, 700,
                   headerTop + 16 * headerScale + 1, PC_UI_WHITE, PC_UI_TEXT_SECTION);
    char filled[16];
    SDL_snprintf(filled, sizeof(filled), "%u / %u", (unsigned)state->length, (unsigned)state->maxLength);
    PcUi_RightLabel(font, filled, 900, headerTop, RIGHT, headerTop + 16 * headerScale + 1,
                    state->length == state->maxLength ? PC_UI_ACCENT : PC_UI_WHITE, PC_UI_TEXT_SECTION);

    if (state->param->pkm) {
        // (116, 128, 80, 80), the picture at its own size and shape on the square's middle, (156, 168)
        const PcUiRect portrait = { LEFT, PC_UI_KEYBOARD_TAB_TOP, PC_UI_KEYBOARD_PORTRAIT, PC_UI_KEYBOARD_PORTRAIT };
        PcMenuSkin_Add(PC_MENU_NAMING_KEY, portrait.x, portrait.y, portrait.width, portrait.height, 2 | PC_MENU_SKIN_FRAME);
        PcPartyView_DrawIcon(state->param->pkm, portrait.x + (portrait.width - 64) / 2,
                             portrait.y + (portrait.height - 64) / 2);
    }
    // The question shares the tabs' line, at the left
    const u16 *prompt;
    Font *promptFont;
    if (NameEntry_GetNativePrompt(&prompt, &promptFont) && prompt[0] != 0xffff) {
        float scale = PcUi_Style(PC_UI_TEXT_BODY)->scale;
        float top = PcUi_RoleLineTop(font, PC_UI_TEXT_BODY, scale, tabMiddle);
        PcUi_RoleText(font, prompt, contentLeft, top, RIGHT - 5 * (PC_UI_KEYBOARD_TAB_WIDTH + GAP), top + 16 * scale + 1,
                      PC_UI_WHITE, PC_UI_TEXT_BODY);
    }
}

// The name 12 in from the field's edge, the cursor after it and a mark for each place still free
static void DrawName(const NameEntryNativeState *state, PcUiRect field) {
    Font *font = state->font;
    u16 name[16];
    u32 length = SDL_min(state->length, SDL_arraysize(name) - 1);
    SDL_memcpy(name, state->text, length * sizeof(u16));
    name[length] = 0xffff;
    PcMenuSkin_Add(PC_MENU_NAMING_KEY, field.x, field.y, field.width, field.height, 3 | PC_MENU_SKIN_FRAME);
    float nameScale = PcUi_Style(PC_UI_TEXT_CARD_TITLE)->scale;
    float nameTop = PcUi_RoleLineTop(font, PC_UI_TEXT_CARD_TITLE, nameScale, field.y + field.height / 2);
    float x = field.x + PC_UI_SPACE_MD + PcUi_RoleTextWidth(font, name, PC_UI_TEXT_CARD_TITLE);
    PcUi_RoleText(font, name, field.x + PC_UI_SPACE_MD, nameTop, RIGHT - PC_UI_SPACE_MD, nameTop + 16 * nameScale + 1,
                  PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
    if (state->length < state->maxLength && PcUi_Blink(1000))
        PcUi_Solid(x + 2, field.y + 8, 3, field.height - 16, PC_UI_ACCENT, 1);
    for (u32 i = state->length; i < state->maxLength; i++)
        PcUi_Solid(x + 10 + (i - state->length) * 22, field.y + field.height - 8, 16, 2, PC_UI_MUTED, 1);
}

// The characters of the keyboard that is up, laid out in the port's rows, and the keys beside them that it has
typedef struct {
    struct {
        u16 c;
        u8 x, y, row;
    } found[96];
    unsigned count, rows, columns;
    bool tabs[4], shift;
} Characters;

// In the order the console's keyboard has them. The keyboard laid out as a typewriter's keeps its rows; the others run
// on from row to row, so that no place stands empty between two characters.
static void ReadCharacters(const NameEntryNativeState *state, Characters *out) {
    unsigned count = 0, rows = 0, columns = 0, length = 0;
    const bool typewriter = state->keyboard == 3;
    int previousY = -1;
    SDL_zeroa(out->tabs);
    out->shift = false;
    for (int y = 0; y < (int)state->height; y++) {
        for (int x = 0; x < (int)state->width; x++) {
            int kind, rect[4];
            u16 c;
            if (!NameEntry_GetNativeKey(x, y, &kind, &c, rect))
                continue;
            if (kind >= NAME_ENTRY_KEY_TYPE && kind < NAME_ENTRY_KEY_TYPE + 4)
                out->tabs[kind - NAME_ENTRY_KEY_TYPE] = true;
            if (kind == NAME_ENTRY_KEY_SWITCH_PAGE)
                out->shift = true;
            if (kind != NAME_ENTRY_KEY_CHAR || c == 0 || c == ' ' || c == 0x3000 || c == 0xffff ||
                count == SDL_arraysize(out->found))
                continue;
            if (typewriter && y != previousY && rows < 8) {
                previousY = y;
                rows++;
                length = 0;
            }
            out->found[count].c = c;
            out->found[count].x = (u8)x;
            out->found[count].y = (u8)y;
            out->found[count].row = (u8)(rows ? rows - 1 : 0);
            length++;
            if (typewriter)
                columns = SDL_max(columns, length);
            count++;
        }
    }
    if (!typewriter) {
        // Eleven to a row, or as many more as five rows need
        columns = SDL_max(11u, (count + 4) / 5);
        rows = (count + columns - 1) / columns;
        for (unsigned i = 0; i < count; i++)
            out->found[i].row = (u8)(i / columns);
    }
    out->count = count;
    out->rows = rows;
    out->columns = columns;
}

// The tabs: 96 by 32 with gaps of 8, ending at the right edge
static void DrawTabs(const NameEntryNativeState *state, const Characters *page) {
    static const char *const keyboards[] = { "UPPER", "lower", "Others", "qwerty" };
    const float tabStep = PC_UI_KEYBOARD_TAB_WIDTH + GAP;
    if (page->shift)
        Key(state->font, "Shift", NULL,
            (PcUiRect){ RIGHT - 5 * tabStep + GAP, PC_UI_KEYBOARD_TAB_TOP, PC_UI_KEYBOARD_TAB_WIDTH,
                        PC_UI_KEYBOARD_TAB_HEIGHT },
            0, PRESS_KIND + NAME_ENTRY_KEY_SWITCH_PAGE, PC_UI_TEXT_LABEL, 0);
    for (int i = 0; i < 4; i++)
        if (page->tabs[i])
            Key(state->font, keyboards[i], NULL,
                (PcUiRect){ RIGHT - (4 - i) * tabStep + GAP, PC_UI_KEYBOARD_TAB_TOP, PC_UI_KEYBOARD_TAB_WIDTH,
                            PC_UI_KEYBOARD_TAB_HEIGHT },
                state->keyboard == (u32)i ? 3 : 0, PRESS_KIND + NAME_ENTRY_KEY_TYPE + i, PC_UI_TEXT_LABEL, 0);
}

// Keys of 88 by 68 with gaps of 8 from (116, 224). A page with more rows than four keeps the grid's height and makes
// its keys lower; one with more characters to a row than eleven makes them narrower. Whole pixels either way.
static void DrawCharacters(Font *font, const Characters *page, unsigned firstRow) {
    const unsigned rows = page->rows, columns = page->columns;
    if (!page->count)
        return;
    float width = columns <= PC_UI_KEYBOARD_COLUMNS ? PC_UI_KEYBOARD_KEY_WIDTH
                                                    : floorf((RIGHT - LEFT - (columns - 1) * GAP) / (float)columns);
    // Four rows of 68; five of 52 for a page of more than 44 characters, with the 4 left over shared above and below;
    // more rows than that share the height in whole pixels
    float height = rows <= PC_UI_KEYBOARD_ROWS        ? PC_UI_KEYBOARD_KEY_HEIGHT
                   : rows == PC_UI_KEYBOARD_TALL_ROWS ? PC_UI_KEYBOARD_TALL_KEY_HEIGHT
                                                      : floorf((PC_UI_KEYBOARD_GRID_HEIGHT - (rows - 1) * GAP) /
                                                               (float)rows);
    float gridTop = PC_UI_KEYBOARD_GRID_TOP + (rows == PC_UI_KEYBOARD_TALL_ROWS ? PC_UI_KEYBOARD_TALL_INSET : 0);
    unsigned at = 0;
    for (unsigned i = 0; i < page->count; i++, at++) {
        const unsigned row = page->found[i].row;
        if (i && row != page->found[i - 1].row)
            at = 0;
        u16 text[2] = { page->found[i].c, 0xffff };
        Key(font, NULL, text, (PcUiRect){ LEFT + at * (width + GAP), gridTop + row * (height + GAP), width, height }, 0,
            page->found[i].y * 32 + page->found[i].x, PC_UI_TEXT_KEY, firstRow + row);
    }
}

// Delete, the space where the name may have one, and OK: 312, 408 and 312 wide. Without a space, two halves.
static void DrawActions(Font *font, unsigned row) {
    bool space = NameEntry_HasNativeChar(' ');
    float wide = space ? PC_UI_KEYBOARD_DELETE_WIDTH : (RIGHT - LEFT - GAP) / 2.0f;
    const float actionTop = PC_UI_KEYBOARD_ACTION_TOP, actionHeight = PC_UI_KEYBOARD_ACTION_HEIGHT;
    Key(font, "DELETE", NULL, (PcUiRect){ LEFT, actionTop, wide, actionHeight }, 0, PRESS_KIND + NAME_ENTRY_KEY_BACKSPACE,
        PC_UI_TEXT_VALUE, row);
    if (space)
        Key(font, "SPACE", NULL, (PcUiRect){ LEFT + wide + GAP, actionTop, PC_UI_KEYBOARD_SPACE_WIDTH, actionHeight }, 0,
            PRESS_CHAR + ' ', PC_UI_TEXT_VALUE, row);
    Key(font, "OK", NULL, (PcUiRect){ RIGHT - wide, actionTop, wide, actionHeight }, 0, PRESS_KIND + NAME_ENTRY_KEY_OK,
        PC_UI_TEXT_VALUE, row);
}

// The keys, from the tabs down to OK: drawing them is also what lists them for the cursor
static void DrawKeyboard(const NameEntryNativeState *state) {
    Characters page;
    ReadCharacters(state, &page);
    // A keyboard that was not there a moment ago has other keys: the cursor starts on its first character
    bool fresh = shownKeyboard != state->keyboard;
    shownKeyboard = state->keyboard;
    unsigned old = cursor, oldCount = keyCount;
    keyCount = 0;
    DrawTabs(state, &page);
    const unsigned row = keyCount ? 1 : 0;
    if (fresh || old >= oldCount) {
        cursor = keyCount;
        landed = ~0u;
    }
    DrawCharacters(state->font, &page, row);
    DrawActions(state->font, row + page.rows);
    cursor = SDL_min(cursor, keyCount - 1);
}

static void DrawHints(Font *font) {
    float hints = PcUiFrame_FooterLeft();
    if (PcSettings_UsingController())
        hints = PcUiFrame_KeyHintAt(font, "A", "Type", hints, PcUiFrame_FooterCenter(), 28, PAD_BUTTON_A) + PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_KeyHintAt(font, "Bksp", "Delete", hints, PcUiFrame_FooterCenter(), 48, PAD_BUTTON_B) + PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_KeyHintAt(font, "Enter", "OK", hints, PcUiFrame_FooterCenter(), 54, PAD_BUTTON_START) + PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_KeyHintAt(font, "Tab", "Page", hints, PcUiFrame_FooterCenter(), 42, PAD_BUTTON_SELECT) + PC_UI_KEY_GROUP_GAP;
    PcUiFrame_DirectionHintAt(font, "Move", hints, PcUiFrame_FooterCenter());
}

bool PcNamingUi_Draw(void) {
    NameEntryNativeState state;
    if (!Read(&state)) {
        Forget();
        return false;
    }
    if (session != state.param) {
        session = state.param;
        pressCount = 0;
        clickedPad = 0;
    }
    if (!PcUi_Begin())
        return false;
    if (!typing && (typing = SDL_GetKeyboardFocus()) != NULL)
        SDL_StartTextInput(typing);
    Feed(&state);
    PcUi_BeginControls(&owner, 0);
    PcMenuSkin_Add(PC_MENU_NAMING, 0, 0, PC_UI_WIDTH, PC_UI_HEIGHT, 0);
    PcUiFrame_FooterStrip();
    PcUiFrame_Opens("NAME");
    // Naming a Pokémon, its picture has a square of 80 inside the panel and the question and the field start 12
    // after it (208); naming a person, they have the whole width
    const float contentLeft = state.param->pkm ? PC_UI_KEYBOARD_PORTRAIT_FIELD_LEFT : LEFT;
    DrawHeader(&state, contentLeft);
    DrawName(&state,
             (PcUiRect){ contentLeft, PC_UI_KEYBOARD_FIELD_TOP, RIGHT - contentLeft, PC_UI_KEYBOARD_FIELD_HEIGHT });
    DrawKeyboard(&state);
    DrawHints(state.font);
    return true;
}
