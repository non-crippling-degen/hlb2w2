#ifndef POKEBW2_PC_LAYOUT_H
#define POKEBW2_PC_LAYOUT_H

#include <stdbool.h>
#include <stdint.h>

// A provisional widescreen canvas for the host diagnostic, not a DS framebuffer size.
enum { PC_CANVAS_WIDTH = 384, PC_CANVAS_HEIGHT = 216 };
// Where the game's own 4:3 picture (256 by 192, drawn 288 by 216) stands in the canvas: its middle three quarters.
// Everything that places, extends or fills around that picture reads these.
enum { PC_PICTURE_X = 48, PC_PICTURE_WIDTH = 288 };

typedef struct PcViewport {
    uint32_t x, y, width, height;
} PcViewport;

PcViewport PcViewport_Fit(uint32_t width, uint32_t height);
bool PcViewport_MapPointer(PcViewport viewport, float x, float y, float *canvas_x, float *canvas_y);

#endif
