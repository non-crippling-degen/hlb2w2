#include "screens.h"
#include "app/pass_power.h"
#include "constants/arc.h"
#include "constants/items.h"
#include "constants/text_banks.h"
#include "gfl/key.h"
#include "gfl/str.h"
#include "gfl/ui.h"
#include "menu_apps.h"
#include "save/high_link.h"
#include "system/wordset.h"
#include "text/system/btl_main_title.h"
#include "ui_assets.h"
#include "ui_frame.h"
#include "ui_motion.h"

// The Pass Powers, from the C-Gear: the three the player has taken, for Pass Orbs, the way to the Entralink, and the
// powers that are active. What the console asks over its upper screen stands at the foot of the right column.
enum { SLOTS = 3, CURSOR_ENTRALINK = 3, NAME_LENGTH = 48, TEXT_LENGTH = 256 };
enum { ENTRALINK_HEIGHT = 72, HELD_HEIGHT = 72, ASK_HEIGHT = 172, ACTIVE_ROWS = 5, ACTIVE_TOP = 48 };

static PcUiInput input;
static GPowerAppNativeState state;
static Font *font;
// Where each power's explanation is, in the monolith's texts, and how long it lasts
static u16 infos[PASS_POWER_MAX];
static u8 minutes[PASS_POWER_MAX];
static PcUiWalk walk;

static const void *Owner(void) {
    return GPowerApp_GetNativeState(&state) ? state.param : NULL;
}

static void Reset(void) {
    input = (PcUiInput){ 0 };
    walk = (PcUiWalk){ .target = -1 };
    PassPowerData *data = PassPowerData_Create(HEAPID_USER);
    for (u32 i = 0; i < PASS_POWER_MAX; i++) {
        infos[i] = data[i].info;
        minutes[i] = data[i].minutes;
    }
    PassPowerData_Free(data);
}

static void Sync(void) {
    GPowerApp_GetNativeState(&state);
    font = state.font;
    const unsigned phase = state.asking ? 1 : state.tooFew ? 2 : 0;
    if (input.phase != phase)
        walk.target = -1;
    PcUiInput_Sync(&input, state.param, phase);
}

static void RowText(const u16 *text, PcUiRect rect, u32 color, PcUiTextRole role, float alignment) {
    const PcUiTextStyle *style = PcUi_Style(role);
    const float y = PcUi_RoleLineTop(font, role, style->scale, rect.y + rect.height / 2);
    PcUi_AlignedText(font, text, rect.x, y, rect.x + rect.width, y + 16 * style->scale + 1, color, style->scale, style->font,
                     alignment);
}

static void BankText(MsgData *bank, u32 id, PcUiRect rect, u32 color, PcUiTextRole role, float alignment) {
    u16 text[TEXT_LENGTH];
    GFL_MsgDataLoadRawStr(bank, id, text, SDL_arraysize(text));
    RowText(text, rect, color, role, alignment);
}

static void Number(int number, float right, float centerY, u32 color) {
    char text[12];
    const float scale = PcUi_Style(PC_UI_TEXT_VALUE)->scale, y = PcUi_RoleLineTop(font, PC_UI_TEXT_VALUE, scale, centerY);
    SDL_snprintf(text, sizeof(text), "%d", number);
    PcUi_RightLabel(font, text, right - 70, y, right, y + 16 * scale + 1, color, PC_UI_TEXT_VALUE);
}

// What moves, by piece
enum { MOTION_CHOICE = 0x100, MOTION_ACTIVE = 0x200, MOTION_QUESTION = 0x300, MOTION_HELD = 0x400, MOTION_TIME = 0x500 };

// What is drawn since from comes up out of x and y, after the pieces before it
static void Rise(PcUiMotion from, unsigned part, unsigned order, float x, float y) {
    const float shown = PcUi_Shown(&input, part, SDL_min(order, 8u) * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
    PcUi_MotionEnd(from, (1 - shown) * x, (1 - shown) * y, shown);
}

static void DrawChoices(PcUiRect left, MsgData *explanations) {
    const int entries = state.noEntralink ? 0 : ENTRALINK_HEIGHT + PC_UI_SPACE_MD;
    const PcUiRect first = { left.x, left.y, left.width, (left.height - entries - (SLOTS - 1) * PC_UI_SPACE_MD) / SLOTS };
    for (int i = 0; i < SLOTS; i++) {
        const PcUiRect card = PcUi_RowRect(first, first.height + PC_UI_SPACE_MD, (unsigned)i);
        const float x = card.x + PC_UI_SPACE_XL, right = card.x + card.width - PC_UI_SPACE_XL;
        const PcUiMotion motion = PcUi_MotionBegin();
        if (i >= state.powerCount) {
            PcUiFrame_SubPanel(card);
            BankText(state.messages, BtlMainTitle_Text_None, (PcUiRect){ x, card.y, right - x, card.height }, PC_UI_DISABLED,
                     PC_UI_TEXT_CARD_TITLE, 0);
            Rise(motion, MOTION_CHOICE + i, i, -PC_UI_MOTION_TRAVEL, 0);
            continue;
        }
        const u32 power = state.param->highLinkIds[i];
        const bool tooDear = state.shortMask & 1u << i, chosen = state.cursorShown && state.cursor == i;
        PcUi_SkinControl(PC_MENU_BUTTON, card, chosen,
                         (PcUiAction){ state.choosing ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, i });
        PcMenu_Name(font, state.names, power, x, card.y + 18, right - 110, tooDear && !chosen ? PC_UI_DISABLED : PC_UI_WHITE,
                    PC_UI_TEXT_CARD_TITLE);
        // The orb is small in its picture
        PcUi_ItemIcon(ITEM_PASS_ORB, 0, right - 106, card.y + 12, 64);
        Number(state.prices[i], right, card.y + 38, tooDear ? PC_UI_WARNING : PC_UI_WHITE);
        PcMenu_Paragraph(font, explanations, infos[power], x, card.y + 66, right, card.y + card.height - 10, PC_UI_SECONDARY,
                         PC_UI_TEXT_BODY);
        Rise(motion, MOTION_CHOICE + i, i, -PC_UI_MOTION_TRAVEL, 0);
    }
    if (state.noEntralink)
        return;
    const PcUiRect way = { left.x, left.y + left.height - ENTRALINK_HEIGHT, left.width, ENTRALINK_HEIGHT };
    const PcUiMotion motion = PcUi_MotionBegin();
    PcUi_SkinControl(PC_MENU_BUTTON, way, state.cursorShown && state.cursor == CURSOR_ENTRALINK,
                     (PcUiAction){ state.choosing ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, state.powerCount });
    BankText(state.messages, BtlMainTitle_Text_Entralink, (PcUiRect){ way.x + PC_UI_SPACE_XL, way.y, way.width - 2 * PC_UI_SPACE_XL, way.height },
             PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE, 0);
    Rise(motion, MOTION_CHOICE + SLOTS, SLOTS, -PC_UI_MOTION_TRAVEL, 0);
}

// The rows keep the height they have with the whole column, and as many as fit are drawn while something is asked
static void DrawActive(PcUiRect panel, float whole) {
    const float x = panel.x + PC_UI_SPACE_LG, right = panel.x + panel.width - PC_UI_SPACE_LG;
    const u32 count = state.param->powerCount;
    const float height = (whole - ACTIVE_TOP) / SDL_max(count, ACTIVE_ROWS);
    PcUiFrame_SubPanel(panel);
    PcMenu_Name(font, state.messages, BtlMainTitle_Text_ActivePassPower, x, panel.y + PC_UI_SPACE_MD, right, PcUi_Category()->accent,
                PC_UI_TEXT_BODY);
    for (u32 i = 0; i < SDL_max(count, ACTIVE_ROWS) && ACTIVE_TOP + (i + 1) * height <= panel.height; i++) {
        const PcUiRect row = PcUi_RowRect((PcUiRect){ x, panel.y + ACTIVE_TOP, right - x, height }, height, i);
        // Another power in a row comes up anew
        const unsigned part = i | (i < count ? (unsigned)(state.param->powers[i].id + 1) << 16 : 0);
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUi_Fill(row.x, row.y, row.width, 1, -0.38f, PC_UI_DIVIDER, 1);
        if (i >= count) {
            BankText(state.messages, BtlMainTitle_Text_None, row, PC_UI_DISABLED, PC_UI_TEXT_BUTTON, 0);
            Rise(motion, MOTION_ACTIVE + part, i, PC_UI_MOTION_TRAVEL, 0);
            continue;
        }
        const PassPowerEntry *power = &state.param->powers[i];
        char time[12];
        BankText(state.names, power->id, (PcUiRect){ row.x, row.y, row.width - 90, row.height }, PC_UI_WHITE, PC_UI_TEXT_BUTTON, 0);
        SDL_snprintf(time, sizeof(time), "%u:%02u", power->seconds / 60, power->seconds % 60);
        const float scale = PcUi_Style(PC_UI_TEXT_BUTTON)->scale, y = PcUi_RoleLineTop(font, PC_UI_TEXT_BUTTON, scale, row.y + row.height / 2);
        PcUi_RightLabel(font, time, right - 90, y, right, y + 16 * scale + 1, PC_UI_SUCCESS, PC_UI_TEXT_BUTTON);
        if (minutes[power->id]) {
            const float left = SDL_min(power->seconds / (60.0f * minutes[power->id]), 1);
            PcUi_Fill(row.x, row.y + row.height - 6, row.width * left * PcUi_Shown(&input, MOTION_TIME + part, 0, PC_UI_MOTION_VALUE),
                      3, -0.385f, PC_UI_SUCCESS, 1);
        }
        Rise(motion, MOTION_ACTIVE + part, i, PC_UI_MOTION_TRAVEL, 0);
    }
}

// The console's own words, with the power's name, its price and the Pass Orbs held in them
static void DrawQuestion(PcUiRect panel) {
    const float x = panel.x + PC_UI_SPACE_LG, right = panel.x + panel.width - PC_UI_SPACE_LG, foot = panel.y + panel.height;
    WordSet *words = GFL_WordSetSystemCreate(3, 64, HEAPID_USER);
    StrBuf *result = GFL_StrBufCreate(TEXT_LENGTH, HEAPID_USER);
    StrBuf *format = GFL_MsgDataLoadStrbufNew(state.messages, state.asking ? BtlMainTitle_Text_WillUseNeededHeld
                                                                          : BtlMainTitle_Text_NotHaveEnoughPass);
    u16 text[TEXT_LENGTH];
    int word = 0;
    if (state.asking) {
        StrBuf *name = GFL_MsgDataLoadStrbufNew(state.names, state.param->highLinkIds[state.cursor]);
        GFL_WordSetSetStrbuf(words, word++, name, 0, 1, 2);
        GFL_StrBufFree(name);
    }
    const int numbers[] = { state.prices[state.cursor], state.param->itemCount };
    for (int i = 0; i < 2; i++) {
        StrBuf *number = GFL_StrBufCreate(16, HEAPID_USER);
        GFL_WordSetFormatNumber(number, numbers[i], 4, 1, TRUE);
        GFL_WordSetSetStrbuf(words, word++, number, 0, 1, 2);
        GFL_StrBufFree(number);
    }
    GFL_WordSetFormatStrbuf(words, result, format);
    GFL_StrBufStoreString(result, text, SDL_arraysize(text));
    GFL_StrBufFree(format);
    GFL_StrBufFree(result);
    GFL_WordSetSystemFree(words);

    const unsigned part = MOTION_QUESTION + state.asking;
    const PcUiMotion motion = PcUi_MotionBegin();
    PcUi_CutPanel(panel.x, panel.y, panel.width, panel.height, 6, PC_UI_PANEL_RAISED, 1, PcUi_Category()->accent, 2, -0.36f);
    const PcUiTextStyle *style = PcUi_Style(PC_UI_TEXT_BODY);
    PcUi_Text(font, text, x, panel.y + PC_UI_SPACE_MD, right, foot - PC_UI_SPACE_SM, PC_UI_WHITE, style->scale, style->font);
    if (state.tooFew) {
        PcUi_Control((PcUiShape){ .rect = PcUiFrame_MenuLayout().content }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
        PcUi_LineLabel(font, PcUi_Hint("{A}: Continue"), x, foot - 40, right, PcUi_Category()->accent, PC_UI_TEXT_BODY);
        Rise(motion, part, 0, 0, PC_UI_MOTION_TRAVEL);
        return;
    }
    const PcUiRect answer = { x, foot - PC_UI_SPACE_LG - 44, (right - x - PC_UI_SPACE_MD) / 2, 44 };
    static const u32 answers[] = { BtlMainTitle_Text_Yes, BtlMainTitle_Text_No };
    for (int i = 0; i < 2; i++) {
        GFL_MsgDataLoadRawStr(state.messages, answers[i], text, SDL_arraysize(text));
        PcUi_Button(font, text, PcUi_GridRect(answer, PC_UI_SPACE_MD, (unsigned)i, 0), i == state.yesNoCursor,
                    (PcUiAction){ PC_UI_ACTION_MENU, i });
    }
    Rise(motion, part, 0, 0, PC_UI_MOTION_TRAVEL);
}

static bool Draw(void) {
    Sync();
    PcUi_BeginControls(input.owner, input.phase);
    MsgData *explanations = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_MONOLITH_POWER_INFO, HEAPID_USER);
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "C-GEAR", "PASS POWERS", NULL, PC_UI_CATEGORY_VERSION,
                                          state.asking ? "Left/Right: Choose   {A}: Select   {B}: No"
                                                       : "Up/Down: Choose   {A}: Use   {B}: Back");
    PcUiFrame_Page(0, frame.content);
    DrawChoices(frame.left, explanations);
    GFL_MsgDataFree(explanations);

    const PcUiRect right = frame.right, held = { right.x, right.y, right.width, HELD_HEIGHT };
    PcUiFrame_SubPanel(held);
    PcUi_ItemIcon(ITEM_PASS_ORB, 0, held.x + PC_UI_SPACE_SM, held.y + 10, 64);
    PcUi_LineLabel(font, "Pass Orbs held", held.x + 76, PcUi_RoleLineTop(font, PC_UI_TEXT_VALUE, PcUi_Style(PC_UI_TEXT_VALUE)->scale, held.y + HELD_HEIGHT / 2),
                   held.x + held.width - 100, PC_UI_SECONDARY, PC_UI_TEXT_VALUE);
    // The orbs are counted up, and down as they are spent
    const float orbs = PcUi_Glide(&input, MOTION_HELD, state.param->itemCount, PC_UI_MOTION_VALUE) *
                       PcUi_Shown(&input, MOTION_HELD, 0, PC_UI_MOTION_VALUE);
    Number((int)(orbs + 0.5f), held.x + held.width - PC_UI_SPACE_LG, held.y + HELD_HEIGHT / 2, PC_UI_WHITE);
    const bool asked = state.asking || state.tooFew;
    const float top = held.y + HELD_HEIGHT + PC_UI_SPACE_MD, foot = right.y + right.height;
    DrawActive((PcUiRect){ right.x, top, right.width, foot - top - (asked ? ASK_HEIGHT + PC_UI_SPACE_MD : 0) }, foot - top);
    if (asked)
        DrawQuestion((PcUiRect){ right.x, foot - ASK_HEIGHT, right.width, ASK_HEIGHT });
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
    if (action.kind == PC_UI_ACTION_ROW || action.kind == PC_UI_ACTION_MENU)
        walk = (PcUiWalk){ .target = action.value };
    // The first key after a touch only shows the cursor
    if (walk.target >= 0 && !state.asking && !state.cursorShown)
        return PAD_BUTTON_L;
    if (state.asking)
        keys = PcUiWalk_Keys(&walk, state.yesNoCursor, keys, PAD_KEY_LEFT, PAD_KEY_RIGHT);
    else
        keys = PcUiWalk_Keys(&walk, state.cursor == CURSOR_ENTRALINK ? state.powerCount : state.cursor, keys, PAD_KEY_UP, PAD_KEY_DOWN);
    if (keys)
        GCTX_HIDSetUsingTouch(FALSE);
    return keys;
}

const PcScreen PcScreenPassPower = { .owner = Owner, .reset = Reset, .draw = Draw, .filter = Filter, .event = Event };
