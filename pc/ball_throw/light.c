// The light, dust and stars of a throw (see ball_throw.h), as pixel art: all of it is cells of a grid, each of one flat
// colour, and what ends shrinks or drops out by steps
#include "ball_throw.h"
#include <math.h>
#include <string.h>

#define TURN 6.2831853f
#define RADIANS 0.017453293f
// Flat things lie this far above the ground, to stay clear of it
#define LIFT 0.01f
// Cells on the ground are deeper than wide by about as much as the low view flattens them: as seen they are near square,
// where true squares would be a comb of thin lines
#define GROUND_DEPTH 4.0f
#define RING_CELL (3 * PC_THROW_PIXEL)

static const float kWhite[3] = { 1.0f, 1.0f, 1.0f };
static const float kCream[3] = { 1.0f, 0.94f, 0.77f };
static const float kGold[3] = { 1.0f, 0.78f, 0.4f };
static const float kOrange[3] = { 1.0f, 0.54f, 0.36f };

static float Clamp(float x) { return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x; }

// How far t has come from a to b
static float Span(float t, float a, float b) { return Clamp((t - a) / (b - a)); }

static float Mix(float a, float b, float k) { return a + (b - a) * k; }

// Fast at first, then slowing
static float EaseOut(float k) { return 1.0f - (1.0f - k) * (1.0f - k) * (1.0f - k); }

// A number from 0 to 1 that is always the same for the same i and salt, so that a frame can be built from nothing
static float Random(u32 i, u32 salt) {
    u32 h = i * 0x9E3779B1u + salt * 0x85EBCA77u;

    h = (h ^ (h >> 16)) * 0x7FEB352Du;
    h = (h ^ (h >> 15)) * 0x846CA68Bu;
    return (float)(h >> 8) / 16777216.0f;
}

// ---- cells ---------------------------------------------------------------------------------------------------------

// A sheet of square cells: columns go across and rows along, from the corner that column 0 and row 0 share with the
// ones before them
typedef struct {
    float at[3], cell, across[3], along[3];
} Sheet;

// One on the ground under a place, its rows level as seen
static Sheet Ground(const PcThrowView *view, const float at[3], float cell) {
    const float *right = view->right;

    return (Sheet){ { at[0], LIFT, at[2] }, cell, { right[0], 0.0f, right[2] },
                    { -right[2] * GROUND_DEPTH, 0.0f, right[0] * GROUND_DEPTH } };
}

// A block of cells of one colour
static void Block(PcThrowMesh *mesh, const Sheet *sheet, int column, int row, int width, int height,
                  const float color[3], float alpha) {
    static const int kCorners[6][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } };

    if (mesh->count + 6 > PC_THROW_VERTICES)
        return;
    for (int i = 0; i < 6; i++) {
        PcThrowVertex *vertex = &mesh->vertices[mesh->count++];
        float x = (float)(column + kCorners[i][0] * width) * sheet->cell;
        float y = (float)(row + kCorners[i][1] * height) * sheet->cell;

        for (int j = 0; j < 3; j++) {
            vertex->at[j] = sheet->at[j] + sheet->across[j] * x + sheet->along[j] * y;
            vertex->color[j] = color[j];
        }
        vertex->color[3] = alpha;
    }
}

// A round of up to three flat bands, each from its edge, in cells, in to the next one's; the last ends at the hole
enum { BANDS = 3 };
typedef struct {
    struct {
        float edge, alpha;
        const float *color;
    } band[BANDS];
    float hole;
    float depth;                 // how deep it is for its width
    int gaps;                    // how many gaps it is broken up by, or 0
} Round;

static int BandAt(const Round *round, int column, int row) {
    float x = (float)column + 0.5f, y = ((float)row + 0.5f) / round->depth;
    float far = hypotf(x, y);
    int band = -1;

    if (far <= round->hole)
        return -1;
    if (round->gaps && (int)((atan2f(y, x) / TURN + 1.0f) * (float)(round->gaps * 2)) % 2)
        return -1;
    for (int i = 0; i < BANDS && far <= round->band[i].edge; i++)
        band = i;
    return band;
}

static void PutRound(PcThrowMesh *mesh, const Sheet *sheet, const Round *round) {
    int wide = (int)ceilf(round->band[0].edge), high = (int)ceilf(round->band[0].edge * round->depth);

    for (int row = -high; row < high; row++) {
        for (int column = -wide, end; column < wide; column = end) {
            int band = BandAt(round, column, row);

            for (end = column + 1; end < wide && BandAt(round, end, row) == band; end++)
                ;
            if (band >= 0)
                Block(mesh, sheet, column, row, end - column, 1, round->band[band].color, round->band[band].alpha);
        }
    }
}

// One that faces the view at a place
static Sheet Upright(const PcThrowView *view, const float at[3], float cell) {
    const float *right = view->right, *up = view->up;

    return (Sheet){ { at[0], at[1], at[2] }, cell, { right[0], right[1], right[2] }, { up[0], up[1], up[2] } };
}

// The same for a square picture, half its width in cells given, its cells in line with the ball's own pixels
static Sheet Facing(const PcThrowView *view, const float grid[3], const float at[3], float half) {
    Sheet sheet = Upright(view, at, PC_THROW_PIXEL);
    float x = 0.0f, y = 0.0f;

    for (int i = 0; i < 3; i++) {
        x += (at[i] - grid[i]) * view->right[i];
        y += (at[i] - grid[i]) * view->up[i];
    }
    x = roundf(x / PC_THROW_PIXEL - half) * PC_THROW_PIXEL - x;
    y = roundf(y / PC_THROW_PIXEL - half) * PC_THROW_PIXEL - y;
    for (int i = 0; i < 3; i++)
        sheet.at[i] += view->right[i] * x + view->up[i] * y;
    return sheet;
}

// A square so many pixels wide
static void Dot(PcThrowMesh *mesh, const PcThrowView *view, const float grid[3], const float at[3], int size,
                const float color[3]) {
    if (size <= 0)
        return;
    Sheet sheet = Facing(view, grid, at, (float)size * 0.5f);
    Block(mesh, &sheet, 0, 0, size, size, color, 1.0f);
}

// ---- light ---------------------------------------------------------------------------------------------------------

// A round light, size across its middle. It keeps its look from the eye wherever it stands: behind the ball, or, with a
// hole for the ball to be seen through, so near that the ground does not cut it off
static void Glow(PcThrowMesh *mesh, const PcThrowView *view, const float at[3], float size, bool behind, float hole) {
    static const float kLight[3] = { 1.0f, 0.92f, 0.62f };
    float edge = roundf(size / PC_THROW_PIXEL), nearer = -0.06f;
    Round round = { { { edge, 0.35f, kLight }, { roundf(edge * 0.76f), 0.5f, kLight },
                      { roundf(edge * 0.55f), 0.8f, kCream } }, hole, 1.0f, 0 };
    float middle[3];

    if (edge <= hole)
        return;
    if (!behind) {
        float low = LIFT + size * view->up[1] - at[1], above = view->eye[1] - at[1] + size * view->up[1];
        nearer = above > low && low > 0.0f ? low / above : 0.0f;
    }
    for (int i = 0; i < 3; i++)
        middle[i] = Mix(at[i], view->eye[i], nearer);
    Sheet sheet = Upright(view, middle, PC_THROW_PIXEL * (1.0f - nearer));
    PutRound(mesh, &sheet, &round);
}

static void Shadow(PcThrowMesh *mesh, const PcThrowView *view, const PcThrowBall *ball) {
    static const float kDark[3] = { 0.03f, 0.08f, 0.1f };
    float height = ball->at[1] > PC_THROW_RADIUS ? ball->at[1] - PC_THROW_RADIUS : 0.0f;
    float edge = PC_THROW_RADIUS * (1.15f + height * 0.5f) / PC_THROW_PIXEL;
    // Lighter in three steps as the ball rises
    float alpha = height < 0.25f ? 0.55f : height < 0.75f ? 0.4f : 0.25f;
    Round round = { { { edge, alpha * 0.5f, kDark }, { edge * 0.75f, alpha, kDark } }, 0.0f, 0.8f / GROUND_DEPTH, 0 };
    Sheet sheet = Ground(view, ball->at, PC_THROW_PIXEL);

    PutRound(mesh, &sheet, &round);
}

// A ring of light that runs out over the ground from under the ball, from the tick at. It thins and then breaks up.
static void Ring(PcThrowMesh *mesh, const PcThrowView *view, const PcThrowBall *ball, int now, int at, float size,
                 int length, float strength) {
    static const float kRing[3] = { 1.0f, 0.96f, 0.78f };
    Sheet sheet = Ground(view, ball->at, RING_CELL);
    float k, edge, width;

    if (at < 0)
        return;
    k = Span((float)now, (float)at, (float)(at + length));
    if (k <= 0.0f || k >= 1.0f)
        return;
    edge = roundf((0.1f + EaseOut(k) * size) / RING_CELL);
    width = k < 0.3f ? 4.0f : k < 0.6f ? 3.0f : 2.0f;
    Round round = { { { edge, strength, kRing }, { edge - width, strength * 0.4f, kRing } },
                    fmaxf(edge - width * 2.0f, 0.0f), 1.0f / GROUND_DEPTH, k < 0.75f ? 0 : 12 };
    PutRound(mesh, &sheet, &round);
}

// Bits kicked up round the ball, from the tick at
static void Dust(PcThrowMesh *mesh, const PcThrowView *view, const PcThrowBall *ball, int now, int at, u32 count,
                 float reach, int length) {
    static const float kSand[3] = { 0.91f, 0.89f, 0.74f };
    static const float kLeaf[3] = { 0.73f, 0.85f, 0.56f };
    float k;

    if (at < 0)
        return;
    k = Span((float)now, (float)at, (float)(at + length));
    if (k <= 0.0f || k >= 1.0f)
        return;
    for (u32 i = 0; i < count; i++) {
        float a = Random(i, 1), b = Random(i, 2), d = Random(i, 3);
        float angle = TURN * (float)i / (float)count + a;
        float radius = 0.1f + EaseOut(k) * reach * (0.5f + a);
        float p[3] = { ball->at[0] + cosf(angle) * radius, 0.02f + sinf(k * 3.0f) * 0.3f * b * reach,
                       ball->at[2] + sinf(angle) * radius * 0.8f };

        Dot(mesh, view, ball->at, p, (int)ceilf((1.0f - k) * (3.0f + d * 2.0f) - 0.4f), d > 0.5f ? kSand : kLeaf);
    }
}

// The Pokémon's pixels on their way into the ball (back < 0), or out of it again, back ticks after it broke out
static void Stream(PcThrowMesh *mesh, const PcThrowView *view, const PcThrowPixels *pixels, const PcThrowBall *ball,
                   int now, int from, int back) {
    // Large enough to close the picture's gaps while they stand still
    int whole = (int)ceilf(pixels->size * 1.4f / PC_THROW_PIXEL);

    for (u32 i = 0; i < pixels->count; i++) {
        const PcThrowPixel *pixel = &pixels->pixels[i];
        float wait = Random(i, 4), bend = Random(i, 5), hue = Random(i, 6);
        float k, e, swirl, angle, p[3];

        if (back < 0) {
            // The nearest leave first, and the farthest has arrived when the lid shuts
            float far = Clamp(hypotf(pixel->at[0] - ball->at[0], pixel->at[1] - ball->at[1]) / 1.4f);
            float start = (float)from + far * 23.0f + wait * 8.0f - 6.0f;

            k = Span((float)now, start, start + 17.0f);
        } else {
            // Once the Pokémon's own picture stands there they drop out one by one
            if ((float)back >= PC_THROW_FORMED + wait * 8.0f)
                continue;
            k = 1.0f - EaseOut(Span((float)back, wait * 8.0f, PC_THROW_FORMED - 12.0f + wait * 8.0f));
        }
        // Half of them make the way for all: fewer and larger, they are easier to follow
        if (k >= 1.0f || (k > 0.25f && i % 2))
            continue;
        e = k * k;
        swirl = sinf(k * TURN * 0.5f) * 0.22f;
        angle = bend * TURN + k * 5.0f;
        p[0] = Mix(pixel->at[0], ball->at[0], e) + cosf(angle) * swirl;
        p[1] = Mix(pixel->at[1], ball->at[1], e) + sinf(angle) * swirl * 0.7f;
        // Just clear of the picture they leave or stand for
        p[2] = Mix(0.02f, ball->at[2], e) + sinf(angle) * swirl;
        Dot(mesh, view, ball->at, p, k <= 0.12f ? whole : k < 0.45f ? 6 : k < 0.8f ? 4 : 3,
            k <= 0.12f ? kCream : hue > 0.66f ? kOrange : hue > 0.33f ? kGold : kCream);
    }
}

// ---- stars ---------------------------------------------------------------------------------------------------------

// Small pictures: o is the outline, d, y and w go from deep to pale
static const char *const kStarLarge[] = {
    "..........o..........",
    ".........owo.........",
    "........owwyo........",
    "........owwyo........",
    ".......owwwyyo.......",
    ".......owwwyyo.......",
    "ooooooowwwwyyyooooooo",
    "owwwwwwwwwyyyyyyyyydo",
    ".owwwwwwwwyyyyyyyydo.",
    "..owwwwwwyyyyyyyydo..",
    "...owwwwyyyyyyyydo...",
    "....owwyyyyyyyydo....",
    "....owwyyyyyyyydo....",
    "....owyyyyyyyyydo....",
    "...owwyyyyyyyyyddo...",
    "...owyyyyydyyyyydo...",
    "...owyyyddodddyydo...",
    "..owyyddoo.oodddydo..",
    "..owyooo.....ooodyo..",
    "..ooo...........ooo..",
    NULL,
};
static const char *const kStarSmall[] = {
    "......o......",
    ".....owo.....",
    ".....owo.....",
    "....owwyo....",
    "ooooowwyyoooo",
    "owwwwwyyyyydo",
    ".owwwwyyyydo.",
    "..owwyyyydo..",
    "...owyyyyo...",
    "..owwyyyydo..",
    "..owyydyydo..",
    ".owydooodydo.",
    ".ooo.....ooo.",
    NULL,
};
static const char *const kGlintLarge[] = {
    "......y......",
    "......y......",
    "......y......",
    "......w......",
    ".....www.....",
    "....wwwww....",
    "yyywwwwwwwyyy",
    "....wwwww....",
    ".....www.....",
    "......w......",
    "......y......",
    "......y......",
    "......y......",
    NULL,
};
static const char *const kGlintSmall[] = {
    "...y...",
    "...w...",
    "..www..",
    "ywwwwwy",
    "..www..",
    "...w...",
    "...y...",
    NULL,
};
static const char *const kGlintSpeck[] = {
    ".y.",
    "ywy",
    ".y.",
    NULL,
};

// shine: the picture a shade paler, but for its outline
static void Picture(PcThrowMesh *mesh, const PcThrowView *view, const float grid[3], const float at[3],
                    const char *const *rows, bool shine) {
    static const float kLine[3] = { 0.55f, 0.29f, 0.1f };
    static const float kDeep[3] = { 0.96f, 0.62f, 0.16f };
    static const float kYellow[3] = { 1.0f, 0.85f, 0.29f };
    static const float kPale[3] = { 1.0f, 0.97f, 0.74f };
    int width = (int)strlen(rows[0]), height = 0;

    while (rows[height])
        height++;
    Sheet sheet = Facing(view, grid, at, (float)width * 0.5f);
    for (int row = 0; row < height; row++) {
        for (int column = 0, end; column < width; column = end) {
            char c = rows[row][column];
            const float *color = c == 'o' ? kLine : c == 'd' ? (shine ? kYellow : kDeep)
                               : c == 'y' ? (shine ? kPale : kYellow) : shine ? kWhite : kPale;

            for (end = column + 1; end < width && rows[row][end] == c; end++)
                ;
            if (c != '.')
                Block(mesh, &sheet, column, height - 1 - row, end - column, 1, color, 1.0f);
        }
    }
}

// The click: a small light round the ball, seven stars thrown up in an arc, and sparks
static void Caught(PcThrowMesh *mesh, const PcThrowView *view, const PcThrowBall *ball, int after) {
    float t = (float)after;

    Glow(mesh, view, ball->at, Mix(0.27f, 0.12f, Span(t, 0.0f, 9.0f)), false, PC_THROW_BALL_PIXELS * 0.5f);
    for (u32 i = 0; i < 26; i++) {
        float a = Random(i, 7), b = Random(i, 8), d = Random(i, 9);
        float k = Span(t, 0.0f, 34.0f + a * 20.0f);
        float angle = TURN * 0.5f * ((float)i + a) / 26.0f, radius = 0.1f + EaseOut(k) * (0.1f + b * 0.65f);
        float p[3] = { ball->at[0] + cosf(angle) * radius, ball->at[1] + sinf(angle) * radius * 0.8f, ball->at[2] };

        Dot(mesh, view, ball->at, p, (int)ceilf((1.0f - k) * 3.6f), d > 0.5f ? kCream : kGold);
    }
    for (int i = 0; i < 7; i++) {
        float k = Span(t, (float)(2 + i % 3 * 2), (float)(62 + i % 3 * 4));
        float angle = TURN * (float)(-72 + i * 24) / 360.0f;
        float radius = EaseOut(k) * (0.62f + (float)(i % 2) * 0.14f);
        float p[3] = { ball->at[0] + sinf(angle) * radius,
                       ball->at[1] + 0.06f + cosf(angle) * radius * 0.85f - k * k * 0.16f, ball->at[2] };
        // Each has its own beat, and is pale for a third of it
        int beat = (after + i * 11) % 30 / 10;

        if (k <= 0.0f || k >= 1.0f)
            continue;
        // They grow from a speck and end as one
        if (k < 0.05f || k > 0.94f)
            Picture(mesh, view, ball->at, p, kGlintSpeck, false);
        else if (k < 0.1f || k > 0.86f)
            Picture(mesh, view, ball->at, p, kGlintSmall, false);
        else if (i % 2)
            Picture(mesh, view, ball->at, p, beat == 1 ? kGlintSmall : kGlintLarge, beat == 2);
        else
            Picture(mesh, view, ball->at, p, k < 0.15f || k > 0.76f ? kStarSmall : kStarLarge, beat == 1);
    }
}

// The breakout: a light behind the open ball and bits flying from it
static void Burst(PcThrowMesh *mesh, const PcThrowView *view, const PcThrowBall *ball, int after) {
    static const float kMiddle[3] = { 0.0f, 0.3f, 0.35f };
    float t = (float)after;

    if (after < 16)
        Glow(mesh, view, kMiddle, 0.29f * (1.0f - Span(t, 2.0f, 16.0f)), true, 0.0f);
    for (u32 i = 0; i < 44; i++) {
        float a = Random(i, 10), b = Random(i, 11), d = Random(i, 12);
        float k = Span(t, 0.0f, 26.0f + a * 22.0f);
        float angle = TURN * (float)i / 44.0f, radius = EaseOut(k) * (0.5f + b * 1.1f);
        float p[3] = { cosf(angle) * radius, 0.25f + fabsf(sinf(angle + a)) * radius * 0.7f, 0.35f };

        Dot(mesh, view, ball->at, p, (int)ceilf((1.0f - k) * (4.5f + 3.0f * d)), d > 0.6f ? kWhite : kCream);
    }
}

// The most this adds is well inside the mesh: 7200 vertices of stream and under 6000 of all the rest
void PcThrowLight_Build(const PcThrowCues *cues, const PcThrowPose *pose, const PcThrowView *view,
                        const PcThrowPixels *pixels, PcThrowMesh *mesh) {
    const PcThrowBall *ball = &pose->ball;
    // Where the ball stands when it does not lean: rings and dust stay there as it rolls to and fro
    PcThrowBall rest = *ball;
    int now = cues->now, end = cues->out >= 0 ? cues->out : cues->caught;
    // The lid opens and shuts at set times after the hit
    int open = cues->hit >= 0 ? cues->hit + 14 : -1, shut = cues->hit + 66;

    rest.at[0] -= ball->lean * RADIANS * PC_THROW_RADIUS;

    // What lies on the ground is behind all the rest
    if (ball->shown && !(cues->out >= 0 && now > cues->out))
        Shadow(mesh, view, ball);
    Ring(mesh, view, &rest, now, open, 1.8f, 30, 0.5f);
    for (int i = 0; i < PC_THROW_SHAKES; i++) {
        if (cues->shake[i] >= 0)
            Ring(mesh, view, &rest, now, cues->shake[i] + 5, 0.5f, 26, 0.3f);
    }
    Ring(mesh, view, &rest, now, end, cues->out >= 0 ? 2.6f : 1.9f, 44, 0.65f);

    if (open >= 0) {
        float glow = Span((float)now, (float)(open - 4), (float)(open + 3))
                   * (1.0f - Span((float)now, (float)(shut - 4), (float)(shut + 12)));

        // It breathes by a pixel
        if (glow > 0.0f)
            Glow(mesh, view, ball->at, 0.4f * glow + (now / 12 % 2 ? PC_THROW_PIXEL : 0.0f), true, 0.0f);
        if (now > open + 4)
            Stream(mesh, view, pixels, ball, now, open + 10, -1);
    }

    // It lands, bounces twice, and stirs a little at each shake
    if (cues->land >= 0) {
        Dust(mesh, view, &rest, now, cues->land, 26, 0.34f, 30);
        Dust(mesh, view, &rest, now, cues->land + 21, 12, 0.2f, 22);
        Dust(mesh, view, &rest, now, cues->land + 36, 6, 0.12f, 16);
    }
    for (int i = 0; i < PC_THROW_SHAKES; i++) {
        if (cues->shake[i] >= 0) {
            Dust(mesh, view, &rest, now, cues->shake[i] + 5, 16, 0.18f, 20);
            Dust(mesh, view, &rest, now, cues->shake[i] + 19, 10, 0.14f, 18);
        }
    }

    if (cues->out >= 0 && now >= cues->out) {
        int after = now - cues->out;

        // The light is behind the stream
        Burst(mesh, view, ball, after);
        if (after > 0 && after < PC_THROW_FORMED + 8)
            Stream(mesh, view, pixels, ball, now, 0, after);
    } else if (cues->caught >= 0 && now >= cues->caught) {
        Caught(mesh, view, ball, now - cues->caught);
    }
}
