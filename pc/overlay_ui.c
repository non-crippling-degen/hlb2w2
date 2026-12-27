#include "speaker_point.h"
#include "cgear_ui.h"
#include "scene_speech.h"
#include "field/field_camera.h"
#include "field/scrcmd_msg.h"
#include "field/field_actor.h"
#include "dialogue_window.h"
#include "field_windows.h"
#include "demo/intro.h"
#include "system/printsys.h"
#include "gfl/bg_sys.h"
#include "gfl/bmpwin.h"
#include "field/talkmsgwin.h"
#include "gfl/bmp.h"
#include "ui_space.h"
#include "overlay_ui.h"
#include "app/pokedex_info.h"
#include "app/psel.h"
#include "constants/species.h"
#include "constants/types.h"
#include "field/field.h"
#include "field/field_menu.h"
#include "constants/arc.h"
#include "constants/text_banks.h"
#include "field/field_msgbg.h"
#include "field/player_state.h"
#include "field/zone.h"
#include "gfl/msg.h"
#include "gfl/sound.h"
#include "constants/sound.h"
#include "system/wipe.h"
#include "field/scrcmd_shop.h"
#include "field/subscreen.h"
#include "gfl/key.h"
#include "gfl/proc.h"
#include "gfl/rtc_cache.h"
#include "gx_backend.h"
#include "party_view.h"
#include "pml/move.h"
#include "screens/tutor.h"
#include "settings.h"
#include "start_ui.h"
#include "system/game_data.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "system/app_taskmenu.h"
#include "system/bmp_menulist.h"
#include "system/game_system.h"
#include "ui_assets.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_widgets.h"

typedef enum {
    LAYER_NONE,
    LAYER_FIELD_MENU,
    LAYER_STARTER,
    LAYER_CGEAR,
    LAYER_CHOICE,
    LAYER_SHOP,
    LAYER_BAR,
    LAYER_LEAVE
} Overlay;
static Uint16 pendingKeys;
static int pendingRow = -1;
static bool choiceShown;
// They are a short scene's (pc/scene_speech.c), read off the console's screen
static bool sceneChoice;
// Its rows: the one the cursor is on, how many show and how far apart, for clicks on the others
static int choiceCursor, choiceCount;
// The first row the game's list shows, how many it has in all, and the first row of those drawn
static int choiceTop, choiceTotal, choiceDrawnTop;
// Every row's words and whether it is a label, as far as they have been read: kept for drawing ahead of the game's list
enum { LIST_ROWS = 128 };
static const u16 *listWords[LIST_ROWS];
static bool listLabels[LIST_ROWS];
// The cursor of a list or of a pair of answers that is up, on its way to where the player sent it
static PcUiWalk listWalk = { .target = -1 };
static PcUiRepeat listRepeat = { .previous = PC_UI_KEYS_CARRIED };
// A or B that a walk has kept from the game: given back while still held it would be a new press to the game, which
// could confirm or cancel by itself. So it stays out until it is let go, whatever is up by then.
static Uint16 listSpent;
// Words are up that a click reads on, and the mouse's button is held on them, which hurries them as the held key does
static bool speechShown, speechHeld;
// Where the speech window's top is while one shows (the frame's bottom otherwise): the choices stand over it
static float speechTop, speechFoot;
static bool speechDark;
// The shop's menu, read once a tick
static ShopNativeState shop;
static bool shopOpen;
// The field's bar, hidden for the session by the host's key, and the place it names
static bool barHidden;
static u16 barPlace[64];
static u32 barZone = 0xffffffff;
// When the host's key last put the bar away, for it to leave by
static Uint64 barPut;
// The frame-rate display and the question before leaving
static bool statsToggled;
static float statsRate, statsTime;
static bool leaving;
static unsigned leaveCursor;
static PcHostAnswer leaveAnswer;
static Uint16 leavePrevious;
enum { LEAVE_STAY, LEAVE_TITLE, LEAVE_QUIT, LEAVE_ANSWERS };

// The bar has its place while the player walks about: not in a script, a conversation or a cutscene, which run as events,
// and not while the place's own banner is up.
static bool BarStands(void) {
    if (!PcSettings_Get()->hud || GCTX_ProcMgrCurrentFunctions() != &FIELDMAP_PROC_FUNCS || !g_GameSystem)
        return false;
    Field *field = GSYS_GetField(g_GameSystem);
    int wipe;
    float progress;
    return field && Field_CheckMapLoadFinished(field) && !GSYS_CheckNowEvent(g_GameSystem) &&
           !FieldPlaceName_IsNativeActive(Field_GetPlaceName(field)) && !GFL_WipeGetHostState(&wipe, &progress);
}

static bool BarShown(void) {
    return !barHidden && BarStands();
}

bool PcOverlayUi_CGearRunning(void) {
    if (GCTX_ProcMgrCurrentFunctions() != &FIELDMAP_PROC_FUNCS || !g_GameSystem || FieldMenu_IsOpenNative())
        return false;
    Field *field = GSYS_GetField(g_GameSystem);
    if (!field || !Field_CheckMapLoadFinished(field) || !Field_GetSubscreen(field))
        return false;
    u32 screen = FieldSubscreen_GetScreenID(Field_GetSubscreen(field));
    return screen == FLD_SUBSCREEN_ID_DEFAULT || screen == FLD_SUBSCREEN_ID_CGEAR_WELCOME ||
           screen == FLD_SUBSCREEN_ID_CGEAR_POWEROFF || screen == FLD_SUBSCREEN_ID_FUNFEST;
}

static Overlay Current(void) {
    const GameProcFunctions *process = GCTX_ProcMgrCurrentFunctions();
    if (process == &FIELDMAP_PROC_FUNCS && FieldMenu_IsOpenNative())
        return LAYER_FIELD_MENU;
    if (process == &PselProcFunctions)
        return LAYER_STARTER;
    if (PcCGear_IsOpen())
        return LAYER_CGEAR;
    if (process == &FIELDMAP_PROC_FUNCS && shopOpen)
        return LAYER_SHOP;
    // A list of choices: the field's, the introduction's (a boy or a girl, yes or no), and a short scene's question
    if ((process == &FIELDMAP_PROC_FUNCS || process == &INTRO_PROC_FUNCTIONS || PcSceneSpeech_IsActive()) && choiceShown)
        return LAYER_CHOICE;
    if (BarShown())
        return LAYER_BAR;
    return LAYER_NONE;
}

// The field's menu and the first Pokémon's choice took touches on the lower screen, which is no longer shown.
bool PcOverlayUi_IsActive(void) {
    Overlay overlay = Current();
    return overlay == LAYER_FIELD_MENU || overlay == LAYER_STARTER;
}

// The commands are drawn as one column in slot order, so up and down go round them and left and right have nowhere to
// go. The game is sent no direction: its own cursor moves in two columns that are not on the screen.
static Uint16 FieldKeys(Uint16 keys, bool active) {
    static PcUiRepeat repeat = { .previous = PC_UI_KEYS_CARRIED };
    if (!active) {
        repeat.previous = PC_UI_KEYS_CARRIED;
        return keys;
    }
    const Uint16 moves = PcUiRepeat_Read(&repeat, keys) & (PAD_KEY_UP | PAD_KEY_DOWN);
    FieldMenuNativeState menu;
    if (FieldMenu_GetNativeState(&menu)) {
        u32 slots[6];
        int count = 0, at = 0;
        for (u32 slot = 0; slot < 6; slot++) {
            if (menu.items[slot] == FIELD_MENU_ITEM_NONE)
                continue;
            if (slot == menu.cursor)
                at = count;
            slots[count++] = slot;
        }
        // Never leave the cursor on the corner button, which is not drawn: B closes the menu
        if (menu.cursor >= 6 && count) {
            FieldMenu_SetNativeCursor(slots[0]);
        } else if (moves && pendingRow < 0 && count > 1) {
            FieldMenu_SetNativeCursor(slots[PcUi_GridMove(at, count, 1, moves)]);
            GFL_SndSEPlay(SEQ_SE_SELECT1);
        }
    }
    return keys & ~(PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT);
}

// The starter's yes and no. The choice screen updates twice for each reading of the keys, so its answers would step
// twice for one press.
static Uint16 StarterKeys(Uint16 keys) {
    static PcUiRepeat repeat = { .previous = PC_UI_KEYS_CARRIED };
    const Uint16 moves = PcUiRepeat_Read(&repeat, keys);
    const u16 *text;
    Font *font;
    AppTaskMenu *yesNo = NULL;
    AppTaskMenuNativeState answers;
    if (!Psel_GetNativeState(&text, &font, &yesNo) || !yesNo || !AppTaskMenu_GetNativeState(yesNo, &answers) ||
        !answers.count)
        return keys;
    int step = moves & PAD_KEY_DOWN ? 1 : moves & PAD_KEY_UP ? -1 : 0;
    if (step && answers.ready && answers.count > 1) {
        AppTaskMenu_SetCursorPos(yesNo, (answers.cursor + answers.count + step) % answers.count);
        GFL_SndSEPlay(SEQ_SE_SELECT1);
    }
    return keys & ~(PAD_KEY_UP | PAD_KEY_DOWN);
}

static void LeaveList(void) {
    listWalk.target = -1;
    listRepeat.previous = PC_UI_KEYS_CARRIED;
}

// A list or a pair of answers whose cursor the game keeps (cursor, or -1 while it shows none) and does not take round
// its ends. So the port takes up and down: one move and one sound a press, and the game's cursor follows unheard. click
// is a row to walk to and confirm, or -1; label marks the rows the cursor skips, or is NULL.
static Uint16 ListKeys(Uint16 keys, int cursor, int count, const bool *label, int click) {
    const Uint16 fresh = keys & ~listRepeat.previous;
    const Uint16 moves = PcUiRepeat_Read(&listRepeat, keys) & (PAD_KEY_UP | PAD_KEY_DOWN);
    // With no cursor up, the first key is the game's: it only brings the cursor up
    if (cursor < 0 && listWalk.target < 0 && click < 0)
        return keys;
    if (click >= 0)
        listWalk = (PcUiWalk){ .target = click };
    // Going back waits for nothing
    if (fresh & PAD_BUTTON_B)
        listWalk.target = -1;
    // A walk begun on the tick of a B would swallow it
    if (moves && !(fresh & PAD_BUTTON_B)) {
        const int at = listWalk.target >= 0 ? listWalk.target : cursor;
        int to = at;
        do
            to = PcUi_GridMove(to, count, 1, moves);
        while (to != at && label && to < LIST_ROWS && label[to]);
        if (to != at) {
            if (listWalk.target < 0)
                listWalk = (PcUiWalk){ 0 };
            listWalk.target = to;
            listWalk.stay = true;
            GFL_SndSEPlay(SEQ_SE_SELECT1);
        }
    }
    // Confirm pressed while the game's cursor is still on its way is for the row drawn as chosen
    if (listWalk.target >= 0 && (fresh & PAD_BUTTON_A))
        listWalk.stay = false;
    if (listWalk.target >= 0)
        listSpent |= keys & (PAD_BUTTON_A | PAD_BUTTON_B);
    keys = PcUiWalk_Keys(&listWalk, cursor, keys & ~listSpent, PAD_KEY_UP, PAD_KEY_DOWN);
    return listWalk.target >= 0 ? keys : keys & ~(PAD_KEY_UP | PAD_KEY_DOWN);
}

// Where the game's list will show from once its cursor has got to target: it scrolls as the cursor passes its middle
static int ListTop(int top, int cursor, int target, int shown, int count) {
    const int below = shown > 1 ? (shown + 1) / 2 : 0, above = shown > 1 ? shown - (shown + 1) / 2 - 1 : 0;
    if (target > cursor)
        return SDL_max(top, SDL_min(target - below, count - shown));
    if (target < cursor)
        return SDL_min(top, SDL_max(target - above, 0));
    return top;
}

// A click on a row of the shop's list, or on one of its answers, walks the game's own cursor there and confirms.
static Uint16 ShopKeys(Uint16 keys) {
    const int click = pendingRow;
    pendingRow = -1;
    // Nothing to walk while an amount is chosen (the arrows are the amount's) or a message is up
    if (shop.choosing || (shop.message && !shop.asking)) {
        LeaveList();
        return keys;
    }
    return ListKeys(keys, shop.asking ? shop.answer : shop.top + shop.row, shop.asking ? 2 : shop.count, NULL, click);
}

void PcOverlayUi_ToggleBar(void) {
    const bool was = Current() == LAYER_BAR;
    barHidden = !barHidden;
    // Only a bar that comes or goes is heard and seen to
    if (was == (Current() == LAYER_BAR))
        return;
    barPut = was ? SDL_GetTicks() : 0;
    PcUi_Sound(was ? PC_UI_SOUND_CLOSE : PC_UI_SOUND_OPEN);
}
void PcOverlayUi_SetFrameStats(float framesPerSecond, float milliseconds) {
    statsRate = framesPerSecond;
    statsTime = milliseconds;
}
void PcOverlayUi_ToggleFrameStats(void) {
    statsToggled = !statsToggled;
}
void PcOverlayUi_AskLeave(void) {
    // The host's key pressed again takes the question away: the game goes on
    if (leaving) {
        leaving = false;
        PcUi_Sound(PC_UI_SOUND_CLOSE);
        return;
    }
    leaving = true;
    // Nothing clicked or pressed before the question was asked is an answer to it
    pendingRow = -1;
    listWalk.target = -1;
    pendingKeys = 0;
    leaveCursor = LEAVE_STAY;
    leavePrevious = 0xffff;
}
bool PcOverlayUi_Leaving(void) {
    return leaving;
}
PcHostAnswer PcOverlayUi_TakeAnswer(void) {
    PcHostAnswer answer = leaveAnswer;
    leaveAnswer = PC_HOST_STAY;
    return answer;
}
static void AnswerLeave(unsigned answer) {
    leaving = false;
    leaveAnswer = answer == LEAVE_QUIT ? PC_HOST_QUIT : answer == LEAVE_TITLE ? PC_HOST_TITLE : PC_HOST_STAY;
}

Uint16 PcOverlayUi_FilterKeys(Uint16 keys) {
    if (leaving) {
        // The question takes every key, and the game sees none of them
        Uint16 pressed = (keys | pendingKeys) & ~leavePrevious;
        leavePrevious = keys;
        pendingKeys = 0;
        if (pressed & PAD_KEY_LEFT)
            leaveCursor = (leaveCursor + LEAVE_ANSWERS - 1) % LEAVE_ANSWERS;
        if (pressed & PAD_KEY_RIGHT)
            leaveCursor = (leaveCursor + 1) % LEAVE_ANSWERS;
        if (pressed & (PAD_KEY_LEFT | PAD_KEY_RIGHT))
            GFL_SndSEPlay(SEQ_SE_SELECT1);
        if (pressed & PAD_BUTTON_B) {
            AnswerLeave(LEAVE_STAY);
            PcUi_Sound(PC_UI_SOUND_BACK);
        } else if ((pressed & PAD_BUTTON_A) || pendingRow >= 0) {
            AnswerLeave(pressed & PAD_BUTTON_A ? leaveCursor : (unsigned)pendingRow);
            PcUi_Sound(PC_UI_SOUND_CHOOSE);
        }
        pendingRow = -1;
        return 0;
    }
    listSpent &= keys;
    keys &= ~listSpent;
    Overlay overlay = Current();
    if (overlay == LAYER_FIELD_MENU) {
        keys |= pendingKeys;
        pendingKeys = 0;
    }
    keys = FieldKeys(keys, overlay == LAYER_FIELD_MENU);
    if (overlay != LAYER_SHOP && overlay != LAYER_CHOICE)
        LeaveList();
    if (overlay == LAYER_STARTER)
        keys = StarterKeys(keys);
    // A click that is held reads on while its message is there, and not the next one it finds
    speechHeld = speechHeld && speechShown && overlay == LAYER_NONE && (SDL_GetMouseState(NULL, NULL) & SDL_BUTTON_LMASK);
    if (overlay == LAYER_NONE) {
        if (speechShown || PcSceneSpeech_IsActive()) {
            keys |= pendingKeys | (speechHeld ? PAD_BUTTON_A : 0);
        }
        pendingKeys = 0;
        pendingRow = -1;
        return PcCGear_FilterKeys(keys);
    }
    keys |= pendingKeys;
    pendingKeys = 0;
    if (overlay == LAYER_SHOP)
        return ShopKeys(keys);
    if (overlay == LAYER_BAR || overlay == LAYER_CGEAR) {
        pendingRow = -1;
        return PcCGear_FilterKeys(keys);
    }
    if (overlay == LAYER_CHOICE) {
        // The answers on the lower screen of a short scene take a touch
        if (sceneChoice && pendingRow >= 0 && PcSceneSpeech_Touch(pendingRow)) {
            pendingRow = -1;
            return keys;
        }
        // A clicked row: the list's own cursor is walked to it and confirmed, as in the shop
        const int click = pendingRow < 0 ? -1 : choiceDrawnTop + pendingRow;
        pendingRow = -1;
        return ListKeys(keys, choiceCursor < 0 ? -1 : choiceTop + choiceCursor, choiceTotal, sceneChoice ? NULL : listLabels,
                        click);
    }
    if (pendingRow >= 0) {
        const u16 *text;
        Font *font;
        AppTaskMenu *yesNo = NULL;
        if (overlay == LAYER_FIELD_MENU)
            FieldMenu_SetNativeCursor((u32)pendingRow);
        else if (overlay == LAYER_STARTER && Psel_GetNativeState(&text, &font, &yesNo) && yesNo)
            AppTaskMenu_SetCursorPos(yesNo, (u32)pendingRow);
        keys |= PAD_BUTTON_A;
        pendingRow = -1;
    }
    return keys;
}

bool PcOverlayUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    if (event->type == SDL_EVENT_KEY_DOWN && event->key.scancode == SDL_SCANCODE_C &&
        !PcSettings_Key(SDL_SCANCODE_C) && PcOverlayUi_CGearRunning()) {
        if (!event->key.repeat)
            PcCGear_Toggle();
        return true;
    }
    if (leaving) {
        // The question's keys by the one resolver, whether they come as events or are found held
        if (event->type == SDL_EVENT_KEY_DOWN) {
            pendingKeys |= PcUi_MenuEventKey(event);
            return true;
        }
        if (event->type != SDL_EVENT_MOUSE_BUTTON_DOWN || event->button.button != SDL_BUTTON_LEFT)
            return event->type == SDL_EVENT_MOUSE_BUTTON_DOWN || event->type == SDL_EVENT_MOUSE_WHEEL;
        PcUiAction answer = PcUi_PointerAction(video, event, &pendingRow, LAYER_LEAVE);
        if (answer.kind == PC_UI_ACTION_ROW)
            pendingRow = answer.value;
        return true;
    }
    Overlay overlay = Current();
    if (overlay == LAYER_CGEAR)
        return PcCGear_HandleEvent(video, event);
    // The wheel moves the cursor of a list and changes an amount, as the arrows do
    if (event->type == SDL_EVENT_MOUSE_WHEEL && (overlay == LAYER_SHOP || overlay == LAYER_CHOICE)) {
        pendingKeys |= PcUi_EventKey(event);
        return true;
    }
    // A click anywhere reads on
    if (overlay == LAYER_NONE && (speechShown || PcSceneSpeech_IsActive()) && event->type == SDL_EVENT_MOUSE_BUTTON_DOWN && event->button.button == SDL_BUTTON_LEFT) {
        pendingKeys |= PAD_BUTTON_A;
        speechHeld = true;
        return true;
    }
    if (overlay == LAYER_NONE || event->type != SDL_EVENT_MOUSE_BUTTON_DOWN ||
        event->button.button != SDL_BUTTON_LEFT)
        return false;
    PcUiAction action = PcUi_PointerAction(video, event, &pendingRow, overlay);
    if (overlay == LAYER_BAR) {
        // Only the bar's own hints take a click: the rest of the screen is the field's
        if (action.kind == PC_UI_ACTION_KEY)
            pendingKeys |= action.value;
        return action.kind == PC_UI_ACTION_KEY;
    }
    if (overlay == LAYER_FIELD_MENU && action.kind == PC_UI_ACTION_CUSTOM) {
        PcOverlayUi_AskLeave();
        return true;
    }
    if (action.kind == PC_UI_ACTION_ROW)
        pendingRow = action.value;
    else if (action.kind == PC_UI_ACTION_KEY)
        pendingKeys |= action.value;
    else if (overlay == LAYER_SHOP && shop.message && !shop.asking && !shop.choosing)
        pendingKeys |= PAD_BUTTON_A; // a click anywhere reads on, as it does for any message
    return true;
}

static void DrawFieldMenu(void) {
    FieldMenuNativeState menu;
    if (!FieldMenu_GetNativeState(&menu))
        return;
    // The shade covers the scene; the commands hold to its right edge, the party to its left, the hints to the
    // bottom corners
    float bounds[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, bounds);
    PcMenuSkin_Add(PC_MENU_FIELD_SHADE, bounds[0], bounds[1], bounds[2] - bounds[0], bounds[3] - bounds[1], 0);
    PcUiAnchor before = PcUiSpace_Anchor(PC_UI_ANCHOR_RIGHT);
    // The commands come in from the right as the menu opens: a menu's 140 ms and 12 pixels, by the clock
    static Uint64 opened, lastDrawn;
    Uint64 now = SDL_GetTicks();
    if (now - lastDrawn > 250)
        opened = now;
    lastDrawn = now;
    float slide = (1 - PcUi_Ease(opened, PC_UI_MOTION_MENU_OPEN)) * PC_UI_MOTION_TRAVEL;
    // Section 9: a column 360 wide, 16 from the right edge, of buttons 80 high and 8 apart, its middle on the
    // middle of what is above the footer's strip. Six commands start at 84. Selection changes no geometry.
    enum { COMMAND_WIDTH = 360, COMMAND_HEIGHT = 80, COMMAND_GAP = 8, COMMAND_MARGIN = 16 };
    unsigned commands = 0;
    for (u32 slot = 0; slot < 6; slot++)
        commands += menu.items[slot] != FIELD_MENU_ITEM_NONE;
    float y = commands ? (PC_UI_FOOTER_BAR_TOP - (commands * COMMAND_HEIGHT + (commands - 1) * COMMAND_GAP)) / 2.0f : 0;
    for (u32 slot = 0; slot < 6; slot++) {
        if (menu.items[slot] == FIELD_MENU_ITEM_NONE)
            continue;
        PcUiRect rect = { PC_UI_WIDTH - COMMAND_MARGIN - COMMAND_WIDTH + slide, y, COMMAND_WIDTH, COMMAND_HEIGHT };
        PcUi_SkinControl(PC_MENU_FIELD_COMMAND, rect, menu.cursor == slot,
                         (PcUiAction){ PC_UI_ACTION_ROW, (int)slot });
        int item = menu.items[slot];
        if (item == FIELD_MENU_ITEM_POKEMON && g_GameSystem) {
            GameData *data = GSYS_GetGameData(g_GameSystem);
            PokeParty *party = data ? GameData_GetParty(data) : NULL;
            if (party) {
                PcUiSpace_Anchor(PC_UI_ANCHOR_LEFT);
                const PcUiMotion motion = PcUi_MotionBegin();
                PcPartyView_DrawPreview(menu.font, party);
                PcUi_MotionEnd(motion, -slide, 0, 1);
                PcUiSpace_Anchor(PC_UI_ANCHOR_RIGHT);
            }
        }
        bool shared = item == FIELD_MENU_ITEM_POKEMON || item == FIELD_MENU_ITEM_BAG;
        bool icon = shared || item == FIELD_MENU_ITEM_POKEDEX || item == FIELD_MENU_ITEM_TRAINER_CARD ||
                    item == FIELD_MENU_ITEM_SAVE || item == FIELD_MENU_ITEM_OPTIONS;
        if (icon) {
            unsigned index = item == FIELD_MENU_ITEM_POKEMON        ? 18
                             : item == FIELD_MENU_ITEM_BAG          ? 17
                             : item == FIELD_MENU_ITEM_POKEDEX      ? 0
                             : item == FIELD_MENU_ITEM_TRAINER_CARD ? 1
                             : item == FIELD_MENU_ITEM_SAVE         ? 2
                                                                    : 3;
            // 44 by 44, 20 from the button's left edge, centred down
            PcMenuSkin_Add(shared ? PC_BATTLE_ICON : PC_MENU_FIELD_ICON, rect.x + 20, rect.y + (COMMAND_HEIGHT - 44) / 2.0f, 44, 44, index);
        }
        // Every label starts 84 from its button's left edge, centred down on its capitals
        float labelScale = PcUi_Style(PC_UI_TEXT_CARD_TITLE)->scale;
        float labelTop = PcUi_RoleLineTop(menu.font, PC_UI_TEXT_CARD_TITLE, labelScale, rect.y + COMMAND_HEIGHT / 2.0f);
        PcUi_RoleText(menu.font, menu.names[slot], rect.x + 84, labelTop, rect.x + COMMAND_WIDTH - 40,
                      labelTop + 16 * labelScale + 1, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
        y += COMMAND_HEIGHT + COMMAND_GAP;
    }
    PcUiSpace_Anchor(PC_UI_ANCHOR_BOTTOM_LEFT);
    float hints = PcUiFrame_DirectionHintAt(menu.font, "Move", PcUiFrame_FooterLeft(), PcUiFrame_FooterCenter()) + PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_ButtonHintAt(menu.font, PAD_BUTTON_A, "Open", hints, PcUiFrame_FooterCenter()) + PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_ButtonHintAt(menu.font, PAD_BUTTON_B, "Close", hints, PcUiFrame_FooterCenter()) + PC_UI_KEY_GROUP_GAP;
    // Leaving for the title screen, or leaving altogether, is asked about first; its group follows the others
    const char *key = PcSettings_UsingController() ? PcSettings_LeaveMark() : "F10";
    if (key) {
        float leave = PcUiFrame_KeyHintAt(menu.font, key, "Title screen / Quit", hints, PcUiFrame_FooterCenter(), 44, 0);
        PcUi_Control((PcUiShape){ .rect = { hints, PcUiFrame_FooterCenter() - PC_UI_KEY_HEIGHT / 2, leave - hints, PC_UI_KEY_HEIGHT } },
                     (PcUiAction){ PC_UI_ACTION_CUSTOM, 0 });
    }
    PcUiSpace_Anchor(before);
}

// Section 17: what comes up in the scene does so from 12 px away, on the side it belongs to; x and y point to that side
static void EndFrom(PcUiMotion motion, float shown, float x, float y) {
    PcUi_MotionEnd(motion, x * (1 - shown) * PC_UI_MOTION_TRAVEL, y * (1 - shown) * PC_UI_MOTION_TRAVEL, shown);
}

// The game's own shop windows and sprites are left out of the picture while this draws the shop.
bool PcOverlayUi_ShopOpen(void) {
    return Current() == LAYER_SHOP;
}

static void DrawShop(void) {
    static const char *const titles[] = { "POKÉ MART", "BATTLE POINTS", "MOVE TUTOR" };
    static const char *const funds[] = { "MONEY", "BP", "SHARDS" };
    // The game's fonts draw the dollar sign as the Pokémon dollar's
    const char *sign = shop.currency ? "" : "$";
    Font *font = shop.font;
    char text[32];
    float bounds[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, bounds);
    PcMenuSkin_Add(PC_MENU_FIELD_SHADE, bounds[0], bounds[1], bounds[2] - bounds[0], bounds[3] - bounds[1], 0);
    // The shop's name and money come from the left, its list from the right, row after row, and its foot from below.
    // The list's rows are known by their place in it, so that scrolling brings none up again
    const float header = PcUi_Shown(&shop, 0, 0, PC_UI_MOTION_PANEL), foot = PcUi_Shown(&shop, 1, 0, PC_UI_MOTION_PANEL);
    PcUiMotion motion = PcUi_MotionBegin();
    PcMenuSkin_Add(PC_BATTLE_ACTION, 24, 40, 320, 52, PC_MENU_SKIN_FRAME);
    PcUi_RoleLabel(font, titles[shop.currency], 44, 50, 330, 90, PC_UI_CYAN, PC_UI_TEXT_CARD_TITLE);
    PcMenuSkin_Add(PC_BATTLE_ACTION, 24, 100, 320, 52, PC_MENU_SKIN_FRAME);
    PcUi_RoleLabel(font, funds[shop.currency], 44, 114, 180, 146, PC_UI_MUTED, PC_UI_TEXT_LABEL);
    // Money runs to its new sum in whole units. The last one is not left to the glide, which a float this large may
    // never finish
    const float held = PcUi_Glide(&shop, shop.currency, (float)shop.balance, PC_UI_MOTION_VALUE);
    const u32 money = SDL_fabsf(held - (float)shop.balance) < 2 ? (u32)shop.balance : (u32)held;
    SDL_snprintf(text, sizeof(text), "%s%u", sign, (unsigned)money);
    PcUi_RightLabel(font, text, 180, 108, 326, 148, PC_UI_WHITE, PC_UI_TEXT_VALUE);
    EndFrom(motion, header, -1, 0);

    // The game's list keeps seven rows on screen. While its cursor is on the way, it is drawn as it will stand.
    u32 cursor = shop.top + shop.row, top = shop.top, answer = shop.answer;
    if (listWalk.target >= 0 && shop.asking) {
        answer = (u32)listWalk.target;
    } else if (listWalk.target >= 0) {
        top = (u32)ListTop(shop.top, (int)cursor, listWalk.target, SDL_min(shop.count, 7), shop.count);
        cursor = (u32)listWalk.target;
    }
    for (u32 i = 0; i < 7 && top + i < shop.count; i++) {
        u32 entry = top + i;
        bool selected = entry == cursor, cancel = entry == (u32)shop.count - 1;
        PcUiRect rect = { 796, 40 + i * 64.0f, 460, 60 };
        // A row takes clicks only while the list is being browsed
        bool browsing = !shop.message && !shop.choosing && !shop.asking;
        const float row = PcUi_Shown(&shop, 0x100 + i, i * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
        motion = PcUi_MotionBegin();
        PcUi_SkinControl(PC_BATTLE_MOVE, rect, selected,
                         (PcUiAction){ browsing ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, (int)entry });
        PcUi_RoleText(font, shop.labels[entry], rect.x + 20, rect.y + 14, rect.x + 330, rect.y + 52,
                      cancel ? PC_UI_MUTED : PC_UI_WHITE, PC_UI_TEXT_VALUE);
        if (cancel) {
            EndFrom(motion, row, 1, 0);
            continue;
        }
        if (shop.listMode == 2)
            PcUi_CenteredTypeBadge(PML_MoveGetType(shop.items[entry]), i, 6, rect.x + 256, rect.y, 84, rect.height);
        SDL_snprintf(text, sizeof(text), "%s%u", sign, (unsigned)shop.prices[entry]);
        PcUi_RightLabel(font, text, rect.x + 330, rect.y + 14, rect.x + 440, rect.y + 52,
                        shop.prices[entry] > shop.balance ? PC_UI_DANGER : PC_UI_WHITE, PC_UI_TEXT_VALUE);
        EndFrom(motion, row, 1, 0);
    }
    // More above and below: each mark and its click are one rectangle
    const PcUiRect more[2] = { { 796, 10, 460, 30 }, { 796, 484, 460, 30 } };
    if (top) {
        PcUi_BoxLabel(font, "▲", more[0], 0, PC_UI_CYAN, PC_UI_TEXT_LABEL);
        PcUi_Control((PcUiShape){ .rect = more[0] }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_KEY_UP });
    }
    if (top + 7 < shop.count) {
        PcUi_BoxLabel(font, "▼", more[1], 0, PC_UI_CYAN, PC_UI_TEXT_LABEL);
        PcUi_Control((PcUiShape){ .rect = more[1] }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_KEY_DOWN });
    }

    // What it says stands on the window's own foot, with the hints
    PcUi_Origin(0, PcUiFrame_FooterDrop());
    motion = PcUi_MotionBegin();
    PcMenuSkin_Add(PC_BATTLE_NOTICE, bounds[0], 570, bounds[2] - bounds[0], 150, 1);
    u32 item = shop.message ? shop.item : cursor < (u32)shop.count - 1 ? shop.items[cursor] : 0;
    float left = 30;
    if (item && shop.listMode != 2) {
        PcUi_ItemIcon(item, 6, 26, 584, 80);
        left = 118;
    }
    if (item && shop.listMode == 2) {
        // Under the shards, what the move in hand is
        PcUi_Origin(0, 0);
        PcUi_CutPanel(24, 160, 320, 156, 10, PC_UI_PANEL, 1, PC_UI_SECONDARY, 2, -0.35f);
        PcTutor_DrawMove(font, item, (PcUiRect){ 44, 176, 282, 124 });
        PcUi_ItemIcon(shop.currencyItem, 7, 144, 104, 44);
        PcUi_Origin(0, PcUiFrame_FooterDrop());
    }
    if (shop.message) {
        PcUi_RoleParagraph(font, shop.message, left, 592, 820, 664, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_VALUE);
    } else if (item) {
        u16 info[512];
        GFL_MsgDataLoadRawStr(shop.info, item, info, SDL_arraysize(info));
        PcUi_RoleParagraph(font, info, left, 586, 1250, 670, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    }
    EndFrom(motion, foot, 0, 1);
    // The amount, or the answers, come up over the foot
    const float asked = shop.choosing || shop.asking ? PcUi_Shown(&shop, shop.choosing ? 2 : 3, 0, PC_UI_MOTION_PANEL) : 1;
    motion = PcUi_MotionBegin();
    if (shop.choosing) {
        PcMenuSkin_Add(PC_BATTLE_ACTION, 848, 582, 400, 88, 1);
        SDL_snprintf(text, sizeof(text), "x %02d", shop.amount);
        PcUi_RoleLabel(font, text, 872, 606, 1000, 650, PC_UI_INK, PC_UI_TEXT_CARD_TITLE);
        SDL_snprintf(text, sizeof(text), "%s%u", sign, (unsigned)(shop.price * shop.amount));
        PcUi_RightLabel(font, text, 1000, 606, 1226, 650, PC_UI_INK, PC_UI_TEXT_CARD_TITLE);
    } else if (shop.asking) {
        static const char *const answers[] = { "Yes", "No" };
        for (u32 i = 0; i < 2; i++) {
            PcUi_SkinControl(PC_BATTLE_ACTION, PcUi_AnswerRect(i), answer == i ? 1 : 4,
                             (PcUiAction){ PC_UI_ACTION_ROW, (int)i });
            PcUi_BoxLabel(font, answers[i], PcUi_AnswerRect(i), 22,
                          answer == i ? PC_UI_INK : PC_UI_WHITE, PC_UI_TEXT_VALUE);
        }
    }
    EndFrom(motion, asked, 0, 1);
    PcUi_Origin(0, 0);
    motion = PcUi_MotionBegin();
    float hints = PcUiFrame_DirectionHintAt(font, shop.choosing ? "Amount" : "Browse", PcUiFrame_FooterLeft(), PcUiFrame_FooterCenter()) +
                  PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_A, shop.choosing ? "Buy" : "Select", hints, PcUiFrame_FooterCenter()) +
            PC_UI_KEY_GROUP_GAP;
    PcUiFrame_ButtonHintAt(font, PAD_BUTTON_B, "Back", hints, PcUiFrame_FooterCenter());
    EndFrom(motion, foot, 0, 1);
}

// A slim bar along the top of the field: where the player is, the time, and the keys of the two things the lower
// screen was for. Nothing the port cannot do is shown on it. shown is how far in it is, from the top.
static void DrawBar(float shown) {
    FieldMsgBG *printer = Field_GetMsgBGSys(GSYS_GetField(g_GameSystem));
    Font *font = printer ? MsgBGPrinter_GetFont(printer) : NULL;
    if (!font)
        return;
    u32 zone = PlayerState_GetZoneID(GSYS_GetPlayerState(g_GameSystem));
    if (zone != barZone) {
        barZone = zone;
        barPlace[0] = 0xffff;
        // Join Avenue's name is the player's own, kept elsewhere; the bar leaves it out
        if (!IsZoneJoinAvenue((u16)zone) && !IsZoneJoinAvenueSubZone((u16)zone)) {
            MsgData *names = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_PLACE_NAMES, HEAPID_USER);
            GFL_MsgDataLoadRawStr(names, ZoneData_GetPlaceNameID((u16)zone), barPlace, SDL_arraysize(barPlace));
            GFL_MsgDataFree(names);
        }
    }
    RTCDate date;
    RTCTime time;
    char clock[16];
    RTC_GetCachedDateTime(&date, &time);
    SDL_snprintf(clock, sizeof(clock), "%02u:%02u", time.hour, time.minute);
    bool contrast = PcSettings_Get()->highContrast != 0;
    // The bar spans the scene whatever its shape: the place at the top left, the clock in the middle, the hints
    // at the top right
    float bounds[4];
    const PcUiMotion motion = PcUi_MotionBegin();
    PcUiAnchor before = PcUiSpace_Anchor(PC_UI_ANCHOR_TOP_LEFT);
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_TOP_LEFT, bounds);
    // 36 high (section 8): the panel's colour over the scene, with a thin edge of the version's accent
    enum { BAR = 36 };
    PcUi_Fill(bounds[0], 0, bounds[2] - bounds[0], BAR - 2, -0.40f, PC_UI_PANEL, contrast ? 1 : 0.78f);
    PcUi_Fill(bounds[0], BAR - 2, bounds[2] - bounds[0], 2, -0.40f, PC_UI_ACCENT_DEEP, 1);
    // The pointer of the port's headings, cut in steps; the place's name from 12 in, centred on the bar
    for (unsigned i = 0; i < 4; i++)
        PcUi_Fill(PC_UI_EDGE_MARGIN + i * 3.0f, 8 + i * 3.0f, 3, 20 - i * 6.0f, -0.42f, PC_UI_ACCENT, 1);
    float placeScale = PcUi_Style(PC_UI_TEXT_VALUE)->scale;
    float placeTop = PcUi_RoleLineTop(font, PC_UI_TEXT_VALUE, placeScale, BAR / 2.0f);
    PcUi_RoleText(font, barPlace, PC_UI_EDGE_MARGIN + 24, placeTop, 520, placeTop + 16 * placeScale + 1, PC_UI_WHITE,
                  PC_UI_TEXT_VALUE);
    PcUiSpace_Anchor(PC_UI_ANCHOR_TOP);
    // The clock, centred on the scene's middle whatever stands beside it
    PcUi_CutPanel(576, 0, 128, BAR, 8, PC_UI_PANEL_RAISED, 1, PC_UI_ACCENT, 2, -0.42f);
    PcUi_BoxLabel(font, clock, (PcUiRect){ 576, 0, 128, BAR }, 4, PC_UI_WHITE, PC_UI_TEXT_VALUE);
    PcUiSpace_Anchor(PC_UI_ANCHOR_TOP_RIGHT);
    float right = PcUiFrame_ButtonHint(font, PAD_BUTTON_X, "Menu", PC_UI_WIDTH - PC_UI_EDGE_MARGIN, BAR / 2.0f) - PC_UI_KEY_GROUP_GAP;
    right = PcUiFrame_ButtonHint(font, PAD_BUTTON_Y, "Item", right, BAR / 2.0f) - PC_UI_KEY_GROUP_GAP;
    if (PcOverlayUi_CGearRunning())
        PcUiFrame_ButtonHint(font, PAD_BUTTON_SELECT, "C-Gear", right, BAR / 2.0f);
    PcUiSpace_Anchor(before);
    EndFrom(motion, shown, 0, -1);
}

void PcOverlayUi_DrawHost(void) {
    bool stats = (PcSettings_Get()->showFps != 0) != statsToggled;
    if (!stats && !leaving)
        return;
    // Whatever drew before this began the frame's text; the host's begins it only if nothing did
    if (!PcUi_Started() && !PcUi_Begin())
        return;
    PcUi_FrontText(true);
    Font *font = PcStartUi_HostFont();
    if (stats) {
        char text[48];
        SDL_snprintf(text, sizeof(text), "%.0f FPS  %.1f ms", statsRate, statsTime);
        PcUi_Solid(1084, 44, 186, 26, PC_UI_PANEL, 0.85f);
        PcUi_Fill(1084, 44, 3, 26, -0.62f, PC_UI_ACCENT, 1);
        PcUi_AlignedLabel(font, text, 1094, 47, 1264, 70, PC_UI_WHITE, 1.3f, PC_UI_FONT_BOLD, 0);
    }
    if (!leaving)
        return;
    static const char *const answers[LEAVE_ANSWERS] = { "STAY", "TITLE SCREEN", "QUIT" };
    PcGx.battle_ui = true;
    PcUi_BeginControls(&pendingRow, LAYER_LEAVE);
    float scene[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, scene);
    PcUi_Solid(scene[0], scene[1], scene[2] - scene[0], scene[3] - scene[1], PC_UI_PURE_BLACK,
               0.62f * PcUi_Shown(&leaving, 0, 0, PC_UI_MOTION_MODAL));
    // In front of everything, the text included, so these are drawn nearer than the text of what is underneath
    // Section 16's window; three answers need 780 across
    PcUi_FrontText(true);
    PcUiModalSpec modal = { .title = "Leave the game?", .lines = { "Anything since the last save will be lost." }, .lineCount = 1,
                            .answerCount = LEAVE_ANSWERS, .chosen = (int)leaveCursor, .width = 780, .depth = -0.63f };
    for (unsigned i = 0; i < LEAVE_ANSWERS; i++) {
        modal.answers[i] = answers[i];
        modal.actions[i] = (PcUiAction){ PC_UI_ACTION_ROW, (int)i };
    }
    PcUi_Modal(font, &modal);
}

bool PcOverlayUi_HasStarterPrompt(void) {
    const u16 *text;
    Font *font;
    AppTaskMenu *yesNo;
    AppTaskMenuNativeState answers;
    return Current() == LAYER_STARTER && Psel_GetNativeState(&text, &font, &yesNo) && text[0] != 0xffff &&
           (!yesNo || (AppTaskMenu_GetNativeState(yesNo, &answers) && answers.count));
}

// Which of the three the game's own line names, by the Pokémon's name as the game spells it: 0 to 2, or the one
// named last while the line is a question about it. -1 before any was named.
static int starterChoice = -1;
static int StarterChoice(const u16 *text, bool *named) {
    static const u16 species[3] = { SPECIES_SNIVY, SPECIES_TEPIG, SPECIES_OSHAWOTT };
    static MsgData *names;
    *named = true;
    if (!names)
        names = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_SPECIES_NAMES, HEAPID_SYSTEM);
    for (int i = 0; i < 3; i++) {
        u16 name[16];
        GFL_MsgDataLoadRawStr(names, species[i], name, SDL_arraysize(name));
        for (u32 at = 0; text[at] != 0xffff && name[0] != 0xffff; at++) {
            u32 length = 0;
            while (name[length] != 0xffff && text[at + length] == name[length])
                length++;
            if (name[length] == 0xffff)
                return starterChoice = i;
        }
    }
    *named = false;
    return starterChoice;
}

// A line of one of the banks that hold a line for each species
static const u16 *StarterText(MsgData **bank, u32 bankId, u16 species) {
    static u16 text[256];
    if (!*bank)
        *bank = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, bankId, HEAPID_SYSTEM);
    GFL_MsgDataLoadRawStr(*bank, species, text, SDL_arraysize(text));
    return text;
}

// The choice of the first Pokémon (pc/UI_DESIGN.md, section 15): the case fills the screen, and a band across its
// foot tells of the one the cursor is on, as the Pokédex does. The game's own light says which ball that is.
static void DrawStarter(void) {
    static const u16 species[3] = { SPECIES_SNIVY, SPECIES_TEPIG, SPECIES_OSHAWOTT };
    static const u8 types[3] = { TYPE_GRASS, TYPE_FIRE, TYPE_WATER };
    static const u32 accents[3] = { PC_UI_TYPE_GRASS, PC_UI_TYPE_FIRE, PC_UI_TYPE_WATER };
    static MsgData *names, *categories, *entries;
    enum { TOP = 516, TEXT_LEFT = 420, TEXT_RIGHT = 1160, ANSWER_LEFT = 900 };
    const u16 *text;
    Font *font;
    AppTaskMenu *yesNo;
    AppTaskMenuNativeState answers;
    if (!Psel_GetNativeState(&text, &font, &yesNo)) {
        starterChoice = -1;
        return;
    }
    u16 namesBank, categoryBank, entryBank;
    PokedexInfo_GetNativeLanguageBanks(6, &namesBank, &categoryBank, &entryBank); // English
    bool asking = yesNo && AppTaskMenu_GetNativeState(yesNo, &answers) && answers.count;
    if (text[0] == 0xffff && !asking)
        return;
    bool named;
    const int choice = StarterChoice(text, &named);
    float bounds[4];
    PcUiAnchor before = PcUiSpace_Anchor(PC_UI_ANCHOR_BOTTOM);
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_BOTTOM, bounds);
    const float wide = bounds[2] - bounds[0];
    // The band comes up from below; the one it tells of, and what it says, come up again when they become others
    static u8 starter;
    const bool own = asking || !named || choice < 0;
    const float band = PcUi_Shown(&starter, 0, 0, PC_UI_MOTION_PANEL);
    PcUiMotion motion = PcUi_MotionBegin();
    PcUi_Fill(bounds[0], TOP, wide, PC_UI_FOOTER_BAR_TOP - TOP, -0.40f, PC_UI_PANEL, 1);
    PcUi_Fill(bounds[0], TOP, wide, 6, -0.42f, choice >= 0 ? accents[choice] : PC_UI_ACCENT, 1);
    EndFrom(motion, band, 0, 1);
    if (choice >= 0) {
        const float told = PcUi_Shown(&starter, 0x10 + choice, 0, PC_UI_MOTION_PANEL);
        motion = PcUi_MotionBegin();
        PcUi_PokemonPicture(species[choice], 270, PC_UI_FOOTER_BAR_TOP - 8, 4, -0.43f);
        const float nameScale = PcUi_Style(PC_UI_TEXT_HERO_VALUE)->scale;
        const float top = PcUi_RoleLineTop(font, PC_UI_TEXT_HERO_VALUE, nameScale, TOP + 42);
        const u16 *name = StarterText(&names, namesBank, species[choice]);
        const float width = PcUi_RoleTextWidth(font, name, PC_UI_TEXT_HERO_VALUE);
        PcUi_RoleText(font, name, TEXT_LEFT, top, TEXT_LEFT + 320, top + 16 * nameScale + 1, PC_UI_WHITE, PC_UI_TEXT_HERO_VALUE);
        PcUi_TypeBadge(types[choice], 0, 6, TEXT_LEFT + width + 20, TOP + 29, 96, 26);
        const float kindScale = PcUi_Style(PC_UI_TEXT_BODY)->scale;
        const float kindTop = PcUi_RoleLineTop(font, PC_UI_TEXT_BODY, kindScale, TOP + 43);
        PcUi_RoleText(font, StarterText(&categories, categoryBank, species[choice]), TEXT_LEFT + width + 136, kindTop,
                      TEXT_RIGHT, kindTop + 16 * kindScale + 1, PC_UI_SECONDARY, PC_UI_TEXT_BODY);
        EndFrom(motion, told, 0, 1);
    }
    // What the Pokédex says of it; the game's own words while it asks, or before any was looked at
    const float said = PcUi_Shown(&starter, 0x20 + (choice + 1) * 2 + own, 0, PC_UI_MOTION_PANEL);
    motion = PcUi_MotionBegin();
    const u16 *words = own ? text : StarterText(&entries, entryBank, species[choice]);
    if (words[0] != 0xffff)
        PcUi_RoleParagraph(font, words, TEXT_LEFT, TOP + (choice >= 0 ? 76 : 40), asking ? ANSWER_LEFT - 24 : TEXT_RIGHT, PC_UI_FOOTER_BAR_TOP - 8,
                           PC_UI_WHITE, PC_UI_TEXT_BODY);
    EndFrom(motion, said, 0, 1);
    for (u32 i = 0; asking && i < answers.count && i < 2; i++) {
        const PcUiRect rect = { ANSWER_LEFT, TOP + 26 + i * 64.0f, TEXT_RIGHT - ANSWER_LEFT, 56 };
        const float lit = answers.cursor == i ? PcUi_Lit(rect) : 0;
        const float row = PcUi_Shown(&starter, 0x100 + i, i * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
        motion = PcUi_MotionBegin();
        PcUi_CutPanel(rect.x, rect.y, rect.width, rect.height, 6, PcUi_Mix(PC_UI_PANEL_RAISED, PC_UI_ACCENT_DEEP, lit), 1,
                      PcUi_Mix(PC_UI_PANEL_LINE, PC_UI_ACCENT_PALE, lit), 2, -0.43f);
        PcUi_Control(PcUi_CutShape(rect, 6),
                     (PcUiAction){ answers.ready ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, (int)i });
        PcUi_BoxText(font, answers.labels[i], rect, 12, PC_UI_WHITE, PC_UI_TEXT_VALUE);
        EndFrom(motion, row, 1, 0);
    }
    // The keys, as the player bound them, along the foot of what shows
    motion = PcUi_MotionBegin();
    PcMenuSkin_Add(PC_MENU_FOOTER, bounds[0], PC_UI_FOOTER_BAR_TOP, wide, bounds[3] - PC_UI_FOOTER_BAR_TOP, 0);
    float hints = bounds[0] + PC_UI_FOOTER_HINT_LEFT;
    if (asking) {
        hints = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_A, "Select", hints, PC_UI_FOOTER_HINT_CENTER) + PC_UI_KEY_GROUP_GAP;
        PcUiFrame_ButtonHintAt(font, PAD_BUTTON_B, "Cancel", hints, PC_UI_FOOTER_HINT_CENTER);
    } else {
        hints = PcUiFrame_SidewaysHintAt(font, "Choose", hints, PC_UI_FOOTER_HINT_CENTER) + PC_UI_KEY_GROUP_GAP;
        PcUiFrame_ButtonHintAt(font, PAD_BUTTON_A, "Select", hints, PC_UI_FOOTER_HINT_CENTER);
    }
    EndFrom(motion, band, 0, 1);
    PcUiSpace_Anchor(before);
}

// Dialogue (pc/UI_DESIGN.md, section 14). The window, its words, its tail and the choices are pc/dialogue_window.c's;
// this file only says what is to be said: the field's talk windows, its system windows and signs, and the message
// window of the new game's introduction. The words are the game's own, printed at the game's pace: each source gives
// the part of the game's text its print stream has reached.
typedef struct {
    PcDialogueSpec spec;
    // The game's own window, kept off its screen while the port's stands in for it
    BmpWin *window;
    // The point of the field the game attached the balloon to
    const VecFx32 *target;
    // A framed window stands where the game put it, among other things of its layer: only its own tiles are blanked
    bool framed;
} Speech;

// What a stream has printed of its page. That it pauses does not say a key is awaited: a message may go on by itself, and
// the game puts its own mark up when it does wait
static void StreamRange(PrintStream *stream, PcDialogueSpec *spec) {
    PrintStreamNativeState state;
    PrintStream_GetNativeState(stream, &state);
    spec->from = state.page;
    spec->to = state.cursor;
}

// A window of tiles: its words, its place on the console's screen (24 tiles high) and how many lines it has
static void WindowRange(const MsgWinNativeState *state, Speech *say) {
    say->window = state->window;
    say->spec.atTop = BmpWin_GetPosY(state->window) < 12;
    say->spec.maxLines = BmpWin_GetSizeY(state->window) / 2;
    if (state->stream) {
        StreamRange(state->stream, &say->spec);
    } else {
        say->spec.from = say->spec.to = state->text;
        while (*say->spec.to != 0xffff)
            say->spec.to++;
    }
    say->spec.waiting = state->waiting != 0;
    say->spec.busy = state->busy != 0;
}

static u32 Speeches(Speech *out, u32 max) {
    u32 count = 0;
    const GameProcFunctions *process = GCTX_ProcMgrCurrentFunctions();
    const PcUiAction confirm = { PC_UI_ACTION_KEY, PAD_BUTTON_A };
    if (process == &INTRO_PROC_FUNCTIONS) {
        // The introduction's one window: Professor Juniper's words, the questions and the names
        IntroMsgNativeState intro;
        if (max && IntroMsg_GetNativeState(&intro) && intro.font)
            out[count++] = (Speech){ .spec = { .font = intro.font, .style = PC_DIALOGUE_SPEECH, .from = intro.page, .to = intro.cursor,
                                               .open = true,
                                               .waiting = intro.printState == PRINT_STREAM_PAUSED, .busy = intro.busy != 0,
                                               .click = confirm },
                                     .window = intro.window };
        return count;
    }
    if (max && PcSceneSpeech_IsActive()) {
        out[0] = (Speech){ 0 };
        return PcSceneSpeech_Read(&out[0].spec);
    }
    if (process != &FIELDMAP_PROC_FUNCS)
        return 0;
    Field *field = GSYS_GetField(g_GameSystem);
    FieldMsgBG *printer = field ? Field_GetMsgBGSys(field) : NULL;
    // The field's own font is asked for only once something is to be said: between maps there is no field to ask
    Font *font = NULL;
    for (u32 i = 0; i < 32 && count < max; i++) {
        TalkMsgWinNativeState state;
        if (!TalkMsgWin_GetNativeState(i, &state))
            continue;
        // A crowd's calls, in small windows of their own places, are drawn by pc/field_windows.c
        if (i >= ACTOR_MSG_WIN_COUNT && !state.shape)
            continue;
        Speech *say = &out[count++];
        *say = (Speech){ .spec = { .font = font, .style = PC_DIALOGUE_SPEECH, .open = state.opening >= 8, .click = confirm,
                                   .atTop = state.shape == 1, .maxLines = state.bitmap ? (u32)GFL_BitmapGetHeight(state.bitmap) / 16 : 0 },
                         .target = state.hasTarget ? state.target : NULL };
        if (state.stream)
            StreamRange(state.stream, &say->spec);
        say->spec.waiting = printer && MsgBGPrinter_IsNativeTalkWaiting(printer, i);
    }
    MsgWinNativeState windows[4];
    u32 systems = MsgBGPrinter_GetNativeSysWins(windows, 4);
    for (u32 i = 0; i < systems && count < max; i++) {
        Speech *say = &out[count++];
        *say = (Speech){ .spec = { .font = font, .style = PC_DIALOGUE_SYSTEM, .open = true, .click = confirm } };
        WindowRange(&windows[i], say);
    }
    // The framed message windows: what a PC, a bookshelf or a notice says. A person's window without a speaker.
    u32 plain = MsgBGPrinter_GetNativePlainWins(windows, 4);
    for (u32 i = 0; i < plain && count < max; i++) {
        Speech *say = &out[count++];
        *say = (Speech){ .spec = { .font = font, .style = PC_DIALOGUE_SPEECH, .open = true, .click = confirm }, .framed = true };
        WindowRange(&windows[i], say);
    }
    // A sign: two lines of its text a page, printed at once
    SignMsgWinNativeState sign;
    if (count < max && MsgBGPrinter_GetNativeSign(&sign)) {
        Speech say = { .spec = { .font = font, .style = PC_DIALOGUE_SIGN, .open = sign.text != NULL, .waiting = sign.waiting != 0,
                                 .slide = (float)sign.scroll / (float)sign.hiddenScroll, .click = confirm },
                       .window = sign.window };
        const u16 *p = sign.text;
        for (u32 line = 0; p && *p != 0xffff && line < sign.firstLine + 2; p++) {
            if (line == sign.firstLine && !say.spec.from)
                say.spec.from = p;
            if (*p == 0xfffe)
                line++;
            say.spec.to = p + 1;
        }
        if (!say.spec.from)
            say.spec.from = say.spec.to;
        out[count++] = say;
    }
    if (count) {
        font = printer ? MsgBGPrinter_GetFont(printer) : NULL;
        if (!font)
            return 0;
        for (u32 i = 0; i < count; i++)
            out[i].spec.font = font;
    }
    return count;
}
static bool SpeechShown(void) {
    Speech speech[PC_DIALOGUE_WINDOWS];
    return Speeches(speech, PC_DIALOGUE_WINDOWS) != 0;
}

enum { ACTORS = 96 };
static PcSpeakerBox figures[ACTORS];

// A figure whose feet stand at world, as it is on the screen, in the dialogue's group of logical pixels; false when
// nothing of it shows. An actor's picture stands 32 high.
static bool Figure(const float camera[12], const float projection[16], const float world[3], PcSpeakerBox *box) {
    const PcUiSpace *space = PcUiSpace_Get();
    const float head[3] = { world[0], world[1] + 32, world[2] };
    float clip, clipY, headX, headY, x, unused;
    if (!PcSpeakerPoint_Clip(camera, projection, world, &clip, &clipY) || !PcSpeakerPoint_Clip(camera, projection, head, &headX, &headY))
        return false;
    const float footX = PcSpeakerPoint_Pixel(clip, space->scene, PcGx.projection_scale_x);
    const float footY = PcSpeakerPoint_PixelY(clipY, space->scene, PcGx.projection_scale_y);
    const float topY = PcSpeakerPoint_PixelY(headY, space->scene, PcGx.projection_scale_y);
    if (!PcSpeakerPoint_Shows(footX, footY, topY, space->scene))
        return false;
    PcUiSpace_ToLogical(space, PcUiSpace_Current(), footX, footY, &x, &box->bottom);
    PcUiSpace_ToLogical(space, PcUiSpace_Current(), footX, topY, &unused, &box->top);
    const float side = (box->bottom - box->top) / 3;
    box->left = x - side;
    box->right = x + side;
    return true;
}

// The one who speaks, on the screen, for the tail of the balloon the game attached to a point beside them: the actor the
// game names, or the one PcSpeakerPoint_Choose does (held for as long as the game's point stays with them), while any of
// them shows. The others who show go to figures. All go through the field's camera and projection as they are this
// frame, the port's widening of the projection and the scene's rectangle. Nothing here knows a screen size.
static bool SpeakerPoint(const VecFx32 *attached, PcDialogueSpec *spec) {
    static const VecFx32 *heldFor;
    static FieldActor *heldActor;
    static float heldOffset[3];
    Field *field = GSYS_GetField(g_GameSystem);
    FieldCamera *fieldCamera = field ? Field_GetCameraSystem(field) : NULL;
    MMSys *actors = field ? Field_GetActorSystem(field) : NULL;
    if (!fieldCamera || !actors || !attached)
        return false;
    static PcSpeakerCandidate candidates[ACTORS];
    static FieldActor *found[ACTORS];
    int count = 0, held = -1;
    FieldActor *actor = NULL, *player = FindFieldActor(actors, ACTOR_UID_PLAYER);
    u32 index = 0;
    // A held actor is only ever compared with the actors the field lists now: one that has left is not touched
    while (count < ACTORS && NextActor(actors, &actor, &index)) {
        VecFx32 at;
        CopyActorWPos(actor, &at);
        candidates[count] = (PcSpeakerCandidate){ { at.x / 4096.0f, at.y / 4096.0f, at.z / 4096.0f }, actor == player };
        if (attached == heldFor && actor == heldActor)
            held = count;
        found[count++] = actor;
    }
    const float target[3] = { attached->x / 4096.0f, attached->y / 4096.0f, attached->z / 4096.0f };
    // The game says who speaks (the actor its script named for this balloon); only a balloon it has no name for
    // falls back on the nearest actor
    u16 speakerId;
    FieldActor *named = ActorMsgWin_GetNativeSpeaker(attached, &speakerId) ? FindFieldActor(actors, speakerId) : NULL;
    int chosen = -1;
    for (int i = 0; named && i < count; i++)
        if (found[i] == named)
            chosen = i;
    if (chosen < 0)
        chosen = PcSpeakerPoint_Choose(target, candidates, count, held, heldOffset);
    if (chosen >= 0 && chosen != held)
        for (int i = 0; i < 3; i++)
            heldOffset[i] = target[i] - candidates[chosen].position[i];
    heldFor = chosen >= 0 ? attached : NULL;
    heldActor = chosen >= 0 ? found[chosen] : NULL;
    GFL_G3DCameraFlush(FieldCamera_GetG3DCamera(fieldCamera));
    float camera[12], projection[16];
    for (int i = 0; i < 12; i++)
        camera[i] = NNS_G3dGlb.cameraMtx.m[i / 3][i % 3] / 4096.0f;
    for (int i = 0; i < 16; i++)
        projection[i] = NNS_G3dGlb.projMtx.m[i / 4][i % 4] / 4096.0f;
    spec->others = figures;
    spec->otherCount = 0;
    for (int i = 0; i < count; i++)
        if (i != chosen && !IsActorHidden(found[i]) && Figure(camera, projection, candidates[i].position, &figures[spec->otherCount]))
            spec->otherCount++;
    return Figure(camera, projection, chosen >= 0 ? candidates[chosen].position : target, &spec->speaker);
}

// The diagnostic view (POKEBW2_UI_DEBUG_SPEAKER): the speaker's figure and those the tail keeps off, and a mark on its point
static void SpeakerDiagnostic(const PcDialogueSpec *spec, const PcDialogueTail *tail) {
    static float logged = -1e9f;
    for (int i = -1; i < spec->otherCount; i++) {
        const PcSpeakerBox *box = i < 0 ? &spec->speaker : &spec->others[i];
        PcUi_Fill(box->left, box->top, box->right - box->left, box->bottom - box->top, -0.69f, i < 0 ? PC_UI_DEBUG_HIT : PC_UI_DEBUG_FOOTER, 0.4f);
    }
    if (!tail->drawn)
        return;
    PcUi_Fill(tail->tipX - 6, tail->tipY, 12, 1, -0.69f, PC_UI_DEBUG_TEXT, 1);
    PcUi_Fill(tail->tipX - 0.5f, tail->tipY - 6, 1, 12, -0.69f, PC_UI_DEBUG_TEXT, 1);
    const float speakerX = (spec->speaker.left + spec->speaker.right) / 2;
    if (SDL_fabsf(speakerX - logged) > 0.05f) {
        SDL_Log("Speaker check: speaker %.1f, feet %.1f, head %.1f; tail from %.1f to %.1f, %.1f", speakerX, spec->speaker.bottom, spec->speaker.top,
                tail->baseX, tail->tipX, tail->tipY);
        logged = speakerX;
    }
}

// The introduction, a battle and the short scenes fade their whole screen with the console's master brightness, their
// window with it. The port's window is not the console's picture, so the same fade is laid over it: towards white or
// black by sixteenths.
void PcOverlayUi_DrawFade(void) {
    const u32 brightness = PcGxRegisters[0].words[27], mode = brightness >> 14;
    const float amount = SDL_min(brightness & 31u, 16u) / 16.0f;
    if ((mode == 1 || mode == 2) && amount > 0) {
        float scene[4];
        PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, scene);
        PcUi_Fill(scene[0], scene[1], scene[2] - scene[0], scene[3] - scene[1], -0.68f, mode == 1 ? PC_UI_PURE_WHITE : PC_UI_PURE_BLACK, amount);
    }
}

// The game's own picture of a window is kept off its screen: only while the port's stands in for it
static void HideSpeech(const Speech *speech, u32 count) {
    for (u32 i = 0; i < count; i++) {
        const Speech *say = &speech[i];
        if (!say->window)
            continue;
        u8 bg = BmpWin_GetBGIndex(say->window);
        int y = SDL_max(BmpWin_GetPosY(say->window) - 2, 0), rows = SDL_min(BmpWin_GetSizeY(say->window) + 4, 24 - y);
        int x = say->framed ? SDL_max(BmpWin_GetPosX(say->window) - 2, 0) : 0;
        int columns = say->framed ? SDL_min(BmpWin_GetSizeX(say->window) + 4, 32 - x) : 32;
        GFL_BGSysFillScrArea(bg, 0, (u8)x, (u8)y, (u8)columns, (u8)rows, 0);
        GFL_BGSysLoadScr(bg);
    }
}

// The answers the game asks for, for the dialogue's own list; false when none are
static bool Choices(PcDialogueChoices *choices) {
    if (sceneChoice) {
        choiceDrawnTop = 0;
        const bool shown = PcSceneSpeech_Choices(choices);
        if (shown && listWalk.target >= 0)
            choices->cursor = listWalk.target;
        return shown;
    }
    if (!choiceShown)
        return false;
    *choices = (PcDialogueChoices){ .count = SDL_min(choiceCount, PC_DIALOGUE_CHOICES), .cursor = choiceCursor, .dark = speechDark };
    // The game gives the rows from its window's first on; those above are as they were last read
    for (int i = 0; choiceTop + i < SDL_min(choiceTotal, LIST_ROWS); i++) {
        BOOL isLabel = FALSE;
        listWords[choiceTop + i] = BmpMenuList_GetNativeOption(i, &isLabel, &choices->font);
        listLabels[choiceTop + i] = isLabel != 0;
    }
    int top = choiceTop;
    if (listWalk.target >= 0) {
        top = ListTop(choiceTop, choiceTop + choiceCursor, listWalk.target, choiceCount, choiceTotal);
        choices->cursor = listWalk.target - top;
    }
    choiceDrawnTop = top;
    for (int i = 0; i < choices->count && top + i < LIST_ROWS; i++) {
        choices->labels[i] = listWords[top + i];
        choices->isLabel[i] = listLabels[top + i];
    }
    choices->moreAbove = top > 0;
    choices->moreBelow = top + choices->count < choiceTotal;
    return choices->font && choices->count;
}

static void DrawSpeech(void) {
    Speech speech[PC_DIALOGUE_WINDOWS];
    u32 count = Speeches(speech, PC_DIALOGUE_WINDOWS);
    PcDialogue_Begin();
    // The panels that stand at a window's edge, from its right end: the answers at the one that asks, the money under one at
    // the top. The last window of an edge has them, and the tail beside them
    PcDialogueChoices choices;
    float taken[2] = { 0, PcFieldWindows_MoneyWidth() };
    int last[2] = { -1, -1 };
    for (u32 i = 0; i < count; i++)
        last[speech[i].spec.atTop] = (int)i;
    if (Choices(&choices))
        taken[last[0] < 0] = SDL_max(taken[last[0] < 0], PcDialogue_ChoicesWidth(&choices));
    // Where the next window at the bottom and the next at the top go
    float edges[2] = { PcDialogue_Edge(false), PcDialogue_Edge(true) };
    speechTop = PC_UI_HEIGHT;
    speechFoot = PC_DIALOGUE_NO_FOOT;
    speechDark = false;
    for (u32 i = 0; i < count; i++) {
        Speech *say = &speech[i];
        const float beside = taken[say->spec.atTop];
        say->spec.taken = beside ? beside + PC_UI_SPACE_LG : 0;
        say->spec.hasSpeaker = say->target && last[say->spec.atTop] == (int)i && SpeakerPoint(say->target, &say->spec);
        PcDialogueTail tail;
        // While a list asks, a click on the words is no answer
        if (choiceShown)
            say->spec.click = (PcUiAction){ PC_UI_ACTION_NONE, 0 };
        float *edge = &edges[say->spec.atTop];
        // A window comes up when a talk begins, with its words and its tail, and stays through its pages and lines. A
        // sign already slides by the game's own count
        static u8 talk;
        const PcUiMotion motion = PcUi_MotionBegin();
        const float end = PcDialogue_Window(&say->spec, i, *edge, &tail);
        if (say->spec.style != PC_DIALOGUE_SIGN)
            EndFrom(motion, PcUi_Shown(&talk, say->spec.style * 2 + say->spec.atTop, 0, PC_UI_MOTION_PANEL), 0,
                    say->spec.atTop ? -1 : 1);
        if (say->spec.hasSpeaker && SDL_getenv("POKEBW2_UI_DEBUG_SPEAKER"))
            SpeakerDiagnostic(&say->spec, &tail);
        *edge = say->spec.atTop ? end + PC_UI_SPACE_SM : end - PC_UI_SPACE_SM;
        if (say->spec.atTop)
            speechFoot = end;
        else
            speechTop = end;
        speechDark = say->spec.style != PC_DIALOGUE_SPEECH;
    }
    PcDialogue_End();
    if (count && (GCTX_ProcMgrCurrentFunctions() == &INTRO_PROC_FUNCTIONS || PcSceneSpeech_IsActive()))
        PcOverlayUi_DrawFade();
}

static void DrawChoices(void) {
    PcDialogueChoices choices;
    if (!Choices(&choices))
        return;
    PcDialogue_Begin();
    PcDialogue_Choices(&choices, speechTop, speechFoot);
    PcDialogue_End();
}

void PcOverlayUi_Prepare(void) {
    const GameProcFunctions *process = GCTX_ProcMgrCurrentFunctions();
    const bool intro = process == &INTRO_PROC_FUNCTIONS;
    Field *field = process == &FIELDMAP_PROC_FUNCS && g_GameSystem ? GSYS_GetField(g_GameSystem) : NULL;
    // A list the port draws (the field's and the introduction's, the shop's apart) is kept off the game's screen from
    // its first frame, while it is still opening: the game's own box never shows for a frame
    if ((BmpMenuList_IsNativeOpening() || choiceShown) && !shopOpen && (process == &FIELDMAP_PROC_FUNCS || intro))
        BmpMenuList_HideNative();
    const bool show = field && Field_CheckMapLoadFinished(field) && !shopOpen && !FieldMenu_IsOpenNative() && !PcCGear_IsOpen();
    if (show || intro) {
        Speech speech[PC_DIALOGUE_WINDOWS];
        HideSpeech(speech, Speeches(speech, PC_DIALOGUE_WINDOWS));
    }
    PcFieldWindows_Prepare(show);
}

bool PcOverlayUi_Draw(void) {
    PcCGear_Update();
    // Asked once a tick: the list counts the asking down from its last frame of input
    u8 bg;
    int row[4];
    int stride;
    shopOpen = ScrcmdShop_GetNativeState(&shop);
    const bool listUp = BmpMenuList_GetNativeCursor(&bg, row) && bg < 4;
    PcDialogueChoices scene;
    sceneChoice = PcSceneSpeech_Choices(&scene);
    if (sceneChoice) {
        choiceCursor = scene.cursor;
        choiceCount = scene.count;
    }
    choiceShown = sceneChoice || (listUp && BmpMenuList_GetNativeRows(&choiceCursor, &choiceCount, &stride));
    choiceTop = 0;
    choiceTotal = choiceCount;
    if (!sceneChoice)
        BmpMenuList_GetNativeScroll(&choiceTop, &choiceTotal);
    // Another list's rows are not this one's
    if (!choiceShown) {
        SDL_zeroa(listWords);
        SDL_zeroa(listLabels);
    }
    Overlay overlay = Current();
    bool speech = (overlay == LAYER_NONE || overlay == LAYER_BAR || overlay == LAYER_CHOICE) && SpeechShown();
    speechShown = speech;
    const bool windows = PcFieldWindows_Any();
    // A bar the player has put away is still drawn while it leaves; one the game takes away goes at once
    const float leftBar = barHidden && overlay == LAYER_NONE && BarStands() ? PcUi_Ease(barPut, PC_UI_MOTION_MENU_CLOSE) : 1;
    if ((overlay == LAYER_NONE && !speech && !windows && leftBar >= 1) || !PcUi_Begin())
        return false;
    PcGx.battle_ui = true; // drawn over the scene, which stays
    PcUi_BeginControls(&pendingRow, overlay);
    speechTop = PC_UI_HEIGHT;
    speechFoot = PC_DIALOGUE_NO_FOOT;
    speechDark = false;
    if (speech)
        DrawSpeech();
    if (windows) {
        FieldMsgBG *printer = Field_GetMsgBGSys(GSYS_GetField(g_GameSystem));
        speechFoot = PcFieldWindows_Draw(printer ? MsgBGPrinter_GetFont(printer) : NULL, speechFoot);
    }
    if (leftBar < 1)
        DrawBar(1 - leftBar);
    if (overlay == LAYER_NONE)
        return false;
    if (overlay == LAYER_FIELD_MENU)
        DrawFieldMenu();
    else if (overlay == LAYER_STARTER)
        DrawStarter();
    else if (overlay == LAYER_CGEAR)
        PcCGear_Draw();
    else if (overlay == LAYER_SHOP)
        DrawShop();
    else if (overlay == LAYER_BAR) {
        DrawBar(PcUi_Shown(&barHidden, 0, 0, PC_UI_MOTION_PANEL));
        // The bar is only a strip of the field's own frame, which goes on being drawn as it was
        return false;
    } else {
        DrawChoices();
    }
    return true;
}
