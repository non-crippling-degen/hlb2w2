// The steps the field's flights get: treads that lie level and risers that stand, with the game's picture on them over
// the same ground, and nothing else touched.
#include "../field_stairs.h"
#include "../gx_backend.h"
#include <SDL3/SDL.h>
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

// 16 x 16 of one painted step, a byte a texel: the light half of it above the dark
enum { AT = 0x4000, PALETTE = 0x40, WORD = AT | 3u << 16 | 1u << 20 | 1u << 23 | 4u << 26 };
static void DrawPicture(void) {
    for (int i = 0; i < 256; i++)
        PcGx.textures[AT * 8 + i] = i < 128 ? 1 : 2;
    PcGx.palettes[PALETTE * 16 + 2] = 0xff;
    PcGx.palettes[PALETTE * 16 + 3] = 0x7f;
    PcGx.palettes[PALETTE * 16 + 4] = 0x08;
    PcGx.palettes[PALETTE * 16 + 5] = 0x21;
}

static const float projection[4][4] = { { 1.5f, 0, 0, 0 }, { 0, 2, 0, 0 }, { 0, 0, -1.01f, -1 }, { 0, 0, -2, 0 } };
static const float up[3] = { 0, 1, 0 };

static void Add(float x, float y, float z, float u, float v) {
    PcGxVertex *to = &PcGx.vertices[PcGx.vertex_count++];
    *to = (PcGxVertex){
        .uv = { u, v }, .color = { 1, 1, 1, 1 }, .texture = WORD, .palette = PALETTE, .polygon = 0x1f0080
    };
    const float at[4] = { x, y, z, 1 };
    for (int j = 0; j < 4; j++)
        for (int i = 0; i < 4; i++)
            to->clip[j] += at[i] * projection[i][j];
}

// A flight 32 wide that rises 16 over a run of 16, its foot 100 away: four painted steps, v going down it. With away
// it comes down away from the camera.
static void AddFlight(float left, bool away) {
    static const float corner[6][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } };
    for (int i = 0; i < 6; i++) {
        const float across = corner[i][0], down = corner[i][1];
        Add(left + 32 * across, 16 - 16 * down, away ? -100 - 16 * down : -116 + 16 * down, 32 * across, 64 * down);
    }
}

static void At(const PcGxVertex *v, float at[3]) {
    at[0] = v->clip[0] / 1.5f;
    at[1] = v->clip[1] / 2;
    at[2] = -v->clip[3];
}

static bool Untouched(const PcGxVertex *before, u32 count) {
    return PcGx.vertex_count == count && !memcmp(PcGx.vertices, before, count * sizeof(*before));
}

int main(void) {
    DrawPicture();
    static PcGxVertex before[12];
    AddFlight(-16, false);
    memcpy(before, PcGx.vertices, 6 * sizeof(before[0]));

    PcFieldStairs_NoteTexture("other", WORD);
    PcFieldStairs_Give(0, projection, up);
    Check(Untouched(before, 6), "another texture's name changes nothing");

    SDL_Environment *environment = SDL_GetEnvironment();
    SDL_SetEnvironmentVariable(environment, "POKEBW2_FIELD_STAIRS", "0", true);
    PcFieldStairs_NoteTexture("kaidan01a", WORD);
    PcFieldStairs_Give(0, projection, up);
    Check(Untouched(before, 6), "switched off, the slope stays");
    SDL_UnsetEnvironmentVariable(environment, "POKEBW2_FIELD_STAIRS");

    PcGx.eye_capture = true;
    PcFieldStairs_NoteTexture("kaidan01a", WORD);
    PcFieldStairs_Give(0, projection, up);
    Check(Untouched(before, 6), "not when a battle takes the map");
    PcGx.eye_capture = false;

    // Folded along an edge, as the pieces of a winding stair are
    PcGx.vertex_count = 0;
    AddFlight(-16, false);
    Add(16, 16, -116, 32, 0);
    Add(40, 16, -100, 56, 64);
    Add(16, 0, -100, 32, 64);
    memcpy(before, PcGx.vertices, 9 * sizeof(before[0]));
    PcFieldStairs_NoteTexture("kaidan01a", WORD);
    PcFieldStairs_Give(0, projection, up);
    Check(Untouched(before, 9), "what is not a plain slope stays");

    PcGx.vertex_count = 0;
    AddFlight(-16, false);
    PcFieldStairs_NoteTexture("kaidan01a", WORD);
    PcFieldStairs_Give(0, projection, up);
    float treads = 0, risers = 0;
    u32 heights = 0, sides = 0;
    bool square = PcGx.vertex_count > 6, placed = true, light = true, painted = true;
    for (u32 i = 0; i + 2 < PcGx.vertex_count; i += 3) {
        const PcGxVertex *v = &PcGx.vertices[i];
        float at[3][3], a[3], b[3];
        for (int k = 0; k < 3; k++)
            At(&v[k], at[k]);
        for (int k = 0; k < 3; k++) {
            a[k] = at[1][k] - at[0][k];
            b[k] = at[2][k] - at[0][k];
        }
        const float n[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
        const float length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        const bool tread = fabsf(n[1]) > 0.999f * length, riser = fabsf(n[2]) > 0.999f * length,
                   side = fabsf(n[0]) > 0.999f * length;
        square &= tread || riser || side;
        sides += side;
        for (int k = 0; k < 3 && !side; k++) {
            // Across the flight the picture is where it was
            placed &= fabsf(v[k].uv[0] - at[k][0] - 16) < 0.02f && at[k][0] > -16.01f && at[k][0] < 16.01f;
            light &= fabsf(v[k].color[0] - (tread ? 1 : 0.78f)) < 0.01f && v[k].color[3] == 1;
            // A tread has the light half of the step, a riser the dark one
            painted &= tread ? v[k].uv[1] > -0.02f && v[k].uv[1] < 8.02f : v[k].uv[1] > 7.98f && v[k].uv[1] < 16.02f;
        }
        if (tread) {
            treads += fabsf(n[1]) / 2;
            const int step = (int)(at[0][1] / 4 + 0.5f);
            if (fabsf(at[0][1] - 4 * (float)step) < 0.01f && step >= 0 && step <= 3)
                heights |= 1u << step;
        } else if (riser) {
            risers += fabsf(n[2]) / 2;
        }
    }
    Check(square, "all of it lies level or stands upright");
    // Each at the foot of its part of the slope: none comes over where the walkers go
    Check(heights == (1u << 0 | 1u << 1 | 1u << 2 | 1u << 3), "a tread at each of the four painted steps");
    Check(fabsf(treads - 512) < 1, "the treads lie over the same ground as the slope did");
    Check(fabsf(risers - 512) < 1, "the risers make up the whole height");
    Check(placed && painted, "the game's texels, over the same ground");
    Check(light, "risers are darker");
    Check(sides > 0, "the flight is closed at its sides");

    // Seen from its head, the treads keep the whole painted step, light and dark
    PcGx.vertex_count = 0;
    AddFlight(-16, true);
    PcFieldStairs_NoteTexture("kaidan01a", WORD);
    PcFieldStairs_Give(0, projection, up);
    float most = 0;
    for (u32 i = 0; i + 2 < PcGx.vertex_count; i += 3) {
        const PcGxVertex *v = &PcGx.vertices[i];
        if (fabsf(v[0].clip[1] - v[1].clip[1]) < 0.01f && fabsf(v[0].clip[1] - v[2].clip[1]) < 0.01f)
            for (int k = 0; k < 3; k++)
                most = fmaxf(
                    most, fabsf(v[k].uv[1] - 8 * roundf(v[k].uv[1] / 8)) < 0.02f ? fabsf(v[k].uv[1] - v[0].uv[1]) : 99);
    }
    Check(fabsf(most - 16) < 0.02f, "a flight going away keeps its lines on the treads");

    const u32 count = PcGx.vertex_count;
    PcFieldStairs_Give(0, projection, up);
    Check(PcGx.vertex_count == count, "once for each time it is named");
    if (!failures)
        puts("field stairs: ok");
    return failures != 0;
}
