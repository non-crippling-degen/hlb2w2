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

static PokeListWork *owner;
static Uint16 pendingKeys, previousTabKeys;
static PcUiRepeat repeat = { .previous = PC_UI_KEYS_CARRIED };
static u32 menuStart;
static s32 pendingSlot = -1, pendingMenu = -1;
static u32 shownSlot;
static bool backView;
static PcPartyTab activeTab;
static s32 pendingTab = -1;
static bool cycleTab;
static PokeListWork *CurrentWork(void) {
    PokeListWork *wk = PokeList_GetNativeWork();
    return wk && wk->font && wk->param && !PokeList_IsBattle(wk) ? wk : NULL;
}

bool PcPartyUi_IsActive(void) {
    return CurrentWork() != NULL;
}

Uint16 PcPartyUi_FilterKeys(Uint16 keys) {
    PokeListWork *wk = CurrentWork();
    if (!wk) {
        pendingKeys = 0;
        pendingSlot = pendingMenu = -1;
        repeat = (PcUiRepeat){ .previous = PC_UI_KEYS_CARRIED };
        previousTabKeys = 0;
        pendingTab = -1;
        cycleTab = false;
        return keys;
    }
    keys |= pendingKeys;
    pendingKeys = 0;
    if (keys & PAD_BUTTON_START)
        keys = (keys & ~PAD_BUTTON_START) | PAD_BUTTON_A;
    PokeListNativePhase phase = PokeList_GetNativePhase(wk);
    Uint16 tabKeys = keys & (PAD_BUTTON_L | PAD_BUTTON_R);
    if (phase == POKELIST_NATIVE_BROWSE) {
        const PcPartyTab before = activeTab;
        if ((tabKeys & ~previousTabKeys) & PAD_BUTTON_L)
            activeTab = PC_PARTY_PARTY;
        if ((tabKeys & ~previousTabKeys) & PAD_BUTTON_R)
            activeTab = PC_PARTY_OVERVIEW;
        if (cycleTab)
            activeTab = activeTab == PC_PARTY_PARTY ? PC_PARTY_OVERVIEW : PC_PARTY_PARTY;
        if (pendingTab >= 0)
            activeTab = (PcPartyTab)pendingTab;
        if (activeTab != before)
            PcUi_Sound(PC_UI_SOUND_PAGE);
    }
    previousTabKeys = tabKeys;
    pendingTab = -1;
    cycleTab = false;
    keys &= ~(PAD_BUTTON_L | PAD_BUTTON_R);
    if (pendingSlot >= 0) {
        if (PokeList_SetNativeCursor(wk, pendingSlot) && activeTab == PC_PARTY_PARTY)
            keys |= PAD_BUTTON_A;
        pendingSlot = -1;
    }
    if (pendingMenu >= 0) {
        if (PokeListMenu_SetNativeCursor(wk->menu, pendingMenu))
            keys |= PAD_BUTTON_A;
        pendingMenu = -1;
    }
    if (phase == POKELIST_NATIVE_BROWSE && (keys & PAD_BUTTON_A))
        activeTab = PC_PARTY_PARTY;
    if (wk->touch && (phase == POKELIST_NATIVE_BROWSE || phase == POKELIST_NATIVE_TARGET))
        PokeList_SetNativeCursor(wk, wk->cursorPos);
    const Uint16 steps = PcUiRepeat_Read(&repeat, keys);
    keys &= ~PAD_PLUS_KEY_MASK;
    if (phase == POKELIST_NATIVE_BROWSE || phase == POKELIST_NATIVE_TARGET) {
        // The members are drawn as one column: the game's left and right are not used
        u32 count = PokeParty_GetPkmCount(wk->param->party);
        if (count > 1 && (steps & (PAD_KEY_UP | PAD_KEY_DOWN)))
            PokeList_SetNativeCursor(wk, (wk->cursorPos + count + (steps & PAD_KEY_UP ? -1 : 1)) % count);
    } else
        // The game's menu repeats by its own timing: it is given each of the port's steps as a press instead
        keys |= steps;
    return keys;
}

bool PcPartyUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    PokeListWork *wk = CurrentWork();
    if (!wk)
        return false;
    if (event->type == SDL_EVENT_KEY_DOWN || event->type == SDL_EVENT_MOUSE_WHEEL) {
        pendingKeys |= PcUi_MenuEventKey(event);
        if (PcUi_HostShortcut(event, SDL_SCANCODE_V)) {
            backView = !backView;
            // An Egg has no back to show
            if (!PokeParty_GetParam(PokeParty_GetPkm(wk->param->party, shownSlot), PKM_PARAM_IS_EGG, NULL))
                PcUi_Sound(PC_UI_SOUND_PAGE);
        }
        if (PcUi_HostShortcut(event, SDL_SCANCODE_TAB))
            cycleTab = true;
        return true;
    }
    if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN && event->button.button == SDL_BUTTON_LEFT) {
        PcUiAction action = PcUi_PointerAction(video, event, wk, PokeList_GetNativePhase(wk));
        switch (action.kind) {
        case PC_UI_ACTION_KEY:
            pendingKeys |= action.value;
            break;
        case PC_UI_ACTION_TAB:
            pendingTab = action.value;
            break;
        case PC_UI_ACTION_ROW:
            pendingSlot = action.value;
            break;
        case PC_UI_ACTION_MENU:
            pendingMenu = action.value;
            break;
        default:
            break;
        }
        return true;
    }
    return false;
}

static void DrawActions(PokeListWork *wk, const PcPartyView *view) {
    // The choices and the game's message come up
    static char actionsKey;
    PokeListNativeMenu menu;
    if (PokeListMenu_GetNativeState(wk->menu, &menu)) {
        menuStart = menu.cursor >= 5 ? menu.cursor - 4 : 0;
        const float shown = PcUi_Shown(&actionsKey, menu.count, 0, PC_UI_MOTION_PANEL);
        const PcUiMotion motion = PcUi_MotionBegin();
        for (u32 row = 0; row < 5 && menuStart + row < menu.count; row++)
            PcPartyView_Choice(wk->font, NULL, menu.labels[menuStart + row], row, menuStart + row == menu.cursor,
                               (PcUiAction){ PC_UI_ACTION_MENU, (int)(menuStart + row) });
        PcUi_MotionEnd(motion, (1 - shown) * PC_UI_MOTION_TRAVEL, 0, shown);
        return;
    }
    if (PokeList_GetNativePhase(wk) == POKELIST_NATIVE_MESSAGE) {
        PcUi_Control((PcUiShape){ .rect = { PC_PARTY_RIGHT_X, PC_PARTY_DETAIL_TOP, PC_PARTY_RIGHT_WIDTH, PC_PARTY_DETAIL_HEIGHT } }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
        const u16 *message = PokeListMessage_GetNativeText(wk->message);
        const float shown = PcUi_Shown(&actionsKey, 0, 0, PC_UI_MOTION_PANEL);
        const PcUiMotion motion = PcUi_MotionBegin();
        if (message)
            PcUi_RoleParagraph(wk->font, message, PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y, PC_PARTY_DETAIL_R, PC_PARTY_DETAIL_Y + 159, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        PcUi_MotionEnd(motion, (1 - shown) * PC_UI_MOTION_TRAVEL, 0, shown);
        return;
    }
    PcPartyView_DrawHeldItem(view);
    if (PokeList_GetNativePhase(wk) == POKELIST_NATIVE_BROWSE) {
        PcUi_Control((PcUiShape){ .rect = { PC_PARTY_RIGHT_X, PC_PARTY_DETAIL_TOP, PC_PARTY_RIGHT_WIDTH, PC_PARTY_DETAIL_HEIGHT } }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
        PcUi_RoleLabel(wk->font, PcUi_Hint("{A}: Choose an action"), PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 154, PC_PARTY_DETAIL_R, PC_PARTY_DETAIL_Y + 183, PcUi_Category()->pale, PC_UI_TEXT_STAT_LABEL);
    }
}

bool PcPartyUi_Draw(void) {
    PokeListWork *wk = CurrentWork();
    if (!wk) {
        if (owner) {
            PcDexMedia_Free();
            owner = NULL;
        }
        return false;
    }
    if (owner != wk) {
        owner = wk;
        PcDexMedia_Free();
        activeTab = PC_PARTY_PARTY;
        shownSlot = 0;
        menuStart = 0;
        backView = false;
    }
    PokeListNativePhase phase = PokeList_GetNativePhase(wk);
    if (phase != POKELIST_NATIVE_BROWSE && phase != POKELIST_NATIVE_WAIT)
        activeTab = PC_PARTY_PARTY;
    u32 count = PokeParty_GetPkmCount(wk->param->party);
    if (wk->cursorPos >= 0 && (u32)wk->cursorPos < count)
        shownSlot = wk->cursorPos;
    shownSlot = shownSlot < count ? shownSlot : 0;
    PcUi_BeginControls(wk, phase);
    PcPartyView view = { .font = wk->font,
                         .count = count,
                         .selected = shownSlot,
                         .marked = wk->selectPos >= 0 ? (u32)wk->selectPos : 0xff,
                         .overview = activeTab == PC_PARTY_OVERVIEW,
                         .backView = backView,
                         .interactiveRows = phase == POKELIST_NATIVE_BROWSE || phase == POKELIST_NATIVE_TARGET,
                         .interactiveTabs = phase == POKELIST_NATIVE_BROWSE,
                         .rowAction = PC_UI_ACTION_ROW,
                         .section = "PARTY" };
    for (u32 i = 0; i < count; i++)
        PcPartyView_ReadMember(&view.members[i], PokeParty_GetPkm(wk->param->party, i));
    // As the game's own plates say it (PokeListPlate_DrawInfo)
    for (u32 i = 0; i < count && (wk->param->mode == 6 || wk->wasMode18); i++) {
        static const u32 words[] = { BtlMain11_Text_Able, BtlMain11_Text_Able, BtlMain11_Text_Unable, BtlMain11_Text_Learned_2 };
        if (PokeParty_GetParam(view.members[i].pkm, PKM_PARAM_IS_EGG, NULL))
            continue;
        const u32 learns = PokeList_CheckLearnMove(wk, view.members[i].pkm, (u8)i);
        view.learns[i].able = learns < 2;
        GFL_MsgDataLoadRawStr(wk->msgData, words[learns], view.learns[i].text, SDL_arraysize(view.learns[i].text));
    }
    if (!PcPartyView_Draw(&view))
        return true;
    if (count) {
        PcPartyView_DrawDetails(&view);
        if (view.overview)
            PcPartyView_DrawMoves(&view);
        else
            DrawActions(wk, &view);
    }
    const u16 *message = PokeListMessage_GetNativeText(wk->message);
    if (message && phase != POKELIST_NATIVE_MESSAGE && !view.overview)
        PcUi_RoleParagraph(wk->font, message, PC_PARTY_NOTE_X, PC_PARTY_NOTE_Y, PC_PARTY_NOTE_R, PC_PARTY_NOTE_Y + 50, PC_UI_MUTED, PC_UI_TEXT_CAPTION);
    PcUiFrame_Footer(
        wk->font, phase == POKELIST_NATIVE_TARGET ? "Choose a destination   {B}: Cancel" : "Tab: Page   V: Front / Back",
        "Select", true, true);
    return true;
}
