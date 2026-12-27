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

static GameSystem *owner;
static Font *font;
static u16 location[128];
static PlayTime lastSaved;
static bool hasLastSave, hasDex, pendingContinue;
static u32 seenCount;
static Uint16 pendingKeys;
static s32 pendingChoice = -1;

bool PcSaveUi_IsActive(void) {
    return Report_IsNativeActive();
}

static void LoadDetails(ReportNativeState *state) {
    GameData *game = GSYS_GetGameData(state->gameSystem);
    SaveControl *save = GameData_GetSaveControl(game);
    u16 zone = PlayerState_GetZoneID(GSYS_GetPlayerState(state->gameSystem));
    if (IsZoneJoinAvenue(zone) || IsZoneJoinAvenueSubZone(zone)) {
        JoinAvenueInfo *avenue = JoinAvenue_GetInfo(SaveControl_GetJoinAvenue(save));
        const u16 *name = (const u16 *)JoinAvenue_GetParam(avenue, JOIN_AVE_INFO_NAME, 0);
        u32 i = 0;
        while (i + 1 < SDL_arraysize(location) && name[i] != 0xffff) {
            location[i] = name[i];
            i++;
        }
        location[i] = 0xffff;
    } else {
        MsgData *names = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_PLACE_NAMES, HEAPID_USER);
        GFL_MsgDataLoadRawStr(names, ZoneData_GetPlaceNameID(zone), location, SDL_arraysize(location));
        GFL_MsgDataFree(names);
    }
    hasLastSave = !SaveControl_IsNewGameOverSave(save) && SaveControl_IsDataAlreadyPresent(save);
    lastSaved = *SaveControl_GetPlayTime(save);
    hasDex = EventWork_FlagGet(GameData_GetEventWork(game), 0x962);
    seenCount = hasDex ? countSeenDexPokes(GameData_GetPokedex(game), HEAPID_USER) : 0;
}

// The right column: whose adventure it is, when, where, and the party
static void Sidebar(GameData *game, PcUiRect r) {
    char text[64];
    RTCDate date;
    RTCTime time;
    RTC_GetCachedDateTime(&date, &time);
    const float left = r.x + PC_UI_SPACE_LG, right = r.x + r.width - PC_UI_SPACE_LG;
    PcUiFrame_SubPanel(r);
    PcUi_BoxText(font, GetPlayerName(GetGameDataPlayerInfo(game)), (PcUiRect){ r.x, r.y + 14, r.width, 46 }, PC_UI_SPACE_LG,
                 PC_UI_DEFAULT_COLOR, PC_UI_TEXT_HERO_VALUE);
    PcUi_LineCenteredLabel(font, "YOUR ADVENTURE", left, r.y + 64, right, PC_UI_MUTED, PC_UI_TEXT_STAT_VALUE);
    SDL_snprintf(text, sizeof(text), "%04u-%02u-%02u  %02u:%02u", date.year + 2000, date.month, date.day, time.hour,
                 time.minute);
    PcUi_LineCenteredLabel(font, text, left, r.y + 96, right, PC_UI_WHITE, PC_UI_TEXT_STAT_LABEL);
    PcUi_Fill(left, r.y + 130, right - left, 2, -0.38f, PC_UI_DIVIDER, 1);
    PcUi_LineLabel(font, "CURRENT LOCATION", left, r.y + 142, right, PcUi_Category()->accent, PC_UI_TEXT_STAT_LABEL);
    PcUi_RoleParagraph(font, location, left, r.y + 170, right, r.y + 226, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    PcUi_LineLabel(font, "POKÉMON PARTY", left, r.y + 236, right, PcUi_Category()->accent, PC_UI_TEXT_STAT_LABEL);
    // Six equal places, three to a row, with gutters of 8
    PokeParty *party = GameData_GetParty(game);
    const float cellWidth = SDL_floorf((right - left - 2 * PC_UI_SPACE_SM) / 3), cellHeight = 120;
    for (int i = 0; i < PARTY_SIZE; i++) {
        PcUiRect cell = { left + (i % 3) * (cellWidth + PC_UI_SPACE_SM), r.y + 266 + (i / 3) * (cellHeight + PC_UI_SPACE_SM),
                          cellWidth, cellHeight };
        bool filled = i < PokeParty_GetPkmCount(party);
        PcUi_CutPanel(cell.x, cell.y, cell.width, cell.height, 6, PC_UI_PANEL, 1, filled ? PC_UI_PANEL_LINE : PC_UI_DIVIDER, 1,
                      -0.37f);
        if (filled) {
            PartyPkm *pkm = PokeParty_GetPkm(party, i);
            PcUi_PokemonIcon(pkm, i, cell.x + (cell.width - 64) / 2, cell.y + 10, 64);
            if (PokeParty_GetParam(pkm, PKM_PARAM_IS_EGG, NULL))
                SDL_strlcpy(text, "Egg", sizeof(text));
            else
                SDL_snprintf(text, sizeof(text), "Lv. %u", PokeParty_GetParam(pkm, PKM_PARAM_LEVEL, NULL));
            PcUi_BoxLabel(font, text, (PcUiRect){ cell.x, cell.y + 82, cell.width, 28 }, 4, PC_UI_WHITE, PC_UI_TEXT_CAPTION);
        } else {
            PcUi_BoxLabel(font, "—", cell, 0, PC_UI_DISABLED, PC_UI_TEXT_STAT_VALUE);
        }
    }
}

// The left column's upper panel: how far the adventure has come
static void Summary(GameData *game, bool saved, PcUiRect r) {
    char text[64];
    const float left = r.x + PC_UI_SPACE_LG, half = SDL_floorf((r.width - 2 * PC_UI_SPACE_LG - PC_UI_SPACE_LG) / 2);
    const float second = left + half + PC_UI_SPACE_LG, right = r.x + r.width - PC_UI_SPACE_LG;
    PcUiFrame_SubPanel(r);
    PcUi_LineLabel(font, "PROGRESS SUMMARY", left, r.y + 14, right, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_SECTION);
    PlayTime *time = GameData_GetPlayTime(game);
    SDL_snprintf(text, sizeof(text), "%u:%02u", PlayTime_GetHours(time), PlayTime_GetMinutes(time));
    PcUi_StatCard(font, "PLAY TIME", text, (PcUiRect){ left, r.y + 62, half, 68 });
    SDL_snprintf(text, sizeof(text), "%u / 8", getBadgeCount(getTrainerCardDataBlkAddress(game)));
    PcUi_StatCard(font, "GYM BADGES", text, (PcUiRect){ second, r.y + 62, half, 68 });
    if (hasDex)
        SDL_snprintf(text, sizeof(text), "%u", seenCount);
    else
        SDL_strlcpy(text, "—", sizeof(text));
    PcUi_StatCard(font, "POKÉDEX SEEN", text, (PcUiRect){ left, r.y + 150, half, 68 });
    PcUi_LineLabel(font, "LAST SAVED", second, r.y + 150, right, PC_UI_INK_MUTED, PC_UI_TEXT_LABEL);
    PlayTime *stamp = saved ? SaveControl_GetPlayTime(GameData_GetSaveControl(game)) : &lastSaved;
    if (hasLastSave || saved) {
        SDL_snprintf(text, sizeof(text), "%04u-%02u-%02u", PlayTime_GetLastSavedYear(stamp) + 2000,
                     PlayTime_GetLastSavedMonth(stamp), PlayTime_GetLastSavedDay(stamp));
        PcUi_LineLabel(font, text, second, r.y + 176, right, PC_UI_INK, PC_UI_TEXT_VALUE);
        SDL_snprintf(text, sizeof(text), "%02u:%02u", PlayTime_GetLastSavedHour(stamp),
                     PlayTime_GetLastSavedMinute(stamp));
        PcUi_LineLabel(font, text, second, r.y + 208, right, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_STAT_LABEL);
    } else {
        PcUi_LineLabel(font, "Not saved yet", second, r.y + 180, right, PC_UI_INK, PC_UI_TEXT_BODY);
    }
}

bool PcSaveUi_Draw(void) {
    ReportNativeState state;
    if (!Report_GetNativeState(&state)) {
        owner = NULL;
        return false;
    }
    if (owner != state.gameSystem) {
        owner = state.gameSystem;
        LoadDetails(&state);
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
    bool writing = state.phase == REPORT_NATIVE_WRITING;
    bool saved = state.phase == REPORT_NATIVE_SAVED;
    GameData *game = GSYS_GetGameData(state.gameSystem);
    const PcUiRect summary = { frame.left.x, frame.left.y, frame.left.width, 250 };
    const PcUiRect action = { frame.left.x, summary.y + summary.height + PC_UI_SPACE_SM, frame.left.width,
                              frame.left.height - summary.height - PC_UI_SPACE_SM };
    Sidebar(game, frame.right);
    Summary(game, saved, summary);
    PcUiFrame_SubPanel(action);
    // The card is lit as the save is done
    const float light = PcUi_Changed(&hasDex, 0, saved, PC_UI_MOTION_FLASH);
    if (saved && light > 0)
        PcUi_Fill(action.x + 2, action.y + 2, action.width - 4, action.height - 4, -0.38f, PcUi_Category()->accent,
                  light * 0.35f);
    // What each step says and offers comes up on the card; the first comes up with the screen itself
    const float shown = state.phase == REPORT_NATIVE_OPENING ? 1 : PcUi_Shown(&owner, state.phase, 0, PC_UI_MOTION_PANEL);
    const PcUiMotion motion = PcUi_MotionBegin();
    const float left = action.x + PC_UI_SPACE_LG, right = action.x + action.width - PC_UI_SPACE_LG;
    const char *heading = state.phase == REPORT_NATIVE_OPENING   ? "GETTING READY"
                          : state.phase == REPORT_NATIVE_CONFIRM ? "READY TO SAVE"
                          : writing                              ? "SAVING YOUR ADVENTURE"
                          : saved                                ? "GAME SAVED"
                          : state.phase == REPORT_NATIVE_BLOCKED ? "SAVE UNAVAILABLE"
                                                                 : "COULDN'T SAVE";
    u32 color = state.phase == REPORT_NATIVE_ERROR || state.phase == REPORT_NATIVE_BLOCKED ? PC_UI_DANGER
                                                                                             : PcUi_Category()->accent;
    PcUi_LineLabel(font, heading, left, action.y + 14, right, color, PC_UI_TEXT_SECTION);
    const float buttonTop = action.y + action.height - PC_UI_SPACE_LG - 36;
    const float buttonWidth = SDL_floorf((right - left - PC_UI_SPACE_SM) / 2);
    if (writing) {
        PcUi_LineLabel(font, "Please wait until saving is complete.", left, action.y + 62, right, PC_UI_DEFAULT_COLOR,
                       PC_UI_TEXT_BODY);
        // Ten marks of the writing's progress, the same size and gap, lit as it goes
        const float progress = PcUi_Glide(&lastSaved, 0, (float)Report_GetNativeProgress(), PC_UI_MOTION_VALUE);
        const float markWidth = SDL_floorf((right - left - 9 * PC_UI_SPACE_SM) / 10);
        for (u32 i = 0; i < 10; i++) {
            const float done = SDL_clamp(progress - i, 0.0f, 1.0f);
            PcUi_CutPanel(left + i * (markWidth + PC_UI_SPACE_SM), buttonTop + 10, markWidth, 16, 4,
                          PcUi_Mix(PC_UI_PANEL, PcUi_Category()->accent, done), 1,
                          PcUi_Mix(PC_UI_DIVIDER, PcUi_Category()->pale, done), 1, -0.40f);
        }
    } else {
        if (state.phase == REPORT_NATIVE_BLOCKED) {
            PcUi_LineLabel(font, "A saved adventure already exists.", left, action.y + 62, right, PC_UI_DEFAULT_COLOR,
                           PC_UI_TEXT_BODY);
            PcUi_LineLabel(font, "This new game cannot overwrite it.", left, action.y + 94, right, PC_UI_DEFAULT_COLOR,
                           PC_UI_TEXT_BODY);
        } else {
            PcUi_RoleParagraph(font, state.message, left, action.y + 62, right, buttonTop - PC_UI_SPACE_MD, PC_UI_DEFAULT_COLOR,
                               PC_UI_TEXT_BODY);
        }
        if (state.phase == REPORT_NATIVE_CONFIRM) {
            AppTaskMenuNativeState menu;
            bool available = AppTaskMenu_GetNativeState(state.menu, &menu);
            PcUi_CenteredButtonLabel(font, "SAVE GAME", (PcUiRect){ left, buttonTop, buttonWidth, 36 },
                                     available && menu.cursor == 0, available && menu.ready, (PcUiAction){ PC_UI_ACTION_MENU, 0 });
            PcUi_CenteredButtonLabel(font, "CANCEL", (PcUiRect){ left + buttonWidth + PC_UI_SPACE_SM, buttonTop, buttonWidth, 36 },
                                     available && menu.cursor == 1, available && menu.ready, (PcUiAction){ PC_UI_ACTION_MENU, 1 });
        } else if (saved || state.phase == REPORT_NATIVE_ERROR || state.phase == REPORT_NATIVE_BLOCKED) {
            PcUi_CenteredButtonLabel(font, "CONTINUE", (PcUiRect){ left + buttonWidth + PC_UI_SPACE_SM, buttonTop, buttonWidth, 36 },
                                     true, true, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
        }
    }
    PcUi_MotionEnd(motion, 0, (1 - shown) * PC_UI_MOTION_TRAVEL, shown);
    PcUiFrame_Footer(font, writing ? "Saving in progress" : "Arrows: Choose   {A}: Confirm   {B}: Back", "Select", false,
                     !writing);
    return true;
}

Uint16 PcSaveUi_FilterKeys(Uint16 keys) {
    static PcUiRepeat repeat = { .previous = PC_UI_KEYS_CARRIED };
    ReportNativeState state;
    if (!Report_GetNativeState(&state)) {
        pendingKeys = 0;
        pendingChoice = -1;
        pendingContinue = false;
        owner = NULL;
        repeat.previous = PC_UI_KEYS_CARRIED;
        return keys;
    }
    keys |= pendingKeys;
    pendingKeys = 0;
    AppTaskMenuNativeState menu;
    if (pendingChoice >= 0 && AppTaskMenu_GetNativeState(state.menu, &menu) && menu.ready) {
        AppTaskMenu_SetCursorPos(state.menu, pendingChoice);
        keys |= PAD_BUTTON_A;
    }
    pendingChoice = -1;
    const Uint16 fresh = keys & ~repeat.previous;
    const Uint16 moves = PcUiRepeat_Read(&repeat, keys) & (PAD_KEY_LEFT | PAD_KEY_RIGHT);
    GCTX_HIDSetUsingTouch(FALSE);
    if (state.phase == REPORT_NATIVE_WRITING || state.phase == REPORT_NATIVE_OPENING)
        return 0;
    if (state.phase == REPORT_NATIVE_SAVED || state.phase == REPORT_NATIVE_ERROR ||
        state.phase == REPORT_NATIVE_BLOCKED) {
        pendingContinue |= (keys & (PAD_BUTTON_A | PAD_BUTTON_B)) != 0;
        // The game answers these two in silence
        if (fresh & (PAD_BUTTON_A | PAD_BUTTON_B))
            PcUi_Sound(PC_UI_SOUND_CHOOSE);
        if (state.ready && pendingContinue) {
            pendingContinue = false;
            return PAD_BUTTON_A;
        }
        return 0;
    }
    // SAVE GAME and CANCEL are drawn side by side: left and right go round them, and up and down have nowhere to go. The
    // game is sent no direction, as its own two buttons stand one over the other.
    if (state.phase == REPORT_NATIVE_CONFIRM && moves && AppTaskMenu_GetNativeState(state.menu, &menu) && menu.ready) {
        AppTaskMenu_SetCursorPos(state.menu, PcUi_GridMove(menu.cursor, menu.count, menu.count, moves));
        GFL_SndSEPlay(SEQ_SE_SELECT1);
    }
    return keys & (PAD_BUTTON_A | PAD_BUTTON_B);
}

bool PcSaveUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    if (!PcSaveUi_IsActive())
        return false;
    if (event->type == SDL_EVENT_KEY_DOWN) {
        // The menu's keys by the one resolver
        pendingKeys |= PcUi_MenuEventKey(event) & (PAD_BUTTON_A | PAD_BUTTON_B | PAD_KEY_LEFT | PAD_KEY_RIGHT);
        return true;
    }
    if (event->type != SDL_EVENT_MOUSE_BUTTON_DOWN || event->button.button != SDL_BUTTON_LEFT)
        return false;
    ReportNativeState state;
    Report_GetNativeState(&state);
    PcUiAction action = PcUi_PointerAction(video, event, state.gameSystem, state.phase);
    if (action.kind == PC_UI_ACTION_KEY)
        pendingKeys |= action.value;
    else if (action.kind == PC_UI_ACTION_MENU)
        pendingChoice = action.value;
    return true;
}
