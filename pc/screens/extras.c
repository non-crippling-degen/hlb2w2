// The main menu's smaller entries. Those that need Nintendo's servers, another console or a microphone say so and go back
// to the menu; deleting the save, from the title with Up, Select and B held, asks twice as the game does and says what
// would be lost. The game's own answers and messages decide throughout.
#include "screens.h"
#include "../boot.h"
#include "../boot_internal.h"
#include "../save.h"
#include "../settings.h"
#include "../start_ui.h"
#include "../ui_components.h"
#include "../ui_frame.h"
#include "../ui_input.h"
#include "../ui_motion.h"
#include "../ui_theme.h"
#include "../ui_widgets.h"
#include "app/delete_save.h"
#include "constants/sound.h"
#include "gfl/key.h"
#include "gfl/sound.h"
#include "save/player_info.h"
#include "save/playtime.h"
#include "save/save_control.h"
#include "save/trainer_data_savedata.h"
#include <SDL3/SDL.h>

static const struct {
    const char *process, *title, *lines[3];
} notices[] = {
    { "MYSTERY_GIFT_PROC_FUNCTIONS", "MYSTERY GIFT",
      { "Gifts came from Nintendo's servers and from other consoles nearby.", "The servers have closed, and this version has no wireless play.",
        "No gift can be received here." } },
    { "WIFIBATTLEMATCH_PROC_FUNCTIONS", "BATTLE COMPETITION",
      { "Competitions were held over Nintendo Wi-Fi Connection.", "It closed in 2014, and there are none to enter.", "" } },
    { "GAME_SYNC_SETTINGS_PROC_FUNCTIONS", "GAME SYNC SETTINGS",
      { "Game Sync joined a save to the Pokémon Global Link's website.", "The website has closed, and there is nothing to set.", "" } },
    { "DWC_UTILITY_RESET_PROC_FUNCTIONS", "NINTENDO WFC SETTINGS",
      { "These set up a console's own Wi-Fi for Nintendo's servers.", "The servers have closed. Your computer's connection",
        "is not used, and needs no setting up." } },
    { "MIC_TEST_PROC_FUNCTIONS", "MIC TEST",
      { "This version does not have the microphone test.", "Nothing you do alone in the game needs a microphone.", "" } },
    { "MB_PARENT_PROC_FUNCTIONS", "WIRELESS TRANSFER",
      { "This sends part of the game to another console nearby.", "This version has no wireless play.", "" } },
};

// The game asks with No in hand. Yes is Up, then A once the game's cursor has moved.
enum { ANSWER_YES, ANSWER_NO };
enum { ASK_SETTLED = 16 }; // Ticks after which the game's yes/no menu surely takes keys

static PcUiInput input;
static int answer = ANSWER_NO, sending;
static u64 askedAt;
static bool warned;

static int Notice(void) {
    const char *name = PcBoot_Absent();
    for (u32 i = 0; name && i < SDL_arraysize(notices); i++)
        if (SDL_strcmp(name, notices[i].process) == 0)
            return (int)i;
    return -1;
}

static const void *Owner(void) {
    DeleteSaveNativeState state;
    const int notice = Notice();
    return notice >= 0 ? (const void *)&notices[notice] : DeleteSave_GetNativeState(&state) ? (const void *)&input : NULL;
}

static void Reset(void) {
    input = (PcUiInput){ 0 };
    answer = ANSWER_NO;
    sending = 0;
    askedAt = 0;
    warned = false;
}

static void Sync(void) {
    DeleteSaveNativeState state;
    unsigned phase = 0;
    if (Notice() < 0 && DeleteSave_GetNativeState(&state)) {
        // While it closes the question stays as it was
        if (!state.leaving && !state.deleting && state.warned != warned) {
            warned = state.warned;
            answer = ANSWER_NO;
        }
        if (!state.asking)
            askedAt = sending = 0;
        else if (!askedAt)
            askedAt = PcBoot_Ticks();
        phase = state.deleting ? 3 : 1 + warned;
    }
    PcUiInput_Sync(&input, Owner(), phase);
}

static void DrawNotice(Font *font, int notice) {
    PcUiFrame_Panel(font, "MAIN MENU", NULL, NULL, PC_UI_CATEGORY_VERSION, "{B}: Back");
    PcUiModalSpec spec = { .title = notices[notice].title, .answers = { "BACK" }, .actions = { { PC_UI_ACTION_KEY, PAD_BUTTON_B } },
                           .answerCount = 1, .width = 640, .depth = -0.45f };
    while (spec.lineCount < 3 && *notices[notice].lines[spec.lineCount]) {
        spec.lines[spec.lineCount] = notices[notice].lines[spec.lineCount];
        spec.lineCount++;
    }
    PcUi_Modal(font, &spec);
}

static void DrawDelete(Font *font, const DeleteSaveNativeState *state) {
    char text[64];
    SDL_snprintf(text, sizeof(text), "SAVE %u", PcSettings_Get()->profile + 1);
    const PcUiMenuFrame frame = PcUiFrame_Panel(font, "DELETE SAVED DATA", NULL, PcSave_HasProfiles() ? text : NULL, PC_UI_CATEGORY_VERSION,
                                                state->deleting ? NULL : "Up/Down: Choose   {A}: Select   {B}: Back");
    const PcUiRect left = { frame.content.x, frame.content.y, frame.left.width, frame.content.height },
                   right = { frame.right.x, frame.right.y, frame.right.width, frame.content.height };
    PcUiFrame_SubPanel(left);
    PcUiFrame_SubPanel(right);
    const float x = left.x + PC_UI_SPACE_LG, end = left.x + left.width - PC_UI_SPACE_LG, middle = left.x + left.width / 2;
    SaveControl *save = SaveControl_GetInstance();
    PcUi_LineLabel(font, "WHAT WOULD BE LOST", x, left.y + 16, end, PcUi_Category()->accent, PC_UI_TEXT_SECTION);
    if (SaveControl_IsDataAlreadyPresent(save)) {
        PlayTime *time = SaveControl_GetPlayTime(save);
        PcUi_LineText(font, GetPlayerName(SaveControl_GetPlayerInfo(save)), x, left.y + 60, end, PC_UI_WHITE, PC_UI_TEXT_SCREEN_TITLE);
        SDL_snprintf(text, sizeof(text), "%u:%02u", PlayTime_GetHours(time), PlayTime_GetMinutes(time));
        PcUi_StatCard(font, "PLAY TIME", text, (PcUiRect){ x, left.y + 116, middle - x, 68 });
        SDL_snprintf(text, sizeof(text), "%u / 8", getBadgeCount(getTrainerGameInfoAddress(save)));
        PcUi_StatCard(font, "BADGES", text, (PcUiRect){ middle, left.y + 116, end - middle, 68 });
    } else
        PcUi_LineLabel(font, "There is no adventure in this save.", x, left.y + 64, end, PC_UI_MUTED, PC_UI_TEXT_BODY);
    static const char *const lost[] = { "The adventure, with its story, badges and medals", "Every Pokémon in the party and in the PC Boxes",
                                        "Every item, all the money and the Pokédex", "Records, mail, pictures and whatever else was saved" };
    for (u32 i = 0; i < SDL_arraysize(lost); i++) {
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUi_Fill(x, left.y + 222 + i * 44, 8, 8, -0.40f, PC_UI_WARNING, 1);
        PcUi_LineLabel(font, lost[i], x + 24, left.y + 212 + i * 44, end, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        const float in = PcUi_Shown(&warned, i, i * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
        PcUi_MotionEnd(motion, (in - 1) * PC_UI_MOTION_TRAVEL, 0, in);
    }
    // The host's own net (pc/sdk/card.c), which the game knows nothing of
    PcUi_LineLabel(font, "A copy is kept first. SAVE DATA in the main menu can put it back.", x, left.y + left.height - 80, end, PC_UI_MUTED,
                   PC_UI_TEXT_LABEL);
    PcUi_LineLabel(font, PcSave_HasProfiles() ? "Your other saves and the settings are not touched." : "The settings are not touched.", x,
                   left.y + left.height - 48, end, PC_UI_MUTED, PC_UI_TEXT_LABEL);

    const float rx = right.x + PC_UI_SPACE_LG, rend = right.x + right.width - PC_UI_SPACE_LG;
    // The next question fades in over the last one
    const PcUiMotion question = PcUi_MotionBegin();
    const float alpha = 1 - PcUi_Changed(&answer, 0, warned + 2 * state->deleting, PC_UI_MOTION_PANEL);
    PcUi_LineLabel(font, state->deleting ? "DELETING" : warned ? "ARE YOU SURE?" : "DELETE THIS SAVE?", rx, right.y + 16, rend, PC_UI_WARNING,
                   PC_UI_TEXT_SECTION);
    static const char *const words[3][3] = {
        { "All of the saved data on the left", "would be deleted.", "" },
        { "Once it has been deleted, the game", "has no way to recover it.", "Is it really OK to delete all of it?" },
        { "Deleting all saved data...", "Don't close the game.", "" },
    };
    for (u32 i = 0; i < 3; i++)
        PcUi_LineLabel(font, words[state->deleting ? 2 : warned][i], rx, right.y + 64 + i * 32, rend, PC_UI_WHITE, PC_UI_TEXT_BODY);
    if (state->deleting) {
        PcUi_MotionEnd(question, 0, 0, alpha);
        return;
    }
    const bool enabled = state->asking && !sending;
    PcUi_CenteredButtonLabel(font, warned ? "YES, DELETE IT ALL" : "YES", (PcUiRect){ rx, right.y + right.height - 116, rend - rx, 44 },
                             answer == ANSWER_YES, enabled, (PcUiAction){ PC_UI_ACTION_CUSTOM, ANSWER_YES });
    PcUi_CenteredButtonLabel(font, "NO, KEEP IT", (PcUiRect){ rx, right.y + right.height - 60, rend - rx, 44 }, answer == ANSWER_NO, enabled,
                             (PcUiAction){ PC_UI_ACTION_CUSTOM, ANSWER_NO });
    PcUi_MotionEnd(question, 0, 0, alpha);
}

static bool Draw(void) {
    DeleteSaveNativeState state;
    const int notice = Notice();
    Sync();
    PcUi_BeginControls(input.owner, input.phase);
    if (notice >= 0)
        DrawNotice(PcStartUi_HostFont(), notice);
    else if (DeleteSave_GetNativeState(&state))
        DrawDelete(PcStartUi_HostFont(), &state);
    return true;
}

static bool HandleEvent(PcVideo *video, const SDL_Event *event) {
    Sync();
    return PcUiInput_Event(&input, video, event);
}

static Uint16 FilterKeys(Uint16 keys) {
    DeleteSaveNativeState state;
    Uint16 pressed;
    PcUiAction action;
    Sync();
    keys = PcUiInput_Read(&input, keys, &pressed, &action);
    // The notice is the port's own, and the game leaves it without a sound
    if (Notice() >= 0 && pressed & (PAD_BUTTON_A | PAD_BUTTON_B))
        PcUi_Sound(PC_UI_SOUND_BACK);
    if (Notice() >= 0 || !DeleteSave_GetNativeState(&state))
        return keys;
    // The warning is all on the panel: the game's own page of it is turned
    if (state.paused)
        return PcBoot_Ticks() % 2 ? PAD_BUTTON_A : 0;
    if (!state.asking || PcBoot_Ticks() - askedAt < ASK_SETTLED)
        return 0;
    if (sending) {
        sending++;
        return sending == 2 ? PAD_KEY_UP : sending == 6 ? PAD_BUTTON_A : 0;
    }
    if (pressed & (PAD_KEY_UP | PAD_KEY_DOWN)) {
        answer = answer == ANSWER_YES ? ANSWER_NO : ANSWER_YES;
        GFL_SndSEPlay(SEQ_SE_SELECT1);
    }
    if (action.kind == PC_UI_ACTION_CUSTOM) {
        answer = action.value;
        pressed = PAD_BUTTON_A;
    }
    if (pressed & PAD_BUTTON_B || (pressed & PAD_BUTTON_A && answer == ANSWER_NO))
        return PAD_BUTTON_B;
    if (pressed & PAD_BUTTON_A)
        sending = 1;
    return 0;
}

const PcScreen PcScreenExtras = { Owner, Reset, Draw, FilterKeys, HandleEvent };
