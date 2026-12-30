#include "glyph.h"
#include "boot.h"
#include "start_ui.h"
#include "box_ui.h"
#include "app/bag.h"
#include "app/boot_screens.h"
#include "app/cdemo.h"
#include "app/config_panel.h"
#include "app/demo3d.h"
#include "app/pokedex_registration.h"
#include "app/pokelist.h"
#include "app/psel.h"
#include "app/title.h"
#include "ball_throw/ball_throw.h"
#include "battle_world/world.h"
#include "battle_menu.h"
#include "battle_ui.h"
#include "registration_ui.h"
#include "scene_speech.h"
#include "demo/egg_demo.h"
#include "demo/evolution_demo.h"
#include "dex_ui.h"
#include "field/event_game_clear.h"
#include "field/event_season_banner.h"
#include "field/field_3dci.h"
#include "field/field_menu.h"
#include "field_windows.h"
#include "menu_apps.h"
#include "menu_ui.h"
#include "naming_ui.h"
#include "overlay_ui.h"
#include "party_ui.h"
#include "scenery/scenery.h"
#include "screens/screens.h"
#include "side_fill.h"
#include "demo/the_end.h"
#include "system/game_system.h"
#include "system/wipe.h"
#include "xtransceiver_ui.h"

#include "boot_internal.h"
#include <math.h>

// What a frame of the game looks like: which of the game's 2D layers, sprites and 3D go where on the canvas, which
// native screen draws over or instead of them, and the widescreen policy of each scene (the workspace's
// 01_architecture/reference.md, "Presentation policies").

// The field's vertices of the last whole frame, shown again while a building's entry leaves the list sparse
static struct {
    PcGxVertex *vertices;
    u32 count, capacity;
    u32 gameCount; // of those the game drew them: the scenery past its picture is the port's (pc/scenery)
    u32 sparseFrames;
    u32 captureGrace;
    bool captureWasActive;
} held;

void PcBootScene_Stop(void) {
    SDL_free(held.vertices);
    SDL_zero(held);
    PcScenery_Stop();
}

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
                flight = flight || (part == SKY && fabsf(left - parts[SKY].left) < 0.1f && right - left > 50);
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
        if (fabsf(vertex->clip[0]) > side - 0.001f)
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

// What this frame shows, for the layers below: each fills in what the ones after it need
typedef struct {
    const GameProcFunctions *process;
    PcViewport picture; // where the console's screen stands
    bool film;
    bool demo;    // one of the 3D scenes
    bool change;  // a Pokémon that evolves or an Egg that hatches, in a place of 3D behind a letterbox
    bool caught;  // a Pokémon just caught: the port's own picture
    bool calling; // the Xtransceiver
    bool fieldScene, fieldReady, wideCapture, battle;
    bool seasonBanner, placeBanner;
    bool bars;   // of a letterbox: a scene of the story can have the banner's layer for them
    bool spread; // the banner's two halves stand at the scene's edges
    bool lowerShown;
    PcViewport lower;
    unsigned fieldLayers;
} Frame;

// A layer draws over the ones before it, and returns true when nothing is to be drawn after it
typedef bool (*Layer)(Frame *frame);

// The screens the port draws whole: the name entry, from the game's own keyboard, the menu's start and the Box's search
static bool WholeScreens(Frame *frame) {
    (void)frame;
    return PcNamingUi_Draw() || PcStartUi_Draw() || PcBoxUi_DrawSearch();
}

// The field process briefly yields during building entry while its captured BG2 remains on screen
static bool FieldState(Frame *frame) {
    frame->calling = PcXtransceiverUi_IsActive();
    if (PcBoxUi_IsActive())
        frame->picture = PcBoxUi_Scene;
    GFL_G3DSysCheckSwapBuffers();
    frame->fieldScene = frame->process == &FIELDMAP_PROC_FUNCS || (held.captureWasActive && PcGx_WideCaptureActive());
    frame->fieldReady = frame->fieldScene && g_GameSystem != NULL && GSYS_GetField(g_GameSystem) != NULL &&
                        Field_CheckMapLoadFinished(GSYS_GetField(g_GameSystem));
    frame->wideCapture = frame->fieldScene && PcGx_WideCaptureActive();
    // For some ticks after the captured building is released
    if (!frame->fieldScene || frame->wideCapture)
        held.captureGrace = 0;
    else if (held.captureWasActive)
        held.captureGrace = 24;
    else if (held.captureGrace)
        held.captureGrace--;
    held.captureWasActive = frame->wideCapture;
    return false;
}

static void KeepFieldVertices(void) {
    if (PcGx.vertex_count > held.capacity) {
        PcGxVertex *vertices = SDL_realloc(held.vertices, PcGx.vertex_count * sizeof(*held.vertices));
        if (!vertices)
            return;
        held.vertices = vertices;
        held.capacity = PcGx.vertex_count;
    }
    held.count = PcGx.vertex_count;
    SDL_memcpy(held.vertices, PcGx.vertices, held.count * sizeof(*held.vertices));
}

// The field's 3D with the scenery past it, or the last whole frame of it: the 3D list briefly loses field actors as
// the captured building scene is released
static bool FieldWorld(Frame *frame) {
    if (!frame->fieldReady) {
        held.count = 0;
        held.sparseFrames = 0;
        return false;
    }
    const u32 count = PcGx.vertex_count;
    const bool sparse = held.count && count < held.gameCount && (held.captureGrace || count * 2 < held.gameCount) &&
                        held.sparseFrames < (held.captureGrace ? 4u : 2u);
    if (count && !sparse) {
        held.sparseFrames = 0;
        held.gameCount = count;
        PcScenery_Draw();
        KeepFieldVertices();
    } else if (held.count) {
        if (count)
            held.sparseFrames++;
        SDL_memcpy(PcGx.vertices, held.vertices, held.count * sizeof(*held.vertices));
        PcGx.vertex_count = held.count;
    }
    return false;
}

// Where the 3D goes; then the screens that take the whole of it for themselves
static bool Composite(Frame *frame) {
    if (frame->demo)
        CarryFlightOn();
    PcGx.composite_scene = true;
    PcGx.scene_viewport = PcGx.wide_scene || PcGx.edge_extend ? (PcViewport){ 0, 0, PC_CANVAS_WIDTH, PC_CANVAS_HEIGHT }
                                                              : frame->picture;
    if (PcMenu_DrawTwoScreens() || PcPokestar_DrawCinema())
        return true;
    if (frame->calling)
        PcXtransceiverUi_Draw();
    return frame->calling;
}

// Which of the game's 2D layers are up
static bool Look(Frame *frame) {
    PcOverlayUi_Prepare();
    frame->battle = PcBattleUi_IsActive();
    frame->seasonBanner = EventSeasonBanner_IsNativeActive();
    frame->placeBanner = frame->fieldReady && FieldPlaceName_IsNativeActive(Field_GetPlaceName(GSYS_GetField(g_GameSystem)));
    frame->bars = frame->fieldReady && !frame->wideCapture && !frame->placeBanner && !frame->seasonBanner &&
                  (PcGxMainDisplay & (1u << 11));
    frame->spread = (frame->placeBanner || frame->bars) && !frame->seasonBanner && BannerRise() > 0;
    // BG1 carries the lower edge of the original pull-down menu; BG1 and BG2 the shop's own windows.
    frame->fieldLayers = frame->fieldScene && PcOverlayUi_ShopOpen()        ? 9
                         : frame->fieldScene && FieldMenu_IsOpenNative() ? 15 & ~(1u << 1)
                                                                         : 15;
    if (frame->spread)
        frame->fieldLayers &= ~(1u << 3); // drawn by itself, in two halves
    frame->lowerShown = PcMenu_FieldLowerScreen(&frame->lower);
    // Over a question on the lower screen the game lays a strip that points down to it: here it stands on the field itself
    if (frame->lowerShown && PcMenu_LowerScreenAsks())
        frame->fieldLayers &= ~(1u << 1 | 1u << 2);
    return false;
}

// The street the game captured behind a door, over the whole scene, as it was taken
static void CapturedStreet(const Frame *frame) {
    // While the place behind a door is made ready the game has its 3D layer off, and only the street it captured
    // shows: the room must not appear before its fade begins
    if (!(PcGxMainDisplay & (1u << 8)))
        PcGx.vertex_count = 0;
    else if (Fld3DCi_IsNativeSceneActive())
        WidenBand();
    PcGx_DrawBackgroundLayers(0, frame->picture, 256, 192, frame->fieldLayers & ~(1u << 2));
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
}

// The box's wallpaper joins the port's own pass, behind the port's cells: the port draws the rest of the box's screen
// from the game's state (pc/box_ui.c)
static void BoxWallpaper(const Frame *frame) {
    u32 first = PcGx.vertex_count;
    PcGx_DrawBackgroundLayers(0, frame->picture, 256, 192, 1u << 3);
    for (u32 i = first; i < PcGx.vertex_count; i++) {
        PcGx.vertices[i].polygon |= PC_GX_POLYGON_UI;
        PcBoxUi_PlaceWallpaper(&PcGx.vertices[i]);
        PcGx.vertices[i].clip[2] = -0.38f;
        PcUiSpace_FrameClipToScene(PcUiSpace_Get(), &PcGx.vertices[i].clip[0], &PcGx.vertices[i].clip[1]);
    }
}

// Every screen that is neither the battle nor the field
static void Screen(const Frame *frame) {
    if (PcOverlayUi_HasStarterPrompt() || frame->process == &PselProcFunctions) {
        // With the prompt up, BG1 and BG2 hold the starter window, text and answers, which the overlay draws
        PcGx_DrawBackgroundLayers(0, frame->picture, 256, 192, (1u << 0) | (1u << 3));
    } else if (PcBoxUi_IsActive()) {
        BoxWallpaper(frame);
    } else if (frame->caught) {
        PcRegistration_Draw();
    } else {
        PcGx_DrawBackgroundLayers(0, frame->picture, 256, 192, 31 & ~PcSceneSpeech_HiddenLayers());
        if (frame->demo) // the letterbox over some of the 3D scenes
            CarrySides(1u << 1, false, false);
        if (frame->change)
            CarrySides(1u << 2, false, false);
        // The introduction's picture is carried to the scene's edges as it is drawn (PcGx.edge_extend); the port
        // fills the sides that a film leaves
        if (frame->film)
            PcSideFill_Draw(PcBoot_Ticks(), (float)PC_PICTURE_WIDTH / PC_CANVAS_WIDTH * PcGx.picture_scale, PcGx.picture_scale);
    }
}

static bool Backgrounds(Frame *frame) {
    if (frame->battle) {
        PcBattleWorld_Compose();
        // BG0 is the arena. Messages and gauges are composed from their original live state below.
        if (!PcThrow_Active())
            EffectActors();
    } else if (frame->wideCapture) {
        CapturedStreet(frame);
    } else if (frame->fieldScene) {
        const PcViewport canvas = { 0, 0, PC_CANVAS_WIDTH, PC_CANVAS_HEIGHT };
        PcGx_DrawBackgroundLayers(0, Fld3DCi_IsNativeSceneActive() ? canvas : frame->picture, 256, 192, frame->fieldLayers);
    } else
        Screen(frame);
    return false;
}

// The season's splash is a word on a plain colour, which goes on to every edge
static void SeasonSplash(void) {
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
}

static bool Banners(Frame *frame) {
    if (frame->spread)
        BannerPicture(frame->picture);
    if (frame->seasonBanner)
        SeasonSplash();
    else if (frame->placeBanner || frame->bars)
        CarrySides(1u << 3, frame->placeBanner, frame->spread);
    return false;
}

static bool Sprites(Frame *frame) {
    // The starter's hand is a sprite, which the port's pointer stands in for
    if (frame->battle || frame->caught || PcOverlayUi_ShopOpen() || frame->process == &PselProcFunctions || PcBoxUi_IsActive())
        return false;
    u32 first = PcGx.vertex_count;
    if (frame->placeBanner && !frame->seasonBanner) {
        PcGx_DrawBannerObjects(0, frame->picture);
        SpreadBanner(first);
    } else
        PcGx_DrawObjects(0, frame->picture);
    if (frame->change)
        CarryShutters(first);
    // A sprite on one of the field's windows (the Pokémon shown to the player) goes over the port's panel and its
    // text. The sprites keep their order among themselves: their depths, from 0.495 back, are pressed into a thin band
    for (u32 i = first; PcFieldWindows_HoldsSprite() && i < PcGx.vertex_count; i++) {
        PcGx.vertices[i].polygon |= PC_GX_POLYGON_UI;
        PcGx.vertices[i].clip[2] = -0.629f + (PcGx.vertices[i].clip[2] - 0.495f) * 0.05f;
        PcUiSpace_FrameClipToScene(PcUiSpace_Get(), &PcGx.vertices[i].clip[0], &PcGx.vertices[i].clip[1]);
    }
    return false;
}

// What the other engine shows, small over some menus, and the field's lower screen
static bool LowerScreens(Frame *frame) {
    if (frame->process == &CONFIG_PANEL_PROC_FUNCTIONS || frame->process == &PSTATUS_PROC_FUNCTIONS ||
        frame->process == &BAG_PROC_FUNCTIONS) {
        const PcViewport menu = { 208, 18, 160, 120 };
        PcGx_DrawBackgroundsInViewport(1, menu, 256, 192);
        PcGx_DrawObjects(1, menu);
    }
    if (frame->lowerShown) {
        // In front of the whole field, the furthest of its layers too, and behind the port's own panels
        u32 first = PcGx.vertex_count;
        PcMenu_DrawScreen(1, frame->lower);
        for (u32 i = first; i < PcGx.vertex_count; i++)
            PcGx.vertices[i].clip[2] -= 0.4f;
    }
    return false;
}

// The original lower-screen logo and prompt become an overlay on the animated title scene. Its own prompt is a sprite,
// which the port's stands in for.
static bool Title(Frame *frame) {
    if (frame->process != &TITLE_PROC_FUNCTIONS)
        return false;
    u32 first = PcGx.vertex_count;
    PcGx_DrawBackgroundLayers(1, frame->picture, 256, 192, (1u << 1) | (1u << 3));
    for (u32 i = first; i < PcGx.vertex_count; i++)
        PcGx.vertices[i].clip[2] -= 0.4f;
    return PcTitleUi_Draw();
}

// The port's own panels: the battle's, which has the list of moves after an evolution too, then the overlays and menus
static bool Panels(Frame *frame) {
    if ((frame->battle || PcBattleMenu_IsActive()) && PcBattleUi_Draw()) {
        // Its message and gauges go with the arena when the battle ends
        if (!PcBattleMenu_IsActive())
            PcOverlayUi_DrawFade();
        return true;
    }
    if (PcOverlayUi_Draw() || PcBoxUi_Draw())
        return true;
    bool partyDrawn = PcPartyUi_Draw();
    bool menuDrawn = PcMenuUi_Draw();
    if (!partyDrawn && !menuDrawn)
        PcDexUi_Draw();
    PcBoot_DexFirstFrame();
    return false;
}

static bool Wipe(Frame *frame) {
    int type;
    float progress;
    if (frame->fieldScene && GFL_WipeGetHostState(&type, &progress)) {
        u32 first = PcGx.vertex_count;
        PcUi_Quad(0, 0, PC_UI_WIDTH, PC_UI_HEIGHT, -0.99f, 0, 0, 0, 0, 0, 0, 1, 1);
        for (u32 i = first; i < PcGx.vertex_count; i++)
            PcGx.vertices[i].polygon |= PC_GX_POLYGON_WIPE;
    }
    return false;
}

// From the back to the front
static const Layer layers[] = { WholeScreens, FieldState, FieldWorld, Composite, Look,  Backgrounds,
                                Banners,      Sprites,    LowerScreens, Title,   Panels, Wipe };

static void DrawScene(void) {
    const GameProcFunctions *process = GCTX_ProcMgrCurrentFunctions();
    Frame frame = {
        .process = process,
        .picture = { PC_PICTURE_X, 0, PC_PICTURE_WIDTH, PC_CANVAS_HEIGHT },
        .film = Film(),
        .demo = process == &gDemo3DProcFunctions,
        .change = process == &EVOLUTION_DEMO_PROC_FUNCTIONS || process == &EGG_DEMO_PROC_FUNCTIONS,
        .caught = process == &POKEDEX_REGISTRATION_PROC_FUNCTIONS,
    };
    PcGx.film = frame.film;
    PcGx.picture_scale = frame.film || frame.demo || frame.change || PcGx.edge_extend ? PcUiSpace_PictureScale(PcUiSpace_Get()) : 1;
    for (u32 i = 0; i < SDL_arraysize(layers) && !layers[i](&frame); i++) {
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
