#include "pokestar.h"
#include "../gx_backend.h"
#include "../layout.h"
#include "app/pkwd_briefing.h"
#include "gfl/key.h"

// Before and after a movie the console has the movie on its upper screen and the theater, with the audience that came,
// on its lower one. Here they are the one hall they stand for: the movie on the screen at the front, and the rows of
// seats before it from one side of the window to the other. In the canvas's pixels.

enum {
    MOVIE_WIDTH = 176,
    MOVIE_HEIGHT = 132,
    MOVIE_LEFT = (PC_CANVAS_WIDTH - MOVIE_WIDTH) / 2,
    MOVIE_TOP = 4,
    // The lower screen from under its bar of signs, at half a canvas pixel to one of its own
    HALL_CUT = 56,
    HALL_WIDTH = 128,
    HALL_HEIGHT = (192 - HALL_CUT) / 2,
    // Five seats, after which a row repeats
    HALL_STEP = 120,
    HALL_BOTTOM = 206
};

// What was drawn from first on, moved right by so many of the canvas's pixels and down to the scene's own foot, past the
// frame's edges where the window goes on there. Nothing shows under the hall's own foot: a sprite is cut there.
static void Spread(u32 first, int right) {
    const float foot = 1 - HALL_BOTTOM * 2.0f / PC_CANVAS_HEIGHT, drop = PcUiFrame_FooterDrop() * 2 / PC_UI_HEIGHT;
    for (u32 i = first; i < PcGx.vertex_count; i++) {
        PcGxVertex *vertex = &PcGx.vertices[i];
        if (vertex->clip[1] < foot) {
            // Two of the console's pixels to one of the canvas's
            vertex->uv[1] -= (foot - vertex->clip[1]) * PC_CANVAS_HEIGHT;
            vertex->clip[1] = foot;
        }
        vertex->clip[0] += right * 2.0f / PC_CANVAS_WIDTH;
        vertex->clip[1] -= drop;
        PcUiSpace_FrameClipToScene(PcUiSpace_Get(), &vertex->clip[0], &vertex->clip[1]);
        vertex->polygon |= PC_GX_POLYGON_SCENE_SPACE;
    }
}
static void Seats(int left) {
    const u32 first = PcGx.vertex_count;
    PcGx_DrawBackgroundRegion(1, (PcViewport){ 0, HALL_BOTTOM - HALL_HEIGHT, HALL_STEP, HALL_HEIGHT }, (SDL_FRect){ 0, HALL_CUT, 2 * HALL_STEP, 192 - HALL_CUT }, 15);
    Spread(first, left);
}

bool PcPokestar_DrawCinema(void) {
    BOOL canSkip;
    Font *font = PkwdBriefing_GetNativeState(&canSkip);
    if (!font || !PcUi_Begin())
        return false;
    const PcViewport movie = { MOVIE_LEFT, MOVIE_TOP, MOVIE_WIDTH, MOVIE_HEIGHT };
    PcGx.scene_viewport = movie;
    PcGx_DrawBackgroundsInViewport(0, movie, 256, 192);
    PcGx_DrawObjects(0, movie);

    // Rows of seats for as far as a window of 12:5 shows, and the audience on those in the middle
    const int left = (PC_CANVAS_WIDTH - HALL_WIDTH) / 2;
    for (int i = -2; i <= 2; i++)
        Seats(left + i * HALL_STEP);
    const u32 first = PcGx.vertex_count;
    PcGx_DrawObjects(1, (PcViewport){ 0, HALL_BOTTOM - 96, HALL_WIDTH, 96 });
    Spread(first, left);

    // The frame round the movie, which goes dark with the hall
    const u32 brightness = PcGxRegisters[1].words[27];
    const float light = brightness >> 14 == 2 ? 1 - SDL_min(brightness & 31u, 16u) / 16.0f : 1, unit = (float)PC_UI_WIDTH / PC_CANVAS_WIDTH;
    const PcUiRect screen = PcUi_InsetRect((PcUiRect){ movie.x * unit, movie.y * unit, movie.width * unit, movie.height * unit }, -4);
    PcUi_Fill(screen.x, screen.y, screen.width, 6, -0.6f, PC_UI_DIVIDER, light);
    PcUi_Fill(screen.x, screen.y + screen.height - 6, screen.width, 6, -0.6f, PC_UI_DIVIDER, light);
    PcUi_Fill(screen.x, screen.y, 6, screen.height, -0.6f, PC_UI_DIVIDER, light);
    PcUi_Fill(screen.x + screen.width - 6, screen.y, 6, screen.height, -0.6f, PC_UI_DIVIDER, light);

    PcUiFrame_FooterStrip();
    if (canSkip)
        PcUiFrame_ButtonHintAt(font, PAD_BUTTON_B, "Skip", PcUiFrame_FooterLeft(), PcUiFrame_FooterCenter());
    return true;
}
