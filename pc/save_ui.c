#include "settings.h"
#include "save_ui.h"
#include "constants/arc.h"
#include "constants/pokemon.h"
#include "constants/sound.h"
#include "constants/text_banks.h"
#include "field/event_save.h"
#include "field/player_state.h"
#include "field/report.h"
#include "field/zone.h"
#include "gfl/heap.h"
#include "gfl/key.h"
#include "gfl/rtc_cache.h"
#include "gfl/sound.h"
#include "gfl/str.h"
#include "gfl/ui.h"
#include "gx_backend.h"
#include "pml/poke_party.h"
#include "save/event_work.h"
#include "save/join_avenue.h"
#include "save/player_info.h"
#include "save/playtime.h"
#include "save/pokedex_savedata.h"
#include "save/save_control.h"
#include "system/app_taskmenu.h"
#include "system/game_data.h"
#include "system/game_system.h"
#include "ui_assets.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_widgets.h"
#include <math.h>

// The script variable that says the player has the Pokédex
enum { FLAG_HAS_POKEDEX = 0x962 };

// What is read once as the screen comes up: saving changes the game's own copy of some of it
static struct {
    GameSystem *owner;
    u16 location[128];
    PlayTime lastSaved;
    bool hasLastSave, hasDex;
    u32 seenCount;
} details;
static Font *font;

// What has been asked for and is still to be given to the game
static struct {
    Uint16 keys;
    s32 choice;
    bool resume;
    PcUiRepeat repeat;
} asked = { .choice = -1, .repeat = { .previous = PC_UI_KEYS_CARRIED } };

bool PcSaveUi_IsActive(void) {
    return Report_IsNativeActive();
}

// Join Avenue goes by the name the player gave it, everywhere else by the game's name for the place
static void LoadLocation(SaveControl *save, u16 zone) {
    if (!IsZoneJoinAvenue(zone) && !IsZoneJoinAvenueSubZone(zone)) {
        MsgData *names = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_PLACE_NAMES, HEAPID_USER);
        GFL_MsgDataLoadRawStr(names, ZoneData_GetPlaceNameID(zone), details.location, SDL_arraysize(details.location));
        GFL_MsgDataFree(names);
        return;
    }
    JoinAvenueInfo *avenue = JoinAvenue_GetInfo(SaveControl_GetJoinAvenue(save));
    const u16 *name = (const u16 *)JoinAvenue_GetParam(avenue, JOIN_AVE_INFO_NAME, 0);
    u16 *to = details.location, *const last = to + SDL_arraysize(details.location) - 1;
    while (to < last && *name != 0xffff)
        *to++ = *name++;
    *to = 0xffff;
}

static void LoadDetails(GameSystem *system) {
    GameData *game = GSYS_GetGameData(system);
    SaveControl *save = GameData_GetSaveControl(game);
    LoadLocation(save, PlayerState_GetZoneID(GSYS_GetPlayerState(system)));
    details.hasLastSave = !SaveControl_IsNewGameOverSave(save) && SaveControl_IsDataAlreadyPresent(save);
    details.lastSaved = *SaveControl_GetPlayTime(save);
    details.hasDex = EventWork_FlagGet(GameData_GetEventWork(game), FLAG_HAS_POKEDEX);
    details.seenCount = details.hasDex ? countSeenDexPokes(GameData_GetPokedex(game), HEAPID_USER) : 0;
}

static void PartyCell(PokeParty *party, int slot, PcUiRect cell) {
    const bool filled = slot < PokeParty_GetPkmCount(party);
    PcUi_CutPanel(cell.x, cell.y, cell.width, cell.height, 6, PC_UI_PANEL, 1,
                  filled ? PC_UI_PANEL_LINE : PC_UI_DIVIDER, 1, -0.37f);
    if (!filled) {
        PcUi_BoxLabel(font, "—", cell, 0, PC_UI_DISABLED, PC_UI_TEXT_STAT_VALUE);
        return;
    }
    PartyPkm *pkm = PokeParty_GetPkm(party, slot);
    PcUi_PokemonIcon(pkm, slot, cell.x + (cell.width - 64) / 2, cell.y + 10, 64);
    char level[64] = "Egg";
    if (!PokeParty_GetParam(pkm, PKM_PARAM_IS_EGG, NULL))
        SDL_snprintf(level, sizeof(level), "Lv. %u", PokeParty_GetParam(pkm, PKM_PARAM_LEVEL, NULL));
    PcUi_BoxLabel(font, level, (PcUiRect){ cell.x, cell.y + 82, cell.width, 28 }, 4, PC_UI_WHITE, PC_UI_TEXT_CAPTION);
}

// The right column: whose adventure it is, when, where, and the party
static void Sidebar(GameData *game, PcUiRect r) {
    char now[64];
    RTCDate date;
    RTCTime time;
    RTC_GetCachedDateTime(&date, &time);
    const float left = r.x + PC_UI_SPACE_LG, right = r.x + r.width - PC_UI_SPACE_LG;
    PcUiFrame_SubPanel(r);
    PcUi_BoxText(font, GetPlayerName(GetGameDataPlayerInfo(game)), (PcUiRect){ r.x, r.y + 14, r.width, 46 },
                 PC_UI_SPACE_LG, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_HERO_VALUE);
    PcUi_LineCenteredLabel(font, "YOUR ADVENTURE", left, r.y + 64, right, PC_UI_MUTED, PC_UI_TEXT_STAT_VALUE);
    SDL_snprintf(now, sizeof(now), "%04u-%02u-%02u  %02u:%02u", date.year + 2000, date.month, date.day, time.hour,
                 time.minute);
    PcUi_LineCenteredLabel(font, now, left, r.y + 96, right, PC_UI_WHITE, PC_UI_TEXT_STAT_LABEL);
    PcUi_Fill(left, r.y + 130, right - left, 2, -0.38f, PC_UI_DIVIDER, 1);
    PcUi_LineLabel(font, "CURRENT LOCATION", left, r.y + 142, right, PcUi_Category()->accent, PC_UI_TEXT_STAT_LABEL);
    PcUi_RoleParagraph(font, details.location, left, r.y + 170, right, r.y + 226, PC_UI_DEFAULT_COLOR,
                       PC_UI_TEXT_BODY);
    PcUi_LineLabel(font, "POKÉMON PARTY", left, r.y + 236, right, PcUi_Category()->accent, PC_UI_TEXT_STAT_LABEL);
    // Six equal places, three to a row, with gutters of 8
    PokeParty *party = GameData_GetParty(game);
    const float cellWidth = floorf((right - left - 2 * PC_UI_SPACE_SM) / 3), cellHeight = 120;
    for (int i = 0; i < PARTY_SIZE; i++)
        PartyCell(party, i,
                  (PcUiRect){ left + (i % 3) * (cellWidth + PC_UI_SPACE_SM),
                              r.y + 266 + (i / 3) * (cellHeight + PC_UI_SPACE_SM), cellWidth, cellHeight });
}

// When the adventure was last saved: now, once this save has gone through
static void LastSaved(GameData *game, bool saved, float x, float y, float right) {
    PcUi_LineLabel(font, "LAST SAVED", x, y, right, PC_UI_INK_MUTED, PC_UI_TEXT_LABEL);
    if (!details.hasLastSave && !saved) {
        PcUi_LineLabel(font, "Not saved yet", x, y + 30, right, PC_UI_INK, PC_UI_TEXT_BODY);
        return;
    }
    PlayTime *stamp = saved ? SaveControl_GetPlayTime(GameData_GetSaveControl(game)) : &details.lastSaved;
    char text[64];
    SDL_snprintf(text, sizeof(text), "%04u-%02u-%02u", PlayTime_GetLastSavedYear(stamp) + 2000,
                 PlayTime_GetLastSavedMonth(stamp), PlayTime_GetLastSavedDay(stamp));
    PcUi_LineLabel(font, text, x, y + 26, right, PC_UI_INK, PC_UI_TEXT_VALUE);
    SDL_snprintf(text, sizeof(text), "%02u:%02u", PlayTime_GetLastSavedHour(stamp),
                 PlayTime_GetLastSavedMinute(stamp));
    PcUi_LineLabel(font, text, x, y + 58, right, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_STAT_LABEL);
}

// The left column's upper panel: how far the adventure has come
static void Summary(GameData *game, bool saved, PcUiRect r) {
    const float left = r.x + PC_UI_SPACE_LG, half = floorf((r.width - 2 * PC_UI_SPACE_LG - PC_UI_SPACE_LG) / 2);
    const float second = left + half + PC_UI_SPACE_LG, right = r.x + r.width - PC_UI_SPACE_LG;
    PcUiFrame_SubPanel(r);
    PcUi_LineLabel(font, "PROGRESS SUMMARY", left, r.y + 14, right, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_SECTION);
    PlayTime *time = GameData_GetPlayTime(game);
    char text[64];
    SDL_snprintf(text, sizeof(text), "%u:%02u", PlayTime_GetHours(time), PlayTime_GetMinutes(time));
    PcUi_StatCard(font, "PLAY TIME", text, (PcUiRect){ left, r.y + 62, half, 68 });
    SDL_snprintf(text, sizeof(text), "%u / 8", getBadgeCount(getTrainerCardDataBlkAddress(game)));
    PcUi_StatCard(font, "GYM BADGES", text, (PcUiRect){ second, r.y + 62, half, 68 });
    SDL_strlcpy(text, "—", sizeof(text));
    if (details.hasDex)
        SDL_snprintf(text, sizeof(text), "%u", details.seenCount);
    PcUi_StatCard(font, "POKÉDEX SEEN", text, (PcUiRect){ left, r.y + 150, half, 68 });
    LastSaved(game, saved, second, r.y + 150, right);
}

// Where the lower panel's lines and buttons stand
typedef struct {
    float left, right, text, buttonTop, buttonWidth;
} ActionPanel;

static void Line(const char *text, const ActionPanel *panel, float below) {
    PcUi_LineLabel(font, text, panel->left, panel->text + below, panel->right, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
}

// The button at the right: CANCEL's place, or CONTINUE's
static PcUiRect Button(const ActionPanel *panel, bool right) {
    const float x = right ? panel->left + panel->buttonWidth + PC_UI_SPACE_SM : panel->left;
    return (PcUiRect){ x, panel->buttonTop, panel->buttonWidth, 36 };
}

static void Message(const ReportNativeState *state, const ActionPanel *panel) {
    PcUi_RoleParagraph(font, state->message, panel->left, panel->text, panel->right, panel->buttonTop - PC_UI_SPACE_MD,
                       PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
}

static void Continue(const ActionPanel *panel) {
    PcUi_CenteredButtonLabel(font, "CONTINUE", Button(panel, true), true, true,
                             (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
}

static void DrawOpening(const ReportNativeState *state, const ActionPanel *panel) {
    Message(state, panel);
}

static void DrawConfirm(const ReportNativeState *state, const ActionPanel *panel) {
    Message(state, panel);
    AppTaskMenuNativeState menu;
    const bool available = AppTaskMenu_GetNativeState(state->menu, &menu);
    static const char *const answers[] = { "SAVE GAME", "CANCEL" };
    for (u32 i = 0; i < SDL_arraysize(answers); i++)
        PcUi_CenteredButtonLabel(font, answers[i], Button(panel, i != 0), available && menu.cursor == i,
                                 available && menu.ready, (PcUiAction){ PC_UI_ACTION_MENU, (int)i });
}

static void DrawWriting(const ReportNativeState *state, const ActionPanel *panel) {
    (void)state;
    Line("Please wait until saving is complete.", panel, 0);
    // Ten marks of the writing's progress, the same size and gap, lit as it goes
    const float progress = PcUi_Glide(&details.lastSaved, 0, (float)Report_GetNativeProgress(), PC_UI_MOTION_VALUE);
    const float markWidth = floorf((panel->right - panel->left - 9 * PC_UI_SPACE_SM) / 10);
    for (u32 i = 0; i < 10; i++) {
        const float done = SDL_clamp(progress - i, 0.0f, 1.0f);
        PcUi_CutPanel(panel->left + i * (markWidth + PC_UI_SPACE_SM), panel->buttonTop + 10, markWidth, 16, 4,
                      PcUi_Mix(PC_UI_PANEL, PcUi_Category()->accent, done), 1,
                      PcUi_Mix(PC_UI_DIVIDER, PcUi_Category()->pale, done), 1, -0.40f);
    }
}

static void DrawFinished(const ReportNativeState *state, const ActionPanel *panel) {
    Message(state, panel);
    Continue(panel);
}

static void DrawBlocked(const ReportNativeState *state, const ActionPanel *panel) {
    (void)state;
    Line("A saved adventure already exists.", panel, 0);
    Line("This new game cannot overwrite it.", panel, 32);
    Continue(panel);
}

static const struct {
    const char *heading;
    bool failed;
    void (*draw)(const ReportNativeState *state, const ActionPanel *panel);
} phases[] = { [REPORT_NATIVE_OPENING] = { "GETTING READY", false, DrawOpening },
               [REPORT_NATIVE_CONFIRM] = { "READY TO SAVE", false, DrawConfirm },
               [REPORT_NATIVE_WRITING] = { "SAVING YOUR ADVENTURE", false, DrawWriting },
               [REPORT_NATIVE_SAVED] = { "GAME SAVED", false, DrawFinished },
               [REPORT_NATIVE_ERROR] = { "COULDN'T SAVE", true, DrawFinished },
               [REPORT_NATIVE_BLOCKED] = { "SAVE UNAVAILABLE", true, DrawBlocked } };

// The left column's lower panel: the question, the writing, or how it went
static void Action(const ReportNativeState *state, PcUiRect r) {
    PcUiFrame_SubPanel(r);
    ActionPanel panel = { .left = r.x + PC_UI_SPACE_LG,
                          .right = r.x + r.width - PC_UI_SPACE_LG,
                          .text = r.y + 62,
                          .buttonTop = r.y + r.height - PC_UI_SPACE_LG - 36 };
    panel.buttonWidth = floorf((panel.right - panel.left - PC_UI_SPACE_SM) / 2);
    PcUi_LineLabel(font, phases[state->phase].heading, panel.left, r.y + 14, panel.right,
                   phases[state->phase].failed ? PC_UI_DANGER : PcUi_Category()->accent, PC_UI_TEXT_SECTION);
    phases[state->phase].draw(state, &panel);
}

bool PcSaveUi_Draw(void) {
    ReportNativeState state;
    if (!Report_GetNativeState(&state)) {
        details.owner = NULL;
        return false;
    }
    if (details.owner != state.gameSystem) {
        details.owner = state.gameSystem;
        LoadDetails(state.gameSystem);
    }
    PcUi_BeginControls(state.gameSystem, state.phase);
    font = state.font;
    PcGx.vertex_count = 0;
    PcGx.composite_scene = false;
    if (!PcUi_Begin()) {
        PcGx.failed = true;
        SDL_strlcpy(PcGx.error, "Unable to load the bundled save-screen font", sizeof(PcGx.error));
        return true;
    }
    // Section 13: in the left column the adventure's progress and, under it, the question and its answers; in the
    // right, whose adventure it is. Save takes the version's colour.
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "SAVE", "ADVENTURE", NULL, PC_UI_CATEGORY_VERSION, NULL);
    const bool writing = state.phase == REPORT_NATIVE_WRITING;
    GameData *game = GSYS_GetGameData(state.gameSystem);
    const PcUiRect summary = { frame.left.x, frame.left.y, frame.left.width, 250 };
    const PcUiRect action = { frame.left.x, summary.y + summary.height + PC_UI_SPACE_SM, frame.left.width,
                              frame.left.height - summary.height - PC_UI_SPACE_SM };
    Sidebar(game, frame.right);
    Summary(game, state.phase == REPORT_NATIVE_SAVED, summary);
    Action(&state, action);
    PcUiFrame_Footer(font, writing ? "Saving in progress" : "Arrows: Choose   {A}: Confirm   {B}: Back", "Select",
                     false, !writing);
    return true;
}

// Saved, failed or refused: the game waits to be told to go on, and takes it only once it is ready
static Uint16 Resume(Uint16 keys, Uint16 fresh, bool ready) {
    asked.resume |= (keys & (PAD_BUTTON_A | PAD_BUTTON_B)) != 0;
    // The game answers these two in silence
    if (fresh & (PAD_BUTTON_A | PAD_BUTTON_B))
        PcUi_Sound(PC_UI_SOUND_CHOOSE);
    if (!ready || !asked.resume)
        return 0;
    asked.resume = false;
    return PAD_BUTTON_A;
}

Uint16 PcSaveUi_FilterKeys(Uint16 keys) {
    ReportNativeState state;
    if (!Report_GetNativeState(&state)) {
        asked.keys = 0;
        asked.choice = -1;
        asked.resume = false;
        asked.repeat.previous = PC_UI_KEYS_CARRIED;
        details.owner = NULL;
        return keys;
    }
    keys |= asked.keys;
    AppTaskMenuNativeState menu;
    if (asked.choice >= 0 && AppTaskMenu_GetNativeState(state.menu, &menu) && menu.ready) {
        AppTaskMenu_SetCursorPos(state.menu, asked.choice);
        keys |= PAD_BUTTON_A;
    }
    asked.keys = 0;
    asked.choice = -1;
    const Uint16 fresh = keys & ~asked.repeat.previous;
    const Uint16 moves = PcUiRepeat_Read(&asked.repeat, keys) & (PAD_KEY_LEFT | PAD_KEY_RIGHT);
    GCTX_HIDSetUsingTouch(FALSE);
    switch (state.phase) {
    case REPORT_NATIVE_OPENING:
    case REPORT_NATIVE_WRITING:
        return 0;
    case REPORT_NATIVE_SAVED:
    case REPORT_NATIVE_ERROR:
    case REPORT_NATIVE_BLOCKED:
        return Resume(keys, fresh, state.ready);
    case REPORT_NATIVE_CONFIRM:
        // SAVE GAME and CANCEL are drawn side by side: left and right go round them, and up and down have nowhere to
        // go. The game is sent no direction, as its own two buttons stand one over the other.
        if (moves && AppTaskMenu_GetNativeState(state.menu, &menu) && menu.ready) {
            AppTaskMenu_SetCursorPos(state.menu, PcUi_GridMove(menu.cursor, menu.count, menu.count, moves));
            GFL_SndSEPlay(SEQ_SE_SELECT1);
        }
        break;
    }
    return keys & (PAD_BUTTON_A | PAD_BUTTON_B);
}

bool PcSaveUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    if (!PcSaveUi_IsActive())
        return false;
    if (event->type == SDL_EVENT_KEY_DOWN) {
        // The menu's keys by the one resolver
        asked.keys |= PcUi_MenuEventKey(event) & (PAD_BUTTON_A | PAD_BUTTON_B | PAD_KEY_LEFT | PAD_KEY_RIGHT);
        return true;
    }
    if (event->type != SDL_EVENT_MOUSE_BUTTON_DOWN || event->button.button != SDL_BUTTON_LEFT)
        return false;
    ReportNativeState state;
    Report_GetNativeState(&state);
    PcUiAction action = PcUi_PointerAction(video, event, state.gameSystem, state.phase);
    if (action.kind == PC_UI_ACTION_KEY)
        asked.keys |= action.value;
    else if (action.kind == PC_UI_ACTION_MENU)
        asked.choice = action.value;
    return true;
}
