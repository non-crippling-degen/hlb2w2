#include "check.h"
#include "layout.h"
#include <math.h>
#include <stdint.h>
#include <stdio.h>

// The window a size is shown in, and where a place of the window lands on the console's screens
int main(void) {
    static const struct {
        uint32_t width, height;
        PcViewport expected;
    } fits[] = {
        { 1920, 1080, { .x = 0, .y = 0, .width = 1920, .height = 1080 } },
        { 800, 600, { .x = 0, .y = 75, .width = 800, .height = 450 } },
        { 2560, 1080, { .x = 320, .y = 0, .width = 1920, .height = 1080 } },
    };
    for (unsigned i = 0; i < sizeof(fits) / sizeof(fits[0]); i++) {
        const PcViewport got = PcViewport_Fit(fits[i].width, fits[i].height), want = fits[i].expected;
        CHECK(got.x == want.x && got.y == want.y && got.width == want.width && got.height == want.height);
    }
    // A high-DPI window passes physical pixels to the same mapping used by presentation
    static const struct {
        uint32_t width, height;
        float x, y;
        bool inside;
        float screenX, screenY;
    } points[] = {
        { 1920, 1080, 960, 540, true, 192, 108 },
        { 800, 600, 0, 75, true, 0, 0 },
        { 800, 600, 400, 74, false, 0, 0 },
        { 800, 600, 800, 200, false, 0, 0 },
        { 800, 600, 400, 525, false, 0, 0 },
        { 800, 600, NAN, 100, false, 0, 0 },
        { 800, 600, INFINITY, 100, false, 0, 0 },
        { 2560, 1080, 319, 0, false, 0, 0 },
        { 2560, 1080, 1280, 540, true, 192, 108 },
        { 1600, 1200, 800, 600, true, 192, 108 },
        { 0, 1080, 0, 0, false, 0, 0 },
        { 1, 1, 0, 0, false, 0, 0 },
    };
    for (unsigned i = 0; i < sizeof(points) / sizeof(points[0]); i++) {
        float x = -1, y = -1;
        const PcViewport viewport = PcViewport_Fit(points[i].width, points[i].height);
        CHECK(PcViewport_MapPointer(viewport, points[i].x, points[i].y, &x, &y) == points[i].inside);
        CHECK(!points[i].inside || (x == points[i].screenX && y == points[i].screenY));
    }
    // The largest window there is does not overflow
    const PcViewport largest = PcViewport_Fit(UINT32_MAX, UINT32_MAX);
    CHECK(largest.width == UINT32_MAX && largest.height > 0 && largest.height < UINT32_MAX);
    puts("Viewport and pointer checks passed");
    return 0;
}
