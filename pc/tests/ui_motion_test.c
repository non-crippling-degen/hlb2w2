#include "../gx_backend.h"
#include "../ui_components.h"
#include "../ui_motion.h"
#include "../ui_space.h"
#include "check.h"
#include "constants/sound.h"
#include "gfl/sound.h"

static Uint64 ticks = 1000;
static bool reduced;
static u32 played, lastPlayed;

Uint64 SDL_GetTicks(void) {
    return ticks;
}

bool PcUi_ReducedMotion(void) {
    return reduced;
}

float PcUi_Ease(Uint64 since, unsigned milliseconds) {
    return reduced || ticks >= since + milliseconds ? 1 : ticks > since ? (float)(ticks - since) / milliseconds : 0;
}

void GFL_SndSEPlay(u32 se) {
    PcUi_SoundHeard();
    played++;
    lastPlayed = se;
}

static void Tick(void) {
    PcUi_SoundEndFrame();
    ticks += 16;
}

static void CheckTracks(void) {
    int key = 0;
    CHECK(PcUi_Shown(&key, 0, 0, 160) == 0);
    ticks += 80;
    CHECK(PcUi_Shown(&key, 0, 0, 160) == 0.5f);
    // Another part of the same thing is a thing of its own, and waits for its delay
    CHECK(PcUi_Shown(&key, 1, 40, 160) == 0);
    ticks += 80;
    CHECK(PcUi_Shown(&key, 0, 0, 160) == 1);
    CHECK(PcUi_Shown(&key, 1, 40, 160) == 0.25f);
    // A slow tick does not start it over; seven without it do
    ticks += 500;
    CHECK(PcUi_Shown(&key, 0, 0, 160) == 1);
    for (int i = 0; i < 7; i++)
        Tick();
    CHECK(PcUi_Shown(&key, 0, 0, 160) == 0);

    CHECK(PcUi_Glide(&key, 0, 10, 240) == 10);
    float last = 10;
    for (int i = 0; i < 20; i++) {
        ticks += 16;
        float value = PcUi_Glide(&key, 0, 50, 240);
        CHECK(value > last && value <= 50);
        last = value;
    }
    CHECK(last > 49.5f);

    CHECK(PcUi_Changed(&key, 0, 7, 100) == 0);
    ticks += 16;
    CHECK(PcUi_Changed(&key, 0, 8, 100) == 1);
    ticks += 50;
    CHECK(PcUi_Changed(&key, 0, 8, 100) == 0.5f);
    ticks += 50;
    CHECK(PcUi_Changed(&key, 0, 8, 100) == 0);

    reduced = true;
    int other = 0;
    CHECK(PcUi_Shown(&other, 0, 500, 160) == 1);
    PcUi_Glide(&other, 0, 1, 240);
    CHECK(PcUi_Glide(&other, 0, 9, 240) == 9);
    PcUi_Changed(&other, 0, 1, 100);
    CHECK(PcUi_Changed(&other, 0, 2, 100) == 0);
    reduced = false;

    // More things than there are places for stand still, at their ends
    static char many[400];
    for (int i = 0; i < 7; i++)
        Tick();
    for (u32 i = 0; i < sizeof(many); i++)
        PcUi_Shown(&many[i], 0, 0, 160);
    CHECK(PcUi_Shown(&many[399], 0, 0, 160) == 1);
}

static void CheckMove(void) {
    PcUiSpace space = { 0 };
    space.scene.width = 1280;
    space.scene.height = 720;
    PcUiSpace_Set(space);
    float x0, y0, x1, y1;
    PcUiSpace_ToClip(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, 0, 0, &x0, &y0);
    PcUiSpace_ToClip(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, 10, 20, &x1, &y1);
    PcGx.vertex_count = 1;
    PcGx.vertices[0] = PcGx.vertices[1] = PcGx.vertices[2] = (PcGxVertex){ .polygon = PC_GX_POLYGON_UI, .color = { 1, 1, 1, 1 } };
    PcGx.vertices[2].polygon = 0;
    PcUiMotion from = PcUi_MotionBegin();
    PcGx.vertex_count = 3;
    PcUi_MotionEnd(from, 10, 20);
    CHECK(PcGx.vertices[0].color[3] == 1 && PcGx.vertices[0].clip[0] == 0);
    CHECK(PcGx.vertices[1].color[3] == 1 && PcGx.vertices[1].clip[0] == x1 - x0 && PcGx.vertices[1].clip[1] == y1 - y0);
    // The game's own picture is not the port's to move
    CHECK(PcGx.vertices[2].color[3] == 1 && PcGx.vertices[2].clip[0] == 0);
}

static void CheckSounds(void) {
    PcUi_Sound(PC_UI_SOUND_BACK);
    Tick();
    CHECK(played == 0);
    Tick();
    CHECK(played == 1 && lastPlayed == SEQ_SE_CANCEL1);
    Tick();
    CHECK(played == 1);
    // The game answers the same key: before, in the same tick, and in the next
    GFL_SndSEPlay(SEQ_SE_DECIDE1);
    PcUi_Sound(PC_UI_SOUND_CHOOSE);
    Tick(), Tick();
    CHECK(played == 2);
    PcUi_Sound(PC_UI_SOUND_CHOOSE);
    GFL_SndSEPlay(SEQ_SE_DECIDE1);
    Tick(), Tick();
    CHECK(played == 3);
    PcUi_Sound(PC_UI_SOUND_CHOOSE);
    Tick();
    GFL_SndSEPlay(SEQ_SE_DECIDE1);
    Tick(), Tick();
    CHECK(played == 4);
}

int main(void) {
    CheckTracks();
    CheckMove();
    CheckSounds();
    return 0;
}
