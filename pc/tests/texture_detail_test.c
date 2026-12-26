// The doubling of a scenery texture: flat stays flat, a repeating picture has no seam, a slanting edge is cut through
// its texels and an upright one is not moved.
#include "../texture_detail.h"
#include <stdio.h>

static int failures;
static void Check(bool good, const char *what) {
    if (!good) {
        fprintf(stderr, "FAILED: %s\n", what);
        failures++;
    }
}

enum { SIZE = 16 };
static const u32 dark = 0xff102030, light = 0xffe0d0c0;

int main(void) {
    static u32 from[SIZE * SIZE], moved[SIZE * SIZE], to[4 * SIZE * SIZE], other[4 * SIZE * SIZE];
    const bool yes[2] = { true, true }, no[2] = { false, false };
    for (int i = 0; i < SIZE * SIZE; i++)
        from[i] = light;
    PcTextureDetail_Double(from, SIZE, SIZE, no, no, to);
    bool same = true;
    for (int i = 0; i < 4 * SIZE * SIZE; i++)
        same &= to[i] == light;
    Check(same, "a flat picture stays flat");

    u32 seed = 1;
    for (int i = 0; i < SIZE * SIZE; i++) {
        seed = seed * 1103515245 + 12345;
        from[i] = 0xff000000 | (seed >> 8);
    }
    for (int y = 0; y < SIZE; y++)
        for (int x = 0; x < SIZE; x++)
            moved[y * SIZE + x] = from[((y + 3) % SIZE) * SIZE + (x + 5) % SIZE];
    PcTextureDetail_Double(from, SIZE, SIZE, yes, no, to);
    PcTextureDetail_Double(moved, SIZE, SIZE, yes, no, other);
    same = true;
    for (int y = 0; y < 2 * SIZE; y++)
        for (int x = 0; x < 2 * SIZE; x++)
            same &= other[y * 2 * SIZE + x] == to[((y + 6) % (2 * SIZE)) * 2 * SIZE + (x + 10) % (2 * SIZE)];
    Check(same, "a repeating picture is the same wherever it begins");

    for (int y = 0; y < SIZE; y++)
        for (int x = 0; x < SIZE; x++)
            from[y * SIZE + x] = x < 8 ? dark : light;
    PcTextureDetail_Double(from, SIZE, SIZE, no, no, to);
    Check(to[15] == dark && to[16] == light, "an upright edge stays where it was");

    for (int y = 0; y < SIZE; y++)
        for (int x = 0; x < SIZE; x++)
            from[y * SIZE + x] = x < y ? dark : light;
    PcTextureDetail_Double(from, SIZE, SIZE, no, no, to);
    // Texel (8, 8) is light and (7, 8) dark: the light one's lower left quarter is cut
    const u32 cut = to[17 * 2 * SIZE + 16] & 255;
    Check(cut > (dark & 255) && cut < (light & 255), "a slanting edge cuts its texels");
    Check(to[16 * 2 * SIZE + 17] == light, "and leaves their far quarters");
    if (!failures)
        puts("texture detail: ok");
    return failures != 0;
}
