#include "ui_space.h"

static PcUiSpace current = { 1280, 720, { 0, 0, 1280, 720 }, { 0, 0, 1280, 720 }, 1, 1 };
static PcUiAnchor group = PC_UI_ANCHOR_FRAME;

float PcUiSpace_ScaleOf(unsigned setting) {
    static const float scales[PC_UI_SCALES] = { 0.8f, 0.9f, 1.0f, 1.1f, 1.25f };
    return scales[setting < PC_UI_SCALES ? setting : 2];
}

PcUiSpace PcUiSpace_Make(uint32_t pixelWidth, uint32_t pixelHeight, float scale, bool integerScale) {
    PcUiSpace space = { pixelWidth, pixelHeight, { 0, 0, 0, 0 }, { 0, 0, 0, 0 }, 1, scale > 0 ? scale : 1 };
    if (!pixelWidth || !pixelHeight)
        return space;
    // The scene: the whole drawable, no narrower than 4:3 and no wider than 12:5, which takes in every "21:9"
    // display (2560 x 1080, 3440 x 1440, 3840 x 1600)
    uint32_t width = pixelWidth, height = pixelHeight;
    if ((uint64_t)width * 3 < (uint64_t)height * 4)
        height = (uint32_t)((uint64_t)width * 3 / 4);
    else if ((uint64_t)width * 5 > (uint64_t)height * 12)
        width = (uint32_t)((uint64_t)height * 12 / 5);
    space.scene = (PcViewport){ (pixelWidth - width) / 2, (pixelHeight - height) / 2, width, height };
    // The frame: 16:9, inside the scene
    PcViewport fit = PcViewport_Fit(width, height);
    if (integerScale) {
        uint32_t whole = width / PC_CANVAS_WIDTH < height / PC_CANVAS_HEIGHT ? width / PC_CANVAS_WIDTH : height / PC_CANVAS_HEIGHT;
        if (whole) {
            fit.width = PC_CANVAS_WIDTH * whole;
            fit.height = PC_CANVAS_HEIGHT * whole;
            fit.x = (width - fit.width) / 2;
            fit.y = (height - fit.height) / 2;
        }
    }
    space.frame = (PcViewport){ space.scene.x + fit.x, space.scene.y + fit.y, fit.width, fit.height };
    space.unit = (float)fit.width / PC_UI_SPACE_WIDTH;
    return space;
}

void PcUiSpace_Set(PcUiSpace space) {
    current = space;
    group = PC_UI_ANCHOR_FRAME;
}
const PcUiSpace *PcUiSpace_Get(void) {
    return &current;
}
PcUiAnchor PcUiSpace_Anchor(PcUiAnchor anchor) {
    PcUiAnchor before = group;
    group = anchor < PC_UI_ANCHOR_COUNT ? anchor : PC_UI_ANCHOR_FRAME;
    return before;
}
PcUiAnchor PcUiSpace_Current(void) {
    return group;
}

float PcUiSpace_PixelsPerUnit(const PcUiSpace *space, PcUiAnchor anchor) {
    return anchor == PC_UI_ANCHOR_FRAME ? space->unit : space->unit * space->scale;
}

// Where an anchor holds: the logical point of the design frame, and the pixel of the scene it is pinned to
static void Pin(const PcUiSpace *space, PcUiAnchor anchor, float logical[2], float pixel[2]) {
    if (anchor == PC_UI_ANCHOR_FRAME) {
        logical[0] = logical[1] = 0;
        pixel[0] = (float)space->frame.x;
        pixel[1] = (float)space->frame.y;
        return;
    }
    // Columns left, middle, right; rows top, middle, bottom
    unsigned index = (unsigned)anchor - PC_UI_ANCHOR_TOP_LEFT, column = index % 3, row = index / 3;
    logical[0] = column * PC_UI_SPACE_WIDTH / 2.0f;
    logical[1] = row * PC_UI_SPACE_HEIGHT / 2.0f;
    pixel[0] = space->scene.x + column * space->scene.width / 2.0f;
    pixel[1] = space->scene.y + row * space->scene.height / 2.0f;
}

void PcUiSpace_ToPixels(const PcUiSpace *space, PcUiAnchor anchor, float x, float y, float *pixelX, float *pixelY) {
    float logical[2], pixel[2], unit = PcUiSpace_PixelsPerUnit(space, anchor);
    Pin(space, anchor, logical, pixel);
    *pixelX = pixel[0] + (x - logical[0]) * unit;
    *pixelY = pixel[1] + (y - logical[1]) * unit;
}

void PcUiSpace_ToClip(const PcUiSpace *space, PcUiAnchor anchor, float x, float y, float *clipX, float *clipY) {
    float pixelX, pixelY;
    PcUiSpace_ToPixels(space, anchor, x, y, &pixelX, &pixelY);
    *clipX = space->scene.width ? (pixelX - space->scene.x) * 2 / space->scene.width - 1 : 0;
    *clipY = space->scene.height ? 1 - (pixelY - space->scene.y) * 2 / space->scene.height : 0;
}

void PcUiSpace_ToLogical(const PcUiSpace *space, PcUiAnchor anchor, float pixelX, float pixelY, float *x, float *y) {
    float logical[2], pixel[2], unit = PcUiSpace_PixelsPerUnit(space, anchor);
    Pin(space, anchor, logical, pixel);
    if (unit <= 0) {
        *x = *y = 0;
        return;
    }
    *x = logical[0] + (pixelX - pixel[0]) / unit;
    *y = logical[1] + (pixelY - pixel[1]) / unit;
}

void PcUiSpace_Visible(const PcUiSpace *space, PcUiAnchor anchor, float bounds[4]) {
    PcUiSpace_ToLogical(space, anchor, (float)space->scene.x, (float)space->scene.y, &bounds[0], &bounds[1]);
    PcUiSpace_ToLogical(space, anchor, (float)space->scene.x + space->scene.width,
                        (float)space->scene.y + space->scene.height, &bounds[2], &bounds[3]);
}

PcViewport PcUiSpace_ClipRect(const PcUiSpace *space, PcUiAnchor anchor, float x, float y, float width, float height) {
    float left, top, right, bottom;
    PcUiSpace_ToPixels(space, anchor, x, y, &left, &top);
    PcUiSpace_ToPixels(space, anchor, x + width, y + height, &right, &bottom);
    // Outward to whole pixels, so that nothing drawn inside the rectangle is cut
    float limits[2] = { (float)space->pixelWidth, (float)space->pixelHeight };
    left = left < 0 ? 0 : left > limits[0] ? limits[0] : left;
    right = right < 0 ? 0 : right > limits[0] ? limits[0] : right;
    top = top < 0 ? 0 : top > limits[1] ? limits[1] : top;
    bottom = bottom < 0 ? 0 : bottom > limits[1] ? limits[1] : bottom;
    uint32_t x0 = (uint32_t)left, y0 = (uint32_t)top;
    uint32_t x1 = (uint32_t)right + ((float)(uint32_t)right < right), y1 = (uint32_t)bottom + ((float)(uint32_t)bottom < bottom);
    return (PcViewport){ x0, y0, x1 > x0 ? x1 - x0 : 0, y1 > y0 ? y1 - y0 : 0 };
}

float PcUiSpace_SceneAspect(const PcUiSpace *space) {
    return space->scene.height ? (float)space->scene.width / space->scene.height : 16.0f / 9;
}

float PcUiSpace_PictureScale(const PcUiSpace *space) {
    if (!space->frame.width || !space->frame.height)
        return 1;
    float across = (float)space->scene.width * PC_CANVAS_WIDTH / ((float)space->frame.width * PC_PICTURE_WIDTH);
    float down = (float)space->scene.height / space->frame.height, scale = across < down ? across : down;
    return scale > 1 ? scale : 1;
}

bool PcUiSpace_ToCanvas(const PcUiSpace *space, float pixelX, float pixelY, float *canvasX, float *canvasY) {
    return PcViewport_MapPointer(space->frame, pixelX, pixelY, canvasX, canvasY);
}

void PcUiSpace_FrameClipToScene(const PcUiSpace *space, float *clipX, float *clipY) {
    if (!space->scene.width || !space->scene.height)
        return;
    // Both are centred on the same point of the drawable
    float centerX = space->scene.x + space->scene.width / 2.0f, centerY = space->scene.y + space->scene.height / 2.0f;
    float frameX = space->frame.x + space->frame.width / 2.0f, frameY = space->frame.y + space->frame.height / 2.0f;
    *clipX = (*clipX * space->frame.width / 2 + frameX - centerX) / (space->scene.width / 2.0f);
    *clipY = (*clipY * space->frame.height / 2 - (frameY - centerY)) / (space->scene.height / 2.0f);
}
