#include "dex_skin.h"
#include "gx_backend.h"
#include "settings.h"
#include "texture_detail.h"
#include "field_fences.h"
#include "system/wipe.h"
#include "ui_draw.h"
#include "ui_theme.h"
#include "battle_world/world.h"
#include <stddef.h>

static const Uint32 vertex_code[] =
#include "gx_vert.h"
    ;
// The builds of gx.frag:
// - flat: the backgrounds, sprites, the port's own pictures, the rear plane and the sky
// - solid: the scene's opaque polygons without holes. Nothing in it can leave a pixel out, so that the GPU knows before
//   the shader runs which pixels are hidden by what lies in front.
// - cut: opaque ones whose texture has holes
// - scene: whatever else is in the scene
// - distance: all of the scene in a battle's map and where the game asks for depth that goes by the distance
enum { BUILD_FLAT, BUILD_SCENE, BUILD_DISTANCE, BUILD_SOLID, BUILD_CUT, BUILDS };
// Of each build, opaque, blended, or blended and in the depth buffer; of the solid one, the faces that are drawn
enum { KINDS = 3 };
static const Uint32 flat_code[] =
#include "gx_frag.h"
    ;
static const Uint32 scene_code[] =
#include "gx_scene_frag.h"
    ;
static const Uint32 solid_code[] =
#include "gx_solid_frag.h"
    ;
static const Uint32 cut_code[] =
#include "gx_cut_frag.h"
    ;
static const Uint32 distance_code[] =
#include "gx_scene_frag_distance.h"
    ;
static const Uint32 detail_scene_code[] =
#include "gx_detail_frag.h"
    ;
static const Uint32 detail_distance_code[] =
#include "gx_detail_frag_distance.h"
    ;
typedef struct {
    Uint32 first, count;
    unsigned pipeline;
    bool scene;
    Uint8 part;
} CaptureBatch;
// What of a polygon is drawn: all of it, only what the edges of a cut-out cover in part, or only the solid pixels of a
// texture with shades of alpha
enum { PART_ALL, PART_EDGES, PART_SOLID };
// Triangles of the frame that follow one another and are drawn alike
typedef struct {
    Uint32 first, count;
    Uint8 layer, pipeline;
    bool late, cutOut, shaded, scene, ui;
} Run;

static struct {
    // By samples (1, 2, 4), by the shader's build and by its kind
    SDL_GPUGraphicsPipeline *pipelines[3][BUILDS][KINDS];
    // Whether those of a number of samples were made, or tried in vain
    bool asked[3];
    SDL_GPUTransferBuffer *shotDownload;
    Uint32 shotSize;
    SDL_GPUBuffer *vertices, *textures, *palettes, *backgrounds, *rearPlane, *wideCapture;
    // A battle's map: its triangles, sent once for each battle, and the textures and palettes of its encounter
    SDL_GPUBuffer *backdropTextures, *backdropPalettes, *worldVertices;
    Uint32 worldCapacity, worldGeneration;
    // Kept from battle to battle: the memory of one that is released is not given back
    SDL_GPUTransferBuffer *worldUpload;
    Uint32 worldUploadCapacity;
    // What of the game's memory was last sent (0: nothing yet)
    u32 textureVersion, paletteVersion, captureVersion;
    // How many vertices there is room for, in vertices and in upload
    Uint32 vertexCapacity;
    // The port's own pictures
    SDL_GPUBuffer *uiTextures;
    // A copy of what the GPU holds: of each, only the blocks that differ from it are sent
    bool memorySent;
    u8 sentTextures[PC_GX_TEX_BYTES], sentPalettes[PC_GX_PLTT_BYTES], sentUiTextures[PC_UI_TEX_BYTES];
    PcGxBackgroundState sentBackgrounds[2];
    // What the rear plane was last made of: its registers, and the number of its image
    u32 sentRear[5];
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
    // A polygon with shades of alpha is drawn twice
    CaptureBatch batches[PC_GX_MAX_VERTICES / 3 * 2 + 1];
    Uint32 batchCount;
    Run runs[PC_GX_MAX_VERTICES / 3];
    Uint32 runCount;
    float sceneMinDepth, sceneMaxDepth;
    float sceneProjectionScaleX;
    // PART_ of what is being drawn
    Uint8 part;
    // Nothing of the scene can lie behind the rear plane
    bool rearFar;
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
        Uint32 worldMode, shadowCount, part;
        float sky[4], shadowStyle[4], fog[4], fogRange[4], tint[4], shadows[8][4];
        Uint32 captureSize[4];
        float clouds[4], heavens[4];
        Uint32 film;
    } state = { .rect = { viewport->x, viewport->y, viewport->w, viewport->h },
                .depth = { viewport->min_depth, viewport->max_depth, scene && !renderer.rearFar ? 1 : 0, scene && PcGx.w_buffer ? 1 : 0 },
                .captureMode = captureMode,
                .spriteFilter = PcSettings_Get()->spriteFilter,
                .wideCaptureActive = !captureMode && PcGx_WideCaptureActive(),
                .part = renderer.part,
                .film = PcGx.film,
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
        SDL_memcpy(state.clouds, world->clouds, sizeof(world->clouds));
        SDL_memcpy(state.heavens, world->heavens, sizeof(world->heavens));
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

static bool HasHoles(const PcGxVertex *v) {
    unsigned format = (v->texture >> 26) & 7;
    return format == 5 || format == 7 || (format >= 2 && format <= 4 && v->texture & 1u << 29);
}

// The pipeline of a polygon, as build * KINDS + kind. Polygons are the scene's also on screens that show nothing else;
// composed is whether they lie among 2D layers.
static unsigned PipelineOf(const PcGxVertex *v, bool composed) {
    const unsigned kind = DrawPipeline(v), faces = v->polygon & 192;
    if (v->polygon & (0xc0000000u | PC_GX_POLYGON_UI))
        return BUILD_FLAT * KINDS + kind;
    if (composed && PcGx.w_buffer)
        return BUILD_DISTANCE * KINDS + kind;
    if (kind || PcTextureDetail_Enabled())
        return BUILD_SCENE * KINDS + kind;
    if (HasHoles(v) || !renderer.rearFar || !faces)
        return BUILD_CUT * KINDS;
    // Both faces, the front, the back
    return BUILD_SOLID * KINDS + (faces == 192 ? 0 : faces == 128 ? 1 : 2);
}
static SDL_GPUGraphicsPipeline *Pipeline(unsigned samples, unsigned pipeline) {
    return renderer.pipelines[samples][pipeline / KINDS][pipeline % KINDS];
}

static bool LateBlend(const PcGxVertex *v, int pipeline) {
    return pipeline != 0 && !(v->polygon & 0x40000000u);
}

// An opaque polygon whose texture can have holes. Their edges cover some pixels in part: those are left out when the
// polygon is drawn, and laid over what is behind them once everything opaque is there.
static bool CutOut(const PcGxVertex *v) {
    return !(v->polygon & (0xc0000000u | PC_GX_POLYGON_UI)) && !DrawPipeline(v) && HasHoles(v);
}

// A polygon that blends for its texture alone, which has shades of alpha: a fence with its shadow in one picture. The
// console decides pixel by pixel, and one that comes out solid is in the depth buffer whatever its polygon is.
static bool Shaded(const PcGxVertex *v) {
    return !(v->polygon & (0xc0000000u | PC_GX_POLYGON_UI)) && DrawPipeline(v) == 1 && v->color[3] >= 1;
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
    return 1;
}

static bool DrawnAlike(const Run *a, const Run *b) {
    return a->layer == b->layer && a->pipeline == b->pipeline && a->late == b->late && a->scene == b->scene && a->ui == b->ui;
}

// The list is gone through once here, and its runs for each layer and phase
static void FindRuns(float sceneDepth) {
    renderer.runCount = 0;
    for (u32 i = 0; i < PcGx.vertex_count; i += 3) {
        const PcGxVertex *v = &PcGx.vertices[i];
        const int kind = DrawPipeline(v);
        const bool scene = PcGx.composite_scene && !(v->polygon & (0xc0000000u | PC_GX_POLYGON_UI));
        // The port's own polygons and the 2D pictures carried past the frame share the scene's rectangle
        const Run run = { i, 3, (Uint8)DrawLayer(v, sceneDepth), (Uint8)PipelineOf(v, scene), LateBlend(v, kind), CutOut(v), Shaded(v), scene,
                          (v->polygon & (PC_GX_POLYGON_UI | PC_GX_POLYGON_SCENE_SPACE)) != 0 };
        Run *last = renderer.runCount ? &renderer.runs[renderer.runCount - 1] : NULL;
        if (last && DrawnAlike(last, &run) && last->cutOut == run.cutOut && last->shaded == run.shaded)
            last->count += 3;
        else
            renderer.runs[renderer.runCount++] = run;
    }
}

// The buffers of a frame's vertices and of all that is sent for it hold as many vertices as a frame has had, not as many
// as one may have: each is there once more for every frame on its way
static bool ReserveVertices(PcVideo *video, Uint32 count) {
    if (count <= renderer.vertexCapacity)
        return true;
    Uint32 capacity = SDL_max(renderer.vertexCapacity, 1);
    while (capacity < count)
        capacity *= 2;
    const Uint32 bytes = capacity * sizeof(PcGxVertex) + sizeof(rearVertices);
    SDL_GPUBufferCreateInfo buffer_info = { .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = bytes };
    SDL_GPUTransferBufferCreateInfo transfer_info = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
                                                      .size = bytes + sizeof(PcGx.textures) + sizeof(PcGx.palettes) +
                                                              PC_FIELD_FENCES_TEX_BYTES + PC_FIELD_FENCES_PLTT_BYTES +
                                                              2 * sizeof(PcGxBackgroundState) +
                                                              256 * 192 * sizeof(PcGxRearPixel) + sizeof(PcGxWideCapture) +
                                                              PC_GX_TEX_BYTES + PC_GX_PLTT_BYTES + PC_UI_TEX_BYTES };
    SDL_GPUBuffer *vertices = SDL_CreateGPUBuffer(video->device, &buffer_info);
    SDL_GPUTransferBuffer *upload = SDL_CreateGPUTransferBuffer(video->device, &transfer_info);
    if (!vertices || !upload) {
        if (vertices)
            SDL_ReleaseGPUBuffer(video->device, vertices);
        if (upload)
            SDL_ReleaseGPUTransferBuffer(video->device, upload);
        return false;
    }
    if (renderer.vertices)
        SDL_ReleaseGPUBuffer(video->device, renderer.vertices);
    if (renderer.upload)
        SDL_ReleaseGPUTransferBuffer(video->device, renderer.upload);
    renderer.vertices = vertices;
    renderer.upload = upload;
    renderer.vertexCapacity = capacity;
    return true;
}

static void ReleasePipelines(PcVideo *video, unsigned level) {
    for (unsigned each = 0; each < BUILDS * KINDS; each++) {
        if (renderer.pipelines[level][each / KINDS][each % KINDS])
            SDL_ReleaseGPUGraphicsPipeline(video->device, renderer.pipelines[level][each / KINDS][each % KINDS]);
        renderer.pipelines[level][each / KINDS][each % KINDS] = NULL;
    }
}
// The pipelines for one number of samples: those of no multisampling are always there, the others once they are asked for
static bool CreatePipelines(PcVideo *video, unsigned level) {
    const SDL_GPUSampleCount samples[] = { SDL_GPU_SAMPLECOUNT_1, SDL_GPU_SAMPLECOUNT_2, SDL_GPU_SAMPLECOUNT_4 };
    if (renderer.asked[level])
        return renderer.pipelines[level][BUILD_FLAT][0];
    renderer.asked[level] = true;
    if (!SDL_GPUTextureSupportsSampleCount(video->device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, samples[level]) ||
        !SDL_GPUTextureSupportsSampleCount(video->device, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, samples[level]))
        return false;
    SDL_GPUShaderCreateInfo shader_info = { .code = (const Uint8 *)vertex_code,
                                            .code_size = sizeof(vertex_code),
                                            .entrypoint = "main",
                                            .format = SDL_GPU_SHADERFORMAT_SPIRV,
                                            .stage = SDL_GPU_SHADERSTAGE_VERTEX,
                                            .num_uniform_buffers = 1 };
    SDL_GPUShader *vert = SDL_CreateGPUShader(video->device, &shader_info);
    if (!vert)
        return false;
    shader_info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    const bool detail = PcTextureDetail_Enabled();
    const struct {
        const Uint32 *code;
        size_t size;
        Uint32 buffers;
    } builds[BUILDS] = {
        [BUILD_FLAT] = { flat_code, sizeof(flat_code), 6 },
        [BUILD_SCENE] = { detail ? detail_scene_code : scene_code, detail ? sizeof(detail_scene_code) : sizeof(scene_code), detail ? 7 : 6 },
        [BUILD_SOLID] = { solid_code, sizeof(solid_code), 6 },
        [BUILD_CUT] = { cut_code, sizeof(cut_code), 6 },
        [BUILD_DISTANCE] = { detail ? detail_distance_code : distance_code,
                             detail ? sizeof(detail_distance_code) : sizeof(distance_code), detail ? 7 : 6 },
    };
    SDL_GPUShader *frags[BUILDS];
    bool created = true;
    for (int build = 0; build < BUILDS; build++) {
        shader_info.code = (const Uint8 *)builds[build].code;
        shader_info.code_size = builds[build].size;
        shader_info.num_storage_buffers = builds[build].buffers;
        frags[build] = SDL_CreateGPUShader(video->device, &shader_info);
        created = created && frags[build];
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
        .vertex_input_state = { .vertex_buffer_descriptions = &buffer,
                                .num_vertex_buffers = 1,
                                .vertex_attributes = attributes,
                                .num_vertex_attributes = 4 },
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = { .fill_mode = SDL_GPU_FILLMODE_FILL,
                              .cull_mode = SDL_GPU_CULLMODE_NONE,
                              .front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE },
        .multisample_state = { .sample_count = samples[level] },
        .depth_stencil_state = { .compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL,
                                 .enable_depth_test = true,
                                 .enable_depth_write = true },
        .target_info = { .color_target_descriptions = &target,
                         .num_color_targets = 1,
                         .has_depth_stencil_target = true,
                         .depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT },
    };
    for (int each = 0; created && each < BUILDS * KINDS; each++) {
        const int build = each / KINDS, kind = each % KINDS;
        // The solid build is only ever opaque, the cut one never in the last kind, and the first of the scene's is for
        // the enlarged copies
        if ((build == BUILD_CUT && kind == 2) || (build == BUILD_SCENE && kind == 0 && !detail))
            continue;
        const int blend = build == BUILD_SOLID ? 0 : kind;
        const SDL_GPUCullMode faces[KINDS] = { SDL_GPU_CULLMODE_NONE, SDL_GPU_CULLMODE_BACK, SDL_GPU_CULLMODE_FRONT };
        pipeline.rasterizer_state.cull_mode = faces[build == BUILD_SOLID ? kind : 0];
        pipeline.fragment_shader = frags[build];
        target.blend_state = (SDL_GPUColorTargetBlendState){ .enable_blend = blend != 0,
                                                             .src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA,
                                                             .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                                                             .color_blend_op = SDL_GPU_BLENDOP_ADD,
                                                             .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
                                                             .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                                                             .alpha_blend_op = SDL_GPU_BLENDOP_ADD };
        pipeline.depth_stencil_state.enable_depth_write = blend != 1;
        renderer.pipelines[level][build][kind] = SDL_CreateGPUGraphicsPipeline(video->device, &pipeline);
        created = renderer.pipelines[level][build][kind];
    }
    SDL_ReleaseGPUShader(video->device, vert);
    for (int build = 0; build < BUILDS; build++)
        if (frags[build])
            SDL_ReleaseGPUShader(video->device, frags[build]);
    if (!created)
        ReleasePipelines(video, level);
    return created;
}

bool PcGxVideo_Init(PcVideo *video) {
    if (!CreatePipelines(video, 0))
        return false;
    SDL_GPUBufferCreateInfo buffer_info = { .usage = SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ,
                                            .size = sizeof(PcGx.textures) + PC_FIELD_FENCES_TEX_BYTES };
    renderer.textures = SDL_CreateGPUBuffer(video->device, &buffer_info);
    buffer_info.size = sizeof(PcGx.palettes) + PC_FIELD_FENCES_PLTT_BYTES;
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
    renderer.video = video;
    PcGx_SetCaptureCallback(CaptureScreen);
    return renderer.textures && renderer.palettes && renderer.backdropTextures && renderer.backdropPalettes &&
           renderer.uiTextures && renderer.backgrounds && renderer.rearPlane && renderer.wideCapture &&
           ReserveVertices(video, 32768) && PcDexSkin_Init(video);
}
void PcGxVideo_Destroy(PcVideo *video) {
    PcGx_SetCaptureCallback(NULL);
    SDL_WaitForGPUIdle(video->device);
    PcDexSkin_Destroy(video);
    PcTextureDetail_Destroy(video->device);
    for (unsigned level = 0; level < 3; level++)
        ReleasePipelines(video, level);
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
    if (renderer.worldUpload)
        SDL_ReleaseGPUTransferBuffer(video->device, renderer.worldUpload);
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
    // Test aid: POKEBW2_TEST_ANTIALIASING=0..2 stands in for the setting
    const char *asked = SDL_getenv("POKEBW2_TEST_ANTIALIASING");
    if (asked)
        samples = SDL_min((unsigned)SDL_atoi(asked), 2u);
    if (samples && !CreatePipelines(video, samples))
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
    info.format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT;
    info.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
    SDL_GPUTexture *depth = SDL_CreateGPUTexture(video->device, &info);
    if (!depth) {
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
            SDL_ReleaseGPUTexture(video->device, color);
            SDL_ReleaseGPUTexture(video->device, depth);
            return false;
        }
    }
    // Publish the new target set only after every allocation has succeeded.
    if (renderer.edge)
        SDL_ReleaseGPUTexture(video->device, renderer.edge);
    renderer.edge = NULL;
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
static void EdgeExtend(PcVideo *video, SDL_GPUCommandBuffer *commands, SDL_GPUViewport frame, PcViewport whole) {
    if (!renderer.edge) {
        SDL_GPUTextureCreateInfo info = { .type = SDL_GPU_TEXTURETYPE_2D,
                                          .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                          .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
                                          .width = 2 * EDGE_STRIP,
                                          .height = renderer.height,
                                          .layer_count_or_depth = 1,
                                          .num_levels = 1 };
        renderer.edge = SDL_CreateGPUTexture(video->device, &info);
        if (!renderer.edge)
            return;
    }
    // The 4:3 picture stands in the middle of the 16:9 frame (PC_PICTURE_X, PC_PICTURE_WIDTH of the canvas). What
    // is at its sides goes on outwards: the strip of the picture next to each side, 16 of the game's pixels wide,
    // is repeated. Level lines and flat or graded ground run straight on, and a pattern that repeats within 16
    // pixels (the checks of the bands) continues unbroken. The strips go by way of a picture of their own,
    // since a picture cannot be copied onto itself.
    // Only whole pixels are taken: where a side falls inside a pixel, that pixel is part picture and part black
    const float left = SDL_ceilf(frame.x + frame.w * PC_PICTURE_X / PC_CANVAS_WIDTH);
    const float right = SDL_floorf(frame.x + frame.w * (PC_PICTURE_X + PC_PICTURE_WIDTH) / PC_CANVAS_WIDTH);
    const float period = frame.w * PC_PICTURE_WIDTH / PC_CANVAS_WIDTH / 256 * 16;
    const float edgeLeft = (float)whole.x, edgeRight = (float)(whole.x + whole.width);
    const Uint32 top = (Uint32)SDL_max(SDL_roundf(frame.y), 0.0f), height = (Uint32)SDL_roundf(frame.y + frame.h) - top;
    const Uint32 strip = (Uint32)SDL_roundf(period);
    if (strip >= 2 && strip <= EDGE_STRIP) {
        const Uint32 from[2] = { (Uint32)left, (Uint32)right - strip };
        for (int side = 0; side < 2; side++) {
            SDL_GPUBlitInfo out = { .source = { .texture = renderer.color, .x = from[side], .y = top, .w = strip, .h = height },
                                    .destination = { .texture = renderer.edge, .x = (Uint32)side * EDGE_STRIP, .y = top, .w = strip,
                                                     .h = height },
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
                SDL_GPUBlitInfo back = { .source = { .texture = renderer.edge, .x = (Uint32)side * EDGE_STRIP + s0, .y = top, .w = s1 - s0,
                                                     .h = height },
                                         .destination = { .texture = renderer.color, .x = x0, .y = top, .w = x1 - x0, .h = height },
                                         .load_op = SDL_GPU_LOADOP_LOAD,
                                         .filter = SDL_GPU_FILTER_NEAREST };
                SDL_BlitGPUTexture(commands, &back);
            }
    }
}

PcGxVideoStats PcGxVideoCounters;

// The parts of the transfer that go to the GPU this frame: at most about a hundred, were every block to change
enum { SEND_BLOCK = 32768, SEND_PARTS = 128 };
static struct {
    Uint8 *mapped;
    Uint32 used, count;
    struct {
        SDL_GPUBuffer *buffer;
        Uint32 from, to, size;
    } parts[SEND_PARTS];
} sending;

static void Send(SDL_GPUBuffer *buffer, Uint32 to, const void *data, Uint32 size) {
    SDL_memcpy(sending.mapped + sending.used, data, size);
    const Uint32 last = sending.count - 1;
    if (sending.count && sending.parts[last].buffer == buffer && sending.parts[last].to + sending.parts[last].size == to) {
        sending.parts[last].size += size;
    } else {
        sending.parts[sending.count].buffer = buffer;
        sending.parts[sending.count].from = sending.used;
        sending.parts[sending.count].to = to;
        sending.parts[sending.count++].size = size;
    }
    sending.used += size;
}

// Sends the blocks of data that are not what was last sent, and says whether there were any
static bool SendChanged(SDL_GPUBuffer *buffer, Uint32 to, void *sent, const void *data, Uint32 size) {
    bool changed = false;
    for (Uint32 at = 0; at < size; at += SEND_BLOCK) {
        const Uint32 block = SDL_min(size - at, SEND_BLOCK);
        if (renderer.memorySent && !SDL_memcmp((u8 *)sent + at, (const u8 *)data + at, block))
            continue;
        SDL_memcpy((u8 *)sent + at, (const u8 *)data + at, block);
        Send(buffer, to + at, (const u8 *)data + at, block);
        changed = true;
    }
    return changed;
}

static void SendBackgrounds(void) {
    for (unsigned i = 0; i < 2; i++) {
        PcGxBackgroundState *sent = &renderer.sentBackgrounds[i];
#define SEND_MEMBER(member, data, size)                                                                                \
    SendChanged(renderer.backgrounds, (Uint32)(i * sizeof(*sent) + offsetof(PcGxBackgroundState, member)),             \
                &sent->member, data, size)
        // The second screen has 128K of each kind, and the shader reads no further
        SEND_MEMBER(vram, PcGxBackground[i], i ? 131072 : sizeof(sent->vram));
        SEND_MEMBER(palette, PcGx2D[i].background_palette, sizeof(sent->palette));
        SEND_MEMBER(extended_palette, PcGx2D[i].background_extended_palette, sizeof(sent->extended_palette));
        SEND_MEMBER(object, PcGx2D[i].object, i ? 131072 : sizeof(sent->object));
        SEND_MEMBER(object_palette, PcGx2D[i].object_palette, sizeof(sent->object_palette));
        SEND_MEMBER(object_extended_palette, PcGx2D[i].object_extended_palette, sizeof(sent->object_extended_palette));
        SEND_MEMBER(oam, PcGx2D[i].oam, sizeof(sent->oam));
        SEND_MEMBER(registers, PcGxRegisters[i].words, sizeof(sent->registers));
        SEND_MEMBER(display, i ? &PcGxSubDisplay : &PcGxMainDisplay, sizeof(sent->display));
#undef SEND_MEMBER
    }
}

static void SendRearPlane(void) {
    static PcGxRearPixel pixels[256 * 192];
    const u32 rear[5] = { PcGxDisplay3D & REG_G3X_DISP3DCNT_PRI_MASK, reg_G3X_CLRIMAGE_OFFSET, reg_G3X_CLEAR_COLOR, reg_G3X_CLEAR_DEPTH,
                          PcGxClearImageVersion };
    renderer.rearFar = !rear[0] && (rear[3] & 0x7fff) == 0x7fff;
    if (renderer.memorySent && !SDL_memcmp(renderer.sentRear, rear, sizeof(rear)))
        return;
    SDL_memcpy(renderer.sentRear, rear, sizeof(rear));
    PcGx_ReadRearPlane(pixels);
    Send(renderer.rearPlane, 0, pixels, sizeof(pixels));
}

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
    if (!Resize(video, width, height) || !ReserveVertices(video, PcGx.vertex_count)) {
        SDL_SubmitGPUCommandBuffer(commands);
        return false;
    }
    Uint32 vertex_bytes = PcGx.vertex_count * sizeof(PcGxVertex) + sizeof(rearVertices);
    Uint8 *mapped = SDL_MapGPUTransferBuffer(video->device, renderer.upload, true);
    if (!mapped) {
        SDL_SubmitGPUCommandBuffer(commands);
        return false;
    }
    const bool fencesChanged = PcFieldFences_Resolve(PcGx.vertices, PcGx.vertex_count, PcGx.textures, PcGx.palettes,
                                                     (u64)PcGxTextureVersion << 32 | PcGxPaletteVersion);
    PcTextureDetail_Resolve(PC_TEXTURE_DETAIL_FRAME, PcGx.vertices, PcGx.vertex_count, PcGx.textures, PcGx.palettes,
                            (u64)PcGxTextureVersion << 32 | PcGxPaletteVersion);
    sending.mapped = mapped;
    sending.used = sending.count = 0;
    Send(renderer.vertices, 0, PcGx.vertices, vertex_bytes - sizeof(rearVertices));
    Send(renderer.vertices, vertex_bytes - sizeof(rearVertices), rearVertices, sizeof(rearVertices));
    // The game's textures, their palettes and the wide capture are looked at only when their writers have counted a
    // change (gx_backend.h); the backgrounds' memory, which the game also writes by itself, is compared every frame
    const bool texturesChanged = renderer.textureVersion != PcGxTextureVersion, palettesChanged = renderer.paletteVersion != PcGxPaletteVersion;
    FollowDimmedCapture();
    const bool captureChanged = renderer.captureVersion != PcGxWideCaptureVersion;
    CheckVersions(texturesChanged, palettesChanged, captureChanged);
    if (texturesChanged)
        SendChanged(renderer.textures, 0, renderer.sentTextures, PcGx.textures, sizeof(PcGx.textures));
    if (palettesChanged)
        SendChanged(renderer.palettes, 0, renderer.sentPalettes, PcGx.palettes, sizeof(PcGx.palettes));
    if (fencesChanged) {
        Send(renderer.textures, PC_GX_TEX_BYTES, PcFieldFenceTextures, PC_FIELD_FENCES_TEX_BYTES);
        Send(renderer.palettes, PC_GX_PLTT_BYTES, PcFieldFencePalettes, PC_FIELD_FENCES_PLTT_BYTES);
    }
    SendBackgrounds();
    SendRearPlane();
    if (captureChanged)
        Send(renderer.wideCapture, 0, PcGxWideCapture, sizeof(PcGxWideCapture));
    // A battle's map is sent when the battle changes, not every frame
    const PcBwFrame *world = PcBattleWorld_Frame();
    bool worldChanged = world && world->generation != renderer.worldGeneration;
    if (worldChanged) {
        Uint32 bytes = world->vertexCount * sizeof(PcGxVertex);
        if (bytes > renderer.worldCapacity) {
            if (renderer.worldVertices)
                SDL_ReleaseGPUBuffer(video->device, renderer.worldVertices);
            SDL_GPUBufferCreateInfo info = { .usage = SDL_GPU_BUFFERUSAGE_VERTEX, .size = bytes };
            renderer.worldVertices = SDL_CreateGPUBuffer(video->device, &info);
            renderer.worldCapacity = renderer.worldVertices ? bytes : 0;
        }
        if (bytes > renderer.worldUploadCapacity) {
            if (renderer.worldUpload)
                SDL_ReleaseGPUTransferBuffer(video->device, renderer.worldUpload);
            SDL_GPUTransferBufferCreateInfo info = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes };
            renderer.worldUpload = SDL_CreateGPUTransferBuffer(video->device, &info);
            renderer.worldUploadCapacity = renderer.worldUpload ? bytes : 0;
        }
        void *target = renderer.worldVertices && renderer.worldUpload
                           ? SDL_MapGPUTransferBuffer(video->device, renderer.worldUpload, true)
                           : NULL;
        if (target) {
            // The scene's own list, which stays as it is until its generation changes
            PcTextureDetail_Resolve(PC_TEXTURE_DETAIL_WORLD, (PcGxVertex *)world->vertices, world->vertexCount,
                                    world->textures, world->palettes, world->generation);
            SDL_memcpy(target, world->vertices, bytes);
            SDL_UnmapGPUTransferBuffer(video->device, renderer.worldUpload);
            Send(renderer.backdropTextures, 0, world->textures, PC_GX_TEX_BYTES);
            Send(renderer.backdropPalettes, 0, world->palettes, PC_GX_PLTT_BYTES);
        } else {
            worldChanged = false;
        }
    }
    if (world && !worldChanged && world->generation != renderer.worldGeneration)
        world = NULL;
    const bool uiChanged = SendChanged(renderer.uiTextures, 0, renderer.sentUiTextures, PcUiTextures, PC_UI_TEX_BYTES);
    renderer.memorySent = true;
    renderer.textureVersion = PcGxTextureVersion;
    renderer.paletteVersion = PcGxPaletteVersion;
    renderer.captureVersion = PcGxWideCaptureVersion;
    SDL_UnmapGPUTransferBuffer(video->device, renderer.upload);
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
    for (Uint32 i = 0; i < sending.count; i++) {
        SDL_GPUTransferBufferLocation source = { .transfer_buffer = renderer.upload, .offset = sending.parts[i].from };
        SDL_GPUBufferRegion dest = { .buffer = sending.parts[i].buffer, .offset = sending.parts[i].to, .size = sending.parts[i].size };
        // The vertices are all new; what is sent in part must keep the rest of its buffer
        SDL_UploadToGPUBuffer(copy, &source, &dest, dest.buffer == renderer.vertices);
    }
    if (worldChanged) {
        SDL_GPUTransferBufferLocation worldSource = { .transfer_buffer = renderer.worldUpload };
        SDL_GPUBufferRegion worldDest = { .buffer = renderer.worldVertices,
                                          .size = world->vertexCount * sizeof(PcGxVertex) };
        SDL_UploadToGPUBuffer(copy, &worldSource, &worldDest, false);
        renderer.worldGeneration = world->generation;
    }
    PcGxVideoCounters.uploadBytes += sending.used + (worldChanged ? world->vertexCount * sizeof(PcGxVertex) : 0);
    PcGxVideoCounters.uiUploads += uiChanged;
    PcGxVideoCounters.vertices += PcGx.vertex_count;
    PcTextureDetail_Upload(video->device, copy, PC_TEXTURE_DETAIL_FRAME);
    PcTextureDetail_Upload(video->device, copy, PC_TEXTURE_DETAIL_WORLD);
    SDL_EndGPUCopyPass(copy);
    // The space the frame was drawn in, if it was drawn for this size; the frame's 16:9 rectangle holds the game's
    // own picture, and the scene's holds what fills the window: a wide 3D scene and the port's own pass
    PcUiSpace space = *PcUiSpace_Get();
    if (space.pixelWidth != width || space.pixelHeight != height)
        space = PcSettings_Space(width, height);
    PcViewport fitted = space.frame, whole = space.scene;
    bool skinDrawn =
        !PcGx.battle_ui && PcGx.menu_layer_count && fitted.width && fitted.height;
    unsigned samples = skinDrawn ? 0 : renderer.samples;
    SDL_GPUColorTargetInfo color = { .texture = samples ? renderer.msColor : renderer.color,
                                     .resolve_texture = samples ? renderer.color : NULL,
                                     .clear_color = { 0, 0, 0, 1 },
                                     .load_op = SDL_GPU_LOADOP_CLEAR,
                                     .store_op = samples ? SDL_GPU_STOREOP_RESOLVE : SDL_GPU_STOREOP_STORE };
    u32 brightness = PcGxRegisters[0].words[27];
    if ((brightness >> 14) == 1) {
        float white = SDL_min(brightness & 31u, 16u) / 16.0f;
        color.clear_color.r = white;
        color.clear_color.g = white;
        color.clear_color.b = white;
    }
    // The canvas under every full-screen menu (section 5)
    if (skinDrawn)
        color.clear_color = (SDL_FColor){ ((PC_UI_CANVAS >> 16) & 255) / 255.0f, ((PC_UI_CANVAS >> 8) & 255) / 255.0f,
                                          (PC_UI_CANVAS & 255) / 255.0f, 1 };
    // Keep depth stored across the multisample-to-UI pass switch; discarding depth at the switch
    // produces depth-target faults on the tested NVIDIA Vulkan driver. Nothing reads it after the frame's last pass.
    const bool passes = samples || PcGx.edge_extend;
    SDL_GPUDepthStencilTargetInfo depth = { .texture = samples ? renderer.msDepth : renderer.depth,
                                            .clear_depth = 1,
                                            .load_op = SDL_GPU_LOADOP_CLEAR,
                                            .store_op = passes ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE,
                                            .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE,
                                            .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE };
    SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(commands, &color, 1, &depth);
    PcGxVideoCounters.passes++;
    const float enlarged = PcGx.picture_scale > 0 ? PcGx.picture_scale : 1;
    SDL_GPUViewport viewport = { .x = fitted.x - fitted.width * (enlarged - 1) / 2,
                                 .y = fitted.y - fitted.height * (enlarged - 1) / 2,
                                 .w = fitted.width * enlarged,
                                 .h = fitted.height * enlarged,
                                 .min_depth = 0,
                                 .max_depth = 1 };
    if (skinDrawn)
        PcMenuSkin_Blit(commands, pass, &space);
    if (fitted.width && fitted.height)
        SDL_SetGPUViewport(pass, &viewport);
    SDL_GPUBufferBinding binding = { .buffer = renderer.vertices };
    SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
    SDL_GPUBuffer *storage[] = { renderer.textures, renderer.palettes, renderer.backgrounds, renderer.rearPlane,
                                 renderer.wideCapture, renderer.uiTextures };
    SDL_BindGPUFragmentStorageBuffers(pass, 0, storage, 6);
    PcTextureDetail_Bind(video->device, pass, PC_TEXTURE_DETAIL_FRAME);
    Uint32 captureMode = 0;
    SetViewport(commands, pass, &viewport, captureMode, false);
    // The port's own pass covers the scene; a wide 3D scene fills it too, at the window's own shape
    SDL_GPUViewport ui_viewport = { .x = (float)whole.x, .y = (float)whole.y, .w = (float)whole.width,
                                    .h = (float)whole.height, .min_depth = 0, .max_depth = 1 };
    SDL_GPUViewport sceneBase = PcGx.wide_scene ? ui_viewport : viewport;
    if (PcGx.edge_extend) {
        sceneBase.x = ui_viewport.x;
        sceneBase.w = ui_viewport.w;
    }
    SDL_GPUViewport scene_viewport = viewport;
    if (PcGx.composite_scene) {
        scene_viewport.x = sceneBase.x + PcGx.scene_viewport.x * sceneBase.w / PC_CANVAS_WIDTH;
        scene_viewport.y = sceneBase.y + PcGx.scene_viewport.y * sceneBase.h / PC_CANVAS_HEIGHT;
        scene_viewport.w = PcGx.scene_viewport.width * sceneBase.w / PC_CANVAS_WIDTH;
        scene_viewport.h = PcGx.scene_viewport.height * sceneBase.h / PC_CANVAS_HEIGHT;
        // The vertex shader maps the BGs' clip-space depth (0.5 + priority * 0.08) to [0, 1].
        // Apply the same mapping to BG0's reserved scene interval while preserving homogeneous clipping.
        float priority = (PcGxRegisters[0].halves[4] & 3) * 0.04f;
        // It lies between the sprites (up to 0.7482) and BG1 (0.76). A battle's map takes the farther part of it.
        // The more of it the scene has, the closer its surfaces can lie to one another without tearing.
        scene_viewport.min_depth = 0.7485f + priority;
        scene_viewport.max_depth = (world ? 0.7525f : 0.7595f) + priority;
    }
    renderer.batchCount = 0;
    renderer.sceneMinDepth = scene_viewport.min_depth;
    renderer.sceneMaxDepth = scene_viewport.max_depth;
    renderer.sceneProjectionScaleX = PcGx.wide_scene || PcGx.edge_extend ? PcGx.projection_scale_x : 1.0f;
    FindRuns(scene_viewport.max_depth);
    for (int layer = 0; layer < 4; layer++) {
        const bool extend = layer == 1 && PcGx.edge_extend;
        // The pass is ended before the last layer to resolve the samples; without any it goes straight on. The skins'
        // pictures lie under the port's text
        const bool resolve = layer == 3 && samples, skins = layer == 3 && PcGx.battle_ui && PcGx.menu_layer_count;
        if (extend || resolve) {
            SDL_EndGPURenderPass(pass);
            if (extend)
                EdgeExtend(video, commands, viewport, whole);
            samples = 0;
            color.texture = renderer.color;
            color.resolve_texture = NULL;
            color.store_op = SDL_GPU_STOREOP_STORE;
            depth.texture = renderer.depth;
            depth.store_op = SDL_GPU_STOREOP_DONT_CARE;
            color.load_op = SDL_GPU_LOADOP_LOAD;
            pass = SDL_BeginGPURenderPass(commands, &color, 1, &depth);
            PcGxVideoCounters.passes++;
        }
        if (skins)
            PcMenuSkin_Blit(commands, pass, &space);
        if (extend || resolve || skins) {
            SDL_SetGPUViewport(pass, &viewport);
            SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
            SDL_BindGPUFragmentStorageBuffers(pass, 0, storage, 6);
            PcTextureDetail_Bind(video->device, pass, PC_TEXTURE_DETAIL_FRAME);
            SetViewport(commands, pass, &viewport, captureMode, false);
        }
        if (layer == 1 && PcGx.composite_scene && (PcGxMainDisplay & 0x108) == 0x108 && fitted.width && fitted.height) {
            SetViewport(commands, pass, &scene_viewport, captureMode, true);
            SDL_BindGPUGraphicsPipeline(pass, Pipeline(samples, BUILD_FLAT * KINDS + 1));
            PcGxVideoCounters.draws++, SDL_DrawGPUPrimitives(pass, 6, 1, PcGx.vertex_count, 0);
            renderer.batches[renderer.batchCount++] = (CaptureBatch){ PcGx.vertex_count, 6, BUILD_FLAT * KINDS + 1, true, PART_ALL };
            if (world) {
                // Behind BG0's depth interval: the sky at the back, and the map in front of it, drawn from its own
                // triangles with the textures and palettes of its encounter
                SDL_GPUBuffer *saved[] = { renderer.backdropTextures, renderer.backdropPalettes, renderer.backgrounds,
                                           renderer.rearPlane,        renderer.wideCapture,      renderer.uiTextures };
                SDL_GPUViewport world_viewport = scene_viewport;
                world_viewport.min_depth = scene_viewport.max_depth + 0.0072f;
                world_viewport.max_depth = scene_viewport.max_depth + 0.0073f;
                SetWorldViewport(commands, pass, &world_viewport, captureMode, true, world, 2);
                SDL_BindGPUGraphicsPipeline(pass, Pipeline(samples, BUILD_FLAT * KINDS));
                PcGxVideoCounters.draws++, SDL_DrawGPUPrimitives(pass, 6, 1, PcGx.vertex_count, 0);
                world_viewport.min_depth = scene_viewport.max_depth + 0.0002f;
                world_viewport.max_depth = scene_viewport.max_depth + 0.007f;
                SDL_GPUBufferBinding worldBinding = { .buffer = renderer.worldVertices };
                SDL_BindGPUVertexBuffers(pass, 0, &worldBinding, 1);
                SDL_BindGPUFragmentStorageBuffers(pass, 0, saved, 6);
                PcTextureDetail_Bind(video->device, pass, PC_TEXTURE_DETAIL_WORLD);
                SetWorldViewport(commands, pass, &world_viewport, captureMode, true, world, 1);
                bool solid = false;
                for (u32 i = 0; i < world->drawCount; i++) {
                    unsigned pipeline = world->draws[i].pipeline;
                    // Before the first that blends, the solid pixels of all that do
                    if (pipeline && !solid) {
                        renderer.part = PART_SOLID;
                        SetWorldViewport(commands, pass, &world_viewport, captureMode, true, world, 1);
                        SDL_BindGPUGraphicsPipeline(pass, Pipeline(samples, BUILD_DISTANCE * KINDS + 2));
                        for (u32 j = i; j < world->drawCount; j++)
                            if (world->draws[j].pipeline == 1)
                                PcGxVideoCounters.draws++, SDL_DrawGPUPrimitives(pass, world->draws[j].count, 1, world->draws[j].first, 0);
                        renderer.part = PART_ALL;
                        SetWorldViewport(commands, pass, &world_viewport, captureMode, true, world, 1);
                        solid = true;
                    }
                    SDL_BindGPUGraphicsPipeline(pass, Pipeline(samples, BUILD_DISTANCE * KINDS + pipeline));
                    PcGxVideoCounters.draws++, SDL_DrawGPUPrimitives(pass, world->draws[i].count, 1, world->draws[i].first, 0);
                    // The solid ones come first, in one draw: the edges of their cut-outs go over them
                    if (!pipeline) {
                        renderer.part = PART_EDGES;
                        SetWorldViewport(commands, pass, &world_viewport, captureMode, true, world, 1);
                        SDL_BindGPUGraphicsPipeline(pass, Pipeline(samples, BUILD_DISTANCE * KINDS + 1));
                        PcGxVideoCounters.draws++, SDL_DrawGPUPrimitives(pass, world->draws[i].count, 1, world->draws[i].first, 0);
                        renderer.part = PART_ALL;
                        SetWorldViewport(commands, pass, &world_viewport, captureMode, true, world, 1);
                    }
                }
                SDL_BindGPUVertexBuffers(pass, 0, &binding, 1);
                SDL_BindGPUFragmentStorageBuffers(pass, 0, storage, 6);
                PcTextureDetail_Bind(video->device, pass, PC_TEXTURE_DETAIL_FRAME);
            }
        }
        // What is opaque, then what is solid of the rest, then the edges of cut-outs, then what is translucent
        enum { PHASE_OPAQUE, PHASE_SOLID, PHASE_EDGES, PHASE_TRANSLUCENT, PHASES };
        for (int phase = 0; fitted.width && fitted.height && phase < PHASES; phase++) {
            const bool edges = phase == PHASE_EDGES, solid = phase == PHASE_SOLID;
            renderer.part = edges ? PART_EDGES : solid ? PART_SOLID : PART_ALL;
            SDL_GPUGraphicsPipeline *active_pipeline = NULL;
            int active_scene = -1;
            for (Uint32 i = 0; i < renderer.runCount;) {
                const Run *run = &renderer.runs[i++];
                if (run->layer != layer || run->late != (solid || phase == PHASE_TRANSLUCENT) || (edges && !run->cutOut) ||
                    (solid && !run->shaded))
                    continue;
                int target = run->scene ? 1 : run->ui ? 2 : 0;
                if (target != active_scene) {
                    SetViewport(commands, pass, run->scene ? &scene_viewport : run->ui ? &ui_viewport : &viewport, captureMode,
                                run->scene);
                    active_scene = target;
                }
                // An edge is blended, and what is solid of a blended polygon is in the depth buffer too: each takes the
                // next kind of its polygon's build
                const unsigned pipeline = run->pipeline + (edges || solid);
                SDL_GPUGraphicsPipeline *wanted = Pipeline(samples, pipeline);
                if (wanted != active_pipeline) {
                    SDL_BindGPUGraphicsPipeline(pass, wanted);
                    active_pipeline = wanted;
                }
                u32 count = run->count;
                for (; i < renderer.runCount && DrawnAlike(run, &renderer.runs[i]) && (!edges || renderer.runs[i].cutOut) && (!solid || renderer.runs[i].shaded); i++)
                    count += renderer.runs[i].count;
                PcGxVideoCounters.draws++, SDL_DrawGPUPrimitives(pass, count, 1, run->first, 0);
                if (!run->ui && !edges)
                    renderer.batches[renderer.batchCount++] = (CaptureBatch){ run->first, count, pipeline, run->scene, renderer.part };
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
    // A bank the main display shows by itself, as on the title, which blends each frame into the one before for a blur: the
    // port draws the scene in its place, so nothing would read the capture, and the tick would wait for the GPU for it
    const u32 into = (control >> 16) & 3u;
    if (((PcGxMainDisplay >> 16) & 15u) == (2u | into << 2)) {
        PcGxCapturedBanks &= ~(1u << into);
        if (into == 3)
            PcGxWideCaptureValid = FALSE;
        return;
    }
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
    PcTextureDetail_Bind(video->device, pass, PC_TEXTURE_DETAIL_FRAME);
    Uint32 mode = (control & (1u << 24)) ? 2 : 1;

    for (Uint32 i = 0; i < renderer.batchCount; i++) {
        const CaptureBatch *batch = &renderer.batches[i];
        if (mode == 2 && !batch->scene)
            continue;
        SDL_GPUViewport viewport = { .w = 256,
                                     .h = 192,
                                     .min_depth = batch->scene ? renderer.sceneMinDepth : 0,
                                     .max_depth = batch->scene ? renderer.sceneMaxDepth : 1 };
        renderer.part = batch->part;
        SetViewport(commands, pass, &viewport, mode, batch->scene);
        SDL_BindGPUGraphicsPipeline(pass, Pipeline(0, batch->pipeline));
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
        PcTextureDetail_Bind(video->device, pass, PC_TEXTURE_DETAIL_FRAME);
        // In the scene's own shape: the console's is what the scale takes it back to
        const float scale = renderer.sceneProjectionScaleX;
        renderer.sceneProjectionScaleX = 1;
        for (Uint32 i = 0; i < renderer.batchCount; i++) {
            const CaptureBatch *batch = &renderer.batches[i];
            if (!batch->scene)
                continue;
            SDL_GPUViewport viewport = { .w = (float)wideWidth, .h = (float)wideHeight, .min_depth = renderer.sceneMinDepth, .max_depth = renderer.sceneMaxDepth };
            renderer.part = batch->part;
            SetViewport(commands, pass, &viewport, mode, true);
            SDL_BindGPUGraphicsPipeline(pass, Pipeline(0, batch->pipeline));
            PcGxVideoCounters.draws++, SDL_DrawGPUPrimitives(pass, batch->count, 1, batch->first, 0);
        }
        renderer.sceneProjectionScaleX = scale;
        SDL_EndGPURenderPass(pass);
    }
    renderer.part = PART_ALL;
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
