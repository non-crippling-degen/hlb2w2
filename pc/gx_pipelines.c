// The shaders' builds, the pipelines made of them, and which of those draws a polygon.
#include "gx_video_internal.h"
#include "texture_detail.h"
#include <stddef.h>

static const Uint32 vertexCode[] =
#include "gx_vert.h"
    ;
static const Uint32 flatCode[] =
#include "gx_flat_frag.h"
    ;
static const Uint32 skyCode[] =
#include "gx_sky_frag.h"
    ;
static const Uint32 solidCode[] =
#include "gx_solid_frag.h"
    ;
static const Uint32 cutCode[] =
#include "gx_cut_frag.h"
    ;
static const Uint32 sceneCode[] =
#include "gx_scene_frag.h"
    ;
static const Uint32 distanceCode[] =
#include "gx_distance_frag.h"
    ;
static const Uint32 detailCode[] =
#include "gx_detail_frag.h"
    ;
static const Uint32 detailDistanceCode[] =
#include "gx_detail_distance_frag.h"
    ;

typedef enum { SHADER_FLAT, SHADER_SKY, SHADER_SOLID, SHADER_CUT, SHADER_SCENE, SHADER_DISTANCE, SHADERS } Shader;
typedef struct {
    const Uint32 *words;
    size_t size;
} Code;
static const Code codes[SHADERS] = {
    [SHADER_FLAT] = { flatCode, sizeof(flatCode) },    [SHADER_SKY] = { skyCode, sizeof(skyCode) },
    [SHADER_SOLID] = { solidCode, sizeof(solidCode) }, [SHADER_CUT] = { cutCode, sizeof(cutCode) },
    [SHADER_SCENE] = { sceneCode, sizeof(sceneCode) }, [SHADER_DISTANCE] = { distanceCode, sizeof(distanceCode) },
};
// In place of those of the same number while the enlarged copies are read
static const Code detailed[SHADERS] = {
    [SHADER_SCENE] = { detailCode, sizeof(detailCode) },
    [SHADER_DISTANCE] = { detailDistanceCode, sizeof(detailDistanceCode) },
};

// OPAQUE is in the depth buffer, BLENDED is not, DEEP blends and is, and COVER is opaque over whatever lies nearer
typedef enum { OPAQUE, BLENDED, DEEP, COVER } Mix;
static const struct {
    Shader shader;
    Mix mix;
    SDL_GPUCullMode hidden;
} pipes[PIPE_COUNT] = {
    [PIPE_FLAT] = { SHADER_FLAT, OPAQUE, SDL_GPU_CULLMODE_NONE },
    [PIPE_FLAT_BLENDED] = { SHADER_FLAT, BLENDED, SDL_GPU_CULLMODE_NONE },
    [PIPE_FLAT_BLENDED_DEEP] = { SHADER_FLAT, DEEP, SDL_GPU_CULLMODE_NONE },
    [PIPE_SKY] = { SHADER_SKY, COVER, SDL_GPU_CULLMODE_NONE },
    [PIPE_SOLID] = { SHADER_SOLID, OPAQUE, SDL_GPU_CULLMODE_NONE },
    [PIPE_SOLID_FRONT] = { SHADER_SOLID, OPAQUE, SDL_GPU_CULLMODE_BACK },
    [PIPE_SOLID_BACK] = { SHADER_SOLID, OPAQUE, SDL_GPU_CULLMODE_FRONT },
    [PIPE_CUT] = { SHADER_CUT, OPAQUE, SDL_GPU_CULLMODE_NONE },
    [PIPE_CUT_BLENDED] = { SHADER_CUT, BLENDED, SDL_GPU_CULLMODE_NONE },
    [PIPE_SCENE] = { SHADER_SCENE, OPAQUE, SDL_GPU_CULLMODE_NONE },
    [PIPE_SCENE_BLENDED] = { SHADER_SCENE, BLENDED, SDL_GPU_CULLMODE_NONE },
    [PIPE_SCENE_BLENDED_DEEP] = { SHADER_SCENE, DEEP, SDL_GPU_CULLMODE_NONE },
    [PIPE_DISTANCE] = { SHADER_DISTANCE, OPAQUE, SDL_GPU_CULLMODE_NONE },
    [PIPE_DISTANCE_BLENDED] = { SHADER_DISTANCE, BLENDED, SDL_GPU_CULLMODE_NONE },
    [PIPE_DISTANCE_BLENDED_DEEP] = { SHADER_DISTANCE, DEEP, SDL_GPU_CULLMODE_NONE },
};

enum { LEVELS = 3 };
static const SDL_GPUSampleCount sampleCounts[LEVELS] = { SDL_GPU_SAMPLECOUNT_1, SDL_GPU_SAMPLECOUNT_2,
                                                         SDL_GPU_SAMPLECOUNT_4 };
static struct {
    // Tried once, whether that went well or not
    bool tried, ready;
    SDL_GPUGraphicsPipeline *made[PIPE_COUNT];
} levels[LEVELS];

static SDL_GPUShader *MakeShader(SDL_GPUDevice *device, Code code, bool fragment) {
    const SDL_GPUShaderCreateInfo info = {
        .code = (const Uint8 *)code.words,
        .code_size = code.size,
        .entrypoint = "main",
        .format = SDL_GPU_SHADERFORMAT_SPIRV,
        .stage = fragment ? SDL_GPU_SHADERSTAGE_FRAGMENT : SDL_GPU_SHADERSTAGE_VERTEX,
        // The seventh is the enlarged copies
        .num_storage_buffers = !fragment ? 0 : PcTextureDetail_Enabled() ? 7 : 6,
        .num_uniform_buffers = fragment ? 2 : 1,
    };
    return SDL_CreateGPUShader(device, &info);
}

static SDL_GPUGraphicsPipeline *MakePipeline(SDL_GPUDevice *device, SDL_GPUShader *vertex, SDL_GPUShader *fragment,
                                             PcGxPipe pipe, SDL_GPUSampleCount samples) {
    static const SDL_GPUVertexBufferDescription list = { .pitch = sizeof(PcGxVertex) };
    static const SDL_GPUVertexAttribute fields[] = {
        { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(PcGxVertex, clip) },
        { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(PcGxVertex, uv) },
        { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(PcGxVertex, color) },
        // The palette and polygon words follow it
        { 3, 0, SDL_GPU_VERTEXELEMENTFORMAT_UINT3, offsetof(PcGxVertex, texture) },
    };
    const Mix mix = pipes[pipe].mix;
    const SDL_GPUColorTargetDescription target = {
        .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .blend_state = { .src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA,
                         .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                         .color_blend_op = SDL_GPU_BLENDOP_ADD,
                         .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
                         .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                         .alpha_blend_op = SDL_GPU_BLENDOP_ADD,
                         .enable_blend = mix == BLENDED || mix == DEEP },
    };
    const SDL_GPUGraphicsPipelineCreateInfo info = {
        .vertex_shader = vertex,
        .fragment_shader = fragment,
        .vertex_input_state = { &list, 1, fields, SDL_arraysize(fields) },
        .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
        .rasterizer_state = { .cull_mode = pipes[pipe].hidden },
        .multisample_state = { .sample_count = samples },
        // Of two polygons in one place the later is seen, as on the console
        .depth_stencil_state = { .compare_op =
                                     mix == COVER ? SDL_GPU_COMPAREOP_ALWAYS : SDL_GPU_COMPAREOP_LESS_OR_EQUAL,
                                 .enable_depth_test = true,
                                 .enable_depth_write = mix != BLENDED },
        .target_info = { .color_target_descriptions = &target,
                         .num_color_targets = 1,
                         .depth_stencil_format = SDL_GPU_TEXTUREFORMAT_D32_FLOAT,
                         .has_depth_stencil_target = true },
    };
    return SDL_CreateGPUGraphicsPipeline(device, &info);
}

bool PcGxPipelines_Ready(SDL_GPUDevice *device, unsigned level) {
    if (levels[level].tried)
        return levels[level].ready;
    levels[level].tried = true;
    const SDL_GPUSampleCount samples = sampleCounts[level];
    if (!SDL_GPUTextureSupportsSampleCount(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM, samples) ||
        !SDL_GPUTextureSupportsSampleCount(device, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, samples))
        return false;
    const bool detail = PcTextureDetail_Enabled();
    SDL_GPUShader *vertex = MakeShader(device, (Code){ vertexCode, sizeof(vertexCode) }, false), *fragments[SHADERS];
    bool made = vertex != NULL;
    for (Shader shader = 0; shader < SHADERS; shader++) {
        fragments[shader] = MakeShader(device, detail && detailed[shader].words ? detailed[shader] : codes[shader],
                                       true);
        made = made && fragments[shader];
    }
    for (PcGxPipe pipe = 0; made && pipe < PIPE_COUNT; pipe++) {
        // Without the enlarged copies every opaque polygon has a build that costs less
        if (pipe == PIPE_SCENE && !detail)
            continue;
        levels[level].made[pipe] = MakePipeline(device, vertex, fragments[pipes[pipe].shader], pipe, samples);
        made = levels[level].made[pipe] != NULL;
    }
    SDL_ReleaseGPUShader(device, vertex);
    for (Shader shader = 0; shader < SHADERS; shader++)
        SDL_ReleaseGPUShader(device, fragments[shader]);
    return levels[level].ready = made;
}

void PcGxPipelines_Destroy(SDL_GPUDevice *device) {
    for (unsigned level = 0; level < LEVELS; level++)
        for (PcGxPipe pipe = 0; pipe < PIPE_COUNT; pipe++)
            SDL_ReleaseGPUGraphicsPipeline(device, levels[level].made[pipe]);
    SDL_zeroa(levels);
}

void PcGxPass_Draw(PcGxPass *to, PcGxPipe pipe, Uint32 first, Uint32 count) {
    if (to->pipe != pipe)
        SDL_BindGPUGraphicsPipeline(to->pass, levels[to->samples].made[pipe]);
    to->pipe = pipe;
    SDL_DrawGPUPrimitives(to->pass, count, 1, first, 0);
    PcGxVideoCounters.draws++;
}

// The formats of the console's textures (bits 26 to 28 of the texture word)
enum { FORMAT_A3I5 = 1, FORMAT_COLOR4, FORMAT_COLOR16, FORMAT_COLOR256, FORMAT_COMPRESSED, FORMAT_A5I3, FORMAT_DIRECT };
static unsigned Format(const PcGxVertex *vertex) {
    return (vertex->texture >> 26) & 7;
}

// A sprite's texture word has its dimensions, not a format. Its texels can have shades of alpha (smoothed or a
// bitmap's) whatever its colour: it is always blended, and in the depth buffer so that a nearer one still hides the
// scene.
static Mix MixOf(const PcGxVertex *vertex) {
    const unsigned format = Format(vertex);
    if (vertex->polygon & 0x40000000u)
        return DEEP;
    if (vertex->color[3] >= 1 && format != FORMAT_A3I5 && format != FORMAT_A5I3)
        return OPAQUE;
    // Bit 11: a translucent polygon that sets the depth
    return vertex->polygon & 0x800 ? DEEP : BLENDED;
}

// Whether the texture's format has a texel that is nothing. A palette's first colour is one only if bit 29 says so.
static bool CanHaveHoles(const PcGxVertex *vertex) {
    const unsigned format = Format(vertex);
    if (format >= FORMAT_COLOR4 && format <= FORMAT_COLOR256)
        return (vertex->texture & 1u << 29) != 0;
    return format == FORMAT_COMPRESSED || format == FORMAT_DIRECT;
}

bool PcGxLook_InScene(const PcGxVertex *vertex) {
    return !(vertex->polygon & (0xc0000000u | PC_GX_POLYGON_UI));
}

PcGxLook PcGxLook_Of(const PcGxVertex *vertex, bool distance, bool behind) {
    const Mix mix = MixOf(vertex);
    if (!PcGxLook_InScene(vertex))
        return (PcGxLook){ .pipe = PIPE_FLAT + mix, .late = mix != OPAQUE && !(vertex->polygon & 0x40000000u) };
    // The edges of a cut-out cover some pixels in part: those are left out when the polygon is drawn, and laid over
    // what is behind them once everything opaque is there. A polygon that blends for its texture alone (a fence with
    // its shadow in one picture) is judged pixel by pixel: one that comes out solid is in the depth buffer whatever the
    // polygon is.
    const bool holes = CanHaveHoles(vertex);
    PcGxLook look = { .late = mix != OPAQUE };
    if (mix == OPAQUE)
        look.again = holes ? PART_EDGES : PART_ALL;
    else if (mix == BLENDED && vertex->color[3] >= 1)
        look.again = PART_SOLID;
    // Bit 7 is the front, bit 6 the back
    const u32 faces = vertex->polygon & 192;
    if (distance)
        look.pipe = PIPE_DISTANCE + mix;
    else if (mix != OPAQUE || PcTextureDetail_Enabled())
        look.pipe = PIPE_SCENE + mix;
    else if (holes || behind || !faces)
        look.pipe = PIPE_CUT;
    else
        look.pipe = faces == 192 ? PIPE_SOLID : faces == 128 ? PIPE_SOLID_FRONT : PIPE_SOLID_BACK;
    return look;
}
