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
#include "ui_widgets.h"

// What a click or a key asks of the keyboard: a position on it, or one of these
enum { PRESS_KIND = 1000, PRESS_CHAR = 2000 };
static int presses[32];
static unsigned pressCount;
static SDL_Window *typing;
static int owner;
// Arrows clicked in the footer, read once with the pad, and the name being entered: presses queued for one name are
// never fed to the next
static Uint16 clickedPad;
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

static void AddKey(PcUiRect rect, int press, unsigned row) {
    if (keyCount < SDL_arraysize(keys))
        keys[keyCount++] = (NamingKey){ rect, press, (u8)row };
}
// The key of a row that stands nearest under or over a place across the screen
static int NearestInRow(unsigned row, float x) {
    int best = -1;
    for (unsigned i = 0; i < keyCount; i++) {
        float middle = keys[i].rect.x + keys[i].rect.width / 2;
        if (keys[i].row == row && (best < 0 || SDL_fabsf(middle - x) <
                                                   SDL_fabsf(keys[best].rect.x + keys[best].rect.width / 2 - x)))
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
        return;
    }
    float x = keys[cursor].rect.x + keys[cursor].rect.width / 2;
    int next = NearestInRow((row + (direction & PAD_KEY_UP ? rows - 1 : 1)) % rows, x);
    if (next >= 0)
        cursor = (unsigned)next;
}
static void CursorTo(int press) {
    for (unsigned i = 0; i < keyCount; i++)
        if (keys[i].press == press)
            cursor = i;
}

bool PcNamingUi_IsActive(void) {
    NameEntryNativeState state;
    return GCTX_ProcMgrCurrentFunctions() == &NAME_ENTRY_PROC_FUNCTIONS && NameEntry_GetNativeState(&state);
}

static void Press(int press) {
    if (pressCount < SDL_arraysize(presses))
        presses[pressCount++] = press;
}

bool PcNamingUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    NameEntryNativeState state;
    if (!PcNamingUi_IsActive() || !NameEntry_GetNativeState(&state))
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
                Press(PRESS_KIND + NAME_ENTRY_KEY_TYPE + (int)((state.keyboard + 1) % 4));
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
            Press(PRESS_KIND + NAME_ENTRY_KEY_TYPE + (int)((state.keyboard + 1) % 4));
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
    static Uint16 previous;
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
    Uint16 pressed = pad & ~previous;
    // A held arrow goes on after a moment, as the game's cursor did
    held = (pad & arrows) && (pad & arrows) == (previous & arrows) ? held + 1 : 0;
    if (held >= 24 && held % 6 == 0)
        pressed |= pad & arrows;
    previous = pad;
    for (Uint16 direction = PAD_KEY_RIGHT; direction <= PAD_KEY_DOWN; direction <<= 1)
        if (pressed & direction)
            MoveCursor(direction);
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

bool PcNamingUi_Draw(void) {
    static const char *const titles[] = { "YOUR NAME", "NICKNAME",        "BOX NAME", "RIVAL'S NAME", "FRIEND'S NAME",
                                          "GREETING",  "THANKS",          "MESSAGE",  "AVENUE NAME",  "TITLE",
                                          "PHRASE",    "PASSWORD",        "ID",       "PHRASE",       "MESSAGE",
                                          "MESSAGE",   "NICKNAME" };
    static const char *const keyboards[] = { "UPPER", "lower", "Others", "qwerty" };
    NameEntryNativeState state;
    if (!PcNamingUi_IsActive() || !NameEntry_GetNativeState(&state)) {
        if (typing)
            SDL_StopTextInput(typing);
        typing = NULL;
        pressCount = 0;
        clickedPad = 0;
        session = NULL;
        keyCount = 0;
        shownKeyboard = ~0u;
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
    Font *font = state.font;
    PcUi_BeginControls(&owner, 0);
    PcMenuSkin_Add(PC_MENU_NAMING, 0, 0, PC_UI_WIDTH, PC_UI_HEIGHT, 0);

    u32 mode = state.param->mode;
    PcUi_RoleLabel(font, mode < SDL_arraysize(titles) ? titles[mode] : "NAME", 138, 108, 700, 150, PC_UI_WHITE,
                   PC_UI_TEXT_CARD_TITLE);
    char filled[16];
    SDL_snprintf(filled, sizeof(filled), "%u / %u", (unsigned)state.length, (unsigned)state.maxLength);
    PcUi_RightLabel(font, filled, 980, 110, 1166, 150, state.length == state.maxLength ? PC_UI_CYAN : PC_UI_WHITE,
                    PC_UI_TEXT_VALUE);

    // Everything stands between the same two edges: the question and the keyboards' tabs, the name, the keys and
    // the three wide ones under them
    enum { LEFT = 110, RIGHT = 1170, GAP = 8 };
    float left = LEFT;
    if (state.param->pkm) {
        PcMenuSkin_Add(PC_MENU_NAMING_KEY, LEFT, 160, 88, 88, 2);
        PcPartyView_DrawIcon(state.param->pkm, LEFT + 12, 168);
        left = LEFT + 88 + GAP;
    }
    const u16 *prompt;
    Font *promptFont;
    if (NameEntry_GetNativePrompt(&prompt, &promptFont) && prompt[0] != 0xffff) {
        float scale = PcUi_Style(PC_UI_TEXT_VALUE)->scale;
        float top = PcUi_RoleLineTop(font, PC_UI_TEXT_VALUE, scale, 178);
        PcUi_RoleText(font, prompt, left, top, 660, top + 16 * scale + 1, PC_UI_WHITE, PC_UI_TEXT_VALUE);
    }

    // The name, the cursor after it and a mark for each place still free
    u16 name[16];
    u32 length = SDL_min(state.length, SDL_arraysize(name) - 1);
    SDL_memcpy(name, state.text, length * sizeof(u16));
    name[length] = 0xffff;
    PcMenuSkin_Add(PC_MENU_NAMING_KEY, left, 204, RIGHT - left, 44, 3);
    float nameScale = PcUi_Style(PC_UI_TEXT_CARD_TITLE)->scale;
    float nameTop = PcUi_RoleLineTop(font, PC_UI_TEXT_CARD_TITLE, nameScale, 226);
    float x = left + 18 + PcUi_RoleTextWidth(font, name, PC_UI_TEXT_CARD_TITLE);
    PcUi_RoleText(font, name, left + 18, nameTop, RIGHT - 18, nameTop + 16 * nameScale + 1, PC_UI_WHITE,
                  PC_UI_TEXT_CARD_TITLE);
    static unsigned blink;
    if (state.length < state.maxLength && (blink++ / 30) % 2 == 0)
        PcUi_Solid(x + 2, 212, 3, 28, PC_UI_CYAN, 1);
    for (u32 i = state.length; i < state.maxLength; i++)
        PcUi_Solid(x + 10 + (i - state.length) * 22, 238, 16, 2, PC_UI_MUTED, 1);

    // The keyboard's characters, in the order the console's has them. The keyboard laid out as a typewriter's keeps
    // its rows; the others run on from row to row, so that no place stands empty between two characters.
    struct Found {
        u16 c;
        u8 x, y, row;
    } found[96];
    unsigned count = 0, rowLength[8] = { 0 }, rows = 0, columns = 0;
    bool tabs[4] = { false }, shift = false, typewriter = state.keyboard == 3;
    int previousY = -1;
    for (int y = 0; y < (int)state.height; y++) {
        for (int column = 0; column < (int)state.width; column++) {
            int kind, rect[4];
            u16 c;
            if (!NameEntry_GetNativeKey(column, y, &kind, &c, rect))
                continue;
            if (kind >= NAME_ENTRY_KEY_TYPE && kind < NAME_ENTRY_KEY_TYPE + 4)
                tabs[kind - NAME_ENTRY_KEY_TYPE] = true;
            if (kind == NAME_ENTRY_KEY_SWITCH_PAGE)
                shift = true;
            if (kind != NAME_ENTRY_KEY_CHAR || c == 0 || c == ' ' || c == 0x3000 || c == 0xffff ||
                count == SDL_arraysize(found))
                continue;
            if (typewriter && y != previousY && rows < SDL_arraysize(rowLength)) {
                previousY = y;
                rows++;
            }
            found[count] = (struct Found){ c, (u8)column, (u8)y, (u8)(rows ? rows - 1 : 0) };
            if (typewriter)
                rowLength[rows - 1]++;
            count++;
        }
    }
    if (typewriter) {
        for (unsigned i = 0; i < rows; i++)
            columns = SDL_max(columns, rowLength[i]);
    } else {
        // Eleven to a row, or as many more as five rows need
        columns = SDL_max(11u, (count + 4) / 5);
        rows = (count + columns - 1) / columns;
        for (unsigned i = 0; i < count; i++)
            found[i].row = (u8)(i / columns);
    }

    // A keyboard that was not there a moment ago has other keys: the cursor starts on its first character
    bool fresh = shownKeyboard != state.keyboard;
    shownKeyboard = state.keyboard;
    unsigned old = cursor, oldCount = keyCount;
    keyCount = 0;
    unsigned row = 0;
    if (shift)
        Key(font, "Shift", NULL, (PcUiRect){ RIGHT - 5 * 95 - 4 * GAP, 160, 95, 36 }, 0,
            PRESS_KIND + NAME_ENTRY_KEY_SWITCH_PAGE, PC_UI_TEXT_LABEL, row);
    for (int i = 0; i < 4; i++)
        if (tabs[i])
            Key(font, keyboards[i], NULL, (PcUiRect){ RIGHT - (4 - i) * 95 - (3 - i) * GAP, 160, 95, 36 },
                state.keyboard == (u32)i ? 3 : 0, PRESS_KIND + NAME_ENTRY_KEY_TYPE + i, PC_UI_TEXT_LABEL, row);
    if (keyCount)
        row++;
    unsigned firstCharacter = keyCount;
    if (fresh || old >= oldCount)
        cursor = firstCharacter;
    const float top = 256, bottom = 564;
    if (count) {
        float width = (RIGHT - LEFT - (columns - 1) * GAP) / (float)columns;
        float height = SDL_min((bottom - top - (rows - 1) * GAP) / (float)rows, 100.0f);
        unsigned at = 0;
        for (unsigned i = 0; i < count; i++) {
            if (i && found[i].row != found[i - 1].row)
                at = 0;
            u16 text[2] = { found[i].c, 0xffff };
            Key(font, NULL, text, (PcUiRect){ LEFT + at * (width + GAP), top + found[i].row * (height + GAP), width, height },
                0, found[i].y * 32 + found[i].x, height >= 70 ? PC_UI_TEXT_HERO_VALUE : PC_UI_TEXT_CARD_TITLE,
                row + found[i].row);
            at++;
        }
        row += rows;
    }
    // Delete, the space where the name may have one, and OK share the width between them
    bool space = NameEntry_HasNativeChar(' ');
    float wide = (RIGHT - LEFT - 2 * GAP) * 0.31f, middle = RIGHT - LEFT - 2 * GAP - 2 * wide;
    if (!space)
        wide = (RIGHT - LEFT - GAP) / 2.0f;
    Key(font, "DELETE", NULL, (PcUiRect){ LEFT, 572, wide, 56 }, 0, PRESS_KIND + NAME_ENTRY_KEY_BACKSPACE,
        PC_UI_TEXT_VALUE, row);
    if (space)
        Key(font, "SPACE", NULL, (PcUiRect){ LEFT + wide + GAP, 572, middle, 56 }, 0, PRESS_CHAR + ' ',
            PC_UI_TEXT_VALUE, row);
    Key(font, "OK", NULL, (PcUiRect){ RIGHT - wide, 572, wide, 56 }, 0, PRESS_KIND + NAME_ENTRY_KEY_OK,
        PC_UI_TEXT_VALUE, row);
    cursor = SDL_min(cursor, keyCount - 1);

    float hints = PC_UI_FOOTER_HINT_LEFT;
    if (PcSettings_UsingController())
        hints = PcUiFrame_KeyHintAt(font, "A", "Type", hints, PC_UI_FOOTER_HINT_CENTER, 28, PAD_BUTTON_A) + PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_KeyHintAt(font, "Bksp", "Delete", hints, PC_UI_FOOTER_HINT_CENTER, 48, PAD_BUTTON_B) + PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_KeyHintAt(font, "Enter", "OK", hints, PC_UI_FOOTER_HINT_CENTER, 54, PAD_BUTTON_START) + PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_KeyHintAt(font, "Tab", "Page", hints, PC_UI_FOOTER_HINT_CENTER, 42, PAD_BUTTON_SELECT) + PC_UI_KEY_GROUP_GAP;
    PcUiFrame_DirectionHintAt(font, "Move", hints, PC_UI_FOOTER_HINT_CENTER);
    return true;
}
