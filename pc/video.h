#ifndef POKEBW2_PC_VIDEO_H
#define POKEBW2_PC_VIDEO_H

#include "ui_space.h"
#include "layout.h"
#include <SDL3/SDL.h>

typedef struct PcPixel {
    Uint8 r, g, b, a;
} PcPixel;

typedef struct PcVideo {
    SDL_Window *window;
    SDL_GPUDevice *device;
    SDL_GPUTexture *canvas;
    SDL_GPUTransferBuffer *upload;
    bool claimed;
} PcVideo;

bool PcVideo_Init(PcVideo *video);
void PcVideo_Destroy(PcVideo *video);
// The pixels are one composed canvas. Future 3D and UI passes share this presentation surface.
bool PcVideo_Present(PcVideo *video, const PcPixel *pixels, bool *presented);
// A pointer position in window points as pixels of the drawable the frame's space was made for
bool PcVideo_PointerPixels(SDL_Window *window, float x, float y, float *pixelX, float *pixelY);
// ...and in the logical pixels of a group (the frame's, for a full-screen menu). Unlike MapPointer this answers
// outside the frame too: an anchored control may lie in the part of the scene beyond it.
bool PcVideo_PointerLogical(PcVideo *video, float x, float y, PcUiAnchor anchor, float *logicalX, float *logicalY);
// ...and in the game's own picture (384 x 216). False outside the frame.
bool PcVideo_MapPointer(PcVideo *video, float x, float y, float *canvas_x, float *canvas_y);

#endif
