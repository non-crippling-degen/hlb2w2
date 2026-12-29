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
#include <stddef.h>

// An icon's tiles are 32 wide, with its two frames one under the other
enum { ICON_SIDE = 32, ICON_ROWS = 2 * ICON_SIDE, ICON_TOP = 160 };

// What a condition is called, in full and as the field's preview marks it
static const struct {
    const char *name, *mark;
} conditions[] = { { "", "" },          { "Paralysis", "PAR" }, { "Sleep", "SLP" },
                   { "Freeze", "FRZ" }, { "Burn", "BRN" },      { "Poison", "PSN" } };

static u32 animationFrame;

static bool IsEgg(PartyPkm *pkm) {
    return PokeParty_GetParam(pkm, PKM_PARAM_IS_EGG, NULL) != 0;
}

// The chosen member, or NULL where there is none
static const PcPartyMember *Selected(const PcPartyView *view) {
    return view->selected < PARTY_SIZE && view->members[view->selected].pkm ? &view->members[view->selected] : NULL;
}

// A line of one of the four banks the screen names things from, each opened when first needed and kept
typedef enum { NAMES_ITEM, NAMES_ABILITY, NAMES_NATURE, NAMES_MOVE, NAMES_COUNT } Names;

static void Name(Names names, u32 index, u16 *out, u32 size) {
    static const u32 banks[NAMES_COUNT] = { TEXT_BANK_ITEM_NAMES, TEXT_BANK_ABILITY_NAMES, TEXT_BANK_NATURES,
                                            TEXT_BANK_MOVE_NAMES };
    static MsgData *open[NAMES_COUNT];
    if (!open[names])
        open[names] = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, banks[names], HEAPID_SYSTEM);
    GFL_MsgDataLoadRawStr(open[names], index, out, size);
}

static void ReadParams(PcPartyMember *member, PartyPkm *pkm) {
#define FIELD(param, name) { param, offsetof(PcPartyMember, name) }
    static const struct {
        PkmField param;
        size_t offset;
    } fields[] = {
        FIELD(PKM_PARAM_HP, hp),       FIELD(PKM_PARAM_MAX_HP, maxHp),       FIELD(PKM_PARAM_LEVEL, level),
        FIELD(PKM_PARAM_TYPE1, type1), FIELD(PKM_PARAM_TYPE2, type2),        FIELD(PKM_PARAM_ABILITY, ability),
        FIELD(PKM_PARAM_ITEM, item),   FIELD(PKM_PARAM_ATTACK, attack),      FIELD(PKM_PARAM_DEFENSE, defense),
        FIELD(PKM_PARAM_SPEED, speed), FIELD(PKM_PARAM_SP_ATTACK, spAttack), FIELD(PKM_PARAM_SP_DEFENSE, spDefense)
    };
#undef FIELD
    for (u32 i = 0; i < SDL_arraysize(fields); i++)
        *(u32 *)((char *)member + fields[i].offset) = PokeParty_GetParam(pkm, fields[i].param, NULL);
    for (u32 i = 0; i < SDL_arraysize(member->moves); i++) {
        member->moves[i] = PokeParty_GetParam(pkm, PKM_PARAM_MOVE1 + i, NULL);
        member->pp[i] = PokeParty_GetParam(pkm, PKM_PARAM_MOVE1_PP + i, NULL);
        member->maxPp[i] = PokeParty_GetParam(pkm, PKM_PARAM_MOVE1_MAX_PP + i, NULL);
    }
    member->status = GetStatusCond(pkm);
}

// Asked every tick for every member, and read from the game's files for each move: kept for as long as every byte of
// the Pokémon is the same, which is all that it follows from
void PcPartyView_ReadMember(PcPartyMember *member, PartyPkm *pkm) {
    static struct {
        PartyPkm pkm;
        PcPartyMember member;
    } known[8];
    static u32 nextKnown;
    *member = (PcPartyMember){ .pkm = pkm };
    if (!pkm)
        return;
    for (u32 i = 0; i < SDL_arraysize(known); i++)
        if (known[i].member.pkm && !SDL_memcmp(&known[i].pkm, pkm, sizeof(*pkm))) {
            *member = known[i].member;
            member->pkm = pkm;
            return;
        }
    ReadParams(member, pkm);
    known[nextKnown].pkm = *pkm;
    known[nextKnown].member = *member;
    nextKnown = (nextKnown + 1) % SDL_arraysize(known);
}

typedef struct {
    u32 file, palette;
    bool loaded;
    u16 pixels[ICON_SIDE * ICON_ROWS];
} Icon;

// Reads an icon's two frames from the game's files; it stays unloaded if they are not what an icon is
static void LoadIcon(Icon *icon, u32 file, u32 palette) {
    SDL_zerop(icon);
    icon->file = file;
    icon->palette = palette;
    NNSG2dCharacterData *chars;
    NNSG2dPaletteData *colors;
    void *charFile = GFL_G2DIOReadOBJNCGR(ARCID_POKEICON, file, FALSE, &chars, HEAPID_USER);
    void *colorFile = GFL_G2DIOReadNCLR(ARCID_POKEICON, PokeIcon_GetPaletteFile(), &colors, HEAPID_USER);
    if (charFile && colorFile && chars->szByte >= ICON_SIDE * ICON_ROWS / 2 && colors->szByte >= (palette + 1) * 32) {
        PcUi_DecodeIconTiles(chars->pRawData, (const u16 *)colors->pRawData + palette * 16, ICON_ROWS, icon->pixels,
                             ICON_SIDE);
        icon->loaded = true;
    }
    if (charFile)
        GFL_HeapFree(charFile);
    if (colorFile)
        GFL_HeapFree(colorFile);
}

// A member's icon, 64 square, through its slot's place in the atlas. A healthy one that is picked out moves.
static void DrawIcon(PartyPkm *pkm, u32 slot, float x, float y, bool selected) {
    static Icon icons[PARTY_SIZE];
    Icon *icon = &icons[slot];
    const PcUiPokemonFacts facts = PcUi_PokemonFacts(PokeParty_GetBoxPkm(pkm));
    if (!icon->loaded || icon->file != facts.icon || icon->palette != facts.palette)
        LoadIcon(icon, facts.icon, facts.palette);
    const bool moving = selected && GetStatusCond(pkm) == 0 && PokeParty_GetParam(pkm, PKM_PARAM_HP, NULL);
    const u16 *frame = icon->pixels + (moving ? (animationFrame / 15) % 2 : 0) * ICON_SIDE * ICON_SIDE;
    // Leave the first two tiles free for the gender signs on the field overlay.
    const u32 tx = ICON_SIDE + slot * ICON_SIDE;
    u16 *atlas = (u16 *)(PcUiTextures + PC_UI_ATLAS_BASE);
    for (u32 row = 0; row < ICON_SIDE; row++)
        SDL_memcpy(atlas + (ICON_TOP + row) * PC_UI_ATLAS_WIDTH + tx, frame + row * ICON_SIDE, ICON_SIDE * sizeof(u16));
    PcUi_Quad(x, y, 64, 64, -0.45f, 1, 1, 1, PcUi_FontTexture(), tx, ICON_TOP, ICON_SIDE, ICON_SIDE);
}

static const char *Status(const PcPartyMember *member) {
    if (IsEgg(member->pkm))
        return "Egg";
    if (!member->hp)
        return "Fainted";
    return member->status < SDL_arraysize(conditions) ? conditions[member->status].name : "";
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
        if (IsEgg(pkm)) {
            PcUi_RoleLabel(font, "Egg", nameLeft, nameTop, right, nameTop + 16 * nameScale + 1, PC_UI_WHITE,
                           PC_UI_TEXT_BODY);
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
        if (!hp || (status && status < SDL_arraysize(conditions))) {
            float markScale = PcUi_Style(PC_UI_TEXT_CAPTION)->scale;
            float markTop = PcUi_RoleLineTop(font, PC_UI_TEXT_CAPTION, markScale, second);
            PcUi_RoleLabel(font, hp ? conditions[status].mark : "FNT", nameLeft + 140, markTop, nameLeft + 180,
                           markTop + 16 * markScale + 1, hp ? PC_UI_WARNING : PC_UI_DANGER, PC_UI_TEXT_CAPTION);
        }
        SDL_snprintf(value, sizeof(value), "%u/%u", hp, maxHp);
        PcUi_RightLabel(font, value, nameLeft + 170, smallTop, right, smallTop + 16 * smallScale + 1, PC_UI_WHITE,
                        PC_UI_TEXT_LABEL);
    }
}

PcUiRect PcPartyView_ChoiceRect(u32 row) {
    return (PcUiRect){ PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_TOP + 12 + row * 38, PC_PARTY_DETAIL_R - PC_PARTY_DETAIL_X,
                       34 };
}
void PcPartyView_Choice(Font *font, const char *label, const u16 *text, u32 row, bool selected, PcUiAction action) {
    PcUiRect rect = PcPartyView_ChoiceRect(row);
    PcUi_PlateControl(PC_MENU_ROW, rect, selected, action);
    if (text)
        PcUi_RoleText(font, text, rect.x + 20, rect.y + 4, rect.x + rect.width - 12, rect.y + rect.height, PC_UI_WHITE,
                      PC_UI_TEXT_BODY);
    else
        PcUi_RoleLabel(font, label, rect.x + 20, rect.y + 4, rect.x + rect.width - 12, rect.y + rect.height,
                       PC_UI_WHITE, PC_UI_TEXT_BODY);
}

// The HP a bar shows: on its way to the Pokémon's own after it is healed. Another Pokémon's is there at once.
static u32 BarHp(const void *key, PartyPkm *pkm, u32 hp) {
    return (u32)(PcUi_Glide(key, PokeParty_GetParam(pkm, PKM_PARAM_PID, NULL), hp, PC_UI_MOTION_VALUE) + 0.5f);
}

// A place with no member keeps its number
static void DrawEmptyRow(Font *font, u32 slot, PcUiRect row) {
    char number[32];
    SDL_snprintf(number, sizeof(number), "%02u", slot + 1);
    PcUi_BoxLabel(font, number, (PcUiRect){ row.x + 16, row.y, 64, row.height }, 0, PC_UI_DISABLED, PC_UI_TEXT_BODY);
    PcUi_RoleLabel(font, "Empty", row.x + 96, row.y + 27, row.x + row.width - PC_UI_SPACE_LG, row.y + 56,
                   PC_UI_DISABLED, PC_UI_TEXT_LABEL);
}

// Icon, name and level, then the HP bar, HP and state; an Egg has a name and a state only
static void DrawMemberRow(const PcPartyView *view, u32 slot, PcUiRect row) {
    static char bars[PARTY_SIZE];
    Font *font = view->font;
    const PcPartyMember *member = &view->members[slot];
    PartyPkm *pkm = member->pkm;
    const float x = row.x, y = row.y, right = row.x + row.width - PC_UI_SPACE_LG;
    const float nameLeft = x + 96, nameRight = x + 400;
    const bool egg = IsEgg(pkm);
    char text[32];
    // The one picked up to be moved keeps a mark at its right end
    if (slot == view->marked)
        PcUi_Fill(row.x + row.width - 8, row.y + 8, 4, row.height - 16, -0.42f, PC_UI_WARNING, 1);
    DrawIcon(pkm, slot, x + 16, y + 8, slot == view->selected);
    if (egg)
        PcUi_RoleLabel(font, "Egg", nameLeft, y + 8, nameRight, y + 35, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    else {
        u16 name[32];
        PokeParty_GetParam(pkm, PKM_PARAM_NICKNAME_RAW, name);
        PcUi_RoleText(font, name, nameLeft, y + 8, nameRight, y + 35, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        SDL_snprintf(text, sizeof(text), "Lv.%u", member->level);
        PcUi_RightLabel(font, text, x + 420, y + 10, right, y + 35, PC_UI_WHITE, PC_UI_TEXT_LABEL);
    }
    if (view->learns[slot].text[0]) {
        PcUi_RoleText(font, view->learns[slot].text, nameLeft, y + 43, nameRight, y + 72,
                      view->learns[slot].able ? PC_UI_SUCCESS : PC_UI_MUTED, PC_UI_TEXT_BODY);
    } else if (!egg) {
        // The bar: 7 high in a border of 2
        PcUi_HpBar(nameLeft + 2, y + 45, 300, 7, BarHp(&bars[slot], pkm, member->hp), member->maxHp, 2);
        SDL_snprintf(text, sizeof(text), "%u / %u HP", member->hp, member->maxHp);
        PcUi_RoleLabel(font, text, nameLeft, y + 57, x + 300, y + 79, PC_UI_WHITE, PC_UI_TEXT_CAPTION);
    }
    const char *status = member->inBattle && member->hp ? "In battle" : Status(member);
    PcUi_RightLabel(font, status, x + 420, y + 44, right, y + 68, PC_UI_WARNING, PC_UI_TEXT_CAPTION);
}

// The six rows of the left column: 81 high with gutters of 8
static void DrawRoster(const PcPartyView *view, PcUiRect column) {
    enum { ROW = 81, STEP = ROW + PC_UI_SPACE_SM };
    for (u32 slot = 0; slot < PARTY_SIZE; slot++) {
        const PcUiRect row = { column.x, column.y + 2 + slot * STEP, column.width, ROW };
        const bool present = view->members[slot].pkm != NULL;
        PcUi_PlateControl(PC_MENU_ROW, row, present && slot == view->selected,
                          present && view->interactiveRows ? (PcUiAction){ view->rowAction, (int)slot }
                                                           : (PcUiAction){ 0 });
        if (present)
            DrawMemberRow(view, slot, row);
        else
            DrawEmptyRow(view->font, slot, row);
    }
}

// The six statistics in two columns 32 apart, labels at the left edge and numbers at the right, a hairline under
// each; and the nature under them
static void DrawOverviewStats(const PcPartyView *view, const PcPartyMember *member) {
    static const struct {
        const char *label;
        size_t offset;
    } stats[] = {
        { "HP", offsetof(PcPartyMember, hp) },           { "Speed", offsetof(PcPartyMember, speed) },
        { "Attack", offsetof(PcPartyMember, attack) },   { "Sp. Atk", offsetof(PcPartyMember, spAttack) },
        { "Defense", offsetof(PcPartyMember, defense) }, { "Sp. Def", offsetof(PcPartyMember, spDefense) },
    };
    for (u32 i = 0; i < SDL_arraysize(stats); i++) {
        const float left = PC_PARTY_INFO_X + (i % 2) * 152, y = PC_PARTY_INFO_Y + 91 + (i / 2) * 41;
        const u32 value = *(const u32 *)((const char *)member + stats[i].offset);
        char text[32];
        if (stats[i].offset == offsetof(PcPartyMember, hp))
            SDL_snprintf(text, sizeof(text), "%u/%u", value, member->maxHp);
        else
            SDL_snprintf(text, sizeof(text), "%u", value);
        PcUi_StatRow(view->font, stats[i].label, text, (PcUiRect){ left, y, 120, 27 }, true);
        PcUi_Fill(left, y + 30, 120, 1, -0.38f, PC_UI_DIVIDER, 1);
    }
    u16 nature[40];
    Name(NAMES_NATURE, PokeParty_GetParam(member->pkm, PKM_PARAM_NATURE, NULL), nature, SDL_arraysize(nature));
    PcUi_RoleLabel(view->font, "NATURE", PC_PARTY_INFO_X, PC_PARTY_INFO_Y + 213.6f, PC_PARTY_INFO_X + 100,
                   PC_PARTY_INFO_Y + 238, PC_UI_INK_MUTED, PC_UI_TEXT_CAPTION);
    PcUi_RoleText(view->font, nature, PC_PARTY_INFO_X + 106, PC_PARTY_INFO_Y + 210, PC_PARTY_INFO_R,
                  PC_PARTY_INFO_Y + 238, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_STAT_VALUE);
}

static void DrawMoveList(const PcPartyView *view, const PcPartyMember *member) {
    Font *font = view->font;
    PcUi_RoleCenteredLabel(font, "PP", PC_PARTY_DETAIL_R - 88, PC_PARTY_DETAIL_Y, PC_PARTY_DETAIL_R,
                           PC_PARTY_DETAIL_Y + 27, PC_UI_MUTED, PC_UI_TEXT_STAT_LABEL);
    for (u32 slot = 0; slot < SDL_arraysize(member->moves); slot++) {
        const float y = PC_PARTY_DETAIL_Y + 30 + slot * 34;
        if (!member->moves[slot]) {
            PcUi_RoleLabel(font, "—", PC_PARTY_DETAIL_X + 12, y, PC_PARTY_DETAIL_R - 108, y + 30, PC_UI_DISABLED,
                           PC_UI_TEXT_STAT_VALUE);
            continue;
        }
        u16 name[40];
        char text[24];
        Name(NAMES_MOVE, member->moves[slot], name, SDL_arraysize(name));
        PcUi_RoleText(font, name, PC_PARTY_DETAIL_X + 12, y, PC_PARTY_DETAIL_R - 108, y + 30, PC_UI_WHITE,
                      PC_UI_TEXT_STAT_VALUE);
        SDL_snprintf(text, sizeof(text), "%u/%u", member->pp[slot], member->maxPp[slot]);
        PcUi_RoleCenteredLabel(font, text, PC_PARTY_DETAIL_R - 88, y + 1.2f, PC_PARTY_DETAIL_R, y + 30,
                               member->pp[slot] ? PcUi_Category()->pale : PC_UI_DANGER, PC_UI_TEXT_LABEL);
    }
}

// Under the picture: the level and experience, and what the next level takes
static void DrawExperience(const PcPartyView *view, PartyPkm *pkm) {
    const u32 level = PokeParty_GetParam(pkm, PKM_PARAM_LEVEL, NULL);
    const u32 exp = PokeParty_GetParam(pkm, PKM_PARAM_EXP, NULL);
    char text[64];
    SDL_snprintf(text, sizeof(text), "Lv. %u  /  %u EXP", level, exp);
    PcUi_RoleCenteredLabel(view->font, text, PC_PARTY_NOTE_X, PC_PARTY_NOTE_Y, PC_PARTY_NOTE_R, PC_PARTY_NOTE_Y + 24,
                           PC_UI_MUTED, PC_UI_TEXT_CAPTION);
    if (level < 100) {
        const u32 next = PcUi_LevelExp(PokeParty_GetParam(pkm, PKM_PARAM_SPECIES, NULL),
                                       PokeParty_GetParam(pkm, PKM_PARAM_FORM, NULL), level + 1);
        SDL_snprintf(text, sizeof(text), "Next: %u EXP", next > exp ? next - exp : 0);
    } else
        SDL_strlcpy(text, "Maximum level", sizeof(text));
    PcUi_RoleCenteredLabel(view->font, text, PC_PARTY_NOTE_X, PC_PARTY_NOTE_Y + 26, PC_PARTY_NOTE_R,
                           PC_PARTY_NOTE_Y + 50, PcUi_Category()->pale, PC_UI_TEXT_CAPTION);
}

void PcPartyView_DrawMoves(const PcPartyView *view) {
    const PcPartyMember *member = Selected(view);
    if (!member)
        return;
    PcUi_RoleLabel(view->font, "MOVES", PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y, PC_PARTY_DETAIL_R - 100,
                   PC_PARTY_DETAIL_Y + 27, PC_UI_MUTED, PC_UI_TEXT_STAT_LABEL);
    if (IsEgg(member->pkm)) {
        PcUi_RoleLabel(view->font, "Stats and moves are available", PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 36,
                       PC_PARTY_DETAIL_R, PC_PARTY_DETAIL_Y + 65, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
        PcUi_RoleLabel(view->font, "after this Egg hatches.", PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 67,
                       PC_PARTY_DETAIL_R, PC_PARTY_DETAIL_Y + 96, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
        return;
    }
    DrawMoveList(view, member);
    DrawExperience(view, member->pkm);
}

// The nickname in capitals, large, over everything else about the member
static void DrawTitle(Font *font, PartyPkm *pkm) {
    u16 name[80] = { 'E', 'g', 'g', 0xffff };
    if (!IsEgg(pkm))
        PokeParty_GetParam(pkm, PKM_PARAM_NICKNAME_RAW, name);
    for (u16 *c = name; *c && *c != 0xffff; c++)
        if (*c >= 'a' && *c <= 'z')
            *c -= 'a' - 'A';
    PcUi_RoleText(font, name, PC_PARTY_INFO_X, PC_PARTY_INFO_Y, PC_PARTY_INFO_R, PC_PARTY_INFO_Y + 41,
                  PC_UI_DEFAULT_COLOR, PC_UI_TEXT_PANEL_TITLE);
}

// The party tab's facts: level, sex, types, the HP bar and the state
static void DrawCondition(Font *font, const PcPartyMember *member) {
    static char detailBar;
    PartyPkm *pkm = member->pkm;
    char text[40];
    SDL_snprintf(text, sizeof(text), "LEVEL %u", member->level);
    PcUi_RoleLabel(font, text, PC_PARTY_INFO_X, PC_PARTY_INFO_Y + 89, PC_PARTY_INFO_X + 170, PC_PARTY_INFO_Y + 122,
                   PC_UI_INK, PC_UI_TEXT_BODY);
    PcUi_BattleGender(PcUi_PokemonFacts(PokeParty_GetBoxPkm(pkm)).sex, PC_PARTY_INFO_R - 24, PC_PARTY_INFO_Y + 93, 20);
    PcUi_TypeBadge(member->type1, 0, 6, PC_PARTY_INFO_X, PC_PARTY_INFO_Y + 129, 132, 40);
    if (member->type2 != member->type1)
        PcUi_TypeBadge(member->type2, 1, 6, PC_PARTY_INFO_X + 140, PC_PARTY_INFO_Y + 129, 132, 40);
    PcUi_HpBar(PC_PARTY_INFO_X + 2, PC_PARTY_INFO_Y + 188, 268, 9, BarHp(&detailBar, pkm, member->hp), member->maxHp,
               2);
    SDL_snprintf(text, sizeof(text), "%u / %u HP", member->hp, member->maxHp);
    PcUi_RoleLabel(font, text, PC_PARTY_INFO_X, PC_PARTY_INFO_Y + 209, PC_PARTY_INFO_X + 180, PC_PARTY_INFO_Y + 237,
                   PC_UI_DEFAULT_COLOR, PC_UI_TEXT_STAT_VALUE);
    const char *status = Status(member);
    PcUi_RightLabel(font, *status ? status : "Healthy", PC_PARTY_INFO_X + 180, PC_PARTY_INFO_Y + 211, PC_PARTY_INFO_R,
                    PC_PARTY_INFO_Y + 237, PC_UI_INK, PC_UI_TEXT_STAT_LABEL);
}

void PcPartyView_DrawDetails(const PcPartyView *view) {
    const PcPartyMember *member = Selected(view);
    if (!member)
        return;
    Font *font = view->font;
    DrawTitle(font, member->pkm);
    if (IsEgg(member->pkm)) {
        PcUi_RoleLabel(font, "Not yet hatched", PC_PARTY_INFO_X, PC_PARTY_INFO_Y + 89, PC_PARTY_INFO_R,
                       PC_PARTY_INFO_Y + 122, PC_UI_INK, PC_UI_TEXT_BODY);
        PcUi_RoleLabel(font, "Check Summary for its condition.", PC_PARTY_INFO_X, PC_PARTY_INFO_Y + 187,
                       PC_PARTY_INFO_R, PC_PARTY_INFO_Y + 232, PC_UI_INK, PC_UI_TEXT_LABEL);
        return;
    }
    u16 species[80];
    GFL_MsgDataLoadRawStr(g_PMLSpeciesNamesResident, PokeParty_GetParam(member->pkm, PKM_PARAM_SPECIES, NULL), species,
                          SDL_arraysize(species));
    PcUi_RoleText(font, species, PC_PARTY_INFO_X, PC_PARTY_INFO_Y + 49, PC_PARTY_INFO_R, PC_PARTY_INFO_Y + 77,
                  PC_UI_INK, PC_UI_TEXT_BODY);
    if (view->overview)
        DrawOverviewStats(view, member);
    else
        DrawCondition(font, member);
}

// A heading over a name in the detail panel; "None" where no item is held
static void DrawHeld(Font *font, const char *heading, Names names, u32 index, float top, float height, float nameTop) {
    PcUi_RoleLabel(font, heading, PC_PARTY_DETAIL_X, top, PC_PARTY_DETAIL_R, top + height, PC_UI_MUTED,
                   PC_UI_TEXT_STAT_LABEL);
    if (names == NAMES_ITEM && !index) {
        PcUi_RoleLabel(font, "None", PC_PARTY_DETAIL_X, nameTop, PC_PARTY_DETAIL_R, nameTop + 34, PC_UI_DEFAULT_COLOR,
                       PC_UI_TEXT_VALUE);
        return;
    }
    u16 name[80];
    Name(names, index, name, SDL_arraysize(name));
    PcUi_RoleText(font, name, PC_PARTY_DETAIL_X, nameTop, PC_PARTY_DETAIL_R, nameTop + 34, PC_UI_DEFAULT_COLOR,
                  PC_UI_TEXT_VALUE);
}

void PcPartyView_DrawHeldItem(const PcPartyView *view) {
    const PcPartyMember *member = Selected(view);
    if (!member)
        return;
    DrawHeld(view->font, "HELD ITEM", NAMES_ITEM, member->item, PC_PARTY_DETAIL_Y, 26, PC_PARTY_DETAIL_Y + 31);
    if (!IsEgg(member->pkm))
        DrawHeld(view->font, "ABILITY", NAMES_ABILITY, member->ability, PC_PARTY_DETAIL_Y + 82, 26,
                 PC_PARTY_DETAIL_Y + 111);
}

static void DrawTabs(const PcPartyView *view, PcUiRect column) {
    static const char *const names[] = { "PARTY", "OVERVIEW" };
    for (u32 i = 0; i < SDL_arraysize(names); i++) {
        const PcUiRect tab = PcUi_TabRect(column, SDL_arraysize(names), i);
        const bool on = (i == 1) == view->overview;
        PcUi_PlateControl(PC_MENU_TAB, tab, on,
                          view->interactiveTabs ? (PcUiAction){ PC_UI_ACTION_TAB, (int)i } : (PcUiAction){ 0 });
        PcUi_BoxLabel(view->font, names[i], tab, PC_UI_SPACE_SM, on ? PC_UI_WHITE : PC_UI_MUTED, PC_UI_TEXT_TAB);
    }
}

// The chosen member's animated picture, from the back if asked for; an Egg shows nothing that would tell what it holds
static void DrawPortrait(const PcPartyView *view, const PcPartyMember *member) {
    PartyPkm *pkm = member->pkm;
    const bool egg = IsEgg(pkm);
    PcDexMedia_SetPokemon(0, PokeParty_GetParam(pkm, PKM_PARAM_SPECIES, NULL),
                          egg ? 0 : PokeParty_GetParam(pkm, PKM_PARAM_FORM, NULL),
                          egg ? 0 : PokeParty_GetParam(pkm, PKM_PARAM_SEX, NULL), egg ? 0 : PokeParty_IsRare(pkm),
                          PokeParty_GetParam(pkm, PKM_PARAM_PID, NULL), egg, view->backView && !egg);
    PcDexMedia_Play(!egg && member->hp && !member->status);
    PcDexMedia_Update();
    PcDexMedia_DrawPokemon(0, PC_PARTY_RIGHT_X + 108, PC_PARTY_INFO_TOP + 192, 170, 180);
}

// The screen is drawn here, to the standard's panel; the party's own picture pass is not used
bool PcPartyView_Draw(const PcPartyView *view) {
    PcGx.vertex_count = 0;
    PcGx.menu_layer_count = 0;
    PcGx.composite_scene = false;
    PcGx.battle_ui = false;
    if (!PcUi_Begin()) {
        PcGx.failed = true;
        SDL_strlcpy(PcGx.error, "Unable to load the bundled menu font", sizeof(PcGx.error));
        return false;
    }
    animationFrame++;
    char counter[48];
    SDL_snprintf(counter, sizeof(counter), "%u / 6 POKÉMON", view->count);
    const PcUiMenuFrame frame =
        PcUiFrame_Panel(view->font, "POKÉMON", view->section, counter, PC_UI_CATEGORY_PARTY, NULL);
    SDL_assert(frame.right.x == PC_PARTY_RIGHT_X && frame.right.width == PC_PARTY_RIGHT_WIDTH &&
               frame.content.y + 36 + PC_UI_SPACE_MD == PC_PARTY_INFO_TOP);
    DrawTabs(view, frame.right);
    PcUiFrame_SubPanel((PcUiRect){ PC_PARTY_RIGHT_X, PC_PARTY_INFO_TOP, PC_PARTY_RIGHT_WIDTH, PC_PARTY_INFO_HEIGHT });
    PcUiFrame_SubPanel(
        (PcUiRect){ PC_PARTY_RIGHT_X, PC_PARTY_DETAIL_TOP, PC_PARTY_RIGHT_WIDTH, PC_PARTY_DETAIL_HEIGHT });
    DrawRoster(view, frame.left);
    const PcPartyMember *member = Selected(view);
    if (member)
        DrawPortrait(view, member);
    return true;
}
