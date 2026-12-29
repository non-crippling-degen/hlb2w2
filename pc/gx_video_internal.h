#ifndef POKEBW2_PC_GX_VIDEO_INTERNAL_H
#define POKEBW2_PC_GX_VIDEO_INTERNAL_H
#include "battle_world/world.h"
#include "gx_backend.h"

// The renderer that hands a frame to the GPU, for its own five files:
//   gx_video.c      its life, what it draws into, screenshots, and a frame's way to the window
//   gx_pipelines.c  the shaders' builds, the pipelines made of them, and which of those draws a polygon
//   gx_frame.c      what of a frame is sent, and its passes
//   gx_world.c      a battle's map
//   gx_capture.c    the captures the game takes of its screen

// What is drawn into. With samples the picture is made in the last two and resolved into color.
typedef struct {
    SDL_GPUTexture *color, *depth, *manyColor, *manyDepth;
    Uint32 width, height;
    // Of the pipelines: 0 for one sample, 1 for two, 2 for four
    unsigned samples;
} PcGxTargets;

// A texture to draw into, of one of the pipelines' numbers of samples
SDL_GPUTexture *PcGxVideo_Texture(SDL_GPUDevice *device, SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage,
                                  Uint32 width, Uint32 height, unsigned samples);
SDL_GPUBuffer *PcGxVideo_Buffer(SDL_GPUDevice *device, SDL_GPUBufferUsageFlags usage, Uint32 size);
SDL_GPUTransferBuffer *PcGxVideo_Transfer(SDL_GPUDevice *device, SDL_GPUTransferBufferUsage usage, Uint32 size);
// Hands the commands over and waits until the GPU is through with them
bool PcGxVideo_Finish(SDL_GPUDevice *device, SDL_GPUCommandBuffer *commands);
const PcGxTargets *PcGxVideo_Targets(void);

// Each is a build of the fragment shader and what it does with the picture. After an opaque one that can have holes
// comes its blended one, and after a blended one that which is in the depth buffer too: PcGxLook.again counts on it.
typedef enum {
    // The console's 2D layers and sprites, the port's own pictures and the rear plane
    PIPE_FLAT,
    PIPE_FLAT_BLENDED,
    PIPE_FLAT_BLENDED_DEEP,
    // The sky behind a battle's map: it takes the place of whatever lies there
    PIPE_SKY,
    // The scene's polygons without holes, with both faces or one of them, and those that can have holes
    PIPE_SOLID,
    PIPE_SOLID_FRONT,
    PIPE_SOLID_BACK,
    PIPE_CUT,
    PIPE_CUT_BLENDED,
    // Whatever else is in the scene; the opaque one only for the enlarged copies of texture_detail.c
    PIPE_SCENE,
    PIPE_SCENE_BLENDED,
    PIPE_SCENE_BLENDED_DEEP,
    // All of a scene whose depth goes by the distance
    PIPE_DISTANCE,
    PIPE_DISTANCE_BLENDED,
    PIPE_DISTANCE_BLENDED_DEEP,
    PIPE_COUNT
} PcGxPipe;
// What of a polygon is drawn: all of it, only what the edges of a cut-out cover in part, or only the solid pixels of a
// texture with shades of alpha (gx_common.glsl)
typedef enum { PART_ALL, PART_EDGES, PART_SOLID } PcGxPart;
// How a polygon is drawn: by which pipeline, whether after all that is opaque, and which part of it is drawn once more
// by the pipeline that follows (PART_ALL: none)
typedef struct {
    Uint8 pipe, again;
    bool late;
} PcGxLook;

// A polygon of the scene, not of the 2D layers, sprites or the port's own
bool PcGxLook_InScene(const PcGxVertex *vertex);
// distance: the scene's depth goes by it. behind: something of the scene can lie behind the rear plane.
PcGxLook PcGxLook_Of(const PcGxVertex *vertex, bool distance, bool behind);
// The pipelines of a number of samples, made when they are first asked for; false if this GPU has none
bool PcGxPipelines_Ready(SDL_GPUDevice *device, unsigned samples);
void PcGxPipelines_Destroy(SDL_GPUDevice *device);

// A render pass and what is bound in it
typedef struct {
    SDL_GPUCommandBuffer *commands;
    SDL_GPURenderPass *pass;
    unsigned samples;
    PcGxPipe pipe;
} PcGxPass;
void PcGxPass_Draw(PcGxPass *to, PcGxPipe pipe, Uint32 first, Uint32 count);

// Where the polygons drawn next lie in the picture, and what of them is drawn
typedef struct {
    SDL_GPUViewport viewport;
    // 0 for the picture, 1 for a capture of all of it, 2 for one of the 3D layer alone
    Uint32 capture;
    bool scene;
    PcGxPart part;
    // How much narrower the scene is drawn than the frame has it; 0 counts as 1
    float narrower;
    // Of a battle's map: its view
    const PcBwFrame *world;
} PcGxView;
void PcGxPass_SetView(const PcGxPass *to, const PcGxView *view);

bool PcGxFrame_Init(SDL_GPUDevice *device);
void PcGxFrame_Destroy(SDL_GPUDevice *device);
bool PcGxFrame_Draw(SDL_GPUDevice *device, SDL_GPUCommandBuffer *commands, const PcUiSpace *space);
// The frame's own memory for the shaders; textures and palettes, where given, stand in for the game's
void PcGxFrame_BindMemory(const PcGxPass *to, SDL_GPUBuffer *textures, SDL_GPUBuffer *palettes);
// Whether the last frame showed anything of the game, and all of that once more, for a capture: capture as in PcGxView.
// unscaled: a wide scene in its own shape, where a capture has it in the console's otherwise.
bool PcGxFrame_Drawn(void);
void PcGxFrame_Again(SDL_GPUDevice *device, PcGxPass *to, Uint32 width, Uint32 height, Uint32 capture, bool unscaled);

void PcGxWorld_Destroy(SDL_GPUDevice *device);
// The battle's map this frame, sent if it is a new one; NULL without one
const PcBwFrame *PcGxWorld_Send(SDL_GPUDevice *device, SDL_GPUCopyPass *copy);
// Draws the sky and the map into the scene's place, behind the scene. filling is where in the bound vertices the
// corners are that fill it. Everything has to be bound again after.
void PcGxWorld_Draw(SDL_GPUDevice *device, PcGxPass *to, const PcBwFrame *world, SDL_GPUViewport place, Uint32 filling);

void PcGxCapture_Begin(PcVideo *video);
void PcGxCapture_Destroy(SDL_GPUDevice *device);
// The wide copy of a capture follows what the game does to the console's
void PcGxCapture_Follow(void);
#endif
