// A frame of the game on the GPU: what of its memory and vertices is sent, and the passes that draw it.
#include "gx_video_internal.h"
#include "field_fences.h"
#include "settings.h"
#include "system/wipe.h"
#include "texture_detail.h"
#include "ui_draw.h"
#include "ui_theme.h"
#include <math.h>
#include <stddef.h>

// What the shaders read, in the order of their bindings
enum { MEMORY_TEXTURES, MEMORY_PALETTES, MEMORY_ENGINES, MEMORY_REAR, MEMORY_CAPTURE, MEMORY_UI, MEMORIES };
static const Uint32 memorySizes[MEMORIES] = {
    [MEMORY_TEXTURES] = PC_GX_TEX_BYTES + PC_FIELD_FENCES_TEX_BYTES,
    [MEMORY_PALETTES] = PC_GX_PLTT_BYTES + PC_FIELD_FENCES_PLTT_BYTES,
    [MEMORY_ENGINES] = 2 * sizeof(PcGxBackgroundState),
    [MEMORY_REAR] = 256 * 192 * sizeof(PcGxRearPixel),
    [MEMORY_CAPTURE] = sizeof(PcGxWideCapture),
    [MEMORY_UI] = PC_UI_TEX_BYTES,
};

// Where a polygon lies: in the 16:9 frame, in the 3D scene, or in the rectangle of the port's own pass
typedef enum { PLACE_FRAME, PLACE_SCENE, PLACE_OWN, PLACES } Place;
// What is drawn one over the other: the 2D layers behind the scene, the scene, those before it, and the port's own
enum { LAYER_BEHIND, LAYER_SCENE, LAYER_BEFORE, LAYER_OWN, LAYERS };
// Triangles of the frame that follow one another and are drawn alike
typedef struct {
    Uint32 first, count;
    PcGxLook look;
    Uint8 layer, place;
} Run;

static struct {
    SDL_GPUBuffer *memory[MEMORIES], *vertices;
    SDL_GPUTransferBuffer *upload;
    // How many vertices there is room for, in vertices and in upload
    Uint32 capacity;
    // Two strips of the picture, on their way to its margins
    SDL_GPUTexture *edge;
    Uint32 edgeHeight;
    // What the GPU holds: the numbers of what is counted (gx_backend.h), and a copy of what is compared
    bool sent;
    u32 textureVersion, paletteVersion, captureVersion, rearState[5];
    u8 textures[PC_GX_TEX_BYTES], palettes[PC_GX_PLTT_BYTES], uiTextures[PC_UI_TEX_BYTES];
    PcGxBackgroundState engines[2];
    // The frame as it was last drawn: a capture draws it again
    Run runs[PC_GX_MAX_VERTICES / 3];
    Uint32 runCount, rearFirst;
    // Whether it has anything of the game's, and its rear plane
    bool drawn, rearShown;
    // Something of the scene can lie behind the rear plane
    bool rearNear;
    float sceneNear, sceneFar, sceneScale;
    // What is opaque in the scene is drawn before the 2D layers that lie behind it
    bool sceneFirst;
} frame;

// Six corners that fill whatever they are drawn into: the rear plane and the sky, after the frame's own vertices
static const PcGxVertex filling[6] = {
#define CORNER(x, y) { .clip = { x, y, 1, 1 }, .polygon = 1u << 22 }
    CORNER(-1, -1), CORNER(1, -1), CORNER(1, 1), CORNER(-1, -1), CORNER(1, 1), CORNER(-1, 1),
#undef CORNER
};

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
    if (sending.count && sending.parts[last].buffer == buffer &&
        sending.parts[last].to + sending.parts[last].size == to) {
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
        if (frame.sent && !SDL_memcmp((u8 *)sent + at, (const u8 *)data + at, block))
            continue;
        SDL_memcpy((u8 *)sent + at, (const u8 *)data + at, block);
        Send(buffer, to + at, (const u8 *)data + at, block);
        changed = true;
    }
    return changed;
}

static void SendEngines(void) {
    for (unsigned i = 0; i < 2; i++) {
        PcGxBackgroundState *sent = &frame.engines[i];
#define SEND_MEMBER(member, data, size)                                                                                \
    SendChanged(frame.memory[MEMORY_ENGINES], (Uint32)(i * sizeof(*sent) + offsetof(PcGxBackgroundState, member)),     \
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
    const u32 state[5] = { PcGxDisplay3D & REG_G3X_DISP3DCNT_PRI_MASK, reg_G3X_CLRIMAGE_OFFSET, reg_G3X_CLEAR_COLOR,
                           reg_G3X_CLEAR_DEPTH,
                           PcGxClearImageVersion };
    frame.rearNear = state[0] || (state[3] & 0x7fff) != 0x7fff;
    if (frame.sent && !SDL_memcmp(frame.rearState, state, sizeof(state)))
        return;
    SDL_memcpy(frame.rearState, state, sizeof(state));
    PcGx_ReadRearPlane(pixels);
    Send(frame.memory[MEMORY_REAR], 0, pixels, sizeof(pixels));
}

// Test aid: POKEBW2_TEST_TEXTURE_VERSIONS=1 keeps a copy of what was last sent and stops the game if the game's
// texture memory, its palettes or the wide capture differ from it while their number has not moved: a writer that
// does not count.
static void CheckVersions(bool texturesChanged, bool palettesChanged, bool captureChanged) {
    static int enabled = -1;
    static u8 *sent;
    if (enabled < 0)
        enabled = SDL_getenv("POKEBW2_TEST_TEXTURE_VERSIONS") != NULL;
    if (!enabled || (!sent && !(sent = SDL_calloc(1, sizeof(PcGx.textures) + sizeof(PcGx.palettes) +
                                                  sizeof(PcGxWideCapture)))))
        return;
    u8 *textures = sent, *palettes = sent + sizeof(PcGx.textures), *capture = palettes + sizeof(PcGx.palettes);
    const char *stale =
        !texturesChanged && SDL_memcmp(textures, PcGx.textures, sizeof(PcGx.textures))       ? "texture memory"
        : !palettesChanged && SDL_memcmp(palettes, PcGx.palettes, sizeof(PcGx.palettes))     ? "texture palettes"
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

// The buffers of a frame's vertices and of all that is sent for it hold as many vertices as a frame has had, not as
// many as one may have: each is there once more for every frame on its way
static bool Reserve(SDL_GPUDevice *device, Uint32 count) {
    if (count <= frame.capacity)
        return true;
    Uint32 capacity = SDL_max(frame.capacity, 1), everything = 0;
    while (capacity < count)
        capacity *= 2;
    for (int i = 0; i < MEMORIES; i++)
        everything += memorySizes[i];
    const Uint32 bytes = capacity * sizeof(PcGxVertex) + sizeof(filling);
    SDL_GPUBuffer *vertices = PcGxVideo_Buffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, bytes);
    SDL_GPUTransferBuffer *upload = PcGxVideo_Transfer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, bytes + everything);
    const bool made = vertices && upload;
    // The old pair goes, or the half of a new one that could not be had
    SDL_ReleaseGPUBuffer(device, made ? frame.vertices : vertices);
    SDL_ReleaseGPUTransferBuffer(device, made ? frame.upload : upload);
    if (made) {
        frame.vertices = vertices;
        frame.upload = upload;
        frame.capacity = capacity;
    }
    return made;
}

bool PcGxFrame_Init(SDL_GPUDevice *device) {
    for (int i = 0; i < MEMORIES; i++)
        if (!(frame.memory[i] = PcGxVideo_Buffer(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, memorySizes[i])))
            return false;
    return Reserve(device, 32768);
}

void PcGxFrame_Destroy(SDL_GPUDevice *device) {
    for (int i = 0; i < MEMORIES; i++)
        SDL_ReleaseGPUBuffer(device, frame.memory[i]);
    SDL_ReleaseGPUBuffer(device, frame.vertices);
    SDL_ReleaseGPUTransferBuffer(device, frame.upload);
    SDL_ReleaseGPUTexture(device, frame.edge);
    SDL_zero(frame);
}

// Fills the mapped transfer with whatever of the frame the GPU does not have
static void Collect(void) {
    const u64 version = (u64)PcGxTextureVersion << 32 | PcGxPaletteVersion;
    const bool fences = PcFieldFences_Resolve(PcGx.vertices, PcGx.vertex_count, PcGx.textures, PcGx.palettes, version);
    PcTextureDetail_Resolve(PC_TEXTURE_DETAIL_FRAME, PcGx.vertices, PcGx.vertex_count, PcGx.textures, PcGx.palettes,
                            version);
    Send(frame.vertices, 0, PcGx.vertices, PcGx.vertex_count * sizeof(PcGxVertex));
    Send(frame.vertices, PcGx.vertex_count * sizeof(PcGxVertex), filling, sizeof(filling));
    // The game's textures, their palettes and the wide capture are looked at only when their writers have counted a
    // change (gx_backend.h); the engines' memory, which the game also writes by itself, is compared every frame
    const bool textures = frame.textureVersion != PcGxTextureVersion,
               palettes = frame.paletteVersion != PcGxPaletteVersion;
    PcGxCapture_Follow();
    const bool capture = frame.captureVersion != PcGxWideCaptureVersion;
    CheckVersions(textures, palettes, capture);
    if (textures)
        SendChanged(frame.memory[MEMORY_TEXTURES], 0, frame.textures, PcGx.textures, sizeof(PcGx.textures));
    if (palettes)
        SendChanged(frame.memory[MEMORY_PALETTES], 0, frame.palettes, PcGx.palettes, sizeof(PcGx.palettes));
    if (fences) {
        Send(frame.memory[MEMORY_TEXTURES], PC_GX_TEX_BYTES, PcFieldFenceTextures, PC_FIELD_FENCES_TEX_BYTES);
        Send(frame.memory[MEMORY_PALETTES], PC_GX_PLTT_BYTES, PcFieldFencePalettes, PC_FIELD_FENCES_PLTT_BYTES);
    }
    SendEngines();
    SendRearPlane();
    if (capture)
        Send(frame.memory[MEMORY_CAPTURE], 0, PcGxWideCapture, sizeof(PcGxWideCapture));
    PcGxVideoCounters.uiUploads += SendChanged(frame.memory[MEMORY_UI], 0, frame.uiTextures, PcUiTextures,
                                               PC_UI_TEX_BYTES);
    frame.sent = true;
    frame.textureVersion = PcGxTextureVersion;
    frame.paletteVersion = PcGxPaletteVersion;
    frame.captureVersion = PcGxWideCaptureVersion;
}

static bool Upload(SDL_GPUDevice *device, SDL_GPUCommandBuffer *commands, const PcBwFrame **world) {
    if (!Reserve(device, PcGx.vertex_count) || !(sending.mapped = SDL_MapGPUTransferBuffer(device, frame.upload, true)))
        return false;
    sending.used = sending.count = 0;
    Collect();
    SDL_UnmapGPUTransferBuffer(device, frame.upload);
    PcGxVideoCounters.uploadBytes += sending.used;
    PcGxVideoCounters.vertices += PcGx.vertex_count;
    SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
    for (Uint32 i = 0; i < sending.count; i++) {
        const SDL_GPUTransferBufferLocation from = { frame.upload, sending.parts[i].from };
        const SDL_GPUBufferRegion to = { sending.parts[i].buffer, sending.parts[i].to, sending.parts[i].size };
        // The vertices are all new; what is sent in part must keep the rest of its buffer
        SDL_UploadToGPUBuffer(copy, &from, &to, to.buffer == frame.vertices);
    }
    PcTextureDetail_Upload(device, copy, PC_TEXTURE_DETAIL_FRAME);
    *world = PcGxWorld_Send(device, copy);
    SDL_EndGPUCopyPass(copy);
    return true;
}

static float DepthOf(const PcGxVertex *vertex) {
    return (vertex->clip[2] / vertex->clip[3] + 1) * 0.5f;
}

static int LayerOf(const PcGxVertex *vertex, bool inScene) {
    if (vertex->polygon & PC_GX_POLYGON_UI)
        return LAYER_OWN;
    if (inScene)
        return LAYER_SCENE;
    // The 3D scene is the console's BG0 and lies among the other layers. The wide capture is one of them: before the
    // scene where a door's fade shows it, behind it where a cut-in does
    return PcGx.composite_scene && DepthOf(vertex) < frame.sceneFar ? LAYER_BEFORE : LAYER_BEHIND;
}

// Whether a triangle shows a background layer with nothing in it: the field has two, over the whole picture. Each of
// their pixels would be worked out only to be left out. This follows layerPixel in gx_flat.frag, for text layers.
static bool Blank(const PcGxVertex *corners) {
    const unsigned engine = corners->palette & 1, layer = corners->texture;
    if (!(corners->polygon & 0x80000000u) || (corners->polygon & PC_GX_POLYGON_FOOTAGE) || layer > 3 ||
        (!engine && layer == 2 && PcGx_WideCaptureActive()))
        return false;
    const u32 display = engine ? PcGxSubDisplay : PcGxMainDisplay, mode = display & 7;
    // Turned layers and bitmaps
    if ((layer == 2 && (mode == 2 || mode >= 4)) || (layer == 3 && mode))
        return false;
    const u32 control = PcGxRegisters[engine].halves[4 + layer], scroll = PcGxRegisters[engine].words[4 + layer];
    const u32 mask = engine ? 131071 : 524287, bytes = control & 128 ? 64 : 32;
    const u32 map = (control >> 8 & 31) * 2048 + (engine ? 0 : (display >> 27 & 7) * 65536);
    const u32 tiles = (control >> 2 & 15) * 16384 + (engine ? 0 : (display >> 24 & 7) * 65536);
    const u32 wide = control & 1 << 14 ? 64 : 32, high = control & 1 << 15 ? 64 : 32;
    // The tiles it reaches, and a texel on every side for what rounding makes of its edges
    int low[2], most[2];
    for (int axis = 0; axis < 2; axis++) {
        const float a = corners[0].uv[axis], b = corners[1].uv[axis], c = corners[2].uv[axis];
        const int moved = (int)(scroll >> axis * 16 & 511);
        low[axis] = ((int)floorf(SDL_min(SDL_min(a, b), c)) - 1 + moved) >> 3;
        most[axis] = ((int)floorf(SDL_max(SDL_max(a, b), c)) + 1 + moved) >> 3;
    }
    static const u8 nothing[64];
    // The last tile that was found empty: such a layer is mostly made of one
    u32 empty = 1024;
    for (int y = low[1]; y <= most[1]; y++)
        for (int x = low[0]; x <= most[0]; x++) {
            // The map is in blocks of 32 by 32
            const u32 column = (u32)x & (wide - 1), row = (u32)y & (high - 1);
            const u32 at = (row / 32 * (wide / 32) + column / 32) * 1024 + row % 32 * 32 + column % 32;
            const u8 *entry = &PcGxBackground[engine][(map + at * 2) & mask];
            const u32 tile = entry[0] | (entry[1] & 3u) << 8;
            if (tile == empty)
                continue;
            if (SDL_memcmp(&PcGxBackground[engine][(tiles + tile * bytes) & mask], nothing, bytes))
                return false;
            empty = tile;
        }
    return true;
}

// Whether a texture with shades of alpha has a texel that is solid. Of one that has none nothing can be in the depth
// buffer, and it need not be drawn once more to find that out.
static bool HasSolid(const PcGxVertex *vertex) {
    const u32 texture = vertex->texture, format = texture >> 26 & 7;
    // A decal is as solid as the polygon under it, whatever its texture has. Fences drawn anew and enlarged copies are
    // not in the game's memory (field_fences.c, texture_detail.c)
    if ((format != 1 && format != 6) || (vertex->polygon >> 4 & 3) == 1 ||
        (vertex->polygon & PC_GX_POLYGON_UI_TEXTURE) || vertex->palette >> 16)
        return true;
    const u32 from = (texture & 65535) * 8, width = 8u << (texture >> 20 & 7),
              size = width * (8u << (texture >> 23 & 7));
    const u8 least = format == 1 ? 7 << 5 : 31 << 3;
    // One that runs on past the end of the memory begins again at its start
    if (from + size > PC_GX_TEX_BYTES)
        return true;
    for (u32 row = 0; row < size; row += width) {
        u8 most = 0;
        for (u32 i = 0; i < width; i++)
            most = SDL_max(most, PcGx.textures[from + row + i]);
        if (most >= least)
            return true;
    }
    return false;
}

// The list is gone through once here, and its runs for each layer and phase
static void FindRuns(bool world) {
    frame.runCount = 0;
    // The scene hides nearly all of the layers behind it, and drawn first it spares their pixels: each reads the map,
    // the tile and the palette of its layer. A battle's map is drawn after them, and so are the edges of a picture
    // that is carried outwards.
    frame.sceneFirst = PcGx.composite_scene && !world && !PcGx.edge_extend;
    frame.drawn = frame.rearShown;
    const PcGxVertex *asked = NULL;
    bool solid = true;
    for (u32 i = 0; i < PcGx.vertex_count; i += 3) {
        const PcGxVertex *vertex = &PcGx.vertices[i];
        // Polygons are the scene's also on screens that show nothing else, and then fill the frame
        const bool inScene = PcGxLook_InScene(vertex), composed = inScene && PcGx.composite_scene;
        // The port's own polygons and the 2D pictures carried past the frame share the scene's rectangle
        const bool own = (vertex->polygon & (PC_GX_POLYGON_UI | PC_GX_POLYGON_SCENE_SPACE)) != 0;
        Run run = { .first = i,
                    .count = 3,
                    .look = PcGxLook_Of(vertex, composed && PcGx.w_buffer, frame.rearNear),
                    .layer = (Uint8)LayerOf(vertex, inScene),
                    .place = composed ? PLACE_SCENE : own ? PLACE_OWN : PLACE_FRAME };
        frame.drawn = frame.drawn || run.place != PLACE_OWN;
        // Both triangles of its rectangle (PushLayer in pc/sdk/bg.c)
        if (Blank(vertex)) {
            i += 3;
            continue;
        }
        for (int corner = 0; run.layer == LAYER_BEHIND && corner < 3; corner++)
            frame.sceneFirst = frame.sceneFirst && DepthOf(&vertex[corner]) > frame.sceneFar + 0.0001f;
        if (run.look.again == PART_SOLID) {
            // Triangles of one texture follow one another
            if (!asked || vertex->texture != asked->texture || vertex->palette != asked->palette ||
                vertex->polygon != asked->polygon)
                solid = HasSolid(vertex);
            asked = vertex;
            if (!solid)
                run.look.again = PART_ALL;
        }
        Run *last = frame.runCount ? &frame.runs[frame.runCount - 1] : NULL;
        if (last && last->layer == run.layer && last->place == run.place && last->look.pipe == run.look.pipe &&
            last->look.again == run.look.again && last->look.late == run.look.late)
            last->count += 3;
        else
            frame.runs[frame.runCount++] = run;
    }
}

void PcGxPass_SetView(const PcGxPass *to, const PcGxView *view) {
    // Projection in gx_polygon.vert
    struct {
        float matrix[4][4], lift[4];
    } projection = { .matrix = { { view->narrower > 0 ? 1 / view->narrower : 1 }, { 0, 1 }, { 0, 0, 1 },
                                 { 0, 0, 0, 1 } } };
    // View in gx_common.glsl
    struct {
        float place[4], depths[4];
        Uint32 capture, part, world, spriteFilter, filmFilter, wideCapture, wipeType;
        float wipeProgress;
        Uint32 captureSize[4];
    } state = {
        .place = { view->viewport.x, view->viewport.y, view->viewport.w, view->viewport.h },
        .depths = { view->viewport.min_depth, view->viewport.max_depth, view->scene && frame.rearNear ? 1 : 0 },
        .capture = view->capture,
        .part = view->part,
        .world = view->world != NULL,
        .spriteFilter = PcSettings_Get()->spriteFilter,
        .filmFilter = PcGx.film,
        .wideCapture = !view->capture && PcGx_WideCaptureActive(),
        .captureSize = { PcGxWideCaptureWidth, PcGxWideCaptureHeight },
    };
    int wipeType;
    float wipeProgress;
    if (!view->capture && GFL_WipeGetHostState(&wipeType, &wipeProgress)) {
        state.wipeType = wipeType;
        state.wipeProgress = wipeProgress;
    }
    if (view->world) {
        SDL_memcpy(projection.matrix, view->world->view, sizeof(projection.matrix));
        // A five-thousandth of its distance: more than such surfaces are apart, and too little to be seen
        projection.lift[0] = 0.0002f;
    }
    SDL_SetGPUViewport(to->pass, &view->viewport);
    SDL_PushGPUVertexUniformData(to->commands, 0, &projection, sizeof(projection));
    SDL_PushGPUFragmentUniformData(to->commands, 0, &state, sizeof(state));
}

void PcGxFrame_BindMemory(const PcGxPass *to, SDL_GPUBuffer *textures, SDL_GPUBuffer *palettes) {
    SDL_GPUBuffer *memory[MEMORIES];
    SDL_memcpy(memory, frame.memory, sizeof(memory));
    if (textures)
        memory[MEMORY_TEXTURES] = textures;
    if (palettes)
        memory[MEMORY_PALETTES] = palettes;
    SDL_BindGPUFragmentStorageBuffers(to->pass, 0, memory, MEMORIES);
}

// Everything a pass of the frame reads, bound again after whoever else has drawn into it
static void Bind(SDL_GPUDevice *device, PcGxPass *to) {
    const SDL_GPUBufferBinding vertices = { .buffer = frame.vertices };
    to->pipe = PIPE_COUNT;
    SDL_BindGPUVertexBuffers(to->pass, 0, &vertices, 1);
    PcGxFrame_BindMemory(to, NULL, NULL);
    PcTextureDetail_Bind(device, to->pass, PC_TEXTURE_DETAIL_FRAME);
}

// It lies just behind the scene, so that it can also be drawn after what is opaque there
static void DrawRearPlane(PcGxPass *to, const PcGxView *scene) {
    PcGxView view = *scene;
    view.viewport.min_depth = view.viewport.max_depth = nextafterf(frame.sceneFar, 1);
    PcGxPass_SetView(to, &view);
    PcGxPass_Draw(to, PIPE_FLAT_BLENDED, frame.rearFirst, SDL_arraysize(filling));
}

// What is opaque, then what is solid of the rest, then the edges of cut-outs, then what is translucent
enum { PHASE_OPAQUE, PHASE_SOLID, PHASE_EDGES, PHASE_BLENDED, PHASES };
static void DrawPhases(PcGxPass *to, const PcGxView places[PLACES], int layer, int phase, int end) {
    static const struct {
        bool late;
        PcGxPart part;
    } phases[PHASES] = { { false, PART_ALL }, { true, PART_SOLID }, { false, PART_EDGES }, { true, PART_ALL } };
    for (; phase < end; phase++) {
        const PcGxPart part = phases[phase].part;
        const Uint32 capture = places[PLACE_FRAME].capture;
        // A capture has the console's hard edges
        if (capture && part == PART_EDGES)
            continue;
        Place current = PLACES;
        for (const Run *run = frame.runs; run < frame.runs + frame.runCount; run++) {
            if (run->layer != layer || run->look.late != phases[phase].late || (part && run->look.again != part) ||
                (capture && run->place == PLACE_OWN) || (capture == 2 && run->place != PLACE_SCENE))
                continue;
            if (run->place != current) {
                PcGxView view = places[run->place];
                view.part = part;
                PcGxPass_SetView(to, &view);
                current = run->place;
            }
            PcGxPass_Draw(to, run->look.pipe + (part != PART_ALL), run->first, run->count);
        }
    }
}

static void DrawLayer(PcGxPass *to, const PcGxView places[PLACES], int layer) {
    if (layer == LAYER_BEHIND && frame.sceneFirst)
        DrawPhases(to, places, LAYER_SCENE, PHASE_OPAQUE, PHASE_SOLID);
    DrawPhases(to, places, layer, layer == LAYER_SCENE && frame.sceneFirst ? PHASE_SOLID : PHASE_OPAQUE, PHASES);
}

bool PcGxFrame_Drawn(void) {
    return frame.drawn;
}

void PcGxFrame_Again(SDL_GPUDevice *device, PcGxPass *to, Uint32 width, Uint32 height, Uint32 capture, bool unscaled) {
    PcGxView places[PLACES];
    for (Place place = 0; place < PLACES; place++)
        places[place] = (PcGxView){ .viewport = { 0, 0, (float)width, (float)height, 0, 1 }, .capture = capture };
    places[PLACE_SCENE].scene = true;
    places[PLACE_SCENE].viewport.min_depth = frame.sceneNear;
    places[PLACE_SCENE].viewport.max_depth = frame.sceneFar;
    places[PLACE_SCENE].narrower = unscaled ? 1 : frame.sceneScale;
    Bind(device, to);
    for (int layer = 0; layer < LAYER_OWN; layer++) {
        if (layer == LAYER_SCENE && frame.rearShown)
            DrawRearPlane(to, &places[PLACE_SCENE]);
        DrawLayer(to, places, layer);
    }
}

// The widest strip of the picture that is repeated into its margins, in pixels
enum { EDGE_STRIP = 512 };
static void CopyStrip(SDL_GPUCommandBuffer *commands, SDL_GPUTexture *from, SDL_Rect source, SDL_GPUTexture *to,
                      SDL_Rect target) {
    const SDL_GPUBlitInfo info = {
        .source = { from, 0, 0, (Uint32)source.x, (Uint32)source.y, (Uint32)source.w, (Uint32)source.h },
        .destination = { to, 0, 0, (Uint32)target.x, (Uint32)target.y, (Uint32)target.w, (Uint32)target.h },
        .load_op = SDL_GPU_LOADOP_LOAD,
        .filter = SDL_GPU_FILTER_NEAREST,
    };
    SDL_BlitGPUTexture(commands, &info);
}

// What is at the sides of the introduction's 4:3 picture goes on to the edges of the scene: the whole drawable
// from 4:3 to 12:5, so an ultrawide window has no bars either. Called between what stands farthest back and the
// figures and text in front of it, so that nothing drawn over the picture is carried out with it.
static void ExtendEdges(SDL_GPUDevice *device, SDL_GPUCommandBuffer *commands, const SDL_GPUViewport *picture,
                        PcViewport whole) {
    const PcGxTargets *targets = PcGxVideo_Targets();
    if (frame.edgeHeight != targets->height) {
        SDL_ReleaseGPUTexture(device, frame.edge);
        frame.edge = PcGxVideo_Texture(device, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
                                       SDL_GPU_TEXTUREUSAGE_COLOR_TARGET | SDL_GPU_TEXTUREUSAGE_SAMPLER,
                                       2 * EDGE_STRIP, targets->height, 0);
        frame.edgeHeight = frame.edge ? targets->height : 0;
    }
    // The 4:3 picture stands in the middle of the 16:9 frame (PC_PICTURE_X, PC_PICTURE_WIDTH of the canvas). What
    // is at its sides goes on outwards: the strip of the picture next to each side, 16 of the game's pixels wide,
    // is repeated. Level lines and flat or graded ground run straight on, and a pattern that repeats within 16
    // pixels (the checks of the bands) continues unbroken. The strips go by way of a picture of their own,
    // since a picture cannot be copied onto itself.
    // Only whole pixels are taken: where a side falls inside a pixel, that pixel is part picture and part black
    const float left = ceilf(picture->x + picture->w * PC_PICTURE_X / PC_CANVAS_WIDTH);
    const float right = floorf(picture->x + picture->w * (PC_PICTURE_X + PC_PICTURE_WIDTH) / PC_CANVAS_WIDTH);
    const float period = picture->w * PC_PICTURE_WIDTH / PC_CANVAS_WIDTH / 256 * 16;
    const float edgeLeft = (float)whole.x, edgeRight = (float)(whole.x + whole.width);
    const int top = (int)SDL_max(roundf(picture->y), 0.0f), height = (int)roundf(picture->y + picture->h) - top;
    const int strip = (int)roundf(period);
    if (!frame.edge || strip < 2 || strip > EDGE_STRIP)
        return;
    for (int side = 0; side < 2; side++)
        CopyStrip(commands, targets->color, (SDL_Rect){ side ? (int)right - strip : (int)left, top, strip, height },
                  frame.edge,
                  (SDL_Rect){ side * EDGE_STRIP, top, strip, height });
    for (int side = 0; side < 2; side++)
        for (int tile = 0;; tile++) {
            // The tile's span and the part of it inside the frame; the same part of the strip is its source
            const float near = side ? right + tile * period : left - tile * period,
                        far = side ? near + period : near - period;
            const float first = SDL_min(near, far), low = SDL_max(first, edgeLeft),
                        high = SDL_min(SDL_max(near, far), edgeRight);
            const int x = (int)roundf(low), width = (int)roundf(high) - x;
            if (high <= low || width <= 0)
                break;
            const int from = (int)roundf((low - first) / period * strip),
                      to = (int)roundf((high - first) / period * strip);
            const int taken = SDL_min(SDL_max(to, from + 1), strip) - from;
            CopyStrip(commands, frame.edge, (SDL_Rect){ side * EDGE_STRIP + from, top, taken, height }, targets->color,
                      (SDL_Rect){ x, top, width, height });
        }
}

// Begins a pass on the picture: the frame's first, which clears it, or one that goes on over what is there
static void BeginPass(PcGxPass *to, const SDL_FColor *clear, bool another) {
    const PcGxTargets *targets = PcGxVideo_Targets();
    const bool many = to->samples != 0;
    const SDL_GPUColorTargetInfo color = { .texture = many ? targets->manyColor : targets->color,
                                           .resolve_texture = many ? targets->color : NULL,
                                           .clear_color = clear ? *clear : (SDL_FColor){ 0 },
                                           .load_op = clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD,
                                           .store_op = many ? SDL_GPU_STOREOP_RESOLVE : SDL_GPU_STOREOP_STORE };
    // Keep depth stored across the multisample-to-UI pass switch; discarding depth at the switch
    // produces depth-target faults on the tested NVIDIA Vulkan driver. Nothing reads it after the frame's last pass.
    const SDL_GPUDepthStencilTargetInfo depth = { .texture = many ? targets->manyDepth : targets->depth,
                                                  .clear_depth = 1,
                                                  .load_op = SDL_GPU_LOADOP_CLEAR,
                                                  .store_op =
                                                      another ? SDL_GPU_STOREOP_STORE : SDL_GPU_STOREOP_DONT_CARE,
                                                  .stencil_load_op = SDL_GPU_LOADOP_DONT_CARE,
                                                  .stencil_store_op = SDL_GPU_STOREOP_DONT_CARE };
    to->pass = SDL_BeginGPURenderPass(to->commands, &color, 1, &depth);
    PcGxVideoCounters.passes++;
}

// What the picture is cleared to: the canvas under every full-screen menu (UI_DESIGN.md, section 5), else black, or
// white as far as the screen is on its way there
static SDL_FColor Ground(bool menu) {
    if (menu)
        return (SDL_FColor){ ((PC_UI_CANVAS >> 16) & 255) / 255.0f, ((PC_UI_CANVAS >> 8) & 255) / 255.0f,
                             (PC_UI_CANVAS & 255) / 255.0f, 1 };
    const u32 brightness = PcGxRegisters[0].words[27];
    const float white = (brightness >> 14) == 1 ? SDL_min(brightness & 31u, 16u) / 16.0f : 0;
    return (SDL_FColor){ white, white, white, 1 };
}

// The scene's rectangle: a wide 3D scene fills the window at its own shape, an extended one its width
static SDL_GPUViewport ScenePlace(const SDL_GPUViewport *picture, const SDL_GPUViewport *whole, bool world) {
    SDL_GPUViewport base = PcGx.wide_scene ? *whole : *picture;
    if (PcGx.edge_extend) {
        base.x = whole->x;
        base.w = whole->w;
    }
    // The vertex shader maps the BGs' clip-space depth (0.5 + priority * 0.08) to [0, 1].
    // Apply the same mapping to BG0's reserved scene interval while preserving homogeneous clipping.
    const float priority = (PcGxRegisters[0].halves[4] & 3) * 0.04f;
    return (SDL_GPUViewport){
        .x = base.x + PcGx.scene_viewport.x * base.w / PC_CANVAS_WIDTH,
        .y = base.y + PcGx.scene_viewport.y * base.h / PC_CANVAS_HEIGHT,
        .w = PcGx.scene_viewport.width * base.w / PC_CANVAS_WIDTH,
        .h = PcGx.scene_viewport.height * base.h / PC_CANVAS_HEIGHT,
        // It lies between the sprites (up to 0.7482) and BG1 (0.76). A battle's map lies behind it.
        // The more of it the scene has, the closer its surfaces can lie to one another without tearing.
        .min_depth = 0.7485f + priority,
        .max_depth = (world ? 0.7525f : 0.7595f) + priority,
    };
}

static void FindPlaces(PcGxView places[PLACES], const PcUiSpace *space, bool world) {
    const PcViewport fitted = space->frame, scene = space->scene;
    const float enlarged = PcGx.picture_scale > 0 ? PcGx.picture_scale : 1;
    const SDL_GPUViewport picture = { .x = fitted.x - fitted.width * (enlarged - 1) / 2,
                                      .y = fitted.y - fitted.height * (enlarged - 1) / 2,
                                      .w = fitted.width * enlarged,
                                      .h = fitted.height * enlarged,
                                      .max_depth = 1 };
    const SDL_GPUViewport whole = { (float)scene.x, (float)scene.y, (float)scene.width, (float)scene.height, 0, 1 };
    places[PLACE_FRAME] = (PcGxView){ .viewport = picture };
    places[PLACE_OWN] = (PcGxView){ .viewport = whole };
    places[PLACE_SCENE] = (PcGxView){ .viewport = PcGx.composite_scene ? ScenePlace(&picture, &whole, world) : picture,
                                      .scene = true };
    frame.sceneNear = places[PLACE_SCENE].viewport.min_depth;
    frame.sceneFar = places[PLACE_SCENE].viewport.max_depth;
    frame.sceneScale = PcGx.wide_scene || PcGx.edge_extend ? PcGx.projection_scale_x : 1;
}

bool PcGxFrame_Draw(SDL_GPUDevice *device, SDL_GPUCommandBuffer *commands, const PcUiSpace *space) {
    const PcBwFrame *world;
    if (!Upload(device, commands, &world))
        return false;
    const bool visible = space->frame.width && space->frame.height;
    const bool menu = !PcGx.battle_ui && PcGx.menu_layer_count && visible;
    PcGxView places[PLACES];
    FindPlaces(places, space, world != NULL);
    frame.rearFirst = PcGx.vertex_count;
    // Where the console shows BG0 and it is the 3D layer
    frame.rearShown = PcGx.composite_scene && (PcGxMainDisplay & 0x108) == 0x108;
    FindRuns(world != NULL);
    const SDL_FColor ground = Ground(menu);
    PcGxPass to = { .commands = commands, .samples = menu ? 0 : PcGxVideo_Targets()->samples };
    BeginPass(&to, &ground, to.samples || PcGx.edge_extend);
    if (menu)
        PcMenuSkin_Blit(commands, to.pass, space);
    Bind(device, &to);
    for (int layer = 0; visible && layer < LAYERS; layer++) {
        const bool extend = layer == LAYER_SCENE && PcGx.edge_extend;
        // The pass is ended before the last layer to resolve the samples; without any it goes straight on. The skins'
        // pictures lie under the port's text
        const bool resolve = layer == LAYER_OWN && to.samples,
                   skins = layer == LAYER_OWN && PcGx.battle_ui && PcGx.menu_layer_count;
        if (extend || resolve) {
            SDL_EndGPURenderPass(to.pass);
            if (extend)
                ExtendEdges(device, commands, &places[PLACE_FRAME].viewport, space->scene);
            to.samples = 0;
            BeginPass(&to, NULL, false);
        }
        if (skins)
            PcMenuSkin_Blit(commands, to.pass, space);
        if (extend || resolve || skins)
            Bind(device, &to);
        if (layer == LAYER_SCENE && frame.rearShown) {
            if (world) {
                // Its sky hides the rear plane
                PcGxWorld_Draw(device, &to, world, places[PLACE_SCENE].viewport, frame.rearFirst);
                Bind(device, &to);
            } else {
                DrawRearPlane(&to, &places[PLACE_SCENE]);
            }
        }
        DrawLayer(&to, places, layer);
    }
    SDL_EndGPURenderPass(to.pass);
    return true;
}
