// A Pokémon sent out of its ball (see ball_throw.h): the ball's way through the air and back, the burst as it opens, and
// the Pokémon's pixels that come out of it and stack up into its shape. All of it is squares of a few flat colours that
// end by getting smaller in steps, or by not being there: nothing fades.
#include "ball_throw.h"
#include "deploy.h"
#include <math.h>
#include <string.h>

#define TURN 6.2831853f

// How long the ball is in the air. The script opens it a few ticks later at the soonest: until then it hangs there.
enum { FLIGHT = 44, FOE_FLIGHT = 22 };
// From the opening on: the shape's first row stands and its last one, how long a pixel is on its way there, the lid is
// shut again, and the ball is gone
enum { FIRST_ROW = 14, LAST_ROW = PC_SEND_FORMED - 5, ON_ITS_WAY = 8, SHUT = PC_SEND_FORMED + 3, GONE = SHUT + 16 };
// Only so many of the Pokémon's pixels are seen on their way, or they would be a cloud rather than squares
enum { SEEN = 3 };

static const float kWhite[3] = { 1.0f, 1.0f, 1.0f };
static const float kCream[3] = { 1.0f, 0.94f, 0.77f };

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

// ---- the ball ------------------------------------------------------------------------------------------------------

// Where the ball is so many ticks after the throw, and how far it has turned
static void Flight(int now, bool foe, const float from[3], const float to[3], float at[3], float *spin) {
    float k = Span((float)now, 0.0f, foe ? FOE_FLIGHT : FLIGHT);
    // It slows as it gets there, for it stops in the air
    float way = 1.0f - powf(1.0f - k, 1.5f);

    for (int i = 0; i < 3; i++)
        at[i] = Mix(from[i], to[i], way);
    // From the player's side it rises by how far it goes, or it would leave the picture where the camera is near
    float rise = foe ? 0.35f : 0.12f * hypotf(hypotf(to[0] - from[0], to[1] - from[1]), to[2] - from[2]);
    at[1] += rise * 4.0f * way * (1.0f - way);
    *spin = (foe ? 720.0f : 1080.0f) * (1.0f - way);
}

float PcSendOut_Size(const PcSendCues *cues) {
    if (cues->open < 0)
        return 1.0f;
    return 1.0f - floorf(Span((float)(cues->now - cues->open), SHUT, GONE) * 5.0f) / 5.0f;
}

void PcSendOut_At(const PcSendCues *cues, const float from[3], const float to[3], PcSendPose *pose) {
    static const float LID[] = { 40.0f, 80.0f, 112.0f }, SHUTTING[] = { 75.0f, 45.0f, 15.0f };
    PcThrowBall *ball = &pose->ball;
    int since = cues->now - cues->open;

    memset(pose, 0, sizeof(*pose));
    ball->shown = true;
    pose->body = 1.0f;
    if (cues->open < 0 || since < 0) {
        int hanging = cues->now - (cues->foe ? FOE_FLIGHT : FLIGHT);

        Flight(cues->now, cues->foe, from, to, ball->at, &ball->spin);
        // What is in it wants out
        if (hanging > 0)
            ball->lean = hanging / 3 % 2 ? 9.0f : -9.0f;
        return;
    }
    memcpy(ball->at, to, sizeof(ball->at));
    if (since < PC_SEND_FORMED) {
        pose->body = 0.0f;
        ball->open = LID[since < 2 ? since : 2];
        return;
    }
    if (since < SHUT) {
        ball->open = SHUTTING[since - PC_SEND_FORMED];
        return;
    }
    // Back the way it came, though it is too small to be seen before it is there
    float k = Span((float)since, SHUT, GONE);
    for (int i = 0; i < 3; i++)
        ball->at[i] = Mix(to[i], from[i], k * 0.45f);
    ball->at[1] += 0.3f * 4.0f * k * (1.0f - k);
    ball->spin = -360.0f * k;
    ball->shown = since < GONE;
}

// ---- the light -----------------------------------------------------------------------------------------------------

typedef struct {
    PcThrowMesh *mesh;
    const PcThrowView *view;
    float colors[3][3]; // the ball's two, and cream
} Canvas;

static Canvas Begin(unsigned ball, const PcThrowView *view, PcThrowMesh *mesh) {
    Canvas canvas = { .mesh = mesh, .view = view };

    PcThrowBall_Colors(ball, canvas.colors[0], canvas.colors[1]);
    memcpy(canvas.colors[2], kCream, sizeof(kCream));
    return canvas;
}

static void Block(PcThrowMesh *mesh, const float middle[3], const float right[3], const float up[3], float width,
                  float height, const float color[3]) {
    static const float CORNERS[6][2] = { { -1, -1 }, { 1, -1 }, { 1, 1 }, { -1, -1 }, { 1, 1 }, { -1, 1 } };

    if (mesh->count + 6 > PC_THROW_VERTICES)
        return;
    for (int i = 0; i < 6; i++) {
        PcThrowVertex *vertex = &mesh->vertices[mesh->count++];
        float x = CORNERS[i][0] * width * 0.5f, y = CORNERS[i][1] * height * 0.5f;

        for (int j = 0; j < 3; j++) {
            vertex->at[j] = middle[j] + right[j] * x + up[j] * y;
            vertex->color[j] = color[j];
        }
        vertex->color[3] = 1.0f;
    }
}

// A square that faces the view, so many of the ball's pixels large, its middle x to the right of at and y above it
static void Dot(const Canvas *canvas, const float at[3], float x, float y, int pixels, const float color[3]) {
    const PcThrowView *view = canvas->view;
    float middle[3], size = (float)pixels * PC_THROW_PIXEL;

    if (pixels <= 0)
        return;
    for (int i = 0; i < 3; i++)
        middle[i] = at[i] + view->right[i] * x + view->up[i] * y;
    Block(canvas->mesh, middle, view->right, view->up, size, size, color);
}

// A length as a whole number of pixels, so that what lies round the ball lies on its grid
static float Snap(float length) { return roundf(length / PC_THROW_PIXEL) * PC_THROW_PIXEL; }

void PcSendOut_Trail(const PcSendCues *cues, const float from[3], const float to[3], unsigned ball,
                     const PcThrowView *view, PcThrowMesh *mesh) {
    enum { LENGTH = 15 };
    const Canvas canvas = Begin(ball, view, mesh);
    int last = cues->foe ? FOE_FLIGHT : FLIGHT;

    for (int age = LENGTH; age > 0; age--) {
        int then = cues->now - age;
        float at[3], spin;

        // None where the ball already hangs, or where it was opened before it got there
        if (then < 0 || then >= last - 4 || (cues->open >= 0 && then >= cues->open))
            continue;
        Flight(then, cues->foe, from, to, at, &spin);
        for (u32 i = 0; i < 2; i++) {
            u32 seed = (u32)then * 2 + i;
            float x = (Random(seed, 1) - 0.5f) * PC_THROW_RADIUS * 1.3f, y = (Random(seed, 2) - 0.5f) * PC_THROW_RADIUS * 1.3f;
            int size = 7 - age * 7 / (LENGTH + 1) - (int)i;

            Dot(&canvas, at, Snap(x), Snap(y), size, canvas.colors[(int)(Random(seed, 3) * 3.0f)]);
        }
    }
}

// What comes out as the lid flies up: rays, a ring of squares, and squares that fall
static void Burst(const Canvas *canvas, const PcThrowBall *ball, int since) {
    enum { RAYS = 12, RING = 24, BITS = 26 };
    float t = (float)since;

    if (since < 16) {
        for (int i = 0; i < RAYS; i++) {
            float angle = TURN * ((float)i + 0.5f) / RAYS, reach = i % 2 ? 0.52f : 0.8f;
            // Its outer end runs ahead and its inner end comes after
            float outer = reach * EaseOut(Span(t, 0.0f, 9.0f)), inner = 0.14f + (reach - 0.12f) * Span(t, 3.0f, 15.0f);

            for (float r = inner; r < outer; r += 4.0f * PC_THROW_PIXEL)
                Dot(canvas, ball->at, Snap(cosf(angle) * r), Snap(sinf(angle) * r),
                    r < outer * 0.6f ? 6 : r < outer * 0.85f ? 4 : 3, canvas->colors[i % 2 ? 1 : 2]);
        }
    }
    if (since > 0 && since < 20) {
        float radius = 0.12f + 0.62f * EaseOut(Span(t, 0.0f, 20.0f));

        for (int i = 0; i < RING; i++) {
            float angle = TURN * (float)i / RING;

            Dot(canvas, ball->at, Snap(cosf(angle) * radius), Snap(sinf(angle) * radius),
                since < 7 ? 7 : since < 12 ? 6 : since < 16 ? 4 : 3, canvas->colors[i % 2]);
        }
    }
    for (u32 i = 0; i < BITS; i++) {
        float life = 16.0f + Random(i, 4) * 14.0f, k = t / life;
        float angle = TURN * ((float)i + Random(i, 5)) / BITS, radius = EaseOut(Clamp(k)) * (0.35f + Random(i, 6) * 0.6f);

        if (k >= 1.0f)
            continue;
        Dot(canvas, ball->at, Snap(cosf(angle) * radius), Snap(sinf(angle) * radius + 0.1f * k - 0.4f * k * k),
            k < 0.35f ? 7 : k < 0.6f ? 6 : k < 0.85f ? 4 : 3, canvas->colors[i % 3]);
    }
}

// How long a pixel of the Pokémon still has to its place, or has been there if it is negative
static int Left(const PcThrowPixel *pixel, u32 i, float low, float high, int since) {
    return FIRST_ROW + (int)((LAST_ROW - FIRST_ROW) * Span(pixel->at[1], low, high) + Random(i, 7) * 3.0f) - since;
}

// The Pokémon's pixels: each comes out of the ball in time to take its place, the lowest first. A row's neighbours of one
// colour are drawn as one block, in the plane they were read from.
static void Shape(const Canvas *canvas, const PcThrowPixels *pixels, const PcThrowBall *ball, int since) {
    static const float kRight[3] = { 1.0f, 0.0f, 0.0f }, kUp[3] = { 0.0f, 1.0f, 0.0f };
    float low = INFINITY, high = -INFINITY;
    float start[2] = { 0 }, end = 0.0f;
    const float *color = NULL;

    for (u32 i = 0; i < pixels->count; i++) {
        low = fminf(low, pixels->pixels[i].at[1]);
        high = fmaxf(high, pixels->pixels[i].at[1]);
    }
    for (u32 i = 0; i <= pixels->count; i++) {
        const PcThrowPixel *pixel = i < pixels->count ? &pixels->pixels[i] : NULL;
        const float *stands = NULL;

        if (pixel) {
            int there = -Left(pixel, i, low, high, since);

            if (there >= 0)
                stands = there < 2 ? canvas->colors[0] : there < 4 ? canvas->colors[2] : pixel->color;
        }
        // The block so far ends where the next pixel is not beside it in the same colour
        if (color && (!stands || memcmp(stands, color, sizeof(float[3])) || pixel->at[1] != start[1] ||
                      pixel->at[0] - end > pixels->size * 1.5f || pixel->at[0] < end)) {
            const float middle[3] = { (start[0] + end) * 0.5f, start[1], 0.0f };

            Block(canvas->mesh, middle, kRight, kUp, end - start[0] + pixels->size * 1.02f, pixels->size * 1.02f, color);
            color = NULL;
        }
        if (stands) {
            if (!color)
                memcpy(start, pixel->at, sizeof(start));
            color = stands;
            end = pixel->at[0];
        }
    }
    for (u32 i = 0; i < pixels->count; i += SEEN) {
        const PcThrowPixel *pixel = &pixels->pixels[i];
        int left = Left(pixel, i, low, high, since);
        float k, p[3], bend;

        if (left <= 0 || left > ON_ITS_WAY)
            continue;
        k = 1.0f - (float)left / (ON_ITS_WAY + 1);
        bend = (Random(i, 8) - 0.5f) * 1.1f * k * (1.0f - k);
        p[0] = Mix(ball->at[0], pixel->at[0], k) + bend;
        p[1] = Mix(ball->at[1], pixel->at[1], k) + fabsf(bend);
        p[2] = Mix(ball->at[2], 0.0f, k);
        Dot(canvas, p, 0.0f, 0.0f, k < 0.5f ? 4 : 3, canvas->colors[i / SEEN % 3]);
    }
}

void PcSendOut_Light(const PcSendCues *cues, const PcSendPose *pose, unsigned ball, const PcThrowView *view,
                     const PcThrowPixels *pixels, PcThrowMesh *mesh) {
    int since = cues->now - cues->open;

    if (cues->open < 0 || since < 0)
        return;
    const Canvas canvas = Begin(ball, view, mesh);
    if (since < PC_SEND_FORMED && pixels)
        Shape(&canvas, pixels, &pose->ball, since);
    // It is over before the ball leaves the place it opened at
    if (since < SHUT)
        Burst(&canvas, &pose->ball, since);
    // Where the ball went, four squares that part
    if (since >= GONE && since < GONE + 8) {
        for (int i = 0; i < 4; i++) {
            float out = (float)(3 + since - GONE) * PC_THROW_PIXEL;

            Dot(&canvas, pose->ball.at, i < 2 ? (i ? out : -out) : 0.0f, i < 2 ? 0.0f : i == 2 ? out : -out,
                since < GONE + 4 ? 4 : 3, kWhite);
        }
    }
}
