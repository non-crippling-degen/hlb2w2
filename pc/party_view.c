#include "party_view.h"
#include "constants/arc.h"
#include "constants/pokemon.h"
#include "constants/text_banks.h"
#include "dex_media.h"
#include "gfl/arc_util.h"
#include "gfl/heap.h"
#include "gfl/key.h"
#include "gfl/msg.h"
#include "gx_backend.h"
#include "pml/personal.h"
#include "pml/poke_party.h"
#include "pml/species_names.h"
#include "system/poke_icon.h"
#include "ui_assets.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_widgets.h"

static MsgData *itemNames, *abilityNames, *natureNames, *moveNames;
static u32 animationFrame;
static struct {
    u32 file, palette;
    bool loaded;
    u16 pixels[32 * 64];
} icons[PARTY_SIZE];

// Asked every tick for every member, and read from the game's files for each move: kept for as long as every byte of
// the Pokémon is the same, which is all that it follows from
static struct {
    PartyPkm pkm;
    PcPartyMember member;
} known[8];
static u32 nextKnown;
void PcPartyView_ReadMember(PcPartyMember *member, PartyPkm *pkm) {
    *member = (PcPartyMember){ .pkm = pkm };
    if (!pkm)
        return;
    for (u32 i = 0; i < SDL_arraysize(known); i++)
        if (known[i].member.pkm && !SDL_memcmp(&known[i].pkm, pkm, sizeof(*pkm))) {
            *member = known[i].member;
            member->pkm = pkm;
            return;
        }
    member->hp = PokeParty_GetParam(pkm, PKM_PARAM_HP, NULL);
    member->maxHp = PokeParty_GetParam(pkm, PKM_PARAM_MAX_HP, NULL);
    member->level = PokeParty_GetParam(pkm, PKM_PARAM_LEVEL, NULL);
    member->status = GetStatusCond(pkm);
    member->type1 = PokeParty_GetParam(pkm, PKM_PARAM_TYPE1, NULL);
    member->type2 = PokeParty_GetParam(pkm, PKM_PARAM_TYPE2, NULL);
    member->ability = PokeParty_GetParam(pkm, PKM_PARAM_ABILITY, NULL);
    member->item = PokeParty_GetParam(pkm, PKM_PARAM_ITEM, NULL);
    member->attack = PokeParty_GetParam(pkm, PKM_PARAM_ATTACK, NULL);
    member->defense = PokeParty_GetParam(pkm, PKM_PARAM_DEFENSE, NULL);
    member->spAttack = PokeParty_GetParam(pkm, PKM_PARAM_SP_ATTACK, NULL);
    member->spDefense = PokeParty_GetParam(pkm, PKM_PARAM_SP_DEFENSE, NULL);
    member->speed = PokeParty_GetParam(pkm, PKM_PARAM_SPEED, NULL);
    for (u32 i = 0; i < 4; i++) {
        member->moves[i] = PokeParty_GetParam(pkm, PKM_PARAM_MOVE1 + i, NULL);
        member->pp[i] = PokeParty_GetParam(pkm, PKM_PARAM_MOVE1_PP + i, NULL);
        member->maxPp[i] = PokeParty_GetParam(pkm, PKM_PARAM_MOVE1_MAX_PP + i, NULL);
    }
    known[nextKnown].pkm = *pkm;
    known[nextKnown].member = *member;
    nextKnown = (nextKnown + 1) % SDL_arraysize(known);
}

static void DrawIcon(PartyPkm *pkm, u32 slot, float x, float y, bool selected) {
    const PcUiPokemonFacts facts = PcUi_PokemonFacts(PokeParty_GetBoxPkm(pkm));
    const u32 file = facts.icon, paletteIndex = facts.palette;
    if (!icons[slot].loaded || icons[slot].file != file || icons[slot].palette != paletteIndex) {
        NNSG2dCharacterData *chars;
        NNSG2dPaletteData *palette;
        void *charFile = GFL_G2DIOReadOBJNCGR(ARCID_POKEICON, file, FALSE, &chars, HEAPID_USER);
        void *paletteFile = GFL_G2DIOReadNCLR(ARCID_POKEICON, PokeIcon_GetPaletteFile(), &palette, HEAPID_USER);
        SDL_zero(icons[slot]);
        icons[slot].file = file;
        icons[slot].palette = paletteIndex;
        if (charFile && paletteFile && chars->szByte >= 1024 && palette->szByte >= (paletteIndex + 1) * 32) {
            const u8 *tiles = chars->pRawData;
            const u16 *colors = (const u16 *)palette->pRawData + paletteIndex * 16;
            PcUi_DecodeIconTiles(tiles, colors, 64, icons[slot].pixels, 32);
            icons[slot].loaded = true;
        }
        if (charFile)
            GFL_HeapFree(charFile);
        if (paletteFile)
            GFL_HeapFree(paletteFile);
    }
    // Leave the first two tiles free for the gender signs on the field overlay.
    u32 tx = 32 + slot * 32;
    u32 frame = selected && GetStatusCond(pkm) == 0 && PokeParty_GetParam(pkm, PKM_PARAM_HP, NULL)
                    ? (animationFrame / 15) % 2
                    : 0;
    u16 *atlas = (u16 *)(PcUiTextures + PC_UI_ATLAS_BASE);
    for (u32 row = 0; row < 32; row++)
        SDL_memcpy(atlas + (160 + row) * PC_UI_ATLAS_WIDTH + tx, icons[slot].pixels + (row + frame * 32) * 32,
                   32 * sizeof(u16));
    PcUi_Quad(x, y, 64, 64, -0.45f, 1, 1, 1, PcUi_FontTexture(), tx, 160, 32, 32);
}

static const char *Status(const PcPartyMember *member) {
    PartyPkm *pkm = member->pkm;
    if (PokeParty_GetParam(pkm, PKM_PARAM_IS_EGG, NULL))
        return "Egg";
    if (!member->hp)
        return "Fainted";
    static const char *const names[] = { "", "Paralysis", "Sleep", "Freeze", "Burn", "Poison" };
    u32 status = member->status;
    return status < SDL_arraysize(names) ? names[status] : "";
}

void PcPartyView_DrawIcon(PartyPkm *pkm, float x, float y) {
    animationFrame++;
    DrawIcon(pkm, PARTY_SIZE - 1, x, y, true);
}

void PcPartyView_DrawPreview(Font *font, PokeParty *party) {
    unsigned count = SDL_min(PokeParty_GetPkmCount(party), PARTY_SIZE);
    if (!count)
        return;
    animationFrame++;
    char value[24];
    // Section 9: from (16, 16), 360 wide; a header of 40, 8 to the rows, rows of 60 with gaps of 6. No empty rows.
    enum { LEFT = 16, TOP = 16, WIDTH = 360, HEADER = 40, ROW = 60, ROW_GAP = 6 };
    const PcUiRect header = { LEFT, TOP, WIDTH, HEADER };
    PcMenuSkin_Add(PC_MENU_FIELD_HEADING, header.x, header.y, header.width, header.height, 0);
    float titleScale = PcUi_Style(PC_UI_TEXT_SECTION)->scale;
    float titleTop = PcUi_RoleLineTop(font, PC_UI_TEXT_SECTION, titleScale, header.y + header.height / 2);
    PcUi_RoleLabel(font, "PARTY", header.x + 36, titleTop, header.x + 240, titleTop + 16 * titleScale + 1, PC_UI_WHITE,
                   PC_UI_TEXT_SECTION);
    SDL_snprintf(value, sizeof(value), "%u/%u", count, (unsigned)PARTY_SIZE);
    PcUi_RightLabel(font, value, header.x + 280, titleTop, header.x + header.width - 16, titleTop + 16 * titleScale + 1,
                    PC_UI_WHITE, PC_UI_TEXT_SECTION);
    for (u32 slot = 0; slot < count; slot++) {
        PartyPkm *pkm = PokeParty_GetPkm(party, slot);
        float y = TOP + HEADER + 8 + slot * (ROW + ROW_GAP);
        const float right = LEFT + WIDTH - 12;
        PcMenuSkin_Add(PC_MENU_FIELD_MEMBER, LEFT, y, WIDTH, ROW, 0);
        SDL_snprintf(value, sizeof(value), "%u", slot + 1);
        PcUi_BoxLabel(font, value, (PcUiRect){ LEFT + 4, y, 26, ROW }, 0, PC_UI_WHITE, PC_UI_TEXT_BODY);
        DrawIcon(pkm, slot, LEFT + 30, y - 4, true);
        // Two lines: the name, its sign and the level on the first; the HP bar, the state and the numbers under
        const float nameLeft = LEFT + 100, first = y + 18, second = y + 43;
        float nameScale = PcUi_Style(PC_UI_TEXT_BODY)->scale, smallScale = PcUi_Style(PC_UI_TEXT_LABEL)->scale;
        float nameTop = PcUi_RoleLineTop(font, PC_UI_TEXT_BODY, nameScale, first);
        float smallTop = PcUi_RoleLineTop(font, PC_UI_TEXT_LABEL, smallScale, second);
        if (PokeParty_GetParam(pkm, PKM_PARAM_IS_EGG, NULL)) {
            PcUi_RoleLabel(font, "Egg", nameLeft, nameTop, right, nameTop + 16 * nameScale + 1, PC_UI_WHITE, PC_UI_TEXT_BODY);
            continue;
        }
        u16 name[32];
        PokeParty_GetParam(pkm, PKM_PARAM_NICKNAME_RAW, name);
        PcUi_RoleText(font, name, nameLeft, nameTop, nameLeft + 140, nameTop + 16 * nameScale + 1, PC_UI_WHITE,
                      PC_UI_TEXT_BODY);
        PcUi_BattleGender(PcUi_PokemonFacts(PokeParty_GetBoxPkm(pkm)).sex, nameLeft + 146, first - 10, 20);
        SDL_snprintf(value, sizeof(value), "Lv.%u", PokeParty_GetParam(pkm, PKM_PARAM_LEVEL, NULL));
        PcUi_RightLabel(font, value, nameLeft + 170, nameTop, right, nameTop + 16 * nameScale + 1, PC_UI_WHITE,
                        PC_UI_TEXT_BODY);
        u32 hp = PokeParty_GetParam(pkm, PKM_PARAM_HP, NULL);
        u32 maxHp = PokeParty_GetParam(pkm, PKM_PARAM_MAX_HP, NULL);
        // The bar: 8 high in a border of 2
        PcUi_HpBar(nameLeft + 2, second - 4, 128, 8, hp, maxHp, 2);
        u32 status = GetStatusCond(pkm);
        static const char *const conditions[] = { "", "PAR", "SLP", "FRZ", "BRN", "PSN" };
        if (!hp || (status && status < SDL_arraysize(conditions))) {
            float markScale = PcUi_Style(PC_UI_TEXT_CAPTION)->scale;
            float markTop = PcUi_RoleLineTop(font, PC_UI_TEXT_CAPTION, markScale, second);
            PcUi_RoleLabel(font, hp ? conditions[status] : "FNT", nameLeft + 140, markTop, nameLeft + 180,
                           markTop + 16 * markScale + 1, hp ? PC_UI_WARNING : PC_UI_DANGER, PC_UI_TEXT_CAPTION);
        }
        SDL_snprintf(value, sizeof(value), "%u/%u", hp, maxHp);
        PcUi_RightLabel(font, value, nameLeft + 170, smallTop, right, smallTop + 16 * smallScale + 1, PC_UI_WHITE,
                        PC_UI_TEXT_LABEL);
    }
}

PcUiRect PcPartyView_ChoiceRect(u32 row) {
    return (PcUiRect){ PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_TOP + 12 + row * 38, PC_PARTY_DETAIL_R - PC_PARTY_DETAIL_X, 34 };
}
void PcPartyView_Choice(Font *font, const char *label, const u16 *text, u32 row, bool selected, PcUiAction action) {
    PcUiRect rect = PcPartyView_ChoiceRect(row);
    PcUi_PlateControl(PC_MENU_ROW, rect, selected, action);
    if (text)
        PcUi_RoleText(font, text, rect.x + 20, rect.y + 4, rect.x + rect.width - 12, rect.y + rect.height, PC_UI_WHITE,
                      PC_UI_TEXT_BODY);
    else
        PcUi_RoleLabel(font, label, rect.x + 20, rect.y + 4, rect.x + rect.width - 12, rect.y + rect.height, PC_UI_WHITE,
                       PC_UI_TEXT_BODY);
}

// The HP a bar shows: on its way to the Pokémon's own after it is healed. Another Pokémon's is there at once.
static u32 BarHp(const void *key, PartyPkm *pkm, u32 hp) {
    return (u32)(PcUi_Glide(key, PokeParty_GetParam(pkm, PKM_PARAM_PID, NULL), hp, PC_UI_MOTION_VALUE) + 0.5f);
}

// The six rows of the left column: 81 high with gutters of 8. Icon, name and level, the HP bar, HP and state.
static void DrawRoster(const PcPartyView *view, PcUiRect column) {
    Font *font = view->font;
    enum { ROW = 81, STEP = ROW + PC_UI_SPACE_SM };
    static char cards[PARTY_SIZE];
    for (u32 slot = 0; slot < PARTY_SIZE; slot++) {
        // The rows come up in order with the list
        const float shown = PcUi_Shown(&cards[slot], 0, slot * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
        const float away = (shown - 1) * PC_UI_MOTION_TRAVEL;
        const PcUiMotion motion = PcUi_MotionBegin();
        const PcUiRect row = { column.x, column.y + 2 + slot * STEP, column.width, ROW };
        const float x = row.x, y = row.y, right = row.x + row.width - PC_UI_SPACE_LG;
        const float nameLeft = x + 96, barWidth = 300;
        char number[32];
        bool present = view->members[slot].pkm != NULL;
        PcUi_PlateControl(PC_MENU_ROW, row, present && slot == view->selected,
                          present && view->interactiveRows ? (PcUiAction){ view->rowAction, (int)slot } : (PcUiAction){ 0 });
        if (!present) {
            SDL_snprintf(number, sizeof(number), "%02u", slot + 1);
            PcUi_BoxLabel(font, number, (PcUiRect){ x + 16, y, 64, ROW }, 0, PC_UI_DISABLED, PC_UI_TEXT_BODY);
            PcUi_RoleLabel(font, "Empty", nameLeft, y + 27, right, y + 56, PC_UI_DISABLED, PC_UI_TEXT_LABEL);
            PcUi_MotionEnd(motion, away, 0, shown);
            continue;
        }
        // The one picked up to be moved keeps a mark at its right end
        if (slot == view->marked)
            PcUi_Fill(row.x + row.width - 8, row.y + 8, 4, row.height - 16, -0.42f, PC_UI_WARNING, 1);
        const PcPartyMember *member = &view->members[slot];
        PartyPkm *pkm = member->pkm;
        // A card that now holds another Pokémon, as after a swap, is lit
        const float lit = PcUi_Changed(&cards[slot], 0, PokeParty_GetParam(pkm, PKM_PARAM_PID, NULL), PC_UI_MOTION_FLASH);
        if (lit > 0)
            PcUi_CutPanel(row.x, row.y, row.width, row.height, 6, PC_UI_PURE_WHITE, 0.22f * lit, PC_UI_PURE_WHITE, 0,
                          -0.421f);
        u16 name[32];
        DrawIcon(pkm, slot, x + 16, y + 8, slot == view->selected);
        bool egg = PokeParty_GetParam(pkm, PKM_PARAM_IS_EGG, NULL);
        if (egg)
            PcUi_RoleLabel(font, "Egg", nameLeft, y + 8, x + 400, y + 35, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        else {
            PokeParty_GetParam(pkm, PKM_PARAM_NICKNAME_RAW, name);
            PcUi_RoleText(font, name, nameLeft, y + 8, x + 400, y + 35, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        }
        if (!egg) {
            SDL_snprintf(number, sizeof(number), "Lv.%u", member->level);
            PcUi_RightLabel(font, number, x + 420, y + 10, right, y + 35, PC_UI_WHITE, PC_UI_TEXT_LABEL);
        }
        if (view->learns[slot].text[0]) {
            PcUi_RoleText(font, view->learns[slot].text, nameLeft, y + 43, x + 400, y + 72,
                          view->learns[slot].able ? PC_UI_SUCCESS : PC_UI_MUTED, PC_UI_TEXT_BODY);
        } else if (!egg) {
            u32 hp = member->hp;
            u32 maxHp = member->maxHp;
            // The bar: 7 high in a border of 2
            PcUi_HpBar(nameLeft + 2, y + 45, barWidth, 7, BarHp(&cards[slot], pkm, hp), maxHp, 2);
            SDL_snprintf(number, sizeof(number), "%u / %u HP", hp, maxHp);
            PcUi_RoleLabel(font, number, nameLeft, y + 57, x + 300, y + 79, PC_UI_WHITE, PC_UI_TEXT_CAPTION);
        }
        const char *status = member->inBattle && member->hp ? "In battle" : Status(member);
        PcUi_RightLabel(font, status, x + 420, y + 44, right, y + 68, PC_UI_WARNING, PC_UI_TEXT_CAPTION);
        PcUi_MotionEnd(motion, away, 0, shown);
    }
}

static void DrawOverviewStats(const PcPartyView *view, PartyPkm *pkm) {
    const PcPartyMember *member = &view->members[view->selected];
    const u32 values[] = { member->hp,       member->speed,   member->attack,
                           member->spAttack, member->defense, member->spDefense };
    static const struct {
        const char *label;
        PkmField field;
    } stats[] = {
        { "HP", PKM_PARAM_HP },           { "Speed", PKM_PARAM_SPEED },
        { "Attack", PKM_PARAM_ATTACK },   { "Sp. Atk", PKM_PARAM_SP_ATTACK },
        { "Defense", PKM_PARAM_DEFENSE }, { "Sp. Def", PKM_PARAM_SP_DEFENSE },
    };
    for (u32 i = 0; i < SDL_arraysize(stats); i++) {
        // Two columns 32 apart, labels at the left edge and numbers at the right, a hairline under each
        float left = PC_PARTY_INFO_X + (i % 2) * 152;
        float y = PC_PARTY_INFO_Y + 91 + (i / 2) * 41;
        char text[32];
        u32 value = values[i];
        if (stats[i].field == PKM_PARAM_HP)
            SDL_snprintf(text, sizeof(text), "%u/%u", value, member->maxHp);
        else
            SDL_snprintf(text, sizeof(text), "%u", value);
        PcUi_StatRow(view->font, stats[i].label, text, (PcUiRect){ left, y, 120, 27 }, true);
        PcUi_Fill(left, y + 30, 120, 1, -0.38f, PC_UI_DIVIDER, 1);
    }
    u16 nature[40];
    GFL_MsgDataLoadRawStr(natureNames, PokeParty_GetParam(pkm, PKM_PARAM_NATURE, NULL), nature, SDL_arraysize(nature));
    PcUi_RoleLabel(view->font, "NATURE", PC_PARTY_INFO_X, PC_PARTY_INFO_Y + 213.6f, PC_PARTY_INFO_X + 100,
                   PC_PARTY_INFO_Y + 238, PC_UI_INK_MUTED, PC_UI_TEXT_CAPTION);
    PcUi_RoleText(view->font, nature, PC_PARTY_INFO_X + 106, PC_PARTY_INFO_Y + 210, PC_PARTY_INFO_R, PC_PARTY_INFO_Y + 238,
                  PC_UI_DEFAULT_COLOR, PC_UI_TEXT_STAT_VALUE);
}

void PcPartyView_DrawMoves(const PcPartyView *view) {
    if (view->selected >= PARTY_SIZE || !view->members[view->selected].pkm)
        return;
    const PcPartyMember *member = &view->members[view->selected];
    PartyPkm *pkm = member->pkm;
    bool egg = PokeParty_GetParam(pkm, PKM_PARAM_IS_EGG, NULL);
    PcUi_RoleLabel(view->font, "MOVES", PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y, PC_PARTY_DETAIL_R - 100, PC_PARTY_DETAIL_Y + 27, PC_UI_MUTED, PC_UI_TEXT_STAT_LABEL);
    if (egg) {
        PcUi_RoleLabel(view->font, "Stats and moves are available", PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 36, PC_PARTY_DETAIL_R, PC_PARTY_DETAIL_Y + 65, PC_UI_WHITE,
                       PC_UI_TEXT_STAT_VALUE);
        PcUi_RoleLabel(view->font, "after this Egg hatches.", PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 67, PC_PARTY_DETAIL_R, PC_PARTY_DETAIL_Y + 96, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
        return;
    }
    PcUi_RoleCenteredLabel(view->font, "PP", PC_PARTY_DETAIL_R - 88, PC_PARTY_DETAIL_Y, PC_PARTY_DETAIL_R, PC_PARTY_DETAIL_Y + 27, PC_UI_MUTED, PC_UI_TEXT_STAT_LABEL);
    for (u32 slot = 0; slot < 4; slot++) {
        float y = PC_PARTY_DETAIL_Y + 30 + slot * 34;
        u32 move = member->moves[slot];
        if (!move) {
            PcUi_RoleLabel(view->font, "—", PC_PARTY_DETAIL_X + 12, y, PC_PARTY_DETAIL_R - 108, y + 30, PC_UI_DISABLED, PC_UI_TEXT_STAT_VALUE);
            continue;
        }
        u16 name[40];
        char text[24];
        GFL_MsgDataLoadRawStr(moveNames, move, name, SDL_arraysize(name));
        PcUi_RoleText(view->font, name, PC_PARTY_DETAIL_X + 12, y, PC_PARTY_DETAIL_R - 108, y + 30, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
        u32 pp = member->pp[slot];
        u32 maximum = member->maxPp[slot];
        SDL_snprintf(text, sizeof(text), "%u/%u", pp, maximum);
        PcUi_RoleCenteredLabel(view->font, text, PC_PARTY_DETAIL_R - 88, y + 1.2f, PC_PARTY_DETAIL_R, y + 30, pp ? PcUi_Category()->pale : PC_UI_DANGER,
                               PC_UI_TEXT_LABEL);
    }
    u32 level = PokeParty_GetParam(pkm, PKM_PARAM_LEVEL, NULL);
    u32 exp = PokeParty_GetParam(pkm, PKM_PARAM_EXP, NULL);
    char text[64];
    SDL_snprintf(text, sizeof(text), "Lv. %u  /  %u EXP", level, exp);
    PcUi_RoleCenteredLabel(view->font, text, PC_PARTY_NOTE_X, PC_PARTY_NOTE_Y, PC_PARTY_NOTE_R, PC_PARTY_NOTE_Y + 24, PC_UI_MUTED,
                           PC_UI_TEXT_CAPTION);
    if (level < 100) {
        u32 next = PcUi_LevelExp(PokeParty_GetParam(pkm, PKM_PARAM_SPECIES, NULL),
                                 PokeParty_GetParam(pkm, PKM_PARAM_FORM, NULL), level + 1);
        SDL_snprintf(text, sizeof(text), "Next: %u EXP", next > exp ? next - exp : 0);
    } else
        SDL_strlcpy(text, "Maximum level", sizeof(text));
    PcUi_RoleCenteredLabel(view->font, text, PC_PARTY_NOTE_X, PC_PARTY_NOTE_Y + 26, PC_PARTY_NOTE_R, PC_PARTY_NOTE_Y + 50,
                           PcUi_Category()->pale, PC_UI_TEXT_CAPTION);
}

void PcPartyView_DrawDetails(const PcPartyView *view) {
    if (view->selected >= PARTY_SIZE || !view->members[view->selected].pkm)
        return;
    const PcPartyMember *member = &view->members[view->selected];
    PartyPkm *pkm = member->pkm;
    Font *font = view->font;
    u16 name[80];
    char text[40];
    u32 species = PokeParty_GetParam(pkm, PKM_PARAM_SPECIES, NULL);
    bool egg = PokeParty_GetParam(pkm, PKM_PARAM_IS_EGG, NULL);
    if (egg) {
        name[0] = 'E';
        name[1] = 'g';
        name[2] = 'g';
        name[3] = 0xffff;
    } else
        PokeParty_GetParam(pkm, PKM_PARAM_NICKNAME_RAW, name);
    for (u32 i = 0; name[i] != 0xffff && name[i]; i++) {
        if (name[i] >= 'a' && name[i] <= 'z')
            name[i] -= 'a' - 'A';
    }
    PcUi_RoleText(font, name, PC_PARTY_INFO_X, PC_PARTY_INFO_Y, PC_PARTY_INFO_R, PC_PARTY_INFO_Y + 41, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_PANEL_TITLE);
    if (!egg) {
        GFL_MsgDataLoadRawStr(g_PMLSpeciesNamesResident, species, name, SDL_arraysize(name));
        PcUi_RoleText(font, name, PC_PARTY_INFO_X, PC_PARTY_INFO_Y + 49, PC_PARTY_INFO_R, PC_PARTY_INFO_Y + 77, PC_UI_INK, PC_UI_TEXT_BODY);
        if (view->overview) {
            DrawOverviewStats(view, pkm);
            return;
        }
        SDL_snprintf(text, sizeof(text), "LEVEL %u", member->level);
        PcUi_RoleLabel(font, text, PC_PARTY_INFO_X, PC_PARTY_INFO_Y + 89, PC_PARTY_INFO_X + 170, PC_PARTY_INFO_Y + 122, PC_UI_INK, PC_UI_TEXT_BODY);
        PcUi_BattleGender(PcUi_PokemonFacts(PokeParty_GetBoxPkm(pkm)).sex, PC_PARTY_INFO_R - 24, PC_PARTY_INFO_Y + 93, 20);
        u32 type = member->type1;
        u32 type2 = member->type2;
        PcUi_TypeBadge(type, 0, 6, PC_PARTY_INFO_X, PC_PARTY_INFO_Y + 129, 132, 40);
        if (type2 != type)
            PcUi_TypeBadge(type2, 1, 6, PC_PARTY_INFO_X + 140, PC_PARTY_INFO_Y + 129, 132, 40);
        u32 hp = member->hp;
        u32 maximum = member->maxHp;
        static char detailBar;
        PcUi_HpBar(PC_PARTY_INFO_X + 2, PC_PARTY_INFO_Y + 188, 268, 9, BarHp(&detailBar, pkm, hp), maximum, 2);
        SDL_snprintf(text, sizeof(text), "%u / %u HP", hp, maximum);
        PcUi_RoleLabel(font, text, PC_PARTY_INFO_X, PC_PARTY_INFO_Y + 209, PC_PARTY_INFO_X + 180, PC_PARTY_INFO_Y + 237, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_STAT_VALUE);
        const char *status = Status(member);
        if (!*status)
            status = "Healthy";
        PcUi_RightLabel(font, status, PC_PARTY_INFO_X + 180, PC_PARTY_INFO_Y + 211, PC_PARTY_INFO_R, PC_PARTY_INFO_Y + 237, PC_UI_INK, PC_UI_TEXT_STAT_LABEL);
    } else {
        PcUi_RoleLabel(font, "Not yet hatched", PC_PARTY_INFO_X, PC_PARTY_INFO_Y + 89, PC_PARTY_INFO_R, PC_PARTY_INFO_Y + 122, PC_UI_INK, PC_UI_TEXT_BODY);
        PcUi_RoleLabel(font, "Check Summary for its condition.", PC_PARTY_INFO_X, PC_PARTY_INFO_Y + 187, PC_PARTY_INFO_R, PC_PARTY_INFO_Y + 232, PC_UI_INK, PC_UI_TEXT_LABEL);
    }
}

void PcPartyView_DrawHeldItem(const PcPartyView *view) {
    if (view->selected >= PARTY_SIZE || !view->members[view->selected].pkm)
        return;
    const PcPartyMember *member = &view->members[view->selected];
    PartyPkm *pkm = member->pkm;
    PcUi_RoleLabel(view->font, "HELD ITEM", PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y, PC_PARTY_DETAIL_R, PC_PARTY_DETAIL_Y + 26, PC_UI_MUTED, PC_UI_TEXT_STAT_LABEL);
    u32 item = member->item;
    u16 name[80];
    if (item) {
        GFL_MsgDataLoadRawStr(itemNames, item, name, SDL_arraysize(name));
        PcUi_RoleText(view->font, name, PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 31, PC_PARTY_DETAIL_R, PC_PARTY_DETAIL_Y + 65, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_VALUE);
    } else
        PcUi_RoleLabel(view->font, "None", PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 31, PC_PARTY_DETAIL_R, PC_PARTY_DETAIL_Y + 65, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_VALUE);
    if (!PokeParty_GetParam(pkm, PKM_PARAM_IS_EGG, NULL)) {
        PcUi_RoleLabel(view->font, "ABILITY", PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 82, PC_PARTY_DETAIL_R, PC_PARTY_DETAIL_Y + 108, PC_UI_MUTED, PC_UI_TEXT_STAT_LABEL);
        GFL_MsgDataLoadRawStr(abilityNames, member->ability, name, SDL_arraysize(name));
        PcUi_RoleText(view->font, name, PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 111, PC_PARTY_DETAIL_R, PC_PARTY_DETAIL_Y + 145, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_VALUE);
    }
}

bool PcPartyView_Draw(const PcPartyView *view) {
    if (!itemNames) {
        itemNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ITEM_NAMES, HEAPID_SYSTEM);
        abilityNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ABILITY_NAMES, HEAPID_SYSTEM);
        natureNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_NATURES, HEAPID_SYSTEM);
        moveNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_MOVE_NAMES, HEAPID_SYSTEM);
    }
    PcGx.vertex_count = 0;
    PcGx.menu_layer_count = 0;
    PcGx.composite_scene = false;
    PcGx.battle_ui = false;
    // The screen is drawn here, to the standard's panel; the party's own picture pass is not used
    bool hasSelection = view->selected < PARTY_SIZE && view->members[view->selected].pkm;
    if (!PcUi_Begin()) {
        PcGx.failed = true;
        SDL_strlcpy(PcGx.error, "Unable to load the bundled menu font", sizeof(PcGx.error));
        return false;
    }
    animationFrame++;
    char text[48];
    SDL_snprintf(text, sizeof(text), "%u / 6 POKÉMON", view->count);
    PcUiMenuFrame frame = PcUiFrame_Panel(view->font, "POKÉMON", view->section, text, PC_UI_CATEGORY_PARTY, NULL);
    SDL_assert(frame.right.x == PC_PARTY_RIGHT_X && frame.right.width == PC_PARTY_RIGHT_WIDTH &&
               frame.content.y + 36 + PC_UI_SPACE_MD == PC_PARTY_INFO_TOP);
    static const char *const tabNames[] = { "PARTY", "OVERVIEW" };
    for (u32 i = 0; i < 2; i++) {
        const PcUiRect tab = PcUi_TabRect(frame.right, 2, i);
        bool on = (i == 1) == view->overview;
        PcUi_PlateControl(PC_MENU_TAB, tab, on, view->interactiveTabs ? (PcUiAction){ PC_UI_ACTION_TAB, (int)i } : (PcUiAction){ 0 });
        PcUi_BoxLabel(view->font, tabNames[i], tab, PC_UI_SPACE_SM, on ? PC_UI_WHITE : PC_UI_MUTED, PC_UI_TEXT_TAB);
    }
    PcUiFrame_Page(view->overview, (PcUiRect){ PC_PARTY_RIGHT_X, PC_PARTY_INFO_TOP, PC_PARTY_RIGHT_WIDTH,
                                               PC_PARTY_DETAIL_TOP + PC_PARTY_DETAIL_HEIGHT - PC_PARTY_INFO_TOP });
    PcUiFrame_SubPanel((PcUiRect){ PC_PARTY_RIGHT_X, PC_PARTY_INFO_TOP, PC_PARTY_RIGHT_WIDTH, PC_PARTY_INFO_HEIGHT });
    PcUiFrame_SubPanel((PcUiRect){ PC_PARTY_RIGHT_X, PC_PARTY_DETAIL_TOP, PC_PARTY_RIGHT_WIDTH, PC_PARTY_DETAIL_HEIGHT });
    DrawRoster(view, frame.left);
    if (hasSelection) {
        const PcPartyMember *member = &view->members[view->selected];
        PartyPkm *pkm = member->pkm;
        bool egg = PokeParty_GetParam(pkm, PKM_PARAM_IS_EGG, NULL);
        PcDexMedia_SetPokemon(0, PokeParty_GetParam(pkm, PKM_PARAM_SPECIES, NULL),
                              egg ? 0 : PokeParty_GetParam(pkm, PKM_PARAM_FORM, NULL),
                              egg ? 0 : PokeParty_GetParam(pkm, PKM_PARAM_SEX, NULL), egg ? 0 : PokeParty_IsRare(pkm),
                              PokeParty_GetParam(pkm, PKM_PARAM_PID, NULL), egg, view->backView && !egg);
        PcDexMedia_Play(!egg && member->hp && !member->status);
        PcDexMedia_Update();
        PcDexMedia_DrawPokemon(0, PC_PARTY_RIGHT_X + 108, PC_PARTY_INFO_TOP + 192, 170, 180);
    }
    return true;
}
