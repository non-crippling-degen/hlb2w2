#include "cgear_ui.h"
#include "app/start_menu.h"
#include "boot.h"
#include "boot_internal.h"
#include "constants/text_banks.h"
#include "constants/arc.h"
#include "constants/sound.h"
#include "field/event_cgear_shutdown.h"
#include "field/event_pass_power.h"
#include "field/fest_mission_data.h"
#include "field/festival.h"
#include "field/field.h"
#include "field/field_msgbg.h"
#include "field/field_player.h"
#include "field/fmission_view.h"
#include "field/fmission_view_local.h"
#include "field/subscreen.h"
#include "gfl/bg_sys.h"
#include "gfl/key.h"
#include "gfl/msg.h"
#include "gfl/rtc_cache.h"
#include "gfl/sound.h"
#include "gfl/str.h"
#include "gfl/ui.h"
#include "gx_backend.h"
#include "menu_apps.h"
#include "overlay_ui.h"
#include "save/high_link.h"
#include "system/game_event.h"
#include "system/game_system.h"
#include "system/wipe.h"
#include "text/system/fmission_view_setup.h"
#include "text/system/s019a_cgear_control_warning.h"
#include "text/system/title_4.h"
#include "ui_assets.h"
#include "ui_components.h"
#include "ui_frame.h"
#include "ui_motion.h"

extern GameSystem *g_GameSystem;

// What is said and asked is the game's: the panel touches the console's own buttons on the lower screen (PcBoot_Tap),
// and the game does the rest. Two of the lower screen's events are started from here: the Pass Powers', whose button is on
// a screen of its own (overlay 84) that the port does not have, and the switching off, whose button a C-Gear that is on
// leaves dead until its wireless is up.
enum { PANEL_WIDTH = 440, PANEL_HEIGHT = 450, PANEL_X = PC_UI_WIDTH - 464, PANEL_Y = 40 };
// The mission's page stands under the clock the game keeps at the screen's corner
enum { MISSION_Y = 116, MISSION_HEIGHT = 584 };
enum { BUTTON_TOP = 398, BUTTON_HEIGHT = 38, TEXT_LENGTH = 256, LOG_LINES = 3 };
// The lower screen's buttons, where they are touched
enum {
    TAP_POWER_X = 200, TAP_POWER_Y = 180,
    TAP_ANSWER_X = 200, TAP_ANSWER_Y = 60, TAP_ANSWER_STEP = 24,
    TAP_MISSION_Y = 184, TAP_INFO_X = 28, TAP_PASS_POWER_X = 176, TAP_QUIT_X = 240,
    TAP_QUIT_ANSWER_X = 160, TAP_QUIT_ANSWER_STEP = 64, TAP_QUIT_ANSWER_Y = 180
};
// How long the game may take to answer a touch before it is asked again, and before it is given up, in ticks
enum { ASK_AGAIN = 30, ASK_LIMIT = 180 };
// The answer that is only reading on: a touch anywhere
enum { READ_ON = 2 };
// The layer of the upper screen on which the lower one's question puts its strip (FieldSubscreen_LoadBackdrop)
enum { FIELD_STRIP_BG = 1 };

typedef enum { PAGE_DIAL, PAGE_POWER, PAGE_MISSION, PAGE_QUIT } Page;
enum { DIAL_POWER, DIAL_PASS_POWERS, DIAL_CLOSE, DIAL_BUTTONS };
enum { MISSION_INFO, MISSION_PASS_POWERS, MISSION_QUIT, MISSION_CLOSE, MISSION_BUTTONS };

static struct {
    bool open;
    Page page;
    int cursor;
    // The switch was touched, or its question is up; whether the C-Gear was on then
    bool switching, wasOn;
    // The Pass Powers or the switching off were asked for, and wait for the player to stand still
    bool passPowers, shutdown;
    // The answer given to the question that is up, or -1
    int answer;
    u64 since, touchAt;
    // The touch being given, and for how many ticks more
    unsigned touchX, touchY, touchTicks;
} gear;
static PcUiInput input;
// How often each button has been pressed: what makes it dip
static u8 presses[MISSION_BUTTONS];

static FieldSubscreen *Lower(void) {
    return Field_GetSubscreen(GSYS_GetField(g_GameSystem));
}

static bool QuitAsked(const FMissionView *view) {
    return view && view->menu->type == 1 && view->menu->buttonCount == 2 && view->menu->buttons[0].win;
}

bool PcCGear_IsOpen(void) {
    return gear.open && PcOverlayUi_CGearRunning();
}

// Nintendo DS local-wireless hardware is not exposed by the native backend. Only the C-Gear's switch is told otherwise,
// and the main menu's question whether a C-Gear that was left on is to be on again, which would refuse to turn it on;
// nothing they start reaches a network (GSYS_CanBootGameComm).
BOOL OS_IsAvailableWireless(void) {
    StartMenuNativeState menu;
    return (gear.open && gear.switching) || (StartMenu_GetNativeState(&menu) && menu.notice == START_MENU_NOTICE_CGEAR);
}

void PcCGear_Toggle(void) {
    if (gear.open) {
        // A question is answered, not put away
        if (gear.page != PAGE_POWER && gear.page != PAGE_QUIT && !gear.switching) {
            gear.open = false;
            PcUi_Sound(PC_UI_SOUND_CLOSE);
        }
        return;
    }
    if (!PcOverlayUi_CGearRunning() || GSYS_CheckNowEvent(g_GameSystem) || !FieldSubscreen_IsReady(Lower()))
        return;
    SDL_zero(gear);
    gear.open = true;
    gear.answer = -1;
    input = (PcUiInput){ 0 };
    PcUi_Sound(PC_UI_SOUND_OPEN);
}

void PcCGear_Update(void) {
    // Test aid: POKEBW2_TEST_CGEAR opens the panel once
    static bool aided;
    if (!aided && SDL_getenv("POKEBW2_TEST_CGEAR")) {
        PcCGear_Toggle();
        aided = gear.open;
    }
    if (!gear.open)
        return;
    if (!PcOverlayUi_CGearRunning()) {
        gear.open = false;
        return;
    }
    const u32 screen = FieldSubscreen_GetScreenID(Lower());
    const FMissionView *view = FMissionView_GetNativeWork();
    const Page before = gear.page;
    if (gear.switching && !gear.shutdown && screen != FLD_SUBSCREEN_ID_CGEAR_POWEROFF &&
        (before == PAGE_POWER || PcBoot_Ticks() - gear.since > ASK_LIMIT))
        gear.switching = false;
    // Something else has begun
    if (GSYS_CheckNowEvent(g_GameSystem) && !gear.switching && screen != FLD_SUBSCREEN_ID_CGEAR_POWEROFF && before != PAGE_POWER) {
        gear.open = false;
        return;
    }
    gear.page = screen == FLD_SUBSCREEN_ID_CGEAR_POWEROFF        ? PAGE_POWER
                : screen != FLD_SUBSCREEN_ID_FUNFEST || !view ? PAGE_DIAL
                : QuitAsked(view)                                ? PAGE_QUIT
                                                                 : PAGE_MISSION;
    if (gear.page != before) {
        gear.answer = -1;
        // The question's cursor starts on its Yes, as the game's does; back from it, on what had asked it
        gear.cursor = before == PAGE_QUIT ? MISSION_QUIT : 0;
    }
}

// The field looks at its lower screen every other tick, so a touch is held for two and seen once
static void Touch(unsigned x, unsigned y) {
    gear.touchX = x;
    gear.touchY = y;
    gear.touchTicks = 2;
}

static bool TurnedOn(void) {
    return gear.page == PAGE_POWER && !gear.wasOn && GSYS_IsCGearOn(g_GameSystem);
}

static int Buttons(void) {
    return gear.page == PAGE_DIAL ? DIAL_BUTTONS : gear.page == PAGE_MISSION ? MISSION_BUTTONS : TurnedOn() ? 1 : 2;
}

static bool Enabled(int button) {
    if (gear.page == PAGE_DIAL)
        return button != DIAL_PASS_POWERS || GSYS_IsCGearOn(g_GameSystem);
    if (gear.page == PAGE_MISSION && button == MISSION_PASS_POWERS)
        return FMissionView_GetNativeWork()->passPower != PASS_POWER_NONE;
    return true;
}

static void Pick(int button) {
    if (gear.switching && gear.page == PAGE_DIAL)
        return;
    if (!Enabled(button)) {
        GFL_SndSEPlay(SEQ_SE_BEEP);
        return;
    }
    presses[button]++;
    // What is only touched on the lower screen is heard from the game; the rest is the port's to sound
    switch (gear.page) {
    case PAGE_DIAL:
        if (button == DIAL_CLOSE) {
            gear.open = false;
            PcUi_Sound(PC_UI_SOUND_CLOSE);
        } else if (button == DIAL_PASS_POWERS) {
            gear.passPowers = true;
            PcUi_Sound(PC_UI_SOUND_CHOOSE);
        } else {
            gear.switching = true;
            gear.wasOn = GSYS_IsCGearOn(g_GameSystem);
            if (gear.wasOn) {
                gear.shutdown = true;
                PcUi_Sound(PC_UI_SOUND_CHOOSE);
            } else
                Touch(TAP_POWER_X, TAP_POWER_Y);
        }
        break;
    case PAGE_MISSION:
        if (button == MISSION_CLOSE) {
            gear.open = false;
            PcUi_Sound(PC_UI_SOUND_CLOSE);
        } else
            Touch(button == MISSION_INFO ? TAP_INFO_X : button == MISSION_QUIT ? TAP_QUIT_X : TAP_PASS_POWER_X, TAP_MISSION_Y);
        break;
    default:
        gear.answer = TurnedOn() ? READ_ON : button;
        break;
    }
    gear.since = PcBoot_Ticks();
    gear.touchAt = 0;
}

// The question's answer, touched again until the game has taken it
static void Answer(void) {
    if (PcBoot_Ticks() < gear.touchAt || !FieldSubscreen_IsReady(Lower()))
        return;
    gear.touchAt = PcBoot_Ticks() + ASK_AGAIN;
    if (gear.page == PAGE_QUIT)
        Touch(TAP_QUIT_ANSWER_X + TAP_QUIT_ANSWER_STEP * gear.answer, TAP_QUIT_ANSWER_Y);
    else if (gear.page == PAGE_POWER)
        Touch(TAP_ANSWER_X, TAP_ANSWER_Y + TAP_ANSWER_STEP * gear.answer);
}

static GameEvent *CreateShutdown(GameSystem *gsys, void *unused) {
    (void)unused;
    return EventCGearShutdown_Create(gsys);
}

// The event that was asked for, once the field would take one of the lower screen's: the player stands still
static void StartEvent(void) {
    static const u32 withEntralink = 0;
    Field *field = GSYS_GetField(g_GameSystem);
    const u32 status = FieldPlayer_GetMoveObserveStatus(Field_GetPlayer(field));
    if ((status != PLAYER_OBSERVE_NONE && status != PLAYER_OBSERVE_END) || !GFL_WipeIsFinished() ||
        GSYS_CheckNowEvent(g_GameSystem) || !FieldSubscreen_IsReady(Lower()))
        return;
    if (gear.shutdown) {
        GSYS_SetNowEvent(g_GameSystem, GameEvent_CreateOverlayDelegate(g_GameSystem, OVERLAY_ID(33),
                                                                       (GameEventProvider)CreateShutdown, NULL));
        gear.shutdown = false;
        gear.since = PcBoot_Ticks();
        return;
    }
    // The touches given to the lower screen are not the player's: the cursor shows from the start
    GCTX_HIDSetUsingTouch(FALSE);
    GSYS_SetNowEvent(g_GameSystem, GameEvent_CreateOverlayDelegate(g_GameSystem, OVERLAY_ID(14),
                                                                   (GameEventProvider)EventPassPower_Create, (void *)&withEntralink));
    gear.open = false;
}

bool PcCGear_HandleEvent(PcVideo *video, const SDL_Event *event) {
    PcUiInput_Sync(&input, &gear, gear.page);
    return PcUiInput_Event(&input, video, event);
}

Uint16 PcCGear_FilterKeys(Uint16 keys) {
    static Uint16 previous;
    static PcUiRepeat repeat;
    const Uint16 fresh = keys & ~previous;
    previous = keys;
    if (!PcCGear_IsOpen()) {
        if (fresh & PAD_BUTTON_SELECT)
            PcCGear_Toggle();
        return gear.open ? 0 : keys;
    }
    if (gear.touchTicks) {
        gear.touchTicks--;
        PcBoot_Tap(gear.touchX, gear.touchY);
    }
    PcUiInput_Sync(&input, &gear, gear.page);
    Uint16 pressed;
    PcUiAction action;
    const Uint16 moves = PcUiRepeat_Read(&repeat, PcUiInput_Read(&input, keys, &pressed, &action));
    if (gear.answer >= 0) {
        // The answer to the switch's question is followed by a message to read, which starts afresh
        if (TurnedOn() && gear.answer != READ_ON) {
            gear.answer = -1;
            gear.cursor = 0;
        }
        Answer();
        return 0;
    }
    if (gear.passPowers || gear.shutdown) {
        StartEvent();
        return 0;
    }
    const int count = Buttons();
    // The cursor is not left on a button that has gone dead under it
    if (!Enabled(gear.cursor))
        gear.cursor = 0;
    // The mission's page has two rows of two, the others one row. A button that cannot be used is passed over.
    const int columns = gear.page == PAGE_MISSION ? 2 : count;
    int to = gear.cursor;
    do
        to = PcUi_GridMove(to, count, columns, moves);
    while (to != gear.cursor && !Enabled(to));
    if (to != gear.cursor) {
        gear.cursor = to;
        GFL_SndSEPlay(SEQ_SE_SELECT1);
    }
    if (action.kind == PC_UI_ACTION_CUSTOM) {
        gear.cursor = action.value;
        Pick(action.value);
    } else if (pressed & PAD_BUTTON_A) {
        Pick(gear.cursor);
    } else if (pressed & PAD_BUTTON_B) {
        Pick(count - 1);
    } else if (pressed & PAD_BUTTON_SELECT) {
        PcCGear_Toggle();
    }
    return 0;
}

static void Button(Font *font, const char *label, PcUiRect rect, int button) {
    const bool taking = gear.answer < 0 && !gear.switching;
    const float down = PcUi_Changed(&presses[button], 0, presses[button], 2 * PC_UI_MOTION_PRESS);
    const PcUiMotion motion = PcUi_MotionBegin();
    PcUi_CenteredButtonLabel(font, label, rect, gear.cursor == button, Enabled(button),
                             (PcUiAction){ taking || gear.page == PAGE_POWER ? PC_UI_ACTION_CUSTOM : PC_UI_ACTION_NONE, button });
    PcUi_MotionEnd(motion, 0, 2 * down, 1);
}

static void DrawHeader(Font *font, const char *title, float x, float y) {
    RTCDate date;
    RTCTime time;
    char clock[16];
    RTC_GetCachedDateTime(&date, &time);
    SDL_snprintf(clock, sizeof(clock), "%02u:%02u", time.hour, time.minute);
    PcUi_RoleLabel(font, title, x + 76, y + 16, x + 191, y + 56, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
    PcUi_RoleCenteredLabel(font, clock, x + 241, y + 16, x + 425, y + 54, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
}

// power is how far the switch's word has gone from OFF to ON
static void DrawDial(Font *font, float power) {
    const int x = PANEL_X, y = PANEL_Y;
    const bool on = GSYS_IsCGearOn(g_GameSystem);
    PcUi_RoleCenteredLabel(font, "POWER", x + 170, y + 197, x + 270, y + 225, PC_UI_MUTED, PC_UI_TEXT_LABEL);
    // The old word goes out upwards or downwards and the new one comes in after it
    const bool says = power >= 0.5f;
    const PcUiMotion word = PcUi_MotionBegin();
    PcUi_RoleCenteredLabel(font, says ? "ON" : "OFF", x + 170, y + 233, x + 270, y + 268,
                           PcUi_Mix(PC_UI_MUTED, PC_UI_CYAN, power), PC_UI_TEXT_VALUE);
    PcUi_MotionEnd(word, 0, (says - power) * PC_UI_MOTION_TRAVEL, SDL_fabsf(2 * power - 1));
    // Communication services are unavailable on this host
    static const char *const labels[] = { "IR", "WIRELESS", "RADAR", "ONLINE" };
    for (unsigned i = 0; i < SDL_arraysize(labels); i++) {
        int cx = x + (i % 2 ? 346 : 94);
        int top = y + (i < 2 ? 154 : 306);
        PcUi_RoleCenteredLabel(font, labels[i], cx - 34, top, cx + 34, top + 28, PC_UI_MUTED, PC_UI_TEXT_LABEL);
    }
    const PcUiRect note = { x + 110, y + 350, 220, 30 };
    PcUi_CutPanel(note.x, note.y, note.width, note.height, 6, PC_UI_PANEL, 1, PC_UI_PANEL_LINE, 1, -0.40f);
    PcUi_BoxLabel(font, "Wireless unavailable", note, 8, PC_UI_MUTED, PC_UI_TEXT_LABEL);
    static const PcUiRect first = { PANEL_X + 20, PANEL_Y + BUTTON_TOP, 126, BUTTON_HEIGHT };
    const char *const names[] = { on ? "Turn off" : "Turn on", "Pass Powers", "Close" };
    for (int i = 0; i < DIAL_BUTTONS; i++)
        Button(font, names[i], PcUi_GridRect(first, 11, (unsigned)i, 0), i);
}

// The dial's own picture is covered from under the header down to the buttons
static void CoverDial(void) {
    PcUi_Fill(PANEL_X + 8, PANEL_Y + 62, PANEL_WIDTH - 16, 326, -0.38f, PC_UI_PANEL, 1);
}

static void DrawPower(Font *font) {
    // The console's strip on the upper screen that points to the lower one
    GFL_BGSysFillScrArea(FIELD_STRIP_BG, 0, 0, 0, 32, 32, 0);
    GFL_BGSysLoadScr(FIELD_STRIP_BG);
    MsgData *messages = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_S019A_CGEAR_CONTROL_WARNING, HEAPID_USER);
    const float x = PANEL_X + PC_UI_SPACE_XL, right = PANEL_X + PANEL_WIDTH - PC_UI_SPACE_XL, y = PANEL_Y;
    const bool turnedOn = TurnedOn();
    u16 text[TEXT_LENGTH];
    CoverDial();
    GFL_MsgDataLoadRawStr(messages,
                          turnedOn     ? S019aCgearControlWarning_Text_WhenCommunicationsClosingSystem
                          : gear.wasOn ? S019aCgearControlWarning_Text_WillTurnCGear
                                       : S019aCgearControlWarning_Text_TurnCGearEstablish,
                          text, SDL_arraysize(text));
    PcUi_RoleParagraph(font, text, x, y + 84, right, y + (turnedOn ? 240 : 164), PC_UI_WHITE, PC_UI_TEXT_VALUE);
    if (!turnedOn) {
        const PcUiRect warning = { x - 4, y + 176, right - x + 8, 196 };
        PcUi_CutPanel(warning.x, warning.y, warning.width, warning.height, 8, PC_UI_PANEL_RAISED, 1, PC_UI_WARNING, 1, -0.40f);
        PcMenu_Paragraph(font, messages, S019aCgearControlWarning_Text_WarningPleaseTurnC, x + 12, warning.y + 14, right - 12,
                         warning.y + warning.height - 10, PC_UI_SECONDARY, PC_UI_TEXT_BODY);
    }
    static const PcUiRect half = { PANEL_X + 20, PANEL_Y + BUTTON_TOP, 194, BUTTON_HEIGHT };
    if (turnedOn) {
        Button(font, "Continue", (PcUiRect){ half.x, half.y, 2 * half.width + 12, half.height }, 0);
    } else {
        Button(font, "Yes", half, 0);
        Button(font, "No", PcUi_GridRect(half, 12, 1, 0), 1);
    }
    GFL_MsgDataFree(messages);
}

static void Stat(Font *font, MsgData *names, u32 label, const char *value, PcUiRect rect, u32 color) {
    PcUiFrame_SubPanel(rect);
    PcMenu_Name(font, names, label, rect.x + PC_UI_SPACE_MD, rect.y + 8, rect.x + rect.width - PC_UI_SPACE_MD, PC_UI_SECONDARY,
                PC_UI_TEXT_LABEL);
    PcUi_BoxLabel(font, value, (PcUiRect){ rect.x, rect.y + 32, rect.width, rect.height - 38 }, PC_UI_SPACE_MD, color,
                  PC_UI_TEXT_HERO_VALUE);
}

// The light on what is new, between a panel and its words
static void Flash(PcUiRect rect, float light) {
    if (light > 0)
        PcUi_Fill(rect.x, rect.y, rect.width, rect.height, -0.375f, PC_UI_PURE_WHITE, 0.18f * light);
}

static void DrawMission(Font *font, float turned) {
    const FMissionView *view = FMissionView_GetNativeWork();
    const PcUiRect panel = { PANEL_X, MISSION_Y, PANEL_WIDTH, MISSION_HEIGHT };
    const float x = panel.x + 20, width = panel.width - 40, y = panel.y;
    LinkFestivalRanking ranking;
    char text[24];
    u16 words[TEXT_LENGTH];
    PcUi_CutPanel(panel.x, panel.y, panel.width, panel.height, PC_UI_CUT, PC_UI_PANEL, 1, PcUi_Category()->accent, 2, -0.30f);

    // What the mission is
    StrBuf *string = GFL_StrBufCreate(TEXT_LENGTH, HEAPID_USER);
    FestMission_GetMessage(view->festText, string, view->config, HEAPID_USER);
    GFL_StrBufStoreString(string, words, SDL_arraysize(words));
    PcUi_LineText(font, words, x, y + 14, x + width, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
    PcUi_Fill(x, y + 54, width, 2, -0.38f, PcUi_Category()->accent, 1);
    FestMission_GetResultMessage(view->festText, string, view->config, HEAPID_USER);
    GFL_StrBufStoreString(string, words, SDL_arraysize(words));
    GFL_StrBufFree(string);
    PcUi_RoleParagraph(font, words, x, y + 66, x + width, y + 150, PC_UI_SECONDARY, PC_UI_TEXT_BODY);

    // How it stands
    MsgData *names = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_TITLE_4, HEAPID_USER);
    const PcUiRect first = { x, y + 158, (width - PC_UI_SPACE_MD) / 2, 88 };
    const u32 seconds = LinkFestival_GetSecondsLeft(view->festival);
    LinkFestival_GetRanking(view->festival, &ranking);
    SDL_snprintf(text, sizeof(text), "%u:%02u", seconds / 60, seconds % 60);
    Stat(font, names, Title4_Text_TimeLeft, text, first, seconds < 30 ? PC_UI_WARNING : PC_UI_WHITE);
    // The score counts up to what it has come to and is lit as it does
    const unsigned score = (unsigned)(PcUi_Glide(view, 0, ranking.total, PC_UI_MOTION_VALUE) + 0.5f);
    SDL_snprintf(text, sizeof(text), "%u / %u", score, view->config->info.count);
    const PcUiRect total = PcUi_GridRect(first, PC_UI_SPACE_MD, 1, 0);
    Stat(font, names, Title4_Text_TotalScore, text, total,
         ranking.total >= view->config->info.count ? PC_UI_SUCCESS : PC_UI_WHITE);
    Flash(total, PcUi_Changed(view, 1, ranking.total, PC_UI_MOTION_FLASH));
    GFL_MsgDataFree(names);

    // Who has done what, the newest first: the lines of the lower screen's list
    const PcUiRect log = { x, y + 258, width, 216 };
    PcUiFrame_SubPanel(log);
    for (u32 i = 0; i < FMISSION_VIEW_PANEL_COUNT; i++) {
        const FMissionViewPanel *line = &view->panels[i];
        if (line->logIndex == FMISSION_VIEW_PANEL_NONE || line->slot >= LOG_LINES)
            continue;
        const float top = log.y + 6 + 68.0f * line->slot, left = log.x + PC_UI_SPACE_MD, edge = log.x + log.width - PC_UI_SPACE_MD;
        if (line->slot)
            PcUi_Fill(left, top - 1, edge - left, 1, -0.38f, PC_UI_DIVIDER, 1);
        else
            Flash((PcUiRect){ log.x + 2, top, log.width - 4, 64 }, PcUi_Changed(view, 2, line->logIndex, PC_UI_MOTION_FLASH));
        static const u32 colors[] = { PC_UI_WHITE, PC_UI_SECONDARY, PC_UI_MUTED };
        const PcUiRect at[] = { { left, top + 6, 220, 0 }, { left, top + 34, edge - left, 0 }, { left + 230, top + 6, edge - left - 230, 0 } };
        for (u32 s = 0; s < FMISSION_VIEW_PANEL_LINE_COUNT; s++) {
            if (!line->strs[s])
                continue;
            GFL_StrBufStoreString(line->strs[s], words, SDL_arraysize(words));
            PcUi_LineText(font, words, at[s].x, at[s].y, at[s].x + at[s].width, colors[s], s ? PC_UI_TEXT_BODY : PC_UI_TEXT_VALUE);
        }
    }

    const PcUiRect button = { x, y + 486, (width - PC_UI_SPACE_MD) / 2, 36 };
    const PcUiMotion foot = PcUi_MotionBegin();
    if (gear.page == PAGE_QUIT) {
        GFL_MsgDataLoadRawStr(view->msgData, FmissionViewSetup_Text_QuitFunfestMission, words, SDL_arraysize(words));
        PcUi_BoxText(font, words, (PcUiRect){ x, button.y, width, button.height }, 0, PC_UI_WARNING, PC_UI_TEXT_VALUE);
        Button(font, "Yes", PcUi_GridRect(button, PC_UI_SPACE_MD, 0, 1), 0);
        Button(font, "No", PcUi_GridRect(button, PC_UI_SPACE_MD, 1, 1), 1);
    } else {
        static const char *const labels[] = { "Mission info", "Pass Powers", "Quit mission", "Close" };
        for (int i = 0; i < MISSION_BUTTONS; i++)
            Button(font, labels[i], PcUi_GridRect(button, PC_UI_SPACE_MD, (unsigned)i % 2, (unsigned)i / 2), i);
    }
    PcUi_MotionEnd(foot, 0, 0, turned);
}

void PcCGear_Draw(void) {
    FieldMsgBG *printer = Field_GetMsgBGSys(GSYS_GetField(g_GameSystem));
    Font *font = printer ? MsgBGPrinter_GetFont(printer) : NULL;
    if (!font)
        return;
    PcUiInput_Sync(&input, &gear, gear.page);
    PcUi_BeginControls(input.owner, input.phase);
    // The panel comes up from its side of the screen; what it then shows in place of what it showed fades in
    const bool mission = gear.page == PAGE_MISSION || gear.page == PAGE_QUIT;
    const float shown = PcUi_Shown(&gear, mission, 0, PC_UI_MOTION_PANEL);
    const float turned = 1 - PcUi_Changed(&gear.page, mission, gear.page | (u32)TurnedOn() << 8, PC_UI_MOTION_SCREEN);
    const PcUiMotion panel = PcUi_MotionBegin();
    if (mission) {
        DrawMission(font, turned);
    } else {
        // The switch's word goes over when the dial is up again; while its question is up, it keeps what it said
        const float power = PcUi_Glide(&gear.switching, 0, gear.page == PAGE_POWER ? gear.wasOn : GSYS_IsCGearOn(g_GameSystem),
                                       PC_UI_MOTION_VALUE);
        PcMenuSkin_Add(PC_MENU_CGEAR, PANEL_X, PANEL_Y, PANEL_WIDTH, PANEL_HEIGHT, 0);
        DrawHeader(font, "C-GEAR", PANEL_X, PANEL_Y);
        const PcUiMotion page = PcUi_MotionBegin();
        if (gear.page == PAGE_POWER)
            DrawPower(font);
        else
            DrawDial(font, power);
        PcUi_MotionEnd(page, 0, 0, turned);
    }
    PcUi_MotionEnd(panel, (1 - shown) * PC_UI_MOTION_TRAVEL, 0, shown);
    const PcUiAnchor before = PcUiSpace_Anchor(PC_UI_ANCHOR_BOTTOM_LEFT);
    float hints = PcUiFrame_DirectionHintAt(font, "Choose", PcUiFrame_FooterLeft(), PcUiFrame_FooterCenter()) + PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_A, "Select", hints, PcUiFrame_FooterCenter()) + PC_UI_KEY_GROUP_GAP;
    PcUiFrame_ButtonHintAt(font, PAD_BUTTON_B, Buttons() > 2 ? "Close" : "Back", hints, PcUiFrame_FooterCenter());
    PcUiSpace_Anchor(before);
}
