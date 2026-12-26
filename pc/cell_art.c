#include "cell_art.h"
#include "gfl/heap.h"
#include <SDL3/SDL.h>

bool PcCellArt_Open(PcCellArt *art, u32 arc, u32 chars, u32 palette, u32 cells, u32 anims) {
    SDL_zerop(art);
    art->files[0] = GFL_G2DIOReadOBJNCGR(arc, chars, FALSE, &art->chars, HEAPID_USER);
    art->files[1] = GFL_G2DIOReadNCLR(arc, palette, &art->palette, HEAPID_USER);
    art->files[2] = GFL_G2DIOReadNCER(arc, cells, FALSE, &art->cells, HEAPID_USER);
    art->files[3] = GFL_G2DIOReadNANR(arc, anims, FALSE, &art->anims, HEAPID_USER);
    if (art->files[0] && art->files[1] && art->files[2] && art->files[3])
        return true;
    PcCellArt_Close(art);
    return false;
}

void PcCellArt_Close(PcCellArt *art) {
    for (u32 i = 0; i < SDL_arraysize(art->files); i++)
        if (art->files[i])
            GFL_HeapFree(art->files[i]);
    SDL_zerop(art);
}

void PcCellArt_Picture(const PcCellArt *art, u32 index, u16 *out, u32 stride, int pictureWidth, int pictureHeight) {
    const u8 *tiles = art->chars->pRawData;
    const u16 *colors = art->palette->pRawData;
    const NNSG2dAnimSequenceData *sequence = NNS_G2dGetAnimSequenceByIdx(art->anims, index);
    if (!sequence || !sequence->numFrames)
        return;
    const NNSG2dCellData *cell = NNS_G2dGetCellDataByIdx(art->cells, *(const u16 *)sequence->pAnmFrameArray[0].pContent);
    // The first piece is the one in front
    for (int i = cell ? cell->numOAMAttrs - 1 : -1; i >= 0; i--) {
        GXOamAttr oam;
        NNS_G2dCopyCellAsOamAttr(cell, i, &oam);
        GXOamShape shape = (GXOamShape)(oam.attr0 | ((u32)oam.attr1 << 16));
        int width = NNS_G2dGetOamSizeX(&shape), height = NNS_G2dGetOamSizeY(&shape);
        int ox = oam.attr1 & 511, oy = oam.attr0 & 255;
        if (ox >= 256)
            ox -= 512;
        if (oy >= 128)
            oy -= 256;
        u32 base = (oam.attr2 & 1023) * (32u << art->cells->mappingMode);
        for (int y = 0; y < height; y++) {
            for (int x = 0; x < width; x++) {
                int dx = pictureWidth / 2 + ox + x, dy = pictureHeight / 2 + oy + y;
                if (dx < 0 || dx >= pictureWidth || dy < 0 || dy >= pictureHeight)
                    continue;
                int sx = oam.attr1 & 0x1000 ? width - 1 - x : x;
                int sy = oam.attr1 & 0x2000 ? height - 1 - y : y;
                u32 offset = base + ((sy / 8) * (width / 8) + sx / 8) * 32 + (sy & 7) * 4 + (sx & 7) / 2;
                if (offset >= art->chars->szByte)
                    continue;
                u32 pixel = (tiles[offset] >> ((sx & 1) * 4)) & 15;
                u32 color = (oam.attr2 >> 12) * 16 + pixel;
                if (pixel && color * 2 < art->palette->szByte)
                    out[dy * stride + dx] = colors[color] | 0x8000;
            }
        }
    }
}
