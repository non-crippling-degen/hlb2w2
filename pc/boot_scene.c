#include "glyph.h"
#include "dialogue_text.h"
#include "save/box.h"
#include "app/local_tvt/local_tvt_common.h"
#include "save/hollow_rival_savedata.h"
#include "field/player_state.h"
#include "constants/arc.h"
#include "constants/text_banks.h"
#include "gfl/msg.h"
#include "gfl/str.h"
#include "ui_space.h"
#include "boot.h"
#include "start_ui.h"
#include "box_ui.h"
#include "app/bag.h"
#include "app/boot_screens.h"
#include "app/box2.h"
#include "app/cdemo.h"
#include "app/config_panel.h"
#include "app/demo3d.h"
#include "app/event_battle_return.h"
#include "app/game_start.h"
#include "app/name_entry.h"
#include "app/pms_select.h"
#include "app/pokedex.h"
#include "app/pokedex_list.h"
#include "app/pokedex_registration.h"
#include "app/pokelist.h"
#include "app/psel.h"
#include "app/start_menu.h"
#include "app/title.h"
#include "app/townmap.h"
#include "app/local_tvt/local_tvt_util.h"
#include "app/xtransceiver.h"
#include "audio.h"
#include "battle_world/world.h"
#include "battle/battle_proc.h"
#include "battle/trainer_data.h"
#include "constants/battle.h"
#include "battle_ui.h"
#include "constants/flags.h"
#include "constants/items.h"
#include "constants/pokemon.h"
#include "constants/species.h"
#include "constants/zones.h"
#include "demo/evolution_demo.h"
#include "demo/intro.h"
#include "dex_ui.h"
#include "field/encounter.h"
#include "field/event_battle.h"
#include "field/event_battle_lose.h"
#include "field/event_game_clear.h"
#include "field/event_season_banner.h"
#include "field/field.h"
#include "field/field_event.h"
#include "field/subscreen.h"
#include "field/field_3dci.h"
#include "field/field_menu.h"
#include "field/mailsys.h"
#include "field/scrcmd_shop.h"
#include "field/trcard_sys.h"
#include "filesystem.h"
#include "gfl/arc.h"
#include "gfl/bg_sys.h"
#include "gfl/fade.h"
#include "gfl/g3d.h"
#include "gfl/key.h"
#include "gfl/net.h"
#include "gfl/overlay.h"
#include "gfl/proc.h"
#include "gfl/rtc_cache.h"
#include "gfl/g3d.h"
#include "gfl/sound.h"
#include "gfl/std.h"
#include "gfl/tcb.h"
#include "gfl/touchpanel.h"
#include "gfl/ui.h"
#include "gx_backend.h"
#include "menu_ui.h"
#include "naming_ui.h"
#include "overlay_ui.h"
#include "nitro/host_gx.h"
#include "nitro/os.h"
#include "nnsys/g3d.h"
#include "nnsys/gfd.h"
#include "party_ui.h"
#include "pml/personal.h"
#include "pml/poke_party.h"
#include "pml/species_names.h"
#include "save.h"
#include "save/bag.h"
#include "save/c_gear_savedata.h"
#include "save/config.h"
#include "save/event_work.h"
#include "save/high_link.h"
#include "save/player_info.h"
#include "save/pokedex_savedata.h"
#include "settings.h"
#include "system/season.h"
#include "field/event_mapchange.h"
#include "field/field_camera.h"
#include "side_fill.h"
#include "field/event_fly.h"
#include "demo/hall_of_fame_demo.h"
#include "demo/staff_roll.h"
#include "demo/the_end.h"
#include "system/boot_proc.h"
#include "system/brightness.h"
#include "system/game_beacon.h"
#include "system/game_system.h"
#include "system/gfl_use.h"
#include "system/printsys.h"
#include "system/wipe.h"
#include "timing.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "xtransceiver_ui.h"
#include <SDL3/SDL.h>

#include "boot_internal.h"

// What a frame of the game looks like: which of the game's 2D layers, sprites and 3D go where on the canvas, which
// native screen draws over or instead of them, and the widescreen policy of each scene (the workspace's
// 01_architecture/reference.md, "Presentation policies").

// The field's vertices of the last whole frame, shown again while a building's entry leaves the list sparse
static PcGxVertex *fieldVertices;
static u32 fieldVertexCount;
static u32 fieldVertexCapacity;
static u32 fieldSparseFrames;
static u32 fieldCaptureGrace;
static bool fieldCaptureWasActive;

void PcBootScene_Stop(void) {
    SDL_free(fieldVertices);
    fieldVertices = NULL;
    fieldVertexCount = fieldVertexCapacity = 0;
    fieldSparseFrames = 0;
    fieldCaptureGrace = 0;
    fieldCaptureWasActive = false;
}

static void DrawScene(void);
// Test aid: POKEBW2_TEST_TEXTURE_GUARD=1 stops the game with an error if drawing a frame, the port's own panels,
// text and pictures included, changes a byte of the console's texture or palette memory, which is the game's alone.
static void GuardGameTextures(bool after) {
    static u8 *saved;
    static int enabled = -1;
    if (enabled < 0)
        enabled = SDL_getenv("POKEBW2_TEST_TEXTURE_GUARD") != NULL;
    if (!enabled || (!saved && !(saved = SDL_malloc(sizeof(PcGx.textures) + sizeof(PcGx.palettes)))))
        return;
    if (!after) {
        SDL_memcpy(saved, PcGx.textures, sizeof(PcGx.textures));
        SDL_memcpy(saved + sizeof(PcGx.textures), PcGx.palettes, sizeof(PcGx.palettes));
        return;
    }
    for (u32 i = 0; i < sizeof(PcGx.textures) + sizeof(PcGx.palettes) && !PcGx.failed; i++) {
        u8 now = i < sizeof(PcGx.textures) ? PcGx.textures[i] : PcGx.palettes[i - sizeof(PcGx.textures)];
        if (now != saved[i]) {
            PcGx.failed = true;
            SDL_snprintf(PcGx.error, sizeof(PcGx.error), "Drawing changed game %s memory at 0x%x",
                         i < sizeof(PcGx.textures) ? "texture" : "palette",
                         (unsigned)(i < sizeof(PcGx.textures) ? i : i - sizeof(PcGx.textures)));
        }
    }
}
void PcBoot_Draw(void) {
    PcUi_NewFrame();
    PcGlyph_NewFrame();
    PcDialogueText_NewFrame();
    PcBattleWorld_NewFrame();
    GuardGameTextures(false);
    DrawScene();
    PcOverlayUi_DrawHost();
    GuardGameTextures(true);
}
// The films and the 2D sequences keep the console's shape and take as much of the window as that leaves: in one less
// wide than 16:9 the canvas is not its height. Not where the 3D layer is among them, which has a place of its own.
static bool Film(void) {
    const GameProcFunctions *current = GCTX_ProcMgrCurrentFunctions();
    return current == &BOOT_SCREENS_PROC_FUNCTIONS || current == &CDEMO_PROC_FUNCTIONS ||
           current == &STAFF_ROLL_PROC_FUNCTIONS || current == &THE_END_PROC_FUNCTIONS ||
           current == &HALL_OF_FAME_DEMO_PROC_FUNCTIONS;
}
static float FilmSize(void) {
    const PcUiSpace *space = PcUiSpace_Get();
    if (!space->frame.width || !space->frame.height || (PcGxMainDisplay & 0x108) == 0x108)
        return 1;
    float across = (float)space->scene.width / (space->frame.width * (float)PC_PICTURE_WIDTH / PC_CANVAS_WIDTH);
    return SDL_max(SDL_min(across, (float)space->scene.height / space->frame.height), 1.0f);
}
static void EnlargeFilm(u32 first) {
    float size = FilmSize();
    for (u32 i = first; size > 1 && i < PcGx.vertex_count; i++) {
        PcGx.vertices[i].clip[0] *= size;
        PcGx.vertices[i].clip[1] *= size;
        PcUiSpace_FrameClipToScene(PcUiSpace_Get(), &PcGx.vertices[i].clip[0], &PcGx.vertices[i].clip[1]);
        PcGx.vertices[i].polygon |= PC_GX_POLYGON_SCENE_SPACE;
    }
}

// The band behind the player in a cut-in is a model as wide as the console's screen and a little more: in a window
// wider than that reaches, what goes right across the picture is drawn out to its edges
static void WidenBand(void) {
    float reach = 1;
    for (int pass = 0; pass < 2; pass++) {
        for (u32 i = 0; i + 2 < PcGx.vertex_count; i += 3) {
            PcGxVertex *v = &PcGx.vertices[i];
            float left = 0, right = 0;
            if ((v->polygon & (0xc0000000u | PC_GX_POLYGON_UI)) || v[0].clip[3] <= 0 || v[1].clip[3] <= 0 || v[2].clip[3] <= 0)
                continue;
            for (int corner = 0; corner < 3; corner++) {
                left = SDL_min(left, v[corner].clip[0] / v[corner].clip[3]);
                right = SDL_max(right, v[corner].clip[0] / v[corner].clip[3]);
            }
            if (left > -0.6f || right < 0.6f)
                continue;
            if (!pass)
                reach = SDL_min(reach, SDL_min(-left, right));
            for (int corner = 0; pass && corner < 3; corner++)
                v[corner].clip[0] *= 1.02f / reach;
        }
        if (reach >= 1)
            return;
    }
}

// A place that looks out over far country has it on standing pictures, which end just past the sides of the console's
// screen. A wider scene goes on past them: there each is drawn again, turned over about the line it ends on, so that it
// carries on without a seam. The game looks straight along Z in such a place, so only X changes.
// fresh: the vertices are this tick's, and not the last ones shown again, for which the camera has moved on already.
static void CarryPanoramaOn(bool fresh) {
    // Where the pictures stand, set by set: between left and right, and from the farthest to the nearest. Behind the
    // lookout's mountains, clouds and trees there is a wider plain sky.
    static const struct {
        u16 zone;
        float left, right, farthest, nearest;
    } sets[] = { { ZONE_ASPERTIA_CITY, 66, 1066, 10660, 10670 }, { ZONE_ASPERTIA_CITY, 112, 1031, 10684, 10692 },
                 { ZONE_ASPERTIA_CITY, 112, 1031, 10705, 10713 }, { ZONE_ASPERTIA_CITY, 112, 1031, 10723, 10731 },
                 { ZONE_ASPERTIA_CITY, 112, 1031, 10780, 10788 } };
    // A sheet of haze hangs before them, leaning away, its ends cut to the console's screen: these are drawn out
    enum { HAZE_LEFT = 112, HAZE_RIGHT = 865, HAZE_END = 992, HAZE_FARTHEST = 10740, HAZE_NEAREST = 11057, HAZE_REACH = 1000 };
    const u32 zone = PlayerState_GetZoneID(GSYS_GetPlayerState(g_GameSystem));
    FieldCamera *camera = Field_GetCameraSystem(GSYS_GetField(g_GameSystem));
    bool any = false;
    for (u32 set = 0; set < SDL_arraysize(sets); set++)
        any = any || sets[set].zone == zone;
    static float view[4][3], across, up;
    if (!any || !camera) {
        across = 0;
        return;
    }
    if (fresh) {
        GFL_G3DCameraFlush(FieldCamera_GetG3DCamera(camera));
        for (int i = 0; i < 12; i++)
            view[i / 3][i % 3] = NNS_G3dGlb.cameraMtx.m[i / 3][i % 3] / 4096.0f;
        across = NNS_G3dGlb.projMtx.m[0][0] / 4096.0f * PcGx.projection_scale_x;
        up = NNS_G3dGlb.projMtx.m[1][1] / 4096.0f * PcGx.projection_scale_y;
    }
    if (view[0][0] < 0.999f || across <= 0 || up <= 0)
        return;
    const u32 count = PcGx.vertex_count;
    for (u32 i = 0; i + 2 < count; i += 3) {
        PcGxVertex *from = &PcGx.vertices[i];
        float x[3], left = 1e9f, right = -1e9f, bottom = 1e9f, top = -1e9f, farthest = 1e9f, nearest = -1e9f;
        for (int corner = 0; corner < 3; corner++) {
            const float *clip = from[corner].clip;
            const float eyeY = (clip[1] - clip[3] * PcGx.projection_shift_y) / up - view[3][1], eyeZ = -clip[3] - view[3][2];
            const float y = view[1][1] * eyeY + view[1][2] * eyeZ;
            x[corner] = clip[0] / across - view[3][0];
            left = SDL_min(left, x[corner]);
            right = SDL_max(right, x[corner]);
            bottom = SDL_min(bottom, y);
            top = SDL_max(top, y);
            const float z = view[2][1] * eyeY + view[2][2] * eyeZ;
            farthest = SDL_min(farthest, z);
            nearest = SDL_max(nearest, z);
        }
        if (zone == ZONE_ASPERTIA_CITY && farthest > HAZE_FARTHEST && nearest < HAZE_NEAREST && right - left > 70 && top - bottom > 30 &&
            nearest - farthest > 30 && left > HAZE_LEFT - 1 && right < HAZE_END + 1) {
            for (int corner = 0; corner < 3; corner++)
                if (x[corner] < HAZE_LEFT + 1 || x[corner] > HAZE_RIGHT)
                    from[corner].clip[0] += (x[corner] > HAZE_RIGHT ? HAZE_REACH : -HAZE_REACH) * across;
            continue;
        }
        // The pictures are the only things so wide and so high where they stand: the ground is flat, a tree narrow
        u32 set = 0;
        while (set < SDL_arraysize(sets) && (sets[set].zone != zone || farthest < sets[set].farthest || nearest > sets[set].nearest))
            set++;
        if (set == SDL_arraysize(sets) || right - left < 64 || top - bottom < 20 || left < sets[set].left - 1 || right > sets[set].right + 1)
            continue;
        for (int side = 0; side < 2 && PcGx.vertex_count + 3 <= PC_GX_MAX_VERTICES; side++) {
            const float edge = side ? sets[set].right : sets[set].left;
            for (int corner = 2; corner >= 0; corner--) { // turned over, so wound the other way
                PcGxVertex *to = &PcGx.vertices[PcGx.vertex_count++];
                *to = from[corner];
                to->clip[0] += 2 * (edge - x[corner]) * across;
            }
        }
    }
}

// The place's name comes in on two bands, one at the console's top and one at its bottom. In a window taller than the
// frame each stands at the scene's own edge: what is drawn from first on goes up from the middle, or down.
static float BannerRise(void) {
    const PcUiSpace *space = PcUiSpace_Get();
    return space->frame.height ? (float)space->scene.height / space->frame.height - 1 : 0;
}
static void SpreadBanner(u32 first) {
    float rise = BannerRise();
    for (u32 i = first; rise > 0 && i + 2 < PcGx.vertex_count; i += 3) {
        PcGxVertex *v = &PcGx.vertices[i];
        bool up = v[0].clip[1] + v[1].clip[1] + v[2].clip[1] > 0;
        for (int corner = 0; corner < 3; corner++) {
            v[corner].clip[1] += up ? rise : -rise;
            PcUiSpace_FrameClipToScene(PcUiSpace_Get(), &v[corner].clip[0], &v[corner].clip[1]);
            v[corner].polygon |= PC_GX_POLYGON_SCENE_SPACE;
        }
    }
}
// A part of the banner's layer, its upper and its lower half each by itself
static void BannerRegion(PcViewport viewport, SDL_FRect source) {
    u32 first = PcGx.vertex_count;
    for (int half = 0; half < 2; half++)
        PcGx_DrawBackgroundRegion(0, (PcViewport){ viewport.x, viewport.y + half * viewport.height / 2, viewport.width, viewport.height / 2 },
                                  (SDL_FRect){ source.x, source.y + half * source.h / 2, source.w, source.h / 2 }, 1u << 3);
    SpreadBanner(first);
}

static void DrawScene(void) {
    PcViewport scene = { PC_PICTURE_X, 0, PC_PICTURE_WIDTH, PC_CANVAS_HEIGHT };
    // The name entry is drawn whole by the port, from the game's own keyboard
    if (PcNamingUi_Draw() || PcStartUi_Draw() || PcBoxUi_DrawSearch())
        return;
    BOOL calling = PcXtransceiverUi_IsActive();
    if (PcBoxUi_IsActive())
        scene = PcBoxUi_Scene;
    if (calling)
        scene.x = 0; // Leave the right edge free for contacts and topics without scaling the video.
    GFL_G3DSysCheckSwapBuffers();
    // The field process briefly yields during building entry while its captured BG2 remains on screen.
    BOOL fieldScene =
        GCTX_ProcMgrCurrentFunctions() == &FIELDMAP_PROC_FUNCS || (fieldCaptureWasActive && PcGx_WideCaptureActive());
    BOOL fieldReady = fieldScene && g_GameSystem != NULL && GSYS_GetField(g_GameSystem) != NULL &&
                      Field_CheckMapLoadFinished(GSYS_GetField(g_GameSystem));
    bool wideCapture = fieldScene && PcGx_WideCaptureActive();
    if (!fieldScene) {
        fieldCaptureWasActive = false;
        fieldCaptureGrace = 0;
    } else if (wideCapture) {
        fieldCaptureWasActive = true;
        fieldCaptureGrace = 0;
    } else if (fieldCaptureWasActive) {
        fieldCaptureWasActive = false;
        fieldCaptureGrace = 24;
    } else if (fieldCaptureGrace) {
        fieldCaptureGrace--;
    }
    bool fresh = false;
    if (fieldReady) {
        // The 3D list briefly loses field actors as the captured building scene is released.
        bool sparse = fieldVertexCount && PcGx.vertex_count < fieldVertexCount &&
                      (fieldCaptureGrace || PcGx.vertex_count * 2 < fieldVertexCount) &&
                      fieldSparseFrames < (fieldCaptureGrace ? 4u : 2u);
        fresh = PcGx.vertex_count && !sparse;
        if (fresh) {
            fieldSparseFrames = 0;
            if (PcGx.vertex_count > fieldVertexCapacity) {
                PcGxVertex *vertices = SDL_realloc(fieldVertices, PcGx.vertex_count * sizeof(*fieldVertices));
                if (vertices) {
                    fieldVertices = vertices;
                    fieldVertexCapacity = PcGx.vertex_count;
                }
            }
            if (PcGx.vertex_count <= fieldVertexCapacity) {
                fieldVertexCount = PcGx.vertex_count;
                SDL_memcpy(fieldVertices, PcGx.vertices, fieldVertexCount * sizeof(*fieldVertices));
            }
        } else if (fieldVertexCount) {
            if (PcGx.vertex_count)
                fieldSparseFrames++;
            SDL_memcpy(PcGx.vertices, fieldVertices, fieldVertexCount * sizeof(*fieldVertices));
            PcGx.vertex_count = fieldVertexCount;
        }
    } else {
        fieldVertexCount = 0;
        fieldSparseFrames = 0;
    }
    if (fieldReady && PcGx.vertex_count)
        CarryPanoramaOn(fresh);
    PcGx.composite_scene = true;
    PcGx.scene_viewport = PcGx.wide_scene || PcGx.edge_extend ? (PcViewport){ 0, 0, PC_CANVAS_WIDTH, PC_CANVAS_HEIGHT } : scene;
    BOOL battleScene = PcBattleUi_IsActive();
    bool seasonBanner = EventSeasonBanner_IsNativeActive();
    bool placeBanner = fieldReady && FieldPlaceName_IsNativeActive(Field_GetPlaceName(GSYS_GetField(g_GameSystem)));
    const bool spread = placeBanner && !seasonBanner && BannerRise() > 0;
    // BG1 carries the lower edge of the original pull-down menu; BG1 and BG2 the shop's own windows.
    unsigned fieldLayers =
        fieldScene && PcOverlayUi_ShopOpen() ? 9 : fieldScene && FieldMenu_IsOpenNative() ? 15 & ~(1u << 1) : 15;
    if (spread)
        fieldLayers &= ~(1u << 3); // drawn by itself, in two halves
    if (battleScene) {
        PcBattleWorld_Compose();
        // BG0 is the arena. Messages and gauges are composed from their original live state below.
    } else if (wideCapture) {
        // While the place behind a door is made ready the game has its 3D layer off, and only the street it captured
        // shows: the room must not appear before its fade begins
        if (!(PcGxMainDisplay & (1u << 8)))
            PcGx.vertex_count = 0;
        else if (Fld3DCi_IsNativeSceneActive())
            WidenBand();
        PcGx_DrawBackgroundLayers(0, scene, 256, 192, fieldLayers & ~(1u << 2));
        u32 first = PcGx.vertex_count;
        PcGx_DrawBackgroundLayers(0, (PcViewport){ 0, 0, PC_CANVAS_WIDTH, PC_CANVAS_HEIGHT }, PC_CANVAS_WIDTH,
                                  PC_CANVAS_HEIGHT, 1u << 2);
        u32 blend = PcGxRegisters[0].words[20];
        if ((blend & (REG_G2_BLDCNT_EFFECT_MASK | GX_BLEND_PLANEMASK_BG2)) ==
            (REG_G2_BLDCNT_EFFECT_ALPHA | GX_BLEND_PLANEMASK_BG2)) {
            float alpha = SDL_min((blend >> 16) & 31u, 16u) / 16.0f;
            for (u32 i = first; i < PcGx.vertex_count; i++)
                PcGx.vertices[i].color[3] = alpha;
        }
        for (u32 i = first; i < PcGx.vertex_count; i++) {
            PcGx.vertices[i].polygon |= PC_GX_POLYGON_WIDE_CAPTURE;
            // Over the whole scene, as it was taken
            const PcUiSpace *space = PcUiSpace_Get();
            if (!space->frame.width || !space->frame.height)
                continue;
            const float across = (float)space->scene.width / space->frame.width, down = (float)space->scene.height / space->frame.height;
            PcGxVertex *vertex = &PcGx.vertices[i];
            vertex->uv[0] = PC_CANVAS_WIDTH / 2 + (vertex->uv[0] - PC_CANVAS_WIDTH / 2) * across;
            vertex->uv[1] = PC_CANVAS_HEIGHT / 2 + (vertex->uv[1] - PC_CANVAS_HEIGHT / 2) * down;
            vertex->clip[0] *= across;
            vertex->clip[1] *= down;
            PcUiSpace_FrameClipToScene(space, &vertex->clip[0], &vertex->clip[1]);
            vertex->polygon |= PC_GX_POLYGON_SCENE_SPACE;
        }
    } else if (fieldScene && Fld3DCi_IsNativeSceneActive()) {
        PcGx_DrawBackgroundLayers(0, (PcViewport){ 0, 0, PC_CANVAS_WIDTH, PC_CANVAS_HEIGHT }, 256, 192, fieldLayers);
    } else if (fieldScene)
        PcGx_DrawBackgroundLayers(0, scene, 256, 192, fieldLayers);
    else if (PcOverlayUi_HasStarterPrompt()) {
        // BG1 and BG2 contain the starter window, text and answers drawn by the overlay.
        PcGx_DrawBackgroundLayers(0, scene, 256, 192, (1u << 0) | (1u << 3));
    } else if (GCTX_ProcMgrCurrentFunctions() == &PselProcFunctions) {
        PcGx_DrawBackgroundLayers(0, scene, 256, 192, (1u << 0) | (1u << 3));
    } else if (PcBoxUi_IsActive()) {
        // The box's wallpaper, then its frames and windows, join the port's own pass, each at a depth of its own,
        // so that the port's panels can lie between them. Its fixed frame (BG2) is the port's to draw.
        // Of the box's own screen only its wallpaper is drawn, behind the port's cells: the port draws the rest
        // from the game's state (pc/box_ui.c)
        u32 first = PcGx.vertex_count;
        PcGx_DrawBackgroundLayers(0, scene, 256, 192, 1u << 3);
        for (u32 i = first; i < PcGx.vertex_count; i++) {
            PcGx.vertices[i].polygon |= PC_GX_POLYGON_UI;
            PcBoxUi_PlaceWallpaper(&PcGx.vertices[i]);
            PcGx.vertices[i].clip[2] = -0.38f;
            PcUiSpace_FrameClipToScene(PcUiSpace_Get(), &PcGx.vertices[i].clip[0], &PcGx.vertices[i].clip[1]);
        }
    } else {
        u32 first = PcGx.vertex_count;
        PcGx_DrawBackgroundsInViewport(0, scene, 256, 192);
        // The introduction's picture is carried to the scene's edges as it is drawn (PcGx.edge_extend); the port
        // fills the sides that a film leaves
        if (Film()) {
            EnlargeFilm(first);
            PcSideFill_Draw(PcBoot_Ticks(), FilmSize());
        }
    }
    if (spread)
        BannerRegion(scene, (SDL_FRect){ 0, 0, 256, 192 });
    if (seasonBanner || placeBanner) {
        // Repeat the location pattern into the margins; the season splash extends its plain edge pixels.
        float edgeWidth = seasonBanner ? 0 : scene.x * 256.0f / scene.width;
        const SDL_FRect sources[2] = { { seasonBanner ? 0 : 256 - edgeWidth, 0, edgeWidth, 192 }, { seasonBanner ? 255 : 0, 0, edgeWidth, 192 } };
        const unsigned right = scene.x + scene.width;
        const PcViewport margins[2] = { { 0, 0, scene.x, PC_CANVAS_HEIGHT }, { right, 0, PC_CANVAS_WIDTH - right, PC_CANVAS_HEIGHT } };
        for (int side = 0; side < 2; side++)
            if (spread)
                BannerRegion(margins[side], sources[side]);
            else
                PcGx_DrawBackgroundRegion(0, margins[side], sources[side], 1u << 3);
        // A window wider than 16:9 has more beside the frame: the same margin again and again out to the scene's
        // edge (the splash's plain colour, the banner's pattern), still the game's picture and faded as it is, but
        // placed in the scene's rectangle (PC_GX_POLYGON_SCENE_SPACE)
        const PcUiSpace *space = PcUiSpace_Get();
        const float beyond = space->frame.width ? ((float)space->scene.width - space->frame.width) / space->frame.width : 0;
        const float margin = 2.0f * scene.x / PC_CANVAS_WIDTH;
        for (int tile = 1; beyond > 0 && margin > 0 && (tile - 1) * margin < beyond; tile++)
            for (int side = 0; side < 2; side++) {
                u32 first = PcGx.vertex_count;
                PcGx_DrawBackgroundRegion(0, margins[side], sources[side], 1u << 3);
                for (u32 i = first; i < PcGx.vertex_count; i++) {
                    PcGx.vertices[i].clip[0] += (side ? tile : -tile) * margin * PcGx.vertices[i].clip[3];
                    PcUiSpace_FrameClipToScene(space, &PcGx.vertices[i].clip[0], &PcGx.vertices[i].clip[1]);
                    PcGx.vertices[i].polygon |= PC_GX_POLYGON_SCENE_SPACE;
                }
            }
    }
    // The starter's hand is a sprite, which the port's pointer stands in for
    if (!battleScene && !PcOverlayUi_ShopOpen() && GCTX_ProcMgrCurrentFunctions() != &PselProcFunctions && !PcBoxUi_IsActive()) {
        u32 first = PcGx.vertex_count;
        if (placeBanner && !seasonBanner) {
            PcGx_DrawBannerObjects(0, scene);
            SpreadBanner(first);
        } else
            PcGx_DrawObjects(0, scene);
        if (Film())
            EnlargeFilm(first);
        // The box's sprites (its Pokémon, the hand, the arrows) go over the port's panels and their text, as they
        // did over the game's, and under a question of the port's. They keep their order among themselves, which
        // is what puts a picked Pokémon over its outline: their depths, from 0.495 back, are pressed into a thin band
        for (u32 i = first; PcBoxUi_IsActive() && i < PcGx.vertex_count; i++) {
            PcGx.vertices[i].polygon |= PC_GX_POLYGON_UI;
            PcGx.vertices[i].clip[2] = -0.629f + (PcGx.vertices[i].clip[2] - 0.495f) * 0.05f;
            PcUiSpace_FrameClipToScene(PcUiSpace_Get(), &PcGx.vertices[i].clip[0], &PcGx.vertices[i].clip[1]);
        }
    }
    if (GCTX_ProcMgrCurrentFunctions() == &CONFIG_PANEL_PROC_FUNCTIONS ||
        GCTX_ProcMgrCurrentFunctions() == &PSTATUS_PROC_FUNCTIONS ||
        GCTX_ProcMgrCurrentFunctions() == &BAG_PROC_FUNCTIONS) {
        PcViewport menu = { 208, 18, 160, 120 };
        PcGx_DrawBackgroundsInViewport(1, menu, 256, 192);
        PcGx_DrawObjects(1, menu);
    }
    if (GCTX_ProcMgrCurrentFunctions() == &TITLE_PROC_FUNCTIONS) {
        // The original lower-screen logo and prompt become an overlay on the animated title scene.
        // Its own prompt is a sprite, which the port's stands in for.
        u32 first = PcGx.vertex_count;
        PcGx_DrawBackgroundLayers(1, scene, 256, 192, (1u << 1) | (1u << 3));
        for (u32 i = first; i < PcGx.vertex_count; i++)
            PcGx.vertices[i].clip[2] -= 0.4f;
        if (PcTitleUi_Draw())
            return;
    }
    if (battleScene && PcBattleUi_Draw())
        return;
    if (calling && PcXtransceiverUi_Draw())
        return;
    if (PcOverlayUi_Draw() || PcBoxUi_Draw())
        return;
    bool partyDrawn = PcPartyUi_Draw();
    bool menuDrawn = PcMenuUi_Draw();
    if (!partyDrawn && !menuDrawn)
        PcDexUi_Draw();
    PcBoot_DexFirstFrame();
    int wipeType;
    float wipeProgress;
    if (fieldScene && GFL_WipeGetHostState(&wipeType, &wipeProgress)) {
        u32 first = PcGx.vertex_count;
        PcUi_Quad(0, 0, PC_UI_WIDTH, PC_UI_HEIGHT, -0.99f, 0, 0, 0, 0, 0, 0, 1, 1);
        for (u32 i = first; i < PcGx.vertex_count; i++)
            PcGx.vertices[i].polygon |= PC_GX_POLYGON_WIPE;
    }
}
