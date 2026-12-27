#include "ui_components.h"
#include "audio.h"
#include "battle_ui.h"
#include "boot.h"
#include "box_ui.h"
#include "log.h"
#include "dex_skin.h"
#include "dex_ui.h"
#include "filesystem.h"
#include "gfl/arc.h"
#include "gfl/arc_util.h"
#include "gfl/bg_sys.h"
#include "gfl/bmpwin.h"
#include "gfl/g3d.h"
#include "gfl/msg.h"
#include "gx_backend.h"
#include "heap.h"
#include "menu_ui.h"
#include "naming_ui.h"
#include "overlay_ui.h"
#include "nitro/host_card.h"
#include "nitro/os.h"
#include "nnsys/g2d.h"
#include "nnsys/g3d.h"
#include "party_ui.h"
#include "save.h"
#include "save/save_table.h"
#include "save_ui.h"
#include "settings.h"
#include "settings_ui.h"
#include "start_ui.h"
#include "system/gf_font.h"
#include "system/printsys.h"
#include "timing.h"
#include "ui_draw.h"
#include "dialogue_text.h"
#include "video.h"
#include "xtransceiver_ui.h"
#include <SDL3/SDL_main.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *model_file;
static char **launch_arguments;

void OS_ResetSystem(u32 parameter) {
    (void)parameter;
    SDL_Process *process = SDL_CreateProcess((const char *const *)launch_arguments, false);
    if (!process) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Restarting game: %s", SDL_GetError());
        exit(EXIT_FAILURE);
    }
    SDL_DestroyProcess(process);
    exit(EXIT_SUCCESS);
}
static void *texture_file;
static G3DResource *model_resource;
static G3DResource *texture_resource;
static G3DModel *model_object;
static bool model_system_loaded;
static bool model_texture_uploaded;
static void *animation_file;
static NNSG3dAnmObj *animation_object;
static u16 animation_frames;
static void *sprite_files[6];
static bool background_loaded;
static bool text_loaded;
static void *sprite_work;
static NNSG2dMultiCellAnimation sprite_animation;
static NNSG2dCellDataBank *sprite_cells;
static NNSG2dRendererInstance sprite_renderer;
static NNSG2dRenderSurface sprite_surface;
static NNSG2dImageProxy sprite_image;
static NNSG2dImagePaletteProxy sprite_palette;
static NNSGfdTexKey sprite_texture_key;
static NNSGfdPlttKey sprite_palette_key;
static bool hardware_sprites;
static NNSG2dOamManagerInstance sprite_oam;
static NNSG2dCellAnimation title_cell_animation;

static BOOL RegisterSpriteOam(const GXOamAttr *oam, u16 affine_index, BOOL double_affine) {
    (void)double_affine;
    return NNS_G2dEntryOamManagerOamWithAffineIdx(&sprite_oam, oam, affine_index);
}
static u16 RegisterSpriteAffine(const MtxFx22 *matrix) {
    return NNS_G2dEntryOamManagerAffine(&sprite_oam, matrix);
}

static void *LoadResource(const char *path, int entry, size_t *size) {
    void *data;
    if (entry < 0)
        data = SDL_LoadFile(path, size);
    else {
        const char *paths[] = { path };
        GFL_ArcSysInit(paths, 1);
        *size = GFL_ArcSysGetDataLength(0, (u32)entry);
        data = GFL_ArcSysReadHeapNew(0, (u32)entry, HEAPID_SYSTEM);
        GFL_ArcSysInit(NULL, 0);
    }
    if (data && *size >= 4 && (*(u8 *)data == 0x10 || *(u8 *)data == 0x11)) {
        *size = MI_GetUncompressedSize(data);
        void *decoded = SDL_malloc(*size);
        if (!decoded) {
            GFL_HeapFree(data);
            return NULL;
        }
        MI_UncompressLZ8(data, decoded);
        GFL_HeapFree(data);
        data = decoded;
    }
    return data;
}

static bool LoadSprite(const char *archive) {
    size_t size;
    sprite_files[0] = LoadResource(archive, hardware_sprites ? 5 : 25, &size);
    sprite_files[1] = LoadResource(archive, hardware_sprites ? 4 : 28, &size);
    sprite_files[2] = LoadResource(archive, hardware_sprites ? 6 : 27, &size);
    sprite_files[3] = LoadResource(archive, hardware_sprites ? 7 : 24, &size);
    if (!hardware_sprites) {
        sprite_files[4] = LoadResource(archive, 29, &size);
        sprite_files[5] = LoadResource(archive, 30, &size);
    }
    NNSG2dCharacterData *characters;
    NNSG2dPaletteData *palette;
    NNSG2dAnimBankData *animations, *multi_animations;
    NNSG2dMultiCellDataBank *multi_cells;
    if (!hardware_sprites) {
        GFL_BGSysCreate(HEAPID_SYSTEM);
        background_loaded = true;
        const BGSetup setup = { .screenSize = 0x800,
                                .resolution = BGRES_256x256,
                                .colorMode = GX_BG_COLORMODE_16,
                                .screenBase = GX_BG_SCRBASE_0xf800,
                                .charBase = GX_BG_CHARBASE_0x00000,
                                .charSize = 0x8000,
                                .priority = 3 };
        GFL_BGSysCreateBG(3, &setup, BGMODE_TEXT);
        const char *paths[] = { archive };
        GFL_ArcSysInit(paths, 1);
        ArcTool *arc = GFL_ArcSysCreateFileHandle(0, HEAPID_SYSTEM);
        GFL_BGSysLoadArcNCGRStatic(arc, 0, 3, 0, 0, FALSE, HEAPID_SYSTEM);
        loadBGScrToVramByFileNoReserveNegAlign(arc, 4, 3, 0, 0, FALSE, HEAPID_SYSTEM);
        GFL_G2DIOLoadArcNCLRDefault(arc, 2, PALTYPE_MAIN_BG, 0, 0, HEAPID_SYSTEM);
        GFL_ArcToolFree(arc);
        GFL_ArcSysInit(NULL, 0);
        PcGxMainDisplay |= 1u << 11;
    }
    if (!sprite_files[0] || !sprite_files[1] || !sprite_files[2] ||
        !NNS_G2dGetUnpackedCharacterData(sprite_files[0], &characters) ||
        !NNS_G2dGetUnpackedPaletteData(sprite_files[1], &palette) ||
        !NNS_G2dGetUnpackedCellBank(sprite_files[2], &sprite_cells))
        return SDL_SetError("Unable to load intro sprite");
    if (!sprite_files[3] || !NNS_G2dGetUnpackedAnimBank(sprite_files[3], &animations))
        return SDL_SetError("Unable to load cell animation");
    if (hardware_sprites) {
        NNS_G2dInitCellAnimation(&title_cell_animation, NNS_G2dGetAnimSequenceByIdx(animations, 0), sprite_cells);
    } else {
        if (!sprite_files[4] || !sprite_files[5] || !NNS_G2dGetUnpackedMCAnimBank(sprite_files[4], &multi_animations) ||
            !NNS_G2dGetUnpackedMultiCellBank(sprite_files[5], &multi_cells))
            return SDL_SetError("Unable to load intro animation");
        sprite_work = SDL_calloc(1, NNS_G2dGetMCWorkAreaSize(multi_cells, NNS_G2D_MCTYPE_SHARE_CELLANIM));
        if (!sprite_work)
            return false;
        NNS_G2dInitMCAnimationInstance(&sprite_animation, sprite_work, animations, sprite_cells, multi_cells,
                                       NNS_G2D_MCTYPE_SHARE_CELLANIM);
        NNS_G2dSetAnimSequenceToMCAnimation(&sprite_animation, NNS_G2dGetAnimSequenceByIdx(multi_animations, 0));
    }
    NNS_G2dInitImageProxy(&sprite_image);
    NNS_G2dInitImagePaletteProxy(&sprite_palette);
    sprite_texture_key = NNS_GfdAllocTexVram(characters->szByte, FALSE, 0);
    sprite_palette_key = NNS_GfdAllocPlttVram(palette->szByte, FALSE, 0);
    if (!sprite_texture_key || !sprite_palette_key)
        return SDL_SetError("Sprite texture allocation failed");
    NNS_G2dLoadImage1DMapping(characters, NNS_GfdGetTexKeyAddr(sprite_texture_key), NNS_G2D_VRAM_TYPE_3DMAIN,
                              &sprite_image);
    NNS_G2dLoadPalette(palette, NNS_GfdGetPlttKeyAddr(sprite_palette_key), NNS_G2D_VRAM_TYPE_3DMAIN, &sprite_palette);
    if (hardware_sprites) {
        NNS_G2dLoadImage1DMapping(characters, 0, NNS_G2D_VRAM_TYPE_2DMAIN, &sprite_image);
        NNS_G2dLoadPalette(palette, 0, NNS_G2D_VRAM_TYPE_2DMAIN, &sprite_palette);
        NNS_G2dInitOamManagerModule();
        if (!NNS_G2dGetNewOamManagerInstanceAsFastTransferMode(&sprite_oam, 0, 128, NNS_G2D_OAMTYPE_MAIN))
            return SDL_SetError("Unable to create original OAM manager");
        PcGxMainDisplay |= 1u << 12;
    }
    NNS_G2dInitRenderer(&sprite_renderer);
    NNS_G2dInitRenderSurface(&sprite_surface);
    sprite_surface.type = NNS_G2D_SURFACETYPE_MAIN3D;
    sprite_surface.viewRect.sizeView.x = PC_CANVAS_WIDTH * FX32_ONE;
    sprite_surface.viewRect.sizeView.y = PC_CANVAS_HEIGHT * FX32_ONE;
    if (hardware_sprites) {
        sprite_surface.type = NNS_G2D_SURFACETYPE_MAIN2D;
        sprite_surface.viewRect.sizeView.x = 256 * FX32_ONE;
        sprite_surface.viewRect.sizeView.y = 192 * FX32_ONE;
        sprite_surface.pFuncOamRegister = RegisterSpriteOam;
        sprite_surface.pFuncOamAffineRegister = RegisterSpriteAffine;
    }
    NNS_G2dAddRendererTargetSurface(&sprite_renderer, &sprite_surface);
    NNS_G2dSetRendererImageProxy(&sprite_renderer, &sprite_image, &sprite_palette);
    SDL_Log("Original G2D sprite: %u cells, %u character bytes, format=%u", sprite_cells->numCells, characters->szByte,
            characters->characterFmt);
    return !PcGx.failed;
}

static bool LoadIntroText(const char *root) {
    char font_path[4096], message_path[4096];
    if (SDL_snprintf(font_path, sizeof(font_path), "%s/a/0/2/3", root) >= (int)sizeof(font_path) ||
        SDL_snprintf(message_path, sizeof(message_path), "%s/a/0/0/2", root) >= (int)sizeof(message_path))
        return SDL_SetError("Resource path is too long");
    const char *paths[] = { font_path, message_path };
    GFL_ArcSysInit(paths, 2);
    Font *font = GFL_FontCreate(0, 0, 1, FALSE, HEAPID_SYSTEM);
    MsgData *messages = GFL_MsgSysLoadData(TRUE, 1, 54, HEAPID_SYSTEM);
    GFL_TextRndInit(HEAPID_SYSTEM);
    text_loaded = true;
    GFL_TextRndUpdateColorIndexLUT(1, 2, 15);
    StrBuf *message = GFL_StrBufCreate(1600, HEAPID_SYSTEM);
    GFL_MsgDataLoadStrbuf(messages, 6, message);
    const BGSetup setup = { .screenSize = 0x1000,
                            .resolution = BGRES_512x256,
                            .colorMode = GX_BG_COLORMODE_16,
                            .screenBase = GX_BG_SCRBASE_0x7000,
                            .charBase = GX_BG_CHARBASE_0x04000,
                            .charSize = 0x3000,
                            .priority = 0 };
    GFL_BGSysCreateBG(1, &setup, BGMODE_TEXT);
    const u32 blank_tile[8] = { 0 };
    GFL_BGSysAllocChar(1, sizeof(blank_tile), FALSE);
    GFL_BGSysLoadChar(1, blank_tile, sizeof(blank_tile), 0);
    GFL_BGSysFillScr(1, 0);
    ArcTool *arc = GFL_ArcSysCreateFileHandle(0, HEAPID_SYSTEM);
    GFL_G2DIOLoadArcNCLRDefault(arc, 5, PALTYPE_MAIN_BG, 10 * 0x20, 0x20, HEAPID_SYSTEM);
    GFL_ArcToolFree(arc);
    BmpWin_InitAllocator(HEAPID_SYSTEM);
    BmpWin *window = BmpWin_CreateDynamic(1, 1, 22, 46, 4, 10, FALSE);
    GFL_BitmapFill(BmpWin_GetBitmap(window), 15);
    GFL_TextRendererDrawToBitmap(BmpWin_GetBitmap(window), 4, 0, message, font);
    BmpWin_TransferNow(window);
    BmpWin_Free(window);
    BmpWin_FreeAllocator();
    GFL_StrBufFree(message);
    GFL_MsgDataFree(messages);
    GFL_FontFree(font);
    GFL_ArcSysInit(NULL, 0);
    PcGxMainDisplay |= 1u << 9;
    return !PcGx.failed;
}

static void DrawSprite(void) {
    MtxFx44 projection;
    MTX_OrthoW(0, PC_CANVAS_HEIGHT * FX32_ONE, 0, PC_CANVAS_WIDTH * FX32_ONE, 0, 100 * FX32_ONE, FX32_ONE, &projection);
    G3_MtxMode(GX_MTXMODE_PROJECTION);
    G3_LoadMtx44(&projection);
    G3_MtxMode(GX_MTXMODE_POSITION_VECTOR);
    G3_Identity();
    G3_MtxMode(GX_MTXMODE_TEXTURE);
    G3_Identity();
    G3_MtxMode(GX_MTXMODE_POSITION);
    G3_PolygonAttr(0, GX_POLYGONMODE_MODULATE, GX_CULL_NONE, 0, 31, 0);
    G3_Color(GX_RGB(31, 31, 31));
    NNS_G2dBeginRendering(&sprite_renderer);
    NNS_G2dTranslate((hardware_sprites ? 128 : PC_CANVAS_WIDTH / 2) * FX32_ONE,
                     (hardware_sprites ? 96 : PC_CANVAS_HEIGHT / 2) * FX32_ONE, 0);
    if (hardware_sprites)
        NNS_G2dDrawCellAnimation(&title_cell_animation);
    else
        NNS_G2dDrawMultiCellAnimation(&sprite_animation);
    NNS_G2dEndRendering();
    if (hardware_sprites) {
        NNS_G2dApplyOamManagerToHW(&sprite_oam);
        PcGx_DrawObjects(0, (PcViewport){ 64, 12, 256, 192 });
        NNS_G2dResetOamManagerBuffer(&sprite_oam);
    }
    if (hardware_sprites)
        NNS_G2dTickCellAnimation(&title_cell_animation, FX32_ONE);
    else
        NNS_G2dTickMCAnimation(&sprite_animation, FX32_ONE);
}

static bool LoadModel(const char *path, int model_entry, unsigned model_offset, const char *texture_path,
                      int texture_entry, const char *animation_path) {
    size_t size;
    model_file = LoadResource(path, model_entry, &size);
    if (!model_file)
        return false;
    if (model_offset > size || model_offset % 4)
        return SDL_SetError("Invalid model resource offset");
    size -= model_offset;
    /* Embedded models must own an allocation base when GFL releases their resource. */
    if (model_offset)
        SDL_memmove(model_file, (const u8 *)model_file + model_offset, size);
    const NNSG3dResFileHeader *header = model_file;
    if (size < sizeof(*header) || header->signature != NNS_G3D_SIGNATURE_BMD0 || header->fileSize > size ||
        header->byteOrder != 0xfeff || header->dataBlocks < 1 || header->dataBlocks > 2) {
        return SDL_SetError("Unsupported or incomplete BMD resource: %s", path);
    }
    NNSG3dResMdl *model = NNS_G3dGetMdlByIdx(NNS_G3dGetMdlSet(header), 0);
    if (!model)
        return SDL_SetError("BMD has no model");
    NNSG3dResTex *tex = NNS_G3dGetTex(header);
    if (texture_path) {
        texture_file = LoadResource(texture_path, texture_entry, &size);
        if (!texture_file)
            return false;
        const NNSG3dResFileHeader *texture_header = texture_file;
        if (size < sizeof(*texture_header) || texture_header->signature != NNS_G3D_SIGNATURE_BTX0 ||
            texture_header->fileSize != size) {
            return SDL_SetError("Unsupported or incomplete BTX resource");
        }
        tex = NNS_G3dGetTex(texture_header);
    }
    GFL_G3DSysCreate(TRUE, 4, FALSE, 6, 0, HEAPID_SYSTEM, NULL);
    model_system_loaded = true;
    model_resource = GFL_HeapAllocate(HEAPID_SYSTEM, GFL_G3DResGetAllocSize(), FALSE, __FILE__, __LINE__);
    GFL_G3DResSetup(model_resource, model_file);
    model_file = NULL;
    if (texture_file) {
        texture_resource = GFL_HeapAllocate(HEAPID_SYSTEM, GFL_G3DResGetAllocSize(), FALSE, __FILE__, __LINE__);
        GFL_G3DResSetup(texture_resource, texture_file);
        texture_file = NULL;
    }
    if (tex) {
        model_texture_uploaded = GFL_G3DResUploadTexData(texture_resource ? texture_resource : model_resource);
        if (!model_texture_uploaded)
            return SDL_SetError("Model texture allocation failed");
        if (!NNS_G3dBindMdlTex(model, tex) || !NNS_G3dBindMdlPltt(model, tex))
            return SDL_SetError("Model texture binding failed");
    }
    model_object =
        GFL_G3DMdlCreate(model_resource, 0, tex ? (texture_resource ? texture_resource : model_resource) : NULL);
    if (animation_path) {
        animation_file = SDL_LoadFile(animation_path, &size);
        if (!animation_file || size < sizeof(NNSG3dResFileHeader))
            return SDL_SetError("Unable to load animation");
        void *animation = NNS_G3dGetAnmByIdx(animation_file, 0);
        if (!animation)
            return SDL_SetError("Resource has no animation");
        animation_object = SDL_calloc(1, NNS_G3dAnmObjCalcSizeRequired(animation, model));
        if (!animation_object)
            return false;
        NNS_G3dAnmObjInit(animation_object, animation, model, tex);
        NNS_G3dRenderObjAddAnmObj(GFL_G3DMdlGetEngineModel(model_object), animation_object);
        animation_frames = (u16)(NNS_G3dAnmObjGetNumFrame(animation_object) / FX32_ONE);
    }
    float scale = model->info.boxPosScale / 4096.0f;
    float radius = fmaxf(model->info.boxW, fmaxf(model->info.boxH, model->info.boxD)) * scale / 4096.0f;
    if (radius < 0.01f)
        radius = 10;
    VecFx32 target = { (fx32)((model->info.boxX + model->info.boxW * 0.5f) * scale),
                       (fx32)((model->info.boxY + model->info.boxH * 0.5f) * scale),
                       (fx32)((model->info.boxZ + model->info.boxD * 0.5f) * scale) };
    VecFx32 camera = { target.x + (fx32)(radius * 4096 * 2), target.y + (fx32)(radius * 4096 * 1.5f),
                       target.z + (fx32)(radius * 4096 * 3) };
    VecFx32 up = { 0, FX32_ONE, 0 };
    NNS_G3dGlbLookAt(&camera, &up, &target);
    fx32 extent = (fx32)(radius * 4096 * 0.75f);
    NNS_G3dGlbOrtho(extent, -extent, -extent * 16 / 9, extent * 16 / 9, FX32_ONE / 16, (fx32)(radius * 4096 * 10));
    NNS_G3dGlbLightVector(GX_LIGHTID_0, 0, -2896, -2896);
    NNS_G3dGlbLightColor(GX_LIGHTID_0, GX_RGB(31, 31, 31));
    SDL_Log("Original BW2 renderer: %u nodes, %u materials, %u shapes", model->info.numNode, model->info.numMat,
            model->info.numShp);
    return !PcGx.failed;
}

static void DrawDiagnostic(PcPixel *pixels, bool panel, bool pointer, float pointer_x, float pointer_y) {
    for (int y = 0; y < PC_CANVAS_HEIGHT; y++) {
        for (int x = 0; x < PC_CANVAS_WIDTH; x++) {
            PcPixel color = { 24, 32, 48, 255 };
            if (x % 24 == 0 || y % 24 == 0) {
                color = (PcPixel){ 42, 56, 72, 255 };
            }
            if (x == 0 || y == 0 || x == PC_CANVAS_WIDTH - 1 || y == PC_CANVAS_HEIGHT - 1) {
                color = (PcPixel){ 86, 202, 206, 255 };
            }
            // RGB patches make byte order mistakes visible without any game assets.
            if (y >= 12 && y < 28 && x >= 12 && x < 60) {
                color = (PcPixel){ x < 28 ? 255 : 0, x >= 28 && x < 44 ? 255 : 0, x >= 44 ? 255 : 0, 255 };
            }
            if (panel && x >= 264 && x < 372 && y >= 36 && y < 204) {
                color = (PcPixel){ 58, 74, 94, 255 };
            }
            if (pointer && abs(x - (int)pointer_x) <= 3 && abs(y - (int)pointer_y) <= 3) {
                color = (PcPixel){ 255, 210, 80, 255 };
            }
            pixels[y * PC_CANVAS_WIDTH + x] = color;
        }
    }
}

// Test aid: POKEBW2_TEST_FRAME_TIMES=TICK reports at the end how long the frames from that game tick on took to make
// and how far apart they started, counted in tenths of a millisecond, and what the renderer did for them.
enum { FRAME_TIME_STEPS = 1000 };
static unsigned frameWork[FRAME_TIME_STEPS], frameGaps[FRAME_TIME_STEPS];
// How many of those frames ran no tick of the game, one, or more
static unsigned frameTicks[3];
static void CountFrameTime(unsigned *steps, Uint64 nanoseconds) {
    steps[SDL_min(nanoseconds / 100000, FRAME_TIME_STEPS - 1)]++;
}
static void LogFrameTimes(const char *what, const unsigned *steps) {
    unsigned long count = 0, passed = 0;
    double sum = 0, median = 0, late = 0, later = 0, longest = 0;
    for (unsigned i = 0; i < FRAME_TIME_STEPS; i++) {
        count += steps[i];
        sum += steps[i] * (i + 0.5) / 10;
    }
    for (unsigned i = 0; i < FRAME_TIME_STEPS && count; i++) {
        if (!steps[i])
            continue;
        if (passed * 2 < count)
            median = i / 10.0;
        if (passed * 100 < count * 95)
            later = i / 10.0;
        if (passed * 100 < count * 99)
            late = i / 10.0;
        longest = i / 10.0;
        passed += steps[i];
    }
    if (count)
        SDL_Log("Test aid: %s: %lu frames, mean %.2f ms, median %.1f, 95th percentile %.1f, 99th percentile %.1f, "
                "longest %.1f",
                what, count, sum / count, median, later, late, longest);
}
// How long a picture stands on a display no faster than the game, a little more than its refresh, or 0 on a faster one.
// Pictures handed over as fast as such a display takes them, or faster, would queue up, and each one in the queue is a
// refresh more between a key and what it does.
static Uint64 PictureTime(SDL_Window *window) {
    const SDL_DisplayMode *mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
    if (!mode || mode->refresh_rate <= 0 || mode->refresh_rate > PC_GAME_HZ + 0.5f)
        return 0;
    return (Uint64)(SDL_NS_PER_SECOND * 1.0002 / mode->refresh_rate);
}
// Test aid: POKEBW2_TEST_SLOW_TICKS=MS logs every tick, and every frame handed to the GPU, that took longer than that: when
// it began, the process that was running, how the time splits, and what was read of the game's files. A capture of the
// screen waits for the GPU within the game's part of a tick; a hidden run waits for it at the end of every frame.
static Uint64 slowTick;
static void LogSlowTick(uint64_t tick, Uint64 began, Uint64 drawBegan, const PcFsStats *files) {
    const Uint64 now = SDL_GetTicksNS();
    if (!slowTick || now - began < slowTick)
        return;
    SDL_Log("Slow tick %llu at %.1f ms, %.1f ms: game %.1f, drawing %.1f; files opened %llu, reads %llu, %llu KB, %.1f ms; %s",
            (unsigned long long)tick, began / 1e6, (now - began) / 1e6, (drawBegan - began) / 1e6, (now - drawBegan) / 1e6,
            PcFsCounters.opens - files->opens, PcFsCounters.reads - files->reads, (PcFsCounters.bytes - files->bytes) / 1024,
            (PcFsCounters.nanoseconds - files->nanoseconds) / 1e6, PcBoot_ProcessName());
}
static void LogSlowFrame(uint64_t tick, Uint64 began, const PcGxVideoStats *before) {
    const Uint64 now = SDL_GetTicksNS();
    if (!slowTick || now - began < slowTick)
        return;
    const double build = (PcGxVideoCounters.buildNanoseconds - before->buildNanoseconds) / 1e6;
    SDL_Log("Slow frame after tick %llu at %.1f ms, %.1f ms: building %.1f, %.2f MB handed over, waiting for the GPU or the screen %.1f; %s",
            (unsigned long long)tick, began / 1e6, (now - began) / 1e6, build,
            (PcGxVideoCounters.uploadBytes - before->uploadBytes) / 1048576.0, (now - began) / 1e6 - build, PcBoot_ProcessName());
}
int main(int argc, char **argv) {
    launch_arguments = argv;
    unsigned long frame_limit = 0;
    bool resize_test = false;
    bool boot = false;
    PcBootEntry entry = PC_BOOT_MOVIES;
    const char *model_path = NULL, *texture_path = NULL, *screenshot_path = NULL;
    int model_entry = -1, texture_entry = -1;
    unsigned model_offset = 0;
    const char *animation_path = NULL;
    const char *sprite_archive = NULL;
    const char *data_root = NULL;
    char intro_path[4096];
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--help") == 0) {
            puts("BW2 PC native port (work in progress)\n"
                 "Usage: pokebw2-pc [--data-root EXTRACTED_FILES] [--frames N] [--screenshot FILE.bmp]\n"
                 "  --data-root DIR       Intro background, animation, and original greeting text\n"
                 "  --boot                Run the original boot process with --data-root\n"
                 "  --title               Start directly at the original title process\n"
                 "  --menu                Start directly at the original main menu\n"
                 "  --new-game            Start directly at the original new-game intro\n"
                 "  --intro-sprite NARC   Intro background and multi-cell animation\n"
                 "  --title-sprite       Exercise original title-screen OAM animation\n"
                 "  --model FILE         Original NSBMD file, or NARC with --model-entry N\n"
                 "  --model-offset N     Offset of the NSBMD inside its archive member\n"
                 "  --texture FILE       Original NSBTX file, or NARC with --texture-entry N\n"
                 "  --animation FILE     Original skeletal animation\n"
                 "Tab: toggle diagnostic panel; mouse: pointer mapping; Esc: back (quit in diagnostics).\n"
                 "--frames N exits after N presentations; --resize-test exercises the swapchain.");
            return EXIT_SUCCESS;
        }
        if (strcmp(argv[i], "--title-sprite") == 0) {
            hardware_sprites = true;
        } else if (strcmp(argv[i], "--menu") == 0) {
            boot = true;
            entry = PC_BOOT_MENU;
        } else if (strcmp(argv[i], "--new-game") == 0) {
            boot = true;
            entry = PC_BOOT_NEW_GAME;
        } else if (strcmp(argv[i], "--title") == 0) {
            boot = true;
            entry = PC_BOOT_TITLE;
        } else if (strcmp(argv[i], "--boot") == 0) {
            boot = true;
        } else if (strcmp(argv[i], "--data-root") == 0 && i + 1 < argc) {
            data_root = argv[++i];
        } else if (strcmp(argv[i], "--intro-sprite") == 0 && i + 1 < argc) {
            sprite_archive = argv[++i];
        } else if (strcmp(argv[i], "--animation") == 0 && i + 1 < argc) {
            animation_path = argv[++i];
        } else if (strcmp(argv[i], "--model-offset") == 0 && i + 1 < argc) {
            char *end;
            unsigned long offset = strtoul(argv[++i], &end, 0);
            if (*end || end == argv[i] || offset > UINT32_MAX)
                return EXIT_FAILURE;
            model_offset = (unsigned)offset;
        } else if ((strcmp(argv[i], "--model-entry") == 0 || strcmp(argv[i], "--texture-entry") == 0) && i + 1 < argc) {
            bool is_model = strcmp(argv[i++], "--model-entry") == 0;
            char *end;
            long entry = strtol(argv[i], &end, 10);
            if (*end || end == argv[i] || entry < 0 || entry > 65535)
                return EXIT_FAILURE;
            if (is_model)
                model_entry = (int)entry;
            else
                texture_entry = (int)entry;
        } else if (strcmp(argv[i], "--model") == 0 && i + 1 < argc) {
            model_path = argv[++i];
        } else if (strcmp(argv[i], "--texture") == 0 && i + 1 < argc) {
            texture_path = argv[++i];
        } else if (strcmp(argv[i], "--screenshot") == 0 && i + 1 < argc) {
            screenshot_path = argv[++i];
        } else if (strcmp(argv[i], "--resize-test") == 0) {
            resize_test = true;
        } else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc) {
            char *end;
            const char *value = argv[++i];
            errno = 0;
            frame_limit = strtoul(value, &end, 10);
            if (value[0] < '0' || value[0] > '9' || *end || errno || frame_limit == 0 || frame_limit > 1000000) {
                fputs("--frames requires an integer from 1 to 1000000\n", stderr);
                return EXIT_FAILURE;
            }
        } else {
            fprintf(stderr, "Unknown or incomplete argument: %s\n", argv[i]);
            return EXIT_FAILURE;
        }
    }

    if ((animation_path || texture_path || model_entry >= 0 || model_offset) && !model_path) {
        fputs("Model options require --model\n", stderr);
        return EXIT_FAILURE;
    }
    if (texture_entry >= 0 && !texture_path) {
        fputs("--texture-entry requires --texture\n", stderr);
        return EXIT_FAILURE;
    }

    if (boot && (!data_root || model_path || sprite_archive || hardware_sprites)) {
        fputs("--boot requires --data-root and cannot be combined with resource previews\n", stderr);
        return EXIT_FAILURE;
    }
    if (boot)
        PcLog_Open();
    if (data_root && !sprite_archive && !boot) {
        if (SDL_snprintf(intro_path, sizeof(intro_path), "%s/%s", data_root,
                         hardware_sprites ? "a/0/2/6" : "a/1/6/8") >= (int)sizeof(intro_path))
            return EXIT_FAILURE;
        sprite_archive = intro_path;
    }
    // Closing the window is one request, which the game may ask about; without this SDL follows it with a second,
    // to quit, which would answer the question before it was seen.
    SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
    // What takes long and needs no window is begun first, beside the opening of the window and the device
    PcDexSkin_Prepare();
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        fprintf(stderr, "SDL initialization: %s\n", SDL_GetError());
        return EXIT_FAILURE;
    }
    if (boot) {
        // The host's settings are in force from the first frame, whichever save is opened later.
        char path[1024];
        PcSettings_OpenHostFile(PcSave_HostFilePath(path, sizeof(path)) ? path : NULL);
    }
    PcVideo video;
    if (!PcVideo_Init(&video)) {
        fprintf(stderr, "Vulkan initialization: %s\n", SDL_GetError());
        PcVideo_Destroy(&video);
        SDL_Quit();
        return EXIT_FAILURE;
    }
    PcLog_Machine(video.device);
    SDL_Log("BW2 PC: backend=%s; one %dx%d canvas", SDL_GetGPUDeviceDriver(video.device), PC_CANVAS_WIDTH,
            PC_CANVAS_HEIGHT);
    int result = EXIT_FAILURE;
    PcPixel *pixels = NULL;
    bool restart = false, screenshot_wanted = false;
    const char *restart_entry = "--menu";
    Uint64 stats_since = 0, stats_work = 0;
    unsigned stats_frames = 0;
    char restore_save[1024] = "";
    unsigned restore_number = 0;
    if (boot && (!PcBoot_Start(data_root, entry) || !PcGxVideo_Init(&video))) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Boot initialization: %s", SDL_GetError());
        goto cleanup;
    }
    if (!model_path && sprite_archive) {
        GFL_G3DSysCreate(TRUE, 4, FALSE, 6, 0, HEAPID_SYSTEM, NULL);
        model_system_loaded = true;
    }
    if (model_path && (!LoadModel(model_path, model_entry, model_offset, texture_path, texture_entry, animation_path) ||
                       !PcGxVideo_Init(&video))) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Renderer initialization: %s", SDL_GetError());
        goto cleanup;
    }
    if (sprite_archive &&
        (!LoadSprite(sprite_archive) || (data_root && !hardware_sprites && !LoadIntroText(data_root)) ||
         (!model_path && !PcGxVideo_Init(&video)))) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Sprite initialization: %s", SDL_GetError());
        goto cleanup;
    }
    pixels = SDL_malloc(PC_CANVAS_WIDTH * PC_CANVAS_HEIGHT * sizeof(*pixels));
    if (!pixels) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Unable to allocate diagnostic canvas");
        goto cleanup;
    }
    if (boot && !PcSettings_ApplyVideo(&video, PcSettings_Get()))
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Saved display settings: %s", SDL_GetError());
    bool running = true;
    bool panel = false;
    const char *frame_times_env = SDL_getenv("POKEBW2_TEST_FRAME_TIMES");
    uint64_t frame_times_from = frame_times_env ? SDL_strtoull(frame_times_env, NULL, 10) : UINT64_MAX;
    Uint64 previousStart = 0;
    const char *slow_env = SDL_getenv("POKEBW2_TEST_SLOW_TICKS");
    slowTick = slow_env ? (Uint64)(SDL_atof(slow_env) * SDL_NS_PER_MS) : 0;
    const char *turbo_env = SDL_getenv("POKEBW2_TEST_TURBO");
    unsigned test_turbo = turbo_env ? (unsigned)SDL_strtoul(turbo_env, NULL, 10) : 0;
    uint64_t test_shot_last = 0;
    char test_shot_prefix[900] = "";
    unsigned long test_shot_every = 0;
    const char *shots_env = SDL_getenv("POKEBW2_TEST_SHOTS");
    const char *shots_colon = shots_env ? SDL_strrchr(shots_env, ':') : NULL;
    if (shots_colon && (size_t)(shots_colon - shots_env) < sizeof(test_shot_prefix)) {
        SDL_memcpy(test_shot_prefix, shots_env, (size_t)(shots_colon - shots_env));
        test_shot_every = SDL_strtoul(shots_colon + 1, NULL, 10);
    }
    // POKEBW2_TEST_SHOTS_FROM=TICK holds the periodic screenshots back until that game tick.
    const char *shots_from = SDL_getenv("POKEBW2_TEST_SHOTS_FROM");
    if (shots_from && test_shot_every)
        test_shot_last = SDL_strtoull(shots_from, NULL, 10) / test_shot_every;
    unsigned long frames = 0;
    uint64_t game_frames = 0;
    PcGameClock game_clock;
    PcGameClock_Init(&game_clock, SDL_GetTicksNS());
    result = EXIT_SUCCESS;
    Uint64 deadline = SDL_GetTicks() + 10000;
    // The picture changes only with a tick of the game; between two it is drawn again only where the window asks for it
    bool stale = true;
    Uint64 pictureTime = 0, nextPicture = 0;
    while (running && (frame_limit == 0 || frames < frame_limit)) {
        Uint64 frameStart = SDL_GetTicksNS();
        bool frame_times = game_frames >= frame_times_from;
        if (frame_times && !previousStart)
            SDL_zero(PcGxVideoCounters);
        if (frame_times && previousStart)
            CountFrameTime(frameGaps, frameStart - previousStart);
        previousStart = frame_times ? frameStart : 0;
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            stale = stale || (event.type >= SDL_EVENT_WINDOW_FIRST && event.type <= SDL_EVENT_WINDOW_LAST) ||
                    (event.type >= SDL_EVENT_DISPLAY_FIRST && event.type <= SDL_EVENT_DISPLAY_LAST);
            PcSettings_InputEvent(&event);
            if (event.type == SDL_EVENT_QUIT || event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
                // With a game in progress the player is asked first, if the settings say so; asked again, it closes
                // Scripted runs have no one to answer, and are stopped by a signal
                bool scripted = test_turbo || SDL_getenv("POKEBW2_TEST_OFFSCREEN");
                // A save being written is never cut short: the request is dropped, and can be made again after
                if (boot && PcSaveUi_IsActive() && !scripted)
                    continue;
                if (boot && PcBoot_InGame() && PcSettings_Get()->quitConfirm && !PcOverlayUi_Leaving() && !scripted) {
                    PcOverlayUi_AskLeave();
                    // The question has to be seen before closing again can be its answer
                    if (SDL_GetWindowFlags(video.window) & SDL_WINDOW_MINIMIZED)
                        SDL_RestoreWindow(video.window);
                    SDL_RaiseWindow(video.window);
                    continue;
                }
                running = false;
                break;
            }
            if (boot && PcSettings_LeavePressed(&event) && PcBoot_InGame() && !PcSaveUi_IsActive() &&
                !PcSettingsUi_BindingPad()) {
                PcOverlayUi_AskLeave();
                continue;
            }
            // The host's own keys, which no game button can be bound over: the field's bar, the frame rate, leaving,
            // and a screenshot
            if (boot && event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat && !PcSettings_Key(event.key.scancode)) {
                SDL_Scancode key = event.key.scancode;
                if (key == SDL_SCANCODE_F2)
                    PcOverlayUi_ToggleBar();
                else if (key == SDL_SCANCODE_F3)
                    PcOverlayUi_ToggleFrameStats();
                else if (key == SDL_SCANCODE_F10 && PcBoot_InGame() && !PcSaveUi_IsActive())
                    PcOverlayUi_AskLeave();
                else if (key == SDL_SCANCODE_F12)
                    screenshot_wanted = true;
                if (key == SDL_SCANCODE_F2 || key == SDL_SCANCODE_F3 || key == SDL_SCANCODE_F10 ||
                    key == SDL_SCANCODE_F12)
                    continue;
            }
            // The question before leaving is over everything: no screen under it sees a key, a click or typed text
            PcUi_PointerMoved(&video, &event);
            if (boot && PcOverlayUi_Leaving()) {
                PcOverlayUi_HandleEvent(&video, &event);
                continue;
            }
            if (PcBattleUi_HandleEvent(&video, &event) || PcXtransceiverUi_HandleEvent(&video, &event) ||
                PcNamingUi_HandleEvent(&video, &event) || PcOverlayUi_HandleEvent(&video, &event) ||
                (boot && PcStartUi_HandleEvent(&video, &event)) || (boot && PcBoxUi_HandleEvent(&video, &event)) ||
                PcMenuUi_HandleEvent(&video, &event) ||
                PcPartyUi_HandleEvent(&video, &event) || PcDexUi_HandleEvent(&video, &event) ||
                (boot && PcBoot_HandleEvent(&event)))
                continue;
            if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
                if (event.key.scancode == SDL_SCANCODE_ESCAPE && !boot) {
                    running = false;
                } else if (event.key.scancode == SDL_SCANCODE_TAB) {
                    panel = !panel;
                }
            }
        }
        if (boot && PcStartUi_ExitRequested())
            running = false;
        if (boot && PcStartUi_RestartRequested(restore_save, &restore_number)) {
            running = false;
            restart = true;
        }
        if (boot) {
            PcHostAnswer answer = PcOverlayUi_TakeAnswer();
            if (answer != PC_HOST_STAY)
                running = false;
            if (answer == PC_HOST_TITLE) {
                restart = true;
                restart_entry = "--title";
            }
        }
        if (!running) {
            break;
        }
        float mouse_x, mouse_y, canvas_x = 0, canvas_y = 0;
        SDL_GetMouseState(&mouse_x, &mouse_y);
        bool pointer = SDL_GetMouseFocus() == video.window && SDL_GetKeyboardFocus() == video.window &&
                       PcVideo_MapPointer(&video, mouse_x, mouse_y, &canvas_x, &canvas_y);
        if (!boot && !model_path && !sprite_archive)
            DrawDiagnostic(pixels, panel, pointer, canvas_x, canvas_y);
        bool presented = false;
        unsigned updates = PcGameClock_Advance(&game_clock, SDL_GetTicksNS());
        // Holding Space runs the game at the speed the settings give, twice as fast by default, or at twice that
        // with Left Shift, unless Space is a game key.
        const bool *held = SDL_GetKeyboardState(NULL);
        const PcSettings *host = PcSettings_Get();
        unsigned speed = boot && held[SDL_SCANCODE_SPACE] && !PcSettings_Key(SDL_SCANCODE_SPACE) && !PcStartUi_Naming()
                             ? host->fastForward * (held[SDL_SCANCODE_LSHIFT] ? 2u : 1u)
                             : 1;
        PcAudio_SetSpeed(speed);
        updates *= speed;
        // Out of focus the game falls silent or stands still, as the settings ask. Scripted runs have no focus.
        bool unfocused = boot && !test_turbo && !SDL_getenv("POKEBW2_TEST_OFFSCREEN") &&
                         !(SDL_GetWindowFlags(video.window) & SDL_WINDOW_INPUT_FOCUS);
        if (boot)
            PcAudio_SetMuted(unfocused && (host->muteUnfocused || host->pauseUnfocused));
        // The question before leaving is asked and answered even so
        if (unfocused && host->pauseUnfocused && !PcOverlayUi_Leaving())
            updates = 0;
        if (frame_times)
            frameTicks[SDL_min(updates, 2u)]++;
        // Test aid: POKEBW2_TEST_TURBO=N runs N game ticks per presented frame, as fast as the host presents.
        if (test_turbo)
            updates = test_turbo;
        if (SDL_getenv("POKEBW2_TEST_MINIMIZE") && (SDL_GetWindowFlags(video.window) & SDL_WINDOW_MINIMIZED)) {
            static Uint64 seenMinimized;
            if (!seenMinimized)
                seenMinimized = SDL_GetTicks();
            if (SDL_GetTicks() - seenMinimized > 6000) {
                SDL_RestoreWindow(video.window);
                SDL_Log("Test aid: restored after six seconds minimised");
            }
        }
        // The space this frame is drawn in and its pointer is read in: the size of what will be drawn into
        Uint32 targetWidth, targetHeight;
        PcGxVideo_TargetSize(&video, &targetWidth, &targetHeight);
        PcUiSpace_Set(PcSettings_Space(targetWidth, targetHeight));
        for (unsigned update = 0; update < updates; update++) {
            PcGx_BeginFrame();
            PcUiSpace_Anchor(PC_UI_ANCHOR_FRAME);
            PcUi_Origin(0, 0);
            if (boot) {
                const PcFsStats files = PcFsCounters;
                const Uint64 tickBegan = SDL_GetTicksNS();
                PcBoot_Update();
                const Uint64 drawBegan = SDL_GetTicksNS();
                PcBoot_Draw();
                PcUi_EndFrame();
                PcGxVideoCounters.ticks++;
                PcGxVideoCounters.tickNanoseconds += drawBegan - tickBegan;
                PcGxVideoCounters.drawNanoseconds += SDL_GetTicksNS() - drawBegan;
                LogSlowTick(game_frames + 1, tickBegan, drawBegan, &files);
            }
            if (model_path) {
                if (animation_object && animation_frames)
                    animation_object->frame = (fx32)((game_frames % animation_frames) * FX32_ONE);
                NNS_G3dGlbFlush();
                NNS_G3dDraw(GFL_G3DMdlGetEngineModel(model_object));
                NNS_G3dGeFlushBuffer();
            }
            if (sprite_archive) {
                PcGx_DrawBackgrounds(0);
                DrawSprite();
            }
            game_frames++;
        }
        if (stale)
            pictureTime = PictureTime(video.window);
        /* Original draw callbacks also advance game state: between ticks their latest snapshot is presented. */
        stale = stale || updates;
        const PcGxVideoStats rendered = PcGxVideoCounters;
        const Uint64 presentBegan = SDL_GetTicksNS();
        if (stale && !((boot || model_path || sprite_archive) ? PcGxVideo_Present(&video, &presented)
                                                     : PcVideo_Present(&video, pixels, &presented))) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Present failed: %s", SDL_GetError());
            result = EXIT_FAILURE;
            break;
        }
        LogSlowFrame(game_frames, presentBegan, &rendered);
        if (presented) {
            stale = false;
            if (!frames)
                SDL_Log("First picture after %.0f ms", SDL_GetTicksNS() / 1e6);
            frames++;
            // The frame rate over the last half second, and how long a frame took to make
            stats_frames++;
            stats_work += SDL_GetTicksNS() - frameStart;
            if (frameStart - stats_since >= SDL_NS_PER_SECOND / 2) {
                if (stats_since)
                    PcOverlayUi_SetFrameStats(stats_frames * (float)SDL_NS_PER_SECOND / (frameStart - stats_since),
                                              stats_work / 1000000.0f / stats_frames);
                stats_since = frameStart;
                stats_frames = 0;
                stats_work = 0;
            }
            if (screenshot_wanted) {
                char shot[1024];
                screenshot_wanted = false;
                if (PcSave_ScreenshotPath(shot, sizeof(shot)) && PcGxVideo_Screenshot(&video, shot))
                    SDL_Log("Screenshot saved to %s", shot);
                else
                    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Screenshot: %s", SDL_GetError());
            }
            // Test aid: POKEBW2_TEST_SHOTS=PREFIX:N saves PREFIX<tick>.bmp every N game ticks. With
            // POKEBW2_TEST_SHOTS_LEVEL_UP set, only while a battle's level-up panel is up.
            if (test_shot_every && game_frames / test_shot_every > test_shot_last &&
                (!SDL_getenv("POKEBW2_TEST_SHOTS_LEVEL_UP") || PcBattleUi_LevelUpShown())) {
                char shot[1024];
                test_shot_last = game_frames / test_shot_every;
                SDL_Log("Test aid: shot at tick %llu", (unsigned long long)game_frames);
                SDL_snprintf(shot, sizeof(shot), "%s%06llu.bmp", test_shot_prefix, (unsigned long long)game_frames);
                PcGxVideo_Screenshot(&video, shot);
            }
            deadline = SDL_GetTicks() + 10000;
            // Test aid: POKEBW2_TEST_FULLSCREEN=TICK goes to a borderless full screen at that game tick and back to
            // the window 180 ticks later, and says what size is drawn into after each
            static int fullscreenStage;
            const char *fullscreenAt = SDL_getenv("POKEBW2_TEST_FULLSCREEN");
            if (fullscreenAt && fullscreenStage < 2 &&
                game_frames >= SDL_strtoull(fullscreenAt, NULL, 10) + (fullscreenStage ? 180u : 0u)) {
                bool okay = SDL_SetWindowFullscreen(video.window, fullscreenStage == 0) && SDL_SyncWindow(video.window);
                Uint32 drawnWidth, drawnHeight;
                PcGxVideo_TargetSize(&video, &drawnWidth, &drawnHeight);
                SDL_Log("Test aid: %s %s; drawing into %u x %u", fullscreenStage ? "back to the window" : "full screen",
                        okay ? "done" : SDL_GetError(), (unsigned)drawnWidth, (unsigned)drawnHeight);
                fullscreenStage++;
            }
            // Test aid: POKEBW2_TEST_MINIMIZE=TICK minimises the window at that game tick and restores it six seconds
            // later, by the clock, to see what the host does with nothing to draw into
            static Uint64 minimizedAt;
            const char *minimizeAt = SDL_getenv("POKEBW2_TEST_MINIMIZE");
            if (minimizeAt && !minimizedAt && game_frames >= SDL_strtoull(minimizeAt, NULL, 10)) {
                minimizedAt = SDL_GetTicks();
                SDL_Log("Test aid: minimised: %s", SDL_MinimizeWindow(video.window) ? "done" : SDL_GetError());
            }
            if (resize_test && (frames == 3 || frames == 6)) {
                if (!SDL_SetWindowSize(video.window, frames == 3 ? 640 : 960, frames == 3 ? 640 : 540) ||
                    !SDL_SyncWindow(video.window)) {
                    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Resize failed: %s", SDL_GetError());
                    result = EXIT_FAILURE;
                    break;
                }
                panel = !panel;
            }
        } else if (frame_limit && SDL_GetTicks() >= deadline) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "No presentation for ten seconds");
            result = EXIT_FAILURE;
            break;
        }
        if (frame_times)
            CountFrameTime(frameWork, SDL_GetTicksNS() - frameStart);
        // Test runs present at no more than 60 frames a second, so they load the machine like normal play.
        if (test_turbo) {
            Uint64 target = frameStart + SDL_NS_PER_SECOND / 60, now = SDL_GetTicksNS();
            if (target > now)
                SDL_DelayPrecise(target - now);
        } else {
            const Uint64 now = SDL_GetTicksNS(), due = SDL_max(PcGameClock_Due(&game_clock), nextPicture);
            if (due > now)
                SDL_DelayPrecise(due - now);
            nextPicture = pictureTime ? SDL_max(nextPicture + pictureTime, SDL_GetTicksNS()) : 0;
        }
    }
    if (frame_limit && frames != frame_limit) {
        result = EXIT_FAILURE;
    }
    SDL_Log("Presented %lu frames; simulated %llu ticks", frames, (unsigned long long)game_frames);
    if (slowTick)
        SDL_Log("Test aid: files opened %llu, reads %llu, %llu KB, %.1f ms in all", PcFsCounters.opens, PcFsCounters.reads,
                PcFsCounters.bytes / 1024, PcFsCounters.nanoseconds / 1e6);
    LogFrameTimes("time to make a frame", frameWork);
    LogFrameTimes("time between frames", frameGaps);
    if (frame_times_env && PcGxVideoCounters.frames) {
        SDL_Log("Test aid: by the clock %u frames had no tick of the game, %u one, %u more", frameTicks[0], frameTicks[1], frameTicks[2]);
        const double n = (double)PcGxVideoCounters.frames;
        SDL_Log("Test aid: renderer over %llu frames: %.2f ms to build a frame, %.1f passes, %.1f draws, %.0f vertices, %.2f MB handed over a frame; "
                "%llu uploads of the port's textures; a tick %.2f ms of game and %.2f ms of the port's drawing",
                (unsigned long long)PcGxVideoCounters.frames, PcGxVideoCounters.buildNanoseconds / n / 1e6, PcGxVideoCounters.passes / n,
                PcGxVideoCounters.draws / n, PcGxVideoCounters.vertices / n, PcGxVideoCounters.uploadBytes / n / 1048576.0,
                (unsigned long long)PcGxVideoCounters.uiUploads,
                PcGxVideoCounters.ticks ? PcGxVideoCounters.tickNanoseconds / (double)PcGxVideoCounters.ticks / 1e6 : 0,
                PcGxVideoCounters.ticks ? PcGxVideoCounters.drawNanoseconds / (double)PcGxVideoCounters.ticks / 1e6 : 0);
    }
    if (boot || model_path || sprite_archive) {
        SDL_Log("Original geometry output: %u vertices", PcGx.vertex_count);
        if (screenshot_path && !PcGxVideo_Screenshot(&video, screenshot_path))
            result = EXIT_FAILURE;
    }
cleanup:
    PcSettings_CloseInput();
    if (boot)
        PcBoot_Stop();
    PcUi_Shutdown();
    PcDialogueText_Reset();
    if (boot || model_path || sprite_archive)
        PcGxVideo_Destroy(&video);
    GFL_HeapFree(model_file);
    GFL_HeapFree(texture_file);
    SDL_free(animation_object);
    SDL_free(animation_file);
    GFL_G3DMdlFree(model_object);
    if (model_texture_uploaded)
        GFL_G3DResFreeTexData(texture_resource ? texture_resource : model_resource);
    GFL_G3DResFree(texture_resource);
    GFL_G3DResFree(model_resource);
    if (sprite_texture_key)
        NNS_GfdFreeTexVram(sprite_texture_key);
    if (sprite_palette_key)
        NNS_GfdFreePlttVram(sprite_palette_key);
    if (model_system_loaded)
        GFL_G3DSysFree();
    for (unsigned i = 0; i < SDL_arraysize(sprite_files); i++)
        GFL_HeapFree(sprite_files[i]);
    SDL_free(sprite_work);
    if (text_loaded)
        GFL_BitmapFree(g_TextRendererTempBitmap);
    if (background_loaded)
        GFL_BGSysFree();
    SDL_free(pixels);
    PcVideo_Destroy(&video);
    PcFs_Shutdown();
    PcHeap_Shutdown();
    if (restart) {
        // A copy of the save goes back only now, with the save closed, and the game starts again at its menu
        if (restore_number && !PcCard_RestoreBackup(restore_save, restore_number, &save_block_data)) {
            // The player is told before the game starts again on the save as it was
            char text[1400];
            SDL_snprintf(text, sizeof(text), "Copy %u could not be put back:\n%s\n\nThe save is as it was.", restore_number,
                         SDL_GetError());
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Putting back copy %u of %s: %s", restore_number, restore_save,
                         SDL_GetError());
            if (!test_turbo && !SDL_getenv("POKEBW2_TEST_OFFSCREEN"))
                SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Save Data", text, NULL);
        }
        const char **arguments = SDL_calloc((size_t)argc + 1, sizeof(*arguments));
        for (int i = 0; arguments && i < argc; i++) {
            bool entry = !strcmp(argv[i], "--boot") || !strcmp(argv[i], "--title") || !strcmp(argv[i], "--new-game");
            arguments[i] = entry || !strcmp(argv[i], "--menu") ? restart_entry : argv[i];
        }
        SDL_Process *process = arguments ? SDL_CreateProcess(arguments, false) : NULL;
        if (!process)
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Starting the game again: %s", SDL_GetError());
        else
            SDL_DestroyProcess(process);
        SDL_free(arguments);
    }
    PcLog_Close();
    SDL_Quit();
    return result;
}
