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
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// ---- Starting the program again

static char **launchArguments;

static bool StartProcess(const char *const *arguments) {
    SDL_Process *process = SDL_CreateProcess(arguments, false);
    if (!process)
        return false;
    SDL_DestroyProcess(process);
    return true;
}

void OS_ResetSystem(u32 parameter) {
    (void)parameter;
    if (!StartProcess((const char *const *)launchArguments)) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Restarting game: %s", SDL_GetError());
        exit(EXIT_FAILURE);
    }
    exit(EXIT_SUCCESS);
}

// ---- The command line

typedef struct {
    bool boot, resizeTest, hardwareSprites;
    PcBootEntry entry;
    const char *dataRoot, *spriteArchive, *model, *texture, *animation, *screenshot;
    // The entries are -1 and the frame limit 0 when not given
    long long frames, modelOffset, modelEntry, textureEntry;
    char introPath[4096];
} Options;

static const char helpText[] =
    "BW2 PC native port (work in progress)\n"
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
    "--frames N exits after N presentations; --resize-test exercises the swapchain.";

typedef enum { OPTION_SWITCH, OPTION_ENTRY_POINT, OPTION_TEXT, OPTION_NUMBER } OptionKind;

typedef struct {
    const char *name;
    OptionKind kind;
    // Where in Options the switch, text or number goes
    size_t field;
    PcBootEntry entry;
    // A number's base and bounds, and what is said of one outside them
    int base;
    long long least, most;
    const char *refusal;
} Option;

#define FIELD(member) offsetof(Options, member)
static const Option optionTable[] = {
    { .name = "--boot", .kind = OPTION_SWITCH, .field = FIELD(boot) },
    { .name = "--title", .kind = OPTION_ENTRY_POINT, .field = FIELD(boot), .entry = PC_BOOT_TITLE },
    { .name = "--menu", .kind = OPTION_ENTRY_POINT, .field = FIELD(boot), .entry = PC_BOOT_MENU },
    { .name = "--new-game", .kind = OPTION_ENTRY_POINT, .field = FIELD(boot), .entry = PC_BOOT_NEW_GAME },
    { .name = "--resize-test", .kind = OPTION_SWITCH, .field = FIELD(resizeTest) },
    { .name = "--title-sprite", .kind = OPTION_SWITCH, .field = FIELD(hardwareSprites) },
    { .name = "--data-root", .kind = OPTION_TEXT, .field = FIELD(dataRoot) },
    { .name = "--intro-sprite", .kind = OPTION_TEXT, .field = FIELD(spriteArchive) },
    { .name = "--model", .kind = OPTION_TEXT, .field = FIELD(model) },
    { .name = "--texture", .kind = OPTION_TEXT, .field = FIELD(texture) },
    { .name = "--animation", .kind = OPTION_TEXT, .field = FIELD(animation) },
    { .name = "--screenshot", .kind = OPTION_TEXT, .field = FIELD(screenshot) },
    { .name = "--model-offset", .kind = OPTION_NUMBER, .field = FIELD(modelOffset), .most = UINT32_MAX },
    { .name = "--model-entry", .kind = OPTION_NUMBER, .field = FIELD(modelEntry), .base = 10, .most = 65535 },
    { .name = "--texture-entry", .kind = OPTION_NUMBER, .field = FIELD(textureEntry), .base = 10, .most = 65535 },
    { .name = "--frames", .kind = OPTION_NUMBER, .field = FIELD(frames), .base = 10, .least = 1, .most = 1000000,
      .refusal = "--frames requires an integer from 1 to 1000000\n" },
};
#undef FIELD

static bool ReadNumber(const Option *option, const char *text, long long *number) {
    char *end;
    errno = 0;
    *number = strtoll(text, &end, option->base);
    // A frame count is written plainly, without the spaces or sign that the others let pass
    const bool plain = !option->refusal || (text[0] >= '0' && text[0] <= '9');
    return plain && end != text && !*end && !errno && *number >= option->least && *number <= option->most;
}

// One argument, and its value if it takes one; false when the program is to end with a failure
static bool ReadOption(Options *options, int argc, char **argv, int *index) {
    const Option *option = NULL;
    for (size_t i = 0; i < SDL_arraysize(optionTable) && !option; i++)
        if (strcmp(argv[*index], optionTable[i].name) == 0)
            option = &optionTable[i];
    const bool valued = option && (option->kind == OPTION_TEXT || option->kind == OPTION_NUMBER);
    if (!option || (valued && *index + 1 >= argc)) {
        fprintf(stderr, "Unknown or incomplete argument: %s\n", argv[*index]);
        return false;
    }
    void *field = (char *)options + option->field;
    if (option->kind == OPTION_SWITCH) {
        *(bool *)field = true;
    } else if (option->kind == OPTION_ENTRY_POINT) {
        options->boot = true;
        options->entry = option->entry;
    } else if (option->kind == OPTION_TEXT) {
        *(const char **)field = argv[++*index];
    } else if (!ReadNumber(option, argv[++*index], field)) {
        if (option->refusal)
            fputs(option->refusal, stderr);
        return false;
    }
    return true;
}

// What the options together may not ask for, or NULL
static const char *Refusal(const Options *o) {
    if ((o->animation || o->texture || o->modelEntry >= 0 || o->modelOffset) && !o->model)
        return "Model options require --model\n";
    if (o->textureEntry >= 0 && !o->texture)
        return "--texture-entry requires --texture\n";
    if (o->boot && (!o->dataRoot || o->model || o->spriteArchive || o->hardwareSprites))
        return "--boot requires --data-root and cannot be combined with resource previews\n";
    return NULL;
}

// False when there is nothing to run, with the exit code
static bool ReadOptions(int argc, char **argv, Options *options, int *status) {
    *options = (Options){ .entry = PC_BOOT_MOVIES, .modelEntry = -1, .textureEntry = -1 };
    *status = EXIT_FAILURE;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--help") == 0) {
            puts(helpText);
            *status = EXIT_SUCCESS;
            return false;
        }
        if (!ReadOption(options, argc, argv, &i))
            return false;
    }
    const char *refusal = Refusal(options);
    if (refusal) {
        fputs(refusal, stderr);
        return false;
    }
    // Extracted files without a preview of their own show the intro's sprite, or the title's
    if (options->dataRoot && !options->spriteArchive && !options->boot) {
        if (SDL_snprintf(options->introPath, sizeof(options->introPath), "%s/%s", options->dataRoot,
                         options->hardwareSprites ? "a/0/2/6" : "a/1/6/8") >= (int)sizeof(options->introPath))
            return false;
        options->spriteArchive = options->introPath;
    }
    return true;
}

// ---- Diagnostic viewers, which only CTest starts

static bool g3dStarted;

static void StartG3D(void) {
    GFL_G3DSysCreate(TRUE, 4, FALSE, 6, 0, HEAPID_SYSTEM, NULL);
    g3dStarted = true;
}

// A whole file, or one member of an archive, unpacked if it is compressed
static void *LoadResource(const char *path, int entry, size_t *size) {
    void *data;
    if (entry < 0) {
        data = SDL_LoadFile(path, size);
    } else {
        const char *paths[] = { path };
        GFL_ArcSysInit(paths, 1);
        *size = GFL_ArcSysGetDataLength(0, (u32)entry);
        data = GFL_ArcSysReadHeapNew(0, (u32)entry, HEAPID_SYSTEM);
        GFL_ArcSysInit(NULL, 0);
    }
    if (!data || *size < 4 || (*(u8 *)data != 0x10 && *(u8 *)data != 0x11))
        return data;
    *size = MI_GetUncompressedSize(data);
    void *decoded = SDL_malloc(*size);
    if (decoded)
        MI_UncompressLZ8(data, decoded);
    GFL_HeapFree(data);
    return decoded;
}

static struct {
    // The files stay ours until a resource takes them over
    void *modelFile, *textureFile, *animationFile;
    G3DResource *model, *texture;
    G3DModel *object;
    NNSG3dAnmObj *animation;
    u16 animationFrames;
    bool textureUploaded;
} modelView;

static G3DResource *ModelTextureResource(void) {
    return modelView.texture ? modelView.texture : modelView.model;
}

static G3DResource *MakeResource(void **file) {
    G3DResource *resource = GFL_HeapAllocate(HEAPID_SYSTEM, GFL_G3DResGetAllocSize(), FALSE, __FILE__, __LINE__);
    GFL_G3DResSetup(resource, *file);
    *file = NULL;
    return resource;
}

// The model's file with the model at its start
static bool ReadModelFile(const Options *o) {
    size_t size;
    modelView.modelFile = LoadResource(o->model, (int)o->modelEntry, &size);
    if (!modelView.modelFile)
        return false;
    const size_t offset = (size_t)o->modelOffset;
    if (offset > size || offset % 4)
        return SDL_SetError("Invalid model resource offset");
    size -= offset;
    /* Embedded models must own an allocation base when GFL releases their resource. */
    if (offset)
        SDL_memmove(modelView.modelFile, (const u8 *)modelView.modelFile + offset, size);
    const NNSG3dResFileHeader *header = modelView.modelFile;
    if (size < sizeof(*header) || header->signature != NNS_G3D_SIGNATURE_BMD0 || header->fileSize > size ||
        header->byteOrder != 0xfeff || header->dataBlocks < 1 || header->dataBlocks > 2)
        return SDL_SetError("Unsupported or incomplete BMD resource: %s", o->model);
    return true;
}

static bool ReadTextureFile(const Options *o, NNSG3dResTex **textures) {
    size_t size;
    modelView.textureFile = LoadResource(o->texture, (int)o->textureEntry, &size);
    if (!modelView.textureFile)
        return false;
    const NNSG3dResFileHeader *header = modelView.textureFile;
    if (size < sizeof(*header) || header->signature != NNS_G3D_SIGNATURE_BTX0 || header->fileSize != size)
        return SDL_SetError("Unsupported or incomplete BTX resource");
    *textures = NNS_G3dGetTex(header);
    return true;
}

static bool CreateModel(NNSG3dResMdl *model, NNSG3dResTex *textures) {
    StartG3D();
    modelView.model = MakeResource(&modelView.modelFile);
    if (modelView.textureFile)
        modelView.texture = MakeResource(&modelView.textureFile);
    if (textures) {
        modelView.textureUploaded = GFL_G3DResUploadTexData(ModelTextureResource());
        if (!modelView.textureUploaded)
            return SDL_SetError("Model texture allocation failed");
        if (!NNS_G3dBindMdlTex(model, textures) || !NNS_G3dBindMdlPltt(model, textures))
            return SDL_SetError("Model texture binding failed");
    }
    modelView.object = GFL_G3DMdlCreate(modelView.model, 0, textures ? ModelTextureResource() : NULL);
    return true;
}

static bool LoadAnimation(const char *path, NNSG3dResMdl *model, NNSG3dResTex *textures) {
    size_t size;
    modelView.animationFile = SDL_LoadFile(path, &size);
    if (!modelView.animationFile || size < sizeof(NNSG3dResFileHeader))
        return SDL_SetError("Unable to load animation");
    void *animation = NNS_G3dGetAnmByIdx(modelView.animationFile, 0);
    if (!animation)
        return SDL_SetError("Resource has no animation");
    modelView.animation = SDL_calloc(1, NNS_G3dAnmObjCalcSizeRequired(animation, model));
    if (!modelView.animation)
        return false;
    NNS_G3dAnmObjInit(modelView.animation, animation, model, textures);
    NNS_G3dRenderObjAddAnmObj(GFL_G3DMdlGetEngineModel(modelView.object), modelView.animation);
    modelView.animationFrames = (u16)(NNS_G3dAnmObjGetNumFrame(modelView.animation) / FX32_ONE);
    return true;
}

// An orthographic camera that looks down at the middle of the model's box, and one white light
static void AimCamera(const NNSG3dResMdl *model) {
    const float scale = model->info.boxPosScale / 4096.0f;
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
    const fx32 extent = (fx32)(radius * 4096 * 0.75f);
    NNS_G3dGlbOrtho(extent, -extent, -extent * 16 / 9, extent * 16 / 9, FX32_ONE / 16, (fx32)(radius * 4096 * 10));
    NNS_G3dGlbLightVector(GX_LIGHTID_0, 0, -2896, -2896);
    NNS_G3dGlbLightColor(GX_LIGHTID_0, GX_RGB(31, 31, 31));
}

static bool LoadModel(const Options *o) {
    if (!ReadModelFile(o))
        return false;
    const NNSG3dResFileHeader *header = modelView.modelFile;
    NNSG3dResMdl *model = NNS_G3dGetMdlByIdx(NNS_G3dGetMdlSet(header), 0);
    if (!model)
        return SDL_SetError("BMD has no model");
    NNSG3dResTex *textures = NNS_G3dGetTex(header);
    if (o->texture && !ReadTextureFile(o, &textures))
        return false;
    if (!CreateModel(model, textures) || (o->animation && !LoadAnimation(o->animation, model, textures)))
        return false;
    AimCamera(model);
    SDL_Log("Original BW2 renderer: %u nodes, %u materials, %u shapes", model->info.numNode, model->info.numMat,
            model->info.numShp);
    return !PcGx.failed;
}

static void DrawModel(uint64_t tick) {
    if (modelView.animation && modelView.animationFrames)
        modelView.animation->frame = (fx32)((tick % modelView.animationFrames) * FX32_ONE);
    NNS_G3dGlbFlush();
    NNS_G3dDraw(GFL_G3DMdlGetEngineModel(modelView.object));
    NNS_G3dGeFlushBuffer();
}

static void FreeModel(void) {
    GFL_HeapFree(modelView.modelFile);
    GFL_HeapFree(modelView.textureFile);
    SDL_free(modelView.animation);
    SDL_free(modelView.animationFile);
    GFL_G3DMdlFree(modelView.object);
    if (modelView.textureUploaded)
        GFL_G3DResFreeTexData(ModelTextureResource());
    GFL_G3DResFree(modelView.texture);
    GFL_G3DResFree(modelView.model);
}

// The title screen's animation goes through the console's sprite hardware, the intro's through the 3D engine
static struct {
    bool hardware, background, text;
    void *files[6], *work;
    NNSG2dCellDataBank *cells;
    NNSG2dCellAnimation cellAnimation;
    NNSG2dMultiCellAnimation multiAnimation;
    NNSG2dRendererInstance renderer;
    NNSG2dRenderSurface surface;
    NNSG2dImageProxy image;
    NNSG2dImagePaletteProxy palette;
    NNSGfdTexKey textureKey;
    NNSGfdPlttKey paletteKey;
    NNSG2dOamManagerInstance oam;
} spriteView;

static BOOL RegisterSpriteOam(const GXOamAttr *oam, u16 affine_index, BOOL double_affine) {
    (void)double_affine;
    return NNS_G2dEntryOamManagerOamWithAffineIdx(&spriteView.oam, oam, affine_index);
}

static u16 RegisterSpriteAffine(const MtxFx22 *matrix) {
    return NNS_G2dEntryOamManagerAffine(&spriteView.oam, matrix);
}

static void LoadIntroBackground(const char *archive) {
    GFL_BGSysCreate(HEAPID_SYSTEM);
    spriteView.background = true;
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

static bool LoadSpriteAnimation(void) {
    NNSG2dAnimBankData *animations, *multiAnimations;
    NNSG2dMultiCellDataBank *multiCells;
    if (!spriteView.files[3] || !NNS_G2dGetUnpackedAnimBank(spriteView.files[3], &animations))
        return SDL_SetError("Unable to load cell animation");
    if (spriteView.hardware) {
        NNS_G2dInitCellAnimation(&spriteView.cellAnimation, NNS_G2dGetAnimSequenceByIdx(animations, 0),
                                 spriteView.cells);
        return true;
    }
    if (!spriteView.files[4] || !spriteView.files[5] ||
        !NNS_G2dGetUnpackedMCAnimBank(spriteView.files[4], &multiAnimations) ||
        !NNS_G2dGetUnpackedMultiCellBank(spriteView.files[5], &multiCells))
        return SDL_SetError("Unable to load intro animation");
    spriteView.work = SDL_calloc(1, NNS_G2dGetMCWorkAreaSize(multiCells, NNS_G2D_MCTYPE_SHARE_CELLANIM));
    if (!spriteView.work)
        return false;
    NNS_G2dInitMCAnimationInstance(&spriteView.multiAnimation, spriteView.work, animations, spriteView.cells,
                                   multiCells, NNS_G2D_MCTYPE_SHARE_CELLANIM);
    NNS_G2dSetAnimSequenceToMCAnimation(&spriteView.multiAnimation,
                                        NNS_G2dGetAnimSequenceByIdx(multiAnimations, 0));
    return true;
}

static bool UploadSprite(NNSG2dCharacterData *characters, NNSG2dPaletteData *palette) {
    NNS_G2dInitImageProxy(&spriteView.image);
    NNS_G2dInitImagePaletteProxy(&spriteView.palette);
    spriteView.textureKey = NNS_GfdAllocTexVram(characters->szByte, FALSE, 0);
    spriteView.paletteKey = NNS_GfdAllocPlttVram(palette->szByte, FALSE, 0);
    if (!spriteView.textureKey || !spriteView.paletteKey)
        return SDL_SetError("Sprite texture allocation failed");
    NNS_G2dLoadImage1DMapping(characters, NNS_GfdGetTexKeyAddr(spriteView.textureKey), NNS_G2D_VRAM_TYPE_3DMAIN,
                              &spriteView.image);
    NNS_G2dLoadPalette(palette, NNS_GfdGetPlttKeyAddr(spriteView.paletteKey), NNS_G2D_VRAM_TYPE_3DMAIN,
                       &spriteView.palette);
    if (!spriteView.hardware)
        return true;
    NNS_G2dLoadImage1DMapping(characters, 0, NNS_G2D_VRAM_TYPE_2DMAIN, &spriteView.image);
    NNS_G2dLoadPalette(palette, 0, NNS_G2D_VRAM_TYPE_2DMAIN, &spriteView.palette);
    NNS_G2dInitOamManagerModule();
    if (!NNS_G2dGetNewOamManagerInstanceAsFastTransferMode(&spriteView.oam, 0, 128, NNS_G2D_OAMTYPE_MAIN))
        return SDL_SetError("Unable to create original OAM manager");
    PcGxMainDisplay |= 1u << 12;
    return true;
}

static void SetUpSpriteRenderer(void) {
    NNSG2dRenderSurface *surface = &spriteView.surface;
    NNS_G2dInitRenderer(&spriteView.renderer);
    NNS_G2dInitRenderSurface(surface);
    surface->type = spriteView.hardware ? NNS_G2D_SURFACETYPE_MAIN2D : NNS_G2D_SURFACETYPE_MAIN3D;
    surface->viewRect.sizeView.x = (spriteView.hardware ? 256 : PC_CANVAS_WIDTH) * FX32_ONE;
    surface->viewRect.sizeView.y = (spriteView.hardware ? 192 : PC_CANVAS_HEIGHT) * FX32_ONE;
    if (spriteView.hardware) {
        surface->pFuncOamRegister = RegisterSpriteOam;
        surface->pFuncOamAffineRegister = RegisterSpriteAffine;
    }
    NNS_G2dAddRendererTargetSurface(&spriteView.renderer, surface);
    NNS_G2dSetRendererImageProxy(&spriteView.renderer, &spriteView.image, &spriteView.palette);
}

static bool LoadSprite(const char *archive, bool hardware) {
    // The archive's members for the intro and for the title: characters, palette, cells, animation, then the intro's
    // multi-cell animation and multi-cells
    static const int entries[][2] = { { 25, 5 }, { 28, 4 }, { 27, 6 }, { 24, 7 }, { 29, -1 }, { 30, -1 } };
    spriteView.hardware = hardware;
    size_t size;
    for (size_t i = 0; i < SDL_arraysize(entries); i++)
        if (entries[i][hardware] >= 0)
            spriteView.files[i] = LoadResource(archive, entries[i][hardware], &size);
    if (!hardware)
        LoadIntroBackground(archive);
    void *const *files = spriteView.files;
    NNSG2dCharacterData *characters;
    NNSG2dPaletteData *palette;
    if (!files[0] || !files[1] || !files[2] || !NNS_G2dGetUnpackedCharacterData(files[0], &characters) ||
        !NNS_G2dGetUnpackedPaletteData(files[1], &palette) ||
        !NNS_G2dGetUnpackedCellBank(files[2], &spriteView.cells))
        return SDL_SetError("Unable to load intro sprite");
    if (!LoadSpriteAnimation() || !UploadSprite(characters, palette))
        return false;
    SetUpSpriteRenderer();
    SDL_Log("Original G2D sprite: %u cells, %u character bytes, format=%u", spriteView.cells->numCells,
            characters->szByte, characters->characterFmt);
    return !PcGx.failed;
}

// The window the intro's greeting is written in: the game's font, one of its messages, on background 1
static void WriteGreeting(Font *font, StrBuf *message) {
    const BGSetup setup = { .screenSize = 0x1000,
                            .resolution = BGRES_512x256,
                            .colorMode = GX_BG_COLORMODE_16,
                            .screenBase = GX_BG_SCRBASE_0x7000,
                            .charBase = GX_BG_CHARBASE_0x04000,
                            .charSize = 0x3000,
                            .priority = 0 };
    GFL_BGSysCreateBG(1, &setup, BGMODE_TEXT);
    const u32 blankTile[8] = { 0 };
    GFL_BGSysAllocChar(1, sizeof(blankTile), FALSE);
    GFL_BGSysLoadChar(1, blankTile, sizeof(blankTile), 0);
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
}

static bool LoadIntroText(const char *root) {
    char fontPath[4096], messagePath[4096];
    if (SDL_snprintf(fontPath, sizeof(fontPath), "%s/a/0/2/3", root) >= (int)sizeof(fontPath) ||
        SDL_snprintf(messagePath, sizeof(messagePath), "%s/a/0/0/2", root) >= (int)sizeof(messagePath))
        return SDL_SetError("Resource path is too long");
    const char *paths[] = { fontPath, messagePath };
    GFL_ArcSysInit(paths, 2);
    Font *font = GFL_FontCreate(0, 0, 1, FALSE, HEAPID_SYSTEM);
    MsgData *messages = GFL_MsgSysLoadData(TRUE, 1, 54, HEAPID_SYSTEM);
    GFL_TextRndInit(HEAPID_SYSTEM);
    spriteView.text = true;
    GFL_TextRndUpdateColorIndexLUT(1, 2, 15);
    StrBuf *message = GFL_StrBufCreate(1600, HEAPID_SYSTEM);
    GFL_MsgDataLoadStrbuf(messages, 6, message);
    WriteGreeting(font, message);
    GFL_StrBufFree(message);
    GFL_MsgDataFree(messages);
    GFL_FontFree(font);
    GFL_ArcSysInit(NULL, 0);
    PcGxMainDisplay |= 1u << 9;
    return !PcGx.failed;
}

static void DrawSprite(void) {
    MtxFx44 projection;
    MTX_OrthoW(0, PC_CANVAS_HEIGHT * FX32_ONE, 0, PC_CANVAS_WIDTH * FX32_ONE, 0, 100 * FX32_ONE, FX32_ONE,
               &projection);
    G3_MtxMode(GX_MTXMODE_PROJECTION);
    G3_LoadMtx44(&projection);
    G3_MtxMode(GX_MTXMODE_POSITION_VECTOR);
    G3_Identity();
    G3_MtxMode(GX_MTXMODE_TEXTURE);
    G3_Identity();
    G3_MtxMode(GX_MTXMODE_POSITION);
    G3_PolygonAttr(0, GX_POLYGONMODE_MODULATE, GX_CULL_NONE, 0, 31, 0);
    G3_Color(GX_RGB(31, 31, 31));
    NNS_G2dBeginRendering(&spriteView.renderer);
    // To the middle of the surface
    NNS_G2dTranslate(spriteView.surface.viewRect.sizeView.x / 2, spriteView.surface.viewRect.sizeView.y / 2, 0);
    if (spriteView.hardware)
        NNS_G2dDrawCellAnimation(&spriteView.cellAnimation);
    else
        NNS_G2dDrawMultiCellAnimation(&spriteView.multiAnimation);
    NNS_G2dEndRendering();
    if (spriteView.hardware) {
        NNS_G2dApplyOamManagerToHW(&spriteView.oam);
        PcGx_DrawObjects(0, (PcViewport){ 64, 12, 256, 192 });
        NNS_G2dResetOamManagerBuffer(&spriteView.oam);
        NNS_G2dTickCellAnimation(&spriteView.cellAnimation, FX32_ONE);
    } else {
        NNS_G2dTickMCAnimation(&spriteView.multiAnimation, FX32_ONE);
    }
}

static void FreeViewers(void) {
    FreeModel();
    if (spriteView.textureKey)
        NNS_GfdFreeTexVram(spriteView.textureKey);
    if (spriteView.paletteKey)
        NNS_GfdFreePlttVram(spriteView.paletteKey);
    if (g3dStarted)
        GFL_G3DSysFree();
    for (unsigned i = 0; i < SDL_arraysize(spriteView.files); i++)
        GFL_HeapFree(spriteView.files[i]);
    SDL_free(spriteView.work);
    if (spriteView.text)
        GFL_BitmapFree(g_TextRendererTempBitmap);
    if (spriteView.background)
        GFL_BGSysFree();
}

// The canvas shown with no game files: a grid, a border, colour patches, a panel and a mark under the pointer
static void FillRect(PcPixel *pixels, int left, int top, int width, int height, PcPixel color) {
    for (int y = SDL_max(top, 0); y < SDL_min(top + height, PC_CANVAS_HEIGHT); y++)
        for (int x = SDL_max(left, 0); x < SDL_min(left + width, PC_CANVAS_WIDTH); x++)
            pixels[y * PC_CANVAS_WIDTH + x] = color;
}

static void DrawDiagnostic(PcPixel *pixels, bool panel, const float *pointer) {
    FillRect(pixels, 0, 0, PC_CANVAS_WIDTH, PC_CANVAS_HEIGHT, (PcPixel){ 24, 32, 48, 255 });
    const PcPixel grid = { 42, 56, 72, 255 }, border = { 86, 202, 206, 255 };
    for (int x = 0; x < PC_CANVAS_WIDTH; x += 24)
        FillRect(pixels, x, 0, 1, PC_CANVAS_HEIGHT, grid);
    for (int y = 0; y < PC_CANVAS_HEIGHT; y += 24)
        FillRect(pixels, 0, y, PC_CANVAS_WIDTH, 1, grid);
    FillRect(pixels, 0, 0, PC_CANVAS_WIDTH, 1, border);
    FillRect(pixels, 0, PC_CANVAS_HEIGHT - 1, PC_CANVAS_WIDTH, 1, border);
    FillRect(pixels, 0, 0, 1, PC_CANVAS_HEIGHT, border);
    FillRect(pixels, PC_CANVAS_WIDTH - 1, 0, 1, PC_CANVAS_HEIGHT, border);
    // RGB patches make byte order mistakes visible without any game assets.
    FillRect(pixels, 12, 12, 16, 16, (PcPixel){ 255, 0, 0, 255 });
    FillRect(pixels, 28, 12, 16, 16, (PcPixel){ 0, 255, 0, 255 });
    FillRect(pixels, 44, 12, 16, 16, (PcPixel){ 0, 0, 255, 255 });
    if (panel)
        FillRect(pixels, 264, 36, 108, 168, (PcPixel){ 58, 74, 94, 255 });
    if (pointer)
        FillRect(pixels, (int)pointer[0] - 3, (int)pointer[1] - 3, 7, 7, (PcPixel){ 255, 210, 80, 255 });
}

// ---- Measurements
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
// Test aid: POKEBW2_TEST_SLOW_TICKS=MS logs every tick, and every frame handed to the GPU, that took longer than that:
// when it began, the process that was running, how the time splits, and what was read of the game's files. A capture of
// the screen waits for the GPU within the game's part of a tick; a hidden run waits for it at the end of every frame.
static Uint64 slowTick;
static void LogSlowTick(uint64_t tick, Uint64 began, Uint64 drawBegan, const PcFsStats *files) {
    const Uint64 now = SDL_GetTicksNS();
    if (!slowTick || now - began < slowTick)
        return;
    SDL_Log("Slow tick %llu at %.1f ms, %.1f ms: game %.1f, drawing %.1f; files opened %llu, reads %llu, %llu KB, "
            "%.1f ms; %s",
            (unsigned long long)tick, began / 1e6, (now - began) / 1e6, (drawBegan - began) / 1e6,
            (now - drawBegan) / 1e6, PcFsCounters.opens - files->opens, PcFsCounters.reads - files->reads,
            (PcFsCounters.bytes - files->bytes) / 1024, (PcFsCounters.nanoseconds - files->nanoseconds) / 1e6,
            PcBoot_ProcessName());
}
static void LogSlowFrame(uint64_t tick, Uint64 began, const PcGxVideoStats *before) {
    const Uint64 now = SDL_GetTicksNS();
    if (!slowTick || now - began < slowTick)
        return;
    const double build = (PcGxVideoCounters.buildNanoseconds - before->buildNanoseconds) / 1e6;
    SDL_Log("Slow frame after tick %llu at %.1f ms, %.1f ms: building %.1f, %.2f MB handed over, waiting for the GPU "
            "or the screen %.1f; %s",
            (unsigned long long)tick, began / 1e6, (now - began) / 1e6, build,
            (PcGxVideoCounters.uploadBytes - before->uploadBytes) / 1048576.0, (now - began) / 1e6 - build,
            PcBoot_ProcessName());
}

static void LogTotals(bool rendererAsked) {
    if (slowTick)
        SDL_Log("Test aid: files opened %llu, reads %llu, %llu KB, %.1f ms in all", PcFsCounters.opens,
                PcFsCounters.reads, PcFsCounters.bytes / 1024, PcFsCounters.nanoseconds / 1e6);
    LogFrameTimes("time to make a frame", frameWork);
    LogFrameTimes("time between frames", frameGaps);
    const PcGxVideoStats *stats = &PcGxVideoCounters;
    if (!rendererAsked || !stats->frames)
        return;
    SDL_Log("Test aid: by the clock %u frames had no tick of the game, %u one, %u more", frameTicks[0], frameTicks[1],
            frameTicks[2]);
    const double n = (double)stats->frames, ticks = stats->ticks ? (double)stats->ticks : 1;
    SDL_Log("Test aid: renderer over %llu frames: %.2f ms to build a frame, %.1f passes, %.1f draws, %.0f vertices, "
            "%.2f MB handed over a frame; %llu uploads of the port's textures; a tick %.2f ms of game and %.2f ms of "
            "the port's drawing",
            (unsigned long long)stats->frames, stats->buildNanoseconds / n / 1e6, stats->passes / n, stats->draws / n,
            stats->vertices / n, stats->uploadBytes / n / 1048576.0, (unsigned long long)stats->uiUploads,
            stats->tickNanoseconds / ticks / 1e6, stats->drawNanoseconds / ticks / 1e6);
}

// ---- Test aids that act on the run, read from the environment once

typedef struct {
    // A run with no one at it, which answers no questions and has no focus
    bool scripted, levelUpShotsOnly;
    unsigned turbo;
    // The first game tick whose frames are timed
    uint64_t frameTimesFrom;
    bool frameTimes;
    char shotPrefix[900];
    unsigned long shotEvery;
    uint64_t shotLast;
    const char *fullscreenAt, *minimizeAt;
    int fullscreenStage;
    Uint64 minimizedAt, seenMinimized;
} TestAids;

static void ReadTestAids(TestAids *aids) {
    const char *frameTimes = SDL_getenv("POKEBW2_TEST_FRAME_TIMES");
    aids->frameTimes = frameTimes != NULL;
    aids->frameTimesFrom = frameTimes ? SDL_strtoull(frameTimes, NULL, 10) : UINT64_MAX;
    const char *slow = SDL_getenv("POKEBW2_TEST_SLOW_TICKS");
    slowTick = slow ? (Uint64)(SDL_atof(slow) * SDL_NS_PER_MS) : 0;
    const char *turbo = SDL_getenv("POKEBW2_TEST_TURBO");
    aids->turbo = turbo ? (unsigned)SDL_strtoul(turbo, NULL, 10) : 0;
    aids->scripted = aids->turbo || SDL_getenv("POKEBW2_TEST_OFFSCREEN");
    const char *shots = SDL_getenv("POKEBW2_TEST_SHOTS");
    const char *colon = shots ? SDL_strrchr(shots, ':') : NULL;
    if (colon && (size_t)(colon - shots) < sizeof(aids->shotPrefix)) {
        SDL_memcpy(aids->shotPrefix, shots, (size_t)(colon - shots));
        aids->shotEvery = SDL_strtoul(colon + 1, NULL, 10);
    }
    // POKEBW2_TEST_SHOTS_FROM=TICK holds the periodic screenshots back until that game tick.
    const char *from = SDL_getenv("POKEBW2_TEST_SHOTS_FROM");
    if (from && aids->shotEvery)
        aids->shotLast = SDL_strtoull(from, NULL, 10) / aids->shotEvery;
    aids->levelUpShotsOnly = SDL_getenv("POKEBW2_TEST_SHOTS_LEVEL_UP") != NULL;
    aids->fullscreenAt = SDL_getenv("POKEBW2_TEST_FULLSCREEN");
    aids->minimizeAt = SDL_getenv("POKEBW2_TEST_MINIMIZE");
}

// Test aid: POKEBW2_TEST_SHOTS=PREFIX:N saves PREFIX<tick>.bmp every N game ticks. With
// POKEBW2_TEST_SHOTS_LEVEL_UP set, only while a battle's level-up panel is up.
static void TakeTestShot(TestAids *aids, PcVideo *video, uint64_t tick) {
    if (!aids->shotEvery || tick / aids->shotEvery <= aids->shotLast ||
        (aids->levelUpShotsOnly && !PcBattleUi_LevelUpShown()))
        return;
    char shot[1024];
    aids->shotLast = tick / aids->shotEvery;
    SDL_Log("Test aid: shot at tick %llu", (unsigned long long)tick);
    SDL_snprintf(shot, sizeof(shot), "%s%06llu.bmp", aids->shotPrefix, (unsigned long long)tick);
    PcGxVideo_Screenshot(video, shot);
}

// Test aid: POKEBW2_TEST_FULLSCREEN=TICK goes to a borderless full screen at that game tick and back to the window 180
// ticks later, and says what size is drawn into after each
static void ToggleTestFullscreen(TestAids *aids, PcVideo *video, uint64_t tick) {
    if (!aids->fullscreenAt || aids->fullscreenStage >= 2 ||
        tick < SDL_strtoull(aids->fullscreenAt, NULL, 10) + (aids->fullscreenStage ? 180u : 0u))
        return;
    const bool okay = SDL_SetWindowFullscreen(video->window, aids->fullscreenStage == 0) &&
                      SDL_SyncWindow(video->window);
    Uint32 width, height;
    PcGxVideo_TargetSize(video, &width, &height);
    SDL_Log("Test aid: %s %s; drawing into %u x %u", aids->fullscreenStage ? "back to the window" : "full screen",
            okay ? "done" : SDL_GetError(), (unsigned)width, (unsigned)height);
    aids->fullscreenStage++;
}

// Test aid: POKEBW2_TEST_MINIMIZE=TICK minimises the window at that game tick and restores it six seconds later, by the
// clock, to see what the host does with nothing to draw into
static void MinimizeForTest(TestAids *aids, PcVideo *video, uint64_t tick) {
    if (aids->minimizeAt && !aids->minimizedAt && tick >= SDL_strtoull(aids->minimizeAt, NULL, 10)) {
        aids->minimizedAt = SDL_GetTicks();
        SDL_Log("Test aid: minimised: %s", SDL_MinimizeWindow(video->window) ? "done" : SDL_GetError());
    }
}

static void RestoreAfterTest(TestAids *aids, PcVideo *video) {
    if (!aids->minimizeAt || !(SDL_GetWindowFlags(video->window) & SDL_WINDOW_MINIMIZED))
        return;
    if (!aids->seenMinimized)
        aids->seenMinimized = SDL_GetTicks();
    if (SDL_GetTicks() - aids->seenMinimized > 6000) {
        SDL_RestoreWindow(video->window);
        SDL_Log("Test aid: restored after six seconds minimised");
    }
}

// ---- The host

typedef struct {
    Options options;
    TestAids aids;
    PcVideo video;
    // The canvas of the run with no game files, else NULL
    PcPixel *pixels;
    PcGameClock clock;
    unsigned long frames;
    uint64_t ticks;
    bool running, failed, panel, screenshotWanted;
    // The picture changes only with a tick of the game; between two it is drawn again only where the window asks
    bool stale;
    // With a frame limit, when to give up on a picture that does not come, in milliseconds
    Uint64 deadline;
    Uint64 pictureTime, nextPicture, previousStart;
    // The frame rate over the last half second, and how long a frame took to make
    Uint64 statsSince, statsWork;
    unsigned statsFrames;
    // Whether to start again at the end, where, and with which kept copy of a save put back first
    bool restart;
    const char *restartEntry;
    char restoreSave[1024];
    unsigned restoreNumber;
} Host;

// Whether the game's renderer draws, and not the diagnostic canvas
static bool UsesGx(const Options *o) {
    return o->boot || o->model || o->spriteArchive;
}

static bool OpenWindow(Host *host) {
    if (host->options.boot)
        PcLog_Open();
    // Closing the window is one request, which the game may ask about; without this SDL follows it with a second,
    // to quit, which would answer the question before it was seen.
    SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");
    // What takes long and needs no window is begun first, beside the opening of the window and the device
    PcDexSkin_Prepare();
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) {
        fprintf(stderr, "SDL initialization: %s\n", SDL_GetError());
        return false;
    }
    if (host->options.boot) {
        // The host's settings are in force from the first frame, whichever save is opened later.
        char path[1024];
        PcSettings_OpenHostFile(PcSave_HostFilePath(path, sizeof(path)) ? path : NULL);
    }
    if (!PcVideo_Init(&host->video)) {
        fprintf(stderr, "Vulkan initialization: %s\n", SDL_GetError());
        PcVideo_Destroy(&host->video);
        SDL_Quit();
        return false;
    }
    PcLog_Machine(host->video.device);
    SDL_Log("BW2 PC: backend=%s; one %dx%d canvas", SDL_GetGPUDeviceDriver(host->video.device), PC_CANVAS_WIDTH,
            PC_CANVAS_HEIGHT);
    return true;
}

static bool InitError(const char *what) {
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s initialization: %s", what, SDL_GetError());
    return false;
}

// The game, or what the viewers show
static bool LoadContent(Host *host) {
    const Options *o = &host->options;
    if (o->boot && (!PcBoot_Start(o->dataRoot, o->entry) || !PcGxVideo_Init(&host->video)))
        return InitError("Boot");
    if (!o->model && o->spriteArchive)
        StartG3D();
    if (o->model && (!LoadModel(o) || !PcGxVideo_Init(&host->video)))
        return InitError("Renderer");
    if (o->spriteArchive && (!LoadSprite(o->spriteArchive, o->hardwareSprites) ||
                             (o->dataRoot && !o->hardwareSprites && !LoadIntroText(o->dataRoot)) ||
                             (!o->model && !PcGxVideo_Init(&host->video))))
        return InitError("Sprite");
    if (!UsesGx(o)) {
        host->pixels = SDL_malloc(PC_CANVAS_WIDTH * PC_CANVAS_HEIGHT * sizeof(*host->pixels));
        if (!host->pixels) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Unable to allocate diagnostic canvas");
            return false;
        }
    }
    if (o->boot && !PcSettings_ApplyVideo(&host->video, PcSettings_Get()))
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Saved display settings: %s", SDL_GetError());
    return true;
}

// The window was asked to close
static void AskToClose(Host *host) {
    // With a game in progress the player is asked first, if the settings say so; asked again, it closes
    // Scripted runs have no one to answer, and are stopped by a signal
    if (host->options.boot && !host->aids.scripted) {
        // A save being written is never cut short: the request is dropped, and can be made again after
        if (PcSaveUi_IsActive())
            return;
        if (PcBoot_InGame() && PcSettings_Get()->quitConfirm && !PcOverlayUi_Leaving()) {
            PcOverlayUi_AskLeave();
            // The question has to be seen before closing again can be its answer
            if (SDL_GetWindowFlags(host->video.window) & SDL_WINDOW_MINIMIZED)
                SDL_RestoreWindow(host->video.window);
            SDL_RaiseWindow(host->video.window);
            return;
        }
    }
    host->running = false;
}

// The host's own keys, which no game button can be bound over: the field's bar, the frame rate, leaving, and a
// screenshot
static bool HostKey(Host *host, const SDL_Event *event) {
    if (event->type != SDL_EVENT_KEY_DOWN || event->key.repeat || PcSettings_Key(event->key.scancode))
        return false;
    switch (event->key.scancode) {
    case SDL_SCANCODE_F2:
        PcOverlayUi_ToggleBar();
        return true;
    case SDL_SCANCODE_F3:
        PcOverlayUi_ToggleFrameStats();
        return true;
    case SDL_SCANCODE_F10:
        if (PcBoot_InGame() && !PcSaveUi_IsActive())
            PcOverlayUi_AskLeave();
        return true;
    case SDL_SCANCODE_F12:
        host->screenshotWanted = true;
        return true;
    default:
        return false;
    }
}

// The port's screens, the one on top first; the first to take an event ends it
static bool ScreensTake(PcVideo *video, const SDL_Event *event, bool boot) {
    static const struct {
        bool (*handle)(PcVideo *video, const SDL_Event *event);
        bool gameOnly;
    } screens[] = {
        { PcBattleUi_HandleEvent, false }, { PcXtransceiverUi_HandleEvent, false }, { PcNamingUi_HandleEvent, false },
        { PcOverlayUi_HandleEvent, false }, { PcStartUi_HandleEvent, true },        { PcBoxUi_HandleEvent, true },
        { PcMenuUi_HandleEvent, false },    { PcPartyUi_HandleEvent, false },       { PcDexUi_HandleEvent, false },
    };
    for (size_t i = 0; i < SDL_arraysize(screens); i++)
        if ((boot || !screens[i].gameOnly) && screens[i].handle(video, event))
            return true;
    return boot && PcBoot_HandleEvent(event);
}

static void HandleEvent(Host *host, const SDL_Event *event) {
    const bool boot = host->options.boot;
    host->stale = host->stale || (event->type >= SDL_EVENT_WINDOW_FIRST && event->type <= SDL_EVENT_WINDOW_LAST) ||
                  (event->type >= SDL_EVENT_DISPLAY_FIRST && event->type <= SDL_EVENT_DISPLAY_LAST);
    PcSettings_InputEvent(event);
    if (event->type == SDL_EVENT_QUIT || event->type == SDL_EVENT_WINDOW_CLOSE_REQUESTED) {
        AskToClose(host);
        return;
    }
    if (boot && PcSettings_LeavePressed(event) && PcBoot_InGame() && !PcSaveUi_IsActive() &&
        !PcSettingsUi_BindingPad()) {
        PcOverlayUi_AskLeave();
        return;
    }
    if (boot && HostKey(host, event))
        return;
    PcUi_PointerMoved(&host->video, event);
    // The question before leaving is over everything: no screen under it sees a key, a click or typed text
    if (boot && PcOverlayUi_Leaving()) {
        PcOverlayUi_HandleEvent(&host->video, event);
        return;
    }
    if (ScreensTake(&host->video, event, boot) || event->type != SDL_EVENT_KEY_DOWN || event->key.repeat)
        return;
    if (event->key.scancode == SDL_SCANCODE_ESCAPE && !boot)
        host->running = false;
    else if (event->key.scancode == SDL_SCANCODE_TAB)
        host->panel = !host->panel;
}

// What the screens chose that ends this run
static void TakeChoices(Host *host) {
    if (PcStartUi_ExitRequested())
        host->running = false;
    if (PcStartUi_RestartRequested(host->restoreSave, &host->restoreNumber)) {
        host->running = false;
        host->restart = true;
    }
    const PcHostAnswer answer = PcOverlayUi_TakeAnswer();
    if (answer != PC_HOST_STAY)
        host->running = false;
    if (answer == PC_HOST_TITLE) {
        host->restart = true;
        host->restartEntry = "--title";
    }
}

static void HandleEvents(Host *host) {
    SDL_Event event;
    while (host->running && SDL_PollEvent(&event))
        HandleEvent(host, &event);
    if (host->options.boot)
        TakeChoices(host);
}

// Holding Space runs the game at the speed the settings give, twice as fast by default, or at twice that with Left
// Shift, unless Space is a game key.
static unsigned GameSpeed(void) {
    const bool *held = SDL_GetKeyboardState(NULL);
    if (!held[SDL_SCANCODE_SPACE] || PcSettings_Key(SDL_SCANCODE_SPACE) || PcStartUi_Naming())
        return 1;
    return PcSettings_Get()->fastForward * (held[SDL_SCANCODE_LSHIFT] ? 2u : 1u);
}

// How many ticks of the game this frame runs, with the sound set to match
static unsigned TicksDue(Host *host, bool timed) {
    const bool boot = host->options.boot;
    const unsigned speed = boot ? GameSpeed() : 1;
    unsigned ticks = PcGameClock_Advance(&host->clock, SDL_GetTicksNS()) * speed;
    PcAudio_SetSpeed(speed);
    // Out of focus the game falls silent or stands still, as the settings ask. Scripted runs have no focus.
    const bool unfocused =
        boot && !host->aids.scripted && !(SDL_GetWindowFlags(host->video.window) & SDL_WINDOW_INPUT_FOCUS);
    const PcSettings *settings = PcSettings_Get();
    if (boot)
        PcAudio_SetMuted(unfocused && (settings->muteUnfocused || settings->pauseUnfocused));
    // The question before leaving is asked and answered even so
    if (unfocused && settings->pauseUnfocused && !PcOverlayUi_Leaving())
        ticks = 0;
    if (timed)
        frameTicks[SDL_min(ticks, 2u)]++;
    // Test aid: POKEBW2_TEST_TURBO=N runs N game ticks per presented frame, as fast as the host presents.
    return host->aids.turbo ? host->aids.turbo : ticks;
}

static void TickGame(uint64_t tick) {
    const PcFsStats files = PcFsCounters;
    const Uint64 began = SDL_GetTicksNS();
    PcBoot_Update();
    const Uint64 drawBegan = SDL_GetTicksNS();
    PcBoot_Draw();
    PcUi_EndFrame();
    PcGxVideoCounters.ticks++;
    PcGxVideoCounters.tickNanoseconds += drawBegan - began;
    PcGxVideoCounters.drawNanoseconds += SDL_GetTicksNS() - drawBegan;
    LogSlowTick(tick, began, drawBegan, &files);
}

static void RunTicks(Host *host, unsigned count) {
    // The space this frame is drawn in and its pointer is read in: the size of what will be drawn into
    Uint32 width, height;
    PcGxVideo_TargetSize(&host->video, &width, &height);
    PcUiSpace_Set(PcSettings_Space(width, height));
    for (unsigned i = 0; i < count; i++) {
        PcGx_BeginFrame();
        PcUiSpace_Anchor(PC_UI_ANCHOR_FRAME);
        PcUi_Origin(0, 0);
        if (host->options.boot)
            TickGame(host->ticks + 1);
        if (host->options.model)
            DrawModel(host->ticks);
        if (host->options.spriteArchive) {
            PcGx_DrawBackgrounds(0);
            DrawSprite();
        }
        host->ticks++;
    }
}

static bool PresentDiagnostic(Host *host, bool *presented) {
    float x, y, pointer[2];
    SDL_GetMouseState(&x, &y);
    const bool pointed = SDL_GetMouseFocus() == host->video.window &&
                         SDL_GetKeyboardFocus() == host->video.window &&
                         PcVideo_MapPointer(&host->video, x, y, &pointer[0], &pointer[1]);
    DrawDiagnostic(host->pixels, host->panel, pointed ? pointer : NULL);
    return PcVideo_Present(&host->video, host->pixels, presented);
}

static void CountPicture(Host *host, Uint64 frameStart) {
    if (!host->frames)
        SDL_Log("First picture after %.0f ms", SDL_GetTicksNS() / 1e6);
    host->frames++;
    host->statsFrames++;
    host->statsWork += SDL_GetTicksNS() - frameStart;
    if (frameStart - host->statsSince < SDL_NS_PER_SECOND / 2)
        return;
    if (host->statsSince)
        PcOverlayUi_SetFrameStats(host->statsFrames * (float)SDL_NS_PER_SECOND / (frameStart - host->statsSince),
                                  host->statsWork / 1000000.0f / host->statsFrames);
    host->statsSince = frameStart;
    host->statsFrames = 0;
    host->statsWork = 0;
}

static void SaveScreenshot(Host *host) {
    char path[1024];
    host->screenshotWanted = false;
    if (PcSave_ScreenshotPath(path, sizeof(path)) && PcGxVideo_Screenshot(&host->video, path))
        SDL_Log("Screenshot saved to %s", path);
    else
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Screenshot: %s", SDL_GetError());
}

// --resize-test: the window changes size after the third and sixth pictures
static bool ResizeForTest(Host *host) {
    if (!host->options.resizeTest || (host->frames != 3 && host->frames != 6))
        return true;
    const bool first = host->frames == 3;
    if (!SDL_SetWindowSize(host->video.window, first ? 640 : 960, first ? 640 : 540) ||
        !SDL_SyncWindow(host->video.window)) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Resize failed: %s", SDL_GetError());
        return false;
    }
    host->panel = !host->panel;
    return true;
}

static bool AfterPicture(Host *host, Uint64 frameStart) {
    CountPicture(host, frameStart);
    if (host->screenshotWanted)
        SaveScreenshot(host);
    TakeTestShot(&host->aids, &host->video, host->ticks);
    host->deadline = SDL_GetTicks() + 10000;
    ToggleTestFullscreen(&host->aids, &host->video, host->ticks);
    MinimizeForTest(&host->aids, &host->video, host->ticks);
    return ResizeForTest(host);
}

// Hands a picture over if there is a new one; false when the run cannot go on
static bool Present(Host *host, bool ticked, Uint64 frameStart) {
    if (host->stale)
        host->pictureTime = PictureTime(host->video.window);
    /* Original draw callbacks also advance game state: between ticks their latest snapshot is presented. */
    host->stale = host->stale || ticked;
    const PcGxVideoStats before = PcGxVideoCounters;
    const Uint64 began = SDL_GetTicksNS();
    bool presented = false;
    if (host->stale && !(host->pixels ? PresentDiagnostic(host, &presented)
                                      : PcGxVideo_Present(&host->video, &presented))) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Present failed: %s", SDL_GetError());
        return false;
    }
    LogSlowFrame(host->ticks, began, &before);
    if (presented) {
        host->stale = false;
        return AfterPicture(host, frameStart);
    }
    if (host->options.frames && SDL_GetTicks() >= host->deadline) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "No presentation for ten seconds");
        return false;
    }
    return true;
}

// Returns at the time given and no later than can be helped
static void SleepUntil(Uint64 due) {
#ifdef SDL_PLATFORM_APPLE
    // macOS lets a sleep last up to a quarter longer than asked, however long it is. SDL_DelayPrecise sleeps by the
    // millisecond for that, and wakes ten times a frame. Two thirds of what is left never overshoot, and four such
    // sleeps get as near; the rest is waited out awake.
    enum { AWAKE_NS = 50000 };
    for (Uint64 now = SDL_GetTicksNS(); now < due; now = SDL_GetTicksNS()) {
        if (due - now > AWAKE_NS)
            SDL_DelayNS((due - now) * 2 / 3);
        else
            SDL_CPUPauseInstruction();
    }
#else
    const Uint64 now = SDL_GetTicksNS();
    if (due > now)
        SDL_DelayPrecise(due - now);
#endif
}

// Sleeps until there is something to do again
static void Wait(Host *host, Uint64 frameStart) {
    // Test runs present at no more than 60 frames a second, so they load the machine like normal play.
    const Uint64 due = host->aids.turbo ? frameStart + SDL_NS_PER_SECOND / 60
                                        : SDL_max(PcGameClock_Due(&host->clock), host->nextPicture);
    SleepUntil(due);
    if (!host->aids.turbo)
        host->nextPicture = host->pictureTime ? SDL_max(host->nextPicture + host->pictureTime, SDL_GetTicksNS()) : 0;
}

// One turn of the loop: events, the ticks due, drawing, presenting. False when the run is over.
static bool Frame(Host *host) {
    const Uint64 start = SDL_GetTicksNS();
    const bool timed = host->ticks >= host->aids.frameTimesFrom;
    if (timed && !host->previousStart)
        SDL_zero(PcGxVideoCounters);
    if (timed && host->previousStart)
        CountFrameTime(frameGaps, start - host->previousStart);
    host->previousStart = timed ? start : 0;
    HandleEvents(host);
    if (!host->running)
        return false;
    const unsigned ticks = TicksDue(host, timed);
    RestoreAfterTest(&host->aids, &host->video);
    RunTicks(host, ticks);
    if (!Present(host, ticks != 0, start)) {
        host->failed = true;
        return false;
    }
    if (timed)
        CountFrameTime(frameWork, SDL_GetTicksNS() - start);
    Wait(host, start);
    return true;
}

static void Run(Host *host) {
    ReadTestAids(&host->aids);
    host->running = true;
    host->stale = true;
    PcGameClock_Init(&host->clock, SDL_GetTicksNS());
    host->deadline = SDL_GetTicks() + 10000;
    const unsigned long limit = (unsigned long)host->options.frames;
    while ((!limit || host->frames < limit) && Frame(host)) {
    }
    if (limit && host->frames != limit)
        host->failed = true;
}

// The measurements printed at the end, and --screenshot
static void Report(Host *host) {
    SDL_Log("Presented %lu frames; simulated %llu ticks", host->frames, (unsigned long long)host->ticks);
    LogTotals(host->aids.frameTimes);
    if (!UsesGx(&host->options))
        return;
    SDL_Log("Original geometry output: %u vertices", PcGx.vertex_count);
    if (host->options.screenshot && !PcGxVideo_Screenshot(&host->video, host->options.screenshot))
        host->failed = true;
}

// A copy of the save goes back only now, with the save closed
static void PutBackCopy(const Host *host) {
    if (!host->restoreNumber || PcCard_RestoreBackup(host->restoreSave, host->restoreNumber, &save_block_data))
        return;
    // The player is told before the game starts again on the save as it was
    char text[1400];
    SDL_snprintf(text, sizeof(text), "Copy %u could not be put back:\n%s\n\nThe save is as it was.",
                 host->restoreNumber, SDL_GetError());
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Putting back copy %u of %s: %s", host->restoreNumber,
                 host->restoreSave, SDL_GetError());
    if (!host->aids.scripted)
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_WARNING, "Save Data", text, NULL);
}

// The same command line, with the entry point replaced by the one the game is to start again at
static void Relaunch(const Host *host, int argc, char **argv) {
    const char **arguments = SDL_calloc((size_t)argc + 1, sizeof(*arguments));
    for (int i = 0; arguments && i < argc; i++) {
        arguments[i] = argv[i];
        // Every option that chooses an entry point sets Options.boot
        for (size_t j = 0; j < SDL_arraysize(optionTable); j++)
            if (optionTable[j].field == offsetof(Options, boot) && !strcmp(argv[i], optionTable[j].name))
                arguments[i] = host->restartEntry;
    }
    if (!arguments || !StartProcess(arguments))
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Starting the game again: %s", SDL_GetError());
    SDL_free(arguments);
}

static void Stop(Host *host, int argc, char **argv) {
    PcSettings_CloseInput();
    if (host->options.boot)
        PcBoot_Stop();
    PcUi_Shutdown();
    PcDialogueText_Reset();
    if (UsesGx(&host->options))
        PcGxVideo_Destroy(&host->video);
    FreeViewers();
    SDL_free(host->pixels);
    PcVideo_Destroy(&host->video);
    PcFs_Shutdown();
    PcHeap_Shutdown();
    if (host->restart) {
        PutBackCopy(host);
        Relaunch(host, argc, argv);
    }
    PcLog_Close();
    SDL_Quit();
}

int main(int argc, char **argv) {
    launchArguments = argv;
    Host host = { .restartEntry = "--menu" };
    int status;
    if (!ReadOptions(argc, argv, &host.options, &status))
        return status;
    if (!OpenWindow(&host))
        return EXIT_FAILURE;
    if (LoadContent(&host)) {
        Run(&host);
        Report(&host);
    } else {
        host.failed = true;
    }
    Stop(&host, argc, argv);
    return host.failed ? EXIT_FAILURE : EXIT_SUCCESS;
}
