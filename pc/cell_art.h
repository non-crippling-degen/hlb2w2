#ifndef POKEBW2_PC_CELL_ART_H
#define POKEBW2_PC_CELL_ART_H
#include "gfl/arc_util.h"
#include <stdbool.h>

// The pictures of a set of the game's cell animations, for a menu of the port's to draw: each sequence's first frame,
// put together from its cell's pieces in 16 colours
typedef struct {
    NNSG2dCharacterData *chars;
    NNSG2dPaletteData *palette;
    NNSG2dCellDataBank *cells;
    NNSG2dAnimBankData *anims;
    void *files[4];
} PcCellArt;

// Reads the four files of an archive, or gives back false and holds nothing
bool PcCellArt_Open(PcCellArt *art, u32 arc, u32 chars, u32 palette, u32 cells, u32 anims);
void PcCellArt_Close(PcCellArt *art);
// A sequence's picture in width by height pixels, the cell's middle in their middle. stride is the pixels from one row
// of out to the next; what the picture leaves clear is not written.
void PcCellArt_Picture(const PcCellArt *art, u32 sequence, u16 *out, u32 stride, int width, int height);
#endif
