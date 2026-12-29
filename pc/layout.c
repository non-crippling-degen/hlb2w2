#include "layout.h"

static uint32_t Smaller(uint32_t limit, uint64_t wanted) {
    return wanted < limit ? (uint32_t)wanted : limit;
}

PcViewport PcViewport_Fit(uint32_t width, uint32_t height) {
    if (!width || !height)
        return (PcViewport){ 0 };
    // Each side is the whole of the drawable's, unless the other side holds the canvas's shape to less
    PcViewport fit = { .width = Smaller(width, (uint64_t)height * PC_CANVAS_WIDTH / PC_CANVAS_HEIGHT),
                       .height = Smaller(height, (uint64_t)width * PC_CANVAS_HEIGHT / PC_CANVAS_WIDTH) };
    fit.x = (width - fit.width) / 2;
    fit.y = (height - fit.height) / 2;
    return fit;
}

bool PcViewport_MapPointer(PcViewport viewport, float x, float y, float *canvas_x, float *canvas_y) {
    const float left = x - viewport.x, top = y - viewport.y;
    // Asked this way round, NaN is outside too, and so is everything in a viewport with no size
    const bool inside = left >= 0 && top >= 0 && left < viewport.width && top < viewport.height;
    if (inside) {
        *canvas_x = left * PC_CANVAS_WIDTH / viewport.width;
        *canvas_y = top * PC_CANVAS_HEIGHT / viewport.height;
    }
    return inside;
}
