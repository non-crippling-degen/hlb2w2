// The Move Reminder (src/ov258), and what the move tutors' counter (DrawShop in overlay_ui.c) shows of a move
#include "constants/arc.h"
#include "constants/pokemon.h"
#include "constants/sound.h"
#include "constants/text_banks.h"
#include "dex_media.h"
#include "gfl/heap.h"
#include "gfl/key.h"
#include "gfl/sound.h"
#include "gfl/str.h"
#include "gfl/ui.h"
#include "menu_apps.h"
#include "pml/move.h"
#include "pml/move_reminder.h"
#include "pml/poke_party.h"
#include "screens.h"
#include "system/app_taskmenu.h"
#include "system/printsys.h"
#include "system/wordset.h"
#include "tutor.h"
#include "text/system/evolution_demo_btl_main.h"
#include "ui_assets.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_widgets.h"

// Two columns of section 13's frame. At the left the moves on offer, and under them what the chosen one does; at the
// right the Pokémon with the moves it has now, in the same table as the offer's so that the two compare, and under
// them what the game says and asks. Both lower panels are of one height.
enum {
    ROWS = 8,
    ROW = 38,
    STEP = 43,
    HEADING = 26,
    TABLE_TOP = PC_UI_SPACE_MD + HEADING + 6, // from a panel's top to its first row
    LIST_HEIGHT = TABLE_TOP + ROWS * STEP - (STEP - ROW) + PC_UI_SPACE_SM,
    KNOWN_HEIGHT = TABLE_TOP + 4 * STEP - (STEP - ROW) + PC_UI_SPACE_SM,
    BUTTON_WIDTH = 116,
    PAGE_CLEAR = 1, // the stream command (printsys.c) that starts a message's next page
    // Badges on one frame: the list's rows, the Pokémon's moves, then these
    BADGE_KNOWN = ROWS,
    BADGE_CHOSEN = BADGE_KNOWN + 4,
    BADGE_TYPE
};

static PcUiInput input;
static PcUiWalk walk = { .target = -1 };
static MsgData *moveNames, *moveDescriptions, *texts;
static u16 prompt[128];
static u32 listStart;

// What moves, by piece
enum {
    MOTION_OFFER = 0x100, MOTION_KNOWN = 0x200, MOTION_ANSWER = 0x300, MOTION_POKEMON = 0x400, MOTION_TRACK = 0x500,
    MOTION_LEARNED = 0x600, MOTION_CHOSEN = 0x700
};

// What is drawn since from comes up out of x and y, after the pieces before it
static void Rise(PcUiMotion from, unsigned part, unsigned order, float x, float y) {
    const float shown = PcUi_Shown(&input, part, SDL_min(order, 8u) * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
    PcUi_MotionEnd(from, (1 - shown) * x, (1 - shown) * y, shown);
}

static u32 Param(PartyPkm *pkm, u32 param) {
    return PokeParty_GetParam(pkm, param, NULL);
}

static void PowerText(u32 move, char *text, size_t size) {
    const u32 power = PcUi_MoveParam(move, MOVE_PARAM_POWER);
    if (power > 1)
        SDL_snprintf(text, size, "%u", power);
    else
        SDL_strlcpy(text, "—", size);
}
static void AccuracyText(u32 move, char *text, size_t size) {
    const u32 accuracy = PcUi_MoveParam(move, MOVE_PARAM_ACCURACY);
    if (accuracy && !PML_MoveIsAlwaysHit(move))
        SDL_snprintf(text, size, "%u", accuracy);
    else
        SDL_strlcpy(text, "—", size);
}
static const char *CategoryText(u32 move) {
    static const char *const categories[] = { "Status", "Physical", "Special" };
    const s32 category = (s32)PcUi_MoveParam(move, MOVE_PARAM_CATEGORY);
    return category >= 0 && category < 3 ? categories[category] : "";
}

void PcTutor_DrawMove(Font *font, u32 move, PcUiRect rect) {
    static const char *const labels[] = { "POWER", "ACCURACY", "PP" };
    char values[3][16];
    PowerText(move, values[0], sizeof(values[0]));
    AccuracyText(move, values[1], sizeof(values[1]));
    SDL_snprintf(values[2], sizeof(values[2]), "%u", PcUi_MoveParam(move, MOVE_PARAM_PP));
    const float right = rect.x + rect.width;
    PcUi_TypeBadge(PcUi_MoveParam(move, MOVE_PARAM_TYPE), 7, 6, rect.x, rect.y, 84, 28);
    PcUi_RightLabel(font, CategoryText(move), rect.x + 100, rect.y + 2, right, rect.y + 32, PC_UI_CYAN, PC_UI_TEXT_BODY);
    for (u32 i = 0; i < 3; i++) {
        const float y = rect.y + 40 + i * 28;
        PcUi_RoleLabel(font, labels[i], rect.x, y + 2, right - 80, y + 28, PC_UI_MUTED, PC_UI_TEXT_LABEL);
        PcUi_RightLabel(font, values[i], right - 80, y, right, y + 28, PC_UI_WHITE, PC_UI_TEXT_BODY);
    }
}

// Where a table's columns end, from its row's right edge
typedef struct {
    float power, accuracy, pp;
} Columns;

// A move's line in either table: its type, name and numbers, centred on the row
static void DrawRow(Font *font, u32 move, u32 badge, PcUiRect row, Columns columns, const char *pp) {
    const float scale = PcUi_Style(PC_UI_TEXT_BODY)->scale, right = row.x + row.width;
    const float top = PcUi_RoleLineTop(font, PC_UI_TEXT_BODY, scale, row.y + row.height / 2), bottom = top + 16 * scale + 1;
    u16 name[64];
    char text[16];
    PcUi_CenteredTypeBadge(PcUi_MoveParam(move, MOVE_PARAM_TYPE), badge, 6, row.x + PC_UI_SPACE_MD, row.y, 72, row.height);
    GFL_MsgDataLoadRawStr(moveNames, move, name, SDL_arraysize(name));
    PcUi_RoleText(font, name, row.x + 96, top, right - columns.power - 40, bottom, PC_UI_WHITE, PC_UI_TEXT_BODY);
    PowerText(move, text, sizeof(text));
    PcUi_RightLabel(font, text, right - columns.power - 40, top, right - columns.power, bottom, PC_UI_WHITE, PC_UI_TEXT_BODY);
    AccuracyText(move, text, sizeof(text));
    PcUi_RightLabel(font, text, right - columns.accuracy - 40, top, right - columns.accuracy, bottom, PC_UI_WHITE, PC_UI_TEXT_BODY);
    PcUi_RightLabel(font, pp, right - columns.accuracy + 8, top, right - columns.pp, bottom, PC_UI_WHITE, PC_UI_TEXT_BODY);
}

static void DrawHeads(Font *font, PcUiRect panel, Columns columns) {
    static const u32 heads[] = { EvolutionDemoBtlMain_Text_Power, EvolutionDemoBtlMain_Text_Accuracy, EvolutionDemoBtlMain_Text_Pp };
    const float ends[] = { columns.power, columns.accuracy, columns.pp };
    const float scale = PcUi_Style(PC_UI_TEXT_CAPTION)->scale;
    const float top = PcUi_RoleLineTop(font, PC_UI_TEXT_CAPTION, scale, panel.y + PC_UI_SPACE_MD + HEADING / 2.0f);
    for (u32 i = 0; i < 3; i++) {
        u16 text[32];
        GFL_MsgDataLoadRawStr(texts, heads[i], text, SDL_arraysize(text));
        const float right = panel.x + panel.width - PC_UI_SPACE_LG - ends[i];
        PcUi_RoleText(font, text, right - PcUi_RoleTextWidth(font, text, PC_UI_TEXT_CAPTION), top, right + 2,
                      top + 16 * scale + 1, PC_UI_MUTED, PC_UI_TEXT_CAPTION);
    }
}

static void DrawOffer(const MoveTutorNativeState *state, PcUiRect panel) {
    static const Columns columns = { 200, 100, 14 };
    Font *font = state->font;
    PcUiFrame_SubPanel(panel);
    PcUi_LineLabel(font, state->mode == MOVE_REMINDER_MODE_REMEMBER ? "MOVES TO REMEMBER" : "MOVES TO LEARN", panel.x + PC_UI_SPACE_LG,
                   panel.y + PC_UI_SPACE_MD - 3, panel.x + 330, PC_UI_WHITE, PC_UI_TEXT_SECTION);
    DrawHeads(font, panel, columns);
    listStart = PcUi_ListStart(listStart, state->index, ROWS, state->count);
    for (u32 row = 0; row < ROWS && listStart + row < state->count; row++) {
        const u32 i = listStart + row, move = state->moves[i];
        const PcUiRect rect = { panel.x + PC_UI_SPACE_LG, panel.y + TABLE_TOP + row * STEP, panel.width - 2 * PC_UI_SPACE_LG, ROW };
        char pp[16];
        // By the row's place on the screen: a list that scrolls does not come up again
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUi_SkinControl(PC_MENU_LIGHT_ROW, rect, i == state->index,
                         (PcUiAction){ state->text ? PC_UI_ACTION_NONE : PC_UI_ACTION_ROW, (int)i });
        SDL_snprintf(pp, sizeof(pp), "%u", PcUi_MoveParam(move, MOVE_PARAM_PP));
        DrawRow(font, move, row, rect, columns, pp);
        Rise(motion, MOTION_OFFER + row, row, -PC_UI_MOTION_TRAVEL, 0);
    }
    // How far down the list this is, at the panel's edge
    if (state->count > ROWS) {
        const float x = panel.x + panel.width - 10, y = panel.y + TABLE_TOP, height = ROWS * STEP - (STEP - ROW);
        PcUi_Fill(x, y, 4, height, -0.42f, PC_UI_DIVIDER, 1);
        const float start = PcUi_Glide(&input, MOTION_TRACK, (float)listStart, PC_UI_MOTION_VALUE);
        PcUi_Fill(x, y + height * start / state->count, 4, height * ROWS / state->count, -0.43f, PcUi_Category()->accent, 1);
    }
}

static void DrawChosen(const MoveTutorNativeState *state, PcUiRect panel) {
    Font *font = state->font;
    PcUiFrame_SubPanel(panel);
    if (state->index >= state->count)
        return;
    const u32 move = state->moves[state->index];
    const float left = panel.x + PC_UI_SPACE_LG, right = panel.x + panel.width - PC_UI_SPACE_LG;
    u16 name[64];
    GFL_MsgDataLoadRawStr(moveNames, move, name, SDL_arraysize(name));
    const PcUiMotion motion = PcUi_MotionBegin();
    PcUi_LineText(font, name, left, panel.y + 8, right - 220, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
    PcUi_TypeBadge(PcUi_MoveParam(move, MOVE_PARAM_TYPE), BADGE_CHOSEN, 6, left + PcUi_RoleTextWidth(font, name, PC_UI_TEXT_CARD_TITLE) + PC_UI_SPACE_LG,
                   panel.y + 12, 72, 24);
    PcUi_RightLabel(font, CategoryText(move), right - 160, panel.y + 11, right, panel.y + 40, PcUi_Category()->second, PC_UI_TEXT_BODY);
    PcMenu_Paragraph(font, moveDescriptions, move, left, panel.y + 44, right, panel.y + panel.height - 6, PC_UI_WHITE, PC_UI_TEXT_BODY);
    Rise(motion, MOTION_CHOSEN + (move << 16), 0, 0, 0);
}

static void DrawPokemon(const MoveTutorNativeState *state, PcUiRect panel) {
    Font *font = state->font;
    PartyPkm *pkm = state->pkm;
    const u32 species = Param(pkm, PKM_PARAM_SPECIES), sex = Param(pkm, PKM_PARAM_SEX);
    const float left = panel.x + 232, right = panel.x + panel.width - PC_UI_SPACE_LG;
    u16 name[64];
    char level[16];
    PcUiFrame_SubPanel(panel);
    PcDexMedia_SetPokemon(0, species, Param(pkm, PKM_PARAM_FORM), sex, PokeParty_IsRare(pkm), Param(pkm, PKM_PARAM_PID), false, false);
    PcDexMedia_Play(true);
    PcDexMedia_Update();
    PcDexMedia_DrawPokemon(0, panel.x + 116, panel.y + panel.height - 30, 190, panel.height - 50);
    PokeParty_GetParam(pkm, PKM_PARAM_NICKNAME_RAW, name);
    const PcUiMotion motion = PcUi_MotionBegin();
    PcUi_LineText(font, name, left, panel.y + 18, right - 30, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
    PcUi_BattleGender(sex, right - 16, panel.y + 24, 22);
    SDL_snprintf(level, sizeof(level), "Lv. %u", Param(pkm, PKM_PARAM_LEVEL));
    PcUi_LineLabel(font, level, left, panel.y + 60, right, PC_UI_SECONDARY, PC_UI_TEXT_BODY);
    const u32 type1 = Param(pkm, PKM_PARAM_TYPE1), type2 = Param(pkm, PKM_PARAM_TYPE2);
    PcUi_TypeBadge(type1, BADGE_TYPE, 6, left, panel.y + 106, 96, 34);
    if (type2 != type1)
        PcUi_TypeBadge(type2, BADGE_TYPE + 1, 6, left + 108, panel.y + 106, 96, 34);
    Rise(motion, MOTION_POKEMON, 0, PC_UI_MOTION_TRAVEL, 0);
}

static void DrawKnown(const MoveTutorNativeState *state, PcUiRect panel) {
    static const Columns columns = { 180, 88, 12 };
    Font *font = state->font;
    u16 heading[32];
    PcUiFrame_SubPanel(panel);
    GFL_MsgDataLoadRawStr(texts, EvolutionDemoBtlMain_Text_LearnedMoves, heading, SDL_arraysize(heading));
    PcUi_LineText(font, heading, panel.x + PC_UI_SPACE_LG, panel.y + PC_UI_SPACE_MD - 3, panel.x + 240, PC_UI_WHITE, PC_UI_TEXT_SECTION);
    DrawHeads(font, panel, columns);
    for (u32 i = 0; i < 4; i++) {
        const u32 move = Param(state->pkm, PKM_PARAM_MOVE1 + i);
        const PcUiRect rect = { panel.x + PC_UI_SPACE_LG, panel.y + TABLE_TOP + i * STEP, panel.width - 2 * PC_UI_SPACE_LG, ROW };
        // A move just learned is lit
        const float lit = PcUi_Changed(&input, MOTION_LEARNED + i, move, PC_UI_MOTION_FLASH);
        if (lit > 0)
            PcUi_Fill(rect.x, rect.y, rect.width, ROW, -0.39f, PcUi_Category()->accent, 0.45f * lit);
        const PcUiMotion motion = PcUi_MotionBegin();
        // Nothing to choose here: lines of a table, not rows to press. The one to be forgotten is marked.
        PcUi_Fill(rect.x, rect.y + ROW + 2, rect.width, 1, -0.38f, PC_UI_DIVIDER, 1);
        if (i == state->slot && move != state->moves[state->index]) {
            PcUi_Fill(rect.x, rect.y, rect.width, ROW, -0.40f, PC_UI_DANGER, 0.22f);
            PcUi_Fill(rect.x, rect.y, 4, ROW, -0.41f, PC_UI_DANGER, 1);
        }
        if (!move) {
            PcUi_BoxLabel(font, "—", (PcUiRect){ rect.x + PC_UI_SPACE_MD, rect.y, 72, ROW }, 0, PC_UI_MUTED, PC_UI_TEXT_BODY);
            Rise(motion, MOTION_KNOWN + i, i, PC_UI_MOTION_TRAVEL, 0);
            continue;
        }
        char pp[16];
        SDL_snprintf(pp, sizeof(pp), "%u/%u", Param(state->pkm, PKM_PARAM_MOVE1_PP + i), Param(state->pkm, PKM_PARAM_MOVE1_MAX_PP + i));
        DrawRow(font, move, BADGE_KNOWN + i, rect, columns, pp);
        Rise(motion, MOTION_KNOWN + i, i, PC_UI_MOTION_TRAVEL, 0);
    }
}

// The start of a message's last page
static const u16 *LastPage(const u16 *text) {
    const u16 *page = text;
    for (const u16 *p = text; *p != 0xffff;) {
        if (*p != GFL_StrCmdGetIdentChar()) {
            p++;
            continue;
        }
        const bool clears = GFL_StrCmdGetCommandCategory(p) == STRCMD_CATEGORY_STREAM &&
                            GFL_StrCmdGetCommandIndex(p) == PAGE_CLEAR;
        p = GFL_StrCmdSkipCommand(p);
        if (clears)
            page = p;
    }
    return page;
}

// The game's own lines, 26 apart, centred down the panel: they stay where they are as they are printed
static void DrawWords(Font *font, const u16 *from, const u16 *to, PcUiRect rect) {
    enum { LINES = 3, LINE = 26 };
    u16 lines[LINES][96];
    u32 count = 0, length = 0;
    while (from < to && *from == 0xfffe)
        from++;
    for (const u16 *p = from; count < LINES; ) {
        const bool end = p >= to || *p == 0xffff;
        if (end || *p == 0xfffe) {
            lines[count++][length] = 0xffff;
            length = 0;
            if (end)
                break;
            p++;
        } else if (*p == GFL_StrCmdGetIdentChar()) {
            p = GFL_StrCmdSkipCommand(p);
        } else {
            if (length + 1 < SDL_arraysize(lines[0]))
                lines[count][length++] = *p;
            p++;
        }
    }
    // Two lines at least, as the game's window has
    const float top = rect.y + (rect.height - SDL_max(count, 2u) * LINE) / 2;
    for (u32 i = 0; i < count; i++)
        PcUi_LineText(font, lines[i], rect.x, top + i * LINE, rect.x + rect.width, PC_UI_WHITE, PC_UI_TEXT_BODY);
}

static void DrawAsked(const MoveTutorNativeState *state, PcUiRect panel) {
    Font *font = state->font;
    const float left = panel.x + PC_UI_SPACE_LG, right = panel.x + panel.width - PC_UI_SPACE_LG;
    const PcUiRect words = { left, panel.y, panel.width - 2 * PC_UI_SPACE_LG - BUTTON_WIDTH - PC_UI_SPACE_SM, panel.height };
    PcUiFrame_SubPanel(panel);
    if (state->text) {
        const u16 *from = state->textEnd ? state->text : LastPage(state->text), *to = state->textEnd;
        if (!to)
            for (to = from; *to != 0xffff;)
                to++;
        DrawWords(font, from, to, words);
    } else if (state->ready)
        DrawWords(font, prompt, prompt + SDL_arraysize(prompt), words);
    PcUiRect button = { right - BUTTON_WIDTH, panel.y + (panel.height - 80) / 2, BUTTON_WIDTH, 36 };
    AppTaskMenuNativeState answers;
    if (AppTaskMenu_GetNativeState(state->answers, &answers)) {
        for (u32 i = 0; i < answers.count; i++, button.y += 44) {
            const PcUiMotion motion = PcUi_MotionBegin();
            PcUi_Button(font, answers.labels[i], button, i == answers.cursor, (PcUiAction){ PC_UI_ACTION_MENU, (int)i });
            Rise(motion, MOTION_ANSWER + i, i, PC_UI_MOTION_TRAVEL, 0);
        }
    } else if (state->ready) {
        static const u32 labels[] = { EvolutionDemoBtlMain_Text_Teach, EvolutionDemoBtlMain_Text_Quit };
        for (u32 i = 0; i < 2; i++, button.y += 44) {
            u16 text[32];
            GFL_MsgDataLoadRawStr(texts, labels[i], text, SDL_arraysize(text));
            const PcUiMotion motion = PcUi_MotionBegin();
            PcUi_Button(font, text, button, false, (PcUiAction){ PC_UI_ACTION_KEY, i ? PAD_BUTTON_B : PAD_BUTTON_A });
            Rise(motion, MOTION_ANSWER + 0x10 + i, i, PC_UI_MOTION_TRAVEL, 0);
        }
    } else if (state->waiting)
        PcUiFrame_ReadOnKey(font, PAD_BUTTON_A, right, panel.y + panel.height - 32, true);
}

static void LoadPrompt(const MoveTutorNativeState *state) {
    prompt[0] = 0xffff;
    if (state->mode != MOVE_REMINDER_MODE_REMEMBER)
        return;
    // The game has the question among its messages and never asks it
    WordSet *words = GFL_WordSetSystemCreateDefault(HEAPID_USER);
    StrBuf *format = GFL_MsgDataLoadStrbufNew(texts, EvolutionDemoBtlMain_Text_WhichMoveShouldRemember);
    StrBuf *text = GFL_StrBufCreate(SDL_arraysize(prompt), HEAPID_USER);
    loadPokemonNicknameToStrbuf(words, 0, state->pkm);
    GFL_WordSetFormatStrbuf(words, text, format);
    const u16 *from = GFL_StrBufGetStringPtr(text);
    u32 i = 0;
    for (; from[i] != 0xffff && i + 1 < SDL_arraysize(prompt); i++)
        prompt[i] = from[i];
    prompt[i] = 0xffff;
    GFL_StrBufFree(text);
    GFL_StrBufFree(format);
    GFL_WordSetSystemFree(words);
}

// What of the screen takes a click and the keys: the list, an answer, or reading on
static void Sync(const MoveTutorNativeState *state) {
    const unsigned phase = state->ready ? 1 : state->answers ? 2 : state->text ? 3 : 0;
    if (input.phase != phase)
        walk.target = -1;
    PcUiInput_Sync(&input, state->moves, phase);
}

static const void *Owner(void) {
    MoveTutorNativeState state;
    return MoveTutor_GetNativeState(&state) ? state.moves : NULL;
}

static void Reset(void) {
    MsgData **banks[] = { &moveNames, &moveDescriptions, &texts };
    for (u32 i = 0; i < SDL_arraysize(banks); i++) {
        if (*banks[i])
            GFL_MsgDataFree(*banks[i]);
        *banks[i] = NULL;
    }
    input = (PcUiInput){ 0 };
    walk.target = -1;
    listStart = 0;
}

static bool Draw(void) {
    MoveTutorNativeState state;
    if (!MoveTutor_GetNativeState(&state))
        return false;
    Sync(&state);
    if (!texts) {
        moveNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_MOVE_NAMES, HEAPID_USER);
        moveDescriptions = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_BTL_MAIN_13, HEAPID_USER);
        texts = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_EVOLUTION_DEMO_BTL_MAIN, HEAPID_USER);
        LoadPrompt(&state);
    }
    if (walk.stay && walk.target >= 0)
        state.index = (u32)walk.target;
    PcUi_BeginControls(input.owner, input.phase);
    char counter[24];
    SDL_snprintf(counter, sizeof(counter), "%u / %u", SDL_min(state.index + 1, state.count), state.count);
    PcUiMenuFrame frame = PcUiFrame_Panel(state.font, "POKÉMON", "MOVE REMINDER", counter, PC_UI_CATEGORY_SUMMARY, NULL);
    PcUiFrame_Footer(state.font,
                     state.answers ? "Up/Down: Choose   {A}: Answer   {B}: No"
                     : state.text  ? "{A}: Continue"
                                   : "Up/Down: Browse   {A}: Teach   {B}: Quit",
                     NULL, false, false);
    const PcUiRect left = frame.left, right = frame.right;
    const float listFoot = left.y + LIST_HEIGHT + PC_UI_SPACE_SM, foot = left.height - LIST_HEIGHT - PC_UI_SPACE_SM;
    const float card = LIST_HEIGHT - KNOWN_HEIGHT - PC_UI_SPACE_SM;
    // While something is said, a click anywhere reads on
    if (state.text && !state.answers)
        PcUi_Control((PcUiShape){ .rect = frame.content }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
    DrawOffer(&state, (PcUiRect){ left.x, left.y, left.width, LIST_HEIGHT });
    DrawChosen(&state, (PcUiRect){ left.x, listFoot, left.width, foot });
    DrawPokemon(&state, (PcUiRect){ right.x, right.y, right.width, card });
    DrawKnown(&state, (PcUiRect){ right.x, right.y + card + PC_UI_SPACE_SM, right.width, KNOWN_HEIGHT });
    DrawAsked(&state, (PcUiRect){ right.x, listFoot, right.width, foot });
    return true;
}

static bool Event(PcVideo *video, const SDL_Event *event) {
    MoveTutorNativeState state;
    if (!MoveTutor_GetNativeState(&state))
        return false;
    Sync(&state);
    return PcUiInput_Event(&input, video, event);
}

static Uint16 Filter(Uint16 keys) {
    MoveTutorNativeState state;
    if (!MoveTutor_GetNativeState(&state))
        return keys;
    Sync(&state);
    Uint16 pressed;
    PcUiAction action;
    keys = PcUiInput_Read(&input, keys, &pressed, &action);
    AppTaskMenuNativeState answers;
    if (AppTaskMenu_GetNativeState(state.answers, &answers)) {
        if (action.kind == PC_UI_ACTION_MENU)
            walk = (PcUiWalk){ .target = action.value };
        keys = PcUiWalk_Keys(&walk, (int)answers.cursor, keys, PAD_KEY_UP, PAD_KEY_DOWN);
    } else if (state.ready) {
        // A click on a move brings it up to be looked at, as a touch did, and one on the move in hand picks it
        if (action.kind == PC_UI_ACTION_ROW && action.value == (int)state.index)
            keys |= PAD_BUTTON_A;
        else if (action.kind == PC_UI_ACTION_ROW)
            walk = (PcUiWalk){ .target = action.value };
        else if (walk.target < 0 && state.count > 1 &&
                 pressed & (state.index == 0 ? PAD_KEY_UP : state.index + 1 == state.count ? PAD_KEY_DOWN : 0)) {
            // The list goes round
            GFL_SndSEPlay(SEQ_SE_SELECT1);
            walk = (PcUiWalk){ .target = state.index ? 0 : (int)state.count - 1, .stay = true };
        }
        if (walk.target == (int)state.index)
            walk.target = -1;
        keys = PcUiWalk_Keys(&walk, (int)state.index, keys, PAD_KEY_UP, PAD_KEY_DOWN);
        // The game's cursor goes on to the empty rows of a list shorter than its four
        if (state.index + 1 >= state.count)
            keys &= ~PAD_KEY_DOWN;
    }
    if (keys)
        GCTX_HIDSetUsingTouch(FALSE);
    return keys;
}

const PcScreen PcScreenTutor = { Owner, Reset, Draw, Filter, Event };
