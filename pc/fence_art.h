#ifndef POKEBW2_PC_FENCE_ART_H
#define POKEBW2_PC_FENCE_ART_H
#include "types.h"
#include <stdbool.h>

// The field's lattice fences drawn anew, for the same flat cards: finer pixels, square ones where the game's are
// stretched, in the colours of the game's own picture. What a card shows of its picture stays where it was. The other
// fences keep the game's pictures (fence_depth.h).
enum { PC_FENCE_KINDS = 5, PC_FENCE_MOST_TEXELS = 2048, PC_FENCE_COLORS = 32 };
typedef struct {
    // The texture's name in the game's files, and its size there
    const char *name;
    u8 width, height;
    // How many times as wide and as tall it is drawn
    u8 across, down;
} PcFenceKind;
extern const PcFenceKind PcFenceKinds[PC_FENCE_KINDS];

// Pictures are 8 bits a channel, red lowest, rows from the top. At most PC_FENCE_COLORS colours are used.
void PcFenceArt_Draw(const PcFenceKind *kind, const u32 *from, u32 *to);
#endif
