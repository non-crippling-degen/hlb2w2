#ifndef POKEBW2_PC_PARTY_VIEW_H
#define POKEBW2_PC_PARTY_VIEW_H

#include "pml/poke_party.h"
#include "ui_draw.h"
#include "ui_layout.h"

typedef struct {
    PartyPkm *pkm;
    u32 hp, maxHp, level, status, type1, type2, ability, item;
    u32 attack, defense, speed, spAttack, spDefense;
    u32 moves[4], pp[4], maxPp[4];
    bool inBattle;
} PcPartyMember;

typedef struct {
    Font *font;
    PcPartyMember members[6];
    u32 count, selected, marked;
    bool overview, backView;
    bool interactiveRows, interactiveTabs;
    PcUiActionKind rowAction;
    const char *section;
    // While a move is taught: whether each can learn it, in the game's words, in place of its HP
    struct {
        bool able;
        u16 text[24];
    } learns[6];
} PcPartyView;

// Where the Party screen's blocks stand in the standard's panel (pc/UI_DESIGN.md, section 13), for the screens that
// add to them. The left column is the six rows. The right column: two tabs, 36 high; under them a panel with the
// Pokémon's picture at its left and what it is at its right (INFO); under that a panel of details, moves or the
// choices of the moment (DETAIL). X and R are the edges text is kept between, Y the top of a block's first line.
enum {
    PC_PARTY_RIGHT_X = 704,
    PC_PARTY_RIGHT_WIDTH = 512,
    PC_PARTY_INFO_TOP = 150,
    PC_PARTY_INFO_HEIGHT = 258,
    PC_PARTY_INFO_X = 928,
    PC_PARTY_INFO_R = 1200,
    PC_PARTY_INFO_Y = 164,
    PC_PARTY_DETAIL_TOP = 416,
    PC_PARTY_DETAIL_HEIGHT = 216,
    PC_PARTY_DETAIL_X = 720,
    PC_PARTY_DETAIL_R = 1200,
    PC_PARTY_DETAIL_Y = 430,
    // Under the picture: two short lines
    PC_PARTY_NOTE_X = 712,
    PC_PARTY_NOTE_R = 920,
    PC_PARTY_NOTE_Y = 354
};
// One of the detail panel's choices, 34 high and 38 apart, drawn as a row and made pressable
PcUiRect PcPartyView_ChoiceRect(u32 row);
void PcPartyView_Choice(Font *font, const char *label, const u16 *text, u32 row, bool selected, PcUiAction action);

void PcPartyView_ReadMember(PcPartyMember *member, PartyPkm *pkm);
void PcPartyView_DrawPreview(Font *font, PokeParty *party);
// One Pokémon's icon on its own, 64 pixels square
void PcPartyView_DrawIcon(PartyPkm *pkm, float x, float y);
bool PcPartyView_Draw(const PcPartyView *view);
void PcPartyView_DrawDetails(const PcPartyView *view);
void PcPartyView_DrawMoves(const PcPartyView *view);
void PcPartyView_DrawHeldItem(const PcPartyView *view);

#endif
