#include "talk_frame.h"
#include "gfl/bg_sys.h"

// A frame is the same bands of colour from each edge inwards and, at a corner, from the cut across it: one palette
// index for each of the eight pixels across a tile, and for each step along the diagonal. The index nearest the
// outside wins, by the order the bands are listed in.
typedef struct {
    u8 edge[8], cut[16], order[5];
} Bands;
static const Bands talk = { { 0, 5, 5, 1, 15, 15, 15, 15 },
                            { 0, 0, 0, 0, 0, 0, 5, 5, 1, 15, 15, 15, 15, 15, 15, 15 },
                            { 0, 5, 1, 15, 15 } };
static const Bands dark = { { 0, 0, 4, 3, 3, 2, 1, 1 },
                            { 0, 0, 0, 0, 0, 0, 0, 4, 3, 3, 2, 1, 1, 1, 1, 1 },
                            { 0, 4, 3, 2, 1 } };

static u8 Outer(const Bands *bands, u8 a, u8 b) {
    for (unsigned i = 0; i < sizeof(bands->order); i++)
        if (bands->order[i] == a || bands->order[i] == b)
            return bands->order[i];
    return a;
}

// One tile, 4 bits a pixel: which sides of it the frame's edges run along, as bits (1 left, 2 top, 4 right, 8 bottom).
// Two that meet make a corner.
static void Tile(const Bands *bands, unsigned sides, u8 tile[32]) {
    u8 fill = bands->edge[7];
    for (unsigned y = 0; y < 8; y++) {
        for (unsigned x = 0; x < 8; x++) {
            unsigned fromLeft = sides & 4 ? 7 - x : x, fromTop = sides & 8 ? 7 - y : y;
            u8 across = sides & 5 ? bands->edge[fromLeft] : fill, down = sides & 10 ? bands->edge[fromTop] : fill;
            u8 pixel = Outer(bands, across, down);
            if ((sides & 5) && (sides & 10))
                pixel = Outer(bands, pixel, bands->cut[fromLeft + fromTop]);
            if (x & 1)
                tile[y * 4 + x / 2] |= (u8)(pixel << 4);
            else
                tile[y * 4 + x / 2] = pixel;
        }
    }
}

void PcTalkFrame_LoadTalk(u8 bg, u16 firstChar) {
    u8 tiles[3][32];
    Tile(&talk, 3, tiles[0]);
    Tile(&talk, 2, tiles[1]);
    Tile(&talk, 1, tiles[2]);
    // The join with the tail, between the corner and the top, stays the game's: it only opens the frame
    GFL_BGSysLoadChar(bg, tiles[0], sizeof(tiles[0]), firstChar + 1);
    GFL_BGSysLoadChar(bg, tiles[1], sizeof(tiles[1]) * 2, firstChar + 3);
}

void PcTalkFrame_LoadList(u8 bg, u16 firstChar) {
    static const u8 corners[][2] = { { 0, 3 }, { 5, 6 }, { 0xc, 9 }, { 0x11, 12 } };
    for (unsigned i = 0; i < 4; i++) {
        u8 tile[32];
        Tile(&dark, corners[i][1], tile);
        GFL_BGSysLoadChar(bg, tile, sizeof(tile), firstChar + corners[i][0]);
    }
}

void PcTalkFrame_LoadSystem(u8 bg, u16 firstChar, BOOL light) {
    static const u8 sides[9] = { 3, 2, 6, 1, 0, 4, 9, 8, 12 };
    u8 tiles[9][32];
    for (unsigned i = 0; i < 9; i++)
        Tile(light ? &talk : &dark, sides[i], tiles[i]);
    GFL_BGSysLoadChar(bg, tiles, sizeof(tiles), firstChar);
}
