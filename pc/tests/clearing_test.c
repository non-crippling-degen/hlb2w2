#include "../battle_world/world.h"
#include "check.h"
#include <SDL3/SDL.h>

static PcGxVertex vertices[512];
static u32 vertexCount;

static void Triangle(const float a[3], const float b[3], const float c[3]) {
    const float *corners[3] = { a, b, c };
    for (int i = 0; i < 3; i++) {
        PcGxVertex *v = &vertices[vertexCount++];
        SDL_zerop(v);
        SDL_memcpy(v->clip, corners[i], 3 * sizeof(float));
    }
}

static void Quad(const float a[3], const float b[3], const float c[3], const float d[3]) {
    Triangle(a, b, c);
    Triangle(a, c, d);
}

// A tuft: two crossed leaves, 0.5 to each side of its root and 1.5 high
static PcBwTuft Tuft(float x, float z) {
    const u32 first = vertexCount;
    for (int leaf = 0; leaf < 2; leaf++) {
        const float dx = leaf ? 0 : 0.5f, dz = leaf ? 0.5f : 0;
        Quad((float[3]){ x - dx, 0, z - dz }, (float[3]){ x + dx, 0, z + dz }, (float[3]){ x + dx, 1.5f, z + dz },
             (float[3]){ x - dx, 1.5f, z - dz });
    }
    return (PcBwTuft){ first, vertexCount - first, { x, 0, z } };
}

// Whether the list draws a vertex, and only once
static bool Drawn(const PcBwDraw *draws, u32 count, u32 vertex) {
    u32 times = 0;
    for (u32 i = 0; i < count; i++)
        times += vertex >= draws[i].first && vertex < draws[i].first + draws[i].count;
    CHECK(times <= 1);
    return times;
}

static bool Whole(const PcBwClearing *clearing, const PcBwTuft *tuft, bool drawn) {
    for (u32 v = tuft->first; v < tuft->first + tuft->count; v++)
        if (Drawn(clearing->draws, clearing->count, v) != drawn)
            return false;
    return true;
}

int main(void) {
    const float spot[3] = { 0, 0, 0 };
    // One eye on the player's side, one off to the right
    const float eyes[2][3] = { { 0, 3, 12 }, { 10, 4, 0 } };

    Quad((float[3]){ -30, 0, -30 }, (float[3]){ 30, 0, -30 }, (float[3]){ 30, 0, 30 }, (float[3]){ -30, 0, 30 });
    const u32 ground = vertexCount;
    // At the spot; rooted in the circle behind it; on each eye's way; at an eye; then ones that stay
    const float roots[][2] = { { 0, 0 }, { -1.5f, 0 }, { 0.6f, 4 }, { 5, -0.4f }, { 0.8f, 12 },
                               { -4, 0 }, { 0, -4 }, { 3, 5 }, { 1.5f, 9 } };
    enum { GONE = 5, TUFTS = SDL_arraysize(roots) };
    PcBwTuft tufts[2 * TUFTS];
    for (u32 i = 0; i < TUFTS; i++)
        tufts[i] = Tuft(roots[i][0], roots[i][1]);
    // The shadow under each, wider than its leaves, which goes only where they do
    for (u32 i = 0; i < TUFTS; i++) {
        const float x = roots[i][0], z = roots[i][1];
        const u32 first = vertexCount;
        Quad((float[3]){ x - 3, 0, z - 3 }, (float[3]){ x + 3, 0, z - 3 }, (float[3]){ x + 3, 0, z + 3 }, (float[3]){ x - 3, 0, z + 3 });
        tufts[TUFTS + i] = (PcBwTuft){ first, 6, { x, 0, z } };
    }
    const PcBwDraw draws[1] = { { 0, vertexCount, 0 } };
    PcBwPlaced map = { vertices, draws, 1, tufts, 2 * TUFTS };
    PcBwClearing clearing = { 0 };

    u32 count;
    CHECK(PcBwClearing_Draws(&clearing, &map, &count) == draws && count == 1);
    CHECK(PcBwClearing_Open(&clearing, &map, spot, eyes, 2));
    CHECK(PcBwClearing_Draws(&clearing, &map, &count) == clearing.draws && count == clearing.count);
    for (u32 i = 0; i < TUFTS; i++)
        CHECK(Whole(&clearing, &tufts[i], i >= GONE) && Whole(&clearing, &tufts[TUFTS + i], i >= GONE));
    for (u32 v = 0; v < ground; v++)
        CHECK(Drawn(clearing.draws, clearing.count, v));
    // The same grass that is no tuft stays, and then no eye sees the spot
    map.tuftCount = 0;
    CHECK(!PcBwClearing_Open(&clearing, &map, spot, eyes, 2));
    map.tuftCount = 2 * TUFTS;
    PcBwClearing_Close(&clearing);
    CHECK(PcBwClearing_Draws(&clearing, &map, &count) == draws && count == 1);

    // An eye under the ground
    const float buried[2][3] = { { 0, 3, 12 }, { 10, -2, 0 } };
    CHECK(!PcBwClearing_Open(&clearing, &map, spot, buried, 2));
    // An eye just over the ground, within reach of it
    const float low[1][3] = { { 0, 0.5f, 12 } };
    CHECK(!PcBwClearing_Open(&clearing, &map, spot, low, 1));

    // A fence across the first eye's way, and one that only stands near the second's lens
    const u32 before = vertexCount;
    PcBwDraw fenced[2] = { draws[0], { before, 6, 0 } };
    Quad((float[3]){ -2, 0, 6 }, (float[3]){ 2, 0, 6 }, (float[3]){ 2, 3, 6 }, (float[3]){ -2, 3, 6 });
    map.draws = fenced;
    map.drawCount = 2;
    CHECK(!PcBwClearing_Open(&clearing, &map, spot, eyes, 2));
    CHECK(PcBwClearing_Open(&clearing, &map, spot, eyes + 1, 1));
    vertexCount = before;
    Quad((float[3]){ 10.4f, 3, -1 }, (float[3]){ 10.4f, 3, 1 }, (float[3]){ 10.4f, 5, 1 }, (float[3]){ 10.4f, 5, -1 });
    CHECK(!PcBwClearing_Open(&clearing, &map, spot, eyes + 1, 1));
    CHECK(PcBwClearing_Open(&clearing, &map, spot, eyes, 1));
    PcBwClearing_Close(&clearing);

    // The placed vertices of a tuft are noted as one run with its root in battle space, others not at all
    static PcBwSnapshot snapshot;
    static PcBwTuft placed[PC_BW_TUFTS];
    PcBwLayout layout;
    PcBwLayout_For(&layout, PC_BW_SINGLE, false);
    const PcBwPlacement place = { .x = 100, .z = 200, .angle = 0.7f, .ground = 5 };
    snapshot.vertexCount = 12;
    PcBwSnapshot_AddTuft(&snapshot, 6, (float[3]){ 110, 5, 190 });
    u32 noted = 0;
    PcBwClearing_Note(&snapshot, &layout, &place, 3, 0, 3, placed, &noted);
    PcBwClearing_Note(&snapshot, &layout, &place, 6, 3, 6, placed, &noted);
    PcBwClearing_Note(&snapshot, &layout, &place, 9, 9, 3, placed, &noted);
    PcBwClearing_Note(&snapshot, &layout, &place, 12, 12, 3, placed, &noted);
    float root[3];
    PcBwPlace_ToBattle(&layout, &place, snapshot.tufts[0].root, root);
    CHECK(noted == 1 && placed[0].first == 3 && placed[0].count == 9);
    CHECK(!SDL_memcmp(placed[0].root, root, sizeof(root)));
    return 0;
}
