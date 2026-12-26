#include "dex_skin.h"
#include "gx_backend.h"
#include "settings.h"
#include "system/wipe.h"
#include "ui_draw.h"
#include "battle_world/world.h"
#include <stddef.h>

static const Uint32 vertex_code[] =
#include "gx_vert.h"
    ;
static const Uint32 fragment_code[] =
#include "gx_frag.h"
    ;
typedef struct {
    Uint32 first, count;
    unsigned pipeline;
    bool scene;
} CaptureBatch;

static struct {
    SDL_GPUGraphicsPipeline *pipelines[3], *multisample[2][3];
    SDL_GPUTransferBuffer *shotDownload;
    Uint32 shotSize;
    SDL_GPUBuffer *vertices, *textures, *palettes, *backgrounds, *rearPlane, *wideCapture;
    // A battle's map: its triangles, sent once for each battle, and the textures and palettes of its encounter
    SDL_GPUBuffer *backdropTextures, *backdropPalettes, *worldVertices;
    Uint32 worldCapacity, worldGeneration;
    // What of the game's memory was last sent (0: nothing yet)
    u32 textureVersion, paletteVersion, captureVersion;
    // The port's own pictures, and the copy of them the GPU holds: they are sent again only when they change
    SDL_GPUBuffer *uiTextures;
    bool uiSent;
    u8 uiSentPixels[PC_UI_TEX_BYTES];
    SDL_GPUTransferBuffer *upload;
    SDL_GPUTexture *color, *depth, *msColor, *msDepth;
    // Two strips of the picture, on their way to its margins
    SDL_GPUTexture *edge;
    unsigned samples;
    Uint32 width, height;
    PcVideo *video;
    SDL_GPUTexture *captureColor, *captureDepth;
    SDL_GPUTransferBuffer *captureDownload;
    SDL_GPUTexture *captureWideColor;
    Uint32 captureWideWidth, captureWideHeight;
    SDL_GPUTexture *captureWideDepth;
    Uint32 wideDepthWidth, wideDepthHeight;
    // One bright pixel of the game's own copy of the capture, by which a change the game makes to that copy is seen
    u32 probeAddress, probeValue;
    SDL_GPUTransferBuffer *captureWideDownload;
    CaptureBatch batches[PC_GX_MAX_VERTICES / 3 + 1];
    Uint32 batchCount;
    float sceneMinDepth, sceneMaxDepth;
    float sceneProjectionScaleX;
} renderer;

static void CaptureScreen(u32 control);
static void FollowDimmedCapture(void);

static const PcGxVertex rearVertices[6] = {
    { .clip = { -1, -1, 1, 1 }, .polygon = 1u << 22 }, { .clip = { 1, -1, 1, 1 }, .polygon = 1u << 22 },
    { .clip = { 1, 1, 1, 1 }, .polygon = 1u << 22 },   { .clip = { -1, -1, 1, 1 }, .polygon = 1u << 22 },
    { .clip = { 1, 1, 1, 1 }, .polygon = 1u << 22 },   { .clip = { -1, 1, 1, 1 }, .polygon = 1u << 22 },
};

// world and worldMode are for a battle's map (1) and the sky behind it (2); NULL and 0 otherwise
static void SetWorldViewport(SDL_GPUCommandBuffer *commands, SDL_GPURenderPass *pass, const SDL_GPUViewport *viewport,
                             Uint32 captureMode, bool scene, const PcBwFrame *world, Uint32 worldMode) {
    struct {
        float scale[4], world[4][4];
    } projection = { { 1, 1, 1, 1 }, { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } } };
    float *projectionScale = projection.scale;
    struct {
        float rect[4], depth[4];
        Uint32 captureMode, spriteFilter, wideCaptureActive, wipeType;
        float wipeProgress;
        Uint32 worldMode, shadowCount;
        float padding;
        float sky[4], shadowStyle[4], fog[4], fogRange[4], tint[4], shadows[8][4];
        Uint32 captureSize[4];
    } state = { .rect = { viewport->x, viewport->y, viewport->w, viewport->h },
                .depth = { viewport->min_depth, viewport->max_depth, scene ? 1 : 0, scene && PcGx.w_buffer ? 1 : 0 },
                .captureMode = captureMode,
                .spriteFilter = PcSettings_Get()->spriteFilter,
                .wideCaptureActive = !captureMode && PcGx_WideCaptureActive(),
                .captureSize = { PcGxWideCaptureWidth, PcGxWideCaptureHeight } };
    int wipeType;
    float wipeProgress;
    if (!captureMode && GFL_WipeGetHostState(&wipeType, &wipeProgress)) {
        state.wipeType = wipeType;
        state.wipeProgress = wipeProgress;
    }
    SDL_SetGPUViewport(pass, viewport);
    if (captureMode && scene && renderer.sceneProjectionScaleX > 0)
        projectionScale[0] = 1.0f / renderer.sceneProjectionScaleX;
    if (world) {
        state.worldMode = worldMode;
        SDL_memcpy(state.sky, world->sky, sizeof(world->sky));
        state.sky[3] = world->horizon;
        SDL_memcpy(state.fog, world->fog, sizeof(state.fog));
        SDL_memcpy(state.tint, world->tint, sizeof(state.tint));
        if (worldMode == 1) {
            SDL_memcpy(projection.world, world->view, sizeof(projection.world));
            // The map reaches far: its depth goes by the logarithm of the distance, as the W buffer's does
            state.depth[3] = 1;
            state.shadowCount = world->shadowCount;
            state.shadowStyle[0] = world->shadowSoftness;
            state.shadowStyle[1] = world->shadowStrength;
            state.fogRange[0] = world->fogRange[0];
            state.fogRange[1] = world->fogRange[1];
            SDL_memcpy(state.shadows, world->shadows, sizeof(state.shadows));
        }
    }
    SDL_PushGPUVertexUniformData(commands, 0, &projection, sizeof(projection));
    SDL_PushGPUFragmentUniformData(commands, 0, &state, sizeof(state));
}
static void SetViewport(SDL_GPUCommandBuffer *commands, SDL_GPURenderPass *pass, const SDL_GPUViewport *viewport,
                        Uint32 captureMode, bool scene) {
    SetWorldViewport(commands, pass, viewport, captureMode, scene, NULL, 0);
}

// Object descriptors carry dimensions in the texture field, not a 3D texture format.
// Filtered texels and bitmap objects can have fractional alpha even with opaque vertices.
// Keep them in the 2D pass with depth writes so nearer layers still occlude the scene.
static int DrawPipeline(const PcGxVertex *v) {
    if (v->polygon & 0x40000000u)
        return 2;
    unsigned format = (v->texture >> 26) & 7;
    if (v->color[3] < 1 || format == 1 || format == 6)
        return (v->polygon & 0x800) ? 2 : 1;
    return 0;
}

static bool LateBlend(const PcGxVertex *v, int pipeline) {
    return pipeline != 0 && !(v->polygon & 0x40000000u);
}

static int DrawLayer(const PcGxVertex *vertex, float sceneDepth) {
    if (vertex->polygon & PC_GX_POLYGON_UI)
        return 3;
    // The wide capture among them: before the 3D layer where a door's fade shows it, behind it where a cut-in does
    if (vertex->polygon & 0xc0000000u) {
        // Compose the rear plane between the original layers behind and in front of BG0.
        float depth = (vertex->clip[2] / vertex->clip[3] + 1) * 0.5f;
        return PcGx.composite_scene && depth < sceneDepth ? 2 : 0;
    }
    // The introduction's bands lie two units behind its figures, whose own plane is one unit from the camera (near 1,
    // far 1024, no perspective): what is past the middle of the two belongs to the picture that is carried outwards
    if (PcGx.edge_extend && vertex->clip[2] > vertex->clip[3] * (2.0f / 1023 - 1))
        return 0;
    return 1;
}

bool PcGxVideo_Init(PcVideo *video) {
    SDL_GPUShaderCreateInfo shader_info = { .code = (const Uint8 *)vertex_code,
                                            .code_size = sizeof(vertex_code),
                                            .entrypoint = "main",
                                            .format = SDL_GPU_SHADERFORMAT_SPIRV,
                                            .stage = SDL_GPU_SHADERSTAGE_VERTEX,
                                            .num_uniform_buffers = 1 };
    SDL_GPUShader *vert = SDL_CreateGPUShader(video->device, &shader_info);
    if (!vert)
        return false;
    shader_info.code = (const Uint8 *)fragment_code;
    shader_info.code_size = sizeof(fragment_code);
    shader_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    shader_info.num_storage_buffers = 6;
    shader_info.num_uniform_buffers = 1;
    SDL_GPUShader *frag = SDL_CreateGPUShader(video->device, &shader_info);
    if (!frag) {
        SDL_ReleaseGPUShader(video->device, vert);
        return false;
    }
    SDL_GPUVertexBufferDescription buffer = { .slot = 0,
                                              .pitch = sizeof(PcGxVertex),
                                              .input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX };
    SDL_GPUVertexAttribute attributes[] = {
        { .location = 0,
          .buffer_slot = 0,
          .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4,
          .offset = offsetof(PcGxVertex, clip) },
        { .location = 1,
          .buffer_slot = 0,
          .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2,
          .offset = offsetof(PcGxVertex, uv) },
        { .location = 2,
          .buffer_slot = 0,
          .format = SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4,
          .offset = offsetof(PcGxVertex, color) },
        { .location = 3,
          .buffer_slot = 0,
          .format = SDL_GPU_VERTEXELEMENTFORMAT_UINT3,
          .offset = offsetof(PcGxVertex, texture) },
    };
    SDL_GPUColorTargetDescription target = { .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM };
    SDL_GPUGraphicsPipelineCreateInfo pipeline = {
        .vertex_shader = vert,
        .fragment_shader = frag,
        .vertex_input_state = { .vertex_buffer_descriptions = &buffer,
                                .num_vertex_buffers = 1,
                                .vertex_attributes = attributes,
                                .num_vertex_attributes = 4 },
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = { .fill_mode = SDL_GPU_FILLMODE_FILL,
                              .cull_mode = SDL_GPU_CULLMODE_NONE,
                              .front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE },
        .multisample_state = { .sample_count = SDL_GPU_SAMPLECOUNT_1 },
        .depth_stencil_state = { .compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL,
                                 .enable_depth_test = true,
                                 .enable_depth_write = true },
        .target_info = { .color_target_descriptions = &target,
                         .num_color_targets = 1,
                         .has_depth_stencil_target = true,
                         .depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT },
    };
    for (unsigned level = 0; level < 3; level++) {
        SDL_GPUSampleCount samples = level == 2   ? SDL_GPU_SAMPLECOUNT_4
                                     : level == 1 ? SDL_GPU_SAMPLECOUNT_2
                                                  : SDL_GPU_SAMPLECOUNT_1;
        if (!SDL_GPUTextureSupportsSampleCount(video->device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, samples) ||
            !SDL_GPUTextureSupportsSampleCount(video->device, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, samples))
            continue;
        pipeline.multisample_state.sample_count = samples;
        for (int i = 0; i < 3; i++) {
            target.blend_state =
                (SDL_GPUColorTargetBlendState){ .enable_blend = i != 0,
                                                .src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA,
                                                .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                                                .color_blend_op = SDL_GPU_BLENDOP_ADD,
                                                .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
                                                .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                                                .alpha_blend_op = SDL_GPU_BLENDOP_ADD };
            pipeline.depth_stencil_state.enable_depth_write = i != 1;
            SDL_GPUGraphicsPipeline *created = SDL_CreateGPUGraphicsPipeline(video->device, &pipeline);
            if (level)
                renderer.multisample[level - 1][i] = created;
            else
                renderer.pipelines[i] = created;
            if (!created) {
                SDL_ReleaseGPUShader(video->device, vert);
                SDL_ReleaseGPUShader(video->device, frag);
                return false;
            }
        }
    }
    SDL_ReleaseGPUShader(video->device, vert);
    SDL_ReleaseGPUShader(video->device, frag);
    if (!renderer.pipelines[2])
        return false;
    SDL_GPUBufferCreateInfo buffer_info = { .usage = SDL_GPU_BUFFERUSAGE_VERTEX,
                                            .size = sizeof(PcGx.vertices) + sizeof(rearVertices) };
    renderer.vertices = SDL_CreateGPUBuffer(video->device, &buffer_info);
    buffer_info.usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ;
    buffer_info.size = sizeof(PcGx.textures);
    renderer.textures = SDL_CreateGPUBuffer(video->device, &buffer_info);
    buffer_info.size = sizeof(PcGx.palettes);
    renderer.palettes = SDL_CreateGPUBuffer(video->device, &buffer_info);
    renderer.backdropPalettes = SDL_CreateGPUBuffer(video->device, &buffer_info);
    buffer_info.size = sizeof(PcGx.textures);
    renderer.backdropTextures = SDL_CreateGPUBuffer(video->device, &buffer_info);
    buffer_info.size = PC_UI_TEX_BYTES;
    renderer.uiTextures = SDL_CreateGPUBuffer(video->device, &buffer_info);
    buffer_info.size = 2 * sizeof(PcGxBackgroundState);
    renderer.backgrounds = SDL_CreateGPUBuffer(video->device, &buffer_info);
    buffer_info.size = 256 * 192 * sizeof(PcGxRearPixel);
    renderer.rearPlane = SDL_CreateGPUBuffer(video->device, &buffer_info);
    buffer_info.size = sizeof(PcGxWideCapture);
    renderer.wideCapture = SDL_CreateGPUBuffer(video->device, &buffer_info);
    SDL_GPUTransferBufferCreateInfo transfer_info = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
                                                      .size = sizeof(PcGx.vertices) + sizeof(PcGx.textures) +
                                                              sizeof(PcGx.palettes) + 2 * sizeof(PcGxBackgroundState) +
                                                              sizeof(rearVertices) + 256 * 192 * sizeof(PcGxRearPixel) +
                                                              sizeof(PcGxWideCapture) + PC_GX_TEX_BYTES +
                                                              PC_GX_PLTT_BYTES + PC_UI_TEX_BYTES };
    renderer.upload = SDL_CreateGPUTransferBuffer(video->device, &transfer_info);
    renderer.video = video;
    PcGx_SetCaptureCallback(CaptureScreen);
    return renderer.vertices && renderer.textures && renderer.palettes && renderer.backdropTextures &&
           renderer.backdropPalettes && renderer.uiTextures && renderer.backgrounds && renderer.rearPlane &&
           renderer.wideCapture && renderer.upload && PcDexSkin_Init(video);
}
void PcGxVideo_Destroy(PcVideo *video) {
    PcGx_SetCaptureCallback(NULL);
    SDL_WaitForGPUIdle(video->device);
    PcDexSkin_Destroy(video);
    for (int i = 0; i < 3; i++)
        if (renderer.pipelines[i])
            SDL_ReleaseGPUGraphicsPipeline(video->device, renderer.pipelines[i]);
    for (unsigned level = 0; level < 2; level++)
        for (unsigned i = 0; i < 3; i++)
            if (renderer.multisample[level][i])
                SDL_ReleaseGPUGraphicsPipeline(video->device, renderer.multisample[level][i]);
    if (renderer.msColor)
        SDL_ReleaseGPUTexture(video->device, renderer.msColor);
    if (renderer.msDepth)
        SDL_ReleaseGPUTexture(video->device, renderer.msDepth);
    if (renderer.vertices)
        SDL_ReleaseGPUBuffer(video->device, renderer.vertices);
    if (renderer.textures)
        SDL_ReleaseGPUBuffer(video->device, renderer.textures);
    if (renderer.palettes)
        SDL_ReleaseGPUBuffer(video->device, renderer.palettes);
    if (renderer.backdropTextures)
        SDL_ReleaseGPUBuffer(video->device, renderer.backdropTextures);
    if (renderer.backdropPalettes)
        SDL_ReleaseGPUBuffer(video->device, renderer.backdropPalettes);
    if (renderer.worldVertices)
        SDL_ReleaseGPUBuffer(video->device, renderer.worldVertices);
    if (renderer.uiTextures)
        SDL_ReleaseGPUBuffer(video->device, renderer.uiTextures);
    if (renderer.backgrounds)
        SDL_ReleaseGPUBuffer(video->device, renderer.backgrounds);
    if (renderer.rearPlane)
        SDL_ReleaseGPUBuffer(video->device, renderer.rearPlane);
    if (renderer.wideCapture)
        SDL_ReleaseGPUBuffer(video->device, renderer.wideCapture);
    if (renderer.shotDownload)
        SDL_ReleaseGPUTransferBuffer(video->device, renderer.shotDownload);
    if (renderer.upload)
        SDL_ReleaseGPUTransferBuffer(video->device, renderer.upload);
    if (renderer.edge)
        SDL_ReleaseGPUTexture(video->device, renderer.edge);
    if (renderer.color)
        SDL_ReleaseGPUTexture(video->device, renderer.color);
    if (renderer.depth)
        SDL_ReleaseGPUTexture(video->device, renderer.depth);
    if (renderer.captureColor)
        SDL_ReleaseGPUTexture(video->device, renderer.captureColor);
    if (renderer.captureDepth)
        SDL_ReleaseGPUTexture(video->device, renderer.captureDepth);
    if (renderer.captureDownload)
        SDL_ReleaseGPUTransferBuffer(video->device, renderer.captureDownload);
    if (renderer.captureWideColor)
        SDL_ReleaseGPUTexture(video->device, renderer.captureWideColor);
    if (renderer.captureWideDownload)
        SDL_ReleaseGPUTransferBuffer(video->device, renderer.captureWideDownload);
    if (renderer.captureWideDepth)
        SDL_ReleaseGPUTexture(video->device, renderer.captureWideDepth);
    SDL_zero(renderer);
}
// The widest strip of the picture that is repeated into its margins, in pixels
enum { EDGE_STRIP = 512 };
static bool Resize(PcVideo *video, Uint32 width, Uint32 height) {
    unsigned samples = PcSettings_Get()->antialiasing;
    if (samples && !renderer.multisample[samples - 1][0])
        samples = 0;
    if (renderer.width == width && renderer.height == height && renderer.samples == samples)
        return true;
    SDL_GPUTextureCreateInfo info = { .type = SDL_GPU_TEXTURETYPE_2D,
                                      .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                      .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
                                      .width = width,
                                      .height = height,
                                      .layer_count_or_depth = 1,
                                      .num_levels = 1,
                                      .sample_count = SDL_GPU_SAMPLECOUNT_1 };
    SDL_GPUTexture *color = SDL_CreateGPUTexture(video->device, &info);
    if (!color)
        return false;
    info.width = 2 * EDGE_STRIP;
    SDL_GPUTexture *edge = SDL_CreateGPUTexture(video->device, &info);
    if (!edge) {
        SDL_ReleaseGPUTexture(video->device, color);
        return false;
    }
    info.width = width;
    info.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    SDL_GPUTexture *depth = SDL_CreateGPUTexture(video->device, &info);
    if (!depth) {
        SDL_ReleaseGPUTexture(video->device, edge);
        SDL_ReleaseGPUTexture(video->device, color);
        return false;
    }
    SDL_GPUTexture *msColor = NULL, *msDepth = NULL;
    if (samples) {
        info.sample_count = samples == 2 ? SDL_GPU_SAMPLECOUNT_4 : SDL_GPU_SAMPLECOUNT_2;
        msDepth = SDL_CreateGPUTexture(video->device, &info);
        info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
        msColor = SDL_CreateGPUTexture(video->device, &info);
        if (!msColor || !msDepth) {
            if (msColor)
                SDL_ReleaseGPUTexture(video->device, msColor);
            if (msDepth)
                SDL_ReleaseGPUTexture(video->device, msDepth);
            SDL_ReleaseGPUTexture(video->device, edge);
            SDL_ReleaseGPUTexture(video->device, color);
            SDL_ReleaseGPUTexture(video->device, depth);
            return false;
        }
    }
    // Publish the new target set only after every allocation has succeeded.
    if (renderer.edge)
        SDL_ReleaseGPUTexture(video->device, renderer.edge);
    renderer.edge = edge;
    if (renderer.msColor)
        SDL_ReleaseGPUTexture(video->device, renderer.msColor);
    if (renderer.msDepth)
        SDL_ReleaseGPUTexture(video->device, renderer.msDepth);
    renderer.msColor = msColor;
    renderer.msDepth = msDepth;
    renderer.samples = samples;
    if (renderer.color)
        SDL_ReleaseGPUTexture(video->device, renderer.color);
    if (renderer.depth)
        SDL_ReleaseGPUTexture(video->device, renderer.depth);
    renderer.color = color;
    renderer.depth = depth;
    renderer.width = width;
    renderer.height = height;
    return true;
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

// What is at the sides of the introduction's 4:3 picture goes on to the edges of the scene: the whole drawable
// from 4:3 to 12:5, so an ultrawide window has no bars either. Called between what stands farthest back and the
// figures and text in front of it, so that nothing drawn over the picture is carried out with it.
static void EdgeExtend(SDL_GPUCommandBuffer *commands, PcViewport fitted, PcViewport whole) {
    // The 4:3 picture stands in the middle of the 16:9 frame (PC_PICTURE_X, PC_PICTURE_WIDTH of the canvas). What
    // is at its sides goes on outwards: the strip of the picture next to each side, 16 of the game's pixels wide,
    // is repeated. Level lines and flat or graded ground run straight on, and a pattern that repeats within 16
    // pixels (the checks of the bands) continues unbroken. The strips go by way of a picture of their own,
    // since a picture cannot be copied onto itself.
    // Only whole pixels are taken: where a side falls inside a pixel, that pixel is part picture and part black
    const float left = SDL_ceilf(fitted.x + fitted.width * (float)PC_PICTURE_X / PC_CANVAS_WIDTH);
    const float right = SDL_floorf(fitted.x + fitted.width * (float)(PC_PICTURE_X + PC_PICTURE_WIDTH) / PC_CANVAS_WIDTH);
    const float period = fitted.width * (float)PC_PICTURE_WIDTH / PC_CANVAS_WIDTH / 256 * 16;
    const float edgeLeft = (float)SDL_min(whole.x, fitted.x), edgeRight = (float)SDL_max(whole.x + whole.width, fitted.x + fitted.width);
    const Uint32 strip = (Uint32)SDL_roundf(period);
    if (strip >= 2 && strip <= EDGE_STRIP) {
        const Uint32 from[2] = { (Uint32)left, (Uint32)right - strip };
        for (int side = 0; side < 2; side++) {
            SDL_GPUBlitInfo out = { .source = { .texture = renderer.color, .x = from[side], .y = fitted.y, .w = strip, .h = fitted.height },
                                    .destination = { .texture = renderer.edge, .x = (Uint32)side * EDGE_STRIP, .y = fitted.y, .w = strip,
                                                     .h = fitted.height },
                                    .load_op = SDL_GPU_LOADOP_LOAD,
                                    .filter = SDL_GPU_FILTER_NEAREST };
            SDL_BlitGPUTexture(commands, &out);
        }
        for (int side = 0; side < 2; side++)
            for (int tile = 0;; tile++) {
                // The tile's span and the part of it inside the frame; the same part of the strip is its source
                float near = side ? right + tile * period : left - tile * period, far = side ? near + period : near - period;
                float first = SDL_min(near, far);
                float low = SDL_max(first, edgeLeft), high = SDL_min(SDL_max(near, far), edgeRight);
                if (high <= low)
                    break;
                Uint32 x0 = (Uint32)SDL_roundf(low), x1 = (Uint32)SDL_roundf(high);
                if (x1 <= x0)
                    break;
                Uint32 s0 = (Uint32)SDL_roundf((low - first) / period * strip), s1 = (Uint32)SDL_roundf((high - first) / period * strip);
                s1 = SDL_min(SDL_max(s1, s0 + 1), strip);
                SDL_GPUBlitInfo back = { .source = { .texture = renderer.edge, .x = (Uint32)side * EDGE_STRIP + s0, .y = fitted.y, .w = s1 - s0,
                                                     .h = fitted.height },
                                         .destination = { .texture = renderer.color, .x = x0, .y = fitted.y, .w = x1 - x0, .h = fitted.height },
                                         .load_op = SDL_GPU_LOADOP_LOAD,
                                         .filter = SDL_GPU_FILTER_NEAREST };
                SDL_BlitGPUTexture(commands, &back);
            }
    }
}

PcGxVideoStats PcGxVideoCounters;

// Test aid: POKEBW2_TEST_TEXTURE_VERSIONS=1 keeps a copy of what was last sent and stops the game if the game's
// texture memory, its palettes or the wide capture differ from it while their number has not moved: a writer that
// does not count.
static void CheckVersions(bool texturesChanged, bool palettesChanged, bool captureChanged) {
    static int enabled = -1;
    static u8 *sent;
    if (enabled < 0)
        enabled = SDL_getenv("POKEBW2_TEST_TEXTURE_VERSIONS") != NULL;
    if (!enabled || (!sent && !(sent = SDL_calloc(1, sizeof(PcGx.textures) + sizeof(PcGx.palettes) + sizeof(PcGxWideCapture)))))
        return;
    u8 *textures = sent, *palettes = sent + sizeof(PcGx.textures), *capture = palettes + sizeof(PcGx.palettes);
    const char *stale = !texturesChanged && SDL_memcmp(textures, PcGx.textures, sizeof(PcGx.textures))   ? "texture memory"
                        : !palettesChanged && SDL_memcmp(palettes, PcGx.palettes, sizeof(PcGx.palettes)) ? "texture palettes"
                        : !captureChanged && SDL_memcmp(capture, PcGxWideCapture, sizeof(PcGxWideCapture)) ? "wide capture"
                                                                                                           : NULL;
    if (stale && !PcGx.failed) {
        PcGx.failed = true;
        SDL_snprintf(PcGx.error, sizeof(PcGx.error), "The game's %s changed without its version counted", stale);
    }
    SDL_memcpy(textures, PcGx.textures, sizeof(PcGx.textures));
    SDL_memcpy(palettes, PcGx.palettes, sizeof(PcGx.palettes));
    SDL_memcpy(capture, PcGxWideCapture, sizeof(PcGxWideCapture));
}

bool PcGxVideo_Present(PcVideo *video, bool *presented) {
    *presented = false;
    const Uint64 began = SDL_GetTicksNS();
    if (PcGx.failed)
        return SDL_SetError("%s", PcGx.error);
    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(video->device);
    if (!commands)
        return false;
    SDL_GPUTexture *swapchain = NULL;
    Uint32 width, height;
    bool offscreen = (SDL_GetWindowFlags(video->window) & SDL_WINDOW_HIDDEN) != 0;
    PcGxVideo_TargetSize(video, &width, &height);
    if (!offscreen) {
        if (!SDL_WaitAndAcquireGPUSwapchainTexture(commands, video->window, &swapchain, &width, &height)) {
            SDL_CancelGPUCommandBuffer(commands);
            return false;
        }
        // No picture to draw into while the window is minimised: wait, as video.c does, and not in a tight loop
        if (!swapchain) {
            SDL_Delay(10);
            return SDL_SubmitGPUCommandBuffer(commands);
        }
    }
    // The frame was laid out for the size the window gave as it began. While a window goes in or out of full screen
    // what is to be shown can be of another size for a frame: it is drawn as it was laid out and fitted at the end.
    const Uint32 shownWidth = width, shownHeight = height;
    if (PcUiSpace_Get()->pixelWidth && PcUiSpace_Get()->pixelHeight) {
        width = PcUiSpace_Get()->pixelWidth;
        height = PcUiSpace_Get()->pixelHeight;
    }
    if (!Resize(video, width, height)) {
        SDL_SubmitGPUCommandBuffer(commands);
        return false;
    }
    Uint32 vertex_bytes = PcGx.vertex_count * sizeof(PcGxVertex) + sizeof(rearVertices);
    Uint8 *mapped = SDL_MapGPUTransferBuffer(video->device, renderer.upload, true);
    if (!mapped) {
        SDL_SubmitGPUCommandBuffer(commands);
        return false;
    }
    SDL_memcpy(mapped, PcGx.vertices, vertex_bytes - sizeof(rearVertices));
    SDL_memcpy(mapped + vertex_bytes - sizeof(rearVertices), rearVertices, sizeof(rearVertices));
    // The game's textures, their palettes and the wide capture go only when they have changed (their writers count:
    // gx_backend.h). Their places in the transfer stay where they were.
    const bool texturesChanged = renderer.textureVersion != PcGxTextureVersion, palettesChanged = renderer.paletteVersion != PcGxPaletteVersion;
    FollowDimmedCapture();
    const bool captureChanged = renderer.captureVersion != PcGxWideCaptureVersion;
    CheckVersions(texturesChanged, palettesChanged, captureChanged);
    if (texturesChanged)
        SDL_memcpy(mapped + vertex_bytes, PcGx.textures, sizeof(PcGx.textures));
    if (palettesChanged)
        SDL_memcpy(mapped + vertex_bytes + sizeof(PcGx.textures), PcGx.palettes, sizeof(PcGx.palettes));
    PcGxBackgroundState *backgrounds = (void *)(mapped + vertex_bytes + sizeof(PcGx.textures) + sizeof(PcGx.palettes));
    for (unsigned i = 0; i < 2; i++) {
        SDL_memcpy(backgrounds[i].vram, PcGxBackground[i], sizeof(backgrounds[i].vram));
        SDL_memcpy(backgrounds[i].palette, PcGx2D[i].background_palette, sizeof(backgrounds[i].palette));
        SDL_memcpy(backgrounds[i].extended_palette, PcGx2D[i].background_extended_palette,
                   sizeof(backgrounds[i].extended_palette));
        SDL_memcpy(backgrounds[i].registers, PcGxRegisters[i].words, sizeof(backgrounds[i].registers));
        SDL_memcpy(backgrounds[i].object, PcGx2D[i].object, sizeof(backgrounds[i].object));
        SDL_memcpy(backgrounds[i].object_palette, PcGx2D[i].object_palette, sizeof(backgrounds[i].object_palette));
        SDL_memcpy(backgrounds[i].object_extended_palette, PcGx2D[i].object_extended_palette,
                   sizeof(backgrounds[i].object_extended_palette));
        SDL_memcpy(backgrounds[i].oam, PcGx2D[i].oam, sizeof(backgrounds[i].oam));
        backgrounds[i].display = i ? PcGxSubDisplay : PcGxMainDisplay;
    }
    PcGxRearPixel *rearPlane = (void *)(backgrounds + 2);
    PcGx_ReadRearPlane(rearPlane);
    if (captureChanged)
        SDL_memcpy(rearPlane + 256 * 192, PcGxWideCapture, sizeof(PcGxWideCapture));
    Uint8 *backdrop = (Uint8 *)(rearPlane + 256 * 192) + sizeof(PcGxWideCapture);
    // A battle's map is sent when the battle changes, not every frame
    const PcBwFrame *world = PcBattleWorld_Frame();
    bool worldChanged = world && world->generation != renderer.worldGeneration;
    SDL_GPUTransferBuffer *worldUpload = NULL;
    if (worldChanged) {
        SDL_memcpy(backdrop, world->textures, PC_GX_TEX_BYTES);
        SDL_memcpy(backdrop + PC_GX_TEX_BYTES, world->palettes, PC_GX_PLTT_BYTES);
        Uint32 bytes = world->vertexCount * sizeof(PcGxVertex);
        if (bytes > renderer.worldCapacity) {
            if (renderer.worldVertices)
                SDL_ReleaseGPUBuffer(video->device, renderer.worldVertices);
            SDL_GPUBufferCreateInfo info = { .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = bytes };
            renderer.worldVertices = SDL_CreateGPUBuffer(video->device, &info);
            renderer.worldCapacity = renderer.worldVertices ? bytes : 0;
        }
        SDL_GPUTransferBufferCreateInfo info = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes };
        worldUpload = renderer.worldVertices ? SDL_CreateGPUTransferBuffer(video->device, &info) : NULL;
        void *target = worldUpload ? SDL_MapGPUTransferBuffer(video->device, worldUpload, false) : NULL;
        if (target) {
            SDL_memcpy(target, world->vertices, bytes);
            SDL_UnmapGPUTransferBuffer(video->device, worldUpload);
        } else {
            worldChanged = false;
        }
    }
    if (world && !worldChanged && world->generation != renderer.worldGeneration)
        world = NULL;
    Uint8 *ui = backdrop + PC_GX_TEX_BYTES + PC_GX_PLTT_BYTES;
    bool uiChanged = !renderer.uiSent || SDL_memcmp(renderer.uiSentPixels, PcUiTextures, PC_UI_TEX_BYTES);
    if (uiChanged) {
        SDL_memcpy(ui, PcUiTextures, PC_UI_TEX_BYTES);
        SDL_memcpy(renderer.uiSentPixels, PcUiTextures, PC_UI_TEX_BYTES);
        renderer.uiSent = true;
    }
    Uint32 uiOffset = (Uint32)(ui - mapped);
    SDL_UnmapGPUTransferBuffer(video->device, renderer.upload);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
    SDL_GPUTransferBufferLocation source = { .transfer_buffer = renderer.upload };
    SDL_GPUBufferRegion dest = { .buffer = renderer.vertices, .size = vertex_bytes };
    if (vertex_bytes)
        SDL_UploadToGPUBuffer(copy, &source, &dest, true);
    source.offset = vertex_bytes;
    dest.buffer = renderer.textures;
    dest.size = sizeof(PcGx.textures);
    if (texturesChanged)
        SDL_UploadToGPUBuffer(copy, &source, &dest, true);
    source.offset += dest.size;
    dest.buffer = renderer.palettes;
    dest.size = sizeof(PcGx.palettes);
    if (palettesChanged)
        SDL_UploadToGPUBuffer(copy, &source, &dest, true);
    source.offset += dest.size;
    dest.buffer = renderer.backgrounds;
    dest.size = 2 * sizeof(PcGxBackgroundState);
    SDL_UploadToGPUBuffer(copy, &source, &dest, true);
    source.offset += dest.size;
    dest.buffer = renderer.rearPlane;
    dest.size = 256 * 192 * sizeof(PcGxRearPixel);
    SDL_UploadToGPUBuffer(copy, &source, &dest, true);
    source.offset += dest.size;
    dest.buffer = renderer.wideCapture;
    dest.size = sizeof(PcGxWideCapture);
    if (captureChanged)
        SDL_UploadToGPUBuffer(copy, &source, &dest, true);
    renderer.textureVersion = PcGxTextureVersion;
    renderer.paletteVersion = PcGxPaletteVersion;
    renderer.captureVersion = PcGxWideCaptureVersion;
    if (worldChanged) {
        source.offset += dest.size;
        dest.buffer = renderer.backdropTextures;
        dest.size = PC_GX_TEX_BYTES;
        SDL_UploadToGPUBuffer(copy, &source, &dest, true);
        source.offset += dest.size;
        dest.buffer = renderer.backdropPalettes;
        dest.size = PC_GX_PLTT_BYTES;
        SDL_UploadToGPUBuffer(copy, &source, &dest, true);
        SDL_GPUTransferBufferLocation worldSource = { .transfer_buffer = worldUpload };
        SDL_GPUBufferRegion worldDest = { .buffer = renderer.worldVertices,
                                          .size = world->vertexCount * sizeof(PcGxVertex) };
        SDL_UploadToGPUBuffer(copy, &worldSource, &worldDest, false);
        renderer.worldGeneration = world->generation;
    }
    if (uiChanged) {
        source.offset = uiOffset;
        dest.buffer = renderer.uiTextures;
        dest.size = PC_UI_TEX_BYTES;
        SDL_UploadToGPUBuffer(copy, &source, &dest, true);
    }
    PcGxVideoCounters.uploadBytes += vertex_bytes + (texturesChanged ? sizeof(PcGx.textures) : 0) + (palettesChanged ? sizeof(PcGx.palettes) : 0) +
                                     2 * sizeof(PcGxBackgroundState) + 256 * 192 * sizeof(PcGxRearPixel) +
                                     (captureChanged ? sizeof(PcGxWideCapture) : 0) + (worldChanged ? PC_GX_TEX_BYTES + PC_GX_PLTT_BYTES : 0) +
                                     (uiChanged ? PC_UI_TEX_BYTES : 0);
    PcGxVideoCounters.uiUploads += uiChanged;
    PcGxVideoCounters.vertices += PcGx.vertex_count;
    SDL_EndGPUCopyPass(copy);
    if (worldUpload)
        SDL_ReleaseGPUTransferBuffer(video->device, worldUpload);
    // The space the frame was drawn in, if it was drawn for this size; the frame's 16:9 rectangle holds the game's
    // own picture, and the scene's holds what fills the window: a wide 3D scene and the port's own pass
    PcUiSpace space = *PcUiSpace_Get();
    if (space.pixelWidth != width || space.pixelHeight != height)
        space = PcSettings_Space(width, height);
    PcViewport fitted = space.frame, whole = space.scene;
    bool skinDrawn =
        !PcGx.battle_ui && PcGx.menu_layer_count && fitted.width && fitted.height;
    if (skinDrawn) {
        if (PcGx.menu_layer_count)
            PcMenuSkin_Blit(commands, renderer.color, &space);
    }
    unsigned samples = skinDrawn ? 0 : renderer.samples;
    SDL_GPUColorTargetInfo color = { .texture = samples ? renderer.msColor : renderer.color,
                                     .resolve_texture = samples ? renderer.color : NULL,
                                     .cycle_resolve_texture = true,
                                     .clear_color = { 0, 0, 0, 1 },
                                     .load_op = skinDrawn ? SDL_GPU_LOADOP_LOAD : SDL_GPU_LOADOP_CLEAR,
                                     .store_op = samples ? SDL_GPU_STOREOP_RESOLVE : SDL_GPU_STOREOP_STORE,
                                     .cycle = !skinDrawn };
    u32 brightness = PcGxRegisters[0].words[27];
    if ((brightness >> 14) == 1) {
        float white = SDL_min(brightness & 31u, 16u) / 16.0f;
        color.clear_color.r = white;
        color.clear_color.g = white;
        color.clear_color.b = white;
    }
    // Keep depth stored across the multisample-to-UI pass switch; discarding depth at the switch
    // produces depth-target faults on the tested NVIDIA Vulkan driver.
    SDL_GPUDepthStencilTargetInfo depth = { .texture = samples ? renderer.msDepth : renderer.depth,
                                            .clear_depth = 1,
                                            .load_op = SDL_GPU_LOADOP_CLEAR,
                                            .store_op = SDL_GPU_STOREOP_STORE,
                                            .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE,
                                            .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE,
                                            .cycle = true };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(commands, &color, 1, &depth);
    PcGxVideoCounters.passes++;
    SDL_GPUViewport viewport = { .x = (float)fitted.x,
                                 .y = (float)fitted.y,
                                 .w = (float)fitted.width,
                                 .h = (float)fitted.height,
                                 .min_depth = 0,
                                 .max_depth = 1 };
    if (fitted.width && fitted.height)
        SDL_SetGPUViewport(pass, &viewport);
    SDL_GPUBufferBinding binding = { .buffer = renderer.vertices };
    SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
    SDL_GPUBuffer *storage[] = { renderer.textures, renderer.palettes, renderer.backgrounds, renderer.rearPlane,
                                 renderer.wideCapture, renderer.uiTextures };
    SDL_BindGPUFragmentStorageBuffers(pass, 0, storage, 6);
    Uint32 captureMode = 0;
    SetViewport(commands, pass, &viewport, captureMode, false);
    // The port's own pass covers the scene; a wide 3D scene fills it too, at the window's own shape
    SDL_GPUViewport ui_viewport = { .x = (float)whole.x, .y = (float)whole.y, .w = (float)whole.width,
                                    .h = (float)whole.height, .min_depth = 0, .max_depth = 1 };
    PcViewport sceneBase = PcGx.wide_scene ? whole : fitted;
    if (PcGx.edge_extend) {
        sceneBase.x = whole.x;
        sceneBase.width = whole.width;
    }
    SDL_GPUViewport scene_viewport = viewport;
    if (PcGx.composite_scene) {
        scene_viewport.x = sceneBase.x + (float)PcGx.scene_viewport.x * sceneBase.width / PC_CANVAS_WIDTH;
        scene_viewport.y = sceneBase.y + (float)PcGx.scene_viewport.y * sceneBase.height / PC_CANVAS_HEIGHT;
        scene_viewport.w = (float)PcGx.scene_viewport.width * sceneBase.width / PC_CANVAS_WIDTH;
        scene_viewport.h = (float)PcGx.scene_viewport.height * sceneBase.height / PC_CANVAS_HEIGHT;
        // The vertex shader maps the BGs' clip-space depth (0.5 + priority * 0.08) to [0, 1].
        // Apply the same mapping to BG0's reserved scene interval while preserving homogeneous clipping.
        float priority = (PcGxRegisters[0].halves[4] & 3) * 0.04f;
        scene_viewport.min_depth = 0.749f + priority;
        scene_viewport.max_depth = 0.751f + priority;
    }
    renderer.batchCount = 0;
    renderer.sceneMinDepth = scene_viewport.min_depth;
    renderer.sceneMaxDepth = scene_viewport.max_depth;
    renderer.sceneProjectionScaleX = PcGx.wide_scene || PcGx.edge_extend ? PcGx.projection_scale_x : 1.0f;
    for (int layer = 0; layer < 4; layer++) {
        const bool extend = layer == 1 && PcGx.edge_extend && renderer.edge;
        // The pass is ended before the last layer to resolve the samples or to lay the skins' pictures under the
        // port's text; with neither to do (a dialogue window alone, which has no skin), it goes straight on
        if (extend || (layer == 3 && (samples || (PcGx.battle_ui && PcGx.menu_layer_count)))) {
            SDL_EndGPURenderPass(pass);
            if (extend)
                EdgeExtend(commands, fitted, whole);
            else if (PcGx.battle_ui)
                PcMenuSkin_Blit(commands, renderer.color, &space);
            samples = 0;
            color.texture = renderer.color;
            color.resolve_texture = NULL;
            color.store_op = SDL_GPU_STOREOP_STORE;
            depth.texture = renderer.depth;
            color.load_op = SDL_GPU_LOADOP_LOAD;
            color.cycle = false;
            pass = SDL_BeginGPURenderPass(commands, &color, 1, &depth);
            PcGxVideoCounters.passes++;
            SDL_SetGPUViewport(pass, &viewport);
            SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
            SDL_BindGPUFragmentStorageBuffers(pass, 0, storage, 6);
            SetViewport(commands, pass, &viewport, captureMode, false);
        }
        if (layer == 1 && PcGx.composite_scene && (PcGxMainDisplay & 0x108) == 0x108 && fitted.width && fitted.height) {
            SetViewport(commands, pass, &scene_viewport, captureMode, true);
            SDL_BindGPUGraphicsPipeline(pass, (samples ? renderer.multisample[samples - 1][1] : renderer.pipelines[1]));
            PcGxVideoCounters.draws++, SDL_DrawGPUPrimitives(pass, 6, 1, PcGx.vertex_count, 0);
            renderer.batches[renderer.batchCount++] = (CaptureBatch){ PcGx.vertex_count, 6, 1, true };
            if (world) {
                // Behind BG0's depth interval: the sky at the back, and the map in front of it, drawn from its own
                // triangles with the textures and palettes of its encounter
                SDL_GPUBuffer *saved[] = { renderer.backdropTextures, renderer.backdropPalettes, renderer.backgrounds,
                                           renderer.rearPlane,        renderer.wideCapture,      renderer.uiTextures };
                SDL_GPUViewport world_viewport = scene_viewport;
                world_viewport.min_depth = scene_viewport.max_depth + 0.0072f;
                world_viewport.max_depth = scene_viewport.max_depth + 0.0073f;
                SetWorldViewport(commands, pass, &world_viewport, captureMode, true, world, 2);
                SDL_BindGPUGraphicsPipeline(pass,
                                            (samples ? renderer.multisample[samples - 1][0] : renderer.pipelines[0]));
                PcGxVideoCounters.draws++, SDL_DrawGPUPrimitives(pass, 6, 1, PcGx.vertex_count, 0);
                world_viewport.min_depth = scene_viewport.max_depth + 0.0002f;
                world_viewport.max_depth = scene_viewport.max_depth + 0.007f;
                SDL_GPUBufferBinding worldBinding = { .buffer = renderer.worldVertices };
                SDL_BindGPUVertexBuffers(pass, 0, &worldBinding, 1);
                SDL_BindGPUFragmentStorageBuffers(pass, 0, saved, 6);
                SetWorldViewport(commands, pass, &world_viewport, captureMode, true, world, 1);
                for (u32 i = 0; i < world->drawCount; i++) {
                    unsigned pipeline = world->draws[i].pipeline;
                    SDL_BindGPUGraphicsPipeline(pass, (samples ? renderer.multisample[samples - 1][pipeline]
                                                               : renderer.pipelines[pipeline]));
                    PcGxVideoCounters.draws++, SDL_DrawGPUPrimitives(pass, world->draws[i].count, 1, world->draws[i].first, 0);
                }
                SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
                SDL_BindGPUFragmentStorageBuffers(pass, 0, storage, 6);
            }
        }
        for (int translucent = 0; fitted.width && fitted.height && translucent < 2; translucent++) {
            int active_pipeline = -1;
            int active_scene = -1;
            for (u32 i = 0; i < PcGx.vertex_count;) {
                const PcGxVertex *v = &PcGx.vertices[i];
                // The port's own polygons and the 2D pictures carried past the frame share the scene's rectangle
                bool ui = (v->polygon & (PC_GX_POLYGON_UI | PC_GX_POLYGON_SCENE_SPACE)) != 0;
                int vertexLayer = DrawLayer(v, scene_viewport.max_depth);
                if (vertexLayer != layer) {
                    i += 3;
                    continue;
                }
                int pipeline = DrawPipeline(v);
                bool blend = LateBlend(v, pipeline);
                if (blend != (translucent != 0)) {
                    i += 3;
                    continue;
                }
                bool scene = PcGx.composite_scene && !(v->polygon & (0xc0000000u | PC_GX_POLYGON_UI));
                int target = scene ? 1 : ui ? 2 : 0;
                if (target != active_scene) {
                    SetViewport(commands, pass, scene ? &scene_viewport : ui ? &ui_viewport : &viewport, captureMode,
                                scene);
                    active_scene = target;
                }
                if (pipeline != active_pipeline) {
                    SDL_BindGPUGraphicsPipeline(
                        pass, (samples ? renderer.multisample[samples - 1][pipeline] : renderer.pipelines[pipeline]));
                    active_pipeline = pipeline;
                }
                u32 end = i + 3;
                while (end < PcGx.vertex_count) {
                    const PcGxVertex *next = &PcGx.vertices[end];
                    int next_pipeline = DrawPipeline(next);
                    bool next_blend = LateBlend(next, next_pipeline);
                    bool next_scene = PcGx.composite_scene && !(next->polygon & (0xc0000000u | PC_GX_POLYGON_UI));
                    bool next_ui = (next->polygon & (PC_GX_POLYGON_UI | PC_GX_POLYGON_SCENE_SPACE)) != 0;
                    if (next_blend != blend || next_scene != scene || next_ui != ui || next_pipeline != pipeline ||
                        DrawLayer(next, scene_viewport.max_depth) != layer)
                        break;
                    end += 3;
                }
                PcGxVideoCounters.draws++, SDL_DrawGPUPrimitives(pass, end - i, 1, i, 0);
                if (!ui)
                    renderer.batches[renderer.batchCount++] = (CaptureBatch){ i, end - i, (unsigned)pipeline, scene };
                i = end;
            }
        }
    }
    SDL_EndGPURenderPass(pass);
    SDL_GPUBlitInfo blit = { .source = { .texture = renderer.color, .w = width, .h = height },
                             .destination = { .texture = swapchain, .w = shownWidth, .h = shownHeight },
                             .load_op = SDL_GPU_LOADOP_DONT_CARE,
                             .filter = width == shownWidth && height == shownHeight ? SDL_GPU_FILTER_NEAREST : SDL_GPU_FILTER_LINEAR };
    PcGxVideoCounters.frames++;
    PcGxVideoCounters.buildNanoseconds += SDL_GetTicksNS() - began;
    if (!offscreen) {
        SDL_BlitGPUTexture(commands, &blit);
        if (!SDL_SubmitGPUCommandBuffer(commands))
            return false;
    } else {
        // No swapchain paces a hidden window, so wait for each frame; unfinished frames otherwise pile up in memory.
        SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
        if (!fence)
            return false;
        bool finished = SDL_WaitForGPUFences(video->device, true, &fence, 1);
        SDL_ReleaseGPUFence(video->device, fence);
        if (!finished)
            return false;
    }
    *presented = true;
    return true;
}

// Some of the field's scenes halve the brightness of what they captured, in the console's memory: the wide copy
// follows (src/ov036/fld3d_ci.c, EventFieldEffect_DimCaptureColor)
static void FollowDimmedCapture(void) {
    u32 value = renderer.probeValue, dimmed = (value & 0x8000) | ((value >> 1) & 0x3def);
    if (!PcGxWideCaptureValid || (value & 31u) < 2 ||
        (u32)(PcGxLcdc[renderer.probeAddress] | (PcGxLcdc[renderer.probeAddress + 1] << 8)) != dimmed)
        return;
    for (u32 i = 0; i < PcGxWideCaptureWidth * PcGxWideCaptureHeight; i++)
        PcGxWideCapture[i] = (PcGxWideCapture[i] >> 1) & 0x7f7f7f;
    renderer.probeValue = 0;
    PcGxWideCaptureVersion++;
}

static void CaptureScreen(u32 control) {
    PcVideo *video = renderer.video;
    if (!video || !renderer.batchCount)
        return;
    // Of the whole picture, which is on the screen already, or of the 3D layer by itself, which is drawn again
    const bool sceneAlone = (control & (1u << 24)) != 0;
    bool wideFieldCapture = ((control >> 16) & 3u) == 3u && PcGx.wide_scene;
    if (((control >> 16) & 3u) == 3u)
        PcGxWideCaptureValid = FALSE;
    if (!renderer.captureColor) {
        SDL_GPUTextureCreateInfo info = { .type = SDL_GPU_TEXTURETYPE_2D,
                                          .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                          .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
                                          .width = 256,
                                          .height = 192,
                                          .layer_count_or_depth = 1,
                                          .num_levels = 1,
                                          .sample_count = SDL_GPU_SAMPLECOUNT_1 };
        renderer.captureColor = SDL_CreateGPUTexture(video->device, &info);
        info.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
        info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
        renderer.captureDepth = SDL_CreateGPUTexture(video->device, &info);
        SDL_GPUTransferBufferCreateInfo download = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD,
                                                     .size = 256 * 192 * 4 };
        renderer.captureDownload = SDL_CreateGPUTransferBuffer(video->device, &download);
    }
    // As much of the scene as the window shows, a pixel of the canvas to a pixel
    const PcUiSpace *space = PcUiSpace_Get();
    Uint32 wideWidth = PC_CANVAS_WIDTH, wideHeight = PC_CANVAS_HEIGHT;
    if (space->frame.width && space->frame.height) {
        wideWidth = SDL_clamp((PC_CANVAS_WIDTH * space->scene.width / space->frame.width + 1) & ~1u, PC_CANVAS_WIDTH, PC_GX_CAPTURE_WIDEST);
        wideHeight = SDL_clamp((PC_CANVAS_HEIGHT * space->scene.height / space->frame.height + 1) & ~1u, PC_CANVAS_HEIGHT, PC_GX_CAPTURE_TALLEST);
    }
    if (wideFieldCapture && renderer.captureWideColor && (renderer.captureWideWidth != wideWidth || renderer.captureWideHeight != wideHeight)) {
        SDL_ReleaseGPUTexture(video->device, renderer.captureWideColor);
        renderer.captureWideColor = NULL;
    }
    if (wideFieldCapture && !renderer.captureWideColor) {
        SDL_GPUTextureCreateInfo info = { .type = SDL_GPU_TEXTURETYPE_2D,
                                          .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                          .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
                                          .width = wideWidth,
                                          .height = wideHeight,
                                          .layer_count_or_depth = 1,
                                          .num_levels = 1,
                                          .sample_count = SDL_GPU_SAMPLECOUNT_1 };
        renderer.captureWideColor = SDL_CreateGPUTexture(video->device, &info);
        renderer.captureWideWidth = wideWidth;
        renderer.captureWideHeight = wideHeight;
    }
    if (wideFieldCapture && sceneAlone &&
        (!renderer.captureWideDepth || renderer.wideDepthWidth != wideWidth || renderer.wideDepthHeight != wideHeight)) {
        if (renderer.captureWideDepth)
            SDL_ReleaseGPUTexture(video->device, renderer.captureWideDepth);
        SDL_GPUTextureCreateInfo info = { .type = SDL_GPU_TEXTURETYPE_2D,
                                          .format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
                                          .usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET,
                                          .width = wideWidth,
                                          .height = wideHeight,
                                          .layer_count_or_depth = 1,
                                          .num_levels = 1,
                                          .sample_count = SDL_GPU_SAMPLECOUNT_1 };
        renderer.captureWideDepth = SDL_CreateGPUTexture(video->device, &info);
        renderer.wideDepthWidth = wideWidth;
        renderer.wideDepthHeight = wideHeight;
    }
    if (wideFieldCapture && !renderer.captureWideDownload) {
        SDL_GPUTransferBufferCreateInfo download = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD,
                                                     .size = sizeof(PcGxWideCapture) };
        renderer.captureWideDownload = SDL_CreateGPUTransferBuffer(video->device, &download);
    }
    if (!renderer.captureColor || !renderer.captureDepth || !renderer.captureDownload ||
        (wideFieldCapture && (!renderer.captureWideColor || !renderer.captureWideDownload || (sceneAlone && !renderer.captureWideDepth))))
        goto fail;
    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(video->device);
    if (!commands)
        goto fail;
    if (wideFieldCapture && !sceneAlone) {
        // Of a window wider or taller than the capture goes, its middle
        PcViewport fitted = space->scene;
        Uint32 widest = space->frame.width ? wideWidth * space->frame.width / PC_CANVAS_WIDTH : fitted.width;
        Uint32 tallest = space->frame.height ? wideHeight * space->frame.height / PC_CANVAS_HEIGHT : fitted.height;
        if (fitted.width > widest) {
            fitted.x += (fitted.width - widest) / 2;
            fitted.width = widest;
        }
        if (fitted.height > tallest) {
            fitted.y += (fitted.height - tallest) / 2;
            fitted.height = tallest;
        }
        SDL_GPUBlitInfo blit = {
            .source = { .texture = renderer.color,
                        .x = fitted.x,
                        .y = fitted.y,
                        .w = fitted.width,
                        .h = fitted.height },
            .destination = { .texture = renderer.captureWideColor, .w = wideWidth, .h = wideHeight },
            .load_op = SDL_GPU_LOADOP_DONT_CARE,
            .filter = SDL_GPU_FILTER_LINEAR
        };
        SDL_BlitGPUTexture(commands, &blit);
    }
    SDL_GPUColorTargetInfo color = { .texture = renderer.captureColor,
                                     .clear_color = { 0, 0, 0, 1 },
                                     .load_op = SDL_GPU_LOADOP_CLEAR,
                                     .store_op = SDL_GPU_STOREOP_STORE };
    SDL_GPUDepthStencilTargetInfo depth = { .texture = renderer.captureDepth,
                                            .clear_depth = 1,
                                            .load_op = SDL_GPU_LOADOP_CLEAR,
                                            .store_op = SDL_GPU_STOREOP_DONT_CARE,
                                            .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE,
                                            .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(commands, &color, 1, &depth);
    PcGxVideoCounters.passes++;
    SDL_GPUBufferBinding binding = { .buffer = renderer.vertices };
    SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
    SDL_GPUBuffer *storage[] = { renderer.textures, renderer.palettes, renderer.backgrounds, renderer.rearPlane,
                                 renderer.wideCapture, renderer.uiTextures };
    SDL_BindGPUFragmentStorageBuffers(pass, 0, storage, 6);
    Uint32 mode = (control & (1u << 24)) ? 2 : 1;

    for (Uint32 i = 0; i < renderer.batchCount; i++) {
        const CaptureBatch *batch = &renderer.batches[i];
        if (mode == 2 && !batch->scene)
            continue;
        SDL_GPUViewport viewport = { .w = 256,
                                     .h = 192,
                                     .min_depth = batch->scene ? renderer.sceneMinDepth : 0,
                                     .max_depth = batch->scene ? renderer.sceneMaxDepth : 1 };
        SetViewport(commands, pass, &viewport, mode, batch->scene);
        SDL_BindGPUGraphicsPipeline(pass, renderer.pipelines[batch->pipeline]);
        PcGxVideoCounters.draws++, SDL_DrawGPUPrimitives(pass, batch->count, 1, batch->first, 0);
    }
    SDL_EndGPURenderPass(pass);
    if (wideFieldCapture && sceneAlone) {
        color.texture = renderer.captureWideColor;
        depth.texture = renderer.captureWideDepth;
        pass = SDL_BeginGPURenderPass(commands, &color, 1, &depth);
        PcGxVideoCounters.passes++;
        SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
        SDL_BindGPUFragmentStorageBuffers(pass, 0, storage, 6);
        // In the scene's own shape: the console's is what the scale takes it back to
        const float scale = renderer.sceneProjectionScaleX;
        renderer.sceneProjectionScaleX = 1;
        for (Uint32 i = 0; i < renderer.batchCount; i++) {
            const CaptureBatch *batch = &renderer.batches[i];
            if (!batch->scene)
                continue;
            SDL_GPUViewport viewport = { .w = (float)wideWidth, .h = (float)wideHeight, .min_depth = renderer.sceneMinDepth, .max_depth = renderer.sceneMaxDepth };
            SetViewport(commands, pass, &viewport, mode, true);
            SDL_BindGPUGraphicsPipeline(pass, renderer.pipelines[batch->pipeline]);
            PcGxVideoCounters.draws++, SDL_DrawGPUPrimitives(pass, batch->count, 1, batch->first, 0);
        }
        renderer.sceneProjectionScaleX = scale;
        SDL_EndGPURenderPass(pass);
    }
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
    SDL_GPUTextureRegion source = { .texture = renderer.captureColor, .w = 256, .h = 192, .d = 1 };
    SDL_GPUTextureTransferInfo destination = { .transfer_buffer = renderer.captureDownload };
    SDL_DownloadFromGPUTexture(copy, &source, &destination);
    if (wideFieldCapture) {
        source.texture = renderer.captureWideColor;
        source.w = wideWidth;
        source.h = wideHeight;
        destination.transfer_buffer = renderer.captureWideDownload;
        SDL_DownloadFromGPUTexture(copy, &source, &destination);
    }
    SDL_EndGPUCopyPass(copy);
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
    bool ok = fence && SDL_WaitForGPUFences(video->device, true, &fence, 1);
    if (ok) {
        const u8 *pixels = SDL_MapGPUTransferBuffer(video->device, renderer.captureDownload, false);
        ok = pixels != NULL;
        if (pixels) {
            u32 bank = (control >> 16) & 3;
            u32 offset = ((control >> 18) & 3) * 0x8000;
            if (bank == 3)
                renderer.probeValue = 0x8000;
            for (u32 i = 0; i < 256 * 192; i++) {
                u16 pixel =
                    0x8000 | (pixels[i * 4] >> 3) | ((pixels[i * 4 + 1] >> 3) << 5) | ((pixels[i * 4 + 2] >> 3) << 10);
                u32 address = bank * 0x20000 + ((offset + i * 2) & 0x1ffff);
                PcGxLcdc[address] = pixel & 255;
                PcGxLcdc[address + 1] = pixel >> 8;
                if (bank == 3 && (pixel & 31u) > (renderer.probeValue & 31u)) {
                    renderer.probeAddress = address;
                    renderer.probeValue = pixel;
                }
            }
            PcGxCapturedBanks |= 1u << bank;
            SDL_UnmapGPUTransferBuffer(video->device, renderer.captureDownload);
        }
        if (ok && wideFieldCapture) {
            const u8 *widePixels = SDL_MapGPUTransferBuffer(video->device, renderer.captureWideDownload, false);
            ok = widePixels != NULL;
            if (widePixels) {
                PcGxWideCaptureWidth = wideWidth;
                PcGxWideCaptureHeight = wideHeight;
                for (u32 i = 0; i < wideWidth * wideHeight; i++)
                    PcGxWideCapture[i] =
                        (u32)widePixels[i * 4] | ((u32)widePixels[i * 4 + 1] << 8) | ((u32)widePixels[i * 4 + 2] << 16);
                SDL_UnmapGPUTransferBuffer(video->device, renderer.captureWideDownload);
                PcGxWideCaptureValid = TRUE;
                PcGxWideCaptureVersion++;
            }
        }
    }
    if (fence)
        SDL_ReleaseGPUFence(video->device, fence);
    if (ok)
        return;
fail:
    PcGx.failed = true;
    SDL_snprintf(PcGx.error, sizeof(PcGx.error), "Screen capture failed: %s", SDL_GetError());
}

bool PcGxVideo_Screenshot(PcVideo *video, const char *path) {
    if (!renderer.color)
        return SDL_SetError("No rendered frame to capture");
    // One buffer, kept: a new one for each picture was never given back to the system while the game ran
    const Uint32 size = renderer.width * renderer.height * 4;
    if (renderer.shotDownload && renderer.shotSize != size) {
        SDL_ReleaseGPUTransferBuffer(video->device, renderer.shotDownload);
        renderer.shotDownload = NULL;
    }
    if (!renderer.shotDownload) {
        SDL_GPUTransferBufferCreateInfo info = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, .size = size };
        renderer.shotDownload = SDL_CreateGPUTransferBuffer(video->device, &info);
        renderer.shotSize = size;
    }
    SDL_GPUTransferBuffer *download = renderer.shotDownload;
    if (!download)
        return false;
    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(video->device);
    if (!commands)
        return false;
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
    SDL_GPUTextureRegion source = { .texture = renderer.color, .w = renderer.width, .h = renderer.height, .d = 1 };
    SDL_GPUTextureTransferInfo dest = { .transfer_buffer = download };
    SDL_DownloadFromGPUTexture(copy, &source, &dest);
    SDL_EndGPUCopyPass(copy);
    SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
    bool ok = fence && SDL_WaitForGPUFences(video->device, true, &fence, 1);
    if (ok) {
        void *pixels = SDL_MapGPUTransferBuffer(video->device, download, false);
        if (pixels) {
            SDL_Surface *surface = SDL_CreateSurfaceFrom(renderer.width, renderer.height, SDL_PIXELFORMAT_RGBA32,
                                                         pixels, renderer.width * 4);
            ok = surface && SDL_SaveBMP(surface, path);
            SDL_DestroySurface(surface);
            SDL_UnmapGPUTransferBuffer(video->device, download);
        } else
            ok = false;
    }
    if (fence)
        SDL_ReleaseGPUFence(video->device, fence);
    return ok;
}
