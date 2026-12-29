// The captures the game takes of its own screen, to dim it, to fade from it or to lay something over it. The console's
// 256 by 192 pixels go back into its memory, and of the field a copy is kept that has all the window shows.
#include "gx_video_internal.h"
#include "nitro/host_gx.h"

// A picture to draw into and the buffer its pixels come back in
typedef struct {
    SDL_GPUTexture *color, *depth;
    SDL_GPUTransferBuffer *download;
    Uint32 width, height;
} Plate;
static struct {
    PcVideo *video;
    Plate console, wide;
    // One bright pixel of the game's own copy, by which a change the game makes to that copy is seen
    u32 probeAddress, probeValue;
} capture;

static void Release(SDL_GPUDevice *device, Plate *plate) {
    SDL_ReleaseGPUTexture(device, plate->color);
    SDL_ReleaseGPUTexture(device, plate->depth);
    SDL_ReleaseGPUTransferBuffer(device, plate->download);
    SDL_zerop(plate);
}

static bool Prepare(SDL_GPUDevice *device, Plate *plate, Uint32 width, Uint32 height) {
    if (plate->width == width && plate->height == height)
        return true;
    Release(device, plate);
    plate->color = PcGxVideo_Texture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
                                     width, height, 0);
    plate->depth = PcGxVideo_Texture(device, SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
                                     SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, width, height, 0);
    plate->download = PcGxVideo_Transfer(device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, width * height * 4);
    if (!plate->color || !plate->depth || !plate->download) {
        Release(device, plate);
        return false;
    }
    plate->width = width;
    plate->height = height;
    return true;
}

// Draws the last frame's game into a plate: mode 1 all of it, 2 its 3D layer alone
static void Expose(SDL_GPUDevice *device, SDL_GPUCommandBuffer *commands, const Plate *plate, Uint32 mode,
                   bool unscaled) {
    const SDL_GPUColorTargetInfo color = { .texture = plate->color,
                                           .clear_color = { 0, 0, 0, 1 },
                                           .load_op = SDL_GPU_LOADOP_CLEAR,
                                           .store_op = SDL_GPU_STOREOP_STORE };
    const SDL_GPUDepthStencilTargetInfo depth = { .texture = plate->depth,
                                                  .clear_depth = 1,
                                                  .load_op = SDL_GPU_LOADOP_CLEAR,
                                                  .store_op = SDL_GPU_STOREOP_DONT_CARE,
                                                  .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE,
                                                  .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE };
    PcGxPass to = { .commands = commands, .pass = SDL_BeginGPURenderPass(commands, &color, 1, &depth) };
    PcGxVideoCounters.passes++;
    PcGxFrame_Again(device, &to, plate->width, plate->height, mode, unscaled);
    SDL_EndGPURenderPass(to.pass);
}

// The picture that is on the screen, into the wide plate: of a window wider or taller than that goes, its middle
static void CopyScreen(SDL_GPUCommandBuffer *commands, const PcUiSpace *space) {
    PcViewport shown = space->scene;
    const Uint32 widest = space->frame.width ? capture.wide.width * space->frame.width / PC_CANVAS_WIDTH : shown.width;
    const Uint32 tallest = space->frame.height ? capture.wide.height * space->frame.height / PC_CANVAS_HEIGHT :
                           shown.height;
    if (shown.width > widest) {
        shown.x += (shown.width - widest) / 2;
        shown.width = widest;
    }
    if (shown.height > tallest) {
        shown.y += (shown.height - tallest) / 2;
        shown.height = tallest;
    }
    const SDL_GPUBlitInfo blit = {
        .source = { PcGxVideo_Targets()->color, 0, 0, shown.x, shown.y, shown.width, shown.height },
        .destination = { capture.wide.color, 0, 0, 0, 0, capture.wide.width, capture.wide.height },
        .load_op = SDL_GPU_LOADOP_DONT_CARE,
        .filter = SDL_GPU_FILTER_LINEAR,
    };
    SDL_BlitGPUTexture(commands, &blit);
}

static void Download(SDL_GPUCopyPass *copy, const Plate *plate) {
    const SDL_GPUTextureRegion from = { .texture = plate->color, .w = plate->width, .h = plate->height, .d = 1 };
    const SDL_GPUTextureTransferInfo to = { .transfer_buffer = plate->download };
    SDL_DownloadFromGPUTexture(copy, &from, &to);
}

// The console's pixels, 5 bits a channel, into the bank the capture was asked for
static bool Keep(SDL_GPUDevice *device, u32 bank, u32 offset) {
    const u8 *pixel = SDL_MapGPUTransferBuffer(device, capture.console.download, false);
    if (!pixel)
        return false;
    if (bank == 3)
        capture.probeValue = 0x8000;
    for (u32 i = 0; i < 256 * 192; i++, pixel += 4) {
        const u32 value = 0x8000u | pixel[0] >> 3 | (pixel[1] >> 3) << 5 | (pixel[2] >> 3) << 10;
        const u32 address = bank * 0x20000 + ((offset + i * 2) & 0x1ffff);
        PcGxLcdc[address] = value & 255;
        PcGxLcdc[address + 1] = value >> 8;
        if (bank == 3 && (value & 31) > (capture.probeValue & 31)) {
            capture.probeAddress = address;
            capture.probeValue = value;
        }
    }
    PcGxCapturedBanks |= 1u << bank;
    SDL_UnmapGPUTransferBuffer(device, capture.console.download);
    return true;
}

static bool KeepWide(SDL_GPUDevice *device) {
    const u8 *pixel = SDL_MapGPUTransferBuffer(device, capture.wide.download, false);
    if (!pixel)
        return false;
    PcGxWideCaptureWidth = capture.wide.width;
    PcGxWideCaptureHeight = capture.wide.height;
    for (u32 i = 0; i < PcGxWideCaptureWidth * PcGxWideCaptureHeight; i++, pixel += 4)
        PcGxWideCapture[i] = (u32)pixel[0] | (u32)pixel[1] << 8 | (u32)pixel[2] << 16;
    SDL_UnmapGPUTransferBuffer(device, capture.wide.download);
    PcGxWideCaptureValid = TRUE;
    PcGxWideCaptureVersion++;
    return true;
}

// mode: of the whole picture (1), which is on the screen already, or of the 3D layer by itself (2), which is drawn
// again
static bool Take(u32 bank, u32 offset, Uint32 mode, bool wide) {
    SDL_GPUDevice *device = capture.video->device;
    // As much of the scene as the window shows, a pixel of the canvas to a pixel
    const PcUiSpace *space = PcUiSpace_Get();
    Uint32 width = PC_CANVAS_WIDTH, height = PC_CANVAS_HEIGHT;
    if (space->frame.width && space->frame.height) {
        width = SDL_clamp((width * space->scene.width / space->frame.width + 1) & ~1u, width, PC_GX_CAPTURE_WIDEST);
        height = SDL_clamp((height * space->scene.height / space->frame.height + 1) & ~1u, height,
                           PC_GX_CAPTURE_TALLEST);
    }
    if (!Prepare(device, &capture.console, 256, 192) || (wide && !Prepare(device, &capture.wide, width, height)))
        return false;
    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(device);
    if (!commands)
        return false;
    if (wide && mode == 1)
        CopyScreen(commands, space);
    Expose(device, commands, &capture.console, mode, PcGx.capture_whole);
    // In the scene's own shape: the console's is what a capture's scale takes it back to
    if (wide && mode == 2)
        Expose(device, commands, &capture.wide, mode, true);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
    Download(copy, &capture.console);
    if (wide)
        Download(copy, &capture.wide);
    SDL_EndGPUCopyPass(copy);
    return PcGxVideo_Finish(device, commands) && Keep(device, bank, offset) && (!wide || KeepWide(device));
}

// The console's capture register: bits 16 and 17 are the bank, 18 and 19 where in it, 24 the 3D layer alone
static void OnCapture(u32 control) {
    const u32 bank = (control >> 16) & 3, offset = ((control >> 18) & 3) * 0x8000;
    if (!capture.video || !PcGxFrame_Drawn())
        return;
    if (bank == 3)
        PcGxWideCaptureValid = FALSE;
    // A bank the main display shows by itself, as on the title, which blends each frame into the one before for a blur:
    // the port draws the scene in its place, so nothing would read the capture, and the tick would wait for the GPU for
    // it
    if (((PcGxMainDisplay >> 16) & 15) == (2 | bank << 2)) {
        PcGxCapturedBanks &= ~(1u << bank);
        return;
    }
    if (!Take(bank, offset, control & 1u << 24 ? 2 : 1, bank == 3 && PcGx.wide_scene)) {
        PcGx.failed = true;
        SDL_snprintf(PcGx.error, sizeof(PcGx.error), "Screen capture failed: %s", SDL_GetError());
    }
    PcGx.capture_whole = false;
}

// Some of the field's scenes halve the brightness of what they captured, in the console's memory: the wide copy
// follows (src/ov036/fld3d_ci.c, EventFieldEffect_DimCaptureColor)
void PcGxCapture_Follow(void) {
    const u32 value = capture.probeValue, dimmed = (value & 0x8000) | ((value >> 1) & 0x3def);
    const u8 *now = &PcGxLcdc[capture.probeAddress];
    if (!PcGxWideCaptureValid || (value & 31) < 2 || (u32)(now[0] | now[1] << 8) != dimmed)
        return;
    for (u32 i = 0; i < PcGxWideCaptureWidth * PcGxWideCaptureHeight; i++)
        PcGxWideCapture[i] = (PcGxWideCapture[i] >> 1) & 0x7f7f7f;
    capture.probeValue = 0;
    PcGxWideCaptureVersion++;
}

void PcGxCapture_Begin(PcVideo *video) {
    capture.video = video;
    PcGx_SetCaptureCallback(OnCapture);
}

void PcGxCapture_Destroy(SDL_GPUDevice *device) {
    PcGx_SetCaptureCallback(NULL);
    Release(device, &capture.console);
    Release(device, &capture.wide);
    SDL_zero(capture);
}
