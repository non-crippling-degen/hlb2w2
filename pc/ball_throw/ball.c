// The ball's body (see ball_throw.h), drawn as a sprite is: a picture of square pixels that faces the view. What each
// pixel shows is looked up on a ball of two halves, held the way the pose says, so that belt, button and markings turn
// with it. The turning goes by small steps: enough of them to roll like a solid ball, and each held long enough that the
// pixels at the edges do not crawl.
#include "ball_throw.h"
#include <math.h>

#define RADIANS 0.017453293f
// A pixel, in radii
#define PIXEL (2.0f / PC_THROW_BALL_PIXELS)

// The picture's half width in pixels: of a closed ball, and of an open one, whose lid reaches 2 radii past its hinge
enum { CLOSED = PC_THROW_BALL_PIXELS / 2, OPEN = 3 * CLOSED };

// A colour in the light and in the shade; the darkest tone is made from the second
typedef struct {
    u32 lit, shade;
} Paint;

typedef enum { TOP, MARK, EXTRA, BOTTOM, BELT, BUTTON, PARTS, RIM = PARTS } Part;

#define WHITE { 0xF4F2FC, 0xD2CCE8 }
#define BLACK { 0x4A4C58, 0x3A3C48 }
#define FACE { 0xFFFFFF, 0xC2BED8 }
#define UNUSED { 0, 0 }

// By the game's ball number, less one: the upper half, its marking and what else is on it, the lower half, the belt
// with the button's edge, and the button with the ring drawn on it. A plain one's marking is on no picture: it is only what
// PcThrowBall_Colors tells.
static const Paint KINDS[][PARTS] = {
    { { 0xB03CF2, 0x7831CD }, { 0xF02CC4, 0xB40494 }, { 0xFFFFFF, 0xDECDF6 }, WHITE, BLACK, FACE },          // Master
    { { 0x6C7488, 0x4C5468 }, { 0xFFD539, 0xD5A418 }, UNUSED, WHITE, BLACK, FACE },                          // Ultra
    { { 0x3994FF, 0x3158D5 }, { 0xF04444, 0xB42C38 }, UNUSED, WHITE, BLACK, FACE },                          // Great
    { { 0xF4503C, 0xC03440 }, { 0xFFA078, 0xDE6A50 }, UNUSED, WHITE, BLACK, FACE },                          // Poke
    { { 0x4A9C62, 0x2C7048 }, { 0xD2C050, 0x9C8824 }, { 0x7A6414, 0x584A10 }, WHITE, BLACK, FACE },          // Safari
    { { 0x4AB8CA, 0x34849C }, { 0x464852, 0x34363E }, UNUSED, WHITE, BLACK, FACE },                          // Net
    { { 0x84C8FF, 0x5AA0F4 }, { 0xF8F6FF, 0xD4C8F0 }, UNUSED, { 0x5AA4FF, 0x2C74D8 }, BLACK, FACE },         // Dive
    { { 0x7BC539, 0x589038 }, { 0xEEEA90, 0xB4B050 }, UNUSED, WHITE, BLACK, FACE },                          // Nest
    { { 0xFF7E34, 0xD85034 }, { 0xF8EE3C, 0xD2C030 }, { 0x7C7C8C, 0x5C5C70 }, WHITE, BLACK, FACE },          // Repeat
    { WHITE, { 0xFF7E34, 0xD04C34 }, { 0x7C7C88, 0x585A68 }, WHITE, BLACK, FACE },                           // Timer
    { { 0x646470, 0x444650 }, { 0xF2B83C, 0xC08428 }, { 0xF6F2FF, 0xC4BCDC }, { 0x5A5A66, 0x40424C },
      { 0xD85038, 0xA03C34 }, { 0xFFEE60, 0xE4B040 } },                                                      // Luxury
    { { 0xFFFFFF, 0xDED6F4 }, { 0xE0563C, 0xA84638 }, UNUSED, { 0xFFFFFF, 0xDED6F4 }, { 0xE0563C, 0xA84638 },
      FACE },                                                                                                // Premier
    { { 0x54565E, 0x3E4048 }, { 0x44B444, 0x2E8436 }, { 0x90FA54, 0x5CCC3C }, { 0x54565E, 0x3E4048 },
      { 0xE84C10, 0xB42808 }, { 0xFF8C30, 0xE05C14 } },                                                      // Dusk
    { { 0xFF6CD4, 0xDC48B4 }, { 0xFFF4D6, 0xFFC8A8 }, UNUSED, { 0xFF6CD4, 0xDC48B4 }, { 0x6A94D8, 0x4A74BC },
      { 0xB8CCF4, 0x8CA4E0 } },                                                                              // Heal
    { { 0x6CB8FF, 0x2C88D4 }, { 0xFFF81C, 0xD8C024 }, UNUSED, { 0xF0E028, 0xC4AC24 }, BLACK, FACE },         // Quick
    { { 0xFF4434, 0xCC3424 }, { 0xFF9C94, 0xE46058 }, UNUSED, { 0xFF4434, 0xCC3424 }, { 0x54444C, 0x40343C },
      { 0xFF5444, 0xDC3C2C } },                                                                              // Cherish
    { { 0xF28C40, 0xC86828 }, { 0xFFDC40, 0xDCB030 }, UNUSED, WHITE, BLACK, FACE },                          // Fast
    { { 0xF0C098, 0xDC945C }, { 0xE84838, 0xB83430 }, { 0x7C6A62, 0x5A4C48 }, WHITE, BLACK, FACE },          // Level
    { { 0x4AB4E0, 0x2890C8 }, { 0xE85868, 0xB84458 }, { 0xFFC850, 0xE0A040 }, WHITE, BLACK, FACE },          // Lure
    { { 0x98A8B8, 0x74849A }, { 0x4C7CE8, 0x3458AC }, UNUSED, WHITE, BLACK, FACE },                          // Heavy
    { { 0xE07CB4, 0xBC5898 }, { 0xFFD0EC, 0xF4A4D0 }, UNUSED, WHITE, BLACK, FACE },                          // Love
    { { 0x8CC83A, 0x6CA034 }, { 0xD84C44, 0xA83C38 }, { 0xFFE420, 0xE0C020 }, WHITE, BLACK, FACE },          // Friend
    { { 0x6C7E98, 0x50628C }, { 0xFFD444, 0xD8AC38 }, { 0x4CC8F0, 0x389CCC }, WHITE, BLACK, FACE },          // Moon
    { { 0xFF9439, 0xDE6034 }, { 0xFFFFFF, 0xFFECC0 }, UNUSED, WHITE, BLACK, FACE },                          // Sport
    { { 0xFFB4D8, 0xE698C0 }, { 0xFF5CA4, 0xDC4488 }, UNUSED, { 0x9070D4, 0x6C50A8 }, BLACK, FACE },         // Dream
};
enum { KIND_COUNT = sizeof(KINDS) / sizeof(KINDS[0]), POKE_BALL = 4 };

#define OUTLINE 0x24222Cu

// A number the game has no ball for is a Poke Ball
static unsigned Known(unsigned ball) { return ball < 1 || ball > KIND_COUNT ? POKE_BALL : ball; }

// One half of the ball, and the view as seen from it: right, up and forward, and where the ball's middle is
typedef struct {
    float view[3][3], middle[3];
} Half;

static float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// ---- markings: which part of the ball a point of its surface belongs to. x is to the right, y up, z to the front ----

// How far a point is from the middle of a spot, in radii along the surface
static float Away(const float n[3], float x, float y, float z) {
    float along = (n[0] * x + n[1] * y + n[2] * z) / sqrtf(x * x + y * y + z * z);
    return acosf(fminf(fmaxf(along, -1), 1));
}

// The same for a pair of spots, one on either side
static float AwayBoth(const float n[3], float x, float y, float z) {
    float mirrored[3] = { fabsf(n[0]), n[1], n[2] };
    return Away(mirrored, x, y, z);
}

// A flat thing on the front, its middle so many degrees up from the belt: which of its pixels lies at a place of the
// picture, x to the right and y up. It keeps to the picture's pixels, and to its full size while it is seen nearly from
// the front, or a button would not be round nor a letter whole. False where it is turned away.
static bool Flat(const Half *half, float up, float x, float y, float pixel[2]) {
    float s = sinf(up * RADIANS), c = cosf(up * RADIANS);
    const float middle[3] = { 0, s, c }, axes[2][3] = { { 1, 0, 0 }, { 0, c, -s } };
    float from[2] = { x, y }, seen[2][2];

    if (Dot(half->view[2], middle) > -0.2f)
        return false;
    for (int i = 0; i < 2; i++) {
        from[i] = from[i] / PIXEL - roundf((Dot(half->view[i], middle) - Dot(half->view[i], half->middle)) / PIXEL);
        float right = Dot(half->view[0], axes[i]), above = Dot(half->view[1], axes[i]), size = hypotf(right, above);
        seen[i][0] = right / (size > 0.8f ? size : 1);
        seen[i][1] = above / (size > 0.8f ? size : 1);
    }
    float area = seen[0][0] * seen[1][1] - seen[0][1] * seen[1][0];
    pixel[0] = (from[0] * seen[1][1] - from[1] * seen[1][0]) / area;
    pixel[1] = (from[1] * seen[0][0] - from[0] * seen[0][1]) / area;
    return true;
}

typedef struct {
    float up;
    int width, height;
    const char *rows[10];
} Drawing;

static const Drawing LETTER_M = { 32, 8, 6, {
    "#######.",
    "########",
    "##.##.##",
    "##.##.##",
    "##.##.##",
    "##.##.##",
} };
static const Drawing LETTER_S = { 38, 8, 10, {
    ".######.",
    "########",
    "##......",
    "##......",
    "#######.",
    ".#######",
    "......##",
    "......##",
    "########",
    ".######.",
} };
static const Drawing HEART = { 38, 12, 10, {
    "..###..###..",
    ".##########.",
    "############",
    "############",
    "############",
    ".##########.",
    "..########..",
    "...######...",
    "....####....",
    ".....##.....",
} };
static const Drawing CRESCENT = { 40, 12, 8, {
    "...####.....",
    "..####......",
    ".####.......",
    ".###........",
    ".###........",
    ".####......#",
    "..####...###",
    "...#######..",
} };
static const Drawing BOLTS = { 34, 20, 10, {
    "......###..###......",
    ".....###....###.....",
    "....###......###....",
    "...######..######...",
    "..######....######..",
    "....###......###....",
    "...###........###...",
    "..###..........###..",
    ".###............###.",
    ".##..............##.",
} };

static bool Drawn(const Drawing *drawing, const Half *half, float x, float y) {
    float pixel[2];

    if (!Flat(half, drawing->up, x, y, pixel))
        return false;
    int column = (int)floorf(pixel[0] + drawing->width / 2);
    int row = (int)floorf(drawing->height / 2 - pixel[1]);
    return column >= 0 && column < drawing->width && row >= 0 && row < drawing->height &&
           drawing->rows[row][column] == '#';
}

// The net's knots lie furthest from the middles of its holes: a ring of six and one on top
static bool OnNet(const float n[3]) {
    float nearest = 9, second = 9;

    for (int i = 0; i < 7; i++) {
        float around = i * 60 * RADIANS;
        float away = i == 6 ? Away(n, 0, 1, 0) : Away(n, sinf(around), 0.62f, cosf(around));
        if (away < nearest) {
            second = nearest;
            nearest = away;
        } else {
            second = fminf(second, away);
        }
    }
    return second - nearest < 0.2f;
}

// right and above: where in the picture the point is seen
static Part Upper(unsigned ball, const float n[3], const Half *half, float right, float above) {
    float x = n[0], y = n[1], z = n[2], side = fabsf(x), away;

    switch (ball) {
    case 1: // Master
        if (AwayBoth(n, 0.72f, 0.55f, 0.43f) < 0.5f)
            return MARK;
        return Drawn(&LETTER_M, half, right, above) ? EXTRA : TOP;
    case 2: // Ultra
        return fabsf(side - 0.52f) < 0.14f || (side < 0.52f && z > 0.12f && z < 0.6f && y > 0.6f) ? MARK : TOP;
    case 3: // Great
        return side > 0.32f + 0.26f * y && y > 0.27f && fabsf(z) > 0.12f ? MARK : TOP;
    case 5: { // Safari
        float blotch = sinf(6.1f * x + 2.7f * y + 0.6f) + sinf(7.3f * y - 3.7f * x + 1.1f) + sinf(6.1f * z + 4.3f * x);
        return blotch > 0.75f ? MARK : blotch < -0.95f ? EXTRA : TOP;
    }
    case 6: // Net
        return OnNet(n) ? MARK : TOP;
    case 7: // Dive
        return y > 0.52f - 0.14f * cosf(4 * atan2f(x, z)) && Away(n, 0, 0.93f, 0.36f) > 0.16f ? MARK : TOP;
    case 8: // Nest
        away = Away(n, 0, 0.9f, 0.42f);
        return (away > 0.42f && away < 0.62f) || (away > 0.94f && away < 1.1f) ? MARK : TOP;
    case 9: // Repeat
        away = fminf(fminf(Away(n, 0, 0.6f, 0.8f), Away(n, 0, 1, -0.12f)), Away(n, 0, 0.45f, -0.9f));
        return away < 0.2f ? EXTRA : away < 0.42f || (side < 0.32f && y < 0.4f) ? MARK : TOP;
    case 10: // Timer
        if (side > 0.76f || (side < 0.15f && y > 0.5f))
            return MARK;
        return y > 0.62f ? EXTRA : TOP;
    case 11: // Luxury
        return y > 0.7f && y < 0.86f ? MARK : y < 0.19f ? EXTRA : y > 0.61f && y <= 0.7f ? BELT : TOP;
    case 13: // Dusk
        away = Away(n, 0, 0, 1);
        if (away > 0.42f && away < 0.64f)
            return EXTRA;
        return AwayBoth(n, 0.86f, 0.42f, 0.3f) < 0.42f || Away(n, 0, 0.93f, 0.36f) < 0.3f ? MARK : TOP;
    case 14: // Heal
        return side > 0.2f && fabsf(side + 0.8f * y - 0.86f) < 0.17f ? MARK : TOP;
    case 15: // Quick
        away = side - 0.62f * (y - 0.3f);
        return away > 0 && away < 0.42f ? MARK : TOP;
    case 17: // Fast
        return side > 0.84f || Drawn(&BOLTS, half, right, above) ? MARK : TOP;
    case 18: // Level
        away = y - 0.75f * fminf(side, 0.42f);
        return away > 0.58f ? EXTRA : away > 0.3f && side < 0.62f ? MARK : away > 0.44f ? EXTRA : TOP;
    case 19: // Lure
        if (Away(n, 0, 0.7f, 0.72f) > 0.5f)
            return TOP;
        return y > 0.36f && y < 0.62f && (side < 0.09f || fabsf(side - 0.27f) < 0.05f) ? EXTRA : MARK;
    case 20: // Heavy
        away = fminf(AwayBoth(n, 0.4f, 0.4f, 0.82f), AwayBoth(n, 0.4f, 0.4f, -0.82f));
        return away < 0.22f || AwayBoth(n, 0.86f, 0.5f, 0.12f) < 0.34f ? MARK : TOP;
    case 21: // Love
        return Drawn(&HEART, half, right, above) ? MARK : TOP;
    case 22: // Friend
        if (Away(n, 0, 0.72f, 0.7f) < 0.17f)
            return EXTRA;
        away = fminf(AwayBoth(n, 0.42f, 0.55f, 0.75f), AwayBoth(n, 0.72f, 0.24f, 0.6f));
        return away < 0.15f || Away(n, 0, 0.55f, -0.8f) < 0.3f ? MARK : TOP;
    case 23: // Moon
        if (Drawn(&CRESCENT, half, right, above))
            return MARK;
        return y < 0.42f - 0.5f * x && z > -0.4f && x < 0.3f ? EXTRA : TOP;
    case 24: // Sport
        return Drawn(&LETTER_S, half, right, above) ? MARK : TOP;
    case 25: // Dream
        return Away(n, 0, 0.93f, 0.36f) < 0.42f ? MARK : TOP;
    default:
        return TOP;
    }
}

static Part Lower(unsigned ball, const float n[3], const Half *half, float right, float above) {
    float up[3] = { n[0], -n[1], n[2] };

    switch (ball) {
    case 7: // Dive
        return n[1] < -0.45f + 0.12f * cosf(4 * atan2f(n[0], n[2])) ? BOTTOM : TOP;
    case 10: // Timer
        return fabsf(n[0]) > 0.76f ? MARK : BOTTOM;
    case 11: // Luxury
        return n[1] > -0.19f ? EXTRA : BOTTOM;
    case 13: // Dusk
    case 14: // Heal
        return Upper(ball, up, half, right, above);
    case 15: // Quick
        return AwayBoth(n, 0.8f, -0.45f, 0.4f) < 0.3f ? TOP : BOTTOM;
    case 17: // Fast
        return fabsf(n[0]) > 0.84f ? MARK : BOTTOM;
    case 25: // Dream
        return AwayBoth(n, 0.62f, -0.5f, 0.6f) < 0.28f ? TOP : BOTTOM;
    default:
        return BOTTOM;
    }
}

static Part PartAt(unsigned ball, bool upper, const float n[3], const Half *half, float right, float above) {
    float pixel[2];

    if (n[2] > 0 && Flat(half, 0, right, above, pixel)) {
        float away = hypotf(pixel[0], pixel[1]);
        if (away < 4.3f)
            return away > 2 && away < 3.2f ? RIM : BUTTON;
        if (away < 5.5f)
            return BELT;
    }
    // A Cherish Ball's belt is two lines
    if (ball == 16 ? fabsf(fabsf(n[1]) - 0.14f) < 0.05f : fabsf(n[1]) < 0.1f)
        return BELT;
    return upper ? Upper(ball, n, half, right, above) : Lower(ball, n, half, right, above);
}

// ---- the picture ---------------------------------------------------------------------------------------------------

static float Snap(float x, float step) { return roundf(x / step) * step; }

// Turns a vector in the plane of two of its axes
static void Turn(float v[3], int a, int b, float degrees) {
    float s = sinf(degrees * RADIANS), c = cosf(degrees * RADIANS), x = v[a];

    v[a] = x * c - v[b] * s;
    v[b] = x * s + v[b] * c;
}

// Like a sprite it is seen from the same side wherever the view is, a little from above: were it to follow a view that goes
// round it, a ball at rest would turn by a step for no reason to be seen
static void Hold(const PcThrowBall *pose, float open, Half *lower, Half *upper) {
    enum { FROM_ABOVE = 12 };

    for (int i = 0; i < 3; i++) {
        float *axis = lower->view[i];
        for (int j = 0; j < 3; j++)
            axis[j] = i != j ? 0 : i == 2 ? -1 : 1;
        Turn(axis, 1, 2, -FROM_ABOVE);
        // From the battle to the ball: what the lean and then the spin have done is undone. A positive lean tips the
        // top to the right.
        Turn(axis, 0, 1, Snap(pose->lean, 4));
        Turn(axis, 1, 2, -Snap(pose->spin, 10));
        for (int j = 0; j < 3; j++)
            upper->view[i][j] = axis[j];
        // And to the lid, whose front goes up
        Turn(upper->view[i], 1, 2, open);
        lower->middle[i] = 0;
    }
    // The lid's hinge is at the back of the belt
    float middle[3] = { 0, 0, 1 };
    Turn(middle, 1, 2, open);
    for (int i = 0; i < 3; i++)
        upper->middle[i] = middle[i] - (i == 2);
}

static u32 Mixed(u32 from, u32 to, float k) {
    u32 color = 0;

    for (int shift = 0; shift < 24; shift += 8) {
        float a = (float)(from >> shift & 255), b = (float)(to >> shift & 255);
        color |= (u32)(a + (b - a) * k + 0.5f) << shift;
    }
    return color;
}

// A surface that faces to the right, up and toward the view by so much
static u32 Shaded(const Paint *paint, float right, float up, float toward) {
    float light = -0.5f * right + 0.6f * up + 0.62f * toward;
    return light > 0.3f ? paint->lit : light > -0.12f ? paint->shade : Mixed(paint->shade, 0x181430, 0.3f);
}

// The colour a ray through the picture finds on one half, x to the right and y up from the ball's middle. False where
// it passes by; or else how far along the ray it is.
static bool Look(const PcThrowBall *pose, unsigned ball, int glow, bool upper, const Half *half, float x, float y,
                 float *depth, u32 *color) {
    const Paint *paints = KINDS[ball - 1];
    const float *forward = half->view[2];
    float from[3], n[3];

    for (int i = 0; i < 3; i++)
        from[i] = half->middle[i] + half->view[0][i] * x + half->view[1][i] * y;
    float along = Dot(from, forward), inside = along * along - Dot(from, from) + 1;
    if (inside < 0)
        return false;
    *depth = -along - sqrtf(inside);
    for (int i = 0; i < 3; i++)
        n[i] = from[i] + forward[i] * *depth;

    if (upper ? n[1] < 0 : n[1] >= 0) {
        // Not the shell: the ray may still come in by the open side
        *depth = -from[1] / forward[1];
        float across = hypotf(from[0] + forward[0] * *depth, from[2] + forward[2] * *depth);
        if (across >= 1)
            return false;
        // It is dark inside but for the light there
        static const u32 INSIDES[4][2] = { { 0x3A2830, 0x5C3430 }, { 0xE07828, 0xFFB848 }, { 0xFFC850, 0xFFF0A8 } };
        *color = across > 0.84f ? paints[upper ? TOP : BOTTOM].lit : INSIDES[glow][across < 0.62f];
        return true;
    }

    float right = Dot(half->view[0], n), up = Dot(half->view[1], n);
    Part part = PartAt(ball, upper, n, half, x, y);
    if (part >= BUTTON) {
        // It has no shade, and red it shines of itself
        *color = pose->button > 0.75f ? 0xFF3028 : pose->button > 0.25f ? 0xF08880 :
                 part == RIM ? paints[BUTTON].shade : paints[BUTTON].lit;
        return true;
    }
    *color = Shaded(&paints[part], right, up, -Dot(forward, n));
    // The highlight: a square of nine pixels, and a lighter edge along each of its sides
    right = fabsf(right / PIXEL + 7.5f);
    up = fabsf(up / PIXEL - 7.5f);
    if (right < 1.6f && up < 1.6f)
        *color = 0xFFFFFF;
    else if (right < 2.6f && up < 2.6f && (right < 1.6f || up < 1.6f))
        *color = Mixed(*color, 0xFFFFFF, 0.45f);
    return true;
}

// A run of equal pixels, from one column to before another
static void Run(const float middle[3], const PcThrowView *view, int from, int to, int row, u32 color,
                PcThrowMesh *mesh) {
    static const int CORNERS[6][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } };

    if (mesh->count + 6 > PC_THROW_VERTICES)
        return;
    for (int i = 0; i < 6; i++) {
        PcThrowVertex *vertex = &mesh->vertices[mesh->count++];
        float x = (CORNERS[i][0] ? to : from) * PC_THROW_PIXEL;
        // Rows overlap by next to nothing, so that nothing shows between them
        float y = (CORNERS[i][1] ? row + 1 : row - 0.02f) * PC_THROW_PIXEL;
        for (int j = 0; j < 3; j++) {
            vertex->at[j] = middle[j] + view->right[j] * x + view->up[j] * y;
            vertex->color[j] = (float)(color >> (16 - 8 * j) & 255) / 255;
        }
        vertex->color[3] = 1;
    }
}

void PcThrowBall_Build(const PcThrowBall *pose, unsigned ball, const PcThrowView *view, PcThrowMesh *mesh) {
    // The colours leave the top byte free: it says that there is something at all
    enum { SOMETHING = 1 << 24 };
    // With an empty edge all round
    static u32 picture[2 * OPEN + 2][2 * OPEN + 2];
    float open = Snap(pose->open, 8), middle[3];
    int half = open > 0 ? OPEN : CLOSED;
    // Three steps to white
    int glow = (int)roundf(pose->glow * 3);
    Half lower, upper;

    ball = Known(ball);
    Hold(pose, open, &lower, &upper);
    for (int row = 0; row < 2 * half + 2; row++) {
        for (int column = 0; column < 2 * half + 2; column++) {
            float x = (column - half - 0.5f) * PIXEL, y = (row - half - 0.5f) * PIXEL, depth, behind;
            u32 color, other;
            bool found = Look(pose, ball, glow, false, &lower, x, y, &depth, &color);
            if (Look(pose, ball, glow, true, &upper, x, y, &behind, &other) && (!found || behind < depth)) {
                found = true;
                color = other;
            }
            picture[row][column] = found ? color | SOMETHING : 0;
        }
    }

    for (int i = 0; i < 3; i++)
        middle[i] = pose->at[i] - view->forward[i] * PC_THROW_RADIUS * 0.25f;
    for (int row = 1; row <= 2 * half; row++) {
        u32 last = 0;
        int start = 0;
        for (int column = 1; column <= 2 * half + 1; column++) {
            u32 color = picture[row][column];
            if (color && !(picture[row][column - 1] && picture[row][column + 1] && picture[row - 1][column] &&
                           picture[row + 1][column]))
                color = glow == 3 ? 0xFFFFFF | SOMETHING : OUTLINE | SOMETHING;
            else if (color)
                color = Mixed(color, 0xFFFFFF, glow / 3.0f) | SOMETHING;
            if (color == last)
                continue;
            if (last)
                Run(middle, view, start - half - 1, column - half - 1, row - half - 1, last, mesh);
            last = color;
            start = column;
        }
    }
}

void PcThrowBall_Colors(unsigned ball, float top[3], float mark[3]) {
    const Paint *paints = KINDS[Known(ball) - 1];

    for (int i = 0; i < 3; i++) {
        top[i] = (float)(paints[TOP].lit >> (16 - 8 * i) & 255) / 255;
        mark[i] = (float)(paints[MARK].lit >> (16 - 8 * i) & 255) / 255;
    }
}
