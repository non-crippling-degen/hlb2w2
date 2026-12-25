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
    // The tail: its tip on the speaker; its base 240 in from the window's end on the speaker's side, 60 wide (the
    // game's 64 and 16 of its pixels at 3.75); the tip held inside what can be seen
    float tip, base, from, to;
    PcSpeakerPoint_Tail(500.25f, 112, 1056, 240, 60, 0, 1280, &tip, &base);
    Near("tip on the speaker", tip, 500.25f, 1e-4f);
    Near("base at the left for a speaker on the left", base, 112 + 240 + 30, 1e-4f);
    PcSpeakerPoint_Tail(900, 112, 1056, 240, 60, 0, 1280, &tip, &base);
    Near("tip on a speaker on the right", tip, 900, 1e-4f);
    Near("base at the right for a speaker on the right", base, 112 + 1056 - 240 - 30, 1e-4f);
    PcSpeakerPoint_Tail(1400, 112, 1056, 240, 60, 0, 1280, &tip, &base);
    Near("tip inside the screen", tip, 1276, 1e-4f);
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
