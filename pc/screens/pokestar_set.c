#include "pokestar_set.h"
#include "../boot.h"
#include "../gx_backend.h"
#include "../ui_frame.h"
#include "../ui_motion.h"
#include "../ui_theme.h"
#include "gfl/key.h"

// While a movie is filmed the battle has two pages of its own on the console's lower screen: the lines to choose from
// and the scenario. Each is shown whole over the set, and a click on it is the console's touch at that place.

enum { SCENARIO = 288, CHOICE = 289 };
static u32 page;
// Where the page was clicked, until the game next reads its input
static SDL_Point touch;
static bool touched;

void PcPokestar_OverlayLoaded(u32 overlayId, bool loaded) {
    if (overlayId == SCENARIO || overlayId == CHOICE) {
        page = loaded ? overlayId : 0;
        touched = false;
    }
}

bool PcPokestar_SetPageInput(void) {
    if (touched)
        PcBoot_Tap((unsigned)touch.x, (unsigned)touch.y);
    touched = false;
    return page != 0;
}

// Above the message box, clear of the foe's panel, in the frame
static const PcUiRect place = { 508, 6, 760, 570 };

// The console's screen ends at its sides: what of a sprite is past them is cut off, its picture with it
static void CutSides(u32 first) {
    for (u32 quad = first; quad + 6 <= PcGx.vertex_count; quad += 6) {
        PcGxVertex *corners = &PcGx.vertices[quad];
        // A quad's first two corners are the ends of its top
        const float left = corners[0].clip[0], u = corners[0].uv[0], step = (corners[1].uv[0] - u) / (corners[1].clip[0] - left);
        for (int i = 0; i < 6; i++) {
            const float x = SDL_clamp(corners[i].clip[0], -1, 256 * 2.0f / PC_CANVAS_WIDTH - 1);
            if (x != corners[i].clip[0])
                corners[i].uv[0] = u + (x - left) * step;
            corners[i].clip[0] = x;
        }
    }
}

bool PcPokestar_DrawSetPage(Font *font) {
    if (!page)
        return false;
    PcUiSpace_Anchor(PC_UI_ANCHOR_FRAME);
    const u32 first = PcGx.vertex_count;
    const PcUiMotion motion = PcUi_MotionBegin();
    // The lines stand on the set by themselves, without the wheel the console has behind them, which is on its first and
    // last layers
    PcGx_DrawBackgroundRegion(1, (PcViewport){ 0, 0, 256, 192 }, (SDL_FRect){ 0, 0, 256, 192 }, page == CHOICE ? 6 : 31);
    PcGx_DrawObjects(1, (PcViewport){ 0, 0, 256, 192 });
    CutSides(first);
    for (u32 i = first; i < PcGx.vertex_count; i++) {
        PcGxVertex *vertex = &PcGx.vertices[i];
        const float x = (vertex->clip[0] + 1) * PC_CANVAS_WIDTH / 2 / 256, y = (1 - vertex->clip[1]) * PC_CANVAS_HEIGHT / 2 / 192;
        PcUiSpace_ToClip(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, place.x + x * place.width, place.y + y * place.height,
                         &vertex->clip[0], &vertex->clip[1]);
        // Their order among themselves, in a thin band nearer than the battle's panels
        vertex->clip[2] = -0.6f + vertex->clip[2] * 0.01f;
        vertex->polygon |= PC_GX_POLYGON_UI;
    }
    // The page comes up over the set
    const float in = PcUi_Shown(&page, page, 0, PC_UI_MOTION_PANEL);
    PcUi_MotionEnd(motion, 0, (1 - in) * PC_UI_MOTION_TRAVEL, in);
    PcUiSpace_Anchor(PC_UI_ANCHOR_BOTTOM_LEFT);
    const float next = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_A, "Select", PC_UI_FOOTER_HINT_LEFT, PC_UI_FOOTER_HINT_CENTER);
    if (page == SCENARIO)
        PcUiFrame_ButtonHintAt(font, PAD_BUTTON_B, "Back", next + PC_UI_KEY_GROUP_GAP, PC_UI_FOOTER_HINT_CENTER);
    return true;
}

bool PcPokestar_SetPageEvent(PcVideo *video, const SDL_Event *event) {
    float x, y;
    if (!page || event->type != SDL_EVENT_MOUSE_BUTTON_DOWN || event->button.button != SDL_BUTTON_LEFT)
        return false;
    if (PcVideo_PointerLogical(video, event->button.x, event->button.y, PC_UI_ANCHOR_FRAME, &x, &y)) {
        x = (x - place.x) * 256 / place.width;
        y = (y - place.y) * 192 / place.height;
        if (x >= 0 && x < 256 && y >= 0 && y < 192)
            touch = (SDL_Point){ (int)x, (int)y }, touched = true;
    }
    return true;
}
