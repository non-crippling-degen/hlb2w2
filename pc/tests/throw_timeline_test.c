// A throw stepped tick by tick, as the script would cue it: nothing jumps, whenever a cue comes and if it never does
#include "../ball_throw/ball_throw.h"
#include "check.h"
#include <math.h>
#include <string.h>

enum { HIT, DROP, LAND, SHAKE0, SHAKE1, SHAKE2, DECIDED, HOME, TIMES };
enum { NEVER = -1, TICKS = 800 };

typedef struct {
    int at[TIMES]; // when each cue comes, or NEVER
    int shakes;
    bool catches, critical;
} Throw;

static const float FROM[3] = { -1.9f, 0.25f, 6.4f };

static unsigned seed = 77;
static int draw(int n) {
    seed = seed * 1103515245u + 12345u;
    return (int)((seed >> 16) % (unsigned)n);
}

// The script's usual ticks, each shifted from the one before by up to `jitter`
static Throw script(int shakes, bool catches, bool critical, int jitter) {
    static const int GAP[TIMES] = { 66, 100, 12, 83, 71, 75, 75, 100 };
    Throw th = { .shakes = shakes, .catches = catches, .critical = critical };
    int t = 0;

    for (int i = 0; i < TIMES; i++) {
        if (i >= SHAKE0 + shakes && i <= SHAKE2) {
            th.at[i] = NEVER;
            continue;
        }
        // With no shake the verdict follows the landing, and later
        t += GAP[i] + (i == DECIDED && !shakes ? 7 : 0) + (jitter ? draw(2 * jitter + 1) - jitter : 0);
        th.at[i] = t;
    }
    return th;
}

static PcThrowCues cues_at(const Throw *th, int now) {
    int seen[TIMES];
    for (int i = 0; i < TIMES; i++) {
        seen[i] = th->at[i] <= now ? th->at[i] : NEVER;
    }
    return (PcThrowCues){
        .now = now, .hit = seen[HIT], .drop = seen[DROP], .land = seen[LAND],
        .shake = { seen[SHAKE0], seen[SHAKE1], seen[SHAKE2] },
        .caught = th->catches ? seen[DECIDED] : NEVER, .out = th->catches ? NEVER : seen[DECIDED], .home = seen[HOME],
        // The script shivers it 34 ticks before it lets it fall
        .wobble = th->critical && now >= th->at[DROP] - 34 ? th->at[DROP] - 34 : NEVER,
        .shakes = th->shakes, .catches = th->catches, .critical = th->critical,
    };
}

#define SMALL(field, step) CHECK(fabsf(pose.field - last.field) <= (step))

static void run(const Throw *th) {
    PcThrowPose pose, last;

    for (int now = 0; now < TICKS; now++) {
        PcThrowCues cues = cues_at(th, now);
        PcThrowTimeline_At(&cues, FROM, &pose);

        CHECK(pose.ball.at[1] >= PC_THROW_RADIUS - 1e-5f);
        CHECK(pose.follow >= 0 && pose.follow <= 1);
        CHECK(pose.shade >= 0 && pose.shade <= 1);
        CHECK(pose.light >= 0 && pose.light <= 1);
        CHECK(pose.body >= 0 && pose.body <= 1);

        bool shaking = false, shaken = false;
        for (int i = 0; i < PC_THROW_SHAKES; i++) {
            shaking |= cues.shake[i] >= 0 && now - cues.shake[i] <= 36 && now > cues.shake[i];
            shaken |= cues.shake[i] >= 0 && now - cues.shake[i] < 36;
        }
        if (now > 0) {
            for (int i = 0; i < 3; i++) {
                SMALL(ball.at[i], 0.25f);
                SMALL(camera.look[i], 0.12f);
            }
            SMALL(ball.spin, 45);
            SMALL(ball.lean, 26);
            SMALL(ball.open, 55);
            SMALL(ball.glow, 0.35f);
            SMALL(ball.button, 0.3f);
            SMALL(camera.pitch, 2);
            SMALL(camera.yaw, 2);
            SMALL(camera.distance, 0.45f);
            SMALL(follow, 0.05f);
            SMALL(shade, 0.05f);
            SMALL(light, 0.75f);
            SMALL(body, 0.25f);
            if (shaking) {
                CHECK(memcmp(&pose.camera, &last.camera, sizeof(pose.camera)) == 0);
            }
        }
        // At rest upright outside the shakes and the strain before a breaking out
        int verdict = th->at[DECIDED];
        bool straining = !th->catches && (verdict == NEVER || now < verdict + 4);
        if (!shaken && !straining) {
            CHECK(pose.ball.lean == 0);
        }
        last = pose;
    }
    CHECK(pose.ball.lean == 0);
}

// What a whole throw on the usual ticks shows on the way
static void usual(int shakes, bool catches, bool critical) {
    Throw th = script(shakes, catches, critical, 0);
    int verdict = th.at[DECIDED];
    PcThrowPose pose;
    PcThrowCues cues;

    run(&th);
    cues = cues_at(&th, th.at[HIT] + 14 + 20);
    PcThrowTimeline_At(&cues, FROM, &pose);
    CHECK(pose.ball.open == 78 && pose.body == 0 && pose.light == 1 && pose.follow == 1);

    cues = cues_at(&th, th.at[DROP] + 12);
    PcThrowTimeline_At(&cues, FROM, &pose);
    CHECK(fabsf(pose.ball.at[1] - PC_THROW_RADIUS) < 1e-5f);

    for (int i = 0; i < shakes; i++) {
        cues = cues_at(&th, th.at[SHAKE0 + i] + 6);
        PcThrowTimeline_At(&cues, FROM, &pose);
        CHECK(pose.ball.lean == (i % 2 ? -36 : 36) && pose.ball.button == 1);
        CHECK(pose.ball.at[0] * pose.ball.lean > 0);
        CHECK(fabsf(pose.camera.distance - (1.95f - i * 0.27f)) < 1e-4f);
    }

    if (!catches) {
        cues = cues_at(&th, verdict - 1);
        PcThrowTimeline_At(&cues, FROM, &pose);
        CHECK(pose.ball.open > 9 && pose.ball.open <= 12 && pose.ball.lean != 0);
    }
    cues = cues_at(&th, verdict + 16);
    PcThrowTimeline_At(&cues, FROM, &pose);
    CHECK(pose.ball.shown == catches);
    cues = cues_at(&th, verdict + PC_THROW_FORMED + 20);
    PcThrowTimeline_At(&cues, FROM, &pose);
    CHECK(pose.body == (catches ? 0 : 1) && pose.shade == 0);
    CHECK(catches ? fabsf(pose.camera.distance - 2.7f) < 1e-4f : pose.light == 0 && pose.camera.distance == 4.6f);

    cues = cues_at(&th, th.at[HOME] + 40);
    PcThrowTimeline_At(&cues, FROM, &pose);
    CHECK(pose.follow == 0);
}

static void view(void) {
    PcThrowCamera camera = { .look = { 1, 2, 3 }, .pitch = 20, .yaw = 30, .distance = 4 };
    PcThrowView v;

    PcThrowTimeline_View(&camera, &v);
    for (int i = 0; i < 3; i++) {
        CHECK(fabsf(v.eye[i] + v.forward[i] * 4 - camera.look[i]) < 1e-5f);
    }
    CHECK(v.forward[0] > 0 && v.forward[1] < 0 && v.forward[2] < 0 && v.right[0] > 0 && v.up[1] > 0);
    CHECK(fabsf(v.right[0] * v.up[0] + v.right[1] * v.up[1] + v.right[2] * v.up[2]) < 1e-6f);
}

int main(void) {
    // Caught, out after none to three shakes, critical either way
    static const struct {
        int shakes;
        bool catches, critical;
    } OUTCOMES[] = { { 3, true, false }, { 0, false, false }, { 1, false, false }, { 2, false, false },
                     { 3, false, false }, { 1, true, true }, { 1, false, true } };

    view();
    for (int o = 0; o < (int)(sizeof(OUTCOMES) / sizeof(OUTCOMES[0])); o++) {
        int shakes = OUTCOMES[o].shakes;
        bool catches = OUTCOMES[o].catches, critical = OUTCOMES[o].critical;

        usual(shakes, catches, critical);
        // Each cue 10 ticks early or late, and each one missing
        for (int i = 0; i < TIMES; i++) {
            for (int by = -10; by <= 10; by += 20) {
                Throw th = script(shakes, catches, critical, 0);
                if (th.at[i] != NEVER) {
                    th.at[i] += by;
                }
                run(&th);
            }
            Throw th = script(shakes, catches, critical, 0);
            th.at[i] = NEVER;
            run(&th);
        }
        // All of them off at once, with some missing
        for (int n = 0; n < 3000; n++) {
            Throw th = script(shakes, catches, critical, 10);
            for (int i = 0; n % 2 && i < TIMES; i++) {
                if (draw(5) == 0) {
                    th.at[i] = NEVER;
                }
            }
            run(&th);
        }
    }
    return 0;
}
