// The ball's body (see ball_throw.h): two half shells with a belt and a button, and a warm inside that shows when the
// upper half turns back. draw.c draws both sides of a triangle, so the inside is one dome in each half, a little smaller
// than its shell, which hides it from outside.
#include "ball_throw.h"
#include <math.h>

#define RADIANS 0.017453293f
enum { SEGMENTS = 20, RINGS = 6, BUTTON_SEGMENTS = 16 };

// How far up each ring of a half reaches, in degrees from the belt. The first ring is the belt itself.
static const float LATITUDES[RINGS + 1] = { 0.0f, 4.9f, 21.9f, 38.9f, 55.9f, 72.9f, 90.0f };

typedef struct {
    u8 r, g, b;
} Color;

typedef enum { PLAIN, SIDES, LETTER_H, SPOTS, NET, WAVE, BANDS, BAND, STRIPES, CROSS, CRESCENT } Marking;

typedef struct {
    Color top, bottom, belt, mark;
    Marking marking;
} Kind;

#define WHITE { 242, 242, 246 }
#define BLACK { 28, 28, 34 }
#define RED { 226, 40, 44 }

// By the game's ball number, less one
static const Kind KINDS[] = {
    { { 112, 60, 168 }, WHITE, BLACK, { 236, 108, 180 }, SPOTS },                 // Master
    { { 46, 46, 52 }, WHITE, BLACK, { 250, 206, 40 }, LETTER_H },                 // Ultra
    { { 44, 108, 210 }, WHITE, BLACK, RED, SIDES },                               // Great
    { RED, WHITE, BLACK, RED, PLAIN },                                            // Poke
    { { 92, 142, 62 }, WHITE, BLACK, { 190, 166, 98 }, SPOTS },                   // Safari
    { { 36, 150, 170 }, WHITE, BLACK, { 24, 40, 56 }, NET },                      // Net
    { { 40, 110, 200 }, WHITE, BLACK, { 140, 214, 240 }, WAVE },                  // Dive
    { { 98, 170, 66 }, WHITE, BLACK, { 232, 214, 90 }, BANDS },                   // Nest
    { RED, WHITE, BLACK, { 250, 206, 40 }, SIDES },                               // Repeat
    { WHITE, WHITE, BLACK, { 214, 52, 40 }, STRIPES },                            // Timer
    { { 36, 34, 40 }, { 36, 34, 40 }, { 214, 172, 60 }, { 204, 48, 44 }, BAND },  // Luxury
    { WHITE, WHITE, RED, WHITE, PLAIN },                                          // Premier
    { { 40, 50, 44 }, { 44, 46, 52 }, { 224, 112, 36 }, { 72, 176, 76 }, SPOTS }, // Dusk
    { { 236, 112, 168 }, WHITE, { 90, 170, 220 }, { 252, 222, 100 }, BAND },      // Heal
    { { 52, 120, 214 }, WHITE, BLACK, { 250, 210, 44 }, CROSS },                  // Quick
    { { 196, 28, 36 }, { 196, 28, 36 }, BLACK, { 196, 28, 36 }, PLAIN },          // Cherish
    { { 232, 116, 40 }, WHITE, BLACK, { 250, 214, 60 }, CROSS },                  // Fast
    { { 240, 196, 44 }, WHITE, BLACK, { 204, 60, 36 }, SIDES },                   // Level
    { { 56, 134, 214 }, WHITE, BLACK, RED, STRIPES },                             // Lure
    { { 138, 144, 158 }, WHITE, BLACK, { 56, 88, 170 }, SPOTS },                  // Heavy
    { { 240, 120, 160 }, WHITE, BLACK, { 252, 208, 220 }, SPOTS },                // Love
    { { 88, 174, 74 }, WHITE, BLACK, RED, SPOTS },                                // Friend
    { { 40, 62, 120 }, WHITE, BLACK, { 250, 216, 72 }, CRESCENT },                // Moon
    { { 232, 100, 36 }, WHITE, BLACK, WHITE, LETTER_H },                          // Sport
    { { 232, 140, 196 }, WHITE, BLACK, { 164, 116, 204 }, WAVE },                 // Dream
};

// Whether the facet of the upper half that faces n carries the kind's marking
static bool Marked(Marking marking, const float n[3], int ring, int segment) {
    switch (marking) {
    case SIDES:
        return fabsf(n[0]) > 0.6f && ring >= 2 && ring <= 3;
    case LETTER_H:
        return fabsf(fabsf(n[0]) - 0.55f) < 0.17f || (fabsf(n[2]) < 0.2f && fabsf(n[0]) < 0.55f);
    case SPOTS:
        return fabsf(n[0]) * 0.65f + n[1] * 0.6f + n[2] * 0.47f > 0.91f;
    case NET:
        return segment % 4 == 0 || ring == 3;
    case WAVE:
        return ring == 2 + segment / 2 % 2;
    case BANDS:
        return ring == 2 || ring == 4;
    case BAND:
        return ring == 2;
    case STRIPES:
        return segment % 4 < 2 && ring < 5;
    case CROSS:
        return fabsf(fabsf(n[0]) - fabsf(n[2])) < 0.2f;
    case CRESCENT:
        return n[2] > 0.0f && hypotf(n[0], n[1] - 0.7f) < 0.5f && hypotf(n[0] - 0.22f, n[1] - 0.78f) > 0.36f;
    default:
        return false;
    }
}

// Turns a point or a direction of the ball to how the ball is held: end over end, then to the side
static void Turn(const PcThrowBall *pose, float v[3]) {
    float s = sinf(pose->spin * RADIANS), c = cosf(pose->spin * RADIANS);
    float y = v[1] * c - v[2] * s, z = v[1] * s + v[2] * c;
    // A positive lean tips the top to the right
    s = sinf(-pose->lean * RADIANS);
    c = cosf(-pose->lean * RADIANS);
    float x = v[0] * c - y * s;
    v[1] = v[0] * s + y * c;
    v[0] = x;
    v[2] = z;
}

// Four corners, going round, of the upper or the lower half, in units of the radius
static void Quad(const PcThrowBall *pose, bool upper, float corners[4][3], const float color[3], PcThrowMesh *mesh) {
    static const int ORDER[6] = { 0, 1, 2, 0, 2, 3 };
    float open = upper ? pose->open * RADIANS : 0.0f;
    float s = sinf(open), c = cosf(open);

    for (int i = 0; i < 6 && mesh->count < PC_THROW_VERTICES; i++) {
        const float *corner = corners[ORDER[i]];
        PcThrowVertex *vertex = &mesh->vertices[mesh->count++];
        // The lid turns on its hinge at the back of the belt, its front going up
        float z = corner[2] + 1.0f;
        float point[3] = { corner[0], corner[1] * c + z * s, z * c - corner[1] * s - 1.0f };

        Turn(pose, point);
        for (int j = 0; j < 3; j++) {
            vertex->at[j] = pose->at[j] + point[j] * PC_THROW_RADIUS;
            vertex->color[j] = fminf(color[j] + (1.0f - color[j]) * pose->glow * 0.9f, 1.0f);
        }
        vertex->color[3] = 1.0f;
    }
}

// The colour of a surface facing n (of the ball, any length): a few hard steps of light from up, right and front
static void Shade(const PcThrowBall *pose, bool upper, const float n[3], Color base, float color[3]) {
    float open = upper ? pose->open * RADIANS : 0.0f;
    float facing[3] = { n[0], n[1] * cosf(open) + n[2] * sinf(open), n[2] * cosf(open) - n[1] * sinf(open) };

    Turn(pose, facing);
    float length = sqrtf(facing[0] * facing[0] + facing[1] * facing[1] + facing[2] * facing[2]);
    float toward = (facing[0] * 0.35f + facing[1] * 0.8f + facing[2] * 0.5f) / length;
    float lit = toward > 0.55f ? 1.08f : toward > 0.05f ? 0.92f : toward > -0.35f ? 0.7f : 0.55f;
    float highlight = toward > 0.95f && n[1] > 0.0f ? 0.6f : 0.0f;
    u8 channels[3] = { base.r, base.g, base.b };

    for (int j = 0; j < 3; j++) {
        float value = channels[j] / 255.0f;
        color[j] = fminf((value + (1.0f - value) * highlight) * lit, 1.0f);
    }
}

static void Direction(float latitude, float around, float radius, float point[3]) {
    point[0] = radius * cosf(latitude * RADIANS) * sinf(around * RADIANS);
    point[1] = radius * sinf(latitude * RADIANS);
    point[2] = radius * cosf(latitude * RADIANS) * cosf(around * RADIANS);
}

static void Half(const PcThrowBall *pose, const Kind *kind, bool upper, PcThrowMesh *mesh) {
    for (int ring = 0; ring < RINGS; ring++) {
        for (int segment = 0; segment < SEGMENTS; segment++) {
            float low = upper ? LATITUDES[ring] : -LATITUDES[ring + 1];
            float high = upper ? LATITUDES[ring + 1] : -LATITUDES[ring];
            float from = segment * 360.0f / SEGMENTS, to = (segment + 1) * 360.0f / SEGMENTS;
            float corners[4][3], n[3], color[3];

            Direction(low, from, 1.0f, corners[0]);
            Direction(low, to, 1.0f, corners[1]);
            Direction(high, to, 1.0f, corners[2]);
            Direction(high, from, 1.0f, corners[3]);
            Direction((low + high) * 0.5f, (from + to) * 0.5f, 1.0f, n);

            Color base = upper ? kind->top : kind->bottom;
            if (ring == 0) {
                base = kind->belt;
            } else if (upper && Marked(kind->marking, n, ring, segment)) {
                base = kind->mark;
            }
            Shade(pose, upper, n, base, color);
            Quad(pose, upper, corners, color, mesh);

            if (pose->open > 0.0f) {
                // The inside's rim meets the shell, and it is brightest in the middle of the bowl
                for (int i = 0; i < 4; i++) {
                    float inward = (ring == 0 && (upper ? i < 2 : i >= 2)) ? 1.0f : 0.94f;
                    for (int j = 0; j < 3; j++) {
                        corners[i][j] *= inward;
                    }
                }
                float deep = (float)ring / (RINGS - 1);
                float inside[3] = { 0.9f + 0.1f * deep, 0.74f + 0.23f * deep, 0.45f + 0.4f * deep };
                Quad(pose, upper, corners, inside, mesh);
            }
        }
    }
}

// The button, raised a hair over the shells at the front: its middle, its grey rim and the dark ring round them
static void Button(const PcThrowBall *pose, PcThrowMesh *mesh) {
    // How far each reaches from the front, in degrees
    static const float REACH[4] = { 0.0f, 8.6f, 11.5f, 15.7f };
    const Color colors[3] = {
        { 250, (u8)(250 - 180 * pose->button), (u8)(250 - 190 * pose->button) },
        { 150, 152, 160 },
        BLACK,
    };

    for (int ring = 0; ring < 3; ring++) {
        for (int segment = 0; segment < BUTTON_SEGMENTS; segment++) {
            // The first half of the way round is above the belt and goes with the lid
            bool upper = segment < BUTTON_SEGMENTS / 2;
            float from = segment * 360.0f / BUTTON_SEGMENTS * RADIANS;
            float to = (segment + 1) * 360.0f / BUTTON_SEGMENTS * RADIANS;
            float corners[4][3], color[3];
            float front[3] = { 0.0f, 0.0f, 1.0f };

            for (int i = 0; i < 4; i++) {
                float reach = REACH[ring + (i == 1 || i == 2)] * RADIANS;
                float around = i < 2 ? from : to;
                corners[i][0] = 1.025f * sinf(reach) * cosf(around);
                corners[i][1] = 1.025f * sinf(reach) * sinf(around);
                corners[i][2] = 1.025f * cosf(reach);
            }
            Shade(pose, upper, front, colors[ring], color);
            // A red button shines of itself
            if (ring == 0 && pose->button > 0.0f) {
                color[0] = 1.0f;
                color[1] = colors[0].g / 255.0f;
                color[2] = colors[0].b / 255.0f;
            }
            Quad(pose, upper, corners, color, mesh);
        }
    }
}

void PcThrowBall_Build(const PcThrowBall *pose, unsigned ball, PcThrowMesh *mesh) {
    // A number the game has no ball for is a Poke Ball
    if (ball < 1 || ball > sizeof(KINDS) / sizeof(KINDS[0])) {
        ball = 4;
    }
    const Kind *kind = &KINDS[ball - 1];

    Half(pose, kind, true, mesh);
    Half(pose, kind, false, mesh);
    Button(pose, mesh);
}
