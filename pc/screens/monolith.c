#include "screens.h"
#include "app/monolith/monolith_main.h"
#include "app/monolith/monolith_mission_select.h"
#include "app/monolith/monolith_power_select.h"
#include "app/monolith/monolith_top.h"
#include "constants/items.h"
#include "gfl/key.h"
#include "gfl/str.h"
#include "gfl/ui.h"
#include "gx_backend.h"
#include "menu_apps.h"
#include "nitro/gx.h"
#include "save/event_work.h"
#include "save/save_control.h"
#include "system/app_taskmenu.h"
#include "system/fest_mission.h"
#include "system/game_data.h"
#include "system/game_system.h"
#include "system/wordset.h"
#include "ui_assets.h"
#include "ui_frame.h"
#include "ui_motion.h"

// The Entralink's monolith. The game runs two processes at a time, one for each of the console's screens: a list and
// what explains it. Here each pair is one page of one screen. What the game says and asks takes the lower part of a
// list's right column, where the page's button is.
enum { ROWS = 10, ROW_HEIGHT = 44, ROW_STRIDE = 54, SLOTS = 3, RECORDS = 5, NAME_LENGTH = 48, TEXT_LENGTH = 256 };
// The right column of the two lists: what the chosen row is, and from ASK_TOP what goes with it. A question stands at the
// column's foot, ASK_HEIGHT high, and takes all of it from ASK_TOP for the pass powers to give back.
enum { ASK_TOP = 340, ASK_BOTTOM = 632, ASK_HEIGHT = 172, BUTTON_HEIGHT = 52 };
// The game's own texts, in its message file 89
enum {
    TEXT_POWERS = 1,
    TEXT_MISSIONS = 2,
    TEXT_CHECK_RECORDS = 3,
    TEXT_MISSION_RECORDS = 4,
    TEXT_TOTAL_LEVEL = 7,
    TEXT_WHITE_LEVEL = 8,
    TEXT_BLACK_LEVEL = 9,
    TEXT_AVAILABLE_POWERS = 10,
    TEXT_COMPLETED = 11,
    TEXT_HOSTED = 12,
    TEXT_JOINED = 13,
    TEXT_MOST_PARTICIPANTS = 14,
    TEXT_TOP_SCORES = 15,
    TEXT_RECEIVE = 37,
    TEXT_CURRENT_POWERS = 39,
    TEXT_ORBS_NEEDED = 41,
    TEXT_WHITE_NEEDED = 42,
    TEXT_BLACK_NEEDED = 43,
    TEXT_BEGIN = 46,
    TEXT_NONE = 50,
    TEXT_TIME_LIMIT = 56,
    TEXT_TARGET = 57,
    TEXT_MINUTES_SECONDS = 60,
    TEXT_MINUTES = 64,
    TEXT_TOTAL = 69,
    TEXT_SCORE = 70,
    TEXT_BEST_RECORDS = 71,
};
// The level that the game's secret code unlocks, from 0
enum { SECRET_LEVEL = 3 };

typedef enum { PAGE_MENU, PAGE_RECORDS, PAGE_POWERS, PAGE_MISSIONS } Page;

static PcUiInput input;
static MonolithWork *wk;
static Font *font;
static Page page;
static int menuCursor;
static u32 listStart;
// The lists as they were last seen: a page stays up while the game closes it
static MonolithTopNativeState top;
static MonolithPowerNativeState powers;
static MonolithMissionNativeState missions;
static u16 missionNames[FEST_MISSION_COUNT][NAME_LENGTH];
// The mission under the cursor at its level
static struct {
    int row, level;
    u16 name[NAME_LENGTH], description[TEXT_LENGTH];
    u32 seconds, target;
} mission;
// Clicks, as keys that lead the game's own cursor there
static PcUiWalk rowWalk, levelWalk;
static bool pick;

static const void *Owner(void) {
    return Monolith_GetNativeWork();
}

static void Reset(void) {
    input = (PcUiInput){ 0 };
    page = PAGE_MENU;
    menuCursor = 0;
    listStart = 0;
    missions = (MonolithMissionNativeState){ 0 };
    powers = (MonolithPowerNativeState){ 0 };
    rowWalk = levelWalk = (PcUiWalk){ .target = -1 };
}

// What is drawn since from comes up out of x and y, after the pieces before it
static void Rise(PcUiMotion from, unsigned part, unsigned order, float x, float y) {
    const float shown = PcUi_Shown(&input, part, SDL_min(order, 8u) * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
    PcUi_MotionEnd(from, (1 - shown) * x, (1 - shown) * y, shown);
}
// What moves, by piece
enum {
    MOTION_STATUS = 0x100, MOTION_ITEM = 0x200, MOTION_POWER = 0x300, MOTION_RECORD = 0x400, MOTION_ROW = 0x500,
    MOTION_ABOUT = 0x600, MOTION_ASKED = 0x700, MOTION_SLOT = 0x800, MOTION_TRACK = 0x900, MOTION_SHARE = 0xa00,
    MOTION_COUNT = 0xb00
};

static void CopyMission(int id, int level, u16 *name, u16 *description) {
    FestMissionConfig config;
    StrBuf *text = GFL_StrBufCreate(TEXT_LENGTH, HEAPID_USER);
    FestivalText_LoadMission(missions.festText, (u8)id, (u32)level, &config);
    FestMission_GetMessage(missions.festText, text, &config, HEAPID_USER);
    GFL_StrBufStoreString(text, name, NAME_LENGTH);
    if (description) {
        FestMission_GetResultMessage(missions.festText, text, &config, HEAPID_USER);
        GFL_StrBufStoreString(text, description, TEXT_LENGTH);
    }
    GFL_StrBufFree(text);
}

static void ReadMissions(bool opened) {
    if (opened) {
        for (int i = 0; i < missions.count; i++)
            CopyMission(missions.ids[i], 0, missionNames[i], NULL);
        mission.row = -1;
    }
    const int level = missions.cheat ? SECRET_LEVEL : missions.level;
    if (missions.cursor < 0 || (missions.cursor == mission.row && level == mission.level))
        return;
    const int id = missions.ids[missions.cursor];
    mission.row = missions.cursor;
    mission.level = level;
    mission.seconds = missions.missions[id].params.levels[level].unk0;
    mission.target = missions.missions[id].params.levels[level].count;
    CopyMission(id, level, mission.name, mission.description);
}

// Which page the game shows. Between two pages, and once the last has closed, there is a time with none: the menu
// stands in for the first, and the last page stays for the second.
static void Sync(void) {
    wk = Monolith_GetNativeWork();
    font = wk->font;
    const Page before = page;
    const bool open = MonolithTop_GetNativeState(&top), closing = wk->screen.next == MONOLITH_SCREEN_EXIT;
    if (MonolithMission_GetNativeState(&missions)) {
        page = PAGE_MISSIONS;
        ReadMissions(before != page);
    } else if (MonolithPower_GetNativeState(&powers)) {
        page = PAGE_POWERS;
    } else if (!closing || open) {
        page = wk->current == MONOLITH_SCREEN_RECORDS ? PAGE_RECORDS : PAGE_MENU;
        static const int items[] = { [MONOLITH_SCREEN_PASS_POWER] = MONOLITH_MENU_PASS_POWER,
                                     [MONOLITH_SCREEN_RECORDS] = MONOLITH_MENU_RECORDS,
                                     [MONOLITH_SCREEN_MISSION] = MONOLITH_MENU_MISSION };
        menuCursor = open ? top.cursor : wk->current == MONOLITH_SCREEN_MENU ? wk->state.menuCursor : items[wk->current];
    }
    if (!open)
        top.hidden = FALSE;
    if (page != PAGE_MISSIONS || closing)
        missions.message = NULL, missions.menu = NULL;
    if (page != PAGE_POWERS || closing)
        powers.message = NULL, powers.menu = NULL;
    if (page != before) {
        listStart = 0;
        rowWalk.target = levelWalk.target = -1;
    }
    const bool asking = page == PAGE_MISSIONS ? missions.menu != NULL : powers.menu != NULL;
    const bool saying = page == PAGE_MISSIONS ? missions.message != NULL : powers.message != NULL;
    PcUiInput_Sync(&input, wk, page * 4 + (asking ? 2 : saying ? 1 : 0));
}

static GameData *Data(void) {
    return GSYS_GetGameData(wk->screen.param->gsys);
}

// One of the game's texts with numbers in it
static const u16 *Text(u32 id, int first, int second, int third) {
    static u16 text[TEXT_LENGTH];
    WordSet *words = GFL_WordSetSystemCreate(3, 16, HEAPID_USER);
    StrBuf *format = GFL_MsgDataLoadStrbufNew(wk->msgMonolith, id), *result = GFL_StrBufCreate(TEXT_LENGTH, HEAPID_USER);
    WordSetNumber(words, 0, first, 5, 0, TRUE);
    WordSetNumber(words, 1, second, 3, 0, TRUE);
    WordSetNumber(words, 2, third, 3, 0, TRUE);
    GFL_WordSetFormatStrbuf(words, result, format);
    GFL_StrBufStoreString(result, text, SDL_arraysize(text));
    GFL_StrBufFree(result);
    GFL_StrBufFree(format);
    GFL_WordSetSystemFree(words);
    return text;
}

// A line of text on the middle of a row, from its left edge or to its right one
static void RowText(const u16 *text, PcUiRect rect, u32 color, PcUiTextRole role, float alignment) {
    const PcUiTextStyle *style = PcUi_Style(role);
    const float y = PcUi_RoleLineTop(font, role, style->scale, rect.y + rect.height / 2);
    PcUi_AlignedText(font, text, rect.x, y, rect.x + rect.width, y + 16 * style->scale + 1, color, style->scale, style->font,
                     alignment);
}

// A text of several lines, broken where the game breaks it
static void Lines(const u16 *text, float x, float y, float right, float bottom) {
    const PcUiTextStyle *style = PcUi_Style(PC_UI_TEXT_VALUE);
    PcUi_Text(font, text, x, y, right, bottom, PC_UI_WHITE, style->scale, style->font);
}

static void StatRow(u32 label, const u16 *value, const char *number, PcUiRect rect) {
    u16 text[NAME_LENGTH];
    GFL_MsgDataLoadRawStr(wk->msgMonolith, label, text, SDL_arraysize(text));
    if (value)
        RowText(value, rect, PC_UI_WHITE, PC_UI_TEXT_BUTTON, 1);
    else if (number)
        PcUi_RightLabel(font, number, rect.x + rect.width / 2,
                        PcUi_RoleLineTop(font, PC_UI_TEXT_BUTTON, PcUi_Style(PC_UI_TEXT_BUTTON)->scale, rect.y + rect.height / 2),
                        rect.x + rect.width, rect.y + rect.height, PC_UI_WHITE, PC_UI_TEXT_BUTTON);
    RowText(text, rect, PC_UI_SECONDARY, PC_UI_TEXT_BODY, 0);
}

static void Heading(u32 text, float x, float y, float right) {
    PcMenu_Name(font, wk->msgMonolith, text, x, y, right, PcUi_Category()->accent, PC_UI_TEXT_BODY);
}

// A card with the hexagons of the game's own screens in it, out of its background's tiles
static void DrawCard(PcUiRect card) {
    const PcUiRect rect = PcUi_InsetRect(card, 6);
    PcUiFrame_SubPanel(card);
    const u16 *map = (const u16 *)HW_BG_VRAM, *colors = (const u16 *)PcGx2D[0].background_palette;
    const u8 *tiles = (const u8 *)HW_BG_VRAM + 0x4000;
    u16 *pixels = (u16 *)(PcUiTextures + PC_UI_PICTURE_BASE);
    for (u32 y = 0; y < 192; y++)
        for (u32 x = 0; x < 256; x++) {
            const u16 cell = map[y / 8 * 32 + x / 8];
            const u32 column = cell & 0x400 ? 7 - x % 8 : x % 8, line = cell & 0x800 ? 7 - y % 8 : y % 8;
            const u32 color = tiles[(cell & 0x3ff) * 32 + line * 4 + column / 2] >> (column % 2 * 4) & 15;
            pixels[y * PC_UI_PICTURE_SIDE + x] = color ? colors[(cell >> 12) * 16 + color] | 0x8000 : 0;
        }
    const float height = 256 * rect.height / rect.width;
    PcUi_Quad(rect.x, rect.y, rect.width, rect.height, -0.376f, 0.6f, 0.6f, 0.6f, PcUi_PictureTexture(), 0, 0, 256, height);
}

static void DrawStatus(PcUiRect rect) {
    const PassPowerLevel *levels = GameData_GetMyPassPowerLevels(Data());
    const int white = levels->level1, black = levels->level2;
    const bool visited = EventWork_FlagGet(GameData_GetEventWork(Data()), MONOLITH_FLAG_VISITED) == TRUE;
    const u32 count = visited ? GetUnlockedPassPowerCount(wk->passPowerData, (PassPowerLevel *)levels, wk->screen.param->powerFlags) : 0;
    const PcUiMotion motion = PcUi_MotionBegin();
    DrawCard(rect);
    const float x = rect.x + PC_UI_SPACE_XL, width = rect.width - 2 * PC_UI_SPACE_XL;
    RowText(Text(TEXT_TOTAL_LEVEL, white + black, 0, 0), (PcUiRect){ x, rect.y + 24, width, 44 }, PC_UI_WHITE,
            PC_UI_TEXT_SCREEN_TITLE, 0);
    // The two levels' shares, black from the left as on the console
    const PcUiRect bar = { x, rect.y + 92, width, 24 };
    const float share = white + black ? (float)black / (white + black) : 0.5f;
    PcUi_Fill(bar.x - 2, bar.y - 2, bar.width + 4, bar.height + 4, -0.38f, PcUi_Category()->accent, 1);
    PcUi_Fill(bar.x, bar.y, bar.width, bar.height, -0.385f, PC_UI_WHITE, 1);
    const float grown = PcUi_Glide(&input, MOTION_SHARE, share, PC_UI_MOTION_VALUE) *
                        PcUi_Shown(&input, MOTION_SHARE, 0, PC_UI_MOTION_VALUE);
    PcUi_Fill(bar.x, bar.y, bar.width * grown, bar.height, -0.39f, PC_UI_CANVAS, 1);
    const PcUiRect under = { x, rect.y + 128, width, 32 };
    RowText(Text(TEXT_BLACK_LEVEL, black, 0, 0), under, PC_UI_WHITE, PC_UI_TEXT_VALUE, 0);
    RowText(Text(TEXT_WHITE_LEVEL, white, 0, 0), under, PC_UI_WHITE, PC_UI_TEXT_VALUE, 1);
    RowText(Text(TEXT_AVAILABLE_POWERS, (int)count, 0, 0), (PcUiRect){ x, rect.y + rect.height - 64, width, 40 }, PC_UI_WHITE,
            PC_UI_TEXT_VALUE, 0);
    Rise(motion, MOTION_STATUS, 0, -PC_UI_MOTION_TRAVEL, 0);
}

static u32 CurrentPower(u32 slot) {
    // The list keeps its own until it closes
    return page == PAGE_POWERS ? wk->state.equipped[slot] : getHighLinkBlockAddress(GameData_GetSaveControl(Data()))->powers[slot];
}

static void DrawCurrentPowers(PcUiRect column) {
    Heading(TEXT_CURRENT_POWERS, column.x, column.y + 4, column.x + column.width);
    const PcUiRect first = { column.x, column.y + 38, column.width, (column.height - 38 - 2 * PC_UI_SPACE_MD) / SLOTS };
    for (u32 i = 0; i < SLOTS; i++) {
        const PcUiRect card = PcUi_RowRect(first, first.height + PC_UI_SPACE_MD, i);
        const float x = card.x + PC_UI_SPACE_LG, right = card.x + card.width - PC_UI_SPACE_LG;
        const u32 power = CurrentPower(i);
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUiFrame_SubPanel(card);
        if (power >= PASS_POWER_MAX || power == PASS_POWER_NONE) {
            PcMenu_Name(font, wk->msgMonolith, TEXT_NONE, x, card.y + 14, right, PC_UI_DISABLED, PC_UI_TEXT_CARD_TITLE);
            Rise(motion, MOTION_POWER + i, i, PC_UI_MOTION_TRAVEL, 0);
            continue;
        }
        PcMenu_Name(font, wk->msgPowerNames, wk->passPowerData[power].name, x, card.y + 14, right, PC_UI_WHITE,
                    PC_UI_TEXT_CARD_TITLE);
        PcMenu_Paragraph(font, wk->msgPowerInfo, wk->passPowerData[power].info, x, card.y + 58, right,
                         card.y + card.height - 8, PC_UI_SECONDARY, PC_UI_TEXT_BODY);
        Rise(motion, MOTION_POWER + i, i, PC_UI_MOTION_TRAVEL, 0);
    }
}

static void DrawRecords(PcUiRect column) {
    FunfestSave *records = FestRecords_GetFromSave(GameData_GetSaveControl(Data()));
    const struct {
        u32 label, value;
    } rows[RECORDS] = { { TEXT_HOSTED, FestRecords_GetHosted(records) },
                        { TEXT_JOINED, FestRecords_GetJoined(records) },
                        { TEXT_COMPLETED, FestRecords_GetCompleted(records) },
                        { TEXT_MOST_PARTICIPANTS, FestRecords_GetMostParticipants(records) },
                        { TEXT_TOP_SCORES, FestRecords_GetTopScores(records) } };
    Heading(TEXT_MISSION_RECORDS, column.x, column.y + 4, column.x + column.width);
    const PcUiRect first = { column.x, column.y + 38, column.width, (column.height - 38 - (RECORDS - 1) * PC_UI_SPACE_MD) / RECORDS };
    // Asked once for all five: the counts grow together
    const float counted = PcUi_Shown(&input, MOTION_COUNT, 0, PC_UI_MOTION_VALUE);
    for (u32 i = 0; i < RECORDS; i++) {
        const PcUiRect card = PcUi_RowRect(first, first.height + PC_UI_SPACE_MD, i);
        char number[8];
        SDL_snprintf(number, sizeof(number), "%u", (u32)(rows[i].value * counted + 0.5f));
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUiFrame_SubPanel(card);
        const PcUiRect inside = { card.x + PC_UI_SPACE_LG, card.y, card.width - 2 * PC_UI_SPACE_LG, card.height };
        PcMenu_Name(font, wk->msgMonolith, rows[i].label, inside.x,
                    PcUi_RoleLineTop(font, PC_UI_TEXT_VALUE, PcUi_Style(PC_UI_TEXT_VALUE)->scale, card.y + card.height / 2),
                    inside.x + inside.width - 120, PC_UI_SECONDARY, PC_UI_TEXT_VALUE);
        const float scale = PcUi_Style(PC_UI_TEXT_HERO_VALUE)->scale;
        const float y = PcUi_RoleLineTop(font, PC_UI_TEXT_HERO_VALUE, scale, card.y + card.height / 2);
        PcUi_RightLabel(font, number, inside.x + inside.width - 120, y, inside.x + inside.width, y + 16 * scale + 1, PC_UI_WHITE,
                        PC_UI_TEXT_HERO_VALUE);
        Rise(motion, MOTION_RECORD + i, i, PC_UI_MOTION_TRAVEL, 0);
    }
}

static void DrawMenu(void) {
    static const u32 items[] = { TEXT_MISSIONS, TEXT_POWERS, TEXT_CHECK_RECORDS };
    const bool menu = page == PAGE_MENU;
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "ENTREE", menu ? "ENTRALINK" : "MISSION RECORDS", NULL, PC_UI_CATEGORY_VERSION,
                                          menu ? "Up/Down: Choose   {A}: Select   {B}: Leave" : "{B}: Back");
    PcUiFrame_Page(page, frame.right);
    DrawStatus((PcUiRect){ frame.left.x, frame.left.y, frame.left.width, 252 });
    for (int i = 0; i < 3; i++) {
        const PcUiRect rect = PcUi_RowRect((PcUiRect){ frame.left.x, frame.left.y + 266, frame.left.width, 80 }, 92, (unsigned)i);
        const bool chosen = i == menuCursor && !top.hidden, enabled = top.enabled[i];
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUi_SkinControl(PC_MENU_BUTTON, rect, chosen,
                         (PcUiAction){ menu ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, i });
        u16 text[NAME_LENGTH];
        GFL_MsgDataLoadRawStr(wk->msgMonolith, items[i], text, SDL_arraysize(text));
        RowText(text, (PcUiRect){ rect.x + PC_UI_SPACE_XL, rect.y, rect.width - 2 * PC_UI_SPACE_XL, rect.height },
                !enabled || (!menu && !chosen) ? PC_UI_DISABLED : PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE, 0);
        Rise(motion, MOTION_ITEM + i, i, -PC_UI_MOTION_TRAVEL, 0);
    }
    if (menu)
        DrawCurrentPowers(frame.right);
    else
        DrawRecords(frame.right);
}

// The rows' list: a click takes the cursor to a row, and one on the cursor's own row picks it
static PcUiRect Row(PcUiRect left, int row, int cursor, bool active) {
    const PcUiRect rect = PcUi_RowRect((PcUiRect){ left.x, left.y, left.width - 14, ROW_HEIGHT }, ROW_STRIDE, (unsigned)(row - (int)listStart));
    PcUi_SkinControl(PC_MENU_ROW, rect, row == cursor, (PcUiAction){ active ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, row });
    return rect;
}

static void DrawTrack(PcUiRect left, int count) {
    if (count <= ROWS)
        return;
    const float x = left.x + left.width - 6, length = left.height * ROWS / count;
    const float start = PcUi_Glide(&input, MOTION_TRACK + page, (float)listStart, PC_UI_MOTION_VALUE);
    PcUi_Fill(x, left.y, 6, left.height, -0.36f, PC_UI_PANEL_RAISED, 1);
    PcUi_Fill(x, left.y + (left.height - length) * start / (count - ROWS), 6, length, -0.37f, PcUi_Category()->accent, 1);
}

// What the game says and asks, as far as it has printed it
static void DrawQuestion(PcUiRect column, PrintStream *message, AppTaskMenu *menu) {
    PrintStreamNativeState stream;
    AppTaskMenuNativeState state;
    u16 text[TEXT_LENGTH];
    const bool asking = AppTaskMenu_GetNativeState(menu, &state), list = asking && state.count > 2;
    const float height = list ? ASK_BOTTOM - ASK_TOP : ASK_HEIGHT;
    const PcUiRect panel = { column.x, ASK_BOTTOM - height, column.width, height };
    const float x = panel.x + PC_UI_SPACE_LG, right = panel.x + panel.width - PC_UI_SPACE_LG;
    const PcUiMotion motion = PcUi_MotionBegin();
    PrintStream_GetNativeState(message, &stream);
    const u32 length = (u32)SDL_min(stream.cursor - stream.page, TEXT_LENGTH - 1);
    SDL_memcpy(text, stream.page, length * sizeof(u16));
    text[length] = 0xffff;
    PcUi_CutPanel(panel.x, panel.y, panel.width, panel.height, 6, PC_UI_PANEL_RAISED, 1, PcUi_Category()->accent, 2, -0.36f);
    const PcUiTextStyle *style = PcUi_Style(PC_UI_TEXT_BODY);
    PcUi_Text(font, text, x, panel.y + PC_UI_SPACE_MD, right, ASK_BOTTOM - PC_UI_SPACE_SM, PC_UI_WHITE, style->scale, style->font);
    if (!asking) {
        PcUi_Control((PcUiShape){ .rect = PcUiFrame_MenuLayout().content }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
        if (stream.state != PRINT_STREAM_RUNNING)
            PcUi_LineLabel(font, PcUi_Hint("{A}: Continue"), x, ASK_BOTTOM - 40, right, PcUi_Category()->accent, PC_UI_TEXT_BODY);
        Rise(motion, MOTION_ASKED, 0, 0, PC_UI_MOTION_TRAVEL);
        return;
    }
    // A yes and a no beside each other; the pass powers to give back under each other
    const PcUiRect foot = { x, ASK_BOTTOM - PC_UI_SPACE_LG - 44, (right - x - PC_UI_SPACE_MD) / 2, 44 };
    const PcUiRect first = { x, ASK_BOTTOM - PC_UI_SPACE_LG - state.count * 40 + 4, right - x, 36 };
    for (u32 i = 0; i < state.count; i++)
        PcUi_Button(font, state.labels[i], list ? PcUi_RowRect(first, 40, i) : PcUi_GridRect(foot, PC_UI_SPACE_MD, i, 0),
                    i == state.cursor, (PcUiAction){ state.ready ? PC_UI_ACTION_MENU : PC_UI_ACTION_NONE, (int)i });
    Rise(motion, MOTION_ASKED, 0, 0, PC_UI_MOTION_TRAVEL);
}

static void DrawPick(PcUiRect column, u32 id, bool enabled) {
    u16 text[NAME_LENGTH];
    const PcUiRect rect = { column.x, ASK_BOTTOM - BUTTON_HEIGHT, column.width, BUTTON_HEIGHT };
    GFL_MsgDataLoadRawStr(wk->msgMonolith, id, text, SDL_arraysize(text));
    PcUi_SkinControl(PC_MENU_BUTTON, rect, false, (PcUiAction){ enabled ? PC_UI_ACTION_KEY : PC_UI_ACTION_NONE, PAD_BUTTON_A });
    PcUi_BoxText(font, text, rect, PC_UI_SPACE_MD, enabled ? PC_UI_WHITE : PC_UI_DISABLED, PC_UI_TEXT_BUTTON);
}

static void DrawPowers(void) {
    char counter[16];
    SDL_snprintf(counter, sizeof(counter), "%d / %d", powers.cursor + 1, powers.count);
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "PASS POWERS", "AVAILABLE", powers.cursor < 0 ? NULL : counter, PC_UI_CATEGORY_VERSION,
                                          "Up/Down: Choose   {A}: Receive   {B}: Back");
    PcUiFrame_Page(page, frame.content);
    if (powers.cursor >= 0)
        listStart = PcUi_ListStart(listStart, (unsigned)powers.cursor, ROWS, (unsigned)powers.count);
    for (int i = (int)listStart; i < powers.count && i < (int)listStart + ROWS; i++) {
        const PassPowerData *power = &wk->passPowerData[powers.ids[i]];
        // By the row's place on the screen: a list that scrolls does not come up again
        const unsigned at = (unsigned)(i - (int)listStart);
        const PcUiMotion motion = PcUi_MotionBegin();
        const PcUiRect rect = Row(frame.left, i, powers.cursor, !powers.message);
        const u32 color = !powers.locked[i] ? PC_UI_WHITE : i == powers.cursor ? PC_UI_SECONDARY : PC_UI_DISABLED;
        char price[8];
        u16 name[NAME_LENGTH];
        GFL_MsgDataLoadRawStr(wk->msgPowerNames, power->name, name, SDL_arraysize(name));
        RowText(name, (PcUiRect){ rect.x + PC_UI_SPACE_LG, rect.y, rect.width - 130, rect.height }, color, PC_UI_TEXT_BUTTON, 0);
        SDL_snprintf(price, sizeof(price), "%u", power->unk02);
        // The orb is small in its picture
        PcUi_ItemIcon(ITEM_PASS_ORB, 0, rect.x + rect.width - 104, rect.y + rect.height / 2 - 24, 64);
        PcUi_RightLabel(font, price, rect.x + rect.width - 60,
                        PcUi_RoleLineTop(font, PC_UI_TEXT_BUTTON, PcUi_Style(PC_UI_TEXT_BUTTON)->scale, rect.y + rect.height / 2),
                        rect.x + rect.width - PC_UI_SPACE_LG, rect.y + rect.height, color, PC_UI_TEXT_BUTTON);
        Rise(motion, MOTION_ROW + page * ROWS + at, at, -PC_UI_MOTION_TRAVEL, 0);
    }
    DrawTrack(frame.left, powers.count);

    const PcUiRect right = frame.right, info = { right.x, right.y, right.width, ASK_TOP - PC_UI_SPACE_MD - right.y };
    const float x = info.x + PC_UI_SPACE_LG, edge = info.x + info.width - PC_UI_SPACE_LG;
    bool current = false;
    DrawCard(info);
    if (powers.cursor >= 0) {
        const u32 id = powers.ids[powers.cursor];
        const PassPowerData *power = &wk->passPowerData[id];
        const PassPowerLevel *levels = GameData_GetMyPassPowerLevels(Data());
        for (u32 i = 0; i < SLOTS; i++)
            current |= CurrentPower(i) == id;
        const PcUiMotion motion = PcUi_MotionBegin();
        PcMenu_Name(font, wk->msgPowerNames, power->name, x, info.y + 14, edge, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
        PcUi_Fill(x, info.y + 56, edge - x, 1, -0.38f, PC_UI_DIVIDER, 1);
        if (!powers.locked[powers.cursor] || current) {
            u16 text[TEXT_LENGTH];
            GFL_MsgDataLoadRawStr(wk->msgPowerInfo, power->info, text, SDL_arraysize(text));
            Lines(text, x, info.y + 68, edge, info.y + info.height - 50);
            RowText(Text(TEXT_ORBS_NEEDED, power->unk02, 0, 0), (PcUiRect){ x, info.y + info.height - 50, edge - x, 36 },
                    PcUi_Category()->pale, PC_UI_TEXT_BUTTON, 1);
        } else {
            const bool white = power->level1 > levels->level1;
            Lines(Text(white ? TEXT_WHITE_NEEDED : TEXT_BLACK_NEEDED, white ? power->level1 : power->level2, levels->level1, levels->level2),
                  x, info.y + 68, edge, info.y + info.height - 12);
        }
        Rise(motion, MOTION_ABOUT + (id << 16), 0, 0, 0);
    }
    // The three in use, shorter while something is asked, and gone while the question lists them itself
    AppTaskMenuNativeState menu;
    const bool list = AppTaskMenu_GetNativeState(powers.menu, &menu) && menu.count > 2;
    const float bottom = ASK_BOTTOM - (powers.message ? ASK_HEIGHT : BUTTON_HEIGHT) - PC_UI_SPACE_MD;
    const PcUiRect slots = { right.x, ASK_TOP, right.width, bottom - ASK_TOP };
    if (!list) {
        const float top = powers.message ? 7 : 52, height = (slots.height - top - 6) / SLOTS;
        PcUiFrame_SubPanel(slots);
        Heading(TEXT_CURRENT_POWERS, x, slots.y + 14, edge);
        for (u32 i = 0; i < SLOTS; i++) {
            const u32 id = CurrentPower(i);
            const PcUiRect line = PcUi_RowRect((PcUiRect){ x, slots.y + top, edge - x, height }, height, i);
            u16 name[NAME_LENGTH];
            const bool empty = id >= PASS_POWER_MAX || id == PASS_POWER_NONE;
            if (!powers.message)
                PcUi_Fill(line.x, line.y, line.width, 1, -0.38f, PC_UI_DIVIDER, 1);
            // A power just received is lit
            const float lit = PcUi_Changed(&input, MOTION_SLOT + i, id, PC_UI_MOTION_FLASH);
            if (lit > 0)
                PcUi_Fill(line.x, line.y, line.width, line.height, -0.381f, PcUi_Category()->accent, 0.45f * lit);
            if (empty)
                GFL_MsgDataLoadRawStr(wk->msgMonolith, TEXT_NONE, name, SDL_arraysize(name));
            else
                GFL_MsgDataLoadRawStr(wk->msgPowerNames, wk->passPowerData[id].name, name, SDL_arraysize(name));
            RowText(name, line, empty ? PC_UI_DISABLED : PC_UI_WHITE, PC_UI_TEXT_BUTTON, powers.message ? 1 : 0);
        }
    }
    if (powers.message) {
        DrawQuestion(right, powers.message, powers.menu);
        return;
    }
    DrawPick(right, TEXT_RECEIVE, powers.cursor >= 0 && !powers.locked[powers.cursor]);
}

static void DrawStars(u32 count, float right, float centerY) {
    for (u32 i = 0; i < count; i++)
        PcUi_BoxLabel(font, "★", (PcUiRect){ right - 24 * (count - i), centerY - 16, 24, 32 }, 0, PC_UI_WARNING, PC_UI_TEXT_BUTTON);
}

static void DrawMissions(void) {
    char counter[16], number[16];
    SDL_snprintf(counter, sizeof(counter), "%d / %d", missions.cursor + 1, missions.count);
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "FUNFEST MISSIONS", "AVAILABLE", missions.cursor < 0 ? NULL : counter, PC_UI_CATEGORY_VERSION,
                                          missions.levelCount > 1 && !missions.cheat
                                              ? "Up/Down: Choose   Left/Right: Level   {A}: Begin   {B}: Back"
                                              : "Up/Down: Choose   {A}: Begin   {B}: Back");
    PcUiFrame_Page(page, frame.content);
    if (missions.cursor >= 0)
        listStart = PcUi_ListStart(listStart, (unsigned)missions.cursor, ROWS, (unsigned)missions.count);
    for (int i = (int)listStart; i < missions.count && i < (int)listStart + ROWS; i++) {
        const unsigned at = (unsigned)(i - (int)listStart);
        const PcUiMotion motion = PcUi_MotionBegin();
        const PcUiRect rect = Row(frame.left, i, missions.cursor, !missions.message);
        RowText(i == mission.row ? mission.name : missionNames[i],
                (PcUiRect){ rect.x + PC_UI_SPACE_LG, rect.y, rect.width - 172, rect.height }, PC_UI_WHITE, PC_UI_TEXT_BUTTON, 0);
        DrawStars(SDL_min(missions.clearedLevels[i], 3), rect.x + rect.width - PC_UI_SPACE_MD, rect.y + rect.height / 2);
        if (missions.isNew[i]) {
            const PcUiRect tag = { rect.x + rect.width - 146, rect.y + 9, 54, 26 };
            PcUi_CutPanel(tag.x, tag.y, tag.width, tag.height, 6, PC_UI_PANEL, 1, PC_UI_SUCCESS, 1, -0.43f);
            PcUi_BoxLabel(font, "NEW", tag, 4, PC_UI_SUCCESS, PC_UI_TEXT_LABEL);
        }
        Rise(motion, MOTION_ROW + page * ROWS + at, at, -PC_UI_MOTION_TRAVEL, 0);
    }
    DrawTrack(frame.left, missions.count);

    const PcUiRect right = frame.right, info = { right.x, right.y, right.width, ASK_TOP - PC_UI_SPACE_MD - right.y };
    const float x = info.x + PC_UI_SPACE_LG, edge = info.x + info.width - PC_UI_SPACE_LG;
    const bool chosen = missions.cursor >= 0;
    DrawCard(info);
    // What is said of a mission and its numbers fade over as another is taken, or another level of it
    const unsigned about = MOTION_ABOUT + ((unsigned)(missions.cursor * (SECRET_LEVEL + 1) + mission.level) << 16);
    PcUiMotion motion = PcUi_MotionBegin();
    if (chosen) {
        PcUi_LineText(font, mission.name, x, info.y + 14, edge, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
        PcUi_Fill(x, info.y + 56, edge - x, 1, -0.38f, PC_UI_DIVIDER, 1);
        Lines(mission.description, x, info.y + 68, edge, info.y + info.height - 12);
        Rise(motion, about, 0, 0, 0);
    }
    // The levels open for it; the secret code's stands alone
    const int count = missions.cheat ? 1 : missions.levelCount;
    for (int i = 0; chosen && i < count; i++) {
        const int level = missions.cheat ? SECRET_LEVEL : i;
        const PcUiRect tab = PcUi_TabRect((PcUiRect){ right.x, ASK_TOP, right.width, 0 }, 3, (unsigned)i);
        SDL_snprintf(number, sizeof(number), "Lv. %d", level + 1);
        PcUi_Tab(font, number, tab, level == mission.level, (PcUiAction){ missions.message ? PC_UI_ACTION_NONE : PC_UI_ACTION_TAB, level });
    }
    const PcUiRect stats = { right.x, ASK_TOP + 44, right.width,
                             ASK_BOTTOM - (missions.message ? ASK_HEIGHT : BUTTON_HEIGHT) - PC_UI_SPACE_SM - ASK_TOP - 44 };
    PcUiFrame_SubPanel(stats);
    if (chosen) {
        motion = PcUi_MotionBegin();
        const PcUiRect first = { x, stats.y + 3, edge - x, missions.message ? 30 : 35 };
        FunfestSave *records = FestRecords_GetFromSave(GameData_GetSaveControl(Data()));
        const u8 id = missions.ids[missions.cursor];
        const u32 best = FestRecords_GetMissionBest(records, id);
        const u32 seconds = mission.seconds % 60;
        StatRow(TEXT_TIME_LIMIT, Text(seconds ? TEXT_MINUTES_SECONDS : TEXT_MINUTES, (int)mission.seconds / 60, (int)seconds, 0), NULL, first);
        SDL_snprintf(number, sizeof(number), "%u", mission.target);
        StatRow(TEXT_TARGET, NULL, number, PcUi_RowRect(first, first.height, 1));
        if (!missions.message) {
            const PcUiRect heading = PcUi_RowRect(first, first.height, 2);
            PcUi_Fill(heading.x, heading.y + 2, heading.width, 1, -0.38f, PC_UI_DIVIDER, 1);
            Heading(TEXT_BEST_RECORDS, heading.x, heading.y + 8, edge);
            SDL_snprintf(number, sizeof(number), best ? "%u" : "–", FestRecords_GetMissionCount(records, id));
            StatRow(TEXT_TOTAL, NULL, number, PcUi_RowRect(first, first.height, 3));
            SDL_snprintf(number, sizeof(number), best ? "%u" : "–", best);
            StatRow(TEXT_SCORE, NULL, number, PcUi_RowRect(first, first.height, 4));
        }
        // A part of its own: two pieces of one tick do not share a track
        Rise(motion, about + 1, 0, 0, 0);
    }
    if (missions.message) {
        DrawQuestion(right, missions.message, missions.menu);
        return;
    }
    DrawPick(right, TEXT_BEGIN, chosen);
}

static bool Draw(void) {
    Sync();
    PcUi_BeginControls(input.owner, input.phase);
    if (page == PAGE_MISSIONS)
        DrawMissions();
    else if (page == PAGE_POWERS)
        DrawPowers();
    else
        DrawMenu();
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
    AppTaskMenuNativeState menu;
    const bool asking = AppTaskMenu_GetNativeState(page == PAGE_MISSIONS ? missions.menu : powers.menu, &menu);
    // A yes and a no stand beside each other here
    if (asking && menu.count == 2 && (keys & (PAD_KEY_LEFT | PAD_KEY_RIGHT)))
        keys = (keys & ~(PAD_KEY_LEFT | PAD_KEY_RIGHT)) | (keys & PAD_KEY_LEFT ? PAD_KEY_UP : PAD_KEY_DOWN);
    const int cursor = asking ? (int)menu.cursor : page == PAGE_MISSIONS ? missions.cursor : page == PAGE_POWERS ? powers.cursor : menuCursor;
    if (action.kind == PC_UI_ACTION_ROW || action.kind == PC_UI_ACTION_MENU) {
        rowWalk = (PcUiWalk){ .target = action.value };
        pick = action.kind == PC_UI_ACTION_MENU || page == PAGE_MENU || action.value == cursor;
    } else if (action.kind == PC_UI_ACTION_TAB && !missions.cheat) {
        levelWalk = (PcUiWalk){ .target = action.value };
    }
    if (rowWalk.target == cursor && !pick)
        rowWalk.target = -1;
    if (levelWalk.target == missions.level)
        levelWalk.target = -1;
    // The menu's first key after a touch only shows its cursor
    if (rowWalk.target >= 0 && page == PAGE_MENU && top.hidden)
        return PAD_BUTTON_L;
    keys = PcUiWalk_Keys(&rowWalk, cursor, keys, PAD_KEY_UP, PAD_KEY_DOWN);
    keys = PcUiWalk_Keys(&levelWalk, missions.level, keys, PAD_KEY_LEFT, PAD_KEY_RIGHT);
    if (keys)
        GCTX_HIDSetUsingTouch(FALSE);
    return keys;
}

const PcScreen PcScreenMonolith = { .owner = Owner, .reset = Reset, .draw = Draw, .filter = Filter, .event = Event };
