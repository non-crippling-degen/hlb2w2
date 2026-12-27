#include "../ball_throw/ball_throw.h"
#include "../ball_throw/deploy.h"
#include "check.h"

#include <math.h>
#include <string.h>

static const float FROM[2][3] = { { -0.9f, -0.6f, 4.3f }, { 0.4f, 0.8f, -0.6f } }, TO[3] = { 0, 1.25f, 0.15f };
static const PcThrowView VIEW = { { 1.6f, 1.7f, 8 }, { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, -1 } };

// ball.c is not part of this test
void PcThrowBall_Colors(unsigned ball, float top[3], float mark[3]) {
    for (int i = 0; i < 3; i++) {
        top[i] = 0.2f + 0.01f * (float)ball;
        mark[i] = 0.6f;
    }
}

static float Distance(const float a[3], const float b[3]) {
    return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

// A Pokémon as large as can be, in the air, all of one colour or no two pixels alike
static void Fill(PcThrowPixels *pixels, bool plain) {
    pixels->count = PC_THROW_PIXELS;
    pixels->size = 1.0f / 30;
    for (u32 i = 0; i < pixels->count; i++) {
        PcThrowPixel *pixel = &pixels->pixels[i];
        pixel->at[0] = ((float)(i % 30) - 14.5f) * pixels->size;
        pixel->at[1] = 1.25f + ((float)(i / 30) + 0.5f) * pixels->size;
        for (int k = 0; k < 3; k++)
            pixel->color[k] = plain ? 1 : (float)(i % 7) / 7;
    }
}

static void Build(const PcSendCues *cues, const PcSendPose *pose, int foe, const PcThrowPixels *pixels, PcThrowMesh *mesh) {
    PcSendOut_Trail(cues, FROM[foe], TO, 4, &VIEW, mesh);
    PcSendOut_Light(cues, pose, 4, &VIEW, pixels, mesh);
}

int main(void) {
    static PcThrowPixels pixels;
    static PcThrowMesh mesh, again;
    PcSendPose pose, other;

    for (int foe = 0; foe < 2; foe++) {
        const int open = foe ? 25 : 48;
        float before[3];
        PcSendCues cues = { .now = 0, .open = -1, .foe = foe };

        // It leaves from where it is told, moves on without a jump, and is where it opens before it opens
        PcSendOut_At(&cues, FROM[foe], TO, &pose);
        CHECK(pose.ball.shown && Distance(pose.ball.at, FROM[foe]) < 0.001f);
        for (cues.now = 0; cues.now < open; cues.now++) {
            memcpy(before, pose.ball.at, sizeof(before));
            PcSendOut_At(&cues, FROM[foe], TO, &pose);
            CHECK(pose.ball.shown && pose.body == 1 && pose.ball.open == 0);
            CHECK(Distance(pose.ball.at, before) < 0.35f);
            CHECK(PcSendOut_Size(&cues) == 1);
        }
        CHECK(Distance(pose.ball.at, TO) < 0.001f);
        CHECK(fabsf(remainderf(pose.ball.spin, 360)) < 0.001f);

        // It hangs there for as long as the script likes, and opens at once if the script does not wait
        cues.now = 500;
        PcSendOut_At(&cues, FROM[foe], TO, &pose);
        CHECK(pose.ball.shown && pose.body == 1 && Distance(pose.ball.at, TO) < 0.001f);
        cues = (PcSendCues){ .now = 0, .open = 0, .foe = foe };
        PcSendOut_At(&cues, FROM[foe], TO, &pose);
        CHECK(pose.body == 0 && pose.ball.open > 0 && Distance(pose.ball.at, TO) < 0.001f);

        for (int plain = 0; plain < 2; plain++) {
            Fill(&pixels, plain);
            for (int now = 0; now <= open + 100; now++) {
                const int since = now - open;
                cues = (PcSendCues){ .now = now, .open = since >= 0 ? open : -1, .foe = foe };
                PcSendOut_At(&cues, FROM[foe], TO, &pose);
                PcSendOut_At(&cues, FROM[foe], TO, &other);
                CHECK(!memcmp(&pose, &other, sizeof(pose)));
                // The game's picture is hidden only while the port's stands for it
                CHECK(pose.body == (since >= 0 && since < PC_SEND_FORMED ? 0 : 1));

                mesh.count = again.count = 0;
                Build(&cues, &pose, foe, &pixels, &mesh);
                Build(&cues, &pose, foe, &pixels, &again);
                CHECK(mesh.count == again.count && !memcmp(mesh.vertices, again.vertices, mesh.count * sizeof(mesh.vertices[0])));
                CHECK(mesh.count % 3 == 0);
                // Each Pokémon has a mesh to itself. One that is all light, as the script has it, leaves room for four.
                CHECK(mesh.count < PC_THROW_VERTICES / (plain ? 4 : 2));
                for (u32 v = 0; v < mesh.count; v++)
                    CHECK(isfinite(mesh.vertices[v].at[0] + mesh.vertices[v].at[1] + mesh.vertices[v].at[2]) &&
                          mesh.vertices[v].color[3] == 1);
                if (since >= 60)
                    CHECK(!pose.ball.shown && mesh.count == 0);
            }
        }

        // Just before the game's picture takes over, the port's covers the whole of it
        cues = (PcSendCues){ .now = open + PC_SEND_FORMED - 1, .open = open, .foe = foe };
        Fill(&pixels, true);
        PcSendOut_At(&cues, FROM[foe], TO, &pose);
        mesh.count = 0;
        PcSendOut_Light(&cues, &pose, 4, &VIEW, &pixels, &mesh);
        for (u32 i = 0; i < pixels.count; i++) {
            const float *at = pixels.pixels[i].at;
            bool covered = false;
            for (u32 v = 0; v < mesh.count && !covered; v += 6)
                covered = mesh.vertices[v].at[2] == 0 && at[0] > mesh.vertices[v].at[0] && at[0] < mesh.vertices[v + 2].at[0] &&
                          at[1] > mesh.vertices[v].at[1] && at[1] < mesh.vertices[v + 2].at[1];
            CHECK(covered);
        }

        // Without its pixels there is still a burst, and a full mesh is left as it is
        cues.now = open + 5;
        PcSendOut_At(&cues, FROM[foe], TO, &pose);
        mesh.count = 0;
        PcSendOut_Light(&cues, &pose, 4, &VIEW, NULL, &mesh);
        CHECK(mesh.count > 0);
        mesh.count = PC_THROW_VERTICES;
        PcSendOut_Light(&cues, &pose, 4, &VIEW, &pixels, &mesh);
        CHECK(mesh.count == PC_THROW_VERTICES);
    }
    return 0;
}
