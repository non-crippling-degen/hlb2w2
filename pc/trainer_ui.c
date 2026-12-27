#include "trainer_ui.h"
#include "cell_art.h"
#include "medal_view.h"
#include "app/pms_select.h"
#include "app/trainer_card.h"
#include "constants/arc.h"
#include "constants/text_banks.h"
#include "gfl/arc_util.h"
#include "gfl/heap.h"
#include "gfl/key.h"
#include "gfl/str.h"
#include "gfl/ui.h"
#include "gx_backend.h"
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

// The trainer card keeps its original process and save data. Only its presentation and pointer coordinates change.
enum { PAGE_PROFILE, PAGE_RECORDS, PAGE_BADGES, PAGE_MEDALS, PAGE_SIGNATURE, PAGE_COUNT };
enum { BADGE_WIDTH = 32, BADGE_HEIGHT = 64 };
enum { MEDAL_LEFT = 96 }; // The favorite medal's picture, right of the portrait's in the picture page
// The signature's box: three of the screen's pixels to each of its 192 by 64, inside the left column's upper panel
static const PcUiRect signatureRect = { 88, 206, 576, 192 };
// The columns under the tabs, and the two panels the left one is made of (set each frame by Columns)
static PcUiRect upper, lower, side;
static float lx, lw, lr;
enum { ACTION_PROFILE = 1, ACTION_PEN, ACTION_ERASER, ACTION_CLEAR, ACTION_UNDO };
static const char *const tabs[] = { "PROFILE", "RECORDS", "BADGES", "MEDALS", "SIGNATURE" };
static const char *const badgeNames[] = { "BASIC", "TOXIC", "INSECT", "BOLT", "QUAKE", "JET", "LEGEND", "WAVE" };
static TrainerCardWork *owner;
static Font *font;
static u16 pictures[256 * 256], badgePixels[8][BADGE_WIDTH * BADGE_HEIGHT];
static bool badgesLoaded, erase, signing;
static u8 undoSign[TRCARD_SIGN_PIXELS];
static bool canUndo;
static u32 page, recordCursor, recordStart, badgeCursor, profileCursor;
static Uint16 pendingKeys, previousKeys;
static PcUiRepeat repeat;
static s32 pendingPage = -1, pendingRow = -1, pendingMenu = -1;
static u16 className[128], personality[128], greeting[256];
static u32 classId = ~0u, personalityId = ~0u;
static PMSData greetingData;
static bool greetingLoaded;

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

static void LoadBadges(void) {
    PcCellArt art;
    if (badgesLoaded || !PcCellArt_Open(&art, ARCID_TRAINER_CARD_GRA, 31, 4, 52, 54))
        return;
    for (u32 badge = 0; badge < 8; badge++)
        PcCellArt_Picture(&art, badge, badgePixels[badge], BADGE_WIDTH, BADGE_WIDTH, BADGE_HEIGHT);
    PcCellArt_Close(&art);
    badgesLoaded = true;
}

static void LoadPortrait(TrainerCardWork *wk) {
    SDL_zero(pictures);
    const u8 *tiles = wk->charData->pRawData;
    const u16 *screen = (const u16 *)wk->scrData->rawData;
    const u16 *colors = wk->palData->pRawData;
    for (u32 y = 0; y < 88; y++) {
        for (u32 x = 0; x < 80; x++) {
            u32 sx = x + 168, sy = y + 16;
            u16 entry = screen[(sy / 8) * (wk->scrData->screenWidth / 8) + sx / 8];
            u32 tx = entry & 0x400 ? 7 - (sx & 7) : sx & 7;
            u32 ty = entry & 0x800 ? 7 - (sy & 7) : sy & 7;
            bool indexed256 = wk->charData->pixelFmt == GX_TEXFMT_PLTT256;
            u32 offset = indexed256 ? (entry & 1023) * 64 + ty * 8 + tx : (entry & 1023) * 32 + ty * 4 + tx / 2;
            if (offset >= wk->charData->szByte)
                continue;
            u32 index = indexed256 ? tiles[offset] : (tiles[offset] >> ((tx & 1) * 4)) & 15;
            u32 color = (entry >> 12) * (indexed256 ? 256 : 16) + index;
            if (index && color * 2 < wk->palData->szByte)
                pictures[y * 256 + x] = colors[color] | 0x8000;
        }
    }
    LoadBadges();
    for (u32 badge = 0; badge < 8; badge++)
        for (u32 y = 0; y < BADGE_HEIGHT; y++)
            SDL_memcpy(pictures + (96 + y) * 256 + badge * BADGE_WIDTH, badgePixels[badge] + y * BADGE_WIDTH,
                       BADGE_WIDTH * sizeof(u16));
}

static void Picture(float x, float y, float width, float height, u32 u, u32 v, u32 sw, u32 sh, float tint) {
    u32 texture = PcUi_PictureTexture();
    PcUi_Quad(x, y, width, height, -0.45f, tint, tint, tint, texture, u, v, sw, sh);
}

static void RefreshText(TrainerCardWork *wk) {
    u32 currentClass = TimeSigSave_IsUnionViewChanged(getTimeSigSaveBlock(wk->param->gameData))
                           ? UnionView_GetClassNameId(wk->data->unionView)
                           : 0;
    if (classId != currentClass) {
        MsgData *bank = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_TRAINER_CLASS_NAMES, HEAPID_USER);
        GFL_MsgDataLoadRawStr(bank, currentClass, className, SDL_arraysize(className));
        GFL_MsgDataFree(bank);
        classId = currentClass;
    }
    if (personalityId != wk->data->personality) {
        GFL_MsgDataLoadRawStr(wk->msgData, 35 + wk->data->personality, personality, SDL_arraysize(personality));
        personalityId = wk->data->personality;
    }
    if (!greetingLoaded || !PMSData_Equals(&greetingData, &wk->data->greeting)) {
        StrBuf *text = PMSData_ToString(&wk->data->greeting, HEAPID_USER);
        GFL_StrBufStoreString(text, greeting, SDL_arraysize(greeting));
        GFL_StrBufFree(text);
        greetingData = wk->data->greeting;
        greetingLoaded = true;
    }
}

static void Sidebar(TrainerCardWork *wk) {
    char text[80];
    const float left = side.x + PC_UI_SPACE_LG, right = side.x + side.width - PC_UI_SPACE_LG;
    PcUiFrame_SubPanel(side);
    PcUi_BoxText(font, wk->data->name, (PcUiRect){ side.x, side.y + 14, side.width, 46 }, PC_UI_SPACE_LG, PC_UI_DEFAULT_COLOR,
                 PC_UI_TEXT_HERO_VALUE);
    PcUi_LineCenteredLabel(font, "POKÉMON TRAINER", left, side.y + 64, right, PC_UI_MUTED, PC_UI_TEXT_STAT_VALUE);
    Picture(side.x + (side.width - 240) / 2, side.y + 100, 240, 264, 0, 0, 80, 88, 1);
    SDL_snprintf(text, sizeof(text), "ID No. %05u", wk->data->trainerId);
    PcUi_LineCenteredLabel(font, text, left, side.y + 380, right, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_VALUE);
    u32 count = 0;
    for (u32 i = 0; i < 8; i++)
        count += (wk->data->badges >> i) & 1;
    SDL_snprintf(text, sizeof(text), "%u / 8 BADGES", count);
    PcUi_LineCenteredLabel(font, text, left, side.y + 418, right, PcUi_Category()->accent, PC_UI_TEXT_BODY);
    SDL_snprintf(text, sizeof(text), "%u / 5 CARD STARS", wk->data->stars);
    PcUi_LineCenteredLabel(font, text, left, side.y + 450, right, PC_UI_MUTED, PC_UI_TEXT_STAT_LABEL);
}

static void Profile(TrainerCardWork *wk) {
    char text[80];
    TrainerCardData *data = wk->data;
    const float half = SDL_floorf((lw - PC_UI_SPACE_LG) / 2), second = lx + half + PC_UI_SPACE_LG;
    PcUi_LineLabel(font, "TRAINER PROFILE", lx, upper.y + 14, lr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_SECTION);
    SDL_snprintf(text, sizeof(text), "$%u", data->money);
    PcUi_StatCard(font, "MONEY", text, (PcUiRect){ lx, upper.y + 62, half, 68 });
    if (data->hasPokedex)
        SDL_snprintf(text, sizeof(text), "%u", data->seenCount);
    else
        SDL_strlcpy(text, "—", sizeof(text));
    PcUi_StatCard(font, "POKÉDEX SEEN", text, (PcUiRect){ second, upper.y + 62, half, 68 });
    SDL_snprintf(text, sizeof(text), "%u:%02u", data->playTime ? PlayTime_GetHours(data->playTime) : data->playHours,
                 data->playTime ? PlayTime_GetMinutes(data->playTime) : data->playMinutes);
    PcUi_StatCard(font, "PLAY TIME", text, (PcUiRect){ lx, upper.y + 150, half, 68 });
    SDL_snprintf(text, sizeof(text), "%04u-%02u-%02u", data->startYear + 2000, data->startMonth, data->startDay);
    PcUi_StatCard(font, "ADVENTURE STARTED", text, (PcUiRect){ second, upper.y + 150, half, 68 });
    PcUi_LineLabel(font, "GREETING", lx, lower.y + 14, lr - 160, PcUi_Category()->accent, PC_UI_TEXT_SECTION);
    if (data->canEdit)
        Button("EDIT", lr - 142, lower.y + 10, 142, profileCursor == 0, ACTION_PROFILE);
    PcUi_RoleParagraph(font, greeting, lx, lower.y + 54, lr, lower.y + 112, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    PcUi_LineLabel(font, "CLASS", lx, lower.y + 120, lx + half, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_CAPTION);
    PcUi_LineLabel(font, "NATURE", second, lower.y + 120, lr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_CAPTION);
    const PcUiRect classRect = { lx, lower.y + 146, half, 36 }, natureRect = { second, lower.y + 146, half, 36 };
    if (data->canEdit) {
        PcUi_SkinControl(PC_MENU_BUTTON, classRect, profileCursor == 1, (PcUiAction){ PC_UI_ACTION_MENU, 1 });
        PcUi_SkinControl(PC_MENU_BUTTON, natureRect, profileCursor == 2, (PcUiAction){ PC_UI_ACTION_MENU, 2 });
    }
    PcUi_BoxText(font, className, classRect, PC_UI_SPACE_MD, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
    PcUi_BoxText(font, personality, natureRect, PC_UI_SPACE_MD, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
}

static u32 RecordRows(TrainerCardWork *wk, u8 *rows) {
    u32 count = 0;
    for (u32 i = 0; i < wk->rowCount; i++) {
        u32 row = wk->rows[i];
        if (row != 3 && row != 5)
            rows[count++] = row;
    }
    return count;
}

static void Record(TrainerCardWork *wk, u32 row, u16 *label, char *value, size_t size) {
    static const u8 labels[] = {
        5, 6, 7, 7, 8, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 22, 23, 19, 24, 25, 26, 20, 21
    };
    TrainerCardData *data = wk->data, *own = wk->ownData;
    GFL_StrBufStoreString(wk->labels[labels[row]], label, 128);
    u32 number = 0;
    switch (row) {
    case 0:
        SDL_snprintf(value, size, "%05u", data->trainerId);
        return;
    case 1:
        SDL_snprintf(value, size, "%u:%02u", data->playTime ? PlayTime_GetHours(data->playTime) : data->playHours,
                     data->playTime ? PlayTime_GetMinutes(data->playTime) : data->playMinutes);
        return;
    case 2:
        SDL_snprintf(value, size, "%04u-%02u-%02u", data->startYear + 2000, data->startMonth, data->startDay);
        return;
    case 4:
        if (data->clearMonth)
            SDL_snprintf(value, size, "%04u-%02u-%02u %02u:%02u", data->clearYear + 2000, data->clearMonth,
                         data->clearDay, data->clearHour, data->clearMinute);
        else
            SDL_strlcpy(value, "Not yet entered", size);
        return;
    case 6:
        number = data->timesLinked;
        break;
    case 7:
        number = data->linkBattles;
        break;
    case 8:
        number = data->linkBattleWins;
        break;
    case 9:
        number = data->linkBattleLosses;
        break;
    case 10:
        number = data->linkTrades;
        break;
    case 11:
        number = data->wildEncounters;
        break;
    case 12:
        number = data->trainersBattled;
        break;
    case 13:
        number = data->passerbyCount;
        break;
    case 14:
        number = data->feelingChecks;
        break;
    case 15:
        number = data->passPowerCount;
        break;
    case 16:
        number = own->funfestMissions;
        break;
    case 17:
        number = own->movieShoots;
        break;
    case 18:
        number = data->musicalPerformances;
        break;
    case 19:
        number = own->pwtWins;
        break;
    case 20:
    case 21: {
        StrBuf *name = GFL_StrBufCreate(24, wk->heapId);
        GFL_StrBufLoadFixedString(name, own->avenueName, 23);
        GFL_WordSetSetStrbuf(wk->wordSet, 7, name, 0, 0, 0);
        GFL_WordSetFormatStrbuf(wk->wordSet, wk->tmpBuf, wk->labels[labels[row]]);
        GFL_StrBufStoreString(wk->tmpBuf, label, 128);
        GFL_StrBufFree(name);
        if (row == 20) {
            value[0] = 0;
            return;
        }
        number = own->recommendedCustomers;
        break;
    }
    case 22:
        number = data->palParkHighScore;
        break;
    case 23:
        number = data->battleTestHighScore;
        break;
    }
    SDL_snprintf(value, size, "%u", number);
}

static void Records(TrainerCardWork *wk) {
    u8 rows[TRCARD_ROW_MAX];
    u32 count = RecordRows(wk, rows);
    if (!count)
        return;
    recordCursor = SDL_min(recordCursor, count - 1);
    recordStart = PcUi_ListStart(recordStart, recordCursor, 5, count);
    PcUi_LineLabel(font, "ADVENTURE RECORDS", lx, upper.y + 14, lr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_SECTION);
    for (u32 i = 0; i < 5 && recordStart + i < count; i++) {
        u16 label[128];
        char value[80];
        u32 index = recordStart + i;
        const float y = upper.y + 56 + i * 40;
        Record(wk, rows[index], label, value, sizeof(value));
        PcUi_SkinControl(PC_MENU_LIGHT_ROW, (PcUiRect){ lx, y, lw, 34 }, index == recordCursor,
                         (PcUiAction){ PC_UI_ACTION_ROW, (int)index });
        PcUi_LineText(font, label, lx + 16, y + 6, lx + 400, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_STAT_VALUE);
        PcUi_RightLabel(font, value, lx + 410, y + 6, lr - 14, y + 34, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_STAT_VALUE);
    }
    u16 label[128];
    char value[80];
    Record(wk, rows[recordCursor], label, value, sizeof(value));
    PcUi_RoleParagraph(font, label, lx, lower.y + 14, lr, lower.y + 72, PcUi_Category()->accent, PC_UI_TEXT_BODY);
    PcUi_LineLabel(font, value, lx, lower.y + 80, lr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_CARD_TITLE);
    SDL_snprintf(value, sizeof(value), "%u / %u RECORDS", recordCursor + 1, count);
    PcUi_LineLabel(font, value, lx, lower.y + lower.height - 40, lx + 280, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_LABEL);
    PcUi_RightLabel(font, "Up / Down to browse", lx + 290, lower.y + lower.height - 40, lr, lower.y + lower.height - 12,
                    PC_UI_MUTED, PC_UI_TEXT_LABEL);
}

static void Badges(TrainerCardWork *wk) {
    PcUi_LineLabel(font, "UNOVA GYM BADGES", lx, upper.y + 14, lr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_SECTION);
    // Eight tiles, four to a row, with gutters of 8
    const float tile = SDL_floorf((lw - 3 * PC_UI_SPACE_SM) / 4);
    for (u32 i = 0; i < 8; i++) {
        float x = lx + (i % 4) * (tile + PC_UI_SPACE_SM), y = upper.y + 56 + (i / 4) * 92;
        bool obtained = (wk->data->badges & (1u << i)) != 0;
        // The badges come up in their order
        static u8 tiles;
        const float in = PcUi_Shown(&tiles, i, i * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUi_SkinControl(PC_MENU_LIGHT_ROW, (PcUiRect){ x, y, tile, 84 }, i == badgeCursor,
                         (PcUiAction){ PC_UI_ACTION_ROW, (int)i });
        Picture(x + 12, y + 10, BADGE_WIDTH, BADGE_HEIGHT, i * BADGE_WIDTH, 96, BADGE_WIDTH, BADGE_HEIGHT,
                obtained ? 1 : 0.25f);
        PcUi_LineLabel(font, badgeNames[i], x + 54, y + 22, x + tile - 6, PC_UI_INK, PC_UI_TEXT_CAPTION);
        PcUi_LineLabel(font, obtained ? "EARNED" : "NOT YET", x + 54, y + 46, x + tile - 6, PC_UI_INK_MUTED,
                       PC_UI_TEXT_KEY_HINT);
        PcUi_MotionEnd(motion, 0, (1 - in) * PC_UI_MOTION_TRAVEL, in);
    }
    bool obtained = (wk->data->badges & (1u << badgeCursor)) != 0;
    char text[80];
    SDL_snprintf(text, sizeof(text), "%s BADGE", badgeNames[badgeCursor]);
    PcUi_LineLabel(font, text, lx, lower.y + 14, lr, PcUi_Category()->accent, PC_UI_TEXT_VALUE);
    if (obtained) {
        TimeSigBadgeDate date = TimeSigSave_GetBadgeDate(getTimeSigSaveBlock(wk->param->gameData), badgeCursor);
        SDL_snprintf(text, sizeof(text), "Obtained %04u-%02u-%02u", date.year + 2000, date.month, date.day);
        PcUi_LineLabel(font, text, lx, lower.y + 52, lr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        u16 description[256];
        GFL_MsgDataLoadRawStr(wk->msgData, 90 + badgeCursor * 3, description, SDL_arraysize(description));
        PcUi_RoleParagraph(font, description, lx, lower.y + 92, lr, lower.y + 142, PC_UI_WHITE, PC_UI_TEXT_LABEL);
        GFL_MsgDataLoadRawStr(wk->msgData, 65 + badgeCursor * 3, description, SDL_arraysize(description));
        PcUi_LineText(font, description, lx, lower.y + 152, lr, PC_UI_MUTED, PC_UI_TEXT_STAT_VALUE);
    } else {
        PcUi_LineLabel(font, "This badge has not been obtained yet.", lx, lower.y + 60, lr, PC_UI_DEFAULT_COLOR,
                       PC_UI_TEXT_BODY);
        PcUi_LineLabel(font, "Defeat its Gym Leader to add it to your card.", lx, lower.y + 110, lr, PC_UI_MUTED,
                       PC_UI_TEXT_STAT_VALUE);
    }
}

// The Medal Rally: what the card's rank opens in the game (overlay 187), with the count of each kind for the player's own
static void Medals(TrainerCardWork *wk) {
    const TrainerCardData *data = wk->data;
    const float half = SDL_floorf((lw - PC_UI_SPACE_LG) / 2), second = lx + half + PC_UI_SPACE_LG;
    char text[80];
    u16 words[256];
    PcUi_LineLabel(font, "MEDAL RALLY", lx, upper.y + 14, lr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_SECTION);
    SDL_snprintf(text, sizeof(text), "%u / %u", data->medalCount, MEDAL_COUNT);
    PcUi_StatCard(font, "MEDALS RECEIVED", text, (PcUiRect){ lx, upper.y + 52, half, 68 });
    PcMedal_Text(TEXT_BANK_MEDAL_RANKS, SDL_min(data->medalRank, MEDAL_RANK_MAX), words, SDL_arraysize(words));
    PcUi_StatCard(font, "RANK", "", (PcUiRect){ second, upper.y + 52, half, 68 });
    PcUi_LineText(font, words, second, upper.y + 78, lr, PC_UI_INK, PC_UI_TEXT_CARD_TITLE);
    MedalBox *box = SaveControl_GetMedalBox(GameData_GetSaveControl(wk->param->gameData));
    for (u32 i = 0; data->canEdit && i < PC_MEDAL_KINDS; i++) {
        const float x = i % 2 ? second : lx, y = upper.y + 136 + i / 2 * 38;
        PcUi_LineLabel(font, PcMedalKindNames[i], x, y + 2, x + half - 100, PC_UI_MUTED, PC_UI_TEXT_CAPTION);
        SDL_snprintf(text, sizeof(text), "%u / %u", PcMedal_KindReceived(box, i), PcMedal_KindCount(i));
        PcUi_RightLabel(font, text, x + half - 100, y, x + half, y + 24, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
    }
    PcUi_LineLabel(font, "FAVORITE MEDAL", lx, lower.y + 14, lr, PcUi_Category()->accent, PC_UI_TEXT_SECTION);
    if (data->lastMedal >= MEDAL_COUNT) {
        PcUi_LineLabel(font, data->medalCount ? "None chosen." : "No medals yet.", lx, lower.y + 60, lr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        PcUi_LineLabel(font, data->medalCount ? "Choose one in the Medal Box, in the Bag's Key Items." : "Mr. Medal hands them over in Pokémon Centers.",
                       lx, lower.y + 110, lr, PC_UI_MUTED, PC_UI_TEXT_STAT_VALUE);
        return;
    }
    const float left = lx + 3 * PC_MEDAL_WIDTH + PC_UI_SPACE_LG;
    PcMedal_CopyPicture(PcMedal_Picture(data->lastMedal), pictures + MEDAL_LEFT, 256);
    Picture(lx, lower.y + 48, 3 * PC_MEDAL_WIDTH, 3 * PC_MEDAL_HEIGHT, MEDAL_LEFT, 0, PC_MEDAL_WIDTH, PC_MEDAL_HEIGHT, 1);
    PcMedal_Text(TEXT_BANK_MEDAL_NAMES, data->lastMedal, words, SDL_arraysize(words));
    PcUi_LineText(font, words, left, lower.y + 52, lr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_CARD_TITLE);
    SDL_snprintf(text, sizeof(text), "%s  ·  Received %04u-%02u-%02u", PcMedalKindNames[PcMedal_Kind(data->lastMedal)],
                 data->medalYear + 2000, data->medalMonth, data->medalDay);
    PcUi_LineLabel(font, text, left, lower.y + 86, lr, PC_UI_MUTED, PC_UI_TEXT_CAPTION);
    PcMedal_Text(TEXT_BANK_TITLE_11, data->lastMedal, words, SDL_arraysize(words));
    PcUi_RoleParagraph(font, words, left, lower.y + 112, lr, lower.y + 194, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
}

static void Signature(TrainerCardWork *wk) {
    PcUi_LineLabel(font, "TRAINER SIGNATURE", lx, upper.y + 14, lr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_SECTION);
    // The paper: pale, so the ink shows
    PcUi_CutPanel(signatureRect.x - 2, signatureRect.y - 2, signatureRect.width + 4, signatureRect.height + 4, 6,
                  PcUi_Category()->pale, 1, PcUi_Category()->accent, 2, -0.39f);
    for (u32 y = 0; y < 64; y++)
        for (u32 x = 0; x < 192; x++) {
            u32 source = (y / 8 * 24 + x / 8) * 64 + (y & 7) * 8 + (x & 7);
            pictures[(160 + y) * 256 + x] = wk->signPixels[source] ? 0x98c4 : 0;
        }
    Picture(signatureRect.x, signatureRect.y, signatureRect.width, signatureRect.height, 0, 160, 192, 64, 1);
    PcUi_LineLabel(font, "MAKE IT YOURS", lx, lower.y + 14, lr, PcUi_Category()->accent, PC_UI_TEXT_SECTION);
    PcUi_LineLabel(font, "Draw with the mouse inside the signature box.", lx, lower.y + 56, lr, PC_UI_DEFAULT_COLOR,
                   PC_UI_TEXT_BODY);
    PcUi_LineLabel(font, "Your signature is kept when you close this screen.", lx, lower.y + 90, lr, PC_UI_MUTED,
                   PC_UI_TEXT_LABEL);
    if (wk->data->canEdit) {
        const float width = SDL_floorf((lw - 3 * PC_UI_SPACE_SM) / 4), y = lower.y + lower.height - PC_UI_SPACE_LG - 36;
        Button("PEN", lx, y, width, !erase, ACTION_PEN);
        Button("ERASER", lx + (width + PC_UI_SPACE_SM), y, width, erase, ACTION_ERASER);
        Button("CLEAR", lx + 2 * (width + PC_UI_SPACE_SM), y, width, false, ACTION_CLEAR);
        Button(canUndo ? "UNDO" : "UNDO —", lx + 3 * (width + PC_UI_SPACE_SM), y, width, false, canUndo ? ACTION_UNDO : 0);
    }
}

static void DrawGreetings(PMSSelectNativeState *state) {
    font = state->font;
    PcUi_BeginControls(state->font, (state->menu ? PAGE_COUNT + 1 : PAGE_COUNT));
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "TRAINER", "GREETING", NULL, PC_UI_CATEGORY_TRAINER,
                                          "Up/Down: Browse   {A}: Choose or edit a phrase");
    PcUiFrame_SubPanel(frame.left);
    PcUiFrame_SubPanel(frame.right);
    const PcUiRect l = frame.left, r = frame.right;
    const float left = l.x + PC_UI_SPACE_LG, width = l.width - 2 * PC_UI_SPACE_LG;
    const float rx = r.x + PC_UI_SPACE_LG, rw = r.width - 2 * PC_UI_SPACE_LG;
    PcUi_LineLabel(font, "SAVED GREETINGS", left, l.y + 14, left + width, PcUi_Category()->accent, PC_UI_TEXT_SECTION);
    for (u32 i = 0; i < 3 && state->top + i < state->count; i++) {
        float y = l.y + 56 + i * 120;
        bool selected = state->cursor == state->top + i;
        PcUi_SkinControl(
            PC_MENU_LIGHT_ROW, (PcUiRect){ left, y, width, 112 }, selected,
            (PcUiAction){ state->ready && !state->menu ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, (int)(state->top + i) });
        char number[40];
        SDL_snprintf(number, sizeof(number), "%02u", state->top + i + 1);
        PcUi_LineLabel(font, number, left + 17, y + 13, left + 67, PC_UI_INK, PC_UI_TEXT_STAT_LABEL);
        if (state->empty[i])
            PcUi_LineLabel(font, "Create a new greeting", left + 83, y + 30, left + width - 24, PC_UI_INK, PC_UI_TEXT_VALUE);
        else
            PcUi_RoleParagraph(font, state->phrases[i], left + 83, y + 16, left + width - 24, y + 104, PC_UI_INK,
                               PC_UI_TEXT_BODY);
    }
    PcUi_LineLabel(font, "GREETING", rx, r.y + 14, rx + rw, PcUi_Category()->accent, PC_UI_TEXT_SECTION);
    PcUi_LineLabel(font, "Choose a saved phrase", rx, r.y + 58, rx + rw, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
    PcUi_LineLabel(font, "or create your own.", rx, r.y + 87, rx + rw, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
    AppTaskMenuNativeState menu;
    if (AppTaskMenu_GetNativeState(state->menu, &menu)) {
        for (u32 i = 0; i < menu.count; i++) {
            const PcUiRect rect = { rx, r.y + 190 + i * 44, rw, 36 };
            static u8 answers;
            const float in = PcUi_Shown(&answers, i, i * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
            const PcUiMotion motion = PcUi_MotionBegin();
            PcUi_SkinControl(PC_MENU_BUTTON, rect, i == menu.cursor,
                             (PcUiAction){ menu.ready ? PC_UI_ACTION_MENU : PC_UI_ACTION_NONE, (int)i });
            PcUi_BoxText(font, menu.labels[i], rect, 12, PC_UI_WHITE, PC_UI_TEXT_BODY);
            PcUi_MotionEnd(motion, (1 - in) * PC_UI_MOTION_TRAVEL, 0, in);
        }
    }
}

bool PcTrainerUi_Draw(void) {
    TrainerCardWork *wk = TrainerCard_GetNativeWork();
    PMSSelectNativeState phrases;
    if (!wk) {
        owner = NULL;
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
        DrawGreetings(&phrases);
        return true;
    }
    if (owner != wk) {
        owner = wk;
        page = wk->side ? PAGE_RECORDS : PAGE_PROFILE;
        recordCursor = recordStart = badgeCursor = profileCursor = 0;
        classId = personalityId = ~0u;
        greetingLoaded = false;
        erase = signing = canUndo = false;
        LoadPortrait(wk);
    }
    PcUi_BeginControls(wk, page);
    font = wk->font;
    RefreshText(wk);
    // Section 13: the five pages are tabs across the content; the left column holds the page, in an upper and a
    // lower panel, and the right the trainer. The Trainer Card is green.
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "TRAINER", "CARD", NULL, PC_UI_CATEGORY_TRAINER,
                                          page == PAGE_SIGNATURE ? "{L}/{R}: Tabs   E: Pen/Eraser   Mouse: Sign"
                                                                 : "{L}/{R}: Tabs   Arrows: Browse   {A}: Select");
    enum { TAB_HEIGHT = 36 };
    for (u32 i = 0; i < PAGE_COUNT; i++)
        PcUi_Tab(font, tabs[i], PcUi_TabRect(frame.content, PAGE_COUNT, i), page == i, (PcUiAction){ PC_UI_ACTION_TAB, (int)i });
    Columns(frame, frame.content.y + TAB_HEIGHT + PC_UI_SPACE_MD);
    PcUiFrame_SubPanel(upper);
    PcUiFrame_SubPanel(lower);
    // The trainer in the right column stays while the page beside it turns
    PcUiFrame_Page(page, (PcUiRect){ upper.x, upper.y, upper.width, lower.y + lower.height - upper.y });
    Sidebar(wk);
    if (page == PAGE_PROFILE)
        Profile(wk);
    else if (page == PAGE_RECORDS)
        Records(wk);
    else if (page == PAGE_BADGES)
        Badges(wk);
    else if (page == PAGE_MEDALS)
        Medals(wk);
    else
        Signature(wk);
    SDL_memcpy(PcUiTextures + PC_UI_PICTURE_BASE, pictures, sizeof(pictures));
    return true;
}

static void ProfileAction(void) {
    static const TrainerCardNativeAction actions[] = { TRCARD_NATIVE_GREETING, TRCARD_NATIVE_APPEARANCE,
                                                       TRCARD_NATIVE_PERSONALITY };
    TrainerCard_NativeAction(actions[profileCursor]);
}

Uint16 PcTrainerUi_FilterKeys(Uint16 keys) {
    if (!PcTrainerUi_IsActive()) {
        pendingKeys = 0;
        previousKeys = PC_UI_KEYS_CARRIED;
        repeat = (PcUiRepeat){ .previous = PC_UI_KEYS_CARRIED };
        pendingPage = pendingRow = pendingMenu = -1;
        owner = NULL;
        return keys;
    }
    keys |= pendingKeys;
    pendingKeys = 0;
    Uint16 pressed = keys & ~previousKeys;
    previousKeys = keys;
    const Uint16 moves = PcUiRepeat_Read(&repeat, keys);
    TrainerCardWork *wk = TrainerCard_GetNativeWork();
    if (!wk) {
        PMSSelectNativeState state;
        if (PMSSelect_GetNativeState(&state)) {
            if (pendingRow >= 0 && PMSSelect_NativeSelect(pendingRow))
                keys |= PAD_BUTTON_A;
            AppTaskMenuNativeState menu;
            if (pendingMenu >= 0 && AppTaskMenu_GetNativeState(state.menu, &menu) && menu.ready &&
                (u32)pendingMenu < menu.count) {
                AppTaskMenu_SetCursorPos(state.menu, pendingMenu);
                keys |= PAD_BUTTON_A;
            }
        }
        pendingRow = pendingMenu = -1;
        GCTX_HIDSetUsingTouch(FALSE);
        return keys;
    }
    if (!TrainerCard_NativeReady())
        return 0;
    if (pressed & PAD_BUTTON_R)
        pendingPage = (page + 1) % PAGE_COUNT;
    if (pressed & PAD_BUTTON_L)
        pendingPage = (page + PAGE_COUNT - 1) % PAGE_COUNT;
    if (pendingPage >= 0 && pendingPage < PAGE_COUNT) {
        if ((u32)pendingPage != page)
            PcUi_Sound(PC_UI_SOUND_PAGE);
        page = pendingPage;
        signing = false;
        TrainerCard_NativeSign(0, 0, FALSE, FALSE);
    }
    pendingPage = -1;
    const u32 profile = profileCursor, record = recordCursor, badge = badgeCursor;
    // A card that cannot be edited draws none of the three
    if (page == PAGE_PROFILE && wk->data->canEdit) {
        // EDIT (0) stands on the right, over NATURE (2), with CLASS (1) to NATURE's left
        if (profileCursor && (moves & (PAD_KEY_LEFT | PAD_KEY_RIGHT)))
            profileCursor ^= 3;
        else if (profileCursor != 1 && (moves & (PAD_KEY_UP | PAD_KEY_DOWN)))
            profileCursor ^= 2;
        if (pressed & PAD_BUTTON_A)
            ProfileAction();
    } else if (page == PAGE_RECORDS) {
        u8 rows[TRCARD_ROW_MAX];
        u32 count = RecordRows(wk, rows);
        recordCursor = PcUi_GridMove(recordCursor, count, 1, moves);
        if (pendingRow >= 0 && (u32)pendingRow < count)
            recordCursor = pendingRow;
    } else if (page == PAGE_BADGES) {
        badgeCursor = PcUi_GridMove(badgeCursor, 8, 4, moves);
        if (pendingRow >= 0 && pendingRow < 8)
            badgeCursor = pendingRow;
    }
    if (profileCursor != profile || recordCursor != record || badgeCursor != badge)
        PcUi_Sound(PC_UI_SOUND_MOVE);
    pendingRow = -1;
    GCTX_HIDSetUsingTouch(FALSE);
    return keys & PAD_BUTTON_B;
}

bool PcTrainerUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    if (!PcTrainerUi_IsActive())
        return false;
    TrainerCardWork *wk = TrainerCard_GetNativeWork();
    if (event->type == SDL_EVENT_KEY_DOWN || event->type == SDL_EVENT_MOUSE_WHEEL) {
        pendingKeys |= PcUi_MenuEventKey(event);
        if (PcUi_HostShortcut(event, SDL_SCANCODE_TAB))
            pendingKeys |= PAD_BUTTON_R;
        if (PcUi_HostShortcut(event, SDL_SCANCODE_E) && wk && page == PAGE_SIGNATURE) {
            erase = !erase;
            PcUi_Sound(PC_UI_SOUND_CHOOSE);
        }
        return true;
    }
    if (event->type == SDL_EVENT_MOUSE_BUTTON_UP && event->button.button == SDL_BUTTON_LEFT) {
        signing = false;
        TrainerCard_NativeSign(0, 0, FALSE, FALSE);
        return true;
    }
    bool down = event->type == SDL_EVENT_MOUSE_BUTTON_DOWN && event->button.button == SDL_BUTTON_LEFT;
    bool motion = event->type == SDL_EVENT_MOUSE_MOTION && signing;
    if (!down && !motion)
        return false;
    float x, y;
    if (!PcVideo_PointerLogical(video, motion ? event->motion.x : event->button.x,
                                motion ? event->motion.y : event->button.y, PC_UI_ANCHOR_FRAME, &x, &y))
        return true;
    if (wk && page == PAGE_SIGNATURE && wk->data->canEdit &&
        PcUi_Contains((PcUiShape){ .rect = signatureRect }, x, y)) {
        if (down) {
            SDL_memcpy(undoSign, wk->signPixels, sizeof(undoSign));
            canUndo = true;
            signing = true;
        }
        TrainerCard_NativeSign((x - signatureRect.x) * 192 / signatureRect.width,
                               (y - signatureRect.y) * 64 / signatureRect.height, signing, erase);
        return true;
    }
    if (motion) {
        TrainerCard_NativeSign(0, 0, FALSE, FALSE);
        return true;
    }
    PMSSelectNativeState state;
    if (!wk && !PMSSelect_GetNativeState(&state))
        return true;
    PcUiAction action = PcUi_PointerAction(video, event, wk ? (void *)wk : (void *)state.font,
                                           wk           ? page
                                           : state.menu ? PAGE_COUNT + 1
                                                        : PAGE_COUNT);
    switch (action.kind) {
    case PC_UI_ACTION_KEY:
        pendingKeys |= action.value;
        break;
    case PC_UI_ACTION_TAB:
        pendingPage = action.value;
        break;
    case PC_UI_ACTION_ROW:
        pendingRow = action.value;
        break;
    case PC_UI_ACTION_MENU:
        if (wk) {
            profileCursor = action.value;
            ProfileAction();
        } else
            pendingMenu = action.value;
        break;
    case PC_UI_ACTION_CUSTOM:
        if (!wk || !wk->data->canEdit)
            break;
        switch (action.value) {
        case ACTION_PROFILE:
            profileCursor = 0;
            ProfileAction();
            break;
        case ACTION_PEN:
            if (erase)
                PcUi_Sound(PC_UI_SOUND_CHOOSE);
            erase = false;
            break;
        case ACTION_ERASER:
            if (!erase)
                PcUi_Sound(PC_UI_SOUND_CHOOSE);
            erase = true;
            break;
        case ACTION_CLEAR:
            SDL_memcpy(undoSign, wk->signPixels, sizeof(undoSign));
            canUndo = true;
            SDL_memset(wk->signPixels, 0, sizeof(wk->signPixels));
            PcUi_Sound(PC_UI_SOUND_CHOOSE);
            break;
        case ACTION_UNDO:
            if (canUndo) {
                SDL_memcpy(wk->signPixels, undoSign, sizeof(undoSign));
                canUndo = false;
                PcUi_Sound(PC_UI_SOUND_CHOOSE);
            }
            break;
        }
        break;
    default:
        break;
    }
    return true;
}
