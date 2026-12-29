#include "ui_space.h"
#include "video.h"
#include "settings.h"

typedef char PcRequiresRGBA8Pixels[sizeof(PcPixel) == 4 ? 1 : -1];
enum { CANVAS_BYTES = PC_CANVAS_WIDTH * PC_CANVAS_HEIGHT * sizeof(PcPixel) };

static bool EnvironmentIs(const char *name, const char *value) {
    const char *set = SDL_getenv(name);
    return set && SDL_strcmp(set, value) == 0;
}

static bool OpenDevice(PcVideo *video) {
    // Test aid: POKEBW2_TEST_OFFSCREEN=1 keeps the window hidden; PcGxVideo_Present then renders without a swapchain.
    const SDL_WindowFlags hidden = EnvironmentIs("POKEBW2_TEST_OFFSCREEN", "1") ? SDL_WINDOW_HIDDEN : 0;
    video->window =
        SDL_CreateWindow("BW2 PC", 1280, 720, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | hidden);
    if (!video->window)
        return false;
    video->device =
        SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, EnvironmentIs("POKEBW2_GPU_DEBUG", "1"), "vulkan");
    if (!video->device)
        return false;
    if (SDL_strcmp(SDL_GetGPUDeviceDriver(video->device), "vulkan") != 0)
        return SDL_SetError("The PC target requires the Vulkan GPU backend");
    video->claimed = SDL_ClaimWindowForGPUDevice(video->device, video->window);
    return video->claimed &&
           SDL_SetGPUSwapchainParameters(video->device, video->window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR,
                                         EnvironmentIs("POKEBW2_VSYNC", "0") ? SDL_GPU_PRESENTMODE_IMMEDIATE
                                                                             : SDL_GPU_PRESENTMODE_VSYNC);
}

// The texture that holds the canvas and the buffer its pixels reach it through
static bool CreateCanvas(PcVideo *video) {
    const SDL_GPUTextureCreateInfo canvas = { .type = SDL_GPU_TEXTURETYPE_2D,
                                              .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                              .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
                                              .width = PC_CANVAS_WIDTH,
                                              .height = PC_CANVAS_HEIGHT,
                                              .layer_count_or_depth = 1,
                                              .num_levels = 1,
                                              .sample_count = SDL_GPU_SAMPLECOUNT_1 };
    const SDL_GPUTransferBufferCreateInfo upload = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
                                                     .size = CANVAS_BYTES };
    video->canvas = SDL_CreateGPUTexture(video->device, &canvas);
    if (!video->canvas)
        return false;
    video->upload = SDL_CreateGPUTransferBuffer(video->device, &upload);
    return video->upload != NULL;
}

bool PcVideo_Init(PcVideo *video) {
    *video = (PcVideo){ 0 };
    return OpenDevice(video) && CreateCanvas(video);
}

void PcVideo_Destroy(PcVideo *video) {
    if (video->device) {
        SDL_WaitForGPUIdle(video->device);
        if (video->upload)
            SDL_ReleaseGPUTransferBuffer(video->device, video->upload);
        if (video->canvas)
            SDL_ReleaseGPUTexture(video->device, video->canvas);
        if (video->claimed)
            SDL_ReleaseWindowFromGPUDevice(video->device, video->window);
        SDL_DestroyGPUDevice(video->device);
    }
    SDL_DestroyWindow(video->window);
    *video = (PcVideo){ 0 };
}

// Sends the staged pixels to the canvas and draws it, fitted, on black
static bool EncodePicture(PcVideo *video, SDL_GPUCommandBuffer *commands, SDL_GPUTexture *target, Uint32 width,
                          Uint32 height) {
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
    if (!copy)
        return false;
    const SDL_GPUTextureTransferInfo source = { .transfer_buffer = video->upload };
    const SDL_GPUTextureRegion canvas = {
        .texture = video->canvas, .w = PC_CANVAS_WIDTH, .h = PC_CANVAS_HEIGHT, .d = 1
    };
    SDL_UploadToGPUTexture(copy, &source, &canvas, true);
    SDL_EndGPUCopyPass(copy);

    // Cleared by a pass of its own: a fitted picture with no size still leaves defined contents
    const SDL_GPUColorTargetInfo black = {
        .texture = target, .clear_color = { 0, 0, 0, 1 }, .load_op = SDL_GPU_LOADOP_CLEAR,
        .store_op = SDL_GPU_STOREOP_STORE
    };
    SDL_GPURenderPass *clear = SDL_BeginGPURenderPass(commands, &black, 1, NULL);
    if (!clear)
        return false;
    SDL_EndGPURenderPass(clear);
    const PcViewport fit = PcSettings_Viewport(width, height);
    if (fit.width && fit.height) {
        const SDL_GPUBlitInfo blit = {
            .source = { .texture = video->canvas, .w = PC_CANVAS_WIDTH, .h = PC_CANVAS_HEIGHT },
            .destination = { .texture = target, .x = fit.x, .y = fit.y, .w = fit.width, .h = fit.height },
            .load_op = SDL_GPU_LOADOP_LOAD,
            .filter = SDL_GPU_FILTER_NEAREST,
        };
        SDL_BlitGPUTexture(commands, &blit);
    }
    return true;
}

bool PcVideo_Present(PcVideo *video, const PcPixel *pixels, bool *presented) {
    *presented = false;
    void *staged = SDL_MapGPUTransferBuffer(video->device, video->upload, true);
    if (!staged)
        return false;
    SDL_memcpy(staged, pixels, CANVAS_BYTES);
    SDL_UnmapGPUTransferBuffer(video->device, video->upload);

    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(video->device);
    if (!commands)
        return false;
    SDL_GPUTexture *swapchain = NULL;
    Uint32 width, height;
    const bool acquired =
        SDL_WaitAndAcquireGPUSwapchainTexture(commands, video->window, &swapchain, &width, &height);
    if (!acquired || !swapchain) {
        SDL_CancelGPUCommandBuffer(commands);
        // No picture to draw into while the window is minimised: wait, and not in a tight loop
        if (acquired)
            SDL_Delay(10);
        return acquired;
    }
    // Once a swapchain texture is acquired, the command buffer must be submitted, never cancelled.
    const bool drawn = EncodePicture(video, commands, swapchain, width, height);
    *presented = SDL_SubmitGPUCommandBuffer(commands) && drawn;
    return *presented;
}

bool PcVideo_PointerPixels(SDL_Window *window, float x, float y, float *pixelX, float *pixelY) {
    int width, height;
    // The pointer comes in window points; the space is in the pixels of what is drawn into, which on a HiDPI
    // display, or in a hidden test window of another size, are not the same
    const PcUiSpace *space = PcUiSpace_Get();
    if (!window || !SDL_GetWindowSize(window, &width, &height) || width <= 0 || height <= 0 || !space->pixelWidth)
        return false;
    *pixelX = x * space->pixelWidth / width;
    *pixelY = y * space->pixelHeight / height;
    return true;
}

bool PcVideo_PointerLogical(PcVideo *video, float x, float y, PcUiAnchor anchor, float *logicalX, float *logicalY) {
    float pixelX, pixelY;
    if (!PcVideo_PointerPixels(video->window, x, y, &pixelX, &pixelY))
        return false;
    PcUiSpace_ToLogical(PcUiSpace_Get(), anchor, pixelX, pixelY, logicalX, logicalY);
    return true;
}

bool PcVideo_MapPointer(PcVideo *video, float x, float y, float *canvas_x, float *canvas_y) {
    float pixelX, pixelY;
    return PcVideo_PointerPixels(video->window, x, y, &pixelX, &pixelY) &&
           PcUiSpace_ToCanvas(PcUiSpace_Get(), pixelX, pixelY, canvas_x, canvas_y);
}
