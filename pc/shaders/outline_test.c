// The outline of a cut-out, drawn by the built shaders on the GPU: every pixel is covered by as much of it as lies over
// opaque texels' squares, so that no corner of a texel is cut off. It needs a Vulkan device and the shaders' headers,
// and is run by hand after the build, not by CTest:
//   sh pc/shaders/outline_test.sh
#include <SDL3/SDL.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

static const Uint32 vertex_code[] =
#include "gx_vert.h"
    ;
static const Uint32 scene_code[] =
#include "gx_scene_frag.h"
    ;
static const Uint32 cut_code[] =
#include "gx_cut_frag.h"
    ;

// Pixels to a texel, and to the side of the picture
enum { SCALE = 10, SIDE = 8 * SCALE };

typedef struct {
    float clip[4], uv[2], color[4];
    Uint32 attributes[3];
} Vertex;

// Lone texels, a step, a diagonal and a hole: every kind of corner
static const char *const shape[8] = {
    "........", ".#......", "...##...", "...###..", ".....#..", ".#....#.", "..#.###.", "....###.",
};

#define CHECK(condition)                                                                                               \
    do {                                                                                                               \
        if (!(condition)) {                                                                                            \
            fprintf(stderr, "%s:%d: %s: %s\n", __FILE__, __LINE__, #condition, SDL_GetError());                        \
            exit(EXIT_FAILURE);                                                                                        \
        }                                                                                                              \
    } while (0)

static SDL_GPUDevice *device;

static SDL_GPUBuffer *Buffer(SDL_GPUBufferUsageFlags usage, const void *data, Uint32 size) {
    SDL_GPUBuffer *buffer = SDL_CreateGPUBuffer(device, &(SDL_GPUBufferCreateInfo){ .usage = usage, .size = size });
    SDL_GPUTransferBuffer *upload = SDL_CreateGPUTransferBuffer(
        device, &(SDL_GPUTransferBufferCreateInfo){ .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = size });
    CHECK(buffer && upload);
    void *to = SDL_MapGPUTransferBuffer(device, upload, false);
    CHECK(to);
    if (data)
        SDL_memcpy(to, data, size);
    else
        SDL_memset(to, 0, size);
    SDL_UnmapGPUTransferBuffer(device, upload);
    SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(device);
    SDL_GPUCopyPass *pass = SDL_BeginGPUCopyPass(commands);
    SDL_UploadToGPUBuffer(pass, &(SDL_GPUTransferBufferLocation){ upload, 0 },
                          &(SDL_GPUBufferRegion){ buffer, 0, size },
                          false);
    SDL_EndGPUCopyPass(pass);
    CHECK(SDL_SubmitGPUCommandBuffer(commands));
    SDL_ReleaseGPUTransferBuffer(device, upload);
    return buffer;
}

static SDL_GPUShader *Shader(const Uint32 *code, size_t size, bool vertex) {
    SDL_GPUShader *shader = SDL_CreateGPUShader(
        device, &(SDL_GPUShaderCreateInfo){ .code = (const Uint8 *)code,
                                            .code_size = size,
                                            .entrypoint = "main",
                                            .format = SDL_GPU_SHADERFORMAT_SPIRV,
                                            .stage = vertex ? SDL_GPU_SHADERSTAGE_VERTEX : SDL_GPU_SHADERSTAGE_FRAGMENT,
                                            .num_storage_buffers = vertex ? 0 : 6,
                                            .num_uniform_buffers = vertex ? 1 : 2 });
    CHECK(shader);
    return shader;
}

static SDL_GPUGraphicsPipeline *Pipeline(SDL_GPUShader *vertex, SDL_GPUShader *fragment, bool blend) {
    SDL_GPUVertexAttribute attributes[] = {
        { 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(Vertex, clip) },
        { 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, offsetof(Vertex, uv) },
        { 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, offsetof(Vertex, color) },
        { 3, 0, SDL_GPU_VERTEXELEMENTFORMAT_UINT3, offsetof(Vertex, attributes) },
    };
    SDL_GPUColorTargetDescription target = {
        .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
        .blend_state = { .enable_blend = blend,
                         .src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA,
                         .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                         .color_blend_op = SDL_GPU_BLENDOP_ADD,
                         .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
                         .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                         .alpha_blend_op = SDL_GPU_BLENDOP_ADD },
    };
    SDL_GPUGraphicsPipeline *pipeline = SDL_CreateGPUGraphicsPipeline(
        device, &(SDL_GPUGraphicsPipelineCreateInfo){
                    .vertex_shader = vertex,
                    .fragment_shader = fragment,
                    .vertex_input_state = { &(SDL_GPUVertexBufferDescription){ .pitch = sizeof(Vertex) }, 1,
                                            attributes, 4 },
                    .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
                    .target_info = { .color_target_descriptions = &target, .num_color_targets = 1 },
                });
    CHECK(pipeline);
    return pipeline;
}

// How much of a pixel lies over the shape's squares, the picture moved a quarter of a pixel right and down
static float Covered(int x, int y) {
    float area = 0;
    for (int row = 0; row < 8; row++)
        for (int column = 0; column < 8; column++) {
            if (shape[row][column] != '#')
                continue;
            float left = column * SCALE + 0.25f, top = row * SCALE + 0.25f;
            float wide = SDL_min(x + 1.0f, left + SCALE) - SDL_max((float)x, left);
            float high = SDL_min(y + 1.0f, top + SCALE) - SDL_max((float)y, top);
            area += SDL_max(wide, 0.0f) * SDL_max(high, 0.0f);
        }
    return area;
}

int main(void) {
    CHECK(SDL_Init(SDL_INIT_VIDEO));
    device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV, false, "vulkan");
    CHECK(device);
    SDL_GPUShader *vertex = Shader(vertex_code, sizeof(vertex_code), true);
    SDL_GPUShader *cut = Shader(cut_code, sizeof(cut_code), false);
    SDL_GPUShader *scene = Shader(scene_code, sizeof(scene_code), false);
    SDL_GPUTexture *picture = SDL_CreateGPUTexture(
        device, &(SDL_GPUTextureCreateInfo){ .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                             .usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET,
                                             .width = SIDE,
                                             .height = SIDE,
                                             .layer_count_or_depth = 1,
                                             .num_levels = 1 });
    SDL_GPUTransferBuffer *download = SDL_CreateGPUTransferBuffer(
        device, &(SDL_GPUTransferBufferCreateInfo){ .usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD,
                                                    .size = SIDE * SIDE * 4 });
    CHECK(picture && download);
    SDL_GPUBuffer *nothing = Buffer(SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, NULL, 4 << 20);
    int wrong = 0;
    // A cut-out in direct colour, drawn by the two passes of its build, and one with grades of opacity (A3I5), which
    // goes from solid to nothing in one step
    for (int format = 7; format > 0; format -= 6) {
        static Uint32 texels[131072];
        Uint32 palette[1024] = { 31u << 16 };
        SDL_memset(texels, 0, sizeof(texels));
        for (int i = 0; i < 64; i++) {
            if (shape[i / 8][i % 8] != '#')
                continue;
            if (format == 7)
                texels[i / 2] |= 0x801fu << (i % 2 * 16);
            else
                texels[i / 4] |= 0xe1u << (i % 4 * 8);
        }
        Vertex corners[6];
        for (int i = 0; i < 6; i++) {
            const int right = i == 1 || i == 2 || i == 4, down = i == 2 || i == 4 || i == 5;
            // Very slightly slanted: a picture seen squarely is drawn pixel for texel, by another path
            const float w = right ? 1.0002f : 1.0f;
            corners[i] = (Vertex){ .clip = { (right ? w : -w), (down ? -w : w), 0, w },
                                   .uv = { right * 8 - 0.025f, down * 8 - 0.025f },
                                   .color = { 1, 1, 1, 1 },
                                   .attributes = { (Uint32)format << 26, 0, 192 } };
        }
        SDL_GPUBuffer *storage[6] = { Buffer(SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, texels, sizeof(texels)),
                                      Buffer(SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, palette, sizeof(palette)),
                                      nothing, nothing, nothing, nothing };
        SDL_GPUBuffer *quad = Buffer(SDL_GPU_BUFFERUSAGE_VERTEX, corners, sizeof(corners));
        SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(device);
        const struct {
            float matrix[16], lift[4];
        } projection = { .matrix = { 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1 } };
        SDL_PushGPUVertexUniformData(commands, 0, &projection, sizeof(projection));
        SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(
            commands,
            &(SDL_GPUColorTargetInfo){ .texture = picture, .load_op = SDL_GPU_LOADOP_CLEAR,
                                       .store_op = SDL_GPU_STOREOP_STORE },
            1, NULL);
        SDL_BindGPUVertexBuffers(pass, 0, &(SDL_GPUBufferBinding){ quad, 0 }, 1);
        for (Uint32 edges = 0; edges <= (format == 7); edges++) {
            // View and World, of which only drawnPart is not nothing
            Uint32 state[128] = { 0 };
            SDL_PushGPUFragmentUniformData(commands, 1, state, sizeof(state));
            state[9] = edges;
            SDL_PushGPUFragmentUniformData(commands, 0, state, sizeof(state));
            SDL_BindGPUGraphicsPipeline(pass, format == 7 ? Pipeline(vertex, cut, edges) :
                                        Pipeline(vertex, scene, true));
            SDL_BindGPUFragmentStorageBuffers(pass, 0, storage, 6);
            SDL_DrawGPUPrimitives(pass, 6, 1, 0, 0);
        }
        SDL_EndGPURenderPass(pass);
        SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
        SDL_DownloadFromGPUTexture(copy, &(SDL_GPUTextureRegion){ .texture = picture, .w = SIDE, .h = SIDE, .d = 1 },
                                   &(SDL_GPUTextureTransferInfo){ .transfer_buffer = download });
        SDL_EndGPUCopyPass(copy);
        SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
        CHECK(fence && SDL_WaitForGPUFences(device, true, &fence, 1));
        const Uint8 *pixels = SDL_MapGPUTransferBuffer(device, download, false);
        CHECK(pixels);
        int here = 0;
        for (int y = 0; y < SIDE; y++)
            for (int x = 0; x < SIDE; x++) {
                const int got = pixels[(y * SIDE + x) * 4], want = (int)(Covered(x, y) * 255 + 0.5f);
                if (abs(got - want) > 3 && !here++)
                    fprintf(stderr, "format %d: pixel %d,%d is covered %d of 255, not %d\n", format, x, y, got, want);
            }
        if (here)
            fprintf(stderr, "format %d: %d pixels wrong\n", format, here);
        wrong += here;
        SDL_UnmapGPUTransferBuffer(device, download);
    }
    // The process ends here, and takes the device with it
    if (!wrong)
        puts("Cut-outs' outlines follow their texels' squares");
    return wrong ? EXIT_FAILURE : EXIT_SUCCESS;
}
