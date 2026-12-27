// The Pal Pad. The console had a menu of three buttons, and a screen of its own for the roster, a friend's record and
// the player's code, with the messages over them. Here the three buttons are tabs, the roster stays at the left with
// its four pages, and at the right is what belongs to the tab: the friend in hand with their record and code, the name
// and code to register, or the player's own code. The game's questions and their answers stand under that.
#include "app/wifi_note.h"
#include "battle/trainer_data.h"
#include "boot.h"
#include "constants/arc.h"
#include "gfl/arc_util.h"
#include "gfl/heap.h"
#include "gfl/key.h"
#include "gfl/msg.h"
#include "gfl/str.h"
#include "gfl/ui.h"
#include "menu_apps.h"
#include "nnsys/g2d.h"
#include "pml/poke_graphic.h"
#include "save/wifi_list.h"
#include "screens.h"
#include "system/app_menu_common.h"
#include "system/app_taskmenu.h"
#include "system/game_data.h"
#include "system/union_view.h"
#include "system/wordset.h"
#include "text/system/wifi_note.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_widgets.h"

enum {
    TAB_ROSTER,
    TAB_REGISTER,
    TAB_MY_CODE,
    TAB_COUNT,
    // The game's roster: four pages of two columns of four
    PAGE_ROWS = 4,
    PAGE_SIZE = 8,
    PAGE_COUNT = WIFI_LIST_FRIEND_MAX / PAGE_SIZE,
    VIEW_COUNT = 16,
    // The pictures in the port's texture: a trainer's, and under it the sixteen looks of the roster, eight in a row
    TRAINER_SIDE = 96,
    LOOK_SIDE = 32,
    CARD_SIDE = 200,
    RIGHT_WIDTH = 500,
    PAGE_HEIGHT = 36,
    ANSWER_HEIGHT = 36,
    ANSWER_STEP = 42,
    DETAIL_STEP = 37,
    CODE_LENGTH = 12,
    PULSE_TICKS = 40,
};

static WifiNoteNativeState pad;
static WifiList *wifiList;
static Font *font;
static PcUiInput input;
static PcUiWalk walk = { .target = -1 };
// What a click asked for that is not on the game's screen yet: a tab, and a page of the roster or a friend; -1 for none
static int wantedTab = -1, wantedPage = -1, wantedFriend = -1;
static u32 pulse, pulseScreen;
static int shownTab;
static u16 ownTitle[64];
static u16 looks[VIEW_COUNT][LOOK_SIDE * LOOK_SIDE];
static u16 trainer[TRAINER_SIDE * TRAINER_SIDE];
static int trainerClass = -1;
static bool looksLoaded;

// A friend's place in the Wi-Fi list, or -1: the roster has the list's friends without its empty places
static int Friend(int position) {
    for (int i = 0; i < WIFI_LIST_FRIEND_MAX; i++)
        if (WifiList_IsFriendValid(wifiList, i) && position-- == 0)
            return i;
    return -1;
}
static u32 Param(int friend, u32 param) {
    return WifiList_GetFriendParam(wifiList, friend, param);
}
static bool Met(int friend) {
    return Param(friend, WIFI_LIST_FRIEND_GENDER) != WIFI_LIST_GENDER_UNKNOWN;
}
static u32 GenderColor(int friend) {
    static const u32 colors[] = { PC_UI_SYSTEM_BLUE, PC_UI_SYSTEM_RED, PC_UI_SECONDARY };
    return colors[SDL_min(Param(friend, WIFI_LIST_FRIEND_GENDER), 2u)];
}

static int Tab(void) {
    // Leaving moves the menu's cursor to the console's return and close buttons, under which the tab stays
    if (pad.screen == WIFI_NOTE_NATIVE_SELECT)
        return pad.cursor < TAB_COUNT ? (int)pad.cursor : shownTab;
    return pad.screen == WIFI_NOTE_NATIVE_MY_CODE ? TAB_MY_CODE : TAB_ROSTER;
}
// The page of the roster that is shown: beside the code to register the one its friend will be on
static int Page(void) {
    if (pad.screen == WIFI_NOTE_NATIVE_LIST)
        return pad.page;
    if (pad.screen == WIFI_NOTE_NATIVE_INFO)
        return pad.friendPos / PAGE_SIZE;
    return Tab() == TAB_REGISTER ? SDL_min((int)WifiList_CountFriends(wifiList), WIFI_LIST_FRIEND_MAX - 1) / PAGE_SIZE : 0;
}
// The place in hand, or -1 where the roster has no cursor
static int Cursor(void) {
    if (pad.screen == WIFI_NOTE_NATIVE_LIST)
        return pad.cursor < PAGE_SIZE ? (int)(pad.page * PAGE_SIZE + pad.cursor) : -1;
    return pad.screen == WIFI_NOTE_NATIVE_INFO ? pad.friendPos : -1;
}

// A cell of the game's sprites, its middle in the middle of a square picture
static void DecodeCell(const NNSG2dCharacterData *chars, const NNSG2dPaletteData *palette, const NNSG2dCellDataBank *cells, u32 index, u16 *out,
                       int side) {
    const NNSG2dCellData *cell = NNS_G2dGetCellDataByIdx(cells, index);
    const u8 *tiles = chars->pRawData;
    const u16 *colors = palette->pRawData;
    // The first of a cell's sprites lies over those after it
    for (int i = cell ? cell->numOAMAttrs - 1 : -1; i >= 0; i--) {
        GXOamAttr oam;
        NNS_G2dCopyCellAsOamAttr(cell, i, &oam);
        const GXOamShape shape = (GXOamShape)(oam.attr0 | ((u32)oam.attr1 << 16));
        const int width = NNS_G2dGetOamSizeX(&shape), height = NNS_G2dGetOamSizeY(&shape);
        const int left = ((oam.attr1 & 511) ^ 256) - 256, top = ((oam.attr0 & 255) ^ 128) - 128;
        const u32 base = (oam.attr2 & 1023) * (32u << cells->mappingMode);
        for (int y = 0; y < height; y++)
            for (int x = 0; x < width; x++) {
                const int dx = side / 2 + left + x, dy = side / 2 + top + y;
                const int sx = oam.attr1 & 0x1000 ? width - 1 - x : x, sy = oam.attr1 & 0x2000 ? height - 1 - y : y;
                const u32 offset = base + ((sy / 8) * (width / 8) + sx / 8) * 32 + (sy & 7) * 4 + (sx & 7) / 2;
                if (dx < 0 || dx >= side || dy < 0 || dy >= side || offset >= chars->szByte)
                    continue;
                const u32 pixel = (tiles[offset] >> ((sx & 1) * 4)) & 15, color = (oam.attr2 >> 12) * 16 + pixel;
                if (pixel && color * 2 < palette->szByte)
                    out[dy * side + dx] = colors[color] | 0x8000;
            }
    }
}

// The files are those that the game's own roster and record load (wifi_2dchar.c, pokegra.c)
static void LoadLooks(void) {
    NNSG2dPaletteData *palette;
    void *paletteFile = GFL_G2DIOReadNCLR(ARCID_WIFI_UNIONCHAR, 0, &palette, HEAPID_USER);
    for (u32 i = 0; i < VIEW_COUNT; i++) {
        NNSG2dCharacterData *chars;
        NNSG2dCellDataBank *cells;
        NNSG2dAnimBankData *anims;
        void *files[] = { GFL_G2DIOReadOBJNCGR(ARCID_WIFI_UNIONCHAR, i + 1, FALSE, &chars, HEAPID_USER),
                          GFL_G2DIOReadNCER(ARCID_WIFI_UNIONCHAR, i * 2 + 17, FALSE, &cells, HEAPID_USER),
                          GFL_G2DIOReadNANR(ARCID_WIFI_UNIONCHAR, i * 2 + 18, FALSE, &anims, HEAPID_USER) };
        // The second picture of the first animation looks at the player
        const NNSG2dAnimSequenceData *sequence = NNS_G2dGetAnimSequenceByIdx(anims, 0);
        DecodeCell(chars, palette, cells, *(const u16 *)sequence->pAnmFrameArray[1].pContent, looks[i], LOOK_SIDE);
        for (u32 j = 0; j < SDL_arraysize(files); j++)
            GFL_HeapFree(files[j]);
    }
    GFL_HeapFree(paletteFile);
    looksLoaded = true;
}
static void LoadTrainer(int wanted) {
    enum { MAPPING = 2 };
    if (trainerClass == wanted)
        return;
    NNSG2dCharacterData *chars;
    NNSG2dPaletteData *palette;
    NNSG2dCellDataBank *cells;
    const u32 arc = GetTrainerSpriteARCID(FALSE);
    // The still picture's file, which only pokegra.c can name, is the one before the moving picture's
    void *files[] = { GFL_G2DIOReadOBJNCGR(arc, GetTrSpriteCharacter2DatID(wanted, 0) - 1, TRUE, &chars, HEAPID_USER),
                      GFL_G2DIOReadNCLR(arc, GetTrSpritePaletteDatID(wanted, 0), &palette, HEAPID_USER),
                      GFL_G2DIOReadNCER(getUINarcIdx(), AppMenuCommon_GetTrainerSpriteCellFile(MAPPING), FALSE, &cells, HEAPID_USER) };
    SDL_zeroa(trainer);
    DecodeCell(chars, palette, cells, 0, trainer, TRAINER_SIDE);
    for (u32 j = 0; j < SDL_arraysize(files); j++)
        GFL_HeapFree(files[j]);
    trainerClass = wanted;
}
static void DrawPicture(const u16 *pixels, int side, u32 u, u32 v, PcUiRect rect) {
    u16 *atlas = (u16 *)(PcUiTextures + PC_UI_PICTURE_BASE);
    for (int row = 0; row < side; row++)
        SDL_memcpy(atlas + (v + row) * PC_UI_PICTURE_SIDE + u, pixels + row * side, side * sizeof(u16));
    PcUi_Quad(rect.x, rect.y, rect.width, rect.height, -0.45f, 1, 1, 1, PcUi_PictureTexture(), u, v, side, side);
}

static float Middle(PcUiTextRole role, float center) {
    return PcUi_RoleLineTop(font, role, PcUi_Style(role)->scale, center);
}
static void Name(u32 id, float left, float center, float right, u32 color, PcUiTextRole role) {
    PcMenu_Name(font, pad.msgData, id, left, Middle(role, center), right, color, role);
}
// A code's digits in the game's three groups, or a line for each digit that there is not
static void DrawCode(const char *digits, PcUiRect rect, PcUiTextRole role) {
    char text[CODE_LENGTH + 3];
    u32 used = 0;
    for (u32 i = 0; i < CODE_LENGTH; i++) {
        if (i && i % 4 == 0)
            text[used++] = ' ';
        text[used++] = digits ? digits[i] : '-';
    }
    text[used] = 0;
    PcUi_BoxLabel(font, text, rect, PC_UI_SPACE_MD, digits ? PC_UI_WHITE : PC_UI_MUTED, role);
}
static void DrawKey(u64 key, PcUiRect rect, PcUiTextRole role) {
    char digits[CODE_LENGTH + 1];
    SDL_snprintf(digits, sizeof(digits), "%012llu", (unsigned long long)key);
    DrawCode(key ? digits : NULL, rect, role);
}

// What moves, by piece
enum { MOTION_CELL = 0x100, MOTION_FRIEND = 0x200, MOTION_QUESTION = 0x300 };

// What is drawn since from comes up out of x and y, after the pieces before it
static void Rise(PcUiMotion from, unsigned part, unsigned order, float x, float y) {
    const float shown = PcUi_Shown(&input, part, SDL_min(order, 8u) * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
    PcUi_MotionEnd(from, (1 - shown) * x, (1 - shown) * y, shown);
}

static void DrawRoster(PcUiRect area) {
    const int page = Page(), cursor = Cursor();
    const bool free = pad.phase == WIFI_NOTE_NATIVE_INPUT;
    const float cellWidth = (area.width - PC_UI_SPACE_MD) / 2;
    const float cellHeight = SDL_floorf((area.height - PAGE_HEIGHT - PAGE_ROWS * PC_UI_SPACE_MD) / PAGE_ROWS);
    for (int i = 0; i < PAGE_SIZE; i++) {
        const int position = page * PAGE_SIZE + i, friend = Friend(position);
        const PcUiRect cell = { area.x + (i / PAGE_ROWS) * (cellWidth + PC_UI_SPACE_MD), area.y + (i % PAGE_ROWS) * (cellHeight + PC_UI_SPACE_MD),
                                cellWidth, cellHeight };
        const float center = cell.y + cell.height / 2;
        // Another page's cells come up anew
        const unsigned part = MOTION_CELL + page * PAGE_SIZE + i;
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUi_PlateControl(PC_MENU_ROW, cell, position == cursor,
                          (PcUiAction){ friend >= 0 && free ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, position });
        if (friend < 0) {
            Rise(motion, part, i % PAGE_ROWS, -PC_UI_MOTION_TRAVEL, 0);
            continue;
        }
        const PcUiRect look = { cell.x + PC_UI_SPACE_MD, center - LOOK_SIDE, 2 * LOOK_SIDE, 2 * LOOK_SIDE };
        if (Met(friend)) {
            const u32 view = SDL_min(Param(friend, WIFI_LIST_FRIEND_TRAINER_VIEW), VIEW_COUNT - 1u);
            DrawPicture(looks[view], LOOK_SIDE, (i % 8) * LOOK_SIDE, TRAINER_SIDE, look);
        } else
            PcUi_BoxLabel(font, "?", look, 0, PC_UI_MUTED, PC_UI_TEXT_HERO_VALUE);
        const float left = look.x + look.width + PC_UI_SPACE_MD;
        PcUi_LineText(font, WifiList_GetFriendName(wifiList, friend), left, Middle(PC_UI_TEXT_CARD_TITLE, center), cell.x + cell.width - PC_UI_SPACE_MD,
                      GenderColor(friend), PC_UI_TEXT_CARD_TITLE);
        Rise(motion, part, i % PAGE_ROWS, -PC_UI_MOTION_TRAVEL, 0);
    }
    const PcUiRect strip = { area.x, area.y + area.height - PAGE_HEIGHT, area.width, PAGE_HEIGHT };
    for (int i = 0; i < PAGE_COUNT; i++) {
        char number[4];
        SDL_snprintf(number, sizeof(number), "%d", i + 1);
        PcUi_Tab(font, number, PcUi_TabRect(strip, PAGE_COUNT, i), i == page, (PcUiAction){ free ? PC_UI_ACTION_MARK : PC_UI_ACTION_NONE, i });
    }
}

// The game's message at the top of what is left of the right side, and the answers at its foot
static void DrawQuestion(PcUiRect area) {
    AppTaskMenuNativeState menu = { 0 };
    if (pad.menu)
        AppTaskMenu_GetNativeState(pad.menu, &menu);
    const PcUiMotion motion = PcUi_MotionBegin();
    const float answers = area.y + area.height - menu.count * ANSWER_STEP + (ANSWER_STEP - ANSWER_HEIGHT);
    const PcUiTextStyle *style = PcUi_Style(PC_UI_TEXT_VALUE);
    PcUi_Text(font, pad.message, area.x, area.y, area.x + area.width, menu.count ? answers : area.y + area.height, PC_UI_WHITE, style->scale,
              style->font);
    if (menu.count) {
        u32 start = 0;
        PcMenu_Actions(font, pad.menu, &start, (PcUiRect){ area.x, answers, area.width, ANSWER_HEIGHT }, menu.count);
    } else if (pad.phase == WIFI_NOTE_NATIVE_MESSAGE_KEY) {
        const PcUiRect button = { area.x, area.y + area.height - ANSWER_HEIGHT, area.width, ANSWER_HEIGHT };
        PcUi_CenteredButtonLabel(font, "CONTINUE", button, true, true, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
    }
    Rise(motion, MOTION_QUESTION, 0, 0, PC_UI_MOTION_TRAVEL);
}

static void DrawDetail(u32 id, const char *value, PcUiRect area, u32 row) {
    const float top = area.y + row * DETAIL_STEP, center = top + DETAIL_STEP / 2.0f;
    Name(id, area.x, center, area.x + area.width - 120, PC_UI_SECONDARY, PC_UI_TEXT_BODY);
    PcUi_RightLabel(font, value, area.x + area.width / 2, Middle(PC_UI_TEXT_VALUE, center), area.x + area.width, top + DETAIL_STEP, PC_UI_WHITE,
                    PC_UI_TEXT_VALUE);
    PcUi_Fill(area.x, top + DETAIL_STEP - 1, area.width, 1, -0.42f, PC_UI_DIVIDER, 1);
}
static void DrawRecord(int friend, PcUiRect area) {
    char text[32];
    SDL_snprintf(text, sizeof(text), "%u", Param(friend, WIFI_LIST_FRIEND_WINS));
    Name(WifiNote_Text_BattleRecord, area.x, area.y + DETAIL_STEP / 2.0f, area.x + area.width, PcUi_Category()->accent, PC_UI_TEXT_SECTION);
    DrawDetail(WifiNote_Text_Win, text, area, 1);
    SDL_snprintf(text, sizeof(text), "%u", Param(friend, WIFI_LIST_FRIEND_LOSSES));
    DrawDetail(WifiNote_Text_Lose, text, area, 2);
    // The game shows the count that it keeps as draws
    SDL_snprintf(text, sizeof(text), "%u", Param(friend, WIFI_LIST_FRIEND_DRAWS));
    DrawDetail(WifiNote_Text_PokemonTrades, text, area, 3);
    const u32 day = Param(friend, WIFI_LIST_FRIEND_LAST_DAY);
    SDL_snprintf(text, sizeof(text), "%02u/%02u/%04u", Param(friend, WIFI_LIST_FRIEND_LAST_MONTH), day, Param(friend, WIFI_LIST_FRIEND_LAST_YEAR));
    DrawDetail(WifiNote_Text_DateLastPlayed, day ? text : "", area, 4);
}

static void DrawFriend(int friend, PcUiRect area) {
    const PcUiRect card = { area.x, area.y, CARD_SIDE, CARD_SIDE };
    const PcUiMotion motion = PcUi_MotionBegin();
    PcUi_CutPanel(card.x, card.y, card.width, card.height, 10, PC_UI_SPEECH_PAPER, 1, PcUi_Category()->accent, 2, -0.42f);
    if (Met(friend)) {
        LoadTrainer(UnionView_GetTrainerClass(Param(friend, WIFI_LIST_FRIEND_TRAINER_VIEW)));
        DrawPicture(trainer, TRAINER_SIDE, 0, 0, PcUi_CenterRect(card, 2 * TRAINER_SIDE, 2 * TRAINER_SIDE));
    } else
        PcUi_BoxLabel(font, "?", card, 0, PC_UI_INK, PC_UI_TEXT_HERO_VALUE);
    const float left = card.x + card.width + PC_UI_SPACE_LG, right = area.x + area.width;
    PcUi_LineText(font, WifiList_GetFriendName(wifiList, friend), left, Middle(PC_UI_TEXT_SCREEN_TITLE, area.y + 24), right, GenderColor(friend),
                  PC_UI_TEXT_SCREEN_TITLE);
    const u64 key = DWC_GetFriendKey(WifiList_GetFriendData(wifiList, friend));
    if (key) {
        PcUi_LineLabel(font, "FRIEND CODE", left, area.y + 72, right, PC_UI_MUTED, PC_UI_TEXT_LABEL);
        const PcUiRect plate = { left, area.y + 100, right - left, 44 };
        PcUi_Plate(PC_MENU_LIGHT_ROW, plate.x, plate.y, plate.width, plate.height, 0);
        DrawKey(key, plate, PC_UI_TEXT_VALUE);
    }
    const float top = card.y + card.height + PC_UI_SPACE_MD;
    const PcUiRect under = { area.x, top, area.width, area.y + area.height - top };
    if (!pad.message && Met(friend))
        DrawRecord(friend, under);
    // Another friend's card and record fade over; what the game says of them comes up on its own
    Rise(motion, MOTION_FRIEND + (friend << 16), 0, 0, 0);
    if (pad.message)
        DrawQuestion(under);
}

static void DrawField(const char *label, float top, PcUiRect area) {
    PcUi_LineLabel(font, label, area.x, top, area.x + area.width, PC_UI_MUTED, PC_UI_TEXT_LABEL);
    PcUi_Plate(PC_MENU_LIGHT_ROW, area.x, top + 28, area.width, 52, 0);
}
static void DrawRegister(PcUiRect area) {
    Name(WifiNote_Text_RegisterFriendCode, area.x, area.y + 14, area.x + area.width, PcUi_Category()->accent, PC_UI_TEXT_SECTION);
    const float top = area.y + 44;
    DrawField("NAME", top, area);
    DrawField("FRIEND CODE", top + 92, area);
    const PcUiRect name = { area.x, top + 28, area.width, 52 }, code = { area.x, top + 120, area.width, 52 };
    // The game keeps the last entry for as long as it is open; what it says of it comes with a message
    char digits[CODE_LENGTH + 1] = "";
    bool complete = pad.message && pad.enteredCode;
    for (u32 i = 0; i < CODE_LENGTH && complete; i++) {
        const u16 digit = pad.enteredCode[i] >= 0xff10 ? pad.enteredCode[i] - 0xff10 : pad.enteredCode[i] - '0';
        complete = digit < 10;
        digits[i] = (char)('0' + digit);
    }
    if (complete)
        PcUi_BoxText(font, pad.enteredName, name, PC_UI_SPACE_MD, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
    else
        PcUi_BoxLabel(font, "-------", name, PC_UI_SPACE_MD, PC_UI_MUTED, PC_UI_TEXT_CARD_TITLE);
    DrawCode(complete ? digits : NULL, code, PC_UI_TEXT_CARD_TITLE);
    const float under = code.y + code.height + PC_UI_SPACE_XL;
    const PcUiRect rest = { area.x, under, area.width, area.y + area.height - under };
    if (pad.message)
        DrawQuestion(rest);
    else
        PcMenu_Paragraph(font, pad.msgData, WifiNote_Text_ByExchangingFriendCodes, rest.x, rest.y, rest.x + rest.width, rest.y + rest.height,
                         PC_UI_SECONDARY, PC_UI_TEXT_BODY);
}
static void DrawMyCode(PcUiRect area) {
    const u64 key = DWC_CreateFriendKey(WifiList_GetMyUserData(wifiList));
    PcUi_LineText(font, ownTitle, area.x, Middle(PC_UI_TEXT_SECTION, area.y + 14), area.x + area.width, PcUi_Category()->accent, PC_UI_TEXT_SECTION);
    const PcUiRect plate = { area.x, area.y + 44, area.width, 96 };
    PcUi_CutPanel(plate.x, plate.y, plate.width, plate.height, 10, PcUi_Category()->dark, 1, PcUi_Category()->accent, 2, -0.42f);
    DrawKey(key, plate, PC_UI_TEXT_HERO_VALUE);
    PcMenu_Paragraph(font, pad.msgData, key ? WifiNote_Text_ByExchangingFriendCodes : WifiNote_Text_ObtainFriendCodePlease, area.x,
                     plate.y + plate.height + PC_UI_SPACE_XL, area.x + area.width, area.y + area.height, PC_UI_WHITE, PC_UI_TEXT_VALUE);
}

static const char *Hint(void) {
    if (pad.phase == WIFI_NOTE_NATIVE_MENU)
        return "{A}: Select   {B}: Cancel   Up/Down: Choose";
    if (pad.message)
        return "{A}: Continue";
    switch (pad.screen) {
    case WIFI_NOTE_NATIVE_LIST:
        return "{A}: Select   {B}: Back   Arrows: Browse   {L}/{R}: Page   {X}: Close";
    case WIFI_NOTE_NATIVE_INFO:
        return "{B}: Back   Up/Down: Friend   {X}: Close";
    case WIFI_NOTE_NATIVE_MY_CODE:
        return "{B}: Back   {X}: Close";
    default:
        return "{A}: Select   {B}: Back   Left/Right: Browse   {X}: Close";
    }
}

static void DrawPad(void) {
    const u32 count = WifiList_CountFriends(wifiList);
    char counter[32];
    SDL_snprintf(counter, sizeof(counter), "%u/%u FRIENDS", count, WIFI_LIST_FRIEND_MAX);
    const PcUiMenuFrame frame = PcUiFrame_Panel(font, "PAL PAD", NULL, counter, PC_UI_CATEGORY_VERSION, NULL);
    PcUiFrame_Footer(font, Hint(), "", false, false);
    static const u32 tabs[TAB_COUNT] = { WifiNote_Text_CheckFriendRoster, WifiNote_Text_RegisterFriendCode };
    for (u32 i = 0; i < TAB_COUNT; i++) {
        const PcUiRect rect = PcUi_TabRect(frame.content, TAB_COUNT, i);
        u16 text[64];
        if (i == TAB_MY_CODE)
            SDL_memcpy(text, ownTitle, sizeof(text));
        else
            GFL_MsgDataLoadRawStr(pad.msgData, tabs[i], text, SDL_arraysize(text));
        const bool lit = Tab() == (int)i, free = pad.phase == WIFI_NOTE_NATIVE_INPUT;
        PcUi_PlateControl(PC_MENU_TAB, rect, lit, (PcUiAction){ free ? PC_UI_ACTION_TAB : PC_UI_ACTION_NONE, i });
        PcUi_BoxText(font, text, rect, PC_UI_SPACE_MD, lit ? PC_UI_INK : PC_UI_MUTED, PC_UI_TEXT_TAB);
    }
    const float top = frame.content.y + PC_UI_TAB_HEIGHT + PC_UI_SPACE_MD, height = frame.content.y + frame.content.height - top;
    const PcUiRect right = { frame.content.x + frame.content.width - RIGHT_WIDTH, top, RIGHT_WIDTH, height };
    const PcUiRect left = { frame.content.x, top, right.x - PC_UI_SPACE_LG - frame.content.x, height };
    PcUiFrame_SubPanel(left);
    PcUiFrame_SubPanel(right);
    DrawRoster(PcUi_InsetRect(left, PC_UI_SPACE_LG));
    PcUiRect beside = PcUi_InsetRect(right, PC_UI_SPACE_LG);
    if (Tab() == TAB_REGISTER)
        DrawRegister(beside);
    else if (Tab() == TAB_MY_CODE)
        DrawMyCode(beside);
    else {
        // The roster's menu button shows its first friend, before there is a cursor
        const int friend = Friend(SDL_max(Cursor(), 0));
        if (pad.screen == WIFI_NOTE_NATIVE_INFO) {
            // The way to the friends before and after, and which this is among those with a record
            u32 number = 0, met = 0;
            for (int i = 0, each; (each = Friend(i)) >= 0; i++) {
                met += Met(each);
                number += Met(each) && i <= pad.friendPos;
            }
            const PcUiRect foot = { beside.x, beside.y + beside.height - ANSWER_HEIGHT, beside.width, ANSWER_HEIGHT };
            const PcUiRect back = { foot.x, foot.y, 160, foot.height }, next = { foot.x + foot.width - 160, foot.y, 160, foot.height };
            const PcUiActionKind kind = met > 1 ? PC_UI_ACTION_KEY : PC_UI_ACTION_NONE;
            PcUi_CenteredButtonLabel(font, "PREVIOUS", back, false, met > 1, (PcUiAction){ kind, PAD_KEY_UP });
            PcUi_CenteredButtonLabel(font, "NEXT", next, false, met > 1, (PcUiAction){ kind, PAD_KEY_DOWN });
            char text[32];
            SDL_snprintf(text, sizeof(text), "%u/%u", number, met);
            PcUi_BoxLabel(font, text, foot, 160, PC_UI_WHITE, PC_UI_TEXT_VALUE);
        }
        if (friend >= 0)
            DrawFriend(friend, beside);
        else {
            PcUi_LineLabel(font, count ? "NO FRIEND HERE" : "NO FRIENDS REGISTERED", beside.x, Middle(PC_UI_TEXT_SECTION, beside.y + 14),
                           beside.x + beside.width, PcUi_Category()->accent, PC_UI_TEXT_SECTION);
            PcMenu_Paragraph(font, pad.msgData, WifiNote_Text_ByExchangingFriendCodes, beside.x, beside.y + 44, beside.x + beside.width,
                             beside.y + beside.height, PC_UI_WHITE, PC_UI_TEXT_VALUE);
        }
    }
    PcUiFrame_Page(Tab(), right);
}

static const void *Owner(void) {
    if (!WifiNote_GetNativeState(&pad))
        return NULL;
    wifiList = GameData_GetWifiList(pad.gameData);
    font = pad.font;
    shownTab = Tab();
    PcUiInput_Sync(&input, pad.owner, pad.screen * 8 + pad.phase);
    return pad.owner;
}
static void Reset(void) {
    input = (PcUiInput){ 0 };
    walk = (PcUiWalk){ .target = -1 };
    wantedTab = wantedPage = wantedFriend = -1;
    pulse = 0;
    shownTab = TAB_ROSTER;
    ownTitle[0] = 0;
}
static bool Draw(void) {
    if (!looksLoaded)
        LoadLooks();
    if (!ownTitle[0]) {
        WordSet *words = GFL_WordSetSystemCreateDefault(HEAPID_USER);
        StrBuf *title = GFL_StrBufCreate(SDL_arraysize(ownTitle), HEAPID_USER);
        StrBuf *message = GFL_MsgDataLoadStrbufNew(pad.msgData, WifiNote_Text_SFriendCode);
        copyVarForText(words, 0, GetGameDataPlayerInfo(pad.gameData));
        GFL_WordSetFormatStrbuf(words, title, message);
        GFL_StrBufStoreString(title, ownTitle, SDL_arraysize(ownTitle));
        GFL_StrBufFree(message);
        GFL_StrBufFree(title);
        GFL_WordSetSystemFree(words);
    }
    PcUi_BeginControls(input.owner, input.phase);
    DrawPad();
    return true;
}
static bool Event(PcVideo *video, const SDL_Event *event) {
    return PcUiInput_Event(&input, video, event);
}

static void Forget(void) {
    wantedTab = wantedPage = wantedFriend = -1;
    walk = (PcUiWalk){ .target = -1 };
}
// The keys that bring the game to what a click asked for, from any of its screens: back to its menu and to the button
// there, then to the roster's page, and there a touch where the console has the friend
static Uint16 GoToWanted(void) {
    if (pulseScreen != pad.screen) {
        pulseScreen = pad.screen;
        pulse = 0;
        walk = (PcUiWalk){ .target = -1 };
    }
    if (pad.phase != WIFI_NOTE_NATIVE_INPUT)
        return 0;
    if (pad.screen == WIFI_NOTE_NATIVE_SELECT) {
        walk.target = wantedTab;
        const Uint16 keys = PcUiWalk_Keys(&walk, pad.cursor, 0, PAD_KEY_UP, PAD_KEY_DOWN);
        // The name entry comes up in the menu's place, and nothing is to be found after it
        if (wantedTab == TAB_REGISTER && (keys & PAD_BUTTON_A))
            Forget();
        return keys;
    }
    if (pad.screen == WIFI_NOTE_NATIVE_INFO || Tab() != wantedTab)
        return pulse++ % PULSE_TICKS < 2 ? PAD_BUTTON_B : 0;
    if (wantedTab == TAB_ROSTER && wantedPage >= 0 && wantedPage != (int)pad.page) {
        walk.target = wantedPage;
        return PcUiWalk_Keys(&walk, pad.page, 0, PAD_BUTTON_L, PAD_BUTTON_R) & ~PAD_BUTTON_A;
    }
    if (wantedTab == TAB_ROSTER && wantedFriend >= 0) {
        const u32 place = wantedFriend % PAGE_SIZE;
        PcBoot_Tap(place < PAGE_ROWS ? 72 : 184, 48 + 32 * (place % PAGE_ROWS));
    }
    Forget();
    return 0;
}

static Uint16 Filter(Uint16 keys) {
    Uint16 pressed;
    PcUiAction action;
    keys = PcUiInput_Read(&input, keys, &pressed, &action);
    // A click has nothing to wake the cursor from: the game would swallow the first key after a touch
    if (keys || action.kind != PC_UI_ACTION_NONE)
        GCTX_HIDSetUsingTouch(FALSE);
    if (pressed || action.kind != PC_UI_ACTION_NONE)
        Forget();
    if (action.kind == PC_UI_ACTION_TAB)
        wantedTab = action.value;
    else if (action.kind == PC_UI_ACTION_MARK) {
        wantedTab = TAB_ROSTER;
        wantedPage = action.value;
    } else if (action.kind == PC_UI_ACTION_ROW) {
        wantedTab = TAB_ROSTER;
        wantedPage = action.value / PAGE_SIZE;
        wantedFriend = action.value;
    } else if (action.kind == PC_UI_ACTION_MENU)
        walk.target = action.value;
    if (wantedTab >= 0)
        return GoToWanted();
    AppTaskMenuNativeState menu;
    if (pad.menu && AppTaskMenu_GetNativeState(pad.menu, &menu))
        return menu.ready ? PcUiWalk_Keys(&walk, menu.cursor, keys, PAD_KEY_UP, PAD_KEY_DOWN) : keys;
    // The menu's buttons stood one under another, and are side by side here
    if (pad.screen == WIFI_NOTE_NATIVE_SELECT) {
        if (keys & PAD_KEY_LEFT)
            keys |= PAD_KEY_UP;
        if (keys & PAD_KEY_RIGHT)
            keys |= PAD_KEY_DOWN;
    }
    return keys;
}
const PcScreen PcScreenPalPad = { Owner, Reset, Draw, Filter, Event };
