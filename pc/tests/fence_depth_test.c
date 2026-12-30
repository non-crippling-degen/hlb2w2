// The body the field's fences get: posts and rail each as thick as they should be, the picture unmoved on them, and
// nothing else touched.
#include "../fence_depth.h"
#include "../gx_backend.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

static int failures;
static void Check(bool good, const char *what) {
    if (!good) {
        fprintf(stderr, "FAILED: %s\n", what);
        failures++;
    }
}

// 32 x 16, a byte a texel, on its side: a post of 8 rows up to 11, a rail on it from 7, a strip at 27
enum { AT = 0x4000, PALETTE = 0x40, WORD = AT | 3u << 16 | 2u << 20 | 1u << 23 | 4u << 26 | 1u << 29 };
static void DrawPicture(void) {
    for (int y = 0; y < 16; y++)
        for (int x = 0; x < 32; x++) {
            const bool post = y >= 4 && y < 12 && x < 11, rail = x >= 7 && x < 11, strip = x >= 27 && x < 29;
            PcGx.textures[AT * 8 + y * 32 + x] = post || rail || strip;
        }
}

static const float projection[4][4] = { { 1.5f, 0, 0, 0 }, { 0, 2, 0, 0 }, { 0, 0, -1.01f, -1 }, { 0, 0, -2, 0 } };
static const float up[3] = { 0, 1, 0 };

static void Add(float x, float y, float z, float u, float v, u32 texture) {
    PcGxVertex *to = &PcGx.vertices[PcGx.vertex_count++];
    *to = (PcGxVertex){ .uv = { u, v }, .color = { 1, 1, 1, 1 }, .texture = texture, .palette = PALETTE, .polygon = 0x1f0080 };
    const float at[4] = { x, y, z, 1 };
    for (int j = 0; j < 4; j++)
        for (int i = 0; i < 4; i++)
            to->clip[j] += at[i] * projection[i][j];
}

// A card 64 long and 16 high, 100 away: u is the height, v runs along
static void AddFence(u32 texture) {
    static const float corner[6][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } };
    for (int i = 0; i < 6; i++)
        Add(-32 + 64 * corner[i][0], 16 * corner[i][1], -100, 16 * corner[i][1], 64 * corner[i][0], texture);
}

int main(void) {
    DrawPicture();
    static PcGxVertex before[12];
    AddFence(WORD + 0x100);
    AddFence(WORD);
    memcpy(before, PcGx.vertices, sizeof(before));
    PcFenceDepth_NoteTexture("other", WORD);
    PcFenceDepth_Give(0, projection, up);
    Check(PcGx.vertex_count == 12 && !memcmp(PcGx.vertices, before, sizeof(before)), "another texture's name changes nothing");

    PcFenceDepth_NoteTexture("t2_saku01", WORD);
    PcFenceDepth_Give(0, projection, up);
    Check(PcGx.vertex_count > 12 && PcGx.vertex_count < 1500, "a fence gets a body");
    Check(!memcmp(PcGx.vertices, before, sizeof(before)), "the game's own triangles stay");
    float post = 0, rail = 0, area[2] = { 0, 0 };
    bool inside = true, placed = true;
    for (u32 i = 12; i + 2 < PcGx.vertex_count; i += 3) {
        const PcGxVertex *v = &PcGx.vertices[i];
        float at[3][3];
        for (int k = 0; k < 3; k++) {
            at[k][2] = -v[k].clip[3];
            at[k][0] = v[k].clip[0] / 1.5f;
            at[k][1] = v[k].clip[1] / 2;
            const float away = fabsf(at[k][2] + 100);
            if (at[k][1] < 6.5f)
                post = fmaxf(post, away);
            else
                rail = fmaxf(rail, away);
            inside &= at[k][0] > -32.01f && at[k][0] < 32.01f && at[k][1] > -0.01f && at[k][1] < 11.01f;
        }
        // A front or a back: all of it as far from the middle
        if (fabsf(at[0][2] - at[1][2]) + fabsf(at[0][2] - at[2][2]) > 0.01f)
            continue;
        area[at[0][2] > -100] += fabsf((at[1][0] - at[0][0]) * (at[2][1] - at[0][1]) - (at[2][0] - at[0][0]) * (at[1][1] - at[0][1])) / 2;
        for (int k = 0; k < 3; k++)
            placed &= fabsf(v[k].uv[0] - at[k][1]) < 0.02f && fabsf(v[k].uv[1] - at[k][0] - 32) < 0.02f;
    }
    Check(post > 0.5f && rail > post + 0.1f, "posts and rail have each their thickness");
    Check(inside, "it stays within the card's outline");
    Check(placed, "the picture is where it was");
    // Four repeats, each with 4 x 16 texels of rail and 7 x 8 of post under it
    Check(fabsf(area[0] - 480) < 1 && fabsf(area[1] - 480) < 1, "front and back show every solid texel once");

    // The rail's texels taken out of the same place in memory, and put back
    static PcGxVertex whole[1500];
    const u32 count = PcGx.vertex_count;
    memcpy(whole, PcGx.vertices, count * sizeof(whole[0]));
    for (int back = 0; back < 2; back++) {
        for (int y = 0; y < 16 && !back; y++)
            memset(&PcGx.textures[AT * 8 + y * 32 + 7], 0, 4);
        if (back)
            DrawPicture();
        PcGx.vertex_count = 0;
        AddFence(WORD + 0x100);
        AddFence(WORD);
        PcFenceDepth_NoteTexture("t2_saku01", WORD);
        PcFenceDepth_Give(0, projection, up);
        const bool same = PcGx.vertex_count == count && !memcmp(PcGx.vertices, whole, count * sizeof(whole[0]));
        Check(same == back, back ? "a picture that comes back gets its body back" : "a picture that changes gets another body");
    }

    PcFenceDepth_Give(0, projection, up);
    Check(PcGx.vertex_count == count, "once for each time it is named");
    PcGx.eye_capture = true;
    PcFenceDepth_NoteTexture("t2_saku01", WORD);
    PcFenceDepth_Give(0, projection, up);
    Check(PcGx.vertex_count == count, "not when a battle takes the map");
    if (!failures)
        puts("fence depth: ok");
    return failures != 0;
}
