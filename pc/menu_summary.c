#include "app/p_status.h"
#include "constants/arc.h"
#include "constants/pokemon.h"
#include "constants/sound.h"
#include "constants/text_banks.h"
#include "dex_media.h"
#include "gfl/heap.h"
#include "gfl/key.h"
#include "gfl/sound.h"
#include "menu_apps.h"
#include "pml/personal.h"
#include "pml/poke_party.h"
#include "pml/species_names.h"
#include "pml/move.h"
#include "ui_assets.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_widgets.h"
#include <math.h>

// The game's message banks the pages read, held from the screen's first tick to its last
enum { ITEM_NAMES, MOVE_NAMES, ABILITY_NAMES, ABILITY_ABOUT, MOVE_ABOUT, BANKS };
static const u32 bankFiles[BANKS] = { TEXT_BANK_ITEM_NAMES, TEXT_BANK_MOVE_NAMES, TEXT_BANK_ABILITY_NAMES,
                                      TEXT_BANK_ABILITY_DESCRIPTIONS, TEXT_BANK_BTL_MAIN_13 };
static MsgData *banks[BANKS];

static Font *font;
static PcUiInput input;
static PcUiRepeat repeat;
// Keys the port has used, kept from the game until they are let go
static Uint16 swallowed;
static u32 ribbonCursor;
// The left column's two panels and the right column, under the tabs (set each frame by DrawSummary). The page's
// lines keep the heights they were laid out at: uy is added to those of the upper panel and ly to the lower's.
static PcUiRect upper, lower, side;
static float lx, lw, lr, uy, ly;
static bool backView, ribbonFocus;

static u32 Param(PartyPkm *pkm, u32 param) {
    return PokeParty_GetParam(pkm, param, NULL);
}

static bool State(PStatusNativeState *state) {
    if (!PStatus_GetNativeState(state))
        return false;
    const unsigned phase = state->page | (state->browsing << 8) | (state->confirming << 9) | (state->swapping << 10) |
                           (state->ready << 11);
    PcUiInput_Sync(&input, PStatus_GetNativeWork(), phase);
    return true;
}

static void DrawName(const PStatusNativeState *state, bool egg) {
    u16 nickname[64];
    PokeParty_GetParam(state->pkm, PKM_PARAM_NICKNAME_RAW, nickname);
    PcUi_RoleCenteredText(font, nickname, 44, 146, 379, 192, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_CARD_TITLE);
    if (egg)
        return;
    char label[96];
    SDL_snprintf(label, sizeof(label), "Lv. %u    %u / %u", Param(state->pkm, PKM_PARAM_LEVEL), state->partyIndex + 1,
                 state->param->partyCount);
    PcUi_RoleCenteredLabel(font, label, 44, 187, 379, 218, PC_UI_MUTED, PC_UI_TEXT_BODY);
}

// The Pokémon itself, which a click turns round; an Egg only stands there
static void DrawPicture(PartyPkm *pkm, bool egg) {
    PcDexMedia_SetPokemon(0, Param(pkm, PKM_PARAM_SPECIES), egg ? 0 : Param(pkm, PKM_PARAM_FORM),
                          egg ? 0 : Param(pkm, PKM_PARAM_SEX), egg ? 0 : PokeParty_IsRare(pkm),
                          Param(pkm, PKM_PARAM_PID), egg, !egg && backView);
    PcDexMedia_Play(!egg);
    PcDexMedia_Update();
    PcDexMedia_DrawPokemon(0, 211, 417, 170, 190);
    if (!egg)
        PcUi_Control((PcUiShape){ .rect = { 41, 227, 340, 190 } }, (PcUiAction){ PC_UI_ACTION_CUSTOM, 0 });
}

static void DrawVitals(PartyPkm *pkm) {
    const u32 first = Param(pkm, PKM_PARAM_TYPE1), second = Param(pkm, PKM_PARAM_TYPE2);
    PcUi_CenteredTypeBadge(first, 0, 6, first == second ? 150 : 79, 453, 122, 34);
    if (first != second)
        PcUi_CenteredTypeBadge(second, 1, 6, 221, 453, 122, 34);
    const u32 hp = Param(pkm, PKM_PARAM_HP), maximum = Param(pkm, PKM_PARAM_MAX_HP);
    char label[96];
    SDL_snprintf(label, sizeof(label), "HP  %u / %u", hp, maximum);
    PcUi_RoleCenteredLabel(font, label, 44, 500, 379, 530, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    PcUi_HpBar(72, 535, 278, 7, hp, maximum, 0);
}

static void DrawMarkings(const PStatusNativeState *state) {
    static const char *const marks[] = { "●", "▲", "■", "♥", "★", "◆" };
    const u32 set = Param(state->pkm, PKM_PARAM_MARKINGS);
    const bool open = state->ready && state->param->mode != PSTATUS_MODE_LOCK_MARKINGS;
    for (u32 i = 0; i < SDL_arraysize(marks); i++) {
        const PcUiRect at = { 91 + i * 40, 567, 32, 32 };
        const bool on = (set >> i) & 1;
        PcUi_SkinControl(PC_MENU_BUTTON, at, on,
                         (PcUiAction){ open ? PC_UI_ACTION_MARK : PC_UI_ACTION_NONE, i });
        PcUi_BoxLabel(font, marks[i], at, 2, on ? PC_UI_WHITE : PC_UI_MUTED, PC_UI_TEXT_BODY);
    }
}

// The right column
static void DrawPortrait(const PStatusNativeState *state) {
    const bool egg = Param(state->pkm, PKM_PARAM_IS_EGG);
    // Laid out about x = 211 from y = 146; stood in the middle of the right column
    PcUiFrame_SubPanel(side);
    PcUi_Origin(side.x + side.width / 2 - 212, side.y - 138);
    DrawName(state, egg);
    DrawPicture(state->pkm, egg);
    if (!egg) {
        DrawVitals(state->pkm);
        DrawMarkings(state);
    }
    PcUi_Origin(0, 0);
}

static void DrawTrainer(PartyPkm *pkm) {
    u16 name[64];
    PcUi_LineLabel(font, "Original Trainer", lx, uy + 261, lx + 195, PC_UI_INK_MUTED, PC_UI_TEXT_BODY);
    PokeParty_GetParam(pkm, PKM_PARAM_OT_NAME_RAW, name);
    PcUi_LineText(font, name, lx + 200, uy + 261, lx + 395, PC_UI_INK, PC_UI_TEXT_VALUE);
    char number[96];
    SDL_snprintf(number, sizeof(number), "ID No. %05u", Param(pkm, PKM_PARAM_ID) & 0xffff);
    PcUi_LineLabel(font, number, lx + 400, uy + 261, lr, PC_UI_INK, PC_UI_TEXT_BODY);
}

static void DrawHeldItem(PartyPkm *pkm) {
    PcUi_LineLabel(font, "Held item", lx, uy + 303, lx + 190, PC_UI_INK_MUTED, PC_UI_TEXT_BODY);
    const u32 item = Param(pkm, PKM_PARAM_ITEM);
    if (!item) {
        PcUi_LineLabel(font, "None", lx + 200, uy + 303, lr, PC_UI_INK, PC_UI_TEXT_VALUE);
        return;
    }
    PcUi_ItemIcon(item, 0, lx + 192, uy + 296, 40);
    PcMenu_Name(font, banks[ITEM_NAMES], item, lx + 240, uy + 303, lr, PC_UI_INK, PC_UI_TEXT_VALUE);
}

static void DrawExperience(PartyPkm *pkm) {
    const u32 level = Param(pkm, PKM_PARAM_LEVEL), experience = Param(pkm, PKM_PARAM_EXP);
    char text[96];
    PcUi_LineLabel(font, "Experience", lx, uy + 349, lx + 190, PC_UI_INK_MUTED, PC_UI_TEXT_BODY);
    SDL_snprintf(text, sizeof(text), "%u EXP", experience);
    PcUi_LineLabel(font, text, lx + 200, uy + 349, lx + 395, PC_UI_INK, PC_UI_TEXT_VALUE);
    SDL_strlcpy(text, "Maximum level", sizeof(text));
    if (level < 100) {
        const u32 next = PcUi_LevelExp(Param(pkm, PKM_PARAM_SPECIES), Param(pkm, PKM_PARAM_FORM), level + 1);
        SDL_snprintf(text, sizeof(text), "%u to Lv. %u", next > experience ? next - experience : 0, level + 1);
    }
    PcUi_LineLabel(font, text, lx + 400, uy + 349, lr, PC_UI_INK, PC_UI_TEXT_BODY);
}

static void DrawInfo(const PStatusNativeState *state) {
    PartyPkm *pkm = state->pkm;
    const bool egg = Param(pkm, PKM_PARAM_IS_EGG);
    PcUi_LineLabel(font, egg ? "EGG" : "POKÉMON INFO", lx, uy + 171, lr, PC_UI_INK, PC_UI_TEXT_CARD_TITLE);
    if (egg)
        PcUi_LineLabel(font, "A mysterious Pokémon Egg.", lx, uy + 261, lr, PC_UI_INK, PC_UI_TEXT_VALUE);
    else {
        u16 species[64];
        GFL_MsgDataLoadRawStr(g_PMLSpeciesNamesResident, Param(pkm, PKM_PARAM_SPECIES), species,
                              SDL_arraysize(species));
        PcUi_LineText(font, species, lx, uy + 207, lr, PC_UI_INK_MUTED, PC_UI_TEXT_BODY);
        DrawTrainer(pkm);
        DrawHeldItem(pkm);
        DrawExperience(pkm);
    }
    PcUi_LineLabel(font, "TRAINER MEMO", lx, ly + 449, lr, PcUi_Category()->second, PC_UI_TEXT_BODY);
    PcUi_LineText(font, state->memo[0], lx, ly + 483, lr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    PcUi_RoleParagraph(font, state->memo[1], lx, ly + 514, lr, ly + 592, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    PcUi_RoleParagraph(font, state->memo[2], lx, ly + 597, lr, ly + 635, PC_UI_MUTED, PC_UI_TEXT_STAT_VALUE);
}

// A figure of a move's, or a dash where it has none
static void DrawFigure(const char *label, u32 value, bool has, float x, float valueX, float valueRight, float y) {
    char text[16] = "—";
    if (has)
        SDL_snprintf(text, sizeof(text), "%u", value);
    PcUi_LineLabel(font, label, x, y, valueX - 6, PC_UI_MUTED, PC_UI_TEXT_BODY);
    PcUi_LineLabel(font, text, valueX, y, valueRight, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
}

static void DrawMoveDetail(u32 move, float y) {
    static const char *const categories[] = { "Status", "Physical", "Special" };
    const u32 category = PcUi_MoveParam(move, MOVE_PARAM_CATEGORY);
    const u32 power = PcUi_MoveParam(move, MOVE_PARAM_POWER);
    const u32 accuracy = PcUi_MoveParam(move, MOVE_PARAM_ACCURACY);
    PcUi_LineLabel(font, category < SDL_arraysize(categories) ? categories[category] : "", lx, y, lx + 160,
                   PcUi_Category()->second, PC_UI_TEXT_BODY);
    DrawFigure("Power", power, power > 1, lx + 170, lx + 256, lx + 330, y);
    DrawFigure("Accuracy", accuracy, accuracy && !PML_MoveIsAlwaysHit(move), lx + 340, lx + 466, lr, y);
    PcMenu_Paragraph(font, banks[MOVE_ABOUT], move, lx, y + 35, lr, y + 111, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
}

// The move in a slot of the list; the fifth is the one to be learned
static u32 MoveIn(const PStatusNativeState *state, u32 slot) {
    return slot == 4 ? state->param->move : Param(state->pkm, PKM_PARAM_MOVE1 + slot);
}

static void DrawMoveRow(const PStatusNativeState *state, u32 slot, bool forget) {
    const u32 move = MoveIn(state, slot);
    const float y = uy + 213 + slot * (forget ? 37 : 47);
    const bool swapped = (state->confirming || state->swapping) && state->swapSource == slot;
    PcUi_SkinControl(PC_MENU_LIGHT_ROW, (PcUiRect){ lx, y, lw, forget ? 35 : 44 },
                     !state->browsing && (state->moveCursor == slot || swapped),
                     (PcUiAction){ move && state->ready ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, slot });
    if (!move) {
        PcUi_LineLabel(font, "—", lx + 20, y + 6, lr, PC_UI_INK_MUTED, PC_UI_TEXT_BODY);
        return;
    }
    u16 name[64];
    GFL_MsgDataLoadRawStr(banks[MOVE_NAMES], move, name, SDL_arraysize(name));
    PcUi_RoleText(font, name, lx + 20, y + 6, lx + 310, y + 40, PC_UI_INK, PC_UI_TEXT_BODY);
    PcUi_TypeBadge(PcUi_MoveParam(move, MOVE_PARAM_TYPE), 2 + slot, 6, lx + 320, y + 7, 97, 28);
    char points[40] = "NEW";
    if (slot != 4)
        SDL_snprintf(points, sizeof(points), "%u / %u PP", Param(state->pkm, PKM_PARAM_MOVE1_PP + slot),
                     Param(state->pkm, PKM_PARAM_MOVE1_MAX_PP + slot));
    PcUi_LineLabel(font, points, lx + 440, y + 8, lr - 14, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_STAT_VALUE);
}

// Under the list while a move is chosen: the move, and what can be done with it
static void DrawChosenMove(const PStatusNativeState *state) {
    const u32 move = MoveIn(state, state->moveCursor);
    if (move)
        DrawMoveDetail(move, ly + 449);
    if (state->moveMessage[0] && state->moveMessage[0] != 0xffff)
        PcUi_RoleParagraph(font, state->moveMessage, lx, ly + 557, lr, ly + 598, PcUi_Category()->second,
                           PC_UI_TEXT_LABEL);
    else if (state->confirming && state->swapSource < 4) {
        PcUi_LineLabel(font, "REPLACING", lx, ly + 563, lx + 170, PC_UI_MUTED, PC_UI_TEXT_STAT_VALUE);
        PcMenu_Name(font, banks[MOVE_NAMES], MoveIn(state, state->swapSource), lx + 190, ly + 563, lr, PC_UI_WHITE,
                    PC_UI_TEXT_STAT_VALUE);
    }
    const char *hint = state->page == PSTATUS_PAGE_FORGET ? "{A}: Choose move   {B}: Cancel learning"
                                                          : "{A}: Pick up move to reorder   {B}: Return to stats";
    if (state->swapping)
        hint = "Choose a destination, then {A} to swap. {B} cancels.";
    if (state->confirming)
        hint = "{A}: Forget it and learn the new move   {B}: Cancel";
    PcUi_LineLabel(font, PcUi_Hint(hint), lx, ly + 600, lr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_LABEL);
}

// Under the list otherwise: the figures and the ability
static void DrawStats(PartyPkm *pkm) {
    // Two columns of three, 48 apart: each label at its column's left edge and each number at its right, with a
    // hairline under every row, so that no number stands against the next label
    static const struct {
        const char *label;
        u32 param;
    } stats[] = { { "HP", PKM_PARAM_MAX_HP },         { "Sp. Atk", PKM_PARAM_SP_ATTACK },
                  { "Attack", PKM_PARAM_ATTACK },     { "Sp. Def", PKM_PARAM_SP_DEFENSE },
                  { "Defense", PKM_PARAM_DEFENSE },   { "Speed", PKM_PARAM_SPEED } };
    const float gutter = 2 * PC_UI_SPACE_XL, statWidth = floorf((lw - gutter) / 2);
    for (u32 i = 0; i < SDL_arraysize(stats); i++) {
        const float x = lx + (i % 2) * (statWidth + gutter), y = ly + 444 + (i / 2) * 30;
        char text[48];
        SDL_snprintf(text, sizeof(text), "%u", Param(pkm, stats[i].param));
        PcUi_StatRow(font, stats[i].label, text, (PcUiRect){ x, y, statWidth, 28 }, false);
        PcUi_Fill(x, y + 28, statWidth, 1, -0.38f, PC_UI_DIVIDER, 1);
    }
    const u32 ability = Param(pkm, PKM_PARAM_ABILITY);
    PcMenu_Name(font, banks[ABILITY_NAMES], ability, lx, ly + 544, lr, PcUi_Category()->second, PC_UI_TEXT_BODY);
    PcMenu_Paragraph(font, banks[ABILITY_ABOUT], ability, lx, ly + 576, lr, ly + 628, PC_UI_WHITE,
                     PC_UI_TEXT_STAT_VALUE);
}

static void DrawMoves(const PStatusNativeState *state) {
    const bool forget = state->page == PSTATUS_PAGE_FORGET;
    PcUi_LineLabel(font, forget ? "CHOOSE A MOVE TO FORGET" : "MOVES", lx, uy + 170, lr, PC_UI_DEFAULT_COLOR,
                   PC_UI_TEXT_SECTION);
    const u32 slots = forget && state->param->move ? 5 : 4;
    for (u32 slot = 0; slot < slots; slot++)
        DrawMoveRow(state, slot, forget);
    if (!state->browsing && state->moveCursor < 5)
        DrawChosenMove(state);
    else
        DrawStats(state->pkm);
}

typedef struct {
    u16 name[100], description[256];
    u32 icon, palette;
} Ribbon;

// Reads one of the Pokémon's Ribbons; how many it has is returned
static u32 ReadRibbon(u32 index, Ribbon *ribbon) {
    return PStatus_GetNativeRibbon(index, ribbon->name, SDL_arraysize(ribbon->name), ribbon->description,
                                   SDL_arraysize(ribbon->description), &ribbon->icon, &ribbon->palette);
}

static void DrawRibbons(const PStatusNativeState *state) {
    (void)state;
    Ribbon ribbon;
    const u32 count = ReadRibbon(0, &ribbon);
    if (ribbonCursor >= count)
        ribbonCursor = 0;
    PcUi_LineLabel(font, "RIBBONS", lx, uy + 170, lr, PC_UI_INK, PC_UI_TEXT_CARD_TITLE);
    if (!count) {
        PcUi_LineLabel(font, "No Ribbons yet.", lx, uy + 271, lr, PC_UI_INK, PC_UI_TEXT_VALUE);
        PcUi_LineLabel(font, "Ribbons earned by this Pokémon appear here.", lx, ly + 483, lr, PC_UI_DEFAULT_COLOR,
                       PC_UI_TEXT_BODY);
        return;
    }
    const u32 start = PcUi_ListStart(0, ribbonCursor, 4, count);
    for (u32 row = 0; row < 4 && start + row < count; row++) {
        const u32 i = start + row;
        ReadRibbon(i, &ribbon);
        PcUi_SkinControl(PC_MENU_LIGHT_ROW, (PcUiRect){ lx, uy + 213 + row * 47, lw, 44 }, i == ribbonCursor,
                         (PcUiAction){ PC_UI_ACTION_ROW, i });
        PcUi_RibbonIcon(ribbon.icon, ribbon.palette, row, lx + 13, uy + 215 + row * 47, 40);
        PcUi_RoleText(font, ribbon.name, lx + 69, uy + 220 + row * 47, lr - 18, uy + 260 + row * 47, PC_UI_INK,
                      PC_UI_TEXT_BODY);
    }
    ReadRibbon(ribbonCursor, &ribbon);
    PcUi_LineText(font, ribbon.name, lx, ly + 449, lr, PcUi_Category()->second, PC_UI_TEXT_BODY);
    PcUi_RoleParagraph(font, ribbon.description, lx, ly + 489, lr, ly + 591, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    PcUi_LineLabel(font, PcUi_Hint("Click a Ribbon or use {A}, then Up/Down to browse."), lx, ly + 601, lr,
                   PC_UI_DEFAULT_COLOR, PC_UI_TEXT_LABEL);
}

enum { TABS = 3 };
// What each of the game's pages draws, and the tab it stands under
static const struct {
    void (*draw)(const PStatusNativeState *state);
    u32 tab;
} pages[] = { [PSTATUS_PAGE_INFO] = { DrawInfo, 0 },
              [PSTATUS_PAGE_SKILL] = { DrawMoves, 1 },
              [PSTATUS_PAGE_RIBBON] = { DrawRibbons, 2 },
              [PSTATUS_PAGE_FORGET] = { DrawMoves, 1 } };

static void DrawSummary(const PStatusNativeState *state) {
    font = state->font;
    // Section 13: the three pages are tabs across the content; the left column holds the page, in an upper and a
    // lower panel, and the right the Pokémon. The Summary is blue, with cyan beside it.
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "POKÉMON", "SUMMARY", NULL, PC_UI_CATEGORY_SUMMARY,
                                          "{L}/{R}: Page   Up/Down: Pokémon   V: Front/back");
    enum { TAB_HEIGHT = 36 };
    static const char *const tabs[TABS] = { "INFO", "MOVES", "RIBBONS" };
    for (u32 i = 0; i < TABS; i++)
        PcUi_Tab(font, tabs[i], PcUi_TabRect(frame.content, TABS, i), pages[state->page].tab == i,
                 (PcUiAction){ PC_UI_ACTION_TAB, (int)i });
    const float top = frame.content.y + TAB_HEIGHT + PC_UI_SPACE_MD,
                height = frame.content.y + frame.content.height - top;
    upper = (PcUiRect){ frame.left.x, top, frame.left.width, 262 };
    lower = (PcUiRect){ frame.left.x, top + upper.height + PC_UI_SPACE_SM, frame.left.width,
                        height - upper.height - PC_UI_SPACE_SM };
    side = (PcUiRect){ frame.right.x, top, frame.right.width, height };
    lx = upper.x + PC_UI_SPACE_LG;
    lw = upper.width - 2 * PC_UI_SPACE_LG;
    lr = lx + lw;
    uy = upper.y - 156;
    ly = lower.y - 435;
    PcUiFrame_SubPanel(upper);
    PcUiFrame_SubPanel(lower);
    // The Pokémon in the right column stays while the page beside it turns
    DrawPortrait(state);
    pages[state->page].draw(state);
}

void PcMenuSummary_Reset(void) {
    for (u32 i = 0; i < BANKS; i++) {
        if (banks[i])
            GFL_MsgDataFree(banks[i]);
        banks[i] = NULL;
    }
    input = (PcUiInput){ 0 };
    repeat = (PcUiRepeat){ 0 };
    swallowed = 0;
    ribbonCursor = 0;
    ribbonFocus = backView = false;
}

bool PcMenuSummary_Draw(void) {
    PStatusNativeState state;
    if (!State(&state))
        return false;
    for (u32 i = 0; i < BANKS; i++)
        if (!banks[i])
            banks[i] = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, bankFiles[i], HEAPID_USER);
    PcUi_BeginControls(input.owner, input.phase);
    DrawSummary(&state);
    return true;
}

// Front to back and back again; an Egg has no other side to be heard turning
static void TurnView(bool heard) {
    backView = !backView;
    if (heard)
        PcUi_Sound(PC_UI_SOUND_CHOOSE);
}

bool PcMenuSummary_HandleEvent(PcVideo *video, const SDL_Event *event) {
    PStatusNativeState state;
    if (!State(&state))
        return false;
    if (PcUi_HostShortcut(event, SDL_SCANCODE_V))
        TurnView(!Param(state.pkm, PKM_PARAM_IS_EGG));
    return PcUiInput_Event(&input, video, event);
}

// The tabs, by a click or by L and R
static void TurnPage(u32 page, Uint16 pressed, PcUiAction action) {
    int tab = action.kind == PC_UI_ACTION_TAB ? action.value : -1;
    if (pressed & PAD_BUTTON_L)
        tab = page ? page - 1 : TABS - 1;
    if (pressed & PAD_BUTTON_R)
        tab = page < TABS - 1 ? page + 1 : 0;
    if (tab >= 0 && PStatus_SetNativePage(tab))
        ribbonFocus = false;
}

// What was clicked inside a page
static void Click(const PStatusNativeState *state, PcUiAction action) {
    switch (action.kind) {
    case PC_UI_ACTION_ROW:
        if (state->page == PSTATUS_PAGE_RIBBON) {
            if (ribbonCursor != (u32)action.value)
                PcUi_Sound(PC_UI_SOUND_MOVE);
            ribbonCursor = action.value;
            ribbonFocus = true;
        } else if (PStatus_SetNativeMove(action.value) && (state->browsing || state->moveCursor != (u32)action.value))
            PcUi_Sound(PC_UI_SOUND_MOVE);
        break;
    case PC_UI_ACTION_CUSTOM:
        TurnView(true);
        break;
    case PC_UI_ACTION_MARK:
        if (action.value < 0 || action.value >= 6 || !state->ready ||
            state->param->mode == PSTATUS_MODE_LOCK_MARKINGS || Param(state->pkm, PKM_PARAM_IS_EGG))
            break;
        PokeParty_SetParam(state->pkm, PKM_PARAM_MARKINGS,
                           Param(state->pkm, PKM_PARAM_MARKINGS) ^ (1u << action.value));
        PcUi_Sound(PC_UI_SOUND_CHOOSE);
        break;
    default:
        break;
    }
}

// The Ribbon list is the port's own: A goes into it, B or turning aside leaves it, and A is never the game's
static Uint16 BrowseRibbons(Uint16 keys, Uint16 pressed, Uint16 steps) {
    Ribbon ribbon;
    const u32 count = ReadRibbon(0, &ribbon);
    // With no Ribbons there is no list to go into, and turning the page leaves it
    if (count && (pressed & PAD_BUTTON_A)) {
        if (!ribbonFocus)
            PcUi_Sound(PC_UI_SOUND_CHOOSE);
        ribbonFocus = true;
    }
    if (pressed & (PAD_KEY_LEFT | PAD_KEY_RIGHT))
        ribbonFocus = false;
    if (ribbonFocus) {
        if (count > 1 && (steps & (PAD_KEY_UP | PAD_KEY_DOWN))) {
            ribbonCursor = PcUi_GridMove(ribbonCursor, count, 1, steps);
            GFL_SndSEPlay(SEQ_SE_SELECT1);
        }
        keys &= ~(PAD_KEY_UP | PAD_KEY_DOWN);
        if (pressed & PAD_BUTTON_B) {
            ribbonFocus = false;
            PcUi_Sound(PC_UI_SOUND_BACK);
            swallowed |= PAD_BUTTON_B;
            keys &= ~PAD_BUTTON_B;
        }
    }
    return keys & ~PAD_BUTTON_A;
}

Uint16 PcMenuSummary_FilterKeys(Uint16 keys) {
    PStatusNativeState state;
    if (!State(&state))
        return keys;
    Uint16 pressed;
    PcUiAction action;
    keys = PcUiInput_Read(&input, keys, &pressed, &action);
    swallowed &= keys;
    keys &= ~swallowed;
    // The game repeats by its own timing and moves through moves only on a press: it is given each of the port's steps
    // as a press. The pages are tabs, which a held key does not turn.
    const Uint16 steps = PcUiRepeat_Read(&repeat, keys);
    keys = (keys & ~PAD_PLUS_KEY_MASK) | (steps & (PAD_KEY_UP | PAD_KEY_DOWN)) |
           (pressed & (PAD_KEY_LEFT | PAD_KEY_RIGHT));
    keys &= ~(PAD_BUTTON_L | PAD_BUTTON_R);
    TurnPage(state.page, pressed, action);
    Click(&state, action);
    return state.page == PSTATUS_PAGE_RIBBON ? BrowseRibbons(keys, pressed, steps) : keys;
}
