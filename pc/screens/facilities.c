// The battle facilities: the team choice they share, and the Pokémon World Tournament's bracket and win record
#include "app/pokelist.h"
#include "app/wbt_list.h"
#include "app/win_record.h"
#include "battle/regulation.h"
#include "boot.h"
#include "constants/arc.h"
#include "constants/pokemon.h"
#include "constants/text_banks.h"
#include "dex_media.h"
#include "gfl/arc.h"
#include "gfl/arc_util.h"
#include "gfl/heap.h"
#include "gfl/key.h"
#include "gfl/msg.h"
#include "gfl/str.h"
#include "nnsys/g3d.h"
#include "party_view.h"
#include "pml/poke_graphic.h"
#include "save/player_info.h"
#include "screens.h"
#include "text/system/win_record.h"
#include "ui_assets.h"
#include "ui_components.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_widgets.h"

static PcUiInput input;
static unsigned held;
static MsgData *itemNames;

// Up, down, left and right as they repeat while held, for a screen that moves the cursor itself
static Uint16 Directions(Uint16 keys) {
    static Uint16 previous;
    keys &= PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT;
    held = keys == previous ? held + 1 : 0;
    previous = keys;
    return keys && PcUi_RepeatDue(held) ? keys : 0;
}

// What is drawn since from comes up out of x and y, after the pieces before it
static void Rise(PcUiMotion from, unsigned part, unsigned order, float x, float y) {
    const float shown = PcUi_Shown(&input, part, SDL_min(order, 8u) * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
    PcUi_MotionEnd(from, (1 - shown) * x, (1 - shown) * y, shown);
}
// What rises, by screen and piece
enum {
    MOTION_ENTERED = 0x100, MOTION_CHOICE = 0x200, MOTION_RULE = 0x300, MOTION_ORDER = 0x400,
    MOTION_PLAYER = 0x500, MOTION_WINS = 0x600, MOTION_COUNT = 0x700,
    MOTION_CARD = 0x800, MOTION_NAMED = 0x900, MOTION_PLATE = 0xa00, MOTION_FINALIST = 0xb00, MOTION_SPEECH = 0xc00
};

// The team choice: the party's screen (pc/party_view.c) with the order, the rules and the two buttons. The list with
// partners and a time limit, mode 1, is for wireless play and stays the game's own.
enum { TEAM_CONFIRM = 6, TEAM_CANCEL = 7, RULE_COUNT = 6 };
static u16 rules[RULE_COUNT][2][40];
static bool teamOverview, teamBack;
static u32 teamShown;

static PokeListWork *Team(void) {
    PokeListWork *wk = PokeList_GetNativeWork();
    return wk && wk->font && wk->param && PokeList_IsBattle(wk) && wk->param->mode != 1 ? wk : NULL;
}

static void TeamRules(Regulation *regulation) {
    WordSet *words = GFL_WordSetSystemCreateDefault(HEAPID_USER);
    RegulationPrintMsg *text = PokeRegulation_CreatePrintMsg(regulation, words, HEAPID_USER, FALSE);
    for (u32 i = 0; i < RULE_COUNT; i++)
        for (u32 part = 0; part < 2; part++) {
            const u16 *from = GFL_StrBufGetStringPtr(part ? text->value[i] : text->rule[i]);
            // The values begin with a colon and a space
            while (part && (*from == ':' || *from == ' '))
                from++;
            u32 length = 0;
            while (length + 1 < SDL_arraysize(rules[i][part]) && from[length] != 0xffff)
                length++;
            SDL_memcpy(rules[i][part], from, length * sizeof(u16));
            rules[i][part][length] = 0xffff;
        }
    PokeRegulation_FreePrintMsg(text);
    GFL_WordSetSystemFree(words);
}

static void TeamOrder(Font *font, int entry, PcUiRect badge) {
    static const char *const order[] = { "1", "2", "3", "4", "5", "6" };
    PcUi_CutPanel(badge.x, badge.y, badge.width, badge.height, 6, PC_UI_WARNING, 1, PC_UI_BORDER, 2, -0.43f);
    PcUi_BoxLabel(font, order[entry], badge, 0, PC_UI_BORDER, PC_UI_TEXT_CARD_TITLE);
}

static void TeamRow(PokeListWork *wk, const PcPartyView *view, u32 slot, PcUiRect column) {
    int entry = PokeListPlate_GetEntry(wk->plates[slot]);
    const PcUiRect badge = { column.x + 412, column.y + 2 + slot * 89 + 18, 45, 45 };
    // A place in the team that has just been given or changed is lit
    const float lit = PcUi_Changed(&input, MOTION_ORDER + slot, entry, PC_UI_MOTION_FLASH);
    if (entry < POKELIST_ENTRY_ABLE) {
        TeamOrder(wk->font, entry, badge);
        if (lit > 0)
            PcUi_CutPanel(badge.x, badge.y, badge.width, badge.height, 6, PC_UI_PURE_WHITE, 0.5f * lit, PC_UI_BORDER, 0, -0.435f);
    } else if (entry == POKELIST_ENTRY_ABLE)
        PcUi_CutPanel(badge.x, badge.y, badge.width, badge.height, 6, PC_UI_PANEL, 1, PC_UI_PANEL_LINE, 2, -0.43f);
    else
        PcUi_BoxLabel(wk->font, "BANNED", (PcUiRect){ badge.x - 8, badge.y, 76, badge.height }, 0, PC_UI_DANGER,
                      PC_UI_TEXT_CAPTION);
    if (view->members[slot].item) {
        u16 name[40];
        GFL_MsgDataLoadRawStr(itemNames, view->members[slot].item, name, SDL_arraysize(name));
        const float y = column.y + 2 + slot * 89 + 57;
        PcUi_AlignedText(wk->font, name, column.x + 210, y, column.x + 400, y + 22, PC_UI_SECONDARY,
                         PcUi_Style(PC_UI_TEXT_CAPTION)->scale, PcUi_Style(PC_UI_TEXT_CAPTION)->font, 1);
    }
}

// With CONFIRM or CANCEL in hand: the Pokémon entered, in their order, where the one in hand stands otherwise
static void TeamEntered(PokeListWork *wk, const PcPartyView *view) {
    PcUi_RoleLabel(wk->font, "YOUR TEAM", PC_PARTY_DETAIL_X, PC_PARTY_INFO_Y, PC_PARTY_DETAIL_R, PC_PARTY_INFO_Y + 30,
                   PC_UI_MUTED, PC_UI_TEXT_STAT_LABEL);
    // Teams of up to three have a line each; larger ones stand in two columns
    const bool wide = wk->param->regulation->maxCount <= 3;
    for (u32 slot = 0; slot < view->count; slot++) {
        int entry = PokeListPlate_GetEntry(wk->plates[slot]);
        if (entry >= POKELIST_ENTRY_ABLE)
            continue;
        const float x = PC_PARTY_DETAIL_X + (wide ? 0 : entry % 2 * 248);
        const float y = PC_PARTY_INFO_Y + 36 + (wide ? entry : entry / 2) * 68;
        const float right = wide ? PC_PARTY_DETAIL_R - 100 : x + 240;
        const PcUiMotion motion = PcUi_MotionBegin();
        TeamOrder(wk->font, entry, (PcUiRect){ x, y + 12, 36, 36 });
        // The row's own icon, which the list has just drawn into the atlas (pc/party_view.c)
        PcUi_Quad(x + 40, y - 6, 64, 64, -0.45f, 1, 1, 1, PcUi_FontTexture(), 32 + slot * 32, 160, 32, 32);
        u16 name[40];
        char level[16];
        PokeParty_GetParam(view->members[slot].pkm, PKM_PARAM_NICKNAME_RAW, name);
        PcUi_RoleText(wk->font, name, x + 112, y + 6, right, y + 32, PC_UI_WHITE, wide ? PC_UI_TEXT_BODY : PC_UI_TEXT_LABEL);
        SDL_snprintf(level, sizeof(level), "Lv.%u", view->members[slot].level);
        if (!wide) {
            PcUi_RoleLabel(wk->font, level, x + 112, y + 31, right, y + 53, PC_UI_MUTED, PC_UI_TEXT_CAPTION);
            Rise(motion, MOTION_ENTERED + slot, entry, PC_UI_MOTION_TRAVEL, 0);
            continue;
        }
        PcUi_RightLabel(wk->font, level, right, y + 6, PC_PARTY_DETAIL_R, y + 32, PC_UI_WHITE, PC_UI_TEXT_LABEL);
        if (view->members[slot].item) {
            GFL_MsgDataLoadRawStr(itemNames, view->members[slot].item, name, SDL_arraysize(name));
            PcUi_RoleText(wk->font, name, x + 112, y + 33, right, y + 55, PC_UI_SECONDARY, PC_UI_TEXT_CAPTION);
        }
        Rise(motion, MOTION_ENTERED + slot, entry, PC_UI_MOTION_TRAVEL, 0);
    }
}

static void TeamActions(PokeListWork *wk, PokeListNativePhase phase) {
    PokeListNativeMenu menu;
    if (PokeListMenu_GetNativeState(wk->menu, &menu)) {
        for (u32 row = 0; row < menu.count; row++) {
            const PcUiMotion motion = PcUi_MotionBegin();
            PcPartyView_Choice(wk->font, NULL, menu.labels[row], row, row == menu.cursor,
                               (PcUiAction){ PC_UI_ACTION_MENU, (int)row });
            Rise(motion, MOTION_CHOICE + row, row, PC_UI_MOTION_TRAVEL, 0);
        }
        return;
    }
    if (phase == POKELIST_NATIVE_MESSAGE) {
        PcUi_Control((PcUiShape){ .rect = { PC_PARTY_RIGHT_X, PC_PARTY_DETAIL_TOP, PC_PARTY_RIGHT_WIDTH, PC_PARTY_DETAIL_HEIGHT } },
                     (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
        const u16 *message = PokeListMessage_GetNativeText(wk->message);
        if (message)
            PcUi_RoleParagraph(wk->font, message, PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y, PC_PARTY_DETAIL_R,
                               PC_PARTY_DETAIL_Y + 159, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        return;
    }
    for (u32 i = 0; i < RULE_COUNT; i++) {
        const float x = PC_PARTY_DETAIL_X + (i % 2) * 248, y = PC_PARTY_DETAIL_TOP + 10 + (i / 2) * 50;
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUi_RoleText(wk->font, rules[i][0], x, y, x + 232, y + 22, PC_UI_MUTED, PC_UI_TEXT_CAPTION);
        PcUi_RoleText(wk->font, rules[i][1], x, y + 21, x + 232, y + 46, PC_UI_WHITE, PC_UI_TEXT_LABEL);
        Rise(motion, MOTION_RULE + i, i / 2, 0, PC_UI_MOTION_TRAVEL);
    }
    for (int i = 0; i < 2; i++) {
        bool open = phase == POKELIST_NATIVE_BROWSE;
        PcUi_ButtonLabel(wk->font, i ? "CANCEL" : "CONFIRM",
                         (PcUiRect){ PC_PARTY_DETAIL_X + i * 248, PC_PARTY_DETAIL_TOP + PC_PARTY_DETAIL_HEIGHT - 48, 232, 36 },
                         wk->cursorPos == TEAM_CONFIRM + i,
                         open ? (PcUiAction){ PC_UI_ACTION_ROW, TEAM_CONFIRM + i } : (PcUiAction){ 0 });
    }
}

static bool TeamDraw(PokeListWork *wk) {
    PokeListNativePhase phase = PokeList_GetNativePhase(wk);
    if (!itemNames)
        itemNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ITEM_NAMES, HEAPID_SYSTEM);
    if (phase == POKELIST_NATIVE_MENU || phase == POKELIST_NATIVE_MESSAGE)
        teamOverview = false;
    PcPartyView view = { .font = wk->font,
                         .count = PokeParty_GetPkmCount(wk->param->party),
                         .marked = 0xff,
                         .overview = teamOverview,
                         .backView = teamBack,
                         .interactiveRows = phase == POKELIST_NATIVE_BROWSE,
                         .interactiveTabs = phase == POKELIST_NATIVE_BROWSE,
                         .rowAction = PC_UI_ACTION_ROW };
    char section[48];
    SDL_snprintf(section, sizeof(section), "TEAM: %u OF %u ENTERED", (unsigned)wk->enteredCount,
                 (unsigned)wk->param->regulation->maxCount);
    view.section = section;
    if (wk->cursorPos >= 0 && (u32)wk->cursorPos < view.count)
        teamShown = wk->cursorPos;
    teamShown = teamShown < view.count ? teamShown : 0;
    bool onButton = wk->cursorPos >= TEAM_CONFIRM && !teamOverview;
    view.selected = onButton ? 0xff : teamShown;
    for (u32 i = 0; i < view.count; i++)
        PcPartyView_ReadMember(&view.members[i], PokeParty_GetPkm(wk->param->party, i));
    if (!PcPartyView_Draw(&view))
        return true;
    for (u32 i = 0; i < view.count; i++)
        TeamRow(wk, &view, i, PcUiFrame_MenuLayout().left);
    if (onButton)
        TeamEntered(wk, &view);
    PcPartyView_DrawDetails(&view);
    if (teamOverview)
        PcPartyView_DrawMoves(&view);
    else {
        TeamActions(wk, phase);
        const u16 *message = PokeListMessage_GetNativeText(wk->message);
        if (message && phase != POKELIST_NATIVE_MESSAGE && !onButton)
            PcUi_RoleParagraph(wk->font, message, PC_PARTY_NOTE_X, PC_PARTY_NOTE_Y, PC_PARTY_NOTE_R, PC_PARTY_NOTE_Y + 50,
                               PC_UI_MUTED, PC_UI_TEXT_CAPTION);
    }
    PcUiFrame_Footer(wk->font, "Tab: Page   V: Front / Back   {B}: Back", "Select", true, true);
    return true;
}

static Uint16 TeamKeys(PokeListWork *wk, Uint16 keys, Uint16 pressed, PcUiAction action) {
    PokeListNativePhase phase = PokeList_GetNativePhase(wk);
    Uint16 directions = Directions(keys);
    if (keys & PAD_BUTTON_START)
        keys = (keys & ~PAD_BUTTON_START) | PAD_BUTTON_A;
    keys &= ~(PAD_BUTTON_L | PAD_BUTTON_R);
    if (action.kind == PC_UI_ACTION_MENU && PokeListMenu_SetNativeCursor(wk->menu, action.value))
        keys |= PAD_BUTTON_A;
    if (phase != POKELIST_NATIVE_BROWSE)
        return keys;
    keys &= ~(PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT);
    if (pressed & (PAD_BUTTON_L | PAD_BUTTON_R))
        teamOverview = (pressed & PAD_BUTTON_R) != 0;
    if (action.kind == PC_UI_ACTION_TAB)
        teamOverview = action.value;
    int count = PokeParty_GetPkmCount(wk->param->party), at = wk->cursorPos;
    if (action.kind == PC_UI_ACTION_ROW) {
        if (action.value >= TEAM_CONFIRM)
            PcBoot_Tap(action.value == TEAM_CONFIRM ? 136 : 215, 180);
        else if (PokeList_SetNativeCursor(wk, action.value) && !teamOverview)
            keys |= PAD_BUTTON_A;
        return keys;
    }
    if (teamOverview && at >= TEAM_CONFIRM) {
        // The overview has no buttons: A turns back to them first
        if (pressed & (PAD_BUTTON_A | PAD_BUTTON_START))
            teamOverview = false;
        if (directions)
            PokeList_SetNativeCursor(wk, directions & (PAD_KEY_UP | PAD_KEY_LEFT) ? count - 1 : 0);
        return keys & ~PAD_BUTTON_A;
    }
    if (pressed & (PAD_BUTTON_A | PAD_BUTTON_START))
        teamOverview = false;
    if (at < TEAM_CONFIRM) {
        // After the pointer the game hides its cursor and the next key only shows it; here it never was hidden
        if (wk->touch)
            PokeList_SetNativeCursor(wk, at);
        if (directions & PAD_KEY_UP && at > 0)
            PokeList_SetNativeCursor(wk, at - 1);
        else if (directions & PAD_KEY_DOWN && at + 1 < count)
            PokeList_SetNativeCursor(wk, at + 1);
        else if (directions && teamOverview)
            PokeList_SetNativeCursor(wk, directions & (PAD_KEY_UP | PAD_KEY_LEFT) ? count - 1 : 0);
        else if (directions & (PAD_KEY_DOWN | PAD_KEY_RIGHT) && PokeList_SetNativeCursor(wk, count - 1))
            keys |= PAD_KEY_RIGHT; // from the last Pokémon the game's cursor goes to CONFIRM
        else if (directions & PAD_KEY_UP && PokeList_SetNativeCursor(wk, 0))
            keys |= PAD_KEY_LEFT; // and from the first back round to CANCEL
        return keys;
    }
    if (wk->touch && pressed & (PAD_BUTTON_A | PAD_BUTTON_START)) {
        PcBoot_Tap(at == TEAM_CONFIRM ? 136 : 215, 180);
        return keys & ~PAD_BUTTON_A;
    }
    if (at == TEAM_CONFIRM && directions & (PAD_KEY_UP | PAD_KEY_LEFT))
        keys |= PAD_KEY_LEFT;
    else if (at == TEAM_CONFIRM && directions & PAD_KEY_DOWN)
        keys |= PAD_KEY_DOWN;
    else if (directions & PAD_KEY_UP)
        keys |= PAD_KEY_UP;
    else if (directions & PAD_KEY_LEFT)
        keys |= PAD_KEY_LEFT;
    else if (directions)
        keys |= PAD_KEY_RIGHT;
    return keys;
}

static Uint16 TeamFilter(PokeListWork *wk, Uint16 keys, Uint16 pressed, PcUiAction action) {
    const bool overview = teamOverview;
    keys = TeamKeys(wk, keys, pressed, action);
    // The page is the port's own: the game has no sound for turning it
    if (teamOverview != overview)
        PcUi_Sound(PC_UI_SOUND_PAGE);
    return keys;
}

static void TeamOpen(PokeListWork *wk) {
    teamOverview = teamBack = false;
    teamShown = 0;
    PcDexMedia_Free();
    TeamRules(wk->param->regulation);
}

// The pictures of the other two screens, read once as each opens into the screen's own picture (256 by 256)
static u16 *Pictures(void) {
    return (u16 *)(PcUiTextures + PC_UI_PICTURE_BASE);
}
static void Picture(float x, float y, float size, float tint, u32 u, u32 v, u32 side) {
    PcUi_Quad(x, y, size, size, -0.45f, tint, tint, tint, PcUi_PictureTexture(), u, v, side, side);
}

static void ClosesOnPress(void) {
    PcUi_Control((PcUiShape){ .rect = PcUiFrame_MenuLayout().content }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
}

// The tournament's win record: the player, the total, and every tournament's wins at once, so nothing scrolls
enum { TRAINER_SIDE = 80 };
static void RecordOpen(const WinRecordNativeState *record) {
    enum { SIDE = TRAINER_SIDE };
    NNSG2dCharacterData *chars;
    NNSG2dPaletteData *palette;
    const u32 arc = GetTrainerSpriteARCID(FALSE);
    // The still picture is the file before the moving one's
    void *charFile = GFL_G2DIOReadOBJNCGR(arc, GetTrSpriteCharacter2DatID(record->trainerClass, 0) - 1, TRUE, &chars, HEAPID_USER);
    void *paletteFile = GFL_G2DIOReadNCLR(arc, GetTrSpritePaletteDatID(record->trainerClass, 0), &palette, HEAPID_USER);
    SDL_memset(Pictures(), 0, SIDE * PC_UI_PICTURE_SIDE * sizeof(u16));
    if (charFile && paletteFile && chars->szByte >= SIDE * SIDE / 2 && palette->szByte >= 32) {
        const u8 *tiles = chars->pRawData;
        const u16 *colors = palette->pRawData;
        for (u32 y = 0; y < SIDE; y++)
            for (u32 x = 0; x < SIDE; x++) {
                // OBJs one after the other: 64 by 64, two of 16 by 32 at its right, two of 32 by 16 under it, 16 by 16
                const u32 tx = x / 8, ty = y / 8;
                const u32 tile = ty < 8 ? tx < 8 ? ty * 8 + tx : 64 + ty * 2 + tx - 8
                                        : tx < 8 ? 80 + tx / 4 * 8 + (ty - 8) * 4 + tx % 4 : 96 + (ty - 8) * 2 + tx - 8;
                const u32 offset = tile * 32 + (y & 7) * 4 + (x & 7) / 2;
                const u32 index = (tiles[offset] >> ((x & 1) * 4)) & 15;
                if (index)
                    Pictures()[y * PC_UI_PICTURE_SIDE + x] = colors[index] | 0x8000;
            }
    }
    if (charFile)
        GFL_HeapFree(charFile);
    if (paletteFile)
        GFL_HeapFree(paletteFile);
}

static void RecordDraw(const WinRecordNativeState *record) {
    Font *font = record->font;
    const PcUiRect area = PcUiFrame_Panel(font, "POKÉMON WORLD TOURNAMENT", "WIN RECORD", NULL, PC_UI_CATEGORY_VERSION, NULL).content;
    PcUiFrame_Footer(font, "{B}: Close", NULL, false, false);
    enum { SIDE = 320, GAP = 16, HEAD = 48 };
    const PcUiRect player = { area.x, area.y, SIDE, area.height };
    const PcUiRect list = { area.x + SIDE + GAP, area.y, area.width - SIDE - GAP, area.height };
    u16 text[40];
    char number[16];
    // The wins are counted up as the record opens
    const float counted = PcUi_Shown(&input, MOTION_COUNT, 0, PC_UI_MOTION_VALUE);
    PcUiMotion motion = PcUi_MotionBegin();
    PcUiFrame_SubPanel(player);
    PcUi_BoxText(font, record->playerInfo->name, (PcUiRect){ player.x, player.y + 14, SIDE, 46 }, PC_UI_SPACE_LG, PC_UI_WHITE,
                 PC_UI_TEXT_HERO_VALUE);
    Picture(player.x + (SIDE - 280) / 2, player.y + 84, 280, 1, 0, 0, TRAINER_SIDE);
    PcUi_Fill(player.x + 16, player.y + 384, SIDE - 32, 1, -0.38f, PC_UI_DIVIDER, 1);
    GFL_MsgDataLoadRawStr(record->msgData, WinRecord_Text_TotalWins, text, SDL_arraysize(text));
    PcUi_RoleCenteredText(font, text, player.x, player.y + 404, player.x + SIDE, player.y + 434, PC_UI_MUTED, PC_UI_TEXT_BODY);
    SDL_snprintf(number, sizeof(number), "%d", (int)(record->totalWins * counted + 0.5f));
    PcUi_RoleCenteredLabel(font, number, player.x, player.y + 440, player.x + SIDE, player.y + 486, PC_UI_WARNING, PC_UI_TEXT_HERO_VALUE);
    Rise(motion, MOTION_PLAYER, 0, -PC_UI_MOTION_TRAVEL, 0);
    PcUiFrame_SubPanel(list);
    GFL_MsgDataLoadRawStr(record->msgData, WinRecord_Text_NumberWins, text, SDL_arraysize(text));
    PcUi_RoleText(font, text, list.x + 16, list.y + 11, list.x + list.width - 16, list.y + 41, PC_UI_MUTED, PC_UI_TEXT_BODY);
    // Up to eight tournaments have a line of the whole width; more stand in two columns, down the first and then the second
    const int columns = record->count > 8 ? 2 : 1, rows = columns == 2 ? (record->count + 1) / 2 : 8;
    const float width = (list.width - 32 - (columns - 1) * GAP) / columns, step = SDL_min(56.0f, (list.height - HEAD - 8) / rows);
    for (int i = 0; i < record->count; i++) {
        const float x = list.x + 16 + (i / rows) * (width + GAP), y = list.y + HEAD + (i % rows) * step;
        const PcUiRect row = { x, y, width, step - (step > 40 ? 6 : 3) };
        const PcUiTextRole role = step > 40 ? PC_UI_TEXT_BODY : PC_UI_TEXT_LABEL;
        motion = PcUi_MotionBegin();
        PcUi_CutPanel(row.x, row.y, row.width, row.height, 6, PC_UI_PANEL, 1, PC_UI_DIVIDER, 1, -0.41f);
        const float scale = PcUi_Style(role)->scale, top = PcUi_RoleLineTop(font, role, scale, row.y + row.height / 2);
        const u32 color = record->wins[i] ? PC_UI_WHITE : PC_UI_SECONDARY;
        GFL_MsgDataLoadRawStr(record->msgData, record->names[i], text, SDL_arraysize(text));
        PcUi_RoleText(font, text, row.x + 16, top, row.x + row.width - 90, top + 16 * scale + 1, color, role);
        SDL_snprintf(number, sizeof(number), "%d", (int)(record->wins[i] * counted + 0.5f));
        PcUi_RightLabel(font, number, row.x + row.width - 90, top, row.x + row.width - 16, top + 16 * scale + 1,
                        record->wins[i] ? PC_UI_WARNING : PC_UI_MUTED, role);
        Rise(motion, MOTION_WINS + i, i % rows, PC_UI_MOTION_TRAVEL, 0);
    }
}

// The tournament's bracket. The eight entrants stand at the sides, as on the console's upper screen; the winners go
// on along the lines to the two of the final in the middle, and the announcer speaks underneath.
enum { CARD_WIDTH = 300, CARD_HEIGHT = 92, PLATE_WIDTH = 160, PLATE_HEIGHT = 56, SPEECH_HEIGHT = 100 };

static u16 entrantNames[8][20];

static void BracketOpen(const WbtListNativeState *list) {
    // The names are packed, as a Trainer's data has them
    StrBuf *name = GFL_StrBufCreate(200, HEAPID_USER);
    SDL_memset(Pictures(), 0, 32 * PC_UI_PICTURE_SIDE * sizeof(u16));
    for (u32 i = 0; i < 8; i++) {
        GFL_StrBufClear(name);
        GFL_StrBufUncompress(name, list->setup->entrants[i].name);
        GFL_StrBufStoreString(name, entrantNames[i], SDL_arraysize(entrantNames[i]));
        // The entrant's walking sprite, facing the player: a 16-colour picture, 32 across, in a model's textures
        void *file = GFL_ArcSysReadHeapNew(ARCID_MMODEL_GRA, list->setup->entrants[i].unk4, HEAPID_USER);
        const NNSG3dResTex *tex = NNS_G3dGetTex(file);
        const NNSG3dResDictTexData *data = NNS_G3dGetResDataByIdx(&tex->dict, list->setup->entrants[i].unk6);
        const u8 *pixels = (const u8 *)tex + tex->texInfo.ofsTex + ((data->texImageParam & 0xffff) << 3);
        const u16 *colors = (const u16 *)((const u8 *)tex + tex->plttInfo.ofsPlttData);
        for (u32 at = 0; at < 32 * 32; at++) {
            const u32 index = (pixels[at / 2] >> ((at & 1) * 4)) & 15;
            if (index)
                Pictures()[at / 32 * PC_UI_PICTURE_SIDE + i * 32 + at % 32] = colors[index] | 0x8000;
        }
        GFL_HeapFree(file);
    }
    GFL_StrBufFree(name);
}

static void Name(Font *font, int entrant, float x, float y, float right, bool toRight, u32 color, PcUiTextRole role) {
    const PcUiTextStyle *style = PcUi_Style(role);
    PcUi_AlignedText(font, entrantNames[entrant], x, y, right, y + 16 * style->scale + 1, color, style->scale, style->font,
                     toRight ? 1 : 0);
}

// A stretch of the bracket's lines, from one place to another across or down, 4 thick
static void Line(float x1, float y1, float x2, float y2, bool lit) {
    PcUi_Fill(SDL_min(x1, x2) - 2, SDL_min(y1, y2) - 2, SDL_fabsf(x2 - x1) + 4, SDL_fabsf(y2 - y1) + 4, lit ? -0.39f : -0.38f,
              lit ? PcUi_Category()->accent : PC_UI_PANEL_LINE, 1);
}

// Two lines that meet and go on: from (x, y1) and (x, y2) to the joint and from there to (end, to). won is the one
// that goes on, 0 or 1, or -1
static void Joint(float x, float y1, float y2, float joint, float end, float to, int won) {
    Line(x, y1, joint, y1, false);
    Line(x, y2, joint, y2, false);
    Line(joint, y1, joint, y2, false);
    Line(joint, to, end, to, false);
    if (won < 0)
        return;
    const float from = won ? y2 : y1;
    Line(x, from, joint, from, true);
    Line(joint, from, joint, to, true);
    Line(joint, to, end, to, true);
}

static void Plate(Font *font, const WbtListNativeState *list, int place, int entrant, float x, float middle, bool selected,
                  bool lost) {
    const PcUiRect rect = { x, middle - PLATE_HEIGHT / 2, PLATE_WIDTH, PLATE_HEIGHT };
    PcUi_CutPanel(rect.x, rect.y, rect.width, rect.height, 6, selected ? PcUi_Category()->deep : PC_UI_PANEL, 1,
                  selected ? PcUi_Category()->pale : PC_UI_PANEL_LINE, 2, -0.40f);
    if (entrant < 0)
        return;
    // A winner comes up in the place that it has gone on to
    const PcUiMotion motion = PcUi_MotionBegin();
    Picture(rect.x + 2, rect.y - 4, 56, lost ? 0.35f : 1, entrant * 32, 0, 32);
    const float scale = PcUi_Style(PC_UI_TEXT_LABEL)->scale;
    Name(font, entrant, rect.x + 60, PcUi_RoleLineTop(font, PC_UI_TEXT_LABEL, scale, middle),
         rect.x + rect.width - 8, false,
         lost ? PC_UI_DISABLED : list->setup->entrants[entrant].isPlayer ? PC_UI_WARNING : PC_UI_WHITE, PC_UI_TEXT_LABEL);
    Rise(motion, MOTION_PLATE + place, 0, 0, 0);
}

static void BracketDraw(const WbtListNativeState *list) {
    Font *font = list->font;
    const PcUiMenuFrame frame =
        PcUiFrame_Panel(font, "POKÉMON WORLD TOURNAMENT", NULL, NULL, PC_UI_CATEGORY_VERSION, NULL);
    PcUiFrame_Footer(font, "{A}: Continue", NULL, false, false);
    const PcUiRect area = frame.content;
    const float right = area.x + area.width, center = area.x + area.width / 2;
    // The tournament and its battle style, in the middle over the final
    PcUi_RoleCenteredText(font, GFL_StrBufGetStringPtr(list->setup->tournamentName), center - 170, area.y, center + 170,
                          area.y + 30, PC_UI_WHITE, PC_UI_TEXT_BODY);
    PcUi_RoleCenteredText(font, GFL_StrBufGetStringPtr(list->setup->unk9C), center - 170, area.y + 32, center + 170,
                          area.y + 56, PcUi_Category()->pale, PC_UI_TEXT_LABEL);
    // The opening names everyone and then the player's own pair, which it leaves standing; the rounds the pair at hand
    const bool opening = list->setup->unk4 == 0, named = !opening || list->mask;
    const u8 pair = !opening ? list->mask : list->mask ? (u8)~list->mask : 0;
    bool out[8] = { false };
    for (int match = 0; match < 4; match++)
        if (list->winners[match] >= 0)
            out[match * 2 + (list->winners[match] == match * 2)] = true;
    for (int match = 4; match < 6; match++)
        if (list->winners[match] >= 0)
            for (int first = (match - 4) * 2; first < (match - 4) * 2 + 2; first++)
                if (list->winners[first] >= 0 && list->winners[first] != list->winners[match])
                    out[(int)list->winners[first]] = true;
    float middles[8];
    for (int i = 0; i < 8; i++) {
        const WbtSetupEntrant *entrant = &list->setup->entrants[i];
        const bool far = i >= 4;
        const PcUiRect card = { far ? right - CARD_WIDTH : area.x,
                                area.y + (i % 4) * (CARD_HEIGHT + 8) + (i % 4 / 2) * 22, CARD_WIDTH, CARD_HEIGHT };
        middles[i] = card.y + CARD_HEIGHT / 2;
        const float from = far ? PC_UI_MOTION_TRAVEL : -PC_UI_MOTION_TRAVEL;
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUi_PlateControl(PC_MENU_ROW, card, pair >> i & 1, (PcUiAction){ 0 });
        if (!named) {
            Rise(motion, MOTION_CARD + i, i % 4, from, 0);
            continue;
        }
        const PcUiMotion names = PcUi_MotionBegin();
        // The sprites stand at the outer ends, 64 by 64
        Picture(far ? card.x + CARD_WIDTH - 80 : card.x + 16, card.y + 12, 64, out[i] ? 0.35f : 1, i * 32, 0, 32);
        const float x = card.x + (far ? 16 : 92), end = card.x + CARD_WIDTH - (far ? 92 : 16);
        const char *note = out[i] ? "Out" : entrant->isPlayer ? "You" : NULL;
        Name(font, i, x, card.y + (note ? 16 : 30), end, far,
             out[i] ? PC_UI_DISABLED : entrant->isPlayer ? PC_UI_WARNING : PC_UI_WHITE, PC_UI_TEXT_BODY);
        if (note)
            PcUi_AlignedLabel(font, note, x, card.y + 50, end, card.y + 74, out[i] ? PC_UI_DISABLED : PC_UI_SECONDARY,
                              PcUi_Style(PC_UI_TEXT_LABEL)->scale, PcUi_Style(PC_UI_TEXT_LABEL)->font, far ? 1 : 0);
        // The opening names the entrants a while after their cards are up
        if (opening)
            Rise(names, MOTION_NAMED + i, i, 0, 0);
        Rise(motion, MOTION_CARD + i, i % 4, from, 0);
    }
    for (int side = 0; side < 2; side++) {
        const float to = side ? -1 : 1;
        const float edge = side ? right - CARD_WIDTH : area.x + CARD_WIDTH;
        const float plate = edge + to * 40 - (side ? PLATE_WIDTH : 0), inner = edge + to * (40 + PLATE_WIDTH);
        float semi[2];
        for (int half = 0; half < 2; half++) {
            const int match = side * 2 + half, first = match * 2, winner = list->winners[match];
            semi[half] = (middles[first] + middles[first + 1]) / 2;
            Joint(edge, middles[first], middles[first + 1], edge + to * 20, edge + to * 40, semi[half],
                  winner < 0 ? -1 : winner - first);
            // The pair of the second round is lit where it now stands
            Plate(font, list, match, winner, plate, semi[half], winner >= 0 && list->winners[side + 4] < 0 && pair >> winner & 1,
                  winner >= 0 && out[winner]);
        }
        const int finalist = list->winners[side + 4];
        const float place = (semi[0] + semi[1]) / 2 + (side ? 44 : -44), post = inner + to * 14;
        // The finalists stand one over the other in the middle, between the second round's posts
        PcUi_CutPanel(center - 58, place - 30, 116, 60, 6, PC_UI_PANEL, 1, finalist < 0 ? PC_UI_PANEL_LINE : PcUi_Category()->pale, 2, -0.40f);
        Joint(inner, semi[0], semi[1], post, center - to * 58, place,
              finalist < 0 ? -1 : finalist == list->winners[side * 2 + 1]);
        if (finalist >= 0) {
            const PcUiMotion motion = PcUi_MotionBegin();
            Picture(center - 32, place - 38, 64, 1, finalist * 32, 0, 32);
            Rise(motion, MOTION_FINALIST + side, 0, 0, PC_UI_MOTION_TRAVEL);
        }
    }
    const PcUiRect speech = { area.x, area.y + area.height - SPEECH_HEIGHT, area.width, SPEECH_HEIGHT };
    const PcUiMotion motion = PcUi_MotionBegin();
    PcUiFrame_SubPanel(speech);
    if (list->message)
        PcUi_RoleParagraph(font, list->message, speech.x + 24, speech.y + 18, speech.x + speech.width - 80,
                           speech.y + SPEECH_HEIGHT - 10, PC_UI_WHITE, PC_UI_TEXT_DIALOGUE);
    if (list->waits)
        PcUiFrame_ReadOnKey(font, PAD_BUTTON_A, speech.x + speech.width - 20, speech.y + SPEECH_HEIGHT - 26, true);
    Rise(motion, MOTION_SPEECH, 0, 0, PC_UI_MOTION_TRAVEL);
}

static WinRecordNativeState record;
static WbtListNativeState list;
static enum { TEAM, RECORD, BRACKET } kind;

static const void *Owner(void) {
    if (WinRecord_GetNativeState(&record)) {
        kind = RECORD;
        return record.owner;
    }
    if (WbtList_GetNativeState(&list)) {
        kind = BRACKET;
        return list.owner;
    }
    kind = TEAM;
    return Team();
}

static void Sync(void) {
    const void *owner = Owner();
    bool opens = input.owner != owner;
    PcUiInput_Sync(&input, owner, kind == TEAM && owner ? PokeList_GetNativePhase(Team()) : 0);
    if (!opens)
        return;
    if (kind == TEAM)
        TeamOpen(Team());
    else if (kind == RECORD)
        RecordOpen(&record);
    else
        BracketOpen(&list);
}

static void Reset(void) {
    PcDexMedia_Free();
    input = (PcUiInput){ 0 };
}

static bool Draw(void) {
    Sync();
    PcUi_BeginControls(input.owner, input.phase);
    if (kind == TEAM)
        return TeamDraw(Team());
    ClosesOnPress();
    if (kind == RECORD)
        RecordDraw(&record);
    else
        BracketDraw(&list);
    return true;
}

static Uint16 Filter(Uint16 keys) {
    Sync();
    Uint16 pressed;
    PcUiAction action;
    keys = PcUiInput_Read(&input, keys, &pressed, &action);
    if (kind == TEAM)
        return TeamFilter(Team(), keys, pressed, action);
    // The record has no list to go through here, and A or a click leaves it as B does
    if (kind == RECORD)
        return keys & (PAD_BUTTON_A | PAD_BUTTON_B | PAD_BUTTON_X) ? PAD_BUTTON_B : 0;
    return keys;
}

static bool Event(PcVideo *video, const SDL_Event *event) {
    Sync();
    if (kind == TEAM) {
        if (PcUi_HostShortcut(event, SDL_SCANCODE_V))
            teamBack = !teamBack;
        if (PcUi_HostShortcut(event, SDL_SCANCODE_TAB)) {
            teamOverview = !teamOverview;
            if (PokeList_GetNativePhase(Team()) == POKELIST_NATIVE_BROWSE)
                PcUi_Sound(PC_UI_SOUND_PAGE);
        }
    }
    return PcUiInput_Event(&input, video, event);
}
const PcScreen PcScreenFacilities = {
    .owner = Owner, .reset = Reset, .draw = Draw, .filter = Filter, .event = Event
};
