#include "fence_art.h"
#include <string.h>

const PcFenceKind PcFenceKinds[PC_FENCE_KINDS] = {
    { "fence_01", 16, 32, 2, 2 },  { "out57fence", 16, 32, 2, 2 }, { "c8b_saku01", 16, 32, 2, 2 },
    { "c8k_fence", 16, 32, 2, 2 }, { "c8kb_fence", 16, 32, 2, 2 },
};

typedef struct {
    const PcFenceKind *kind;
    const u32 *from;
    u32 *to;
    int width, height;
} Sheet;

static u32 From(const Sheet *s, int x, int y) {
    return s->from[y * s->kind->width + x];
}

// The picture goes on past its lower edge at its upper one, as most of these repeat that way
static void Dot(const Sheet *s, int x, int y, u32 color) {
    if (x >= 0 && x < s->width)
        s->to[(y & (s->height - 1)) * s->width + x] = color;
}

static void Box(const Sheet *s, int x, int y, int width, int height, u32 color) {
    for (int j = 0; j < height; j++)
        for (int i = 0; i < width; i++)
            Dot(s, x + i, y + j, color);
}

// A colour toward another, in 16ths
static u32 Mix(u32 a, u32 b, int part) {
    u32 out = a & 0xff000000;
    for (int i = 0; i < 24; i += 8)
        out |= ((a >> i & 255) * (u32)(16 - part) + (b >> i & 255) * (u32)part) / 16 << i;
    return out;
}

// Shade is cool, as the field's own shadows are
static u32 Dark(u32 color, int part) {
    return Mix(color, 0xff301c18, part);
}

static u32 Light(u32 color, int part) {
    return Mix(color, 0xffffffff, part);
}

// The first rows are both the top seen from above and the head of the front, and the two sides are the halves of one
// post.
static void Lattice(const Sheet *s) {
    // A picture may change colour down its height (snow on the lower half): the post tells
#define FACE(y) From(s, 0, (y) / 2)
    for (int y = 8; y < 54; y++) {
        const u32 face = FACE(y);
        const u32 lit = Light(face, 5), shade = Dark(face, 3);
        for (int x = 4; x < 28; x++) {
            // Slats that rise to the right lie over those that fall
            const int up = (x + y) % 12, down = (x - y + 72) % 12;
            if (up < 3)
                Dot(s, x, y, up == 0 ? lit : up == 1 ? Light(face, 2) : shade);
            else if (down < 3)
                Dot(s, x, y, up == 3 ? Dark(face, 6) : down < 2 ? face : shade);
        }
        // The frame round them
        Dot(s, 4, y, shade);
        Dot(s, 27, y, lit);
    }
    for (int y = 0; y < 64; y++) {
        const u32 face = FACE(y < 8 ? 10 : y);
        const u32 post[8] = { Dark(face, 6), Light(face, 5), Light(face, 2), face, face, face, Dark(face, 3), Dark(face, 6) };
        for (int i = 0; i < 8; i++)
            Dot(s, (28 + i) & 31, y, y < 62 || (i > 0 && i < 7) ? post[i] : Dark(face, 6));
    }
    // The board at the foot
    const u32 face = FACE(56);
    Box(s, 4, 53, 24, 7, face);
    Box(s, 4, 53, 24, 1, Light(face, 5));
    Box(s, 4, 54, 24, 1, Light(face, 2));
    Box(s, 4, 59, 24, 1, Dark(face, 6));
    Box(s, 6, 56, 20, 1, Dark(face, 3));
    Box(s, 6, 57, 20, 1, Light(face, 2));
    // The board along the top, a cap on the post
    const u32 top = From(s, 6, 0), front = From(s, 6, 1);
    Box(s, 0, 0, 32, 4, top);
    Box(s, 0, 0, 32, 1, Light(top, 5));
    Box(s, 0, 4, 32, 2, front);
    Box(s, 0, 6, 32, 1, Dark(front, 5));
    Box(s, 4, 7, 24, 1, Dark(FACE(10), 6));
    for (int i = 0; i < 8; i++)
        for (int y = 0; y < 8; y++)
            Dot(s, (28 + i) & 31, y, i == 0 || i == 7 || y == 7 ? Dark(front, 5) : y < 4 ? Light(top, 5) : y == 6 ? front : top);
#undef FACE
}

void PcFenceArt_Draw(const PcFenceKind *kind, const u32 *from, u32 *to) {
    const Sheet sheet = { kind, from, to, kind->width * kind->across, kind->height * kind->down };
    memset(to, 0, (size_t)(sheet.width * sheet.height) * sizeof(*to));
    Lattice(&sheet);
}
