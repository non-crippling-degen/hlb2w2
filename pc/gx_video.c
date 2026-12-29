// The renderer's life, what it draws into, and a frame's way to the window or into a screenshot.
#include "gx_video_internal.h"
#include "dex_skin.h"
#include "settings.h"
#include "texture_detail.h"

PcGxVideoStats PcGxVideoCounters;

static PcGxTargets targets;
// One buffer, kept: a new one for each picture was never given back to the system while the game ran
static struct {
    SDL_GPUTransferBuffer *download;
    Uint32 size;
} shot;

const PcGxTargets *PcGxVideo_Targets(void) {
    return &targets;
}

SDL_GPUTexture *PcGxVideo_Texture(SDL_GPUDevice *device, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage,
                                  Uint32 width, Uint32 height, unsigned samples) {
    static const SDL_GPUSampleCount counts[] = { SDL_GPU_SAMPLECOUNT_1, SDL_GPU_SAMPLECOUNT_2, SDL_GPU_SAMPLECOUNT_4 };
    const SDL_GPUTextureCreateInfo info = { .format = format,
                                            .usage = usage,
                                            .width = width,
                                            .height = height,
                                            .layer_count_or_depth = 1,
                                            .num_levels = 1,
                                            .sample_count = counts[samples] };
    return SDL_CreateGPUTexture(device, &info);
}

SDL_GPUBuffer *PcGxVideo_Buffer(SDL_GPUDevice *device, SDL_GPUBufferUsageFlags usage, Uint32 size) {
    const SDL_GPUBufferCreateInfo info = { .usage = usage, .size = size };
    return SDL_CreateGPUBuffer(device, &info);
}

SDL_GPUTransferBuffer *PcGxVideo_Transfer(SDL_GPUDevice *device, SDL_GPUTransferBufferUsage usage, Uint32 size) {
    const SDL_GPUTransferBufferCreateInfo info = { .usage = usage, .size = size };
    return SDL_CreateGPUTransferBuffer(device, &info);
}

bool PcGxVideo_Finish(SDL_GPUDevice *device, SDL_GPUCommandBuffer *commands) {
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
    if (!fence)
        return false;
    const bool finished = SDL_WaitForGPUFences(device, true, &fence, 1);
    SDL_ReleaseGPUFence(device, fence);
    return finished;
}

bool PcGxVideo_Init(PcVideo *video) {
    if (!PcGxPipelines_Ready(video->device, 0) || !PcGxFrame_Init(video->device) || !PcDexSkin_Init(video))
        return false;
    PcGxCapture_Begin(video);
    return true;
}

static void ReleaseTargets(SDL_GPUDevice *device, const PcGxTargets *old) {
    SDL_ReleaseGPUTexture(device, old->color);
    SDL_ReleaseGPUTexture(device, old->depth);
    SDL_ReleaseGPUTexture(device, old->manyColor);
    SDL_ReleaseGPUTexture(device, old->manyDepth);
}

void PcGxVideo_Destroy(PcVideo *video) {
    SDL_WaitForGPUIdle(video->device);
    PcGxCapture_Destroy(video->device);
    PcGxWorld_Destroy(video->device);
    PcGxFrame_Destroy(video->device);
    PcGxPipelines_Destroy(video->device);
    PcTextureDetail_Destroy(video->device);
    PcDexSkin_Destroy(video);
    SDL_ReleaseGPUTransferBuffer(video->device, shot.download);
    SDL_zero(shot);
    ReleaseTargets(video->device, &targets);
    SDL_zero(targets);
}

// The set of a size takes the old one's place only once all of it is there
static bool Resize(SDL_GPUDevice *device, Uint32 width, Uint32 height) {
    // Test aid: POKEBW2_TEST_ANTIALIASING=0..2 stands in for the setting
    const char *asked = SDL_getenv("POKEBW2_TEST_ANTIALIASING");
    unsigned samples = asked ? SDL_min((unsigned)SDL_atoi(asked), 2u) : PcSettings_Get()->antialiasing;
    if (!PcGxPipelines_Ready(device, samples))
        samples = 0;
    if (targets.width == width && targets.height == height && targets.samples == samples)
        return true;
    const SDL_GPUTextureFormat color = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, depth = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    const SDL_GPUTextureUsageFlags drawn = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
                                   tested = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    PcGxTargets next = { .width = width, .height = height, .samples = samples };
    next.color = PcGxVideo_Texture(device, color, drawn | SDL_GPU_TEXTUREUSAGE_SAMPLER, width, height, 0);
    next.depth = PcGxVideo_Texture(device, depth, tested, width, height, 0);
    if (samples) {
        next.manyColor = PcGxVideo_Texture(device, color, drawn, width, height, samples);
        next.manyDepth = PcGxVideo_Texture(device, depth, tested, width, height, samples);
    }
    const bool made = next.color && next.depth && (!samples || (next.manyColor && next.manyDepth));
    ReleaseTargets(device, made ? &targets : &next);
    if (made)
        targets = next;
    return made;
}

// The size of what the next frame is drawn into: the window's pixels, or for a hidden window 1280 x 720 or the
// size a test asked for. Test aid: POKEBW2_TEST_SIZE=WIDTHxHEIGHT renders a hidden window at that size.
void PcGxVideo_TargetSize(PcVideo *video, Uint32 *width, Uint32 *height) {
    *width = 1280;
    *height = 720;
    if (SDL_GetWindowFlags(video->window) & SDL_WINDOW_HIDDEN) {
        const char *size = SDL_getenv("POKEBW2_TEST_SIZE");
        if (size)
            SDL_sscanf(size, "%ux%u", width, height);
        return;
    }
    int pixelWidth, pixelHeight;
    if (SDL_GetWindowSizeInPixels(video->window, &pixelWidth, &pixelHeight) && pixelWidth > 0 && pixelHeight > 0) {
        *width = (Uint32)pixelWidth;
        *height = (Uint32)pixelHeight;
    }
}

bool PcGxVideo_Present(PcVideo *video, bool *presented) {
    const Uint64 began = SDL_GetTicksNS();
    *presented = false;
    if (PcGx.failed)
        return SDL_SetError("%s", PcGx.error);
    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(video->device);
    if (!commands)
        return false;
    const bool hidden = (SDL_GetWindowFlags(video->window) & SDL_WINDOW_HIDDEN) != 0;
    SDL_GPUTexture *window = NULL;
    Uint32 width, height;
    PcGxVideo_TargetSize(video, &width, &height);
    if (!hidden) {
        if (!SDL_WaitAndAcquireGPUSwapchainTexture(commands, video->window, &window, &width, &height)) {
            SDL_CancelGPUCommandBuffer(commands);
            return false;
        }
        // No picture to draw into while the window is minimised: wait, as video.c does, and not in a tight loop
        if (!window) {
            SDL_Delay(10);
            return SDL_SubmitGPUCommandBuffer(commands);
        }
    }
    // The frame was laid out for the size the window gave as it began. While a window goes in or out of full screen
    // what is to be shown can be of another size for a frame: it is drawn as it was laid out and fitted at the end.
    PcUiSpace space = *PcUiSpace_Get();
    if (!space.pixelWidth || !space.pixelHeight)
        space = PcSettings_Space(width, height);
    if (!Resize(video->device, space.pixelWidth, space.pixelHeight) ||
        !PcGxFrame_Draw(video->device, commands, &space)) {
        SDL_SubmitGPUCommandBuffer(commands);
        return false;
    }
    PcGxVideoCounters.frames++;
    PcGxVideoCounters.buildNanoseconds += SDL_GetTicksNS() - began;
    if (hidden) {
        // No swapchain paces a hidden window, so wait for each frame; unfinished frames otherwise pile up in memory.
        *presented = PcGxVideo_Finish(video->device, commands);
        return *presented;
    }
    const bool fits = targets.width == width && targets.height == height;
    const SDL_GPUBlitInfo blit = { .source = { .texture = targets.color, .w = targets.width, .h = targets.height },
                                   .destination = { .texture = window, .w = width, .h = height },
                                   .load_op = SDL_GPU_LOADOP_DONT_CARE,
                                   .filter = fits ? SDL_GPU_FILTER_NEAREST : SDL_GPU_FILTER_LINEAR };
    SDL_BlitGPUTexture(commands, &blit);
    *presented = SDL_SubmitGPUCommandBuffer(commands);
    return *presented;
}

bool PcGxVideo_Screenshot(PcVideo *video, const char *path) {
    if (!targets.color)
        return SDL_SetError("No rendered frame to capture");
    const Uint32 size = targets.width * targets.height * 4;
    if (shot.size != size) {
        SDL_ReleaseGPUTransferBuffer(video->device, shot.download);
        shot.download = PcGxVideo_Transfer(video->device, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, size);
        shot.size = shot.download ? size : 0;
    }
    SDL_GPUCommandBuffer *commands = shot.download ? SDL_AcquireGPUCommandBuffer(video->device) : NULL;
    if (!commands)
        return false;
    const SDL_GPUTextureRegion from = { .texture = targets.color, .w = targets.width, .h = targets.height, .d = 1 };
    const SDL_GPUTextureTransferInfo to = { .transfer_buffer = shot.download };
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
    SDL_DownloadFromGPUTexture(copy, &from, &to);
    SDL_EndGPUCopyPass(copy);
    void *pixels = PcGxVideo_Finish(video->device, commands) ?
                   SDL_MapGPUTransferBuffer(video->device, shot.download, false) : NULL;
    if (!pixels)
        return false;
    SDL_Surface *picture = SDL_CreateSurfaceFrom((int)targets.width, (int)targets.height, SDL_PIXELFORMAT_RGBA32,
                                                 pixels,
                                                 (int)targets.width * 4);
    const bool saved = picture && SDL_SaveBMP(picture, path);
    SDL_DestroySurface(picture);
    SDL_UnmapGPUTransferBuffer(video->device, shot.download);
    return saved;
}
