#include "glyph.h"
#include "dialogue_text.h"
#include "save/box.h"
#include "app/local_tvt/local_tvt_common.h"
#include "save/hollow_rival_savedata.h"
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
#include "ball_throw/ball_throw.h"
#include "battle_world/world.h"
#include "battle/battle_proc.h"
#include "battle/trainer_data.h"
#include "constants/battle.h"
#include "battle_menu.h"
#include "battle_ui.h"
#include "scene_speech.h"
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
#include "field_windows.h"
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
#include "menu_apps.h"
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
#include "scenery/scenery.h"
#include "screens/screens.h"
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
// Of those, how many the game drew: the scenery past its picture is the port's (pc/scenery)
static u32 fieldGameVertexCount;
static u32 fieldVertexCapacity;
static u32 fieldSparseFrames;
static u32 fieldCaptureGrace;
static bool fieldCaptureWasActive;

void PcBootScene_Stop(void) {
    SDL_free(fieldVertices);
    fieldVertices = NULL;
    fieldVertexCount = fieldVertexCapacity = 0;
    PcScenery_Stop();
    fieldSparseFrames = 0;
    fieldCaptureGrace = 0;
    fieldCaptureWasActive = false;
}

extern const GameProcFunctions EGG_DEMO_PROC_FUNCTIONS;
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
// The films and the 2D sequences keep the console's shape and take as much of the window as that leaves
static bool Film(void) {
    const GameProcFunctions *current = GCTX_ProcMgrCurrentFunctions();
    return current == &BOOT_SCREENS_PROC_FUNCTIONS || current == &CDEMO_PROC_FUNCTIONS ||
           current == &STAFF_ROLL_PROC_FUNCTIONS || current == &THE_END_PROC_FUNCTIONS ||
           current == &HALL_OF_FAME_DEMO_PROC_FUNCTIONS;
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

// The flight over the country that opens the story was made for the console's screen: a wider scene sees past the ends of
// its sky, its mountains and its land. All of it goes on turned over, each part about the line that it ends on.
static void CarryFlightOn(void) {
    static const struct {
        float nearest, left, right;
    } parts[] = { { -48, -70.26f, 29.83f }, { -42, -65.66f, 26.33f }, { -8, -65.6f, 25.6f }, { 1e9f, -38.4f, 38.4f } };
    enum { SKY, MOUNTAINS, COUNTRY, TOWN };
    enum { HAZE_ID = 5, HAZE_LEFT = -65, HAZE_RIGHT = 9, HAZE_REACH = 100 };
    const PcUiSpace *space = PcUiSpace_Get();
    const float across = PcGx.first_projection[0][0] * PcGx.projection_scale_x, up = PcGx.first_projection[1][1] * PcGx.projection_scale_y;
    if (space->scene.width <= space->frame.width || across <= 0 || up <= 0)
        return;
    float view[4][3];
    for (int i = 0; i < 12; i++)
        view[i / 3][i % 3] = NNS_G3dGlb.cameraMtx.m[i / 3][i % 3] / 4096.0f;
    if (view[0][0] < 0.999f)
        return;
    const u32 count = PcGx.vertex_count;
    bool flight = false; // told by the sky, which no other of these scenes has
    for (int pass = 0; pass < 2; pass++) {
        for (u32 i = 0; i + 2 < count; i += 3) {
            const PcGxVertex *from = &PcGx.vertices[i];
            float x[3], left = 1e9f, right = -1e9f, nearest = -1e9f;
            for (int corner = 0; corner < 3; corner++) {
                const float *clip = from[corner].clip;
                x[corner] = clip[0] / across - view[3][0];
                left = SDL_min(left, x[corner]);
                right = SDL_max(right, x[corner]);
                // The camera may have tilted a little since: good to a few steps
                nearest = SDL_max(nearest, view[2][1] * (clip[1] / up - view[3][1]) + view[2][2] * (-clip[3] - view[3][2]));
            }
            int part = 0;
            while (nearest > parts[part].nearest)
                part++;
            if (part == SKY && left > -66 && right < 27)
                part = MOUNTAINS;
            else if (part == TOWN && left < parts[TOWN].left - 1)
                part = COUNTRY;
            if (!pass) {
                flight = flight || (part == SKY && SDL_fabsf(left - parts[SKY].left) < 0.1f && right - left > 50);
                continue;
            }
            // The haze before the mountains is a sheet with ends cut to the console's screen: these are drawn out
            if (part != TOWN && (from->polygon >> 24 & 63) == HAZE_ID) {
                for (int corner = 0; corner < 3; corner++)
                    if (x[corner] < HAZE_LEFT || x[corner] > HAZE_RIGHT)
                        PcGx.vertices[i + corner].clip[0] += (x[corner] > HAZE_RIGHT ? HAZE_REACH : -HAZE_REACH) * across;
                continue;
            }
            for (int side = 0; side < 2 && PcGx.vertex_count + 3 <= PC_GX_MAX_VERTICES; side++)
                for (int corner = 2; corner >= 0; corner--) { // turned over, so wound the other way
                    PcGxVertex *to = &PcGx.vertices[PcGx.vertex_count++];
                    *to = from[corner];
                    to->clip[0] += 2 * ((side ? parts[part].right : parts[part].left) - x[corner]) * across;
                }
        }
        if (!flight)
            return;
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
// The banner's layer in the console's picture, its upper and its lower half each by itself
static void BannerPicture(PcViewport scene) {
    u32 first = PcGx.vertex_count;
    for (unsigned half = 0; half < 2; half++)
        PcGx_DrawBackgroundRegion(0, (PcViewport){ scene.x, half * scene.height / 2, scene.width, scene.height / 2 },
                                  (SDL_FRect){ 0, half * 96.0f, 256, 96 }, 1u << 3);
    SpreadBanner(first);
}

// What some of the game's 2D layers have at the sides of its picture goes on to the scene's edges, in one piece at each
// side. A plain colour or a letterbox's bars run on level from the last pixel. The banner's dots go on as the console
// repeats its layers, every 256 pixels, so that they keep their step; its upper and its lower half may stand apart.
// The hair more of height settles which row a pixel on the line between two takes, as in the picture itself.
static void CarrySides(unsigned layers, bool dots, bool halves) {
    const PcUiSpace *space = PcUiSpace_Get();
    if (!space->frame.width)
        return;
    const float side = (float)PC_PICTURE_WIDTH / PC_CANVAS_WIDTH * PcGx.picture_scale, edge = (float)space->scene.width / space->frame.width;
    const float across = dots ? (edge / side - 1) * 128 : 0;
    const int rows = halves ? 96 : 192;
    for (int right = 0; edge > side && right < 2; right++)
        for (int top = 0; top < 192; top += rows) {
            u32 first = PcGx.vertex_count;
            const u32 height = PC_CANVAS_HEIGHT * rows / 192;
            PcGx_DrawBackgroundRegion(0, (PcViewport){ 0, top ? height : 0, PC_CANVAS_WIDTH, height },
                                      (SDL_FRect){ right ? (dots ? 256 : 255) : -across, top - 1.0f / 256, across, rows + 2.0f / 256 }, layers);
            for (u32 i = first; i < PcGx.vertex_count; i++) {
                PcGxVertex *vertex = &PcGx.vertices[i];
                const bool outer = right == (vertex->clip[0] > 0);
                vertex->clip[0] = (right ? 1 : -1) * (outer ? edge : side);
                vertex->clip[1] *= PcGx.picture_scale;
                if (halves)
                    continue;
                PcUiSpace_FrameClipToScene(space, &vertex->clip[0], &vertex->clip[1]);
                vertex->polygon |= PC_GX_POLYGON_SCENE_SPACE;
            }
            if (halves)
                SpreadBanner(first);
        }
}

// The shutters that open on an evolution and a hatching are sprites across the whole picture, the same from side to side:
// those at its sides go on to the scene's edges
static void CarryShutters(u32 first) {
    const PcUiSpace *space = PcUiSpace_Get();
    if (!space->frame.width)
        return;
    const float side = (float)PC_PICTURE_WIDTH / PC_CANVAS_WIDTH * PcGx.picture_scale, edge = (float)space->scene.width / space->frame.width;
    for (u32 i = first; edge > side && i < PcGx.vertex_count; i++) {
        PcGxVertex *vertex = &PcGx.vertices[i];
        vertex->clip[0] *= PcGx.picture_scale;
        vertex->clip[1] *= PcGx.picture_scale;
        if (SDL_fabsf(vertex->clip[0]) > side - 0.001f)
            vertex->clip[0] = vertex->clip[0] < 0 ? -edge : edge;
        PcUiSpace_FrameClipToScene(space, &vertex->clip[0], &vertex->clip[1]);
        vertex->polygon |= PC_GX_POLYGON_SCENE_SPACE;
    }
}

// The sprites an effect lays over the battle's 3D scene: the ball a Pokémon has gone into with its shadow, and what some
// moves show. The game puts them where a point of the scene falls on the console's screen, so they go through the same
// widening and raising as the scene. The other sprites are the gauges, which the port draws itself; the effects' are
// known by their palettes, rows 10 to 12 (BtlvClact_AddActorEx).
static void EffectActors(void) {
    u32 first = PcGx.vertex_count, kept = first;
    PcGx_DrawObjects(0, (PcViewport){ 0, 0, PC_CANVAS_WIDTH, PC_CANVAS_HEIGHT });
    for (u32 i = first; i < PcGx.vertex_count; i += 6) {
        GXOamAttr oam;
        SDL_memcpy(&oam, PcGx2D[0].oam + (PcGx.vertices[i].texture & 0xff) * sizeof(oam), sizeof(oam));
        if (oam.cParam < 10 || oam.cParam > 12)
            continue;
        for (u32 j = 0; j < 6; j++) {
            PcGxVertex vertex = PcGx.vertices[i + j];
            vertex.clip[0] *= PcGx.projection_scale_x;
            vertex.clip[1] = vertex.clip[1] * PcGx.projection_scale_y + PcGx.projection_shift_y;
            vertex.polygon |= PC_GX_POLYGON_SCENE_SPACE;
            PcGx.vertices[kept++] = vertex;
        }
    }
    PcGx.vertex_count = kept;
}

static void DrawScene(void) {
    PcViewport scene = { PC_PICTURE_X, 0, PC_PICTURE_WIDTH, PC_CANVAS_HEIGHT };
    const bool film = Film();
    const bool demo = GCTX_ProcMgrCurrentFunctions() == &gDemo3DProcFunctions;
    // A Pokémon that evolves and an Egg that hatches stand in a place of 3D behind a letterbox
    const bool change = GCTX_ProcMgrCurrentFunctions() == &EVOLUTION_DEMO_PROC_FUNCTIONS || GCTX_ProcMgrCurrentFunctions() == &EGG_DEMO_PROC_FUNCTIONS;
    // The page of a Pokémon just caught, and the plain colour behind it when its nickname is asked
    const bool caught = GCTX_ProcMgrCurrentFunctions() == &POKEDEX_REGISTRATION_PROC_FUNCTIONS;
    PcGx.picture_scale = film || demo || change || caught || PcGx.edge_extend ? PcUiSpace_PictureScale(PcUiSpace_Get()) : 1;
    // The name entry is drawn whole by the port, from the game's own keyboard
    if (PcNamingUi_Draw() || PcStartUi_Draw() || PcBoxUi_DrawSearch())
        return;
    const bool calling = PcXtransceiverUi_IsActive();
    if (PcBoxUi_IsActive())
        scene = PcBoxUi_Scene;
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
    if (fieldReady) {
        // The 3D list briefly loses field actors as the captured building scene is released.
        bool sparse = fieldVertexCount && PcGx.vertex_count < fieldGameVertexCount &&
                      (fieldCaptureGrace || PcGx.vertex_count * 2 < fieldGameVertexCount) &&
                      fieldSparseFrames < (fieldCaptureGrace ? 4u : 2u);
        if (PcGx.vertex_count && !sparse) {
            fieldSparseFrames = 0;
            fieldGameVertexCount = PcGx.vertex_count;
            PcScenery_Draw();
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
    if (demo)
        CarryFlightOn();
    PcGx.composite_scene = true;
    PcGx.scene_viewport = PcGx.wide_scene || PcGx.edge_extend ? (PcViewport){ 0, 0, PC_CANVAS_WIDTH, PC_CANVAS_HEIGHT } : scene;
    if (PcMenu_DrawTwoScreens() || PcPokestar_DrawCinema())
        return;
    if (calling) {
        PcXtransceiverUi_Draw();
        return;
    }
    PcOverlayUi_Prepare();
    BOOL battleScene = PcBattleUi_IsActive();
    bool seasonBanner = EventSeasonBanner_IsNativeActive();
    bool placeBanner = fieldReady && FieldPlaceName_IsNativeActive(Field_GetPlaceName(GSYS_GetField(g_GameSystem)));
    // A scene of the story can have the same layer for the bars of a letterbox
    const bool bars = fieldReady && !wideCapture && !placeBanner && !seasonBanner && (PcGxMainDisplay & (1u << 11));
    const bool spread = (placeBanner || bars) && !seasonBanner && BannerRise() > 0;
    // BG1 carries the lower edge of the original pull-down menu; BG1 and BG2 the shop's own windows.
    unsigned fieldLayers =
        fieldScene && PcOverlayUi_ShopOpen() ? 9 : fieldScene && FieldMenu_IsOpenNative() ? 15 & ~(1u << 1) : 15;
    if (spread)
        fieldLayers &= ~(1u << 3); // drawn by itself, in two halves
    PcViewport lower;
    const bool lowerShown = PcMenu_FieldLowerScreen(&lower);
    // Over a question on the lower screen the game lays a strip that points down to it: here it stands on the field itself
    if (lowerShown && PcMenu_LowerScreenAsks())
        fieldLayers &= ~(1u << 1 | 1u << 2);
    if (battleScene) {
        PcBattleWorld_Compose();
        // BG0 is the arena. Messages and gauges are composed from their original live state below.
        if (!PcThrow_Active())
            EffectActors();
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
        PcGx_DrawBackgroundLayers(0, scene, 256, 192, 31 & ~PcSceneSpeech_HiddenLayers());
        if (demo) // the letterbox over some of the 3D scenes
            CarrySides(1u << 1, false, false);
        if (change)
            CarrySides(1u << 2, false, false);
        if (caught) {
            // Behind the page a grid moves on the first layer; later the second has a plain colour
            const bool page = PcGxMainDisplay & (1u << 10);
            CarrySides(page ? 1u << 2 : 1u << 1, false, false);
            if (page)
                CarrySides(1u << 0, true, false);
        }
        // The introduction's picture is carried to the scene's edges as it is drawn (PcGx.edge_extend); the port
        // fills the sides that a film leaves
        if (film)
            PcSideFill_Draw(PcBoot_Ticks(), (float)PC_PICTURE_WIDTH / PC_CANVAS_WIDTH * PcGx.picture_scale, PcGx.picture_scale);
    }
    if (spread)
        BannerPicture(scene);
    if (seasonBanner) {
        // The splash is a word on a plain colour, which goes on to every edge
        CarrySides(1u << 3, false, false);
        const PcUiSpace *space = PcUiSpace_Get();
        for (int below = 0; BannerRise() > 0 && below < 2; below++) {
            u32 first = PcGx.vertex_count;
            PcGx_DrawBackgroundRegion(0, (PcViewport){ 0, 0, PC_CANVAS_WIDTH, PC_CANVAS_HEIGHT }, (SDL_FRect){ 0, below ? 191 : 0, 256, 0 }, 1u << 3);
            for (u32 i = first; i < PcGx.vertex_count; i++) {
                const float out = 1 + BannerRise() * (PcGx.vertices[i].clip[1] + 1) / 2;
                PcGx.vertices[i].clip[1] = below ? -out : out;
                PcUiSpace_FrameClipToScene(space, &PcGx.vertices[i].clip[0], &PcGx.vertices[i].clip[1]);
                PcGx.vertices[i].polygon |= PC_GX_POLYGON_SCENE_SPACE;
            }
        }
    } else if (placeBanner || bars)
        CarrySides(1u << 3, placeBanner, spread);
    // The starter's hand is a sprite, which the port's pointer stands in for
    if (!battleScene && !PcOverlayUi_ShopOpen() && GCTX_ProcMgrCurrentFunctions() != &PselProcFunctions && !PcBoxUi_IsActive()) {
        u32 first = PcGx.vertex_count;
        if (placeBanner && !seasonBanner) {
            PcGx_DrawBannerObjects(0, scene);
            SpreadBanner(first);
        } else
            PcGx_DrawObjects(0, scene);
        if (change)
            CarryShutters(first);
        // A sprite on one of the field's windows (the Pokémon shown to the player) goes over the port's panel and its
        // text. The sprites keep their order among themselves: their depths, from 0.495 back, are pressed into a thin band
        for (u32 i = first; PcFieldWindows_HoldsSprite() && i < PcGx.vertex_count; i++) {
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
    if (lowerShown) {
        // In front of the whole field, the furthest of its layers too, and behind the port's own panels
        u32 first = PcGx.vertex_count;
        PcMenu_DrawScreen(1, lower);
        for (u32 i = first; i < PcGx.vertex_count; i++)
            PcGx.vertices[i].clip[2] -= 0.4f;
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
    // The list of moves after an evolution is the battle's
    if ((battleScene || PcBattleMenu_IsActive()) && PcBattleUi_Draw()) {
        // Its message and gauges go with the arena when the battle ends
        if (!PcBattleMenu_IsActive())
            PcOverlayUi_DrawFade();
        return;
    }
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
