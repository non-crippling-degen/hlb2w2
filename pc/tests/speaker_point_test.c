#include <math.h>
#include <stdio.h>

#include "../speaker_point.h"

static int failures;
static void Near(const char *what, float got, float want, float within) {
    if (fabsf(got - want) > within) {
        printf("%s: got %.3f, want %.3f\n", what, got, want);
        failures++;
    }
}

static void Whole(const char *what, int got, int want) {
    if (got != want) {
        printf("%s: %d, wanted %d\n", what, got, want);
        failures++;
    }
}

int main(void) {
    // A camera at (0, 0, 10) looking down -z, and a projection whose 4:3 picture is 2 wide at distance 1:
    // a point 1 to the right at distance 10 stands a tenth of the way from the middle to the right edge
    const float camera[12] = { 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, -10 };
    const float projection[16] = { 1, 0, 0, 0, 0, 4.0f / 3, 0, 0, 0, 0, -1, -1, 0, 0, -0.2f, 0 };
    float clip = 9, clipY = 9;
    const float right[3] = { 1, 0, 0 }, middle[3] = { 0, 3, 0 }, behind[3] = { 0, 0, 20 };
    if (!PcSpeakerPoint_Clip(camera, projection, right, &clip, &clipY))
        failures++;
    Near("a point to the right", clip, 0.1f, 1e-5f);
    PcSpeakerPoint_Clip(camera, projection, middle, &clip, &clipY);
    Near("a point above the middle", clip, 0, 1e-6f);
    Near("a point above the middle, up", clipY, 0.4f, 1e-5f);
    Near("up the screen is a smaller y", PcSpeakerPoint_PixelY(0.4f, (PcViewport){ 0, 0, 1280, 720 }, 1), 216, 1e-3f);
    if (PcSpeakerPoint_Clip(camera, projection, behind, &clip, &clipY)) {
        printf("a point behind the camera was given a place\n");
        failures++;
    }
    // The 4:3 picture's edges: at 16:9 the scale is (4/3)/(16/9) = 0.75, so they stand 480 from the middle of a
    // 1280-wide scene; at 4:3 they are the scene's edges; at 21:9 a wider scene is centred in the drawable
    const PcViewport wide = { 0, 0, 1280, 720 }, classic = { 0, 0, 1024, 768 }, ultra = { 0, 0, 2520, 1080 };
    const PcViewport offset = { 240, 0, 1920, 1080 };
    Near("16:9 right edge of 4:3", PcSpeakerPoint_Pixel(1, wide, 0.75f), 1120, 1e-3f);
    Near("16:9 left edge of 4:3", PcSpeakerPoint_Pixel(-1, wide, 0.75f), 160, 1e-3f);
    Near("16:9 middle", PcSpeakerPoint_Pixel(0, wide, 0.75f), 640, 1e-3f);
    Near("4:3 right edge", PcSpeakerPoint_Pixel(1, classic, 1), 1024, 1e-3f);
    Near("21:9 right edge of 4:3", PcSpeakerPoint_Pixel(1, ultra, (4.0f / 3) / (2520.0f / 1080)), 1260 + 720, 1e-2f);
    Near("a scene that starts 240 in", PcSpeakerPoint_Pixel(0.5f, offset, 0.75f), 240 + 960 + 360, 1e-3f);
    // The same point lands at the same fraction of the picture at every size: no fixed 256 by 192 or 16:9 in it
    Near("half way at 1024 x 768", (PcSpeakerPoint_Pixel(0.5f, classic, 1) - 512) / 512, 0.5f, 1e-6f);
    Near("half way at 16:9", (PcSpeakerPoint_Pixel(0.5f, wide, 0.75f) - 640) / 480, 0.5f, 1e-6f);
    // The tail (window 112 to 1168, base 60 wide, kept 26 from the ends, rise 200): the tip on the speaker; the base
    // under the tip, leaning a quarter of the way to the window's middle, by no more than half the rise
    float tip, base, from, to;
    PcSpeakerPoint_Tail(640, 112, 1056, 26, 60, 200, 0, 1280, &tip, &base);
    Near("tip on a speaker in the middle", tip, 640, 1e-4f);
    Near("base under a speaker in the middle", base, 640, 1e-4f);
    PcSpeakerPoint_Tail(500.25f, 112, 1056, 26, 60, 200, 0, 1280, &tip, &base);
    Near("tip on the speaker", tip, 500.25f, 1e-4f);
    Near("base leans to the middle", base, 500.25f + (640 - 500.25f) / 4, 1e-4f);
    // Crossing the middle: no jump. A step of the speaker moves the base by less than that step.
    float before = 0;
    for (int step = 0; step <= 400; step++) {
        float speaker = 440 + step;
        PcSpeakerPoint_Tail(speaker, 112, 1056, 26, 60, 200, 0, 1280, &tip, &base);
        Near("tip follows the speaker across the middle", tip, speaker, 1e-4f);
        if (step && (base - before < 0 || base - before > 1.0001f)) {
            printf("base jumps at speaker %.0f: %.3f to %.3f\n", speaker, before, base);
            failures++;
        }
        before = base;
    }
    // Never long and thin: the base is never farther across from the tip than half the rise while the tip is over
    // the window's straight edge
    for (float speaker = 220; speaker <= 1060; speaker += 7) {
        PcSpeakerPoint_Tail(speaker, 112, 1056, 26, 60, 200, 0, 1280, &tip, &base);
        if (fabsf(base - tip) > 100.0001f) {
            printf("tail leans %.1f at speaker %.0f\n", base - tip, speaker);
            failures++;
        }
    }
    // At the ends: the base stays clear of the cut corners, the tip inside what can be seen
    PcSpeakerPoint_Tail(20, 112, 1056, 26, 60, 200, 0, 1280, &tip, &base);
    Near("tip on a speaker left of the window", tip, 20, 1e-4f);
    Near("base held at the left end", base, 112 + 26 + 30, 1e-4f);
    PcSpeakerPoint_Tail(1400, 112, 1056, 26, 60, 200, 0, 1280, &tip, &base);
    Near("tip inside the screen", tip, 1276, 1e-4f);
    Near("base held at the right end", base, 112 + 1056 - 26 - 30, 1e-4f);
    // A short tail leans less
    PcSpeakerPoint_Tail(300, 112, 1056, 26, 60, 40, 0, 1280, &tip, &base);
    Near("base under a short tail", base, 320, 1e-4f);

    // Who speaks: the actor nearest the game's point, another before the player, and the same one while the point
    // stays with them
    const float point[3] = { 100, 8, 200 };
    PcSpeakerCandidate crowd[4] = { { { 100, 0, 212 }, true }, { { 104, 0, 196 }, false }, { { 132, 0, 200 }, false }, { { 400, 0, 400 }, false } };
    Whole("the nearest actor who is not the player", PcSpeakerPoint_Choose(point, crowd, 4, -1, NULL), 1);
    const float fromActor[3] = { point[0] - crowd[1].position[0], point[1] - crowd[1].position[1], point[2] - crowd[1].position[2] };
    // A passer-by comes nearer the point than the speaker: the speaker keeps the tail
    crowd[2].position[0] = 101;
    Whole("held against a passer-by", PcSpeakerPoint_Choose(point, crowd, 4, 1, fromActor), 1);
    Whole("chosen afresh the passer-by would win", PcSpeakerPoint_Choose(point, crowd, 4, -1, NULL), 2);
    // The speaker walks and the point goes with them: still held
    crowd[1].position[0] += 48;
    const float moved[3] = { point[0] + 48, point[1], point[2] };
    Whole("held while walking", PcSpeakerPoint_Choose(moved, crowd, 4, 1, fromActor), 1);
    // The point goes to someone else (the next speaker): the hold ends
    const float next[3] = { 400, 8, 404 };
    Whole("the next speaker", PcSpeakerPoint_Choose(next, crowd, 4, 1, fromActor), 3);
    // Only the player near: the player. Nobody near: nobody. A held index past the list: chosen afresh.
    PcSpeakerCandidate alone[2] = { { { 100, 0, 204 }, true }, { { 300, 0, 200 }, false } };
    Whole("the player when nobody else is near", PcSpeakerPoint_Choose(point, alone, 2, -1, NULL), 0);
    Whole("nobody near", PcSpeakerPoint_Choose(point, alone + 1, 1, -1, NULL), -1);
    Whole("a held actor who has left", PcSpeakerPoint_Choose(point, alone, 2, 7, fromActor), 0);
    // Another floor: height counts a quarter, so the actor on this floor wins over one straight above
    PcSpeakerCandidate floors[2] = { { { 100, 80, 200 }, false }, { { 110, 0, 204 }, false } };
    Whole("the actor on the same floor", PcSpeakerPoint_Choose(point, floors, 2, -1, NULL), 1);

    // Its rows: the whole base at the window, the point at the speaker, half as wide half way
    if (!PcSpeakerPoint_TailRow(400, 60, 500, 300, 300, 500, &from, &to))
        failures++;
    Near("row at the base, from", from, 370, 1e-4f);
    Near("row at the base, to", to, 430, 1e-4f);
    PcSpeakerPoint_TailRow(400, 60, 500, 300, 300, 400, &from, &to);
    Near("row half way, width", to - from, 30, 1e-4f);
    Near("row half way, middle", (from + to) / 2, 350, 1e-4f);
    PcSpeakerPoint_TailRow(400, 60, 500, 300, 300, 300, &from, &to);
    Near("row at the tip", from, 300, 1e-4f);
    Near("row at the tip, to", to, 300, 1e-4f);
    if (PcSpeakerPoint_TailRow(400, 60, 500, 300, 300, 299, &from, &to) || PcSpeakerPoint_TailRow(400, 60, 500, 300, 600, 550, &from, &to)) {
        printf("a row outside the tail was given\n");
        failures++;
    }
    if (failures)
        printf("%d failures\n", failures);
    return failures != 0;
}
