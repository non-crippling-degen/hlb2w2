// The light, dust and stars of a throw (see ball_throw.h)
#include "ball_throw.h"
#include <math.h>

#define TURN 6.2831853f
// Flat things lie this far above the ground, to stay clear of it
#define LIFT 0.01f

enum { RING_SIDES = 48, ROUND_SIDES = 24 };

static const float kWhite[3] = { 1.0f, 1.0f, 1.0f };
static const float kCream[3] = { 1.0f, 0.94f, 0.77f };
static const float kGold[3] = { 1.0f, 0.78f, 0.4f };
static const float kOrange[3] = { 1.0f, 0.54f, 0.36f };
static const float kFlash[3] = { 1.0f, 0.96f, 0.86f };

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

static void Put(PcThrowMesh *mesh, const float at[3], const float color[3], float alpha) {
    PcThrowVertex *vertex = &mesh->vertices[mesh->count++];

    for (int i = 0; i < 3; i++) {
        vertex->at[i] = at[i];
        vertex->color[i] = color[i];
    }
    vertex->color[3] = alpha;
}

static void Triangle(PcThrowMesh *mesh, const float a[3], float alphaA, const float b[3], float alphaB,
                     const float c[3], float alphaC, const float color[3]) {
    if (mesh->count + 3 > PC_THROW_VERTICES)
        return;
    Put(mesh, a, color, alphaA);
    Put(mesh, b, color, alphaB);
    Put(mesh, c, color, alphaC);
}

// The point that is x to the right of at and y above it, as seen
static void Facing(const PcThrowView *view, const float at[3], float x, float y, float out[3]) {
    for (int i = 0; i < 3; i++)
        out[i] = at[i] + view->right[i] * x + view->up[i] * y;
}

static void Dot(PcThrowMesh *mesh, const PcThrowView *view, const float at[3], float size, const float color[3],
                float alpha) {
    float corner[4][3], half = size * 0.5f;

    if (alpha <= 0.0f)
        return;
    Facing(view, at, -half, -half, corner[0]);
    Facing(view, at, half, -half, corner[1]);
    Facing(view, at, half, half, corner[2]);
    Facing(view, at, -half, half, corner[3]);
    Triangle(mesh, corner[0], alpha, corner[1], alpha, corner[2], alpha, color);
    Triangle(mesh, corner[0], alpha, corner[2], alpha, corner[3], alpha, color);
}

// Five points, turned clockwise from upright
static void Star(PcThrowMesh *mesh, const PcThrowView *view, const float at[3], float size, float turn,
                 const float color[3], float alpha) {
    float point[10][3];

    if (alpha <= 0.0f || size <= 0.0f)
        return;
    for (int i = 0; i < 10; i++) {
        float angle = TURN * ((float)i / 10.0f - 0.25f) + turn;
        float radius = i % 2 ? size * 0.45f : size;

        Facing(view, at, cosf(angle) * radius, -sinf(angle) * radius, point[i]);
    }
    for (int i = 0; i < 10; i++)
        Triangle(mesh, at, alpha, point[i], alpha, point[(i + 1) % 10], alpha, color);
}

// A soft round light. It stands a little toward the eye, or the ball would hide its middle; and near the ground it comes
// nearer still, smaller by as much so that it looks the same, or the ground would cut it off along a straight edge
static void Glow(PcThrowMesh *mesh, const PcThrowView *view, const float at[3], float size, const float color[3],
                 float alpha) {
    float middle[3], last[3], next[3];

    if (alpha <= 0.0f)
        return;
    for (int i = 0; i < 3; i++)
        middle[i] = at[i] - view->forward[i] * (PC_THROW_RADIUS * 1.2f);
    // How far below the ground its lowest point would be
    float under = size * view->up[1] - middle[1];
    if (under > 0.0f && view->eye[1] > middle[1]) {
        float nearer = under / (view->eye[1] - middle[1] + size * view->up[1]);
        for (int i = 0; i < 3; i++)
            middle[i] = Mix(middle[i], view->eye[i], nearer);
        size *= 1.0f - nearer;
    }
    Facing(view, middle, size, 0.0f, last);
    for (int i = 1; i <= ROUND_SIDES; i++) {
        float angle = TURN * (float)i / ROUND_SIDES;

        Facing(view, middle, cosf(angle) * size, sinf(angle) * size, next);
        Triangle(mesh, middle, alpha, last, 0.0f, next, 0.0f, color);
        for (int j = 0; j < 3; j++)
            last[j] = next[j];
    }
}

// The band on the ground between two ellipses round (x, z), each 0.8 as deep as it is wide
static void Band(PcThrowMesh *mesh, float x, float z, float inner, float innerAlpha, float outer, float outerAlpha,
                 const float color[3], float depth) {
    float last[2][3];

    for (int i = 0; i <= RING_SIDES; i++) {
        float angle = TURN * (float)i / RING_SIDES, c = cosf(angle), s = sinf(angle) * depth;
        float in[3] = { x + c * inner, LIFT, z + s * inner };
        float out[3] = { x + c * outer, LIFT, z + s * outer };

        if (i > 0) {
            if (inner > 0.0f)
                Triangle(mesh, last[0], innerAlpha, last[1], outerAlpha, in, innerAlpha, color);
            Triangle(mesh, in, innerAlpha, last[1], outerAlpha, out, outerAlpha, color);
        }
        for (int j = 0; j < 3; j++) {
            last[0][j] = in[j];
            last[1][j] = out[j];
        }
    }
}

static void Shadow(PcThrowMesh *mesh, const PcThrowBall *ball) {
    static const float kDark[3] = { 0.03f, 0.08f, 0.1f };
    float height = ball->at[1] > PC_THROW_RADIUS ? ball->at[1] - PC_THROW_RADIUS : 0.0f;
    float radius = PC_THROW_RADIUS * (1.15f + height * 0.5f);
    float alpha = 0.55f * (1.0f - Clamp(height) * 0.6f);

    Band(mesh, ball->at[0], ball->at[2], 0.0f, alpha, radius * 0.7f, alpha, kDark, 0.8f);
    Band(mesh, ball->at[0], ball->at[2], radius * 0.7f, alpha, radius, 0.0f, kDark, 0.8f);
}

// A ring of light that runs out over the ground from under the ball, from the tick at
static void Ring(PcThrowMesh *mesh, const PcThrowBall *ball, int now, int at, float size, int length,
                 float strength) {
    static const float kRing[3] = { 1.0f, 0.96f, 0.78f };
    float k, radius, width, alpha;

    if (at < 0)
        return;
    k = Span((float)now, (float)at, (float)(at + length));
    if (k <= 0.0f || k >= 1.0f)
        return;
    radius = 0.1f + EaseOut(k) * size;
    width = 0.05f + 0.1f * k;
    alpha = (1.0f - k) * strength;
    // The first rings are wider than they are round: the inner edge stops at the middle
    Band(mesh, ball->at[0], ball->at[2], radius > width ? radius - width : 0.0f, 0.0f, radius, alpha, kRing, 1.0f);
    Band(mesh, ball->at[0], ball->at[2], radius, alpha, radius + width, 0.0f, kRing, 1.0f);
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

        Dot(mesh, view, p, 0.013f + 0.013f * d, d > 0.5f ? kSand : kLeaf, (1.0f - k) * 0.85f);
    }
}

// The Pokémon's pixels on their way into the ball (back < 0), or out of it again, back ticks after it broke out
static void Stream(PcThrowMesh *mesh, const PcThrowView *view, const PcThrowPixels *pixels, const PcThrowBall *ball,
                   int now, int from, int back) {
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
            k = 1.0f - EaseOut(Span((float)back, wait * 8.0f, PC_THROW_FORMED - 12.0f + wait * 8.0f));
        }
        if (k >= 1.0f)
            continue;
        e = k * k;
        swirl = sinf(k * TURN * 0.5f) * 0.22f;
        angle = bend * TURN + k * 5.0f;
        p[0] = Mix(pixel->at[0], ball->at[0], e) + cosf(angle) * swirl;
        p[1] = Mix(pixel->at[1], ball->at[1], e) + sinf(angle) * swirl * 0.7f;
        p[2] = Mix(0.0f, ball->at[2], e) + sinf(angle) * swirl;
        Dot(mesh, view, p, Mix(pixels->size * 1.4f, 0.022f, k),
            k <= 0.12f ? kFlash : hue > 0.66f ? kOrange : hue > 0.33f ? kGold : kCream,
            back < 0 ? 0.95f : 1.0f - Span((float)back, PC_THROW_FORMED, PC_THROW_FORMED + 8.0f));
    }
}

// The click: a small flash, seven stars thrown up in an arc, and sparks
static void Caught(PcThrowMesh *mesh, const PcThrowView *view, const PcThrowBall *ball, int after) {
    static const float kPop[3] = { 1.0f, 0.94f, 0.75f };
    static const float kStar[3] = { 1.0f, 0.85f, 0.29f };
    static const float kSpark[3] = { 1.0f, 0.97f, 0.85f };
    float t = (float)after;

    Glow(mesh, view, ball->at, 0.36f, kPop, (1.0f - Span(t, 0.0f, 7.0f)) * 0.7f);
    for (u32 i = 0; i < 26; i++) {
        float a = Random(i, 7), b = Random(i, 8), d = Random(i, 9);
        float k = Span(t, 0.0f, 34.0f + a * 20.0f);
        float angle = TURN * (float)i / 26.0f, radius = EaseOut(k) * (0.25f + b * 0.5f);
        float p[3] = { ball->at[0] + cosf(angle) * radius, ball->at[1] + sinf(angle) * radius * 0.7f, ball->at[2] };

        Dot(mesh, view, p, 0.014f + 0.014f * d, d > 0.5f ? kSpark : kStar, 1.0f - k);
    }
    for (int i = 0; i < 7; i++) {
        float k = Span(t, (float)(2 + i % 3 * 2), (float)(62 + i % 3 * 4));
        float angle = TURN * (float)(-72 + i * 24) / 360.0f;
        float radius = EaseOut(k) * (0.62f + (float)(i % 2) * 0.14f);
        float p[3] = { ball->at[0] + sinf(angle) * radius,
                       ball->at[1] + 0.06f + cosf(angle) * radius * 0.85f - k * k * 0.16f, ball->at[2] };

        if (k <= 0.0f)
            continue;
        Star(mesh, view, p, (i % 2 ? 0.07f : 0.105f) * Span(k, 0.0f, 0.15f), k * (i % 2 ? 2.4f : -2.4f),
             i % 2 ? kWhite : kStar, 1.0f - Span(k, 0.68f, 1.0f));
    }
}

// The breakout: a flash where the Pokémon stands and light flying from it
static void Burst(PcThrowMesh *mesh, const PcThrowView *view, int after) {
    static const float kMiddle[3] = { 0.0f, 0.35f, 0.3f };
    static const float kLight[3] = { 1.0f, 0.93f, 0.75f };
    static const float kBit[3] = { 1.0f, 0.91f, 0.63f };
    float t = (float)after;

    Glow(mesh, view, kMiddle, 0.95f, kLight, (1.0f - Span(t, 0.0f, 16.0f)) * 0.75f);
    for (u32 i = 0; i < 44; i++) {
        float a = Random(i, 10), b = Random(i, 11), d = Random(i, 12);
        float k = Span(t, 0.0f, 26.0f + a * 22.0f);
        float angle = TURN * (float)i / 44.0f, radius = EaseOut(k) * (0.5f + b * 1.1f);
        float p[3] = { cosf(angle) * radius, 0.25f + fabsf(sinf(angle + a)) * radius * 0.7f, 0.35f };

        Dot(mesh, view, p, 0.035f + 0.03f * d, d > 0.6f ? kWhite : kBit, 1.0f - k);
    }
}

// The most this adds is well inside the mesh: 7200 vertices of stream, 2880 of rings and under 2000 of the rest
void PcThrowLight_Build(const PcThrowCues *cues, const PcThrowPose *pose, const PcThrowView *view,
                        const PcThrowPixels *pixels, PcThrowMesh *mesh) {
    static const float kOpen[3] = { 1.0f, 0.89f, 0.59f };
    const PcThrowBall *ball = &pose->ball;
    int now = cues->now, end = cues->out >= 0 ? cues->out : cues->caught;
    // The lid opens and shuts at set times after the hit
    int open = cues->hit >= 0 ? cues->hit + 14 : -1, shut = cues->hit + 66;

    // What lies on the ground is behind all the rest
    if (ball->shown && !(cues->out >= 0 && now > cues->out))
        Shadow(mesh, ball);
    Ring(mesh, ball, now, open, 1.8f, 30, 0.5f);
    for (int i = 0; i < PC_THROW_SHAKES; i++) {
        if (cues->shake[i] >= 0)
            Ring(mesh, ball, now, cues->shake[i] + 5, 0.5f, 26, 0.22f);
    }
    Ring(mesh, ball, now, end, cues->out >= 0 ? 2.6f : 1.9f, 44, 0.8f);

    if (open >= 0) {
        float glow = Span((float)now, (float)(open - 4), (float)(open + 3))
                   * (1.0f - Span((float)now, (float)(shut - 4), (float)(shut + 12)));

        if (now > open + 4)
            Stream(mesh, view, pixels, ball, now, open + 10, -1);
        Glow(mesh, view, ball->at, 0.42f, kOpen, glow * 0.9f * (0.55f + 0.1f * sinf((float)now * 0.9f)));
    }

    // It lands, bounces twice, and stirs a little at each shake
    if (cues->land >= 0) {
        Dust(mesh, view, ball, now, cues->land, 26, 0.34f, 30);
        Dust(mesh, view, ball, now, cues->land + 21, 12, 0.2f, 22);
        Dust(mesh, view, ball, now, cues->land + 36, 6, 0.12f, 16);
    }
    for (int i = 0; i < PC_THROW_SHAKES; i++) {
        if (cues->shake[i] >= 0) {
            Dust(mesh, view, ball, now, cues->shake[i] + 5, 16, 0.18f, 20);
            Dust(mesh, view, ball, now, cues->shake[i] + 19, 10, 0.14f, 18);
        }
    }

    if (cues->out >= 0 && now >= cues->out) {
        int after = now - cues->out;

        if (after > 0 && after < PC_THROW_FORMED + 8)
            Stream(mesh, view, pixels, ball, now, 0, after);
        Burst(mesh, view, after);
    } else if (cues->caught >= 0 && now >= cues->caught) {
        Caught(mesh, view, ball, now - cues->caught);
    }
}
