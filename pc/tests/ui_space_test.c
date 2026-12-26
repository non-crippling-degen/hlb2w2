#include "../ui_space.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition)                                                                                               \
    do {                                                                                                               \
        if (!(condition)) {                                                                                            \
            fprintf(stderr, "UI space check failed at line %d: %s\n", __LINE__, #condition);                          \
            return EXIT_FAILURE;                                                                                       \
        }                                                                                                              \
    } while (0)

static int Near(float a, float b) {
    return fabsf(a - b) < 0.01f;
}

int main(void) {
    float x, y, bounds[4];
    // 16:9: scene and frame are the whole drawable, a logical pixel is a pixel, whatever the UI scale
    PcUiSpace s = PcUiSpace_Make(1280, 720, 1, false);
    CHECK(s.scene.width == 1280 && s.scene.height == 720 && s.frame.width == 1280 && s.frame.x == 0 && Near(s.unit, 1));
    for (int anchor = 0; anchor < PC_UI_ANCHOR_COUNT; anchor++) {
        PcUiSpace_ToPixels(&s, (PcUiAnchor)anchor, 908, 488, &x, &y);
        CHECK(Near(x, 908) && Near(y, 488));
    }
    CHECK(Near(PcUiSpace_SceneAspect(&s), 16.0f / 9) && Near(PcUiSpace_PictureScale(&s), 1));

    // Every size the port is reviewed at: the frame is 16:9 and inside the scene, the scene has no bars between
    // 4:3 and 21:9, and a point goes to pixels and back for every anchor at every UI scale
    static const unsigned sizes[][2] = { { 1280, 720 },  { 1920, 1080 }, { 1280, 800 },  { 1920, 1200 }, { 2560, 1080 },
                                         { 2560, 1440 }, { 1024, 768 },  { 3024, 1964 }, { 3440, 1440 }, { 800, 600 } };
    for (unsigned i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        for (unsigned setting = 0; setting < PC_UI_SCALES; setting++) {
            float scale = PcUiSpace_ScaleOf(setting);
            s = PcUiSpace_Make(sizes[i][0], sizes[i][1], scale, false);
            float aspect = (float)sizes[i][0] / sizes[i][1];
            if (aspect >= 4.0f / 3 - 0.001f && aspect <= 12.0f / 5 + 0.001f)
                CHECK(s.scene.width == sizes[i][0] && s.scene.height == sizes[i][1] && !s.scene.x && !s.scene.y);
            CHECK(s.frame.x >= s.scene.x && s.frame.y >= s.scene.y &&
                  s.frame.x + s.frame.width <= s.scene.x + s.scene.width &&
                  s.frame.y + s.frame.height <= s.scene.y + s.scene.height);
            CHECK(abs((int)(s.frame.width * 9) - (int)(s.frame.height * 16)) <= 16);
            CHECK(s.frame.width == s.scene.width || s.frame.height == s.scene.height);
            for (int anchor = 0; anchor < PC_UI_ANCHOR_COUNT; anchor++) {
                float px, py;
                PcUiSpace_ToPixels(&s, (PcUiAnchor)anchor, 321.5f, 87.25f, &px, &py);
                PcUiSpace_ToLogical(&s, (PcUiAnchor)anchor, px, py, &x, &y);
                CHECK(Near(x, 321.5f) && Near(y, 87.25f));
                // The frame's coordinates never scale with the UI; an anchored group's do
                float unit = PcUiSpace_PixelsPerUnit(&s, (PcUiAnchor)anchor);
                CHECK(Near(unit, anchor == PC_UI_ANCHOR_FRAME ? s.unit : s.unit * scale));
            }
            // Corners stay pinned: a control 12 from the bottom right of the design frame is 12 scaled logical
            // pixels from the scene's bottom right corner
            float px, py;
            PcUiSpace_ToPixels(&s, PC_UI_ANCHOR_BOTTOM_RIGHT, 1268, 708, &px, &py);
            CHECK(Near(s.scene.x + s.scene.width - px, 12 * s.unit * scale) &&
                  Near(s.scene.y + s.scene.height - py, 12 * s.unit * scale));
            PcUiSpace_ToPixels(&s, PC_UI_ANCHOR_TOP_LEFT, 12, 12, &px, &py);
            CHECK(Near(px - s.scene.x, 12 * s.unit * scale) && Near(py - s.scene.y, 12 * s.unit * scale));
            PcUiSpace_ToPixels(&s, PC_UI_ANCHOR_CENTER, 640, 360, &px, &py);
            CHECK(Near(px, s.scene.x + s.scene.width / 2.0f) && Near(py, s.scene.y + s.scene.height / 2.0f));
            // What is visible of a group covers the whole scene, and nothing of the design frame is cut from the
            // frame group
            PcUiSpace_Visible(&s, PC_UI_ANCHOR_FRAME, bounds);
            CHECK(bounds[0] <= 0.01f && bounds[1] <= 0.01f && bounds[2] >= 1279.99f && bounds[3] >= 719.99f);
            PcUiSpace_Visible(&s, PC_UI_ANCHOR_BOTTOM_LEFT, bounds);
            CHECK(Near(bounds[0], 0) && Near(bounds[3], 720));
            CHECK(Near((bounds[2] - bounds[0]) * s.unit * scale, (float)s.scene.width));
        }
    }

    // Ultrawide: the scene is the whole 21:9 drawable and the frame is centred in it
    s = PcUiSpace_Make(2560, 1080, 1, false);
    CHECK(s.scene.width == 2560 && s.frame.width == 1920 && s.frame.x == 320 && Near(s.unit, 1.5f));
    PcUiSpace_Visible(&s, PC_UI_ANCHOR_FRAME, bounds);
    CHECK(Near(bounds[0], -213.33f) && Near(bounds[2], 1493.33f));
    // Wider than 12:5, and narrower than 4:3: bars, and only then
    s = PcUiSpace_Make(3840, 1080, 1, false);
    CHECK(s.scene.width == 2592 && s.scene.x == 624);
    s = PcUiSpace_Make(900, 1600, 1, false);
    CHECK(s.scene.width == 900 && s.scene.height == 675 && s.scene.y == 462);
    // 4:3: the frame is fitted by width; the scene is taller
    s = PcUiSpace_Make(1024, 768, 1, false);
    CHECK(s.frame.width == 1024 && s.frame.height == 576 && s.frame.y == 96 && Near(PcUiSpace_SceneAspect(&s), 4.0f / 3));
    // The console's 4:3 picture fills it; at 21:9 it is as high as the frame already
    CHECK(Near(PcUiSpace_PictureScale(&s), 4.0f / 3));
    s = PcUiSpace_Make(1720, 720, 1, false);
    CHECK(Near(PcUiSpace_PictureScale(&s), 1));

    // Pointer, drawing and clipping agree: a HiDPI window of 1280 x 720 points drawn at 2560 x 1440
    s = PcUiSpace_Make(2560, 1440, 1.25f, false);
    float windowX = 1000, windowY = 650, pixelX = windowX * 2560 / 1280, pixelY = windowY * 1440 / 720;
    PcUiSpace_ToLogical(&s, PC_UI_ANCHOR_BOTTOM_RIGHT, pixelX, pixelY, &x, &y);
    float backX, backY;
    PcUiSpace_ToPixels(&s, PC_UI_ANCHOR_BOTTOM_RIGHT, x, y, &backX, &backY);
    CHECK(Near(backX, pixelX) && Near(backY, pixelY));
    PcViewport clip = PcUiSpace_ClipRect(&s, PC_UI_ANCHOR_BOTTOM_RIGHT, x - 10, y - 10, 20, 20);
    CHECK(clip.x <= pixelX && clip.x + clip.width >= pixelX && clip.y <= pixelY && clip.y + clip.height >= pixelY);
    CHECK(clip.width >= 50 && clip.width <= 52);
    // A rectangle off the drawable is cut to nothing, not wrapped
    clip = PcUiSpace_ClipRect(&s, PC_UI_ANCHOR_FRAME, -500, -500, 100, 100);
    CHECK(clip.width == 0 && clip.height == 0);
    // The game's own picture is the frame
    s = PcUiSpace_Make(2560, 1080, 1, false);
    CHECK(PcUiSpace_ToCanvas(&s, 320, 0, &x, &y) && Near(x, 0) && Near(y, 0));
    CHECK(!PcUiSpace_ToCanvas(&s, 100, 500, &x, &y));
    x = 1;
    y = -1;
    PcUiSpace_FrameClipToScene(&s, &x, &y);
    CHECK(Near(x, 0.75f) && Near(y, -1));
    // Whole multiples of the game's picture when asked
    s = PcUiSpace_Make(1300, 800, 1, true);
    CHECK(s.frame.width == 1152 && s.frame.height == 648 && s.scene.width == 1300);
    // Nothing to draw into
    s = PcUiSpace_Make(0, 720, 1, false);
    CHECK(s.scene.width == 0 && s.frame.width == 0);
    // Every supported window and interface scale, every anchor: a point goes to pixels and back to itself, the
    // corners of what a group shows are the corners of the scene, a pointer over the frame lands in the game's
    // picture, and the frame's sides in clip space are where the frame stands in the scene. High-density windows
    // are these same sizes in pixels (the port only ever sees the drawable).
    static const uint32_t matrix[][2] = { { 1024, 768 },  { 1280, 720 },  { 1280, 800 },  { 1920, 1080 }, { 2560, 1080 },
                                          { 2048, 1536 }, { 2560, 1440 }, { 3840, 2160 }, { 5120, 2160 } };
    for (unsigned m = 0; m < sizeof(matrix) / sizeof(matrix[0]); m++)
        for (unsigned setting = 0; setting < PC_UI_SCALES; setting++) {
            s = PcUiSpace_Make(matrix[m][0], matrix[m][1], PcUiSpace_ScaleOf(setting), false);
            CHECK(s.frame.width * 9 == s.frame.height * 16 || s.frame.width * 9 / 16 == s.frame.height);
            CHECK(s.frame.x >= s.scene.x && s.frame.x + s.frame.width <= s.scene.x + s.scene.width);
            CHECK(s.frame.y >= s.scene.y && s.frame.y + s.frame.height <= s.scene.y + s.scene.height);
            for (int anchor = 0; anchor < PC_UI_ANCHOR_COUNT; anchor++) {
                static const float points[][2] = { { 0, 0 }, { 1280, 720 }, { 640, 360 }, { 112.5f, 696.25f } };
                for (unsigned p = 0; p < 4; p++) {
                    float px, py, bx, by;
                    PcUiSpace_ToPixels(&s, (PcUiAnchor)anchor, points[p][0], points[p][1], &px, &py);
                    PcUiSpace_ToLogical(&s, (PcUiAnchor)anchor, px, py, &bx, &by);
                    CHECK(Near(bx, points[p][0]) && Near(by, points[p][1]));
                }
                float bounds[4], left, top, right, bottom;
                PcUiSpace_Visible(&s, (PcUiAnchor)anchor, bounds);
                PcUiSpace_ToPixels(&s, (PcUiAnchor)anchor, bounds[0], bounds[1], &left, &top);
                PcUiSpace_ToPixels(&s, (PcUiAnchor)anchor, bounds[2], bounds[3], &right, &bottom);
                CHECK(fabsf(left - s.scene.x) < 0.51f && fabsf(top - s.scene.y) < 0.51f);
                CHECK(fabsf(right - (s.scene.x + s.scene.width)) < 0.51f && fabsf(bottom - (s.scene.y + s.scene.height)) < 0.51f);
                CHECK(PcUiSpace_PixelsPerUnit(&s, (PcUiAnchor)anchor) > 0);
            }
            float cx, cy;
            CHECK(PcUiSpace_ToCanvas(&s, s.frame.x + s.frame.width / 2.0f, s.frame.y + s.frame.height / 2.0f, &cx, &cy));
            CHECK(Near(cx, PC_CANVAS_WIDTH / 2.0f) && Near(cy, PC_CANVAS_HEIGHT / 2.0f));
            CHECK(!PcUiSpace_ToCanvas(&s, s.frame.x - 2.0f, s.frame.y + 1.0f, &cx, &cy) || s.frame.x == 0);
            float fx = -1, fy = 1, sx, sy;
            PcUiSpace_FrameClipToScene(&s, &fx, &fy);
            PcUiSpace_ToClip(&s, PC_UI_ANCHOR_FRAME, 0, 0, &sx, &sy);
            CHECK(Near(fx, sx) && Near(fy, sy));
        }
    // The game's 4:3 picture stands in the middle of the canvas
    CHECK(PC_PICTURE_X * 2 + PC_PICTURE_WIDTH == PC_CANVAS_WIDTH && PC_PICTURE_WIDTH * 3 == PC_CANVAS_HEIGHT * 4);
    puts("UI space: sizes, anchors, scales, pointer and clipping round trips passed");
    return EXIT_SUCCESS;
}
