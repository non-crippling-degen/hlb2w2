#include "trainer_ui.h"
#include "app/pms_select.h"
#include "app/trainer_card.h"
#include "cell_art.h"
#include "constants/arc.h"
#include "constants/text_banks.h"
#include "gfl/heap.h"
#include "gfl/key.h"
#include "gfl/str.h"
#include "gfl/ui.h"
#include "gx_backend.h"
#include "medal_view.h"
#include "save/playtime.h"
#include "save/timesig_savedata.h"
#include "system/app_taskmenu.h"
#include "system/game_data.h"
#include "system/pms_data.h"
#include "system/union_view.h"
#include "system/wordset.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_widgets.h"
#include <math.h>
#include <stddef.h>

// The trainer card keeps its original process and save data. Only its presentation and pointer coordinates change.
enum { PAGE_PROFILE, PAGE_RECORDS, PAGE_BADGES, PAGE_MEDALS, PAGE_SIGNATURE, PAGE_COUNT };
enum { ACTION_PROFILE = 1, ACTION_PEN, ACTION_ERASER, ACTION_CLEAR, ACTION_UNDO };
enum { BADGES = 8, BADGE_WIDTH = 32, BADGE_HEIGHT = 64, RECORD_ROWS = 5 };
// Where each thing stands in the screen's own picture: the portrait at its corner, the favorite medal right of it,
// the badges in a row under them and the signature under those
enum { PORTRAIT_WIDTH = 80, PORTRAIT_HEIGHT = 88, MEDAL_LEFT = 96, BADGES_TOP = 96, SIGNATURE_TOP = 160 };
// The signature's box: three of the screen's pixels to each of its 192 by 64, inside the left column's upper panel
static const PcUiRect signatureRect = { 88, 206, 576, 192 };
static const char *const badgeNames[BADGES] = { "BASIC", "TOXIC", "INSECT", "BOLT", "QUAKE", "JET", "LEGEND", "WAVE" };
static u16 pictures[PC_UI_PICTURE_SIDE * PC_UI_PICTURE_SIDE];

// The columns under the tabs, and the two panels the left one is made of (set each frame by Columns)
static PcUiRect upper, lower, side;
static float lx, lw, lr;
static Font *font;

// The card on the screen: what starts afresh with each card opened
static struct {
    TrainerCardWork *owner;
    u32 page, at[PAGE_COUNT], recordStart;
    bool erase, signing, canUndo;
    u8 undo[TRCARD_SIGN_PIXELS];
    // The front's words, each read when what it names changes
    u32 classId, personalityId;
    PMSData greetingData;
    bool greetingRead;
    u16 className[128], personality[128], greeting[256];
    // The Medal Rally's, which nothing changes while the card is open: each of the three words is a file to open
    u16 rank[256], medalName[256], medalTitle[256];
    u32 received[PC_MEDAL_KINDS], ofKind[PC_MEDAL_KINDS];
    // What the chosen badge's Gym was, read when another badge is chosen
    u32 gymBadge;
    u16 gymName[256], gymLeader[256];
} card;

// What the player has done since the game last read its keys; forgotten while neither screen is up
static struct {
    Uint16 keys, previous;
    PcUiRepeat repeat;
    // What was clicked, by the kind of control: one more than its value, or 0 for none
    int clicked[PC_UI_ACTION_CUSTOM + 1];
} input;

bool PcTrainerUi_IsActive(void) {
    return TrainerCard_GetNativeWork() || PMSSelect_IsNativeActive();
}

static void Columns(PcUiMenuFrame frame, float top) {
    const float height = frame.content.y + frame.content.height - top;
    upper = (PcUiRect){ frame.left.x, top, frame.left.width, 262 };
    lower = (PcUiRect){ frame.left.x, top + upper.height + PC_UI_SPACE_SM, frame.left.width,
                        height - upper.height - PC_UI_SPACE_SM };
    side = (PcUiRect){ frame.right.x, top, frame.right.width, height };
    lx = upper.x + PC_UI_SPACE_LG;
    lw = upper.width - 2 * PC_UI_SPACE_LG;
    lr = lx + lw;
}

static void Button(const char *text, float x, float y, float width, bool selected, int action) {
    PcUi_CenteredButtonLabel(font, text, (PcUiRect){ x, y, width, 36 }, selected, true,
                             (PcUiAction){ action ? PC_UI_ACTION_CUSTOM : PC_UI_ACTION_NONE, action });
}

static void Heading(const char *text, float y, u32 color) {
    PcUi_LineLabel(font, text, lx, y + 14, lr, color, PC_UI_TEXT_SECTION);
}

// A piece of the screen's own picture, at a brightness
static void Picture(PcUiRect to, u32 u, u32 v, u32 width, u32 height, float tint) {
    PcUi_Quad(to.x, to.y, to.width, to.height, -0.45f, tint, tint, tint, PcUi_PictureTexture(), u, v, width, height);
}

// One 8 by 8 cell of the card's tiled screen, drawn at out; what is clear is left
static void DecodeCell(const TrainerCardWork *wk, u16 entry, u16 *out) {
    const u8 *tiles = wk->charData->pRawData;
    const u16 *colors = wk->palData->pRawData;
    const bool wide = wk->charData->pixelFmt == GX_TEXFMT_PLTT256;
    const u32 rowBytes = wide ? 8 : 4, base = (entry & 1023) * rowBytes * 8, bank = (entry >> 12) * (wide ? 256 : 16);
    for (u32 y = 0; y < 8; y++) {
        for (u32 x = 0; x < 8; x++) {
            const u32 tx = entry & 0x400 ? 7 - x : x, ty = entry & 0x800 ? 7 - y : y;
            const u32 offset = base + ty * rowBytes + (wide ? tx : tx / 2);
            if (offset >= wk->charData->szByte)
                continue;
            const u32 index = wide ? tiles[offset] : (tiles[offset] >> ((tx & 1) * 4)) & 15;
            if (index && (bank + index) * 2 < wk->palData->szByte)
                out[y * PC_UI_PICTURE_SIDE + x] = colors[bank + index] | 0x8000;
        }
    }
}

// The trainer as the card's own screen has them, from 168 by 16 on it
static void LoadPortrait(const TrainerCardWork *wk) {
    const u16 *screen = (const u16 *)wk->scrData->rawData;
    const u32 stride = wk->scrData->screenWidth / 8;
    for (u32 row = 0; row < PORTRAIT_HEIGHT / 8; row++)
        for (u32 column = 0; column < PORTRAIT_WIDTH / 8; column++)
            DecodeCell(wk, screen[(16 / 8 + row) * stride + 168 / 8 + column],
                       pictures + row * 8 * PC_UI_PICTURE_SIDE + column * 8);
}

static void LoadBadges(void) {
    PcCellArt art;
    if (!PcCellArt_Open(&art, ARCID_TRAINER_CARD_GRA, 31, 4, 52, 54))
        return;
    for (u32 badge = 0; badge < BADGES; badge++)
        PcCellArt_Picture(&art, badge, pictures + BADGES_TOP * PC_UI_PICTURE_SIDE + badge * BADGE_WIDTH,
                          PC_UI_PICTURE_SIDE, BADGE_WIDTH, BADGE_HEIGHT);
    PcCellArt_Close(&art);
}

static void ReadMedals(const TrainerCardWork *wk) {
    const TrainerCardData *data = wk->data;
    PcMedal_Text(TEXT_BANK_MEDAL_RANKS, SDL_min(data->medalRank, MEDAL_RANK_MAX), card.rank, SDL_arraysize(card.rank));
    if (data->lastMedal < MEDAL_COUNT) {
        PcMedal_Text(TEXT_BANK_MEDAL_NAMES, data->lastMedal, card.medalName, SDL_arraysize(card.medalName));
        PcMedal_Text(TEXT_BANK_TITLE_11, data->lastMedal, card.medalTitle, SDL_arraysize(card.medalTitle));
    }
    MedalBox *box = SaveControl_GetMedalBox(GameData_GetSaveControl(wk->param->gameData));
    for (u32 i = 0; data->canEdit && i < PC_MEDAL_KINDS; i++) {
        card.received[i] = PcMedal_KindReceived(box, i);
        card.ofKind[i] = PcMedal_KindCount(i);
    }
}

static void Open(TrainerCardWork *wk) {
    SDL_zero(card);
    card.owner = wk;
    card.page = wk->side ? PAGE_RECORDS : PAGE_PROFILE;
    card.classId = card.personalityId = card.gymBadge = ~0u;
    SDL_zero(pictures);
    LoadPortrait(wk);
    LoadBadges();
    ReadMedals(wk);
}

static void ReadWords(TrainerCardWork *wk) {
    const u32 classId = TimeSigSave_IsUnionViewChanged(getTimeSigSaveBlock(wk->param->gameData))
                            ? UnionView_GetClassNameId(wk->data->unionView)
                            : 0;
    if (card.classId != classId) {
        PcMedal_Text(TEXT_BANK_TRAINER_CLASS_NAMES, classId, card.className, SDL_arraysize(card.className));
        card.classId = classId;
    }
    if (card.personalityId != wk->data->personality) {
        GFL_MsgDataLoadRawStr(wk->msgData, 35 + wk->data->personality, card.personality,
                              SDL_arraysize(card.personality));
        card.personalityId = wk->data->personality;
    }
    if (!card.greetingRead || !PMSData_Equals(&card.greetingData, &wk->data->greeting)) {
        StrBuf *text = PMSData_ToString(&wk->data->greeting, HEAPID_USER);
        GFL_StrBufStoreString(text, card.greeting, SDL_arraysize(card.greeting));
        GFL_StrBufFree(text);
        card.greetingData = wk->data->greeting;
        card.greetingRead = true;
    }
}

// The player's own card counts its play time as it runs
static void PlayTimeText(const TrainerCardData *data, char *out, size_t size) {
    SDL_snprintf(out, size, "%u:%02u", data->playTime ? PlayTime_GetHours(data->playTime) : data->playHours,
                 data->playTime ? PlayTime_GetMinutes(data->playTime) : data->playMinutes);
}

// A card's years count from 2000
static void DateText(u32 year, u32 month, u32 day, char *out, size_t size) {
    SDL_snprintf(out, size, "%04u-%02u-%02u", year + 2000, month, day);
}

// The trainer in the right column
static void Sidebar(TrainerCardWork *wk) {
    char text[80];
    const float left = side.x + PC_UI_SPACE_LG, right = side.x + side.width - PC_UI_SPACE_LG;
    PcUiFrame_SubPanel(side);
    PcUi_BoxText(font, wk->data->name, (PcUiRect){ side.x, side.y + 14, side.width, 46 }, PC_UI_SPACE_LG,
                 PC_UI_DEFAULT_COLOR, PC_UI_TEXT_HERO_VALUE);
    PcUi_LineCenteredLabel(font, "POKÉMON TRAINER", left, side.y + 64, right, PC_UI_MUTED, PC_UI_TEXT_STAT_VALUE);
    Picture((PcUiRect){ side.x + (side.width - 240) / 2, side.y + 100, 240, 264 }, 0, 0, PORTRAIT_WIDTH,
            PORTRAIT_HEIGHT, 1);
    SDL_snprintf(text, sizeof(text), "ID No. %05u", wk->data->trainerId);
    PcUi_LineCenteredLabel(font, text, left, side.y + 380, right, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_VALUE);
    u32 count = 0;
    for (u32 i = 0; i < BADGES; i++)
        count += (wk->data->badges >> i) & 1;
    SDL_snprintf(text, sizeof(text), "%u / 8 BADGES", count);
    PcUi_LineCenteredLabel(font, text, left, side.y + 418, right, PcUi_Category()->accent, PC_UI_TEXT_BODY);
    SDL_snprintf(text, sizeof(text), "%u / 5 CARD STARS", wk->data->stars);
    PcUi_LineCenteredLabel(font, text, left, side.y + 450, right, PC_UI_MUTED, PC_UI_TEXT_STAT_LABEL);
}

static void ProfileStats(const TrainerCardData *data) {
    const float half = floorf((lw - PC_UI_SPACE_LG) / 2), second = lx + half + PC_UI_SPACE_LG;
    char text[80];
    SDL_snprintf(text, sizeof(text), "$%u", data->money);
    PcUi_StatCard(font, "MONEY", text, (PcUiRect){ lx, upper.y + 62, half, 68 });
    if (data->hasPokedex)
        SDL_snprintf(text, sizeof(text), "%u", data->seenCount);
    else
        SDL_strlcpy(text, "—", sizeof(text));
    PcUi_StatCard(font, "POKÉDEX SEEN", text, (PcUiRect){ second, upper.y + 62, half, 68 });
    PlayTimeText(data, text, sizeof(text));
    PcUi_StatCard(font, "PLAY TIME", text, (PcUiRect){ lx, upper.y + 150, half, 68 });
    DateText(data->startYear, data->startMonth, data->startDay, text, sizeof(text));
    PcUi_StatCard(font, "ADVENTURE STARTED", text, (PcUiRect){ second, upper.y + 150, half, 68 });
}

static void DrawProfile(TrainerCardWork *wk) {
    const TrainerCardData *data = wk->data;
    const float half = floorf((lw - PC_UI_SPACE_LG) / 2), second = lx + half + PC_UI_SPACE_LG;
    const u32 at = card.at[PAGE_PROFILE];
    Heading("TRAINER PROFILE", upper.y, PC_UI_DEFAULT_COLOR);
    ProfileStats(data);
    PcUi_LineLabel(font, "GREETING", lx, lower.y + 14, lr - 160, PcUi_Category()->accent, PC_UI_TEXT_SECTION);
    if (data->canEdit)
        Button("EDIT", lr - 142, lower.y + 10, 142, at == 0, ACTION_PROFILE);
    PcUi_RoleParagraph(font, card.greeting, lx, lower.y + 54, lr, lower.y + 112, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    PcUi_LineLabel(font, "CLASS", lx, lower.y + 120, lx + half, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_CAPTION);
    PcUi_LineLabel(font, "NATURE", second, lower.y + 120, lr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_CAPTION);
    const PcUiRect classRect = { lx, lower.y + 146, half, 36 }, natureRect = { second, lower.y + 146, half, 36 };
    if (data->canEdit) {
        PcUi_SkinControl(PC_MENU_BUTTON, classRect, at == 1, (PcUiAction){ PC_UI_ACTION_MENU, 1 });
        PcUi_SkinControl(PC_MENU_BUTTON, natureRect, at == 2, (PcUiAction){ PC_UI_ACTION_MENU, 2 });
    }
    PcUi_BoxText(font, card.className, classRect, PC_UI_SPACE_MD, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
    PcUi_BoxText(font, card.personality, natureRect, PC_UI_SPACE_MD, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
}

// What the back's rows show, by the game's numbers for them: the label among the card's strings, and where the value
// comes from
typedef enum {
    RECORD_HIDDEN,
    RECORD_ID,
    RECORD_PLAY_TIME,
    RECORD_STARTED,
    RECORD_CLEARED,
    // A count of the card shown, or of the player's own, which only that has
    RECORD_COUNT,
    RECORD_OWN_COUNT,
    // Join Avenue's two, whose labels carry its name: the heading alone, and its customers
    RECORD_AVENUE,
    RECORD_AVENUE_COUNT
} RecordKind;
typedef struct {
    u8 label, kind, size;
    u16 offset;
} RecordRow;
#define COUNT(label, kind, field)                                                                                      \
    { label, kind, sizeof(((TrainerCardData *)0)->field), offsetof(TrainerCardData, field) }
static const RecordRow records[TRCARD_ROW_MAX] = {
    { 5, RECORD_ID, 0, 0 },
    { 6, RECORD_PLAY_TIME, 0, 0 },
    { 7, RECORD_STARTED, 0, 0 },
    { 0, RECORD_HIDDEN, 0, 0 },
    { 8, RECORD_CLEARED, 0, 0 },
    { 0, RECORD_HIDDEN, 0, 0 },
    COUNT(9, RECORD_COUNT, timesLinked),
    COUNT(10, RECORD_COUNT, linkBattles),
    COUNT(11, RECORD_COUNT, linkBattleWins),
    COUNT(12, RECORD_COUNT, linkBattleLosses),
    COUNT(13, RECORD_COUNT, linkTrades),
    COUNT(14, RECORD_COUNT, wildEncounters),
    COUNT(15, RECORD_COUNT, trainersBattled),
    COUNT(16, RECORD_COUNT, passerbyCount),
    COUNT(17, RECORD_COUNT, feelingChecks),
    COUNT(18, RECORD_COUNT, passPowerCount),
    COUNT(22, RECORD_OWN_COUNT, funfestMissions),
    COUNT(23, RECORD_OWN_COUNT, movieShoots),
    COUNT(19, RECORD_COUNT, musicalPerformances),
    COUNT(24, RECORD_OWN_COUNT, pwtWins),
    { 25, RECORD_AVENUE, 0, 0 },
    COUNT(26, RECORD_AVENUE_COUNT, recommendedCustomers),
    COUNT(20, RECORD_COUNT, palParkHighScore),
    COUNT(21, RECORD_COUNT, battleTestHighScore),
};
#undef COUNT

// The card's rows that the port shows
static u32 RecordRows(const TrainerCardWork *wk, u8 *rows) {
    u32 count = 0;
    for (u32 i = 0; i < wk->rowCount; i++)
        if (records[wk->rows[i]].kind != RECORD_HIDDEN)
            rows[count++] = wk->rows[i];
    return count;
}

static void AvenueLabel(TrainerCardWork *wk, u32 message, u16 *label, u32 size) {
    StrBuf *name = GFL_StrBufCreate(24, wk->heapId);
    GFL_StrBufLoadFixedString(name, wk->ownData->avenueName, 23);
    GFL_WordSetSetStrbuf(wk->wordSet, 7, name, 0, 0, 0);
    GFL_WordSetFormatStrbuf(wk->wordSet, wk->tmpBuf, wk->labels[message]);
    GFL_StrBufStoreString(wk->tmpBuf, label, size);
    GFL_StrBufFree(name);
}

static void CountText(const TrainerCardWork *wk, const RecordRow *record, char *out, size_t size) {
    const bool own = record->kind == RECORD_OWN_COUNT || record->kind == RECORD_AVENUE_COUNT;
    const void *field = (const char *)(own ? wk->ownData : wk->data) + record->offset;
    SDL_snprintf(out, size, "%u", record->size == sizeof(u32) ? *(const u32 *)field : *(const u16 *)field);
}

static void RecordText(TrainerCardWork *wk, u32 row, u16 *label, u32 labelSize, char *value, size_t size) {
    const RecordRow *record = &records[row];
    const TrainerCardData *data = wk->data;
    GFL_StrBufStoreString(wk->labels[record->label], label, labelSize);
    value[0] = 0;
    switch (record->kind) {
    case RECORD_ID:
        SDL_snprintf(value, size, "%05u", data->trainerId);
        break;
    case RECORD_PLAY_TIME:
        PlayTimeText(data, value, size);
        break;
    case RECORD_STARTED:
        DateText(data->startYear, data->startMonth, data->startDay, value, size);
        break;
    case RECORD_CLEARED:
        if (data->clearMonth)
            SDL_snprintf(value, size, "%04u-%02u-%02u %02u:%02u", data->clearYear + 2000, data->clearMonth,
                         data->clearDay, data->clearHour, data->clearMinute);
        else
            SDL_strlcpy(value, "Not yet entered", size);
        break;
    case RECORD_AVENUE:
        AvenueLabel(wk, record->label, label, labelSize);
        break;
    case RECORD_AVENUE_COUNT:
        AvenueLabel(wk, record->label, label, labelSize);
        CountText(wk, record, value, size);
        break;
    default:
        CountText(wk, record, value, size);
        break;
    }
}

// Five rows in the upper panel, and the chosen one in full under them
static void DrawRecords(TrainerCardWork *wk) {
    u8 rows[TRCARD_ROW_MAX];
    const u32 count = RecordRows(wk, rows);
    if (!count)
        return;
    const u32 at = SDL_min(card.at[PAGE_RECORDS], count - 1);
    card.at[PAGE_RECORDS] = at;
    card.recordStart = PcUi_ListStart(card.recordStart, at, RECORD_ROWS, count);
    u16 label[128];
    char value[80];
    Heading("ADVENTURE RECORDS", upper.y, PC_UI_DEFAULT_COLOR);
    for (u32 i = 0; i < RECORD_ROWS && card.recordStart + i < count; i++) {
        const u32 index = card.recordStart + i;
        const float y = upper.y + 56 + i * 40;
        RecordText(wk, rows[index], label, SDL_arraysize(label), value, sizeof(value));
        PcUi_SkinControl(PC_MENU_LIGHT_ROW, (PcUiRect){ lx, y, lw, 34 }, index == at,
                         (PcUiAction){ PC_UI_ACTION_ROW, (int)index });
        PcUi_LineText(font, label, lx + 16, y + 6, lx + 400, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_STAT_VALUE);
        PcUi_RightLabel(font, value, lx + 410, y + 6, lr - 14, y + 34, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_STAT_VALUE);
    }
    RecordText(wk, rows[at], label, SDL_arraysize(label), value, sizeof(value));
    PcUi_RoleParagraph(font, label, lx, lower.y + 14, lr, lower.y + 72, PcUi_Category()->accent, PC_UI_TEXT_BODY);
    PcUi_LineLabel(font, value, lx, lower.y + 80, lr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_CARD_TITLE);
    const float foot = lower.y + lower.height - 40;
    SDL_snprintf(value, sizeof(value), "%u / %u RECORDS", at + 1, count);
    PcUi_LineLabel(font, value, lx, foot, lx + 280, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_LABEL);
    PcUi_RightLabel(font, "Up / Down to browse", lx + 290, foot, lr, lower.y + lower.height - 12, PC_UI_MUTED,
                    PC_UI_TEXT_LABEL);
}

// The chosen badge in the lower panel: when it was won and what its Gym was, or how to win it
static void BadgeDetail(TrainerCardWork *wk, u32 badge) {
    char text[80];
    SDL_snprintf(text, sizeof(text), "%s BADGE", badgeNames[badge]);
    PcUi_LineLabel(font, text, lx, lower.y + 14, lr, PcUi_Category()->accent, PC_UI_TEXT_VALUE);
    if (!(wk->data->badges & (1u << badge))) {
        PcUi_LineLabel(font, "This badge has not been obtained yet.", lx, lower.y + 60, lr, PC_UI_DEFAULT_COLOR,
                       PC_UI_TEXT_BODY);
        PcUi_LineLabel(font, "Defeat its Gym Leader to add it to your card.", lx, lower.y + 110, lr, PC_UI_MUTED,
                       PC_UI_TEXT_STAT_VALUE);
        return;
    }
    const TimeSigBadgeDate date = TimeSigSave_GetBadgeDate(getTimeSigSaveBlock(wk->param->gameData), badge);
    SDL_snprintf(text, sizeof(text), "Obtained %04u-%02u-%02u", date.year + 2000, date.month, date.day);
    PcUi_LineLabel(font, text, lx, lower.y + 52, lr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    if (card.gymBadge != badge) {
        GFL_MsgDataLoadRawStr(wk->msgData, 90 + badge * 3, card.gymName, SDL_arraysize(card.gymName));
        GFL_MsgDataLoadRawStr(wk->msgData, 65 + badge * 3, card.gymLeader, SDL_arraysize(card.gymLeader));
        card.gymBadge = badge;
    }
    PcUi_RoleParagraph(font, card.gymName, lx, lower.y + 92, lr, lower.y + 142, PC_UI_WHITE, PC_UI_TEXT_LABEL);
    PcUi_LineText(font, card.gymLeader, lx, lower.y + 152, lr, PC_UI_MUTED, PC_UI_TEXT_STAT_VALUE);
}

static void DrawBadges(TrainerCardWork *wk) {
    const u32 at = card.at[PAGE_BADGES];
    Heading("UNOVA GYM BADGES", upper.y, PC_UI_DEFAULT_COLOR);
    // Eight tiles, four to a row, with gutters of 8
    const float tile = floorf((lw - 3 * PC_UI_SPACE_SM) / 4);
    for (u32 i = 0; i < BADGES; i++) {
        const float x = lx + (i % 4) * (tile + PC_UI_SPACE_SM), y = upper.y + 56 + (i / 4) * 92;
        const bool obtained = (wk->data->badges & (1u << i)) != 0;
        PcUi_SkinControl(PC_MENU_LIGHT_ROW, (PcUiRect){ x, y, tile, 84 }, i == at,
                         (PcUiAction){ PC_UI_ACTION_ROW, (int)i });
        Picture((PcUiRect){ x + 12, y + 10, BADGE_WIDTH, BADGE_HEIGHT }, i * BADGE_WIDTH, BADGES_TOP, BADGE_WIDTH,
                BADGE_HEIGHT, obtained ? 1 : 0.25f);
        PcUi_LineLabel(font, badgeNames[i], x + 54, y + 22, x + tile - 6, PC_UI_INK, PC_UI_TEXT_CAPTION);
        PcUi_LineLabel(font, obtained ? "EARNED" : "NOT YET", x + 54, y + 46, x + tile - 6, PC_UI_INK_MUTED,
                       PC_UI_TEXT_KEY_HINT);
    }
    BadgeDetail(wk, at);
}

static void FavoriteMedal(const TrainerCardData *data) {
    char text[80];
    Heading("FAVORITE MEDAL", lower.y, PcUi_Category()->accent);
    if (data->lastMedal >= MEDAL_COUNT) {
        PcUi_LineLabel(font, data->medalCount ? "None chosen." : "No medals yet.", lx, lower.y + 60, lr,
                       PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        PcUi_LineLabel(font,
                       data->medalCount ? "Choose one in the Medal Box, in the Bag's Key Items."
                                        : "Mr. Medal hands them over in Pokémon Centers.",
                       lx, lower.y + 110, lr, PC_UI_MUTED, PC_UI_TEXT_STAT_VALUE);
        return;
    }
    const float left = lx + 3 * PC_MEDAL_WIDTH + PC_UI_SPACE_LG;
    PcMedal_CopyPicture(PcMedal_Picture(data->lastMedal), pictures + MEDAL_LEFT, PC_UI_PICTURE_SIDE);
    Picture((PcUiRect){ lx, lower.y + 48, 3 * PC_MEDAL_WIDTH, 3 * PC_MEDAL_HEIGHT }, MEDAL_LEFT, 0, PC_MEDAL_WIDTH,
            PC_MEDAL_HEIGHT, 1);
    PcUi_LineText(font, card.medalName, left, lower.y + 52, lr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_CARD_TITLE);
    SDL_snprintf(text, sizeof(text), "%s  ·  Received %04u-%02u-%02u", PcMedalKindNames[PcMedal_Kind(data->lastMedal)],
                 data->medalYear + 2000, data->medalMonth, data->medalDay);
    PcUi_LineLabel(font, text, left, lower.y + 86, lr, PC_UI_MUTED, PC_UI_TEXT_CAPTION);
    PcUi_RoleParagraph(font, card.medalTitle, left, lower.y + 112, lr, lower.y + 194, PC_UI_DEFAULT_COLOR,
                       PC_UI_TEXT_BODY);
}

// The Medal Rally: what the card's rank opens in the game (overlay 187), with the count of each kind for the player's
// own
static void DrawMedals(TrainerCardWork *wk) {
    const TrainerCardData *data = wk->data;
    const float half = floorf((lw - PC_UI_SPACE_LG) / 2), second = lx + half + PC_UI_SPACE_LG;
    char text[80];
    Heading("MEDAL RALLY", upper.y, PC_UI_DEFAULT_COLOR);
    SDL_snprintf(text, sizeof(text), "%u / %u", data->medalCount, MEDAL_COUNT);
    PcUi_StatCard(font, "MEDALS RECEIVED", text, (PcUiRect){ lx, upper.y + 52, half, 68 });
    PcUi_StatCard(font, "RANK", "", (PcUiRect){ second, upper.y + 52, half, 68 });
    PcUi_LineText(font, card.rank, second, upper.y + 78, lr, PC_UI_INK, PC_UI_TEXT_CARD_TITLE);
    for (u32 i = 0; data->canEdit && i < PC_MEDAL_KINDS; i++) {
        const float x = i % 2 ? second : lx, y = upper.y + 136 + i / 2 * 38;
        PcUi_LineLabel(font, PcMedalKindNames[i], x, y + 2, x + half - 100, PC_UI_MUTED, PC_UI_TEXT_CAPTION);
        SDL_snprintf(text, sizeof(text), "%u / %u", card.received[i], card.ofKind[i]);
        PcUi_RightLabel(font, text, x + half - 100, y, x + half, y + 24, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
    }
    FavoriteMedal(data);
}

// The signature's tiles, 24 by 8 of them, as dark ink on nothing
static void LoadSignature(const TrainerCardWork *wk) {
    for (u32 i = 0; i < TRCARD_SIGN_PIXELS; i++) {
        const u32 tile = i / 64, x = tile % (TRCARD_SIGN_WIDTH / 8) * 8 + i % 8;
        const u32 y = tile / (TRCARD_SIGN_WIDTH / 8) * 8 + i / 8 % 8;
        pictures[(SIGNATURE_TOP + y) * PC_UI_PICTURE_SIDE + x] = wk->signPixels[i] ? 0x98c4 : 0;
    }
}

static void SignatureButtons(void) {
    const float width = floorf((lw - 3 * PC_UI_SPACE_SM) / 4), y = lower.y + lower.height - PC_UI_SPACE_LG - 36;
    const struct {
        const char *text;
        bool selected;
        int action;
    } buttons[] = { { "PEN", !card.erase, ACTION_PEN },
                    { "ERASER", card.erase, ACTION_ERASER },
                    { "CLEAR", false, ACTION_CLEAR },
                    { card.canUndo ? "UNDO" : "UNDO —", false, card.canUndo ? ACTION_UNDO : 0 } };
    for (u32 i = 0; i < SDL_arraysize(buttons); i++)
        Button(buttons[i].text, lx + i * (width + PC_UI_SPACE_SM), y, width, buttons[i].selected, buttons[i].action);
}

static void DrawSignature(TrainerCardWork *wk) {
    Heading("TRAINER SIGNATURE", upper.y, PC_UI_DEFAULT_COLOR);
    // The paper: pale, so the ink shows
    PcUi_CutPanel(signatureRect.x - 2, signatureRect.y - 2, signatureRect.width + 4, signatureRect.height + 4, 6,
                  PcUi_Category()->pale, 1, PcUi_Category()->accent, 2, -0.39f);
    LoadSignature(wk);
    Picture(signatureRect, 0, SIGNATURE_TOP, TRCARD_SIGN_WIDTH, TRCARD_SIGN_HEIGHT, 1);
    Heading("MAKE IT YOURS", lower.y, PcUi_Category()->accent);
    PcUi_LineLabel(font, "Draw with the mouse inside the signature box.", lx, lower.y + 56, lr, PC_UI_DEFAULT_COLOR,
                   PC_UI_TEXT_BODY);
    PcUi_LineLabel(font, "Your signature is kept when you close this screen.", lx, lower.y + 90, lr, PC_UI_MUTED,
                   PC_UI_TEXT_LABEL);
    if (wk->data->canEdit)
        SignatureButtons();
}

// CLASS and NATURE are the other two things of the front that can be changed, after the greeting
static void ProfileAction(void) {
    static const TrainerCardNativeAction actions[] = { TRCARD_NATIVE_GREETING, TRCARD_NATIVE_APPEARANCE,
                                                       TRCARD_NATIVE_PERSONALITY };
    TrainerCard_NativeAction(actions[card.at[PAGE_PROFILE]]);
}

static void BrowseProfile(TrainerCardWork *wk, Uint16 moves, Uint16 pressed) {
    // A card that cannot be edited draws none of the three
    if (!wk->data->canEdit)
        return;
    u32 *at = &card.at[PAGE_PROFILE];
    // EDIT (0) stands on the right, over NATURE (2), with CLASS (1) to NATURE's left
    if (*at && (moves & (PAD_KEY_LEFT | PAD_KEY_RIGHT)))
        *at ^= 3;
    else if (*at != 1 && (moves & (PAD_KEY_UP | PAD_KEY_DOWN)))
        *at ^= 2;
    if (pressed & PAD_BUTTON_A)
        ProfileAction();
}

// A clicked row or badge is where the cursor goes, whatever the keys say
static void MoveCursor(u32 page, u32 count, u32 columns, Uint16 moves) {
    const int clicked = input.clicked[PC_UI_ACTION_ROW] - 1;
    card.at[page] = PcUi_GridMove(card.at[page], count, columns, moves);
    if (clicked >= 0 && (u32)clicked < count)
        card.at[page] = clicked;
}

static void BrowseRecords(TrainerCardWork *wk, Uint16 moves, Uint16 pressed) {
    (void)pressed;
    u8 rows[TRCARD_ROW_MAX];
    MoveCursor(PAGE_RECORDS, RecordRows(wk, rows), 1, moves);
}

static void BrowseBadges(TrainerCardWork *wk, Uint16 moves, Uint16 pressed) {
    (void)wk;
    (void)pressed;
    MoveCursor(PAGE_BADGES, BADGES, 4, moves);
}

#define BROWSE_HINT "{L}/{R}: Tabs   Arrows: Browse   {A}: Select"
static const struct {
    const char *tab, *hint;
    void (*draw)(TrainerCardWork *wk);
    // What the arrows and A do on the page, if anything
    void (*browse)(TrainerCardWork *wk, Uint16 moves, Uint16 pressed);
} pages[PAGE_COUNT] = {
    [PAGE_PROFILE] = { "PROFILE", BROWSE_HINT, DrawProfile, BrowseProfile },
    [PAGE_RECORDS] = { "RECORDS", BROWSE_HINT, DrawRecords, BrowseRecords },
    [PAGE_BADGES] = { "BADGES", BROWSE_HINT, DrawBadges, BrowseBadges },
    [PAGE_MEDALS] = { "MEDALS", BROWSE_HINT, DrawMedals, NULL },
    [PAGE_SIGNATURE] = { "SIGNATURE", "{L}/{R}: Tabs   E: Pen/Eraser   Mouse: Sign", DrawSignature, NULL },
};
#undef BROWSE_HINT

// Section 13: the five pages are tabs across the content; the left column holds the page, in an upper and a lower
// panel, and the right the trainer, who stays while the page beside turns. The Trainer Card is green.
static void DrawCard(TrainerCardWork *wk) {
    const PcUiMenuFrame frame =
        PcUiFrame_Panel(font, "TRAINER", "CARD", NULL, PC_UI_CATEGORY_TRAINER, pages[card.page].hint);
    for (u32 i = 0; i < PAGE_COUNT; i++)
        PcUi_Tab(font, pages[i].tab, PcUi_TabRect(frame.content, PAGE_COUNT, i), card.page == i,
                 (PcUiAction){ PC_UI_ACTION_TAB, (int)i });
    Columns(frame, frame.content.y + PC_UI_TAB_HEIGHT + PC_UI_SPACE_MD);
    PcUiFrame_SubPanel(upper);
    PcUiFrame_SubPanel(lower);
    Sidebar(wk);
    pages[card.page].draw(wk);
    SDL_memcpy(PcUiTextures + PC_UI_PICTURE_BASE, pictures, sizeof(pictures));
}

// Three saved phrases in the left column, and the game's menu for the chosen one in the right
static void DrawPhrase(const PMSSelectNativeState *state, u32 index, PcUiRect rect) {
    const float x = rect.x, y = rect.y, right = rect.x + rect.width - 24;
    PcUi_SkinControl(PC_MENU_LIGHT_ROW, rect, state->cursor == index,
                     (PcUiAction){ state->ready && !state->menu ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, (int)index });
    char number[40];
    SDL_snprintf(number, sizeof(number), "%02u", index + 1);
    PcUi_LineLabel(font, number, x + 17, y + 13, x + 67, PC_UI_INK, PC_UI_TEXT_STAT_LABEL);
    const u32 slot = index - state->top;
    if (state->empty[slot])
        PcUi_LineLabel(font, "Create a new greeting", x + 83, y + 30, right, PC_UI_INK, PC_UI_TEXT_VALUE);
    else
        PcUi_RoleParagraph(font, state->phrases[slot], x + 83, y + 16, right, y + 104, PC_UI_INK, PC_UI_TEXT_BODY);
}

static void DrawTaskMenu(AppTaskMenu *task, PcUiRect column) {
    AppTaskMenuNativeState menu;
    if (!AppTaskMenu_GetNativeState(task, &menu))
        return;
    for (u32 i = 0; i < menu.count; i++) {
        const PcUiRect rect = { column.x + PC_UI_SPACE_LG, column.y + 190 + i * 44, column.width - 2 * PC_UI_SPACE_LG,
                                36 };
        PcUi_SkinControl(PC_MENU_BUTTON, rect, i == menu.cursor,
                         (PcUiAction){ menu.ready ? PC_UI_ACTION_MENU : PC_UI_ACTION_NONE, (int)i });
        PcUi_BoxText(font, menu.labels[i], rect, 12, PC_UI_WHITE, PC_UI_TEXT_BODY);
    }
}

// The controls of the greeting screen are apart from the card's pages, and its menu's from its list's
static u32 GreetingPhase(const PMSSelectNativeState *state) {
    return state->menu ? PAGE_COUNT + 1 : PAGE_COUNT;
}

static void DrawGreetings(const PMSSelectNativeState *state) {
    PcUi_BeginControls(state->font, GreetingPhase(state));
    const PcUiMenuFrame frame = PcUiFrame_Panel(font, "TRAINER", "GREETING", NULL, PC_UI_CATEGORY_TRAINER,
                                                "Up/Down: Browse   {A}: Choose or edit a phrase");
    PcUiFrame_SubPanel(frame.left);
    PcUiFrame_SubPanel(frame.right);
    const PcUiRect l = frame.left, r = frame.right;
    const float left = l.x + PC_UI_SPACE_LG, width = l.width - 2 * PC_UI_SPACE_LG;
    const float rx = r.x + PC_UI_SPACE_LG, rw = r.width - 2 * PC_UI_SPACE_LG;
    PcUi_LineLabel(font, "SAVED GREETINGS", left, l.y + 14, left + width, PcUi_Category()->accent, PC_UI_TEXT_SECTION);
    for (u32 i = 0; i < SDL_arraysize(state->phrases) && state->top + i < state->count; i++)
        DrawPhrase(state, state->top + i, (PcUiRect){ left, l.y + 56 + i * 120, width, 112 });
    PcUi_LineLabel(font, "GREETING", rx, r.y + 14, rx + rw, PcUi_Category()->accent, PC_UI_TEXT_SECTION);
    PcUi_LineLabel(font, "Choose a saved phrase", rx, r.y + 58, rx + rw, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
    PcUi_LineLabel(font, "or create your own.", rx, r.y + 87, rx + rw, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
    DrawTaskMenu(state->menu, r);
}

bool PcTrainerUi_Draw(void) {
    TrainerCardWork *wk = TrainerCard_GetNativeWork();
    PMSSelectNativeState phrases;
    if (!wk) {
        card.owner = NULL;
        if (!PMSSelect_GetNativeState(&phrases))
            return false;
    }
    PcGx.vertex_count = 0;
    PcGx.composite_scene = false;
    if (!PcUi_Begin()) {
        PcGx.failed = true;
        SDL_strlcpy(PcGx.error, "Unable to load the bundled trainer font", sizeof(PcGx.error));
        return true;
    }
    if (!wk) {
        font = phrases.font;
        DrawGreetings(&phrases);
        return true;
    }
    if (card.owner != wk)
        Open(wk);
    PcUi_BeginControls(wk, card.page);
    font = wk->font;
    ReadWords(wk);
    DrawCard(wk);
    return true;
}

static void LiftPen(void) {
    card.signing = false;
    TrainerCard_NativeSign(0, 0, FALSE, FALSE);
}

// The greeting screen reads its own keys: a clicked phrase or choice is picked there, with A to take it
static Uint16 GreetingKeys(Uint16 keys) {
    const int row = input.clicked[PC_UI_ACTION_ROW] - 1, choice = input.clicked[PC_UI_ACTION_MENU] - 1;
    PMSSelectNativeState state;
    if (PMSSelect_GetNativeState(&state)) {
        if (row >= 0 && PMSSelect_NativeSelect(row))
            keys |= PAD_BUTTON_A;
        AppTaskMenuNativeState menu;
        if (choice >= 0 && AppTaskMenu_GetNativeState(state.menu, &menu) && menu.ready && (u32)choice < menu.count) {
            AppTaskMenu_SetCursorPos(state.menu, choice);
            keys |= PAD_BUTTON_A;
        }
    }
    input.clicked[PC_UI_ACTION_ROW] = input.clicked[PC_UI_ACTION_MENU] = 0;
    return keys;
}

// L and R turn the pages, and so does a clicked tab unless one of them is pressed too
static void TurnPages(Uint16 pressed) {
    int page = input.clicked[PC_UI_ACTION_TAB] - 1;
    input.clicked[PC_UI_ACTION_TAB] = 0;
    if (pressed & PAD_BUTTON_R)
        page = (card.page + 1) % PAGE_COUNT;
    if (pressed & PAD_BUTTON_L)
        page = (card.page + PAGE_COUNT - 1) % PAGE_COUNT;
    if (page < 0 || page >= PAGE_COUNT)
        return;
    if ((u32)page != card.page)
        PcUi_Sound(PC_UI_SOUND_PAGE);
    card.page = page;
    LiftPen();
}

Uint16 PcTrainerUi_FilterKeys(Uint16 keys) {
    if (!PcTrainerUi_IsActive()) {
        SDL_zero(input);
        input.previous = PC_UI_KEYS_CARRIED;
        input.repeat.previous = PC_UI_KEYS_CARRIED;
        card.owner = NULL;
        return keys;
    }
    keys |= input.keys;
    input.keys = 0;
    const Uint16 pressed = keys & ~input.previous;
    input.previous = keys;
    const Uint16 moves = PcUiRepeat_Read(&input.repeat, keys);
    TrainerCardWork *wk = TrainerCard_GetNativeWork();
    if (!wk) {
        keys = GreetingKeys(keys);
        GCTX_HIDSetUsingTouch(FALSE);
        return keys;
    }
    if (!TrainerCard_NativeReady())
        return 0;
    TurnPages(pressed);
    const u32 before = card.at[card.page];
    if (pages[card.page].browse)
        pages[card.page].browse(wk, moves, pressed);
    if (card.at[card.page] != before)
        PcUi_Sound(PC_UI_SOUND_MOVE);
    input.clicked[PC_UI_ACTION_ROW] = 0;
    GCTX_HIDSetUsingTouch(FALSE);
    // The card itself is left only to close it
    return keys & PAD_BUTTON_B;
}

static void KeyEvent(const TrainerCardWork *wk, const SDL_Event *event) {
    input.keys |= PcUi_MenuEventKey(event);
    if (PcUi_HostShortcut(event, SDL_SCANCODE_TAB))
        input.keys |= PAD_BUTTON_R;
    if (PcUi_HostShortcut(event, SDL_SCANCODE_E) && wk && card.page == PAGE_SIGNATURE) {
        card.erase = !card.erase;
        PcUi_Sound(PC_UI_SOUND_CHOOSE);
    }
}

// The signature as it is, for UNDO to bring back
static void KeepSignature(const TrainerCardWork *wk) {
    SDL_memcpy(card.undo, wk->signPixels, sizeof(card.undo));
    card.canUndo = true;
}

// The pen or the eraser at a place in the signature's box
static void Stroke(const TrainerCardWork *wk, float x, float y, bool starts) {
    if (starts) {
        KeepSignature(wk);
        card.signing = true;
    }
    TrainerCard_NativeSign((x - signatureRect.x) * TRCARD_SIGN_WIDTH / signatureRect.width,
                           (y - signatureRect.y) * TRCARD_SIGN_HEIGHT / signatureRect.height, card.signing, card.erase);
}

static void SetEraser(bool erase) {
    if (card.erase != erase)
        PcUi_Sound(PC_UI_SOUND_CHOOSE);
    card.erase = erase;
}

static void PressButton(TrainerCardWork *wk, int action) {
    switch (action) {
    case ACTION_PROFILE:
        card.at[PAGE_PROFILE] = 0;
        ProfileAction();
        break;
    case ACTION_PEN:
    case ACTION_ERASER:
        SetEraser(action == ACTION_ERASER);
        break;
    case ACTION_CLEAR:
        KeepSignature(wk);
        SDL_memset(wk->signPixels, 0, sizeof(wk->signPixels));
        PcUi_Sound(PC_UI_SOUND_CHOOSE);
        break;
    case ACTION_UNDO:
        if (card.canUndo) {
            SDL_memcpy(wk->signPixels, card.undo, sizeof(card.undo));
            card.canUndo = false;
            PcUi_Sound(PC_UI_SOUND_CHOOSE);
        }
        break;
    }
}

static void Click(TrainerCardWork *wk, PcUiAction action) {
    if (action.kind == PC_UI_ACTION_KEY)
        input.keys |= action.value;
    else if (action.kind == PC_UI_ACTION_CUSTOM) {
        if (wk && wk->data->canEdit)
            PressButton(wk, action.value);
    } else if (action.kind == PC_UI_ACTION_MENU && wk) {
        card.at[PAGE_PROFILE] = action.value;
        ProfileAction();
    } else if (action.kind != PC_UI_ACTION_NONE)
        input.clicked[action.kind] = action.value + 1;
}

bool PcTrainerUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    if (!PcTrainerUi_IsActive())
        return false;
    TrainerCardWork *wk = TrainerCard_GetNativeWork();
    if (event->type == SDL_EVENT_KEY_DOWN || event->type == SDL_EVENT_MOUSE_WHEEL) {
        KeyEvent(wk, event);
        return true;
    }
    if (event->type == SDL_EVENT_MOUSE_BUTTON_UP && event->button.button == SDL_BUTTON_LEFT) {
        LiftPen();
        return true;
    }
    const bool down = event->type == SDL_EVENT_MOUSE_BUTTON_DOWN && event->button.button == SDL_BUTTON_LEFT;
    const bool motion = event->type == SDL_EVENT_MOUSE_MOTION && card.signing;
    if (!down && !motion)
        return false;
    float x, y;
    if (!PcVideo_PointerLogical(video, motion ? event->motion.x : event->button.x,
                                motion ? event->motion.y : event->button.y, PC_UI_ANCHOR_FRAME, &x, &y))
        return true;
    if (wk && card.page == PAGE_SIGNATURE && wk->data->canEdit &&
        PcUi_Contains((PcUiShape){ .rect = signatureRect }, x, y)) {
        Stroke(wk, x, y, down);
        return true;
    }
    // A stroke that leaves the box is broken off there
    if (motion) {
        TrainerCard_NativeSign(0, 0, FALSE, FALSE);
        return true;
    }
    PMSSelectNativeState state;
    if (!wk && !PMSSelect_GetNativeState(&state))
        return true;
    Click(wk, PcUi_PointerAction(video, event, wk ? (void *)wk : (void *)state.font,
                                 wk ? card.page : GreetingPhase(&state)));
    return true;
}
