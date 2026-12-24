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
    if (action.kind == PC_UI_ACTION_CUSTOM)
        Press(action.value);
    else if (action.kind == PC_UI_ACTION_KEY) {
        // The footer's hints are the pad's buttons: each does here what the button does
        if (action.value == PAD_BUTTON_START)
            Press(PRESS_KIND + NAME_ENTRY_KEY_OK);
        else if (action.value == PAD_BUTTON_B)
            Press(PRESS_KIND + NAME_ENTRY_KEY_BACKSPACE);
        else if (action.value == PAD_BUTTON_SELECT && !state.locked)
            Press(PRESS_KIND + NAME_ENTRY_KEY_TYPE + (int)((state.keyboard + 1) % 4));
        else if (action.value == PAD_BUTTON_A)
            Press((int)state.cursorY * 32 + (int)state.cursorX);
        else
            clickedPad |= (Uint16)action.value & (PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT);
    }
    return true;
}

Uint16 PcNamingUi_Pad(void) {
    const bool *held = SDL_GetKeyboardState(NULL);
    Uint16 pad = PcSettings_MenuGamepad() | clickedPad;
    clickedPad = 0;
    if (held[SDL_SCANCODE_UP])
        pad |= PAD_KEY_UP;
    if (held[SDL_SCANCODE_DOWN])
        pad |= PAD_KEY_DOWN;
    if (held[SDL_SCANCODE_LEFT])
        pad |= PAD_KEY_LEFT;
    if (held[SDL_SCANCODE_RIGHT])
        pad |= PAD_KEY_RIGHT;
    return pad;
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

static void Key(Font *font, const char *label, const u16 *text, PcUiRect rect, unsigned look, int press,
                PcUiTextRole role) {
    PcUi_SkinControl(PC_MENU_NAMING_KEY, rect, look, (PcUiAction){ PC_UI_ACTION_CUSTOM, press });
    float top = rect.y + (rect.height - 34) / 2;
    if (label)
        PcUi_RoleCenteredLabel(font, label, rect.x + 6, top, rect.x + rect.width - 6, rect.y + rect.height,
                               PC_UI_WHITE, role);
    else if (text)
        PcUi_RoleCenteredText(font, text, rect.x + 4, top, rect.x + rect.width - 4, rect.y + rect.height, PC_UI_WHITE,
                              role);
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
    char count[16];
    SDL_snprintf(count, sizeof(count), "%u / %u", (unsigned)state.length, (unsigned)state.maxLength);
    PcUi_RightLabel(font, count, 980, 110, 1166, 150, state.length == state.maxLength ? PC_UI_CYAN : PC_UI_WHITE,
                    PC_UI_TEXT_VALUE);

    float left = 112;
    if (state.param->pkm) {
        PcMenuSkin_Add(PC_MENU_NAMING_KEY, 112, 164, 88, 84, 2);
        PcPartyView_DrawIcon(state.param->pkm, 124, 170);
        left = 216;
    }
    const u16 *prompt;
    Font *promptFont;
    if (NameEntry_GetNativePrompt(&prompt, &promptFont) && prompt[0] != 0xffff)
        PcUi_RoleText(font, prompt, left, 164, 760, 200, PC_UI_WHITE, PC_UI_TEXT_VALUE);

    // The name, the cursor after it and a mark for each place still free
    u16 name[16];
    u32 length = SDL_min(state.length, SDL_arraysize(name) - 1);
    SDL_memcpy(name, state.text, length * sizeof(u16));
    name[length] = 0xffff;
    PcMenuSkin_Add(PC_MENU_NAMING_KEY, left, 204, 1168 - left, 44, 3);
    float x = left + 18 + PcUi_RoleTextWidth(font, name, PC_UI_TEXT_CARD_TITLE);
    PcUi_RoleText(font, name, left + 18, 210, 1150, 246, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
    static unsigned blink;
    if (state.length < state.maxLength && (blink++ / 30) % 2 == 0)
        PcUi_Solid(x + 2, 212, 3, 28, PC_UI_CYAN, 1);
    for (u32 i = state.length; i < state.maxLength; i++)
        PcUi_Solid(x + 10 + (i - state.length) * 22, 238, 16, 2, PC_UI_MUTED, 1);

    // The keys stand where the console's keyboard has them, spread over the panel
    int low[2] = { 255, 255 }, high[2] = { 0, 0 };
    for (int y = 0; y < (int)state.height; y++) {
        for (int column = 0; column < (int)state.width; column++) {
            int kind, rect[4];
            u16 c;
            if (!NameEntry_GetNativeKey(column, y, &kind, &c, rect) || kind != NAME_ENTRY_KEY_CHAR)
                continue;
            low[0] = SDL_min(low[0], rect[0]);
            low[1] = SDL_min(low[1], rect[1]);
            high[0] = SDL_max(high[0], rect[2]);
            high[1] = SDL_max(high[1], rect[3]);
        }
    }
    const PcUiRect area = { 110, 258, 1060, 306 };
    bool tabs[4] = { false }, shift = false, shiftAt = false;
    int ok = -1, erase = -1;
    for (int y = 0; y < (int)state.height; y++) {
        for (int column = 0; column < (int)state.width; column++) {
            int kind, rect[4];
            u16 c;
            if (!NameEntry_GetNativeKey(column, y, &kind, &c, rect))
                continue;
            bool at = state.cursorX == column && state.cursorY == y;
            if (kind >= NAME_ENTRY_KEY_TYPE && kind < NAME_ENTRY_KEY_TYPE + 4) {
                tabs[kind - NAME_ENTRY_KEY_TYPE] = true;
                if (at)
                    ok = -2 - (kind - NAME_ENTRY_KEY_TYPE);
                continue;
            }
            if (kind == NAME_ENTRY_KEY_OK || kind == NAME_ENTRY_KEY_BACKSPACE) {
                if (at && kind == NAME_ENTRY_KEY_OK)
                    ok = 1;
                else if (at)
                    erase = 1;
                continue;
            }
            if (kind == NAME_ENTRY_KEY_SWITCH_PAGE) {
                shift = true;
                shiftAt |= at;
            }
            if (kind != NAME_ENTRY_KEY_CHAR || high[0] <= low[0] || high[1] <= low[1])
                continue;
            PcUiRect key = { area.x + (rect[0] - low[0]) * area.width / (high[0] - low[0]),
                             area.y + (rect[1] - low[1]) * area.height / (high[1] - low[1]),
                             (rect[2] - rect[0]) * area.width / (high[0] - low[0]) - 4,
                             (rect[3] - rect[1]) * area.height / (high[1] - low[1]) - 4 };
            bool blank = c == 0 || c == ' ' || c == 0x3000 || c == 0xffff;
            u16 text[2] = { c, 0xffff };
            // A place without a character is no key, and shows only while the cursor passes over it
            if (blank && !at)
                continue;
            Key(font, NULL, blank ? NULL : text, key, blank ? 2 : at, y * 32 + column, PC_UI_TEXT_CARD_TITLE);
        }
    }
    for (int i = 0; i < 4; i++)
        if (tabs[i])
            Key(font, keyboards[i], NULL, (PcUiRect){ 776 + i * 99, 160, 95, 36 },
                ok == -2 - i ? 1 : state.keyboard == (u32)i ? 3 : 0, PRESS_KIND + NAME_ENTRY_KEY_TYPE + i,
                PC_UI_TEXT_LABEL);
    if (shift)
        Key(font, "Shift", NULL, (PcUiRect){ 677, 160, 95, 36 }, shiftAt, PRESS_KIND + NAME_ENTRY_KEY_SWITCH_PAGE,
            PC_UI_TEXT_LABEL);
    Key(font, "DELETE", NULL, (PcUiRect){ 110, 572, 326, 56 }, erase == 1, PRESS_KIND + NAME_ENTRY_KEY_BACKSPACE,
        PC_UI_TEXT_VALUE);
    if (NameEntry_HasNativeChar(' '))
        Key(font, "SPACE", NULL, (PcUiRect){ 444, 572, 392, 56 }, 0, PRESS_CHAR + ' ', PC_UI_TEXT_VALUE);
    Key(font, "OK", NULL, (PcUiRect){ 844, 572, 326, 56 }, ok == 1, PRESS_KIND + NAME_ENTRY_KEY_OK, PC_UI_TEXT_VALUE);

    float right = PcUiFrame_DirectionHint(font, "Move", 640, 701) - PC_UI_KEY_GROUP_GAP;
    right = PcUiFrame_KeyHint(font, "Tab", "Page", right, 701, 42, PAD_BUTTON_SELECT) - PC_UI_KEY_GROUP_GAP;
    right = PcUiFrame_KeyHint(font, "Enter", "OK", right, 701, 54, PAD_BUTTON_START) - PC_UI_KEY_GROUP_GAP;
    right = PcUiFrame_KeyHint(font, "Bksp", "Delete", right, 701, 48, PAD_BUTTON_B) - PC_UI_KEY_GROUP_GAP;
    if (PcSettings_UsingController())
        PcUiFrame_KeyHint(font, "A", "Type", right, 701, 28, PAD_BUTTON_A);
    return true;
}
