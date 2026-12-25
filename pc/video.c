#include "ui_space.h"
#include "video.h"
#include "settings.h"

typedef char PcRequiresRGBA8Pixels[sizeof(PcPixel) == 4 ? 1 : -1];

bool PcVideo_Init(PcVideo *video) {
    *video = (PcVideo){ 0 };
    // Test aid: POKEBW2_TEST_OFFSCREEN=1 keeps the window hidden; PcGxVideo_Present then renders without a swapchain.
    const char *offscreen = SDL_getenv("POKEBW2_TEST_OFFSCREEN");
    SDL_WindowFlags hidden = offscreen && SDL_strcmp(offscreen, "1") == 0 ? SDL_WINDOW_HIDDEN : 0;
    video->window =
        SDL_CreateWindow("BW2 PC", 1280, 720, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY | hidden);
    if (!video->window) {
        return false;
    }
    const char *gpu_debug = SDL_getenv("POKEBW2_GPU_DEBUG");
    video->device =
        SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, gpu_debug && SDL_strcmp(gpu_debug, "1") == 0, "vulkan");
    if (!video->device) {
        return false;
    }
    if (SDL_strcmp(SDL_GetGPUDeviceDriver(video->device), "vulkan") != 0) {
        return SDL_SetError("The PC target requires the Vulkan GPU backend");
    }
    if (!SDL_ClaimWindowForGPUDevice(video->device, video->window)) {
        return false;
    }
    video->claimed = true;
    const char *vsync = SDL_getenv("POKEBW2_VSYNC");
    SDL_GPUPresentMode mode =
        vsync && SDL_strcmp(vsync, "0") == 0 ? SDL_GPU_PRESENTMODE_IMMEDIATE : SDL_GPU_PRESENTMODE_VSYNC;
    if (!SDL_SetGPUSwapchainParameters(video->device, video->window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, mode)) {
        return false;
    }
    SDL_GPUTextureCreateInfo texture_info = {
        .type = SDL_GPU_TEXTURETYPE_2D,
        .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
        .width = PC_CANVAS_WIDTH,
        .height = PC_CANVAS_HEIGHT,
        .layer_count_or_depth = 1,
        .num_levels = 1,
        .sample_count = SDL_GPU_SAMPLECOUNT_1,
    };
    video->canvas = SDL_CreateGPUTexture(video->device, &texture_info);
    if (!video->canvas) {
        return false;
    }
    SDL_GPUTransferBufferCreateInfo upload_info = {
        .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
        .size = PC_CANVAS_WIDTH * PC_CANVAS_HEIGHT * sizeof(PcPixel),
    };
    video->upload = SDL_CreateGPUTransferBuffer(video->device, &upload_info);
    return video->upload != NULL;
}

void PcVideo_Destroy(PcVideo *video) {
    if (video->device) {
        SDL_WaitForGPUIdle(video->device);
        if (video->upload) {
            SDL_ReleaseGPUTransferBuffer(video->device, video->upload);
        }
        if (video->canvas) {
            SDL_ReleaseGPUTexture(video->device, video->canvas);
        }
        if (video->claimed) {
            SDL_ReleaseWindowFromGPUDevice(video->device, video->window);
        }
        SDL_DestroyGPUDevice(video->device);
    }
    SDL_DestroyWindow(video->window);
    *video = (PcVideo){ 0 };
}

bool PcVideo_Present(PcVideo *video, const PcPixel *pixels, bool *presented) {
    *presented = false;
    void *mapped = SDL_MapGPUTransferBuffer(video->device, video->upload, true);
    if (!mapped) {
        return false;
    }
    SDL_memcpy(mapped, pixels, PC_CANVAS_WIDTH * PC_CANVAS_HEIGHT * sizeof(PcPixel));
    SDL_UnmapGPUTransferBuffer(video->device, video->upload);

    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(video->device);
    if (!commands) {
        return false;
    }
    SDL_GPUTexture *swapchain = NULL;
    Uint32 width, height;
    if (!SDL_WaitAndAcquireGPUSwapchainTexture(commands, video->window, &swapchain, &width, &height)) {
        SDL_CancelGPUCommandBuffer(commands);
        return false;
    }
    if (!swapchain) {
        SDL_CancelGPUCommandBuffer(commands);
        SDL_Delay(10);
        return true;
    }
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
    if (!copy) {
        // Once a swapchain texture is acquired, the command buffer must be submitted, never cancelled.
        SDL_SubmitGPUCommandBuffer(commands);
        return false;
    }
    SDL_GPUTextureTransferInfo source = { .transfer_buffer = video->upload };
    SDL_GPUTextureRegion destination = {
        .texture = video->canvas, .w = PC_CANVAS_WIDTH, .h = PC_CANVAS_HEIGHT, .d = 1
    };
    SDL_UploadToGPUTexture(copy, &source, &destination, true);
    SDL_EndGPUCopyPass(copy);

    PcViewport viewport = PcSettings_Viewport(width, height);
    SDL_GPUBlitInfo blit = {
        .source = { .texture = video->canvas, .w = PC_CANVAS_WIDTH, .h = PC_CANVAS_HEIGHT },
        .destination = { .texture = swapchain,
                         .x = viewport.x,
                         .y = viewport.y,
                         .w = viewport.width,
                         .h = viewport.height },
        .load_op = SDL_GPU_LOADOP_CLEAR,
        .clear_color = { 0, 0, 0, 1 },
        .filter = SDL_GPU_FILTER_NEAREST,
    };
    if (viewport.width && viewport.height) {
        SDL_BlitGPUTexture(commands, &blit);
    } else {
        // A sub-pixel fitted viewport still needs initialized swapchain contents.
        SDL_GPUColorTargetInfo target = {
            .texture = swapchain,
            .clear_color = { 0, 0, 0, 1 },
            .load_op = SDL_GPU_LOADOP_CLEAR,
            .store_op = SDL_GPU_STOREOP_STORE,
        };
        SDL_GPURenderPass *clear = SDL_BeginGPURenderPass(commands, &target, 1, NULL);
        if (!clear) {
            SDL_SubmitGPUCommandBuffer(commands);
            return false;
        }
        SDL_EndGPURenderPass(clear);
    }
    if (!SDL_SubmitGPUCommandBuffer(commands)) {
        return false;
    }
    *presented = true;
    return true;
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
