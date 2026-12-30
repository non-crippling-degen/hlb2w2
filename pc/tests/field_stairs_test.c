// The steps the field's flights get: treads that lie level and risers that stand, with the game's picture on them over
// the same ground, and nothing else touched.
#include "../field_stairs.h"
#include "../gx_backend.h"
#include "../stair_pictures.h"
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
static float world[4][3] = { { 1, 0, 0 }, { 0, 1, 0 }, { 0, 0, 1 } };

// How far under the camera the ground is
static float under = 150;

static void Add(float x, float y, float z, float u, float v) {
    PcGxVertex *to = &PcGx.vertices[PcGx.vertex_count++];
    *to = (PcGxVertex){
        .uv = { u, v }, .color = { 1, 1, 1, 1 }, .texture = WORD, .palette = PALETTE, .polygon = 0x1f0080
    };
    const float at[4] = { x, y - under, z, 1 };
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
    at[1] = v->clip[1] / 2 + under;
    at[2] = -v->clip[3];
}

// How much ground the level triangles at a height cover, on one side of x = 16
static float Level(float height, bool right) {
    float area = 0;
    for (u32 i = 0; i + 2 < PcGx.vertex_count; i += 3) {
        float at[3][3];
        for (int k = 0; k < 3; k++)
            At(&PcGx.vertices[i + k], at[k]);
        if (fabsf(at[0][1] - height) < 0.01f && fabsf(at[1][1] - height) < 0.01f && fabsf(at[2][1] - height) < 0.01f &&
            (at[0][0] + at[1][0] + at[2][0] > 48) == right)
            area +=
                fabsf((at[1][0] - at[0][0]) * (at[2][2] - at[0][2]) - (at[2][0] - at[0][0]) * (at[1][2] - at[0][2])) /
                2;
    }
    return area;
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
    PcFieldStairs_Give(0, projection, world);
    Check(Untouched(before, 6), "another texture's name changes nothing");

    SDL_Environment *environment = SDL_GetEnvironment();
    SDL_SetEnvironmentVariable(environment, "POKEBW2_FIELD_STAIRS", "0", true);
    PcFieldStairs_NoteTexture("kaidan01a", WORD);
    PcFieldStairs_Give(0, projection, world);
    Check(Untouched(before, 6), "switched off, the slope stays");
    SDL_UnsetEnvironmentVariable(environment, "POKEBW2_FIELD_STAIRS");

    PcGx.eye_capture = true;
    PcFieldStairs_NoteTexture("kaidan01a", WORD);
    PcFieldStairs_Give(0, projection, world);
    Check(Untouched(before, 6), "not when a battle takes the map");
    PcGx.eye_capture = false;

    // Folded along an edge, as the pieces of a winding stair are. The second time its picture does not lie square on
    // it.
    for (int skewed = 0; skewed < 2; skewed++) {
        PcGx.vertex_count = 0;
        AddFlight(-16, false);
        Add(16, 16, -116, 32, 0);
        Add(40, 16, -100, 56, skewed ? 64 : 0);
        Add(16, 0, -100, 32, 64);
        memcpy(before, &PcGx.vertices[6], 3 * sizeof(before[0]));
        PcFieldStairs_NoteTexture("kaidan01a", WORD);
        PcFieldStairs_Give(0, projection, world);
        bool even = true, wound = true;
        for (int step = 0; step < 4; step++) {
            even &= fabsf(Level(4 * (float)step, false) - 128) < 0.1f;
            // Its triangle is 192 in plan, and as wide as it is high
            wound &= fabsf(Level(4 * (float)step, true) - 192 * (float)(2 * step + 1) / 16) < 0.1f;
        }
        Check(even, "the flight beside it has its steps");
        Check(skewed ? !memcmp(PcGx.vertices, before, 3 * sizeof(before[0])) : wound,
              skewed ? "what has its picture askew stays" : "the winding piece goes on with the same steps");
    }

    // A part of the flight that ends half way down a step, 160 in plan
    PcGx.vertex_count = 0;
    AddFlight(-16, false);
    Add(16, 16, -116, 32, 0);
    Add(48, 16, -116, 64, 0);
    Add(16, 6, -106, 32, 40);
    PcFieldStairs_NoteTexture("kaidan01a", WORD);
    PcFieldStairs_Give(0, projection, world);
    Check(!Level(0, true) && Level(4, true) > 1 &&
              fabsf(Level(4, true) + Level(8, true) + Level(12, true) - 160) < 0.1f,
          "a part that ends within a step has all its treads");

    // The top of a rail beside the steps, two wide
    PcGx.vertex_count = 0;
    AddFlight(-16, false);
    for (int i = 0; i < 6; i++)
        PcGx.vertices[i].clip[0] /= 16;
    memcpy(before, PcGx.vertices, 6 * sizeof(before[0]));
    PcFieldStairs_NoteTexture("kaidan01a", WORD);
    PcFieldStairs_Give(0, projection, world);
    Check(Untouched(before, 6), "a rail stays smooth");

    // A flight on part of a picture that shows other things too: its steps are 5 texels, and begin at the 12th
    {
        const PcStairs_Paint paint = { .zero = 27, .rate = 1.25f, .step = 5, .top = 12, .foot = 0 };
        static const float bright[15] = { 9, 9, 1, 1, 1, 9, 9, 9, 1, 1, 9, 9, 1, 1, 1 };
        Check(PcStairs_Count("kaidan01a") == 1 && fabsf(PcStairs_Count("c04_002") - 32 / 7.0f) < 1e-5f &&
                  !PcStairs_Count("grass"),
              "pictures of stairs are known by name");
        Check(PcStairs_Begin(bright, 15, 5, 10) == 0, "a step begins with its lighter half");
        bool each = true;
        for (int step = 0; step < 3; step++)
            each &= fabsf(PcStairs_StepAt(&paint, 12, 12 - 4 * (float)step) - (12 + 5 * (float)step)) < 0.01f;
        Check(each, "each step has its own part of the picture");
        Check(PcStairs_StepAt(&paint, 12, 20) == 12 && PcStairs_StepAt(&paint, 12, -8) == 22,
              "none has what lies past the flight");
    }

    PcGx.vertex_count = 0;
    AddFlight(-16, false);
    PcFieldStairs_NoteTexture("kaidan01a", WORD);
    PcFieldStairs_Give(0, projection, world);
    float treads = 0, risers = 0;
    float sides = 0;
    u32 heights = 0;
    bool square = PcGx.vertex_count > 6, placed = true, light = true, painted = true, low = true, behind = true;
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
        sides += side ? fabsf(n[0]) / 2 : 0;
        // A side comes up to the slope and no further
        for (int k = 0; k < 3 && side; k++)
            low &= at[k][1] < -at[k][2] - 100 + 0.01f;
        // As deep as the slope, but for a tenth of its own depth: the slope is where y + z is -100
        for (int k = 0; k < 3; k++) {
            const float far = -at[k][2], slope = far * (under + 100) / (under - at[k][1] + far);
            behind &= fabsf(2 / (1.01f - v[k].clip[2] / v[k].clip[3]) - (slope * 0.9f + far * 0.1f)) < 0.05f;
        }
        for (int k = 0; k < 3 && !side; k++) {
            // Across the flight the picture is where it was
            placed &= fabsf(v[k].uv[0] - at[k][0] - 16) < 0.02f && at[k][0] > -16.01f && at[k][0] < 16.01f;
            light &= fabsf(v[k].color[0] - (tread ? 1 : 0.78f)) < 0.01f && v[k].color[3] == 1;
            // A tread has the light half of the step, a riser the dark one
            const float row = v[k].uv[1] - 16 * floorf((v[0].uv[1] + v[1].uv[1] + v[2].uv[1]) / 48);
            painted &= tread ? row > -0.02f && row < 8.02f : row > 7.98f && row < 16.02f;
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
    // As high as a step all the way down, but for what would be under the ground
    Check(fabsf(sides - 2 * (16 * 4 - 8)) < 1, "the flight is closed at its sides, past all that shows of the steps");
    Check(low, "no side stands over the slope");
    Check(behind, "what the slope hid the steps hide, and what hid the slope hides them");

    // The same place in memory with its colours changed over: the light half of a step is now the other
    {
        static PcGxVertex first[256];
        const u32 count = PcGx.vertex_count;
        bool drawn[2];
        memcpy(first, PcGx.vertices, count * sizeof(first[0]));
        for (int turn = 0; turn < 2; turn++) {
            for (int i = 0; i < 2; i++) {
                u8 *color = &PcGx.palettes[PALETTE * 16 + 2 + i];
                const u8 kept = color[0];
                color[0] = color[2];
                color[2] = kept;
            }
            PcGx.vertex_count = 0;
            AddFlight(-16, false);
            PcFieldStairs_NoteTexture("kaidan01a", WORD);
            PcFieldStairs_Give(0, projection, world);
            drawn[turn] = PcGx.vertex_count == count && !memcmp(PcGx.vertices, first, count * sizeof(first[0]));
        }
        Check(!drawn[0], "a picture that changes is looked at again");
        Check(drawn[1], "and is as before when it changes back");
    }

    // A flight that the map has twice is closed at its sides all the same
    PcGx.vertex_count = 0;
    AddFlight(-16, false);
    AddFlight(-16, false);
    PcFieldStairs_NoteTexture("kaidan01a", WORD);
    PcFieldStairs_Give(0, projection, world);
    int closing = 0;
    for (u32 i = 0; i + 2 < PcGx.vertex_count; i += 3) {
        const PcGxVertex *v = &PcGx.vertices[i];
        closing += fabsf(v[1].clip[0] - v[0].clip[0]) < 0.01f && fabsf(v[2].clip[0] - v[0].clip[0]) < 0.01f;
    }
    Check(closing == 8, "each copy of a doubled flight has its sides");

    // Where the map's next piece begins, or half a tile past that, the flight goes on and has no side
    for (int past = -8; past <= 8; past += 8) {
        PcGx.vertex_count = 0;
        AddFlight(-16, false);
        world[3][0] = (float)(16 - 512 - past);
        PcFieldStairs_NoteTexture("kaidan01a", WORD);
        PcFieldStairs_Give(0, projection, world);
        world[3][0] = 0;
        int ends[2] = { 0, 0 };
        for (u32 i = 0; i + 2 < PcGx.vertex_count; i += 3) {
            const PcGxVertex *v = &PcGx.vertices[i];
            if (fabsf(v[1].clip[0] - v[0].clip[0]) < 0.01f && fabsf(v[2].clip[0] - v[0].clip[0]) < 0.01f)
                ends[v[0].clip[0] > 0]++;
        }
        Check(ends[0] == 2 && ends[1] == (past < 0 ? 2 : 0), "no side where the next piece of the map goes on");
    }

    // One on whose slope six and a half steps are painted, in two halves that differ a little: it has as many steps
    // wherever the camera is
    {
        u32 most_steps = 0, fewest_steps = ~0u;
        for (int moved = 0; moved < 200; moved++) {
            PcGx.vertex_count = 0;
            under = 150 + (float)moved * 0.037f;
            for (int half = 0; half < 2; half++) {
                const float head = half ? 0 : 24, down = (half ? 3.26f : 3.19f) * 16, z = half ? -124 : -148;
                static const float corner[6][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } };
                for (int i = 0; i < 6; i++)
                    Add(-16 + 32 * corner[i][0], head - 24 * corner[i][1], z + 24 * corner[i][1], 32 * corner[i][0],
                        down * corner[i][1]);
            }
            PcFieldStairs_NoteTexture("kaidan01a", WORD);
            PcFieldStairs_Give(0, projection, world);
            float levels[16];
            u32 steps = 0;
            for (u32 i = 0; i + 2 < PcGx.vertex_count; i += 3) {
                float at[3][3];
                for (int k = 0; k < 3; k++)
                    At(&PcGx.vertices[i + k], at[k]);
                if (fabsf(at[0][1] - at[1][1]) > 0.01f || fabsf(at[0][1] - at[2][1]) > 0.01f)
                    continue;
                u32 known = 0;
                while (known < steps && fabsf(levels[known] - at[0][1]) > 0.1f)
                    known++;
                if (known == steps && steps < 16)
                    levels[steps++] = at[0][1];
            }
            most_steps = SDL_max(most_steps, steps);
            fewest_steps = SDL_min(fewest_steps, steps);
        }
        Check(most_steps == 6 && fewest_steps == 6, "a flight has as many steps wherever the camera is");
        under = 150;
    }

    // Seen from its head, the treads keep the whole painted step, light and dark
    PcGx.vertex_count = 0;
    AddFlight(-16, true);
    PcFieldStairs_NoteTexture("kaidan01a", WORD);
    PcFieldStairs_Give(0, projection, world);
    float most = 0;
    for (u32 i = 0; i + 2 < PcGx.vertex_count; i += 3) {
        const PcGxVertex *v = &PcGx.vertices[i];
        if (fabsf(v[0].clip[1] - v[1].clip[1]) < 0.01f && fabsf(v[0].clip[1] - v[2].clip[1]) < 0.01f)
            for (int k = 0; k < 3; k++)
                most = fmaxf(
                    most, fabsf(v[k].uv[1] - 8 * roundf(v[k].uv[1] / 8)) < 0.02f ? fabsf(v[k].uv[1] - v[0].uv[1]) : 99);
    }
    Check(fabsf(most - 16) < 0.02f, "a flight going away keeps its lines on the treads");

    // From so low that its treads hardly show, the risers have some of the light half, as light as it was
    PcGx.vertex_count = 0;
    under = 20;
    AddFlight(-16, false);
    PcFieldStairs_NoteTexture("kaidan01a", WORD);
    PcFieldStairs_Give(0, projection, world);
    float lit = 0, dark = 0;
    for (u32 i = 0; i + 2 < PcGx.vertex_count; i += 3) {
        const PcGxVertex *v = &PcGx.vertices[i];
        float at[3][3];
        for (int k = 0; k < 3; k++)
            At(&v[k], at[k]);
        if (fabsf(at[0][2] - at[1][2]) > 0.01f || fabsf(at[0][2] - at[2][2]) > 0.01f)
            continue;
        const float row = fmodf((v[0].uv[1] + v[1].uv[1] + v[2].uv[1]) / 3, 16);
        *(row < 8 ? &lit : &dark) +=
            fabsf((at[1][0] - at[0][0]) * (at[2][1] - at[0][1]) - (at[2][0] - at[0][0]) * (at[1][1] - at[0][1])) / 2;
        Check(fabsf(v->color[0] - (row < 8 ? 1 : 0.78f)) < 0.01f, "only the dark half is darker");
    }
    Check(lit > 100 && dark > 256 && fabsf(lit + dark - 512) < 1, "risers seen from low down are light at the top");
    under = 150;

    const u32 count = PcGx.vertex_count;
    PcFieldStairs_Give(0, projection, world);
    Check(PcGx.vertex_count == count, "once for each time it is named");
    if (!failures)
        puts("field stairs: ok");
    return failures != 0;
}
