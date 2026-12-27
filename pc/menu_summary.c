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

static Font *font;
static PcUiInput input;
static PcUiRepeat repeat;
// Keys the port has used, kept from the game until they are let go
static Uint16 swallowed;
static MsgData *itemNames, *moveNames, *abilityNames, *abilityDescriptions, *moveDescriptions;
static u32 ribbonCursor;
// The left column's two panels and the right column, under the tabs (set each frame by DrawSummary). The page's
// lines keep the heights they were laid out at: uy is added to those of the upper panel and ly to the lower's.
static PcUiRect upper, lower, side;
static float lx, lw, lr, uy, ly;
static bool backView, ribbonFocus;
static u32 Param(PartyPkm *pkm, u32 param) {
    return PokeParty_GetParam(pkm, param, NULL);
}

static void DrawSummaryPortrait(PStatusNativeState *state) {
    PartyPkm *pkm = state->pkm;
    bool egg = Param(pkm, PKM_PARAM_IS_EGG);
    u16 text[64];
    // Laid out about x = 211 from y = 146; stood in the middle of the right column
    PcUiFrame_SubPanel(side);
    PcUi_Origin(side.x + side.width / 2 - 212, side.y - 138);
    PokeParty_GetParam(pkm, PKM_PARAM_NICKNAME_RAW, text);
    PcUi_RoleCenteredText(font, text, 44, 146, 379, 192, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_CARD_TITLE);
    char label[96];
    SDL_snprintf(label, sizeof(label), "Lv. %u    %u / %u", Param(pkm, PKM_PARAM_LEVEL), state->partyIndex + 1,
                 state->param->partyCount);
    if (!egg)
        PcUi_RoleCenteredLabel(font, label, 44, 187, 379, 218, PC_UI_MUTED, PC_UI_TEXT_BODY);
    u32 species = Param(pkm, PKM_PARAM_SPECIES);
    PcDexMedia_SetPokemon(0, species, egg ? 0 : Param(pkm, PKM_PARAM_FORM), egg ? 0 : Param(pkm, PKM_PARAM_SEX),
                          egg ? 0 : PokeParty_IsRare(pkm), Param(pkm, PKM_PARAM_PID), egg, !egg && backView);
    PcDexMedia_Play(!egg);
    PcDexMedia_Update();
    PcDexMedia_DrawPokemon(0, 211, 417, 170, 190);
    if (!egg)
        PcUi_Control((PcUiShape){ .rect = { 41, 227, 340, 190 } }, (PcUiAction){ PC_UI_ACTION_CUSTOM, 0 });
    if (!egg) {
        u32 type1 = Param(pkm, PKM_PARAM_TYPE1), type2 = Param(pkm, PKM_PARAM_TYPE2);
        PcUi_CenteredTypeBadge(type1, 0, 6, type1 == type2 ? 150 : 79, 453, 122, 34);
        if (type1 != type2)
            PcUi_CenteredTypeBadge(type2, 1, 6, 221, 453, 122, 34);
        SDL_snprintf(label, sizeof(label), "HP  %u / %u", Param(pkm, PKM_PARAM_HP), Param(pkm, PKM_PARAM_MAX_HP));
        PcUi_RoleCenteredLabel(font, label, 44, 500, 379, 530, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        // The bar grows from nothing for each Pokémon that comes up, in the colour it ends in
        static u8 health;
        const u32 hp = Param(pkm, PKM_PARAM_HP), maximum = Param(pkm, PKM_PARAM_MAX_HP);
        const float grown = PcUi_Shown(&health, Param(pkm, PKM_PARAM_PID), 0, PC_UI_MOTION_VALUE);
        PcUi_HpBar(72, 535, 278, 7, 0, maximum, 0);
        if (hp && maximum)
            PcUi_Solid(72, 535, SDL_max(2.0f, 278 * SDL_min(hp, maximum) / (float)maximum) * grown, 7, PcUi_HpColor(hp, maximum), 1);
        static const char *const marks[] = { "●", "▲", "■", "♥", "★", "◆" };
        u32 markings = Param(pkm, PKM_PARAM_MARKINGS);
        for (u32 i = 0; i < 6; i++) {
            float x = 91 + i * 40;
            PcUi_SkinControl(PC_MENU_BUTTON, (PcUiRect){ x, 567, 32, 32 }, (markings >> i) & 1,
                             (PcUiAction){ state->ready && state->param->mode != PSTATUS_MODE_LOCK_MARKINGS
                                               ? PC_UI_ACTION_MARK
                                               : PC_UI_ACTION_NONE,
                                           i });
            PcUi_BoxLabel(font, marks[i], (PcUiRect){ x, 567, 32, 32 }, 2, (markings & (1u << i)) ? PC_UI_WHITE : PC_UI_MUTED,
                          PC_UI_TEXT_BODY);
        }
    }
    PcUi_Origin(0, 0);
}

static void DrawInfo(PStatusNativeState *state) {
    PartyPkm *pkm = state->pkm;
    bool egg = Param(pkm, PKM_PARAM_IS_EGG);
    u16 text[64];
    PcUi_LineLabel(font, egg ? "EGG" : "POKÉMON INFO", lx, uy + 171, lr, PC_UI_INK, PC_UI_TEXT_CARD_TITLE);
    if (!egg) {
        GFL_MsgDataLoadRawStr(g_PMLSpeciesNamesResident, Param(pkm, PKM_PARAM_SPECIES), text, SDL_arraysize(text));
        PcUi_LineText(font, text, lx, uy + 207, lr, PC_UI_INK_MUTED, PC_UI_TEXT_BODY);
        char value[96];
        PcUi_LineLabel(font, "Original Trainer", lx, uy + 261, lx + 195, PC_UI_INK_MUTED, PC_UI_TEXT_BODY);
        PokeParty_GetParam(pkm, PKM_PARAM_OT_NAME_RAW, text);
        PcUi_LineText(font, text, lx + 200, uy + 261, lx + 395, PC_UI_INK, PC_UI_TEXT_VALUE);
        SDL_snprintf(value, sizeof(value), "ID No. %05u", Param(pkm, PKM_PARAM_ID) & 0xffff);
        PcUi_LineLabel(font, value, lx + 400, uy + 261, lr, PC_UI_INK, PC_UI_TEXT_BODY);
        PcUi_LineLabel(font, "Held item", lx, uy + 303, lx + 190, PC_UI_INK_MUTED, PC_UI_TEXT_BODY);
        u32 item = Param(pkm, PKM_PARAM_ITEM);
        if (item) {
            PcUi_ItemIcon(item, 0, lx + 192, uy + 296, 40);
            PcMenu_Name(font, itemNames, item, lx + 240, uy + 303, lr, PC_UI_INK, PC_UI_TEXT_VALUE);
        } else
            PcUi_LineLabel(font, "None", lx + 200, uy + 303, lr, PC_UI_INK, PC_UI_TEXT_VALUE);
        PcUi_LineLabel(font, "Experience", lx, uy + 349, lx + 190, PC_UI_INK_MUTED, PC_UI_TEXT_BODY);
        u32 level = Param(pkm, PKM_PARAM_LEVEL), exp = Param(pkm, PKM_PARAM_EXP);
        SDL_snprintf(value, sizeof(value), "%u EXP", exp);
        PcUi_LineLabel(font, value, lx + 200, uy + 349, lx + 395, PC_UI_INK, PC_UI_TEXT_VALUE);
        if (level < 100) {
            u32 next = PcUi_LevelExp(Param(pkm, PKM_PARAM_SPECIES), Param(pkm, PKM_PARAM_FORM), level + 1);
            SDL_snprintf(value, sizeof(value), "%u to Lv. %u", next > exp ? next - exp : 0, level + 1);
        } else
            SDL_strlcpy(value, "Maximum level", sizeof(value));
        PcUi_LineLabel(font, value, lx + 400, uy + 349, lr, PC_UI_INK, PC_UI_TEXT_BODY);
    } else
        PcUi_LineLabel(font, "A mysterious Pokémon Egg.", lx, uy + 261, lr, PC_UI_INK, PC_UI_TEXT_VALUE);
    PcUi_LineLabel(font, "TRAINER MEMO", lx, ly + 449, lr, PcUi_Category()->second, PC_UI_TEXT_BODY);
    PcUi_LineText(font, state->memo[0], lx, ly + 483, lr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    PcUi_RoleParagraph(font, state->memo[1], lx, ly + 514, lr, ly + 592, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    PcUi_RoleParagraph(font, state->memo[2], lx, ly + 597, lr, ly + 635, PC_UI_MUTED, PC_UI_TEXT_STAT_VALUE);
}

static void DrawMoveDetail(u32 move, float y) {
    u32 power = PcUi_MoveParam(move, MOVE_PARAM_POWER);
    u32 accuracy = PcUi_MoveParam(move, MOVE_PARAM_ACCURACY);
    static const char *const categories[] = { "Status", "Physical", "Special" };
    s32 category = (s32)PcUi_MoveParam(move, MOVE_PARAM_CATEGORY);
    char powerText[16], accuracyText[16];
    if (power > 1)
        SDL_snprintf(powerText, sizeof(powerText), "%u", power);
    else
        SDL_strlcpy(powerText, "—", sizeof(powerText));
    if (accuracy && !PML_MoveIsAlwaysHit(move))
        SDL_snprintf(accuracyText, sizeof(accuracyText), "%u", accuracy);
    else
        SDL_strlcpy(accuracyText, "—", sizeof(accuracyText));
    PcUi_LineLabel(font, category >= 0 && category < 3 ? categories[category] : "", lx, y, lx + 160, PcUi_Category()->second,
                   PC_UI_TEXT_BODY);
    PcUi_LineLabel(font, "Power", lx + 170, y, lx + 250, PC_UI_MUTED, PC_UI_TEXT_BODY);
    PcUi_LineLabel(font, powerText, lx + 256, y, lx + 330, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    PcUi_LineLabel(font, "Accuracy", lx + 340, y, lx + 460, PC_UI_MUTED, PC_UI_TEXT_BODY);
    PcUi_LineLabel(font, accuracyText, lx + 466, y, lr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    PcMenu_Paragraph(font, moveDescriptions, move, lx, y + 35, lr, y + 111, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
}

static void DrawMoves(PStatusNativeState *state) {
    bool forget = state->page == PSTATUS_PAGE_FORGET;
    PcUi_LineLabel(font, forget ? "CHOOSE A MOVE TO FORGET" : "MOVES", lx, uy + 170, lr, PC_UI_DEFAULT_COLOR,
                   PC_UI_TEXT_SECTION);
    for (u32 i = 0; i < (forget && state->param->move ? 5u : 4u); i++) {
        u32 move = i == 4 ? state->param->move : Param(state->pkm, PKM_PARAM_MOVE1 + i);
        float y = uy + 213 + i * (forget ? 37 : 47);
        bool selected = !state->browsing &&
                        (state->moveCursor == i || ((state->confirming || state->swapping) && state->swapSource == i));
        PcUi_SkinControl(PC_MENU_LIGHT_ROW, (PcUiRect){ lx, y, lw, forget ? 35 : 44 }, selected,
                         (PcUiAction){ move && state->ready ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, i });
        // A move that has come to another row is lit there. Another Pokémon's rows are other things.
        static u8 moved;
        const float lit = PcUi_Changed(&moved, Param(state->pkm, PKM_PARAM_PID) << 3 | i, move, PC_UI_MOTION_FLASH);
        if (lit > 0)
            PcUi_Fill(lx, y, lw, forget ? 35 : 44, -0.416f, PcUi_Category()->pale, 0.35f * lit);
        if (!move) {
            PcUi_LineLabel(font, "—", lx + 20, y + 6, lr, PC_UI_INK_MUTED, PC_UI_TEXT_BODY);
            continue;
        }
        u16 moveName[64];
        GFL_MsgDataLoadRawStr(moveNames, move, moveName, SDL_arraysize(moveName));
        PcUi_RoleText(font, moveName, lx + 20, y + 6, lx + 310, y + 40, PC_UI_INK, PC_UI_TEXT_BODY);
        PcUi_TypeBadge(PcUi_MoveParam(move, MOVE_PARAM_TYPE), 2 + i, 6, lx + 320, y + 7, 97, 28);
        char text[40];
        if (i == 4)
            SDL_strlcpy(text, "NEW", sizeof(text));
        else
            SDL_snprintf(text, sizeof(text), "%u / %u PP", Param(state->pkm, PKM_PARAM_MOVE1_PP + i),
                         Param(state->pkm, PKM_PARAM_MOVE1_MAX_PP + i));
        PcUi_LineLabel(font, text, lx + 440, y + 8, lr - 14, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_STAT_VALUE);
    }
    if (!state->browsing && state->moveCursor < 5) {
        u32 move = state->moveCursor == 4 ? state->param->move : Param(state->pkm, PKM_PARAM_MOVE1 + state->moveCursor);
        if (move)
            DrawMoveDetail(move, ly + 449);
        if (state->moveMessage[0] && state->moveMessage[0] != 0xffff)
            PcUi_RoleParagraph(font, state->moveMessage, lx, ly + 557, lr, ly + 598, PcUi_Category()->second, PC_UI_TEXT_LABEL);
        else if (state->confirming && state->swapSource < 4) {
            PcUi_LineLabel(font, "REPLACING", lx, ly + 563, lx + 170, PC_UI_MUTED, PC_UI_TEXT_STAT_VALUE);
            PcMenu_Name(font, moveNames, Param(state->pkm, PKM_PARAM_MOVE1 + state->swapSource), lx + 190, ly + 563, lr,
                        PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
        }
        PcUi_LineLabel(font,
                       state->confirming ? PcUi_Hint("{A}: Forget it and learn the new move   {B}: Cancel")
                       : state->swapping ? PcUi_Hint("Choose a destination, then {A} to swap. {B} cancels.")
                       : forget          ? PcUi_Hint("{A}: Choose move   {B}: Cancel learning")
                                         : PcUi_Hint("{A}: Pick up move to reorder   {B}: Return to stats"),
                       lx, ly + 600, lr, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_LABEL);
    } else {
        static const u32 params[] = { PKM_PARAM_MAX_HP,    PKM_PARAM_ATTACK,     PKM_PARAM_DEFENSE,
                                      PKM_PARAM_SP_ATTACK, PKM_PARAM_SP_DEFENSE, PKM_PARAM_SPEED };
        static const char *const labels[] = { "HP", "Attack", "Defense", "Sp. Atk", "Sp. Def", "Speed" };
        char text[48];
        // Two columns of three, 48 apart: each label at its column's left edge and each number at its right, with a
        // hairline under every row, so that no number stands against the next label
        static const u32 order[] = { 0, 3, 1, 4, 2, 5 };
        const float gutter = 2 * PC_UI_SPACE_XL, statWidth = SDL_floorf((lw - gutter) / 2);
        for (u32 i = 0; i < 6; i++) {
            float x = lx + (i % 2) * (statWidth + gutter), y = ly + 444 + (i / 2) * 30;
            SDL_snprintf(text, sizeof(text), "%u", Param(state->pkm, params[order[i]]));
            PcUi_StatRow(font, labels[order[i]], text, (PcUiRect){ x, y, statWidth, 28 }, false);
            PcUi_Fill(x, y + 28, statWidth, 1, -0.38f, PC_UI_DIVIDER, 1);
        }
        u32 ability = Param(state->pkm, PKM_PARAM_ABILITY);
        PcMenu_Name(font, abilityNames, ability, lx, ly + 544, lr, PcUi_Category()->second, PC_UI_TEXT_BODY);
        PcMenu_Paragraph(font, abilityDescriptions, ability, lx, ly + 576, lr, ly + 628, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
    }
}

static void DrawRibbons(void) {
    u16 name[100], description[256];
    u32 icon, palette;
    u32 count = PStatus_GetNativeRibbon(0, name, 100, description, 256, &icon, &palette);
    if (ribbonCursor >= count)
        ribbonCursor = 0;
    PcUi_LineLabel(font, "RIBBONS", lx, uy + 170, lr, PC_UI_INK, PC_UI_TEXT_CARD_TITLE);
    if (!count) {
        PcUi_LineLabel(font, "No Ribbons yet.", lx, uy + 271, lr, PC_UI_INK, PC_UI_TEXT_VALUE);
        PcUi_LineLabel(font, "Ribbons earned by this Pokémon appear here.", lx, ly + 483, lr, PC_UI_DEFAULT_COLOR,
                       PC_UI_TEXT_BODY);
        return;
    }
    u32 start = PcUi_ListStart(0, ribbonCursor, 4, count);
    for (u32 row = 0; row < 4 && start + row < count; row++) {
        u32 i = start + row;
        PStatus_GetNativeRibbon(i, name, 100, description, 256, &icon, &palette);
        PcUi_SkinControl(PC_MENU_LIGHT_ROW, (PcUiRect){ lx, uy + 213 + row * 47, lw, 44 }, i == ribbonCursor,
                         (PcUiAction){ PC_UI_ACTION_ROW, i });
        PcUi_RibbonIcon(icon, palette, row, lx + 13, uy + 215 + row * 47, 40);
        PcUi_RoleText(font, name, lx + 69, uy + 220 + row * 47, lr - 18, uy + 260 + row * 47, PC_UI_INK, PC_UI_TEXT_BODY);
    }
    PStatus_GetNativeRibbon(ribbonCursor, name, 100, description, 256, &icon, &palette);
    PcUi_LineText(font, name, lx, ly + 449, lr, PcUi_Category()->second, PC_UI_TEXT_BODY);
    PcUi_RoleParagraph(font, description, lx, ly + 489, lr, ly + 591, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    PcUi_LineLabel(font, PcUi_Hint("Click a Ribbon or use {A}, then Up/Down to browse."), lx, ly + 601, lr, PC_UI_DEFAULT_COLOR,
                   PC_UI_TEXT_LABEL);
}

static void DrawSummary(PStatusNativeState *state) {
    font = state->font;
    // Section 13: the three pages are tabs across the content; the left column holds the page, in an upper and a
    // lower panel, and the right the Pokémon. The Summary is blue, with cyan beside it.
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "POKÉMON", "SUMMARY", NULL, PC_UI_CATEGORY_SUMMARY,
                                          "{L}/{R}: Page   Up/Down: Pokémon   V: Front/back");
    enum { TAB_HEIGHT = 36 };
    static const char *const tabs[] = { "INFO", "MOVES", "RIBBONS" };
    const bool on[] = { state->page == PSTATUS_PAGE_INFO,
                        state->page == PSTATUS_PAGE_SKILL || state->page == PSTATUS_PAGE_FORGET,
                        state->page == PSTATUS_PAGE_RIBBON };
    for (u32 i = 0; i < 3; i++)
        PcUi_Tab(font, tabs[i], PcUi_TabRect(frame.content, 3, i), on[i], (PcUiAction){ PC_UI_ACTION_TAB, (int)i });
    const float top = frame.content.y + TAB_HEIGHT + PC_UI_SPACE_MD, height = frame.content.y + frame.content.height - top;
    upper = (PcUiRect){ frame.left.x, top, frame.left.width, 262 };
    lower = (PcUiRect){ frame.left.x, top + upper.height + PC_UI_SPACE_SM, frame.left.width, height - upper.height - PC_UI_SPACE_SM };
    side = (PcUiRect){ frame.right.x, top, frame.right.width, height };
    lx = upper.x + PC_UI_SPACE_LG;
    lw = upper.width - 2 * PC_UI_SPACE_LG;
    lr = lx + lw;
    uy = upper.y - 156;
    ly = lower.y - 435;
    PcUiFrame_SubPanel(upper);
    PcUiFrame_SubPanel(lower);
    // The Pokémon in the right column stays while the page beside it turns
    PcUiFrame_Page(on[2] ? 2 : on[1], (PcUiRect){ upper.x, upper.y, upper.width, lower.y + lower.height - upper.y });
    DrawSummaryPortrait(state);
    if (state->page == PSTATUS_PAGE_INFO)
        DrawInfo(state);
    else if (state->page == PSTATUS_PAGE_RIBBON)
        DrawRibbons();
    else
        DrawMoves(state);
}

static void Sync(const PStatusNativeState *state) {
    unsigned phase = state->page | (state->browsing << 8) | (state->confirming << 9) | (state->swapping << 10) |
                     (state->ready << 11);
    PcUiInput_Sync(&input, PStatus_GetNativeWork(), phase);
}
void PcMenuSummary_Reset(void) {
    MsgData **banks[] = { &itemNames, &moveNames, &abilityNames, &abilityDescriptions, &moveDescriptions };
    for (u32 i = 0; i < SDL_arraysize(banks); i++) {
        if (*banks[i])
            GFL_MsgDataFree(*banks[i]);
        *banks[i] = NULL;
    }
    input = (PcUiInput){ 0 };
    repeat = (PcUiRepeat){ 0 };
    swallowed = 0;
    ribbonCursor = 0;
    ribbonFocus = backView = false;
}
bool PcMenuSummary_Draw(void) {
    PStatusNativeState state;
    if (!PStatus_GetNativeState(&state))
        return false;
    Sync(&state);
    if (!itemNames) {
        itemNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ITEM_NAMES, HEAPID_USER);
        moveNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_MOVE_NAMES, HEAPID_USER);
        abilityNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ABILITY_NAMES, HEAPID_USER);
        abilityDescriptions =
            GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ABILITY_DESCRIPTIONS, HEAPID_USER);
        moveDescriptions = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_BTL_MAIN_13, HEAPID_USER);
    }
    PcUi_BeginControls(input.owner, input.phase);
    DrawSummary(&state);
    return true;
}
bool PcMenuSummary_HandleEvent(PcVideo *video, const SDL_Event *event) {
    PStatusNativeState state;
    if (!PStatus_GetNativeState(&state))
        return false;
    Sync(&state);
    if (PcUi_HostShortcut(event, SDL_SCANCODE_V)) {
        backView = !backView;
        if (!Param(state.pkm, PKM_PARAM_IS_EGG))
            PcUi_Sound(PC_UI_SOUND_CHOOSE);
    }
    return PcUiInput_Event(&input, video, event);
}
Uint16 PcMenuSummary_FilterKeys(Uint16 keys) {
    PStatusNativeState state;
    if (!PStatus_GetNativeState(&state))
        return keys;
    Sync(&state);
    Uint16 pressed;
    PcUiAction action;
    keys = PcUiInput_Read(&input, keys, &pressed, &action);
    swallowed &= keys;
    keys &= ~swallowed;
    // The game repeats by its own timing and moves through moves only on a press: it is given each of the port's steps
    // as a press. The pages are tabs, which a held key does not turn.
    const Uint16 steps = PcUiRepeat_Read(&repeat, keys);
    keys = (keys & ~PAD_PLUS_KEY_MASK) | (steps & (PAD_KEY_UP | PAD_KEY_DOWN)) | (pressed & (PAD_KEY_LEFT | PAD_KEY_RIGHT));
    int tab = action.kind == PC_UI_ACTION_TAB ? action.value : -1;
    if (pressed & PAD_BUTTON_L)
        tab = state.page ? state.page - 1 : 2;
    if (pressed & PAD_BUTTON_R)
        tab = state.page < 2 ? state.page + 1 : 0;
    keys &= ~(PAD_BUTTON_L | PAD_BUTTON_R);
    if (tab >= 0 && PStatus_SetNativePage(tab))
        ribbonFocus = false;
    if (action.kind == PC_UI_ACTION_ROW) {
        if (state.page == PSTATUS_PAGE_RIBBON) {
            if (ribbonCursor != (u32)action.value)
                PcUi_Sound(PC_UI_SOUND_MOVE);
            ribbonCursor = action.value;
            ribbonFocus = true;
        } else if (PStatus_SetNativeMove(action.value) && (state.browsing || state.moveCursor != (u32)action.value))
            PcUi_Sound(PC_UI_SOUND_MOVE);
    }
    if (action.kind == PC_UI_ACTION_CUSTOM) {
        backView = !backView;
        PcUi_Sound(PC_UI_SOUND_CHOOSE);
    }
    if (action.kind == PC_UI_ACTION_MARK && action.value >= 0 && action.value < 6 && state.ready &&
        state.param->mode != PSTATUS_MODE_LOCK_MARKINGS && !Param(state.pkm, PKM_PARAM_IS_EGG)) {
        PokeParty_SetParam(state.pkm, PKM_PARAM_MARKINGS, Param(state.pkm, PKM_PARAM_MARKINGS) ^ (1u << action.value));
        PcUi_Sound(PC_UI_SOUND_CHOOSE);
    }
    if (state.page == PSTATUS_PAGE_RIBBON) {
        u16 name[100], desc[256];
        u32 icon, palette;
        u32 count = PStatus_GetNativeRibbon(0, name, 100, desc, 256, &icon, &palette);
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
        keys &= ~PAD_BUTTON_A;
    }
    return keys;
}
