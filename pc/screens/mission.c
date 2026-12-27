#include "screens.h"
#include "app/fmission_app.h"
#include "gfl/key.h"
#include "gfl/str.h"
#include "gfl/ui.h"
#include "menu_apps.h"
#include "system/printsys.h"
#include "text/system/title_4.h"
#include "ui_assets.h"
#include "ui_frame.h"
#include "ui_motion.h"

// A Funfest Mission, from the C-Gear: how the one under way stands, and its result once it is over. The mission and
// what the game says are on the left, the numbers on the right; a result's come up one after the other as the game's do.
enum { NAME_LENGTH = 64, TEXT_LENGTH = 256, ROWS_MOST = 8, MESSAGE_HEIGHT = 172, INFO_HEIGHT = 200 };

static PcUiInput input;
static FMissionAppNativeState state;
static const FMissionApp *work;
static Font *font;

typedef struct {
    u32 label;
    char value[24];
    // Whose top score it is, or NULL
    StrBuf *name;
    bool shown, isNew;
    u32 color;
} Row;

static const void *Owner(void) {
    return FMissionApp_GetNativeState(&state) ? state.work : NULL;
}

static void Reset(void) {
    input = (PcUiInput){ 0 };
}

static void Sync(void) {
    FMissionApp_GetNativeState(&state);
    work = state.work;
    font = work->font;
    PcUiInput_Sync(&input, work, state.ended);
}

static void RowText(const u16 *text, PcUiRect rect, u32 color, PcUiTextRole role, float alignment) {
    const PcUiTextStyle *style = PcUi_Style(role);
    const float y = PcUi_RoleLineTop(font, role, style->scale, rect.y + rect.height / 2);
    PcUi_AlignedText(font, text, rect.x, y, rect.x + rect.width, y + 16 * style->scale + 1, color, style->scale, style->font,
                     alignment);
}

static void BankText(u32 id, PcUiRect rect, u32 color, PcUiTextRole role, float alignment) {
    u16 text[TEXT_LENGTH];
    GFL_MsgDataLoadRawStr(work->msgData[0], id, text, SDL_arraysize(text));
    RowText(text, rect, color, role, alignment);
}

// What moves, by piece
enum {
    MOTION_MISSION = 0x100, MOTION_ROW = 0x200, MOTION_VALUE = 0x300, MOTION_REWARD = 0x400, MOTION_MESSAGE = 0x500,
    MOTION_OUTCOME = 0x600, MOTION_BAR = 0x700, MOTION_TOTAL = 0x800, MOTION_SCORE = 0x900
};

// What is drawn since from comes up out of x and y, after the pieces before it
static void Rise(PcUiMotion from, unsigned part, unsigned order, float x, float y) {
    const float shown = PcUi_Shown(&input, part, SDL_min(order, 8u) * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
    PcUi_MotionEnd(from, (1 - shown) * x, (1 - shown) * y, shown);
}

// A count as it is shown: up from nothing as it comes up, and on to each new value
static u32 Counted(unsigned part, bool shown, u32 value) {
    if (!shown)
        return value;
    const float at = PcUi_Glide(&input, part, value, PC_UI_MOTION_VALUE) * PcUi_Shown(&input, part, 0, PC_UI_MOTION_VALUE);
    return (u32)(at + 0.5f);
}

static void DrawMission(PcUiRect card) {
    const float x = card.x + PC_UI_SPACE_LG, right = card.x + card.width - PC_UI_SPACE_LG;
    const FestMissionConfig *config = work->param->missionConfig;
    StrBuf *string = GFL_StrBufCreate(TEXT_LENGTH, HEAPID_USER);
    u16 text[TEXT_LENGTH];
    char level[8];
    const PcUiMotion motion = PcUi_MotionBegin();
    PcUiFrame_SubPanel(card);
    FestMission_GetMessage(work->missionText, string, config, HEAPID_USER);
    GFL_StrBufStoreString(string, text, SDL_arraysize(text));
    PcUi_LineText(font, text, x, card.y + 14, right - 80, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
    SDL_snprintf(level, sizeof(level), "Lv. %u", config->info.level + 1);
    PcUi_RightLabel(font, level, right - 80, card.y + 18, right, card.y + 50, PcUi_Category()->pale, PC_UI_TEXT_BUTTON);
    PcUi_Fill(x, card.y + 56, right - x, 1, -0.38f, PC_UI_DIVIDER, 1);
    FestMission_GetResultMessage(work->missionText, string, config, HEAPID_USER);
    GFL_StrBufStoreString(string, text, SDL_arraysize(text));
    GFL_StrBufFree(string);
    PcUi_RoleParagraph(font, text, x, card.y + 72, right, card.y + card.height - PC_UI_SPACE_MD, PC_UI_WHITE, PC_UI_TEXT_VALUE);
    Rise(motion, MOTION_MISSION, 0, -PC_UI_MOTION_TRAVEL, 0);
}

static void DrawBar(u32 label, const char *value, float share, PcUiRect card, u32 color) {
    const PcUiRect inside = { card.x + PC_UI_SPACE_LG, card.y + 18, card.width - 2 * PC_UI_SPACE_LG, 48 };
    const PcUiMotion motion = PcUi_MotionBegin();
    PcUiFrame_SubPanel(card);
    BankText(label, inside, PC_UI_SECONDARY, PC_UI_TEXT_VALUE, 0);
    PcUi_RightLabel(font, value, inside.x + inside.width / 2,
                    PcUi_RoleLineTop(font, PC_UI_TEXT_HERO_VALUE, PcUi_Style(PC_UI_TEXT_HERO_VALUE)->scale, inside.y + 24),
                    inside.x + inside.width, card.y + card.height, color, PC_UI_TEXT_HERO_VALUE);
    const PcUiRect bar = { inside.x, card.y + card.height - 40, inside.width, 14 };
    PcUi_Fill(bar.x, bar.y, bar.width, bar.height, -0.385f, PC_UI_PANEL_RAISED, 1);
    const float grown = PcUi_Glide(&input, MOTION_BAR + label, SDL_clamp(share, 0, 1), PC_UI_MOTION_VALUE) *
                        PcUi_Shown(&input, MOTION_BAR + label, 0, PC_UI_MOTION_VALUE);
    PcUi_Fill(bar.x, bar.y, bar.width * grown, bar.height, -0.39f, color, 1);
    Rise(motion, MOTION_BAR + 0x80 + label, 0, -PC_UI_MOTION_TRAVEL, 0);
}

static void DrawRows(PcUiRect column, const Row *rows, int count) {
    const PcUiRect first = { column.x, column.y, column.width, (column.height - (count - 1) * PC_UI_SPACE_MD) / count };
    for (int i = 0; i < count; i++) {
        const PcUiRect card = PcUi_RowRect(first, first.height + PC_UI_SPACE_MD, (unsigned)i);
        const PcUiRect inside = { card.x + PC_UI_SPACE_LG, card.y, card.width - 2 * PC_UI_SPACE_LG, card.height };
        const float right = inside.x + inside.width, middle = card.y + card.height / 2;
        PcUiMotion motion = PcUi_MotionBegin();
        PcUiFrame_SubPanel(card);
        BankText(rows[i].label, (PcUiRect){ inside.x, inside.y, 210, inside.height }, PC_UI_SECONDARY, PC_UI_TEXT_VALUE, 0);
        Rise(motion, MOTION_ROW + i, i, PC_UI_MOTION_TRAVEL, 0);
        if (!rows[i].shown)
            continue;
        // A result's numbers come up as the game gives them
        motion = PcUi_MotionBegin();
        if (rows[i].name) {
            u16 text[NAME_LENGTH];
            GFL_StrBufStoreString(rows[i].name, text, SDL_arraysize(text));
            RowText(text, (PcUiRect){ inside.x + 200, inside.y, 160, inside.height }, PC_UI_WHITE, PC_UI_TEXT_VALUE, 0);
        }
        if (rows[i].isNew) {
            const PcUiRect tag = { right - 216, middle - 15, 60, 30 };
            PcUi_CutPanel(tag.x, tag.y, tag.width, tag.height, 6, PC_UI_PANEL, 1, PC_UI_SUCCESS, 1, -0.43f);
            PcUi_BoxLabel(font, "NEW", tag, 4, PC_UI_SUCCESS, PC_UI_TEXT_LABEL);
        }
        const float scale = PcUi_Style(PC_UI_TEXT_HERO_VALUE)->scale, y = PcUi_RoleLineTop(font, PC_UI_TEXT_HERO_VALUE, scale, middle);
        PcUi_RightLabel(font, rows[i].value, right - 150, y, right, y + 16 * scale + 1, rows[i].color, PC_UI_TEXT_HERO_VALUE);
        Rise(motion, MOTION_VALUE + i, i, PC_UI_MOTION_TRAVEL, 0);
    }
}

static void DrawReward(u32 label, u32 item, u32 count, PcUiRect row, unsigned order) {
    const PcUiMotion motion = PcUi_MotionBegin();
    char number[8];
    const float right = row.x + row.width;
    BankText(label, (PcUiRect){ row.x, row.y, 200, row.height }, PC_UI_SECONDARY, PC_UI_TEXT_VALUE, 0);
    SDL_snprintf(number, sizeof(number), "x%u", count);
    PcUi_ItemIcon(item, 0, right - 130, row.y + row.height / 2 - 28, 64);
    PcUi_RightLabel(font, number, right - 66, PcUi_RoleLineTop(font, PC_UI_TEXT_VALUE, PcUi_Style(PC_UI_TEXT_VALUE)->scale, row.y + row.height / 2),
                    right, row.y + row.height, PC_UI_WHITE, PC_UI_TEXT_VALUE);
    Rise(motion, MOTION_REWARD + order, order, -PC_UI_MOTION_TRAVEL, 0);
}

static void DrawRewards(PcUiRect panel) {
    const FMissionAppResult *result = &work->result;
    const PcUiRect first = { panel.x + PC_UI_SPACE_LG, panel.y + 4, panel.width - 2 * PC_UI_SPACE_LG, (panel.height - 8) / 3 };
    unsigned row = 0;
    PcUiFrame_SubPanel(panel);
    if (!state.ranking)
        return;
    if (result->cleared) {
        DrawReward(Title4_Text_Reward, result->item, result->itemCount, PcUi_RowRect(first, first.height, row), row);
        row++;
    }
    if (result->bonusCount) {
        DrawReward(Title4_Text_BonusScore, result->item, result->bonusCount, PcUi_RowRect(first, first.height, row), row);
        row++;
    }
    if (result->item2) {
        DrawReward(Title4_Text_DoubleScore, result->item2, result->item2Count, PcUi_RowRect(first, first.height, row), row);
        row++;
    }
    if (!row)
        PcUi_BoxLabel(font, "No reward this time.", panel, PC_UI_SPACE_LG, PC_UI_DISABLED, PC_UI_TEXT_VALUE);
}

// How the mission ended, then the game's messages as far as each is printed
static void DrawMessage(PcUiRect panel) {
    const float x = panel.x + PC_UI_SPACE_LG, right = panel.x + panel.width - PC_UI_SPACE_LG, foot = panel.y + panel.height;
    u16 text[TEXT_LENGTH];
    PcUiMotion motion = PcUi_MotionBegin();
    PcUi_CutPanel(panel.x, panel.y, panel.width, panel.height, 6, PC_UI_PANEL_RAISED, 1, PcUi_Category()->accent, 2, -0.36f);
    Rise(motion, MOTION_MESSAGE, 0, 0, PC_UI_MOTION_TRAVEL);
    if (!state.ended)
        return;
    if (state.streaming) {
        PrintStreamNativeState stream;
        PrintStream_GetNativeState(work->stream, &stream);
        const u32 length = (u32)SDL_min(stream.cursor - stream.page, TEXT_LENGTH - 1);
        SDL_memcpy(text, stream.page, length * sizeof(u16));
        text[length] = 0xffff;
        const PcUiTextStyle *style = PcUi_Style(PC_UI_TEXT_VALUE);
        PcUi_Text(font, text, x, panel.y + PC_UI_SPACE_MD, right, foot - PC_UI_SPACE_SM, PC_UI_WHITE, style->scale, style->font);
    } else {
        motion = PcUi_MotionBegin();
        BankText(work->result.cleared ? Title4_Text_MissionAccomplished : Title4_Text_MissionFailed,
                 (PcUiRect){ x, panel.y + 20, right - x, 76 }, work->result.cleared ? PC_UI_SUCCESS : PC_UI_WARNING, PC_UI_TEXT_SCREEN_TITLE, 0);
        Rise(motion, MOTION_OUTCOME, 0, 0, PC_UI_MOTION_TRAVEL);
    }
    PcUi_Control((PcUiShape){ .rect = PcUiFrame_MenuLayout().content }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
    if (state.waiting)
        PcUi_LineLabel(font, PcUi_Hint("{A}: Continue"), x, foot - 40, right, PcUi_Category()->accent, PC_UI_TEXT_BODY);
}

static bool Draw(void) {
    Sync();
    PcUi_BeginControls(input.owner, input.phase);
    const bool result = work->mode == FMISSION_APP_MODE_RESULT;
    const FestMissionInfo *info = &work->param->missionConfig->info;
    const LinkFestivalRanking *ranking = &work->ranking;
    const u32 limit = work->missions[info->index].params.levels[info->level].unk0;
    const u32 target = work->missions[info->index].params.levels[info->level].count;
    const u32 seconds = result ? work->result.seconds : LinkFestival_GetSecondsLeft(work->param->festival);
    const u32 total = Counted(MOTION_TOTAL, !result || state.total, result ? work->result.total : ranking->total);
    const bool alone = ranking->count <= 1;
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "FUNFEST MISSION", result ? "RESULT" : "IN PROGRESS", NULL, PC_UI_CATEGORY_VERSION,
                                          result ? "{A}: Continue" : "{B}: Back");
    const PcUiRect left = frame.left;
    PcUiFrame_Page(result, frame.content);
    DrawMission((PcUiRect){ left.x, left.y, left.width, INFO_HEIGHT });

    Row rows[ROWS_MOST];
    int count = 0;
#define ROW(text, visible, ...)                                                                     \
    do {                                                                                            \
        rows[count] = (Row){ .label = (text), .shown = (visible), .color = PC_UI_WHITE };            \
        SDL_snprintf(rows[count].value, sizeof(rows[count].value), __VA_ARGS__);                     \
        count++;                                                                                     \
    } while (0)
    ROW(Title4_Text_NumberPlayers, !result || state.players, "%u", ranking->count);
    ROW(Title4_Text_Objective, !result || state.objective, "%u", target);
    if (result) {
        ROW(Title4_Text_TotalScore, state.total, "%u", total);
        rows[count - 1].isNew = work->result.newCount;
        rows[count - 1].color = work->result.cleared ? PC_UI_SUCCESS : PC_UI_WHITE;
        if (info->unk4_31)
            ROW(Title4_Text_TimeLeft_2, state.total, "%u:%02u", seconds / 60, seconds % 60);
    }
    ROW(Title4_Text_Score, !result || state.ranking, "%u", Counted(MOTION_SCORE, !result || state.ranking, ranking->score));
    rows[count - 1].isNew = result && work->result.newBest;
    ROW(Title4_Text_Rank, !result || state.ranking, "%u / %u", ranking->rank, ranking->count);
    if (!alone) {
        ROW(Title4_Text_TopScore, (!result || state.ranking) && work->best->name, "%u", work->best->score);
        rows[count - 1].name = work->best->name;
    }
#undef ROW
    DrawRows(frame.right, rows, count);

    const float top = left.y + INFO_HEIGHT + PC_UI_SPACE_MD, foot = left.y + left.height;
    if (result) {
        DrawRewards((PcUiRect){ left.x, top, left.width, foot - MESSAGE_HEIGHT - PC_UI_SPACE_MD - top });
        DrawMessage((PcUiRect){ left.x, foot - MESSAGE_HEIGHT, left.width, MESSAGE_HEIGHT });
        return true;
    }
    const PcUiRect bar = { left.x, top, left.width, (foot - top - PC_UI_SPACE_MD) / 2 };
    char value[24];
    SDL_snprintf(value, sizeof(value), "%u:%02u", seconds / 60, seconds % 60);
    DrawBar(Title4_Text_TimeLeft, value, limit ? (float)seconds / limit : 0, bar, seconds < 30 ? PC_UI_WARNING : PC_UI_WHITE);
    SDL_snprintf(value, sizeof(value), "%u / %u", total, target);
    DrawBar(Title4_Text_TotalScore, value, target ? (float)ranking->total / target : 0, PcUi_RowRect(bar, bar.height + PC_UI_SPACE_MD, 1),
            PC_UI_SUCCESS);
    return true;
}

static bool Event(PcVideo *video, const SDL_Event *event) {
    Sync();
    return PcUiInput_Event(&input, video, event);
}

static Uint16 Filter(Uint16 keys) {
    Sync();
    Uint16 pressed;
    PcUiAction action;
    keys = PcUiInput_Read(&input, keys, &pressed, &action);
    if (keys)
        GCTX_HIDSetUsingTouch(FALSE);
    return keys;
}

const PcScreen PcScreenMission = { .owner = Owner, .reset = Reset, .draw = Draw, .filter = Filter, .event = Event };
