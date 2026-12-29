#include "../gx_backend.h"
#include <string.h>

static void Fail(const char *reason) {
    PcGx.failed = true;
    SDL_strlcpy(PcGx.error, reason, sizeof(PcGx.error));
}

void PcGx_InitVRAM(u32 preservedBanks) {
    if (preservedBanks != 0) {
        Fail("Partial VRAM-bank clear is not supported");
        return;
    }
    // Starting up also clears what the game reaches without a bank: the standard palettes and the sprite list
    PcGx_ClearVRAM();
    for (unsigned engine = 0; engine < 2; engine++) {
        PcGx2DMemory *memory = &PcGx2D[engine];
        memset(memory->object_palette, 0, sizeof(memory->object_palette));
        memset(memory->background_palette, 0, sizeof(memory->background_palette));
        // Every sprite stands below the screen
        MIi_CpuClear32(0xc0, memory->oam, sizeof(memory->oam));
    }
}

void PcGx_ClearVRAM(void) {
    memset(PcGxBackground, 0, sizeof(PcGxBackground));
    memset(PcGxLcdc, 0, sizeof(PcGxLcdc));
    PcGxCapturedBanks = 0;
    PcGxWideCaptureValid = FALSE;
    for (unsigned engine = 0; engine < 2; engine++) {
        PcGx2DMemory *memory = &PcGx2D[engine];
        memset(memory->object, 0, sizeof(memory->object));
        memset(memory->object_extended_palette, 0, sizeof(memory->object_extended_palette));
        memset(memory->background_extended_palette, 0, sizeof(memory->background_extended_palette));
    }
    memset(PcGx.textures, 0, sizeof(PcGx.textures));
    memset(PcGx.palettes, 0, sizeof(PcGx.palettes));
    PcGxTextureVersion++;
    PcGxPaletteVersion++;
}

static bool Fits(uptr offset, u32 size, size_t capacity) {
    return offset <= capacity && size <= capacity - offset;
}

// The destination is what the SDK's own address calculation gives for a layer's map or characters
static void LoadLayer(unsigned engine, void *destination, const void *source, u32 offset, u32 size) {
    size_t capacity = engine ? HW_DB_BG_VRAM_SIZE : HW_BG_VRAM_SIZE;
    uptr start = (uptr)destination - (uptr)PcGxBackground[engine];
    if (!Fits(start, offset, capacity) || !Fits(start + offset, size, capacity)) {
        Fail("Background VRAM upload out of bounds");
        return;
    }
    memcpy((u8 *)destination + offset, source, size);
}

#define LAYER_LOADS(layer)                                                                                             \
    void GX_LoadBG##layer##Scr(const void *source, u32 offset, u32 size) {                                             \
        LoadLayer(0, G2_GetBG##layer##ScrPtr(), source, offset, size);                                                 \
    }                                                                                                                  \
    void GX_LoadBG##layer##Char(const void *source, u32 offset, u32 size) {                                            \
        LoadLayer(0, G2_GetBG##layer##CharPtr(), source, offset, size);                                                \
    }                                                                                                                  \
    void GXS_LoadBG##layer##Scr(const void *source, u32 offset, u32 size) {                                            \
        LoadLayer(1, G2S_GetBG##layer##ScrPtr(), source, offset, size);                                                \
    }                                                                                                                  \
    void GXS_LoadBG##layer##Char(const void *source, u32 offset, u32 size) {                                           \
        LoadLayer(1, G2S_GetBG##layer##CharPtr(), source, offset, size);                                               \
    }
LAYER_LOADS(0)
LAYER_LOADS(1)
LAYER_LOADS(2)
LAYER_LOADS(3)
#undef LAYER_LOADS

static void LoadPalette(u8 *palette, size_t capacity, const void *source, u32 offset, u32 size) {
    // An empty load may come with no source, at any offset
    if (!size)
        return;
    if (!Fits(offset, size, capacity)) {
        Fail("Background palette upload out of bounds");
        return;
    }
    memcpy(palette + offset, source, size);
}

void GX_LoadBGPltt(const void *source, u32 offset, u32 size) {
    LoadPalette(PcGx2D[0].background_palette, sizeof(PcGx2D[0].background_palette), source, offset, size);
}
void GXS_LoadBGPltt(const void *source, u32 offset, u32 size) {
    LoadPalette(PcGx2D[1].background_palette, sizeof(PcGx2D[1].background_palette), source, offset, size);
}
void GX_LoadBGExtPltt(const void *source, u32 offset, u32 size) {
    LoadPalette(PcGx2D[0].background_extended_palette, sizeof(PcGx2D[0].background_extended_palette), source, offset,
                size);
}
void GXS_LoadBGExtPltt(const void *source, u32 offset, u32 size) {
    LoadPalette(PcGx2D[1].background_extended_palette, sizeof(PcGx2D[1].background_extended_palette), source, offset,
                size);
}

// The console takes the extended palettes' banks away from the display for a load; the port's memory is always the
// processor's to write
#define NOTHING_TO_MAP(name)                                                                                           \
    void name(void) {                                                                                                  \
    }
NOTHING_TO_MAP(GX_BeginLoadBGExtPltt)
NOTHING_TO_MAP(GX_EndLoadBGExtPltt)
NOTHING_TO_MAP(GXS_BeginLoadBGExtPltt)
NOTHING_TO_MAP(GXS_EndLoadBGExtPltt)
#undef NOTHING_TO_MAP

// Layer 4 is the backdrop behind the four backgrounds
static bool LayerShows(unsigned engine, unsigned layer) {
    if (layer == 4)
        return true;
    u32 display = engine ? PcGxSubDisplay : PcGxMainDisplay;
    // The main engine's layer 0 may show the 3D scene instead, which is not drawn from here
    if (!engine && layer == 0 && (display & 8))
        return false;
    return (display & (1u << (8 + layer))) != 0;
}

static void PushLayer(unsigned engine, unsigned layer, PcViewport viewport, SDL_FRect source) {
    static const u8 corners[6][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } };
    unsigned priority = layer == 4 ? 4 : PcGxRegisters[engine].halves[4 + layer] & 3;
    PcGxVertex vertex = { .clip = { 0, 0, 0.5f + (priority * 4 + layer) * 0.02f, 1 },
                          .color = { 1, 1, 1, 1 },
                          .texture = layer,
                          .palette = engine,
                          .polygon = 0x80000000u | (31 << 16) | 192 };
    for (unsigned i = 0; i < 6; i++) {
        float x = corners[i][0], y = corners[i][1];
        vertex.clip[0] = (viewport.x + x * viewport.width) * 2 / PC_CANVAS_WIDTH - 1;
        vertex.clip[1] = 1 - (viewport.y + y * viewport.height) * 2 / PC_CANVAS_HEIGHT;
        vertex.uv[0] = source.x + x * source.w;
        vertex.uv[1] = source.y + y * source.h;
        PcGx.vertices[PcGx.vertex_count++] = vertex;
    }
}

void PcGx_DrawBackgroundRegion(unsigned engine, PcViewport viewport, SDL_FRect source, unsigned layers) {
    if (engine > 1)
        return;
    for (unsigned layer = 0; layer < 5; layer++) {
        if (!(layers & (1u << layer)) || !LayerShows(engine, layer))
            continue;
        if (!PcGx_HasRoom(6))
            return;
        PushLayer(engine, layer, viewport, source);
    }
}

void PcGx_DrawBackgroundLayers(unsigned engine, PcViewport viewport, unsigned source_width, unsigned source_height,
                               unsigned layers) {
    SDL_FRect source = { 0, 0, source_width, source_height };
    PcGx_DrawBackgroundRegion(engine, viewport, source, layers);
}

void PcGx_DrawBackgroundsInViewport(unsigned engine, PcViewport viewport, unsigned source_width,
                                    unsigned source_height) {
    PcGx_DrawBackgroundLayers(engine, viewport, source_width, source_height, 31);
}

void PcGx_DrawBackgrounds(unsigned engine) {
    PcViewport canvas = { 0, 0, PC_CANVAS_WIDTH, PC_CANVAS_HEIGHT };
    PcGx_DrawBackgroundsInViewport(engine, canvas, PC_CANVAS_WIDTH, PC_CANVAS_HEIGHT);
}
