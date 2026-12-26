#ifndef POKEBW2_PC_MEDAL_VIEW_H
#define POKEBW2_PC_MEDAL_VIEW_H
#include "save/medal_box.h"

// What the menus that show medals share: the Medal Box, the medals of a trainer met and the Trainer Card's page

typedef enum {
    PC_MEDAL_SPECIAL,
    PC_MEDAL_ADVENTURE,
    PC_MEDAL_BATTLE,
    PC_MEDAL_ENTERTAINMENT,
    PC_MEDAL_CHALLENGE,
    PC_MEDAL_KINDS
} PcMedalKind;
extern const char *const PcMedalKindNames[PC_MEDAL_KINDS];

// A medal's picture in the game's pixels, and the name in the names' bank of a medal not received
enum { PC_MEDAL_WIDTH = 48, PC_MEDAL_HEIGHT = 32, PC_MEDAL_PICTURES = 28, PC_MEDAL_NAME_HINT = 255 };

PcMedalKind PcMedal_Kind(u32 medal);
// Which picture a medal has: many share one. A hint medal is a gray one, the same for them all.
u32 PcMedal_Picture(u32 medal);
u32 PcMedal_HintPicture(void);
// Puts a picture in place; stride is the pixels from one row of out to the next
void PcMedal_CopyPicture(u32 picture, u16 *out, u32 stride);
// How many medals a kind has, and how many of them the player has received
u32 PcMedal_KindCount(PcMedalKind kind);
u32 PcMedal_KindReceived(MedalBox *box, PcMedalKind kind);
// A line of one of the game's text banks, by the bank's number
void PcMedal_Text(u32 bank, u32 message, u16 *out, u32 size);
#endif
