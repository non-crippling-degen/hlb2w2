#include "../ball_throw/ball_throw.h"
#include "check.h"
#include <math.h>
#include <string.h>

static PcThrowMesh sMesh, sAgain, sBare;
static PcThrowPixels sPixels, sNone;
static const PcThrowView kView = { { 0.0f, 0.7f, 3.5f }, { 1.0f, 0.0f, 0.0f }, { 0.0f, 1.0f, 0.0f },
                                   { 0.0f, 0.0f, -1.0f } };

// The whole throw, as it is known once it is over
static PcThrowCues Throw(int shakes, bool catches, bool critical) {
    PcThrowCues cues = { 0, 48, 150, 172, { -1, -1, -1 }, -1, -1, -1, -1, shakes, catches, critical };
    int last = 212;

    for (int i = 0; i < shakes; i++) {
        cues.shake[i] = 262 + i * 72;
        last = cues.shake[i];
    }
    last += catches ? 92 : 44;
    if (catches)
        cues.caught = last;
    else
        cues.out = last;
    cues.home = last + 150;
    return cues;
}

static int Known(int now, int at) { return at >= 0 && now >= at ? at : -1; }

static PcThrowCues At(const PcThrowCues *all, int now) {
    PcThrowCues cues = *all;

    cues.now = now;
    cues.hit = Known(now, all->hit);
    cues.drop = Known(now, all->drop);
    cues.land = Known(now, all->land);
    for (int i = 0; i < PC_THROW_SHAKES; i++)
        cues.shake[i] = Known(now, all->shake[i]);
    cues.caught = Known(now, all->caught);
    cues.out = Known(now, all->out);
    cues.home = Known(now, all->home);
    return cues;
}

// Enough of a flight for the light to follow: in from the thrower, up to the Pokémon, down to the ground
static PcThrowPose Pose(const PcThrowCues *cues) {
    PcThrowPose pose = { 0 };
    float *at = pose.ball.at;

    pose.ball.shown = !(cues->out >= 0 && cues->now > cues->out + 16);
    if (cues->hit < 0) {
        at[0] = -1.9f + 1.9f * (float)cues->now / 48.0f;
        at[1] = 1.5f;
        at[2] = 6.4f - 6.0f * (float)cues->now / 48.0f;
    } else {
        at[1] = cues->land >= 0 ? PC_THROW_RADIUS : 1.2f;
        at[2] = 0.4f;
    }
    return pose;
}

static void Build(const PcThrowCues *cues, const PcThrowPose *pose, const PcThrowPixels *pixels, PcThrowMesh *mesh) {
    mesh->count = 0;
    PcThrowLight_Build(cues, pose, &kView, pixels, mesh);
}

static bool Same(const PcThrowMesh *a, const PcThrowMesh *b) {
    return a->count == b->count && !memcmp(a->vertices, b->vertices, a->count * sizeof(a->vertices[0]));
}

static void Sound(const PcThrowMesh *mesh) {
    // Short of full, so nothing was dropped
    CHECK(mesh->count < PC_THROW_VERTICES);
    CHECK(mesh->count % 3 == 0);
    for (u32 i = 0; i < mesh->count; i++) {
        const PcThrowVertex *vertex = &mesh->vertices[i];

        for (int j = 0; j < 3; j++)
            CHECK(isfinite(vertex->at[j]));
        for (int j = 0; j < 4; j++)
            CHECK(vertex->color[j] >= 0.0f && vertex->color[j] <= 1.0f);
    }
}

static void Walk(const PcThrowCues *all) {
    int shut = all->hit + 66, streamed = 0, returned = 0;

    for (int now = 0; now <= all->home + 40; now++) {
        PcThrowCues cues = At(all, now);
        PcThrowPose pose = Pose(&cues);

        Build(&cues, &pose, &sPixels, &sMesh);
        Sound(&sMesh);
        Build(&cues, &pose, &sPixels, &sAgain);
        CHECK(Same(&sMesh, &sAgain));
        Build(&cues, &pose, &sNone, &sBare);
        Sound(&sBare);

        if (now < all->hit) {
            // Only the shadow: on the ground, and dark
            CHECK(sMesh.count > 0);
            for (u32 i = 0; i < sMesh.count; i++)
                CHECK(sMesh.vertices[i].at[1] == 0.01f && sMesh.vertices[i].color[0] < 0.5f);
        }
        if (all->out >= 0 && now > all->out && now < all->out + PC_THROW_FORMED + 8)
            returned += sMesh.count > sBare.count;
        else if (now >= shut || now < all->hit)
            CHECK(Same(&sMesh, &sBare));
        else
            streamed += sMesh.count > sBare.count;
    }
    CHECK(streamed > 30);
    CHECK(all->out < 0 || returned > 15);
}

// A cue that has not happened draws nothing, however late it is
static void NothingKnown(void) {
    PcThrowCues cues = { 1000, -1, -1, -1, { -1, -1, -1 }, -1, -1, -1, -1, 3, true, false };
    PcThrowPose pose = { 0 };

    Build(&cues, &pose, &sPixels, &sMesh);
    CHECK(sMesh.count == 0);
}

static void FullMesh(void) {
    PcThrowCues all = Throw(3, false, false), cues = At(&all, all.out + 8);
    PcThrowPose pose = Pose(&cues);

    sMesh.count = PC_THROW_VERTICES - 6;
    PcThrowLight_Build(&cues, &pose, &kView, &sPixels, &sMesh);
    CHECK(sMesh.count == PC_THROW_VERTICES);
}

int main(void) {
    PcThrowCues cues;

    // Spread wider than any Pokémon, so that the farthest pixel's lateness is bounded
    sPixels.count = PC_THROW_PIXELS;
    sPixels.size = 0.035f;
    for (u32 i = 0; i < PC_THROW_PIXELS; i++) {
        sPixels.pixels[i].at[0] = -3.0f + 0.15f * (float)(i % 40);
        sPixels.pixels[i].at[1] = 0.1f * (float)(i / 40);
    }
    sNone.size = sPixels.size;

    cues = Throw(3, true, false);
    Walk(&cues);
    cues = Throw(1, true, true);
    Walk(&cues);
    for (int shakes = 0; shakes <= PC_THROW_SHAKES; shakes++) {
        cues = Throw(shakes, false, false);
        Walk(&cues);
    }
    NothingKnown();
    FullMesh();
    return 0;
}
