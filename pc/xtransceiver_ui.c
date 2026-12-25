#include "ui_assets.h"
#include "pml/poke_party.h"
#include "constants/pokemon.h"
#include "xtransceiver_ui.h"
#include "app/local_tvt/local_tvt_callselect.h"
#include "app/local_tvt/local_tvt_util.h"
#include "app/xtransceiver.h"
#include "gfl/key.h"
#include "gfl/proc.h"
#include "gfl/ui.h"
#include "gx_backend.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_widgets.h"

enum { ROWS_X = 958, ROWS_Y = 174, ROW_WIDTH = 312, ROW_HEIGHT = 52, ROW_STEP = 58 };
// The same viewport drives the live party image, touch mapping and surrounding frame.
static Uint16 pendingKeys;
static int pendingRow = -1;
// The font of the rows last drawn, which the party's rows are drawn in too (the picker keeps none of its own)
static Font *lastFont;
static Uint16 previousKeys;

bool PcXtransceiverUi_IsActive(void) {
    return GCTX_ProcMgrCurrentFunctions() == &XTRANSCEIVER_PROC_FUNCTIONS;
}

Uint16 PcXtransceiverUi_FilterKeys(Uint16 keys) {
    if (!PcXtransceiverUi_IsActive()) {
        pendingKeys = 0;
        pendingRow = -1;
        // The font belongs to the call, which is over
        lastFont = NULL;
        previousKeys = keys;
        return keys;
    }
    // Test aids, by state and not by the clock (a call's timing differs from run to run):
    // POKEBW2_TEST_CALL_TOPIC=N chooses topic N the first time the topics are up, and
    // POKEBW2_TEST_PICKER=DDUA... presses Down, Up, the confirming key (A) or the one that goes back (B), one every
    // 40 frames, once the party's rows are up.
    {
        static bool topicDone;
        static unsigned pickerStep, pickerWait;
        const char *topic = SDL_getenv("POKEBW2_TEST_CALL_TOPIC"), *script = SDL_getenv("POKEBW2_TEST_PICKER");
        LocalTvtMenuNativeState topics;
        if (topic && !topicDone && !LocalTvtPokeSelect_IsNativeActive() && LocalTvtMenu_GetNativeState(&topics) && topics.count > 1) {
            static unsigned settle;
            if (++settle > 30) {
                pendingRow = SDL_atoi(topic);
                topicDone = true;
                SDL_Log("Test aid: topic %d chosen of %u", pendingRow, (unsigned)topics.count);
            }
        }
        static Uint16 heldKey;
        static unsigned heldFrames;
        if (heldFrames) {
            heldFrames--;
            keys |= heldKey;
        }
        // Until the party rows first come up, the call's own lines are confirmed every two seconds (while no list of
        // the port's is up), so that no key of a clock-timed replay can land on the rows
        static bool reached;
        static unsigned idle;
        LocalTvtMenuNativeState anyMenu;
        LocalTvtCallSelectNativeState anyList;
        reached |= LocalTvtPokeSelect_IsNativeActive();
        if (script && topicDone && !reached && !LocalTvtMenu_GetNativeState(&anyMenu) && !LocalTvtCallSelect_GetNativeState(&anyList) &&
            ++idle % 120 < 8)
            keys |= PAD_BUTTON_A;
        static bool wasUp;
        if (script && wasUp != LocalTvtPokeSelect_IsNativeActive()) {
            wasUp = !wasUp;
            SDL_Log("Test aid: the party rows %s", wasUp ? "came up" : "went away");
        }
        if (script && LocalTvtPokeSelect_IsNativeActive() && script[pickerStep] && ++pickerWait >= 40) {
            char press = script[pickerStep++];
            pickerWait = 0;
            // Held for eight frames, as a finger holds it: the game reads its keys on its own beat
            heldKey = press == 'D' ? PAD_KEY_DOWN : press == 'U' ? PAD_KEY_UP : press == 'A' ? PAD_BUTTON_A : press == 'B' ? PAD_BUTTON_B : 0;
            heldFrames = 8;
            // A digit is a click on that row
            if (press >= '0' && press <= '5')
                pendingRow = press - '0';
            PokeParty *testParty;
            int testCursor = -1;
            LocalTvtPokeSelect_GetNativeState(&testParty, &testCursor);
            SDL_Log("Test aid: picker press %c with the cursor on row %d", press, testCursor);
        }
    }
    // The party's rows stand in one column, where the game's own panels stood in two: Up and Down go to the row
    // above and below (round the ends), and the game is not given the arrows, which would move by its grid
    PokeParty *party;
    int partyCursor;
    if (LocalTvtPokeSelect_GetNativeState(&party, &partyCursor)) {
        Uint16 pressed = (Uint16)((keys | pendingKeys) & ~previousKeys);
        int count = PokeParty_GetPkmCount(party);
        if (count > 0 && (pressed & PAD_KEY_UP))
            LocalTvtPokeSelect_SetNativeCursor((partyCursor + count - 1) % count);
        else if (count > 0 && (pressed & PAD_KEY_DOWN))
            LocalTvtPokeSelect_SetNativeCursor((partyCursor + 1) % count);
        previousKeys = keys;
        keys &= (Uint16)~(PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT);
        pendingKeys &= (Uint16)~(PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT);
    } else
        previousKeys = keys;
    // Native rows always show their cursor. The live picker handles its own touch mode.
    GCTX_HIDSetUsingTouch(FALSE);
    keys |= pendingKeys;
    pendingKeys = 0;
    if (pendingRow >= 0) {
        LocalTvtMenuNativeState menu;
        LocalTvtCallSelectNativeState list;
        if (LocalTvtPokeSelect_IsNativeActive())
            LocalTvtPokeSelect_SetNativeCursor(pendingRow);
        else if (LocalTvtMenu_GetNativeState(&menu))
            LocalTvtMenu_SetNativeSelected(pendingRow);
        else if (LocalTvtCallSelect_GetNativeState(&list))
            LocalTvtCallSelect_SetNativeCursor(pendingRow);
        keys |= PAD_BUTTON_A;
        pendingRow = -1;
    }
    return keys;
}

bool PcXtransceiverUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    if (!PcXtransceiverUi_IsActive() || event->type != SDL_EVENT_MOUSE_BUTTON_DOWN ||
        event->button.button != SDL_BUTTON_LEFT)
        return false;
    PcUiAction action = PcUi_PointerAction(video, event, &pendingRow, LocalTvtPokeSelect_IsNativeActive() ? 1 : 0);
    if (action.kind == PC_UI_ACTION_ROW)
        pendingRow = action.value;
    else if (action.kind == PC_UI_ACTION_KEY)
        pendingKeys |= action.value;
    return true;
}

static PcUiRect Row(u32 row) {
    return (PcUiRect){ ROWS_X, ROWS_Y + row * ROW_STEP, ROW_WIDTH, ROW_HEIGHT };
}

static void TextRow(Font *font, const u16 *text, u32 row, bool selected, u32 color, PcUiAction action) {
    PcUiRect rect = Row(row);
    PcUi_SkinControl(PC_MENU_BUTTON, rect, selected, action);
    PcUi_BoxText(font, text, rect, 16, color, PC_UI_TEXT_VALUE);
}

bool PcXtransceiverUi_Draw(void) {
    if (!PcXtransceiverUi_IsActive())
        return false;
    PokeParty *party;
    int partyCursor;
    if (LocalTvtPokeSelect_GetNativeState(&party, &partyCursor)) {
        // The Pokémon to show on the call: a row each, in the place of the topics, drawn from the party itself
        if (!lastFont || !PcUi_Begin())
            return false;
        PcGx.battle_ui = true;
        PcUi_BeginControls(&pendingRow, 1);
        PcMenuSkin_Add(PC_MENU_CALL_HEADER, ROWS_X, ROWS_Y - 64, ROW_WIDTH, 56, 0);
        PcUi_RoleLabel(lastFont, "Xtransceiver", ROWS_X + 49, ROWS_Y - 47, ROWS_X + 175, ROWS_Y - 10, PC_UI_WHITE, PC_UI_TEXT_BUTTON);
        PcUi_RoleLabel(lastFont, "POKÉMON", ROWS_X + 205, ROWS_Y - 47, ROWS_X + 301, ROWS_Y - 10, PC_UI_MUTED, PC_UI_TEXT_LABEL);
        u32 count = SDL_min((u32)PokeParty_GetPkmCount(party), 6u);
        for (u32 i = 0; i < count; i++) {
            PartyPkm *pkm = PokeParty_GetPkm(party, i);
            bool egg = PokeParty_GetParam(pkm, PKM_PARAM_IS_EGG, NULL) != 0;
            PcUiRect rect = Row(i);
            u16 name[32];
            char level[16];
            PcUi_SkinControl(PC_MENU_BUTTON, rect, partyCursor == (int)i, (PcUiAction){ PC_UI_ACTION_ROW, (int)i });
            PcUi_PokemonIcon(pkm, i, rect.x + 8, rect.y - 8, 64);
            if (egg)
                PcUi_RoleLabel(lastFont, "Egg", rect.x + 80, rect.y + 13, rect.x + rect.width - 12, rect.y + rect.height, PC_UI_MUTED,
                               PC_UI_TEXT_BODY);
            else {
                PokeParty_GetParam(pkm, PKM_PARAM_NICKNAME_RAW, name);
                PcUi_RoleText(lastFont, name, rect.x + 80, rect.y + 13, rect.x + rect.width - 84, rect.y + rect.height, PC_UI_WHITE,
                              PC_UI_TEXT_BODY);
                SDL_snprintf(level, sizeof(level), "Lv.%u", (unsigned)PokeParty_GetParam(pkm, PKM_PARAM_LEVEL, NULL));
                PcUi_RightLabel(lastFont, level, rect.x + rect.width - 84, rect.y + 15, rect.x + rect.width - 14, rect.y + rect.height,
                                PC_UI_MUTED, PC_UI_TEXT_LABEL);
            }
        }
        PcUiRect back = Row(count);
        PcUi_SkinControl(PC_MENU_BUTTON, back, false, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_B });
        PcUi_BoxLabel(lastFont, "Back", back, 16, PC_UI_WHITE, PC_UI_TEXT_VALUE);
        return true;
    }
    LocalTvtCallSelectNativeState list;
    LocalTvtMenuNativeState menu;
    bool hasMenu = LocalTvtMenu_GetNativeState(&menu);
    bool hasList = !hasMenu && LocalTvtCallSelect_GetNativeState(&list);
    if ((!hasMenu && !hasList) || !PcUi_Begin())
        return false;
    PcGx.battle_ui = true; // the rows go over the call, which stays on screen
    PcUi_BeginControls(&pendingRow, 0);
    Font *font = hasMenu ? menu.font : list.font;
    lastFont = font;
    PcMenuSkin_Add(PC_MENU_CALL_HEADER, ROWS_X, ROWS_Y - 64, ROW_WIDTH, 56, 0);
    PcUi_RoleLabel(font, "Xtransceiver", ROWS_X + 49, ROWS_Y - 47, ROWS_X + 175, ROWS_Y - 10, PC_UI_WHITE,
                   PC_UI_TEXT_BUTTON);
    PcUi_RoleLabel(font, hasMenu ? "TOPICS" : "CONTACTS", ROWS_X + 205, ROWS_Y - 47, ROWS_X + 301, ROWS_Y - 10,
                   PC_UI_MUTED, PC_UI_TEXT_LABEL);
    if (hasMenu) {
        for (u32 i = 0; i < menu.count; i++)
            TextRow(menu.font, menu.items[i], i, menu.selected == (int)i, PC_UI_WHITE,
                    (PcUiAction){ PC_UI_ACTION_ROW, (int)i });
        return true;
    }
    u32 row = 0;
    for (u32 i = 0; i < list.count; i++, row++)
        TextRow(list.font, list.names[i], row, list.cursor == (int)i,
                list.disabled[i]   ? PC_UI_MUTED
                : list.selected[i] ? PC_UI_WARNING
                                   : PC_UI_WHITE,
                (PcUiAction){ list.disabled[i] ? PC_UI_ACTION_NONE : PC_UI_ACTION_ROW, (int)i });
    // The prompt becomes a Call button once a contact is selected.
    if (list.callShown)
        TextRow(list.font, list.call, row, list.cursor == (int)list.count, PC_UI_WHITE,
                (PcUiAction){ PC_UI_ACTION_ROW, (int)list.count });
    else {
        PcMenuSkin_Add(PC_BATTLE_ACTION, ROWS_X, Row(row).y, ROW_WIDTH, ROW_HEIGHT, 0);
        PcUi_BoxText(list.font, list.prompt, (PcUiRect){ ROWS_X, Row(row).y, ROW_WIDTH, ROW_HEIGHT }, 16, PC_UI_WHITE,
                     PC_UI_TEXT_VALUE);
    }
    row++;
    PcUiRect back = Row(row);
    PcUi_SkinControl(PC_MENU_BUTTON, back, false, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_B });
    PcUi_BoxLabel(list.font, "Back", back, 16, PC_UI_WHITE, PC_UI_TEXT_VALUE);
    return true;
}
