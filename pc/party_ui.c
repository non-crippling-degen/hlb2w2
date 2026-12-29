#include "party_ui.h"
#include "app/pokelist.h"
#include "constants/pokemon.h"
#include "dex_media.h"
#include "gfl/key.h"
#include "gx_backend.h"
#include "party_view.h"
#include "pml/poke_party.h"
#include "text/system/btl_main_11.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_widgets.h"

// The field's Party screen: the game's own list and menus run it, and the port draws them and gives them its keys

// The choices of the game's menu that show at a time
enum { MENU_ROWS = 5 };

// What the player has done since the game last read its keys; forgotten while the screen is not up
static struct {
    Uint16 keys, shoulders;
    PcUiRepeat repeat;
    // What was clicked, by the kind of control: one more than its value, or 0 for none
    int clicked[PC_UI_ACTION_CUSTOM + 1];
    bool nextTab;
} input = { .repeat = { .previous = PC_UI_KEYS_CARRIED } };

// How the screen is shown, from one opening to the next
static struct {
    PokeListWork *owner;
    PcPartyTab tab;
    u32 slot;
    bool backView;
} shown;

static PokeListWork *CurrentWork(void) {
    PokeListWork *wk = PokeList_GetNativeWork();
    return wk && wk->font && wk->param && !PokeList_IsBattle(wk) ? wk : NULL;
}

bool PcPartyUi_IsActive(void) {
    return CurrentWork() != NULL;
}

// The value of the control of a kind that was clicked, once; -1 for none
static int TakeClick(PcUiActionKind kind) {
    const int value = input.clicked[kind] - 1;
    input.clicked[kind] = 0;
    return value;
}

// L and R choose a tab and Tab turns to the other, only while the list is browsed; a clicked tab has the last word
static void TurnTabs(bool browsing, Uint16 keys) {
    const Uint16 shoulders = keys & (PAD_BUTTON_L | PAD_BUTTON_R), pressed = shoulders & ~input.shoulders;
    const int clicked = TakeClick(PC_UI_ACTION_TAB);
    const bool next = input.nextTab;
    input.shoulders = shoulders;
    input.nextTab = false;
    if (!browsing)
        return;
    PcPartyTab tab = shown.tab;
    if (pressed & PAD_BUTTON_L)
        tab = PC_PARTY_PARTY;
    if (pressed & PAD_BUTTON_R)
        tab = PC_PARTY_OVERVIEW;
    if (next)
        tab = tab == PC_PARTY_PARTY ? PC_PARTY_OVERVIEW : PC_PARTY_PARTY;
    if (clicked >= 0)
        tab = (PcPartyTab)clicked;
    if (tab != shown.tab)
        PcUi_Sound(PC_UI_SOUND_PAGE);
    shown.tab = tab;
}

// A clicked row or choice is where the game's cursor goes, with A to take it
static Uint16 TakeClicks(PokeListWork *wk) {
    Uint16 keys = 0;
    const int slot = TakeClick(PC_UI_ACTION_ROW), choice = TakeClick(PC_UI_ACTION_MENU);
    // On the overview a row only chooses whose it is
    if (slot >= 0 && PokeList_SetNativeCursor(wk, slot) && shown.tab == PC_PARTY_PARTY)
        keys |= PAD_BUTTON_A;
    if (choice >= 0 && PokeListMenu_SetNativeCursor(wk->menu, choice))
        keys |= PAD_BUTTON_A;
    return keys;
}

Uint16 PcPartyUi_FilterKeys(Uint16 keys) {
    PokeListWork *wk = CurrentWork();
    if (!wk) {
        SDL_zero(input);
        input.repeat.previous = PC_UI_KEYS_CARRIED;
        return keys;
    }
    keys |= input.keys;
    input.keys = 0;
    if (keys & PAD_BUTTON_START)
        keys = (keys & ~PAD_BUTTON_START) | PAD_BUTTON_A;
    const PokeListNativePhase phase = PokeList_GetNativePhase(wk);
    const bool browsing = phase == POKELIST_NATIVE_BROWSE;
    const bool listed = browsing || phase == POKELIST_NATIVE_TARGET;
    TurnTabs(browsing, keys);
    keys &= ~(PAD_BUTTON_L | PAD_BUTTON_R);
    keys |= TakeClicks(wk);
    // Choosing a member shows its actions, which the overview does not
    if (browsing && (keys & PAD_BUTTON_A))
        shown.tab = PC_PARTY_PARTY;
    if (wk->touch && listed)
        PokeList_SetNativeCursor(wk, wk->cursorPos);
    const Uint16 steps = PcUiRepeat_Read(&input.repeat, keys);
    keys &= ~PAD_PLUS_KEY_MASK;
    // The game's menu repeats by its own timing: it is given each of the port's steps as a press instead
    if (!listed)
        return keys | steps;
    // The members are drawn as one column: the game's left and right are not used
    const u32 count = PokeParty_GetPkmCount(wk->param->party);
    if (count > 1 && (steps & (PAD_KEY_UP | PAD_KEY_DOWN)))
        PokeList_SetNativeCursor(wk, (wk->cursorPos + count + (steps & PAD_KEY_UP ? -1 : 1)) % count);
    return keys;
}

// A key or a turn of the wheel: the menu's keys, V for the other side of the picture and Tab for the other tab
static void KeyEvent(PokeListWork *wk, const SDL_Event *event) {
    input.keys |= PcUi_MenuEventKey(event);
    if (PcUi_HostShortcut(event, SDL_SCANCODE_V)) {
        shown.backView = !shown.backView;
        // An Egg has no back to show
        if (!PokeParty_GetParam(PokeParty_GetPkm(wk->param->party, shown.slot), PKM_PARAM_IS_EGG, NULL))
            PcUi_Sound(PC_UI_SOUND_PAGE);
    }
    if (PcUi_HostShortcut(event, SDL_SCANCODE_TAB))
        input.nextTab = true;
}

bool PcPartyUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    PokeListWork *wk = CurrentWork();
    if (!wk)
        return false;
    if (event->type == SDL_EVENT_KEY_DOWN || event->type == SDL_EVENT_MOUSE_WHEEL) {
        KeyEvent(wk, event);
        return true;
    }
    if (event->type != SDL_EVENT_MOUSE_BUTTON_DOWN || event->button.button != SDL_BUTTON_LEFT)
        return false;
    const PcUiAction action = PcUi_PointerAction(video, event, wk, PokeList_GetNativePhase(wk));
    if (action.kind == PC_UI_ACTION_KEY)
        input.keys |= action.value;
    else if (action.kind != PC_UI_ACTION_NONE)
        input.clicked[action.kind] = action.value + 1;
    return true;
}

// The whole detail panel as one control that presses A
static void PressPanel(void) {
    PcUi_Control(
        (PcUiShape){ .rect = { PC_PARTY_RIGHT_X, PC_PARTY_DETAIL_TOP, PC_PARTY_RIGHT_WIDTH, PC_PARTY_DETAIL_HEIGHT } },
        (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
}

// The detail panel of the party tab: the game's menu, else its message, else what the chosen member holds
static void DrawActions(PokeListWork *wk, const PcPartyView *view, PokeListNativePhase phase) {
    PokeListNativeMenu menu;
    if (PokeListMenu_GetNativeState(wk->menu, &menu)) {
        const u32 first = menu.cursor >= MENU_ROWS ? menu.cursor - (MENU_ROWS - 1) : 0;
        for (u32 row = 0; row < MENU_ROWS && first + row < menu.count; row++)
            PcPartyView_Choice(wk->font, NULL, menu.labels[first + row], row, first + row == menu.cursor,
                               (PcUiAction){ PC_UI_ACTION_MENU, (int)(first + row) });
        return;
    }
    if (phase == POKELIST_NATIVE_MESSAGE) {
        PressPanel();
        const u16 *message = PokeListMessage_GetNativeText(wk->message);
        if (message)
            PcUi_RoleParagraph(wk->font, message, PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y, PC_PARTY_DETAIL_R,
                               PC_PARTY_DETAIL_Y + 159, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        return;
    }
    PcPartyView_DrawHeldItem(view);
    if (phase != POKELIST_NATIVE_BROWSE)
        return;
    PressPanel();
    PcUi_RoleLabel(wk->font, PcUi_Hint("{A}: Choose an action"), PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 154,
                   PC_PARTY_DETAIL_R, PC_PARTY_DETAIL_Y + 183, PcUi_Category()->pale, PC_UI_TEXT_STAT_LABEL);
}

// While a move is taught, what the game's own plates say of each member (PokeListPlate_DrawInfo)
static void ReadLearns(PokeListWork *wk, PcPartyView *view) {
    static const u32 words[] = { BtlMain11_Text_Able, BtlMain11_Text_Able, BtlMain11_Text_Unable,
                                 BtlMain11_Text_Learned_2 };
    if (wk->param->mode != 6 && !wk->wasMode18)
        return;
    for (u32 i = 0; i < view->count; i++) {
        PartyPkm *pkm = view->members[i].pkm;
        if (PokeParty_GetParam(pkm, PKM_PARAM_IS_EGG, NULL))
            continue;
        const u32 learns = PokeList_CheckLearnMove(wk, pkm, (u8)i);
        view->learns[i].able = learns < 2;
        GFL_MsgDataLoadRawStr(wk->msgData, words[learns], view->learns[i].text, SDL_arraysize(view->learns[i].text));
    }
}

// The screen as a list newly opened shows it
static void Open(PokeListWork *wk) {
    PcDexMedia_Free();
    SDL_zero(shown);
    shown.owner = wk;
}

bool PcPartyUi_Draw(void) {
    PokeListWork *wk = CurrentWork();
    if (!wk) {
        if (shown.owner) {
            PcDexMedia_Free();
            shown.owner = NULL;
        }
        return false;
    }
    if (shown.owner != wk)
        Open(wk);
    const PokeListNativePhase phase = PokeList_GetNativePhase(wk);
    if (phase != POKELIST_NATIVE_BROWSE && phase != POKELIST_NATIVE_WAIT)
        shown.tab = PC_PARTY_PARTY;
    const u32 count = PokeParty_GetPkmCount(wk->param->party);
    // The game's cursor also stands on its own buttons, past the members
    if (wk->cursorPos >= 0 && (u32)wk->cursorPos < count)
        shown.slot = wk->cursorPos;
    else if (shown.slot >= count)
        shown.slot = 0;
    PcUi_BeginControls(wk, phase);
    PcPartyView view = { .font = wk->font,
                         .count = count,
                         .selected = shown.slot,
                         .marked = wk->selectPos >= 0 ? (u32)wk->selectPos : 0xff,
                         .overview = shown.tab == PC_PARTY_OVERVIEW,
                         .backView = shown.backView,
                         .interactiveRows = phase == POKELIST_NATIVE_BROWSE || phase == POKELIST_NATIVE_TARGET,
                         .interactiveTabs = phase == POKELIST_NATIVE_BROWSE,
                         .rowAction = PC_UI_ACTION_ROW,
                         .section = "PARTY" };
    for (u32 i = 0; i < count; i++)
        PcPartyView_ReadMember(&view.members[i], PokeParty_GetPkm(wk->param->party, i));
    ReadLearns(wk, &view);
    if (!PcPartyView_Draw(&view))
        return true;
    if (count) {
        PcPartyView_DrawDetails(&view);
        if (view.overview)
            PcPartyView_DrawMoves(&view);
        else
            DrawActions(wk, &view, phase);
    }
    const u16 *message = PokeListMessage_GetNativeText(wk->message);
    if (message && phase != POKELIST_NATIVE_MESSAGE && !view.overview)
        PcUi_RoleParagraph(wk->font, message, PC_PARTY_NOTE_X, PC_PARTY_NOTE_Y, PC_PARTY_NOTE_R, PC_PARTY_NOTE_Y + 50,
                           PC_UI_MUTED, PC_UI_TEXT_CAPTION);
    PcUiFrame_Footer(wk->font,
                     phase == POKELIST_NATIVE_TARGET ? "Choose a destination   {B}: Cancel"
                                                     : "Tab: Page   V: Front / Back",
                     "Select", true, true);
    return true;
}
