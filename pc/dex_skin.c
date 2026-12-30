#include "dex_skin.h"
#include "gx_backend.h"
#include "ui_draw.h"
#include "ui_space.h"
#include "ui_theme.h"
#include <librsvg/rsvg.h>
#include <math.h>

static const Uint32 vertexCode[] =
#include "skin_vert.h"
    ;
static const Uint32 fragmentCode[] =
#include "skin_frag.h"
    ;

// The largest a picture may be drawn in its SVG
enum { WIDEST = 1280, TALLEST = 720 };

static const char *const skinNames[PC_MENU_SKIN_COUNT] = {
    "menu/footer",      "menu/tab",           "menu/row",           "menu/light-row",    "menu/button",
    "battle/enemy-hp",  "battle/player-hp",   "battle/move",        "battle/action",     "battle/icons",
    "battle/notice",    "battle/keys",        "menu/field-icon",    "menu/cgear",        "menu/call-header",
    "menu/field-shade", "menu/field-command", "menu/field-heading", "menu/field-member", "battle/command",
    "menu/naming",      "menu/naming-key",    "menu/start",
};

static SDL_GPUGraphicsPipeline *pipeline;
static SDL_GPUSampler *sampler;
static struct {
    SDL_GPUTexture *texture;
    Uint32 width, height;
} skin[PC_MENU_SKIN_COUNT];

// The pictures before they are the GPU's. They are made on a thread of their own while the window and the device are,
// which takes the longer of the two; an error is kept, since SDL has one for each thread.
static struct {
    SDL_Thread *thread;
    const char *basePath;
    cairo_surface_t *bitmaps[PC_MENU_SKIN_COUNT];
    char error[256];
} making;

static void Recolour(char *text) {
    // A picture names the theme's colours in braces ({accent}, {panel}); they are put in here, so the skins follow
    // pc/ui_theme.h and the version being built
    static const struct {
        const char *name;
        u32 color;
    } tokens[] = { { "{accent}", PC_UI_ACCENT },
                   { "{accent-secondary}", PC_UI_ACCENT_SECONDARY },
                   { "{accent-deep}", PC_UI_ACCENT_DEEP },
                   { "{accent-dark}", PC_UI_ACCENT_DARK },
                   { "{accent-pale}", PC_UI_ACCENT_PALE },
                   { "{canvas}", PC_UI_CANVAS },
                   { "{panel}", PC_UI_PANEL },
                   { "{raised}", PC_UI_PANEL_RAISED },
                   { "{button}", PC_UI_BUTTON },
                   { "{surface}", PC_UI_SURFACE },
                   { "{border}", PC_UI_BORDER },
                   { "{line}", PC_UI_PANEL_LINE },
                   { "{divider}", PC_UI_DIVIDER },
                   { "{ink}", PC_UI_INK },
                   { "{secondary}", PC_UI_SECONDARY },
                   { "{muted}", PC_UI_MUTED },
                   { "{disabled}", PC_UI_DISABLED },
                   { "{warning}", PC_UI_WARNING },
                   { "{danger}", PC_UI_DANGER },
                   { "{success}", PC_UI_SUCCESS },
                   { "{fight}", PC_UI_FIGHT },
                   { "{bag}", PC_UI_BAG },
                   { "{pokemon}", PC_UI_POKEMON },
                   { "{run}", PC_UI_RUN },
                   { "{pokedex}", PC_UI_POKEDEX },
                   { "{trainer-card}", PC_UI_TRAINER_CARD },
                   { "{hp-healthy}", PC_UI_HP_HEALTHY },
                   { "{hp-medium}", PC_UI_HP_MEDIUM },
                   { "{hp-critical}", PC_UI_HP_CRITICAL },
                   { "{experience}", PC_UI_EXPERIENCE } };
    for (char *brace = SDL_strchr(text, '{'); brace; brace = SDL_strchr(brace + 1, '{')) {
        // A colour that is no token but differs between the versions is given as a pair, Black 2's then White 2's:
        // {#rrggbb|#rrggbb}
        if (brace[1] == '#') {
#ifdef WHITE2
            SDL_memmove(brace, brace + 9, 7);
#else
            SDL_memmove(brace, brace + 1, 7);
#endif
            SDL_memset(brace + 7, ' ', 10);
            continue;
        }
        for (u32 i = 0; i < SDL_arraysize(tokens); i++) {
            size_t named = SDL_strlen(tokens[i].name);
            // A token is never shorter than the "#rrggbb" that takes its place: the rest is filled with spaces,
            // which an attribute's value may end in
            if (named < 8 || SDL_strncmp(brace, tokens[i].name, named))
                continue;
            char color[8];
            SDL_snprintf(color, sizeof(color), "#%06x", (unsigned)tokens[i].color);
            SDL_memcpy(brace, color, 7);
            SDL_memset(brace + 7, ' ', named - 7);
            break;
        }
    }
}

// The document at twice its size, for clean edges at common window sizes; NULL with SDL's error set. Cairo's pixels,
// premultiplied, are B8G8R8A8 in memory and go to the GPU as they are.
static cairo_surface_t *Draw(RsvgHandle *document, const char *path) {
    double width, height;
    if (!rsvg_handle_get_intrinsic_size_in_pixels(document, &width, &height) || width < 1 || height < 1 ||
        width > WIDEST || height > TALLEST) {
        SDL_SetError("Invalid SVG dimensions: %s", path);
        return NULL;
    }
    cairo_surface_t *bitmap = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, (int)(width * 2), (int)(height * 2));
    cairo_t *context = cairo_create(bitmap);
    const RsvgRectangle whole = { 0, 0, width * 2, height * 2 };
    GError *error = NULL;
    const bool drawn = rsvg_handle_render_document(document, context, &whole, &error);
    cairo_destroy(context);
    cairo_surface_flush(bitmap);
    if (drawn && cairo_surface_status(bitmap) == CAIRO_STATUS_SUCCESS)
        return bitmap;
    SDL_SetError("Cannot render %s: %s", path,
                 error ? error->message : cairo_status_to_string(cairo_surface_status(bitmap)));
    g_clear_error(&error);
    cairo_surface_destroy(bitmap);
    return NULL;
}

static cairo_surface_t *Rasterize(const char *name) {
    char path[1024];
    if (SDL_snprintf(path, sizeof(path), "%sassets/%s.svg", making.basePath, name) >= (int)sizeof(path)) {
        SDL_SetError("Pokédex skin path is too long");
        return NULL;
    }
    size_t length = 0;
    char *text = SDL_LoadFile(path, &length);
    if (!text) {
        SDL_SetError("Cannot read %s", path);
        return NULL;
    }
    Recolour(text);
    GError *error = NULL;
    RsvgHandle *document = rsvg_handle_new_from_data((const guint8 *)text, length, &error);
    SDL_free(text);
    if (!document) {
        SDL_SetError("Cannot load %s: %s", path, error ? error->message : "invalid SVG");
        g_clear_error(&error);
        return NULL;
    }
    cairo_surface_t *bitmap = Draw(document, path);
    g_object_unref(document);
    return bitmap;
}

static int SDLCALL MakePictures(void *unused) {
    (void)unused;
    for (Uint32 i = 0; i < PC_MENU_SKIN_COUNT; i++) {
        making.bitmaps[i] = Rasterize(skinNames[i]);
        if (!making.bitmaps[i]) {
            SDL_strlcpy(making.error, SDL_GetError(), sizeof(making.error));
            break;
        }
    }
    return 0;
}

void PcDexSkin_Prepare(void) {
    making.basePath = SDL_GetBasePath();
    making.thread = SDL_CreateThread(MakePictures, "pictures", NULL);
    if (!making.thread)
        MakePictures(NULL);
}

// Waits for the thread, if one is still making them
static void FinishPictures(void) {
    SDL_WaitThread(making.thread, NULL);
    making.thread = NULL;
}

static bool CreateTextures(SDL_GPUDevice *device, Uint32 *bytes) {
    *bytes = 0;
    for (Uint32 i = 0; i < PC_MENU_SKIN_COUNT; i++) {
        if (!making.bitmaps[i])
            return SDL_SetError("%s", making.error);
        skin[i].width = (Uint32)cairo_image_surface_get_width(making.bitmaps[i]);
        skin[i].height = (Uint32)cairo_image_surface_get_height(making.bitmaps[i]);
        *bytes += skin[i].width * skin[i].height * 4;
        const SDL_GPUTextureCreateInfo info = { .type = SDL_GPU_TEXTURETYPE_2D,
                                                .format = SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM,
                                                .usage = SDL_GPU_TEXTUREUSAGE_SAMPLER,
                                                .width = skin[i].width,
                                                .height = skin[i].height,
                                                .layer_count_or_depth = 1,
                                                .num_levels = 1,
                                                .sample_count = SDL_GPU_SAMPLECOUNT_1 };
        skin[i].texture = SDL_CreateGPUTexture(device, &info);
        if (!skin[i].texture)
            return false;
    }
    return true;
}

// The pictures' rows one after another, without the bitmaps' padding
static void PackPictures(Uint8 *out) {
    for (Uint32 i = 0; i < PC_MENU_SKIN_COUNT; i++) {
        const Uint8 *row = cairo_image_surface_get_data(making.bitmaps[i]);
        const int stride = cairo_image_surface_get_stride(making.bitmaps[i]);
        for (Uint32 y = 0; y < skin[i].height; y++, row += stride, out += skin[i].width * 4)
            SDL_memcpy(out, row, skin[i].width * 4);
    }
}

// All of them in one upload; nothing waits for it, as what draws them is handed over after it
static bool UploadPictures(SDL_GPUDevice *device) {
    Uint32 bytes;
    if (!CreateTextures(device, &bytes))
        return false;
    const SDL_GPUTransferBufferCreateInfo info = { .usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, .size = bytes };
    SDL_GPUTransferBuffer *upload = SDL_CreateGPUTransferBuffer(device, &info);
    if (!upload)
        return false;
    bool submitted = false;
    Uint8 *mapped = SDL_MapGPUTransferBuffer(device, upload, false);
    if (mapped) {
        PackPictures(mapped);
        SDL_UnmapGPUTransferBuffer(device, upload);
        SDL_GPUCommandBuffer *commands = SDL_AcquireGPUCommandBuffer(device);
        if (commands) {
            SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(commands);
            SDL_GPUTextureTransferInfo source = { .transfer_buffer = upload };
            for (Uint32 i = 0; i < PC_MENU_SKIN_COUNT; i++) {
                const SDL_GPUTextureRegion all = {
                    .texture = skin[i].texture, .w = skin[i].width, .h = skin[i].height, .d = 1
                };
                SDL_UploadToGPUTexture(copy, &source, &all, false);
                source.offset += skin[i].width * skin[i].height * 4;
            }
            SDL_EndGPUCopyPass(copy);
            submitted = SDL_SubmitGPUCommandBuffer(commands);
        }
    }
    SDL_ReleaseGPUTransferBuffer(device, upload);
    return submitted;
}

static SDL_GPUShader *Shader(SDL_GPUDevice *device, SDL_GPUShaderStage stage, const Uint32 *code, size_t size) {
    const bool vertex = stage == SDL_GPU_SHADERSTAGE_VERTEX;
    const SDL_GPUShaderCreateInfo info = { .code = (const Uint8 *)code,
                                           .code_size = size,
                                           .entrypoint = "main",
                                           .format = SDL_GPU_SHADERFORMAT_SPIRV,
                                           .stage = stage,
                                           .num_uniform_buffers = vertex,
                                           .num_samplers = !vertex };
    return SDL_CreateGPUShader(device, &info);
}

// Lays premultiplied pictures over the frame's own pass, whose depth it neither reads nor changes
static SDL_GPUGraphicsPipeline *CreatePipeline(SDL_GPUDevice *device) {
    SDL_GPUShader *vertex = Shader(device, SDL_GPU_SHADERSTAGE_VERTEX, vertexCode, sizeof(vertexCode));
    SDL_GPUShader *fragment = Shader(device, SDL_GPU_SHADERSTAGE_FRAGMENT, fragmentCode, sizeof(fragmentCode));
    SDL_GPUGraphicsPipeline *made = NULL;
    if (vertex && fragment) {
        const SDL_GPUColorTargetDescription target = {
            .format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM,
            .blend_state = { .enable_blend = true,
                             .src_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
                             .dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                             .color_blend_op = SDL_GPU_BLENDOP_ADD,
                             .src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE,
                             .dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA,
                             .alpha_blend_op = SDL_GPU_BLENDOP_ADD }
        };
        const SDL_GPUGraphicsPipelineCreateInfo info = { .vertex_shader = vertex,
                                                         .fragment_shader = fragment,
                                                         .primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST,
                                                         .target_info = { .color_target_descriptions = &target,
                                                                          .num_color_targets = 1,
                                                                          .has_depth_stencil_target = true,
                                                                          .depth_stencil_format =
                                                                              SDL_GPU_TEXTUREFORMAT_D32_FLOAT } };
        made = SDL_CreateGPUGraphicsPipeline(device, &info);
    }
    if (vertex)
        SDL_ReleaseGPUShader(device, vertex);
    if (fragment)
        SDL_ReleaseGPUShader(device, fragment);
    return made;
}

bool PcDexSkin_Init(PcVideo *video) {
    pipeline = CreatePipeline(video->device);
    const SDL_GPUSamplerCreateInfo info = { .min_filter = SDL_GPU_FILTER_LINEAR,
                                            .mag_filter = SDL_GPU_FILTER_LINEAR,
                                            .address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE,
                                            .address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE };
    if (pipeline)
        sampler = SDL_CreateGPUSampler(video->device, &info);
    if (!sampler) {
        PcDexSkin_Destroy(video);
        return false;
    }
    if (!making.basePath)
        PcDexSkin_Prepare();
    FinishPictures();
    const bool uploaded = UploadPictures(video->device);
    for (Uint32 i = 0; i < PC_MENU_SKIN_COUNT; i++) {
        if (making.bitmaps[i])
            cairo_surface_destroy(making.bitmaps[i]);
        making.bitmaps[i] = NULL;
    }
    if (!uploaded)
        PcDexSkin_Destroy(video);
    return uploaded;
}

void PcDexSkin_Destroy(PcVideo *video) {
    FinishPictures();
    // SDL takes NULL for what was never made
    SDL_ReleaseGPUGraphicsPipeline(video->device, pipeline);
    SDL_ReleaseGPUSampler(video->device, sampler);
    pipeline = NULL;
    sampler = NULL;
    for (Uint32 i = 0; i < PC_MENU_SKIN_COUNT; i++) {
        SDL_ReleaseGPUTexture(video->device, skin[i].texture);
        skin[i].texture = NULL;
    }
}

bool PcMenuSkin_Add(PcMenuSkinAsset asset, float x, float y, float width, float height, Uint32 state) {
    if ((unsigned)asset >= PC_MENU_SKIN_COUNT || width <= 0 || height <= 0)
        return false;
    if (PcGx.menu_layer_count >= SDL_arraysize(PcGx.menu_layers)) {
        static bool said;
        if (!said)
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                        "More menu pictures in a frame than it holds: the rest are not drawn");
        said = true;
        return false;
    }
    PcGx.menu_layers[PcGx.menu_layer_count++] =
        (PcMenuSkinLayer){ asset, x + PcUi_OriginX(),        y + PcUi_OriginY(), width, height,
                           state, (Uint8)PcUiSpace_Current() };
    return true;
}

// How a layer is cut from its picture: the part for its state, and the widths of the ends that keep their shape while
// the middle stretches, in the picture's pixels and as drawn. Without ends it is stretched whole.
typedef struct {
    SDL_Rect source;
    int leftCap, rightCap;
    float left, right;
} Cut;

static Cut CutLayer(const PcMenuSkinLayer *layer) {
    const int width = (int)skin[layer->asset].width, height = (int)skin[layer->asset].height;
    const Uint32 state = layer->state & PC_MENU_SKIN_STATE;
    Cut cut = { .source = { 0, 0, width, height } };
    float capScale = 0;
    if (layer->asset == PC_BATTLE_ICON) {
        // Icons are squares side by side
        cut.source = (SDL_Rect){ (int)(state % 22) * height, 0, height, height };
    } else if (layer->asset == PC_BATTLE_KEY) {
        // Keys are too: the first is the empty cap, whose corners stay round when a longer name widens it, and each
        // further one a cap with its own sign
        cut.source = (SDL_Rect){ (int)SDL_min(state, 6u) * height, 0, height, height };
        if (!state) {
            cut.leftCap = cut.rightCap = 6;
            capScale = layer->height / height;
        }
    } else {
        // Every other picture has its states one above another; its ends are the ones hit testing uses, in the
        // SVG's units
        const PcMenuSkinGeometry geometry = PcMenuSkin_GetGeometry(layer->asset);
        cut.source.h = height / (int)geometry.states;
        cut.source.y = (int)(state % geometry.states) * cut.source.h;
        if (geometry.leftCap || geometry.rightCap) {
            const float fromSvg = cut.source.h / geometry.height;
            cut.leftCap = (int)(geometry.leftCap * fromSvg);
            cut.rightCap = (int)(geometry.rightCap * fromSvg);
            capScale = layer->height / cut.source.h;
        }
    }
    cut.left = cut.leftCap * capScale;
    cut.right = cut.rightCap * capScale;
    if (cut.left + cut.right > layer->width) {
        const float fit = layer->width / (cut.left + cut.right);
        cut.left *= fit;
        cut.right *= fit;
    }
    return cut;
}

// Draws columns sx to sx + sw of the layer's part of its picture from x0 to x1. Goes through the same space as the
// port's text and hit shapes, in the group the layer was added in. Ends are rounded, not widths, so that slices stay
// joined at fractional window scales.
static void BlitSlice(SDL_GPUCommandBuffer *commands, SDL_GPURenderPass *pass, const PcUiSpace *space,
                      const PcMenuSkinLayer *layer, const SDL_Rect *source, int sx, int sw, float x0, float x1) {
    const PcViewport scene = space->scene;
    const Uint32 piece = layer->asset;
    float left, top, right, bottom;
    PcUiSpace_ToPixels(space, (PcUiAnchor)layer->anchor, x0, layer->y, &left, &top);
    PcUiSpace_ToPixels(space, (PcUiAnchor)layer->anchor, x1, layer->y + layer->height, &right, &bottom);
    left = roundf(left - scene.x);
    top = roundf(top - scene.y);
    right = roundf(right - scene.x);
    bottom = roundf(bottom - scene.y);
    // The vertex shader's two rectangles: where in the scene, and what of the picture, each as parts of the whole
    const float rects[8] = { left / scene.width,
                             top / scene.height,
                             (right - left) / scene.width,
                             (bottom - top) / scene.height,
                             (float)sx / skin[piece].width,
                             (float)source->y / skin[piece].height,
                             (float)sw / skin[piece].width,
                             (float)source->h / skin[piece].height };
    SDL_PushGPUVertexUniformData(commands, 0, rects, sizeof(rects));
    PcGxVideoCounters.draws++;
    SDL_DrawGPUPrimitives(pass, 6, 1, 0, 0);
}

void PcMenuSkin_Blit(SDL_GPUCommandBuffer *commands, SDL_GPURenderPass *pass, const PcUiSpace *space) {
    const SDL_GPUViewport area = {
        .x = space->scene.x, .y = space->scene.y, .w = space->scene.width, .h = space->scene.height, .max_depth = 1
    };
    SDL_SetGPUViewport(pass, &area);
    SDL_BindGPUGraphicsPipeline(pass, pipeline);
    for (u32 i = 0; i < PcGx.menu_layer_count; i++) {
        const PcMenuSkinLayer *layer = &PcGx.menu_layers[i];
        const Cut cut = CutLayer(layer);
        const SDL_GPUTextureSamplerBinding binding = { skin[layer->asset].texture, sampler };
        SDL_BindGPUFragmentSamplers(pass, 0, &binding, 1);
        const SDL_Rect *source = &cut.source;
        const float end = layer->x + layer->width;
        if (!cut.leftCap && !cut.rightCap) {
            BlitSlice(commands, pass, space, layer, source, source->x, source->w, layer->x, end);
            continue;
        }
        const float middle = layer->x + cut.left, last = end - cut.right;
        BlitSlice(commands, pass, space, layer, source, source->x, cut.leftCap, layer->x, middle);
        BlitSlice(commands, pass, space, layer, source, source->x + cut.leftCap, source->w - cut.leftCap - cut.rightCap,
                  middle, last);
        BlitSlice(commands, pass, space, layer, source, source->x + source->w - cut.rightCap, cut.rightCap, last, end);
    }
}
