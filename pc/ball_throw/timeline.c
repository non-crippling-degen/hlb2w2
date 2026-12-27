// What stands where at each tick of a throw (see ball_throw.h)
//
// Everything hangs on the cues, which arrive as the game's script reaches them and not to the tick. So nothing is timed
// backward from a cue that has not come: a motion starts from where things stand when its cue arrives, and what has to
// lead up to a cue goes by the script's usual distance from the one before it.
#include "ball_throw.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define DEG (3.14159265f / 180)

// The script's usual ticks: the ball leaves the hand with the throw's sound and reaches the Pokémon, it falls so long
// after that and so long to the ground, and the last shake is followed by the verdict. With no shake the verdict follows
// the landing. The first shake comes DIMMED ticks after the scene begins to darken for it.
enum { THROWN = 8, REACHED = 66, FALL = 12, VERDICT = 75, NO_SHAKE_VERDICT = 82 };
enum { DARKENS = 59, DIMMED = 34 };
// From the hit
enum { OPEN = 14, SHUT = 66 };

static const float HIT_POINT[3] = { 0, 0.92f, 0.32f };
static const float TOP_POINT[3] = { 0, 1.2f, 0.5f };

static float clamp01(float x) { return x < 0 ? 0 : x > 1 ? 1 : x; }
static float mix(float a, float b, float k) { return a + (b - a) * k; }
static float smooth(float k) { return k * k * (3 - 2 * k); }
static float ease_out(float k) { return 1 - (1 - k) * (1 - k) * (1 - k); }

// How far t is from a to b, 0 to 1
static float span(int t, int a, int b) { return clamp01((float)(t - a) / (float)(b - a)); }

// The same from a cue on; 0 while it has not come
static float since(int t, int cue, int a, int b) { return cue < 0 ? 0 : span(t - cue, a, b); }

// ---- the ball ------------------------------------------------------------------------------------------------------

// Thrown, then bounced up off the Pokémon to where it opens
static void aloft(const PcThrowCues *cues, const float from[3], int t, float at[3], float *spin) {
    bool struck = cues->hit >= 0 && t >= cues->hit;
    float k = span(struck ? cues->hit : t, THROWN, REACHED);

    for (int i = 0; i < 3; i++) {
        at[i] = mix(from[i], HIT_POINT[i], k);
    }
    at[1] += sinf(k * 180 * DEG) * 1.15f;
    *spin = -900 * k;
    if (!struck) {
        return;
    }
    float rise = ease_out(span(t, cues->hit, cues->hit + OPEN));
    for (int i = 0; i < 3; i++) {
        at[i] = mix(at[i], TOP_POINT[i], rise);
    }
    // It comes upright as it rises
    *spin = mix(*spin, roundf(*spin / 360) * 360, rise);

    // A critical throw shivers in the air before it falls
    if (cues->wobble >= 0 && t > cues->wobble) {
        int shaking = t - cues->wobble;
        at[0] += sinf((float)shaking * 1.1f) * 0.045f * span(shaking, 0, 4) * (1 - span(shaking, 8, 30));
    }
}

// One of the bounces after the landing: a parabola so many ticks long and so high
static float hop(int s, int start, int length, float height) {
    float k = span(s, start, start + length);
    return 4 * height * k * (1 - k);
}

static void ball_path(const PcThrowCues *cues, const float from[3], int fall, PcThrowBall *ball) {
    if (fall < 0) {
        aloft(cues, from, cues->now, ball->at, &ball->spin);
        return;
    }
    float at[3], spin;
    aloft(cues, from, fall, at, &spin);

    // The bounces end where the script's three landing sounds are
    int s = cues->now - fall;
    float down = span(s, 0, FALL);
    float bounce = hop(s, 12, 21, 0.3f) + hop(s, 33, 15, 0.09f) + hop(s, 48, 5, 0.02f);

    ball->at[0] = mix(at[0], 0, down);
    ball->at[1] = s < FALL ? mix(at[1], PC_THROW_RADIUS, down * down) : PC_THROW_RADIUS + bounce;
    ball->at[2] = mix(at[2], 0.4f, span(s, 0, 53));
    // It tips forward as it drops and rights itself over the bounces
    ball->spin = mix(spin, roundf(spin / 360) * 360, down) - 55 * down * (1 - span(s, FALL, 48));
}

// A quick tip over, a beat held there, a swing back past the middle, and a small settle
static float shake_lean(int q) {
    static const float KEYS[][2] = { { 0, 0 }, { 6, 1 }, { 11, 0.94f }, { 20, -0.6f }, { 23, -0.55f },
                                     { 30, 0.16f }, { 36, 0 } };

    for (int j = 1; j < (int)(sizeof(KEYS) / sizeof(KEYS[0])); j++) {
        float u = KEYS[j - 1][0], v = KEYS[j][0];
        if (q > u && q <= v) {
            float k = (q - u) / (v - u);
            return mix(KEYS[j - 1][1], KEYS[j][1], j == 1 ? ease_out(k) : smooth(k));
        }
    }
    return 0;
}

static void ball_state(const PcThrowCues *cues, int verdict, PcThrowBall *ball) {
    int t = cues->now;
    float lean = 0;

    for (int i = 0; i < PC_THROW_SHAKES; i++) {
        int shake = cues->shake[i];
        if (shake < 0) {
            continue;
        }
        lean += shake_lean(t - shake) * (i % 2 ? -36 : 36);
        ball->button = fmaxf(ball->button, span(t, shake, shake + 4) * (1 - span(t, shake + 26, shake + 38)));
    }

    // The lid and its glow as the Pokémon goes in
    if (cues->hit >= 0) {
        int open = cues->hit + OPEN, shut = cues->hit + SHUT;
        ball->open = 78 * (t < open + 20 ? ease_out(span(t, open - 4, open + 4)) : 1 - smooth(span(t, shut - 6, shut)));
        float inward = span(t, open - 6, open - 3) * fmaxf(0.12f, 0.8f * (1 - span(t, open, open + 12)));
        ball->glow = mix(inward, 0.7f * (1 - span(t, shut, shut + 16)), span(t, shut, shut + 3));
    }

    // A throw that does not catch strains before the Pokémon breaks out, and gives up if it never does
    if (!cues->catches && verdict >= 0) {
        int u = cues->out >= 0 ? cues->out : t;
        float k = span(u, verdict - 26, verdict) * (1 - span(u, verdict + 30, verdict + 45));
        lean += sinf((float)u * 2.6f) * 13 * k * (1 - since(t, cues->out, 0, 4));
        ball->open = fmaxf(ball->open, 12 * k * k);
        ball->glow = fmaxf(ball->glow, 0.5f * k);
    }
    if (cues->out >= 0) {
        ball->open = mix(ball->open, 115, ease_out(since(t, cues->out, 0, 6)));
        ball->glow = mix(ball->glow, 1, since(t, cues->out, 0, 3));
    }
    if (cues->caught >= 0) {
        ball->glow = mix(ball->glow, 0.7f * (1 - since(t, cues->caught, 0, 9)), since(t, cues->caught, 0, 3));
    }

    // It rolls without slipping, toward the side it leans
    ball->lean = lean;
    ball->at[0] += lean * DEG * PC_THROW_RADIUS;
    ball->shown = t >= THROWN && (cues->out < 0 || t - cues->out < 16);
}

// ---- the camera ----------------------------------------------------------------------------------------------------

// Look at (x, y, z), pitch, yaw and distance
enum { CAMERA_VALUES = 6 };

static void move(float camera[CAMERA_VALUES], const float to[CAMERA_VALUES], float k) {
    for (int i = 0; i < CAMERA_VALUES; i++) {
        camera[i] = mix(camera[i], to[i], k);
    }
}

// The tick a move has got to: it stops for good where a shake begins, so the camera is still through every shake
static int until(int now, int shake) { return shake >= 0 && shake < now ? shake : now; }

static void camera_way(const PcThrowCues *cues, int fall, int landed, int verdict, PcThrowCamera *camera) {
    static const float PULL[CAMERA_VALUES] = { 0, 0.72f, 0.15f, 9, -7, 4.1f };
    static const float STRUCK[CAMERA_VALUES] = { 0, 0.7f, 0.2f, 8, 0, 3.5f };
    static const float LOW[CAMERA_VALUES] = { 0, 0.2f, 0.4f, 7, 5, 2.25f };
    static const float BROKE[CAMERA_VALUES] = { 0, 0.5f, 0, 13, -3, 4.6f };
    static const float PUSHED[CAMERA_VALUES] = { 0, 0.17f, 0.4f, 5, -9, 1.22f };
    static const float BACK[CAMERA_VALUES] = { 0, 0.3f, 0.35f, 12, -3, 2.7f };
    int t = cues->now, first = until(t, cues->shake[0]);
    float c[CAMERA_VALUES];

    memcpy(c, PULL, sizeof(c));
    move(c, STRUCK, smooth(since(first, cues->hit, 16, 64)));
    move(c, LOW, smooth(since(first, fall, 0, 48)));
    // Closer and further round for each shake, moving in the quiet after the landing or the shake before
    for (int i = 0; i < cues->shakes; i++) {
        float view[CAMERA_VALUES] = { 0, 0.17f, 0.4f, 6 - i, 5 - (i + 1) * 4, 1.95f - i * 0.27f };
        int quiet = i ? cues->shake[i - 1] : landed;
        move(c, view, smooth(since(until(t, cues->shake[i]), quiet, 40, 64)));
    }
    if (cues->out >= 0) {
        move(c, BROKE, ease_out(since(t, cues->out, 0, 26)));
    } else if (cues->catches) {
        // In on the last shake's end, to be close for the click
        if (cues->shakes > 0) {
            move(c, PUSHED, smooth(since(t, cues->shake[cues->shakes - 1], VERDICT - 34, VERDICT - 2)));
        }
        move(c, BACK, ease_out(since(t, cues->caught, 3, 46)));
    }

    // A jolt as it lands and at the click
    float jolt = 0;
    if (landed >= 0 && abs(t - landed) < 9) {
        jolt = 1 - abs(t - landed) / 9.0f;
    }
    if (cues->caught >= 0 && verdict >= 0) {
        jolt = fmaxf(jolt, 1 - since(t, cues->caught, 0, 12));
    }
    c[0] += sinf((float)t * 2.9f) * jolt * 0.018f;
    c[1] += cosf((float)t * 3.7f) * jolt * 0.018f;

    memcpy(camera->look, c, sizeof(camera->look));
    camera->pitch = c[3];
    camera->yaw = c[4];
    camera->distance = c[5];
}

// ---- the whole picture ---------------------------------------------------------------------------------------------

void PcThrowTimeline_At(const PcThrowCues *cues, const float from[3], PcThrowPose *pose) {
    int t = cues->now;
    int fall = cues->drop >= 0 ? cues->drop : cues->land;
    int landed = fall >= 0 ? fall + FALL : -1;
    int last = cues->shakes > 0 ? cues->shake[cues->shakes - 1] : landed;
    // When the click or the breaking out is due
    int verdict = last < 0 ? -1 : last + (cues->shakes > 0 ? VERDICT : NO_SHAKE_VERDICT);
    int decided = cues->caught >= 0 ? cues->caught : cues->out;

    memset(pose, 0, sizeof(*pose));
    ball_path(cues, from, fall, &pose->ball);
    ball_state(cues, verdict, &pose->ball);
    camera_way(cues, fall, landed, verdict, &pose->camera);

    float leave = 1 - smooth(since(t, cues->home, 0, 40));
    pose->follow = smooth(span(t, 18, 60)) * leave;
    // The scene darkens toward the first shake and lights up again with the verdict
    float dim = mix(1, 0.62f, smooth(since(t, landed, DARKENS, DARKENS + DIMMED)));
    dim = mix(dim, 1, ease_out(since(t, decided, 0, 30)));
    pose->shade = (1 - dim) * leave;

    pose->body = 1;
    if (cues->hit >= 0) {
        int open = cues->hit + OPEN;
        float flash = t > cues->hit && t < cues->hit + 5 ? 0.7f : 0;
        pose->light = fmaxf(flash, span(t, open - 3, open + 8));
        pose->body = 1 - span(t, open + 6, open + 20);
        if (cues->out >= 0) {
            // Back as light that has gathered in its shape, and fades to the Pokémon
            pose->body = since(t, cues->out, PC_THROW_FORMED - 4, PC_THROW_FORMED);
            pose->light = 1 - since(t, cues->out, PC_THROW_FORMED + 2, PC_THROW_FORMED + 20);
        }
    }
}

void PcThrowTimeline_View(const PcThrowCamera *camera, PcThrowView *view) {
    float p = camera->pitch * DEG, y = camera->yaw * DEG;
    float *f = view->forward, *r = view->right, *u = view->up;

    f[0] = sinf(y) * cosf(p);
    f[1] = -sinf(p);
    f[2] = -cosf(y) * cosf(p);
    r[0] = cosf(y);
    r[1] = 0;
    r[2] = sinf(y);
    u[0] = r[1] * f[2] - r[2] * f[1];
    u[1] = r[2] * f[0] - r[0] * f[2];
    u[2] = r[0] * f[1] - r[1] * f[0];
    for (int i = 0; i < 3; i++) {
        view->eye[i] = camera->look[i] - f[i] * camera->distance;
    }
}
