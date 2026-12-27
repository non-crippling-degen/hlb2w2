// The Medal Box, and the medal another trainer shows. The game's two screens are one here: the medals at the left as
// the game's lower screen has them, five with their names or five columns of five, and at the right the medal in hand,
// the rank and how many of each kind there are. The cursor, the orders and the messages stay the game's.
#include "screens.h"
#include "../boot.h"
#include "../dialogue_text.h"
#include "../dialogue_window.h"
#include "../medal_view.h"
#include "../menu_apps.h"
#include "../ui_frame.h"
#include "../ui_motion.h"
#include "app/medal_info_viewer.h"
#include "app/medalbox.h"
#include "constants/text_banks.h"
#include "gfl/key.h"
#include "gfl/str.h"
#include "gfl/touchpanel.h"
#include "gfl/ui.h"
#include "text/system/title_10.h"

// The places on the console's lower screen that the game takes touches at
enum {
    TOUCH_BUTTONS = 180,
    TOUCH_SLIDER = 60,
    TOUCH_SLIDER_WIDTH = 112,
};
enum { ACTION_MEDAL = 1, ACTION_FAVORITE = 100, ACTION_LEFT = 200, ACTION_RIGHT, ACTION_SLIDER };
enum { SHEET_COLUMNS = 5 };
static PcUiInput input;
static Font *font;
static PcUiRect track;
static bool sliding;
static int slideColumn = -1, columnCount;

// What moves, by piece
enum {
    MOTION_NAME = 0x100, MOTION_TILE = 0x200, MOTION_KNOB = 0x300, MOTION_DETAIL = 0x400, MOTION_RANK = 0x500,
    MOTION_ORDERS = 0x600, MOTION_WORDS = 0x700, MOTION_VIEWED = 0x800, MOTION_TRAINER = 0x900, MOTION_COUNT = 0xa00
};

// What is drawn since from comes up out of x and y, after the pieces before it
static void Rise(PcUiMotion from, unsigned part, unsigned order, float x, float y) {
    const float shown = PcUi_Shown(&input, part, SDL_min(order, 8u) * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
    PcUi_MotionEnd(from, (1 - shown) * x, (1 - shown) * y, shown);
}

// The pictures, five to a row of the screen's own picture page
static void LoadSheet(void) {
    u16 *page = (u16 *)(PcUiTextures + PC_UI_PICTURE_BASE);
    SDL_memset(page, 0, PC_UI_PICTURE_SIDE * PC_UI_PICTURE_SIDE * sizeof(u16));
    for (u32 i = 0; i < PC_MEDAL_PICTURES; i++)
        PcMedal_CopyPicture(i, page + i / SHEET_COLUMNS * PC_MEDAL_HEIGHT * PC_UI_PICTURE_SIDE + i % SHEET_COLUMNS * PC_MEDAL_WIDTH,
                            PC_UI_PICTURE_SIDE);
}

static void Picture(u32 picture, float x, float y, float scale, float tint) {
    PcUi_Quad(x, y, PC_MEDAL_WIDTH * scale, PC_MEDAL_HEIGHT * scale, -0.45f, tint, tint, tint, PcUi_PictureTexture(),
              picture % SHEET_COLUMNS * PC_MEDAL_WIDTH, picture / SHEET_COLUMNS * PC_MEDAL_HEIGHT, PC_MEDAL_WIDTH, PC_MEDAL_HEIGHT);
}

static const MedalBoxEntry *Entry(const MedalBoxDataSys *data, u32 index) {
    return index < MEDAL_COUNT && data->order[index] != 0xff ? &data->entries[data->order[index]] : NULL;
}

static u32 EntryPicture(const MedalBoxEntry *entry) {
    return entry->status == MEDAL_STATUS_OBTAINED ? PcMedal_Picture(entry->id) : PcMedal_HintPicture();
}

static PcUiAction Custom(bool ready, int value) {
    return (PcUiAction){ ready ? PC_UI_ACTION_CUSTOM : PC_UI_ACTION_NONE, value };
}

// The game's five medals with their names, and the mark that makes one the favorite
static void Names(const MedalBoxNativeState *state, PcUiRect area) {
    enum { ROW = 74, STAR = 56 };
    for (u32 i = 0; i < MEDALBOX_COLUMN_SIZE; i++) {
        const u32 index = state->column * MEDALBOX_COLUMN_SIZE + i;
        const MedalBoxEntry *entry = Entry(state->data, index);
        const PcUiRect row = { area.x, area.y + i * (ROW + PC_UI_SPACE_SM), area.width - STAR - PC_UI_SPACE_SM, ROW };
        const PcUiRect star = { area.x + area.width - STAR, row.y, STAR, ROW };
        // By the place on the screen, in this order of the medals: another column does not come up again
        const unsigned part = MOTION_NAME + i + (state->data->sort << 16);
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUi_SkinControl(PC_MENU_LIGHT_ROW, row, state->cursor == i, Custom(state->ready, ACTION_MEDAL + i));
        if (!entry) {
            Rise(motion, part, i, -PC_UI_MOTION_TRAVEL, 0);
            continue;
        }
        const bool received = entry->status == MEDAL_STATUS_OBTAINED;
        char text[64];
        Picture(EntryPicture(entry), row.x + PC_UI_SPACE_SM, row.y + (ROW - 2 * PC_MEDAL_HEIGHT) / 2, 2, 1);
        SDL_snprintf(text, sizeof(text), "%03u", index + 1);
        PcUi_LineLabel(font, text, row.x + 116, row.y + 14, row.x + 160, PC_UI_SECONDARY, PC_UI_TEXT_CAPTION);
        PcMenu_Name(font, state->names, received ? entry->id : PC_MEDAL_NAME_HINT, row.x + 164, row.y + 11,
                    row.x + row.width - 60, PC_UI_WHITE, PC_UI_TEXT_VALUE);
        if (entry->special && MedalBox_IsMedalSpecial(state->box, entry->id))
            PcUi_RightLabel(font, "NEW", row.x + row.width - 58, row.y + 14, row.x + row.width - PC_UI_SPACE_MD,
                            row.y + 34, PC_UI_WARNING, PC_UI_TEXT_CAPTION);
        SDL_snprintf(text, sizeof(text), "%s  ·  %u/%u/20%02u", received ? PcMedalKindNames[PcMedal_Kind(entry->id)] : "HINT",
                     entry->month, entry->day, entry->year);
        PcUi_LineLabel(font, text, row.x + 164, row.y + 42, row.x + row.width - PC_UI_SPACE_MD, PC_UI_SECONDARY, PC_UI_TEXT_CAPTION);
        const bool favorite = state->data->favoriteMedal == entry->id;
        PcUi_SkinControl(PC_MENU_LIGHT_ROW, star, favorite, Custom(state->ready, ACTION_FAVORITE + i));
        PcUi_BoxLabel(font, "★", star, 0, favorite ? PC_UI_WARNING : received ? PC_UI_MUTED : PC_UI_PANEL_LINE, PC_UI_TEXT_CARD_TITLE);
        Rise(motion, part, i, -PC_UI_MOTION_TRAVEL, 0);
    }
}

// Five columns: the cursor's three, and one at each side that a click brings in
static void Columns(const MedalBoxNativeState *state, PcUiRect area) {
    enum { WIDTH = 112, HEIGHT = 74 };
    for (u32 column = 0; column < 5; column++) {
        const bool side = column == 0 || column == 4;
        const u32 shown = (state->column + column + columnCount - 1) % columnCount;
        for (u32 i = 0; i < MEDALBOX_COLUMN_SIZE; i++) {
            const u32 index = shown * MEDALBOX_COLUMN_SIZE + i, place = (column - 1) * MEDALBOX_COLUMN_SIZE + i;
            const MedalBoxEntry *entry = Entry(state->data, index);
            const PcUiRect tile = { area.x + column * (WIDTH + PC_UI_SPACE_SM), area.y + i * (HEIGHT + PC_UI_SPACE_SM), WIDTH, HEIGHT };
            const unsigned part = MOTION_TILE + column * MEDALBOX_COLUMN_SIZE + i + (state->data->sort << 16);
            const PcUiMotion motion = PcUi_MotionBegin();
            PcUi_SkinControl(PC_MENU_LIGHT_ROW, tile, !side && state->cursor == place,
                             Custom(state->ready, !side ? (int)(ACTION_MEDAL + place) : column ? ACTION_RIGHT : ACTION_LEFT));
            if (!entry) {
                Rise(motion, part, column + i, 0, PC_UI_MOTION_TRAVEL);
                continue;
            }
            char text[8];
            SDL_snprintf(text, sizeof(text), "%03u", index + 1);
            Picture(EntryPicture(entry), tile.x + WIDTH - 2 * PC_MEDAL_WIDTH + 6, tile.y + (HEIGHT - 2 * PC_MEDAL_HEIGHT) / 2, 2,
                    side ? 0.35f : 1);
            PcUi_LineLabel(font, text, tile.x + PC_UI_SPACE_SM, tile.y + 4, tile.x + 48, side ? PC_UI_DISABLED : PC_UI_SECONDARY,
                           PC_UI_TEXT_KEY_HINT);
            if (state->data->favoriteMedal == entry->id)
                PcUi_LineLabel(font, "★", tile.x + WIDTH - 24, tile.y + 4, tile.x + WIDTH - 4, PC_UI_WARNING, PC_UI_TEXT_CAPTION);
            else if (entry->special && MedalBox_IsMedalSpecial(state->box, entry->id))
                PcUi_Fill(tile.x + WIDTH - 14, tile.y + 8, 6, 6, -0.46f, PC_UI_WARNING, 1);
            Rise(motion, part, column + i, 0, PC_UI_MOTION_TRAVEL);
        }
    }
}

static void Medals(const MedalBoxNativeState *state, PcUiRect panel) {
    static const char *const orders[] = { "OLDEST FIRST", "NEWEST FIRST", "MEDALS ONLY", "HINT MEDALS ONLY", "BY NAME", "BY TYPE" };
    const PcUiRect inner = PcUi_InsetRect(panel, PC_UI_SPACE_LG);
    const float right = inner.x + inner.width, foot = inner.y + inner.height - 36;
    PcUiFrame_SubPanel(panel);
    PcUi_LineLabel(font, orders[state->data->sort], inner.x, inner.y + 6, right - 220, PcUi_Category()->accent, PC_UI_TEXT_SECTION);
    PcUi_CenteredButtonLabel(font, "VIEW AND ORDER", (PcUiRect){ right - 208, inner.y, 208, 36 }, false, state->ready,
                             (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_START });
    const PcUiRect area = { inner.x, inner.y + 48, inner.width, 402 };
    PcUiFrame_Page(state->data->sort * 2 + state->columns, area);
    if (state->columns)
        Columns(state, area);
    else
        Names(state, area);
    // The way through the box: a step at each end, and the slider between them
    PcUi_CenteredButtonLabel(font, "<", (PcUiRect){ inner.x, foot, 48, 36 }, false, state->ready, Custom(true, ACTION_LEFT));
    PcUi_CenteredButtonLabel(font, ">", (PcUiRect){ right - 48, foot, 48, 36 }, false, state->ready, Custom(true, ACTION_RIGHT));
    track = (PcUiRect){ inner.x + 56, foot, inner.width - 112, 36 };
    const float knob = SDL_max(track.width / columnCount, 24), step = columnCount > 1 ? (track.width - knob) / (columnCount - 1) : 0;
    PcUi_Control((PcUiShape){ .rect = track }, Custom(state->ready || state->sliding, ACTION_SLIDER));
    PcUi_CutPanel(track.x, foot + 14, track.width, 8, 0, PC_UI_PANEL, 1, PC_UI_PANEL_LINE, 1, -0.4f);
    const float at = PcUi_Glide(&input, MOTION_KNOB, state->column * step, PC_UI_MOTION_VALUE);
    PcUi_CutPanel(track.x + at, foot + 8, knob, 20, 0, PcUi_Category()->accent, 1, PcUi_Category()->pale, 1, -0.42f);
}

static void Details(const MedalBoxNativeState *state, PcUiRect panel) {
    const PcUiRect inner = PcUi_InsetRect(panel, PC_UI_SPACE_LG);
    const float right = inner.x + inner.width, text = inner.x + 3 * PC_MEDAL_WIDTH + PC_UI_SPACE_LG;
    const u32 index = state->column * MEDALBOX_COLUMN_SIZE + state->cursor;
    const MedalBoxEntry *entry = Entry(state->data, index);
    // Another medal's details fade over
    const unsigned part = MOTION_DETAIL + ((index + state->data->sort * MEDAL_COUNT) << 16);
    PcUiFrame_SubPanel(panel);
    const PcUiMotion motion = PcUi_MotionBegin();
    if (!entry) {
        PcUi_LineCenteredLabel(font, "No medal here", inner.x, inner.y + 130, right, PC_UI_MUTED, PC_UI_TEXT_BODY);
        Rise(motion, part, 0, 0, 0);
        return;
    }
    const bool received = entry->status == MEDAL_STATUS_OBTAINED, favorite = state->data->favoriteMedal == entry->id;
    char date[48];
    Picture(EntryPicture(entry), inner.x, inner.y, 3, 1);
    PcUi_LineLabel(font, received ? PcMedalKindNames[PcMedal_Kind(entry->id)] : "HINT MEDAL", text, inner.y + 2, right,
                   PcUi_Category()->accent, PC_UI_TEXT_STAT_LABEL);
    PcMenu_Name(font, state->names, received ? entry->id : PC_MEDAL_NAME_HINT, text, inner.y + 28, right, PC_UI_WHITE,
                PC_UI_TEXT_CARD_TITLE);
    SDL_snprintf(date, sizeof(date), "%s %u/%u/20%02u", received ? "Obtained" : "Received", entry->month, entry->day, entry->year);
    PcUi_LineLabel(font, date, text, inner.y + 66, right, PC_UI_MUTED, PC_UI_TEXT_STAT_VALUE);
    PcMenu_Paragraph(font, received ? state->descriptions : state->hints, entry->id, inner.x, inner.y + 116, right, inner.y + 250,
                     PC_UI_WHITE, PC_UI_TEXT_BODY);
    if (received)
        PcUi_CenteredButtonLabel(font, favorite ? "★ FAVORITE MEDAL — REMOVE" : "★ MAKE IT THE FAVORITE",
                                 (PcUiRect){ inner.x, inner.y + inner.height - 36, inner.width, 36 }, false, state->ready,
                                 (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
    Rise(motion, part, 0, 0, 0);
}

// The rank with the way to the next, and the medals received of each kind
static void Rally(const MedalBoxNativeState *state, PcUiRect panel) {
    const PcUiRect inner = PcUi_InsetRect(panel, PC_UI_SPACE_LG);
    const float right = inner.x + inner.width;
    const u32 rank = MedalBox_GetRank(state->box), received = MedalBox_GetObtainedCount(state->box, FALSE);
    char text[64];
    u16 name[32];
    // The meter and the counts grow as the panel comes up
    const float grown = PcUi_Shown(&input, MOTION_COUNT, 0, PC_UI_MOTION_VALUE);
    PcUiFrame_SubPanel(panel);
    PcMedal_Text(TEXT_BANK_MEDAL_RANKS, rank, name, SDL_arraysize(name));
    PcUi_LineText(font, name, inner.x, inner.y, inner.x + 160, PcUi_Category()->accent, PC_UI_TEXT_SECTION);
    PcUi_LineLabel(font, "Rank", inner.x + PcUi_RoleTextWidth(font, name, PC_UI_TEXT_SECTION) + PC_UI_SPACE_SM, inner.y, inner.x + 240,
                   PcUi_Category()->accent, PC_UI_TEXT_SECTION);
    const u32 goal = rank == MEDAL_RANK_MAX ? MEDAL_COUNT : MedalBox_GetNextRankRequirement(state->box) + 1;
    SDL_snprintf(text, sizeof(text), rank == MEDAL_RANK_MAX ? "%u of %u medals" : "%u of %u to the next", received, goal);
    PcUi_RightLabel(font, text, inner.x + 240, inner.y + 2, right, inner.y + 26, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
    PcUi_CutPanel(inner.x, inner.y + 36, inner.width, 12, 0, PC_UI_PANEL, 1, PC_UI_PANEL_LINE, 1, -0.4f);
    const float share = PcUi_Glide(&input, MOTION_RANK, (float)SDL_min(received, goal) / goal, PC_UI_MOTION_VALUE) * grown;
    PcUi_Fill(inner.x + 2, inner.y + 38, (inner.width - 4) * share, 8, -0.42f, PcUi_Category()->accent, 1);
    const float half = (inner.width - PC_UI_SPACE_XL) / 2;
    for (u32 i = 0; i <= PC_MEDAL_KINDS; i++) {
        const float x = inner.x + i % 2 * (half + PC_UI_SPACE_XL), y = inner.y + 64 + i / 2 * 32;
        const bool all = i == PC_MEDAL_KINDS;
        const u32 count = all ? received : PcMedal_KindReceived(state->box, i);
        SDL_snprintf(text, sizeof(text), "%u / %u", (u32)(count * grown + 0.5f), all ? MEDAL_COUNT : PcMedal_KindCount(i));
        PcUi_LineLabel(font, all ? "ALL MEDALS" : PcMedalKindNames[i], x, y + 2, x + half - 90, PC_UI_MUTED, PC_UI_TEXT_CAPTION);
        PcUi_RightLabel(font, text, x + half - 90, y, x + half, y + 24, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
    }
}

static void Orders(const MedalBoxNativeState *state, PcUiRect panel) {
    const PcUiRect inner = PcUi_InsetRect(panel, PC_UI_SPACE_LG);
    static u32 start;
    const PcUiMotion motion = PcUi_MotionBegin();
    PcUiFrame_SubPanel(panel);
    PcUi_LineLabel(font, "VIEW AND ORDER", inner.x, inner.y, inner.x + inner.width, PcUi_Category()->accent, PC_UI_TEXT_SECTION);
    PcMenu_Paragraph(font, state->messages, Title10_Text_HowShouldMedalsDisplayed, inner.x, inner.y + 36, inner.x + inner.width,
                     inner.y + 90, PC_UI_WHITE, PC_UI_TEXT_BODY);
    PcMenu_Actions(font, state->menu, &start, (PcUiRect){ inner.x, inner.y + 104, inner.width, 44 }, APP_TASKMENU_ITEM_MAX);
    Rise(motion, MOTION_ORDERS, 0, PC_UI_MOTION_TRAVEL, 0);
}

// What the game says over the box, as far as it has printed it
static void Message(PrintStream *stream) {
    PrintStreamNativeState printed;
    u16 words[256];
    u8 tint[256];
    PrintStream_GetNativeState(stream, &printed);
    const u32 length = PcDialogue_Words(printed.page, printed.cursor, words, tint, SDL_arraysize(words) - 1);
    words[length] = 0xffff;
    const PcUiModalSpec spec = { .title = "MEDAL BOX", .lines = { "", "", "" }, .lineCount = 3, .answers = { "CONTINUE" },
                                 .actions = { { PC_UI_ACTION_KEY, PAD_BUTTON_A } }, .answerCount = 1, .chosen = 0, .depth = -0.65f };
    const PcUiModal modal = PcUi_ModalLayout(0, 3, 1);
    PcUi_Fill(0, 0, PC_UI_WIDTH, PC_UI_FOOTER_BAR_TOP, -0.63f, PC_UI_CANVAS, 0.5f);
    PcUi_FrontText(true);
    PcUi_Modal(font, &spec);
    // The words rise with their window, by the window's own time
    const float shown = PcUi_Shown(&input, MOTION_WORDS, 0, PC_UI_MOTION_MODAL);
    const PcUiMotion motion = PcUi_MotionBegin();
    PcUi_RoleParagraph(font, words, modal.lines[0].x, modal.lines[0].y, modal.lines[0].x + modal.lines[0].width,
                       modal.lines[2].y + modal.lines[2].height, PC_UI_WHITE, PC_UI_TEXT_BODY);
    PcUi_MotionEnd(motion, 0, (1 - shown) * PC_UI_MOTION_TRAVEL, 1);
}

static void DrawBox(const MedalBoxNativeState *state) {
    const u32 received = MedalBox_GetObtainedCount(state->box, FALSE);
    char counter[64];
    font = state->font;
    columnCount = state->data->columnCount;
    SDL_snprintf(counter, sizeof(counter), "%u MEDALS   %u HINTS", received, MedalBox_GetObtainedCount(state->box, TRUE) - received);
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "MEDAL BOX", state->columns ? "BROWSER" : "COLUMNS", counter, PC_UI_CATEGORY_BAG,
                                          state->menu ? "Up/Down: Choose   {A}: Select   {B}: Back"
                                                      : "Arrows: Browse   {L}/{R}: Skip   {A}: Favorite   {START}: View and order   {B}: Back   {X}: Close");
    LoadSheet();
    Medals(state, frame.left);
    if (state->menu) {
        Orders(state, frame.right);
    } else {
        PcUiRect upper = frame.right, lower = frame.right;
        upper.height = 332;
        lower.y += upper.height + PC_UI_SPACE_SM;
        lower.height -= upper.height + PC_UI_SPACE_SM;
        Details(state, upper);
        Rally(state, lower);
    }
    if (state->stream)
        Message(state->stream);
}

// The medal a trainer shows: from the Trainer Card, a visitor of Join Avenue or the log of the trainers met
static void DrawViewer(const MedalInfoViewerNativeState *state) {
    const MedalInfoEntry *entry = &state->param->entries[state->index];
    const bool list = state->param->mode == MEDAL_INFO_VIEWER_MODE_LIST, has = entry->medal < MEDAL_INFO_NO_MEDAL;
    char counter[32] = "", text[64];
    u16 words[256];
    font = state->font;
    if (list)
        SDL_snprintf(counter, sizeof(counter), "%u / %u", state->index + 1, state->param->count);
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "MEDAL RALLY", "FAVORITE MEDAL", counter, PC_UI_CATEGORY_TRAINER,
                                          list ? "Up/Down: Trainers   {B}: Back"
                                          : state->param->mode == MEDAL_INFO_VIEWER_MODE_BACK_OR_FIELD ? "{B}: Back   {X}: Close"
                                                                                                       : "{B}: Back");
    LoadSheet();
    PcUiFrame_SubPanel(frame.left);
    PcUiFrame_SubPanel(frame.right);
    const PcUiRect left = PcUi_InsetRect(frame.left, PC_UI_SPACE_LG), right = PcUi_InsetRect(frame.right, PC_UI_SPACE_LG);
    const float edge = left.x + left.width, end = right.x + right.width;
    // Another trainer's medal and name come up anew
    PcUiMotion motion = PcUi_MotionBegin();
    if (has) {
        Picture(PcMedal_Picture(entry->medal), left.x + (left.width - 6 * PC_MEDAL_WIDTH) / 2, left.y + 24, 6, 1);
        PcMedal_Text(TEXT_BANK_MEDAL_NAMES, entry->medal, words, SDL_arraysize(words));
        PcUi_BoxText(font, words, (PcUiRect){ left.x, left.y + 240, left.width, 40 }, 0, PC_UI_WHITE, PC_UI_TEXT_HERO_VALUE);
        PcUi_LineCenteredLabel(font, PcMedalKindNames[PcMedal_Kind(entry->medal)], left.x, left.y + 290, edge, PcUi_Category()->accent,
                               PC_UI_TEXT_STAT_LABEL);
        PcMedal_Text(TEXT_BANK_TITLE_11, entry->medal, words, SDL_arraysize(words));
        PcUi_RoleParagraph(font, words, left.x + 32, left.y + 340, edge - 32, left.y + 450, PC_UI_WHITE, PC_UI_TEXT_BODY);
        if (entry->month) {
            SDL_snprintf(text, sizeof(text), "Received %u/%u/20%02u", entry->month, entry->day, entry->year);
            PcUi_LineCenteredLabel(font, text, left.x, left.y + 460, edge, PC_UI_MUTED, PC_UI_TEXT_STAT_VALUE);
        }
    } else {
        PcUi_LineCenteredLabel(font, "No favorite medal", left.x, left.y + 230, edge, PC_UI_MUTED, PC_UI_TEXT_VALUE);
    }
    Rise(motion, MOTION_VIEWED + (state->index << 16), 0, 0, PC_UI_MOTION_TRAVEL);
    motion = PcUi_MotionBegin();
    PcUi_BoxText(font, GFL_StrBufGetStringPtr(entry->name), (PcUiRect){ right.x, right.y + 24, right.width, 46 }, 0, PC_UI_WHITE,
                 PC_UI_TEXT_HERO_VALUE);
    const float counted = PcUi_Shown(&input, MOTION_COUNT + 1 + (state->index << 16), 0, PC_UI_MOTION_VALUE);
    SDL_snprintf(text, sizeof(text), "%u", (u32)(entry->count * counted + 0.5f));
    PcUi_StatCard(font, "MEDALS RECEIVED", text, (PcUiRect){ right.x, right.y + 96, right.width / 2, 68 });
    PcMedal_Text(TEXT_BANK_MEDAL_RANKS, SDL_min(entry->rank, MEDAL_RANK_MAX), words, SDL_arraysize(words));
    PcUi_StatCard(font, "RANK", "", (PcUiRect){ right.x + right.width / 2, right.y + 96, right.width / 2, 68 });
    PcUi_LineText(font, words, right.x + right.width / 2, right.y + 122, end, PC_UI_INK, PC_UI_TEXT_CARD_TITLE);
    Rise(motion, MOTION_TRAINER + (state->index << 16), 1, 0, PC_UI_MOTION_TRAVEL);
    if (list) {
        PcUi_CenteredButtonLabel(font, "PREVIOUS TRAINER", (PcUiRect){ right.x, right.y + 280, right.width, 36 }, false, state->ready && state->index > 0,
                                 (PcUiAction){ PC_UI_ACTION_KEY, PAD_KEY_UP });
        PcUi_CenteredButtonLabel(font, "NEXT TRAINER", (PcUiRect){ right.x, right.y + 324, right.width, 36 }, false,
                                 state->ready && state->index + 1 < state->param->count, (PcUiAction){ PC_UI_ACTION_KEY, PAD_KEY_DOWN });
    }
    PcUi_CenteredButtonLabel(font, "BACK", (PcUiRect){ right.x, right.y + right.height - 36, right.width, 36 }, false, state->ready,
                             (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_B });
}

static const void *Owner(void) {
    const void *box = MedalBoxApp_GetNativeWork();
    return box ? box : MedalInfoViewer_GetNativeWork();
}

static void Reset(void) {
    input = (PcUiInput){ 0 };
    sliding = false;
    slideColumn = -1;
}

// The controls stand for other things with the menu, with a message, and in the other view
static void Sync(void) {
    MedalBoxNativeState state;
    unsigned phase = 0;
    if (MedalBoxApp_GetNativeState(&state))
        phase = state.menu ? 1 : state.stream ? 2 : 3 + state.columns;
    PcUiInput_Sync(&input, Owner(), phase);
}

static bool Draw(void) {
    MedalBoxNativeState box;
    MedalInfoViewerNativeState viewer;
    Sync();
    PcUi_BeginControls(input.owner, input.phase);
    if (MedalBoxApp_GetNativeState(&box))
        DrawBox(&box);
    else if (MedalInfoViewer_GetNativeState(&viewer))
        DrawViewer(&viewer);
    return true;
}

static bool Slide(PcVideo *video, float windowX, float windowY) {
    float x, y;
    if (!PcVideo_PointerLogical(video, windowX, windowY, PC_UI_ANCHOR_FRAME, &x, &y))
        return false;
    slideColumn = (int)SDL_clamp((x - track.x) * columnCount / track.width, 0, columnCount - 1);
    return true;
}

static bool HandleEvent(PcVideo *video, const SDL_Event *event) {
    Sync();
    if (event->type == SDL_EVENT_MOUSE_BUTTON_UP)
        sliding = false;
    if (event->type == SDL_EVENT_MOUSE_MOTION && sliding)
        return Slide(video, event->motion.x, event->motion.y);
    const bool taken = PcUiInput_Event(&input, video, event);
    if (input.action.kind == PC_UI_ACTION_CUSTOM && input.action.value == ACTION_SLIDER) {
        input.action = (PcUiAction){ 0 };
        sliding = Slide(video, event->button.x, event->button.y);
    }
    return taken;
}

static void Tap(int action) {
    // Where the game has its medals: every other one of a column stands further right
    const u32 i = action >= ACTION_FAVORITE ? action - ACTION_FAVORITE : action - ACTION_MEDAL, row = i % MEDALBOX_COLUMN_SIZE;
    if (action == ACTION_LEFT)
        PcBoot_Tap(44, TOUCH_BUTTONS);
    else if (action == ACTION_RIGHT)
        PcBoot_Tap(188, TOUCH_BUTTONS);
    else if (action >= ACTION_FAVORITE)
        PcBoot_Tap(row % 2 ? 240 : 224, 24 + row * 32);
    else
        PcBoot_Tap((row % 2 ? 48 : 24) + i / MEDALBOX_COLUMN_SIZE * 80, 20 + row * 32);
}

static Uint16 FilterKeys(Uint16 keys) {
    MedalBoxNativeState state;
    Uint16 pressed;
    PcUiAction action;
    Sync();
    keys = PcUiInput_Read(&input, keys, &pressed, &action);
    GCTX_HIDSetUsingTouch(FALSE);
    if (!MedalBoxApp_GetNativeState(&state))
        return keys;
    // The game's slider goes after a touch held on it, and on to the touch's column once it is let go
    if (slideColumn >= 0 && (state.ready || state.sliding)) {
        const int most = state.sliding ? TOUCH_SLIDER_WIDTH : TOUCH_SLIDER_WIDTH - 1;
        PcBoot_Tap(TOUCH_SLIDER + SDL_min(slideColumn * TOUCH_SLIDER_WIDTH / (columnCount - 1) + 1, most), TOUCH_BUTTONS);
        if (state.sliding && !sliding)
            slideColumn = -1;
        return 0;
    }
    // After the slider the game has put its cursor away, and brings it back at the first key
    if (state.ready && !state.cursorShown)
        return PAD_KEY_UP;
    if (action.kind == PC_UI_ACTION_CUSTOM && state.ready)
        Tap(action.value);
    AppTaskMenuNativeState menu;
    if (action.kind == PC_UI_ACTION_MENU && AppTaskMenu_GetNativeState(state.menu, &menu) && menu.ready && (u32)action.value < menu.count) {
        AppTaskMenu_SetCursorPos(state.menu, action.value);
        keys |= PAD_BUTTON_A;
    }
    return keys;
}

const PcScreen PcScreenMedals = { Owner, Reset, Draw, FilterKeys, HandleEvent };
