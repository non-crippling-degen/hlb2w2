#include "menu_apps.h"
#include "field/field.h"
#include "field/musical_dressup_sys.h"
#include "field/subscreen.h"
#include "gfl/key.h"
#include "gfl/proc.h"
#include "gfl/ui.h"
#include "system/app_taskmenu.h"
#include "system/game_system.h"
#include "ui_widgets.h"
#include "gx_backend.h"
#include "layout.h"
#include "save_ui.h"
#include "nitro/gx.h"

// A message of one of the game's banks, as it stands until the next is asked for
static const u16 *Message(MsgData *bank, u32 id) {
    static u16 text[512];
    GFL_MsgDataLoadRawStr(bank, id, text, SDL_arraysize(text));
    return text;
}

void PcMenu_Name(Font *font, MsgData *bank, u32 id, float x, float y, float right, u32 color, PcUiTextRole role) {
    PcUi_LineText(font, Message(bank, id), x, y, right, color, role);
}

void PcMenu_Paragraph(Font *font, MsgData *bank, u32 id, float x, float y, float right, float bottom, u32 color,
                      PcUiTextRole role) {
    PcUi_RoleParagraph(font, Message(bank, id), x, y, right, bottom, color, role);
}

// Drawn as they are used even in the ticks before the game's menu is ready and after it is answered: the screens take
// no click then
void PcMenu_Actions(Font *font, AppTaskMenu *menu, u32 *start, PcUiRect rect, u32 rows) {
    AppTaskMenuNativeState state;
    if (!AppTaskMenu_GetNativeState(menu, &state))
        return;
    const u32 first = *start = PcUi_ListStart(*start, state.cursor, rows, state.count);
    const u32 end = SDL_min(first + rows, state.count);
    for (u32 i = first; i < end; i++)
        PcUi_Button(font, state.labels[i], PcUi_RowRect(rect, rect.height, i - first), i == state.cursor,
                    (PcUiAction){ PC_UI_ACTION_MENU, i });
}

// The Musical's dressing room shows both of the console's screens, for the upper says what to do: the upper at the left and
// the lower at the right, where a click is a touch. Test aid: POKEBW2_TEST_BOTH_SCREENS=1 shows both for everything.
static bool TwoScreens(void) {
    static int all = -1;
    if (all < 0)
        all = SDL_getenv("POKEBW2_TEST_BOTH_SCREENS") != NULL;
    return all || GCTX_ProcMgrCurrentFunctions() == &MUSICAL_DRESSUP_PROC_FUNCTIONS;
}

enum { SCREEN_WIDTH = 188, SCREEN_HEIGHT = 141, SCREEN_TOP = (PC_CANVAS_HEIGHT - SCREEN_HEIGHT) / 2 };
static const PcViewport upperScreen = { 2, SCREEN_TOP, SCREEN_WIDTH, SCREEN_HEIGHT };
static const PcViewport lowerScreen = { PC_CANVAS_WIDTH - SCREEN_WIDTH - 2, SCREEN_TOP, SCREEN_WIDTH, SCREEN_HEIGHT };

// What the field has on its lower screen while the C-Gear is away, and the player has to see: the Dowsing MCHN, the
// Funfest Mission's board, the adventure so far when someone in the field offers to save (the menu's own saving is the
// port's screen), and the questions of the C-Gear's switch and of a challenge left early. A question stands in the
// middle, the others by in a corner.
static u32 FieldSubscreenId(void) {
    Field *field = GCTX_ProcMgrCurrentFunctions() == &FIELDMAP_PROC_FUNCS && g_GameSystem ? GSYS_GetField(g_GameSystem) : NULL;
    if (!field || !Field_CheckMapLoadFinished(field) || !Field_GetSubscreen(field))
        return FLD_SUBSCREEN_ID_MAX;
    return FieldSubscreen_GetScreenID(Field_GetSubscreen(field));
}

bool PcMenu_LowerScreenAsks(void) {
    const u32 id = FieldSubscreenId();
    return id == FLD_SUBSCREEN_ID_CGEAR_POWEROFF || id == FLD_SUBSCREEN_ID_INF_DUNGEON_RETIRE;
}

bool PcMenu_FieldLowerScreen(PcViewport *view) {
    const u32 id = FieldSubscreenId();
    *view = PcMenu_LowerScreenAsks() ? (PcViewport){ (PC_CANVAS_WIDTH - 192) / 2, (PC_CANVAS_HEIGHT - 144) / 2, 192, 144 }
                                     : (PcViewport){ PC_CANVAS_WIDTH - 128 - 8, 14, 128, 96 };
    return PcMenu_LowerScreenAsks() || id == FLD_SUBSCREEN_ID_DOWSING || id == FLD_SUBSCREEN_ID_FUNFEST ||
           (id == FLD_SUBSCREEN_ID_SAVE_REPORT && !PcSaveUi_IsActive());
}

PcViewport PcMenu_TouchScreen(void) {
    PcViewport view;
    if (TwoScreens())
        return lowerScreen;
    return PcMenu_FieldLowerScreen(&view) ? view : (PcViewport){ PC_PICTURE_X, 0, PC_PICTURE_WIDTH, PC_CANVAS_HEIGHT };
}

void PcMenu_DrawScreen(unsigned engine, PcViewport view) {
    PcGx_DrawBackgroundsInViewport(engine, view, 256, 192);
    // A sprite that stands partly or wholly past the screen's edge is cut there, not seen beside it
    u32 first = PcGx.vertex_count;
    PcGx_DrawObjects(engine, view);
    for (u32 i = first; i < PcGx.vertex_count; i++) {
        PcGxVertex *v = &PcGx.vertices[i];
        const float x = (v->clip[0] + 1) * PC_CANVAS_WIDTH / 2, y = (1 - v->clip[1]) * PC_CANVAS_HEIGHT / 2;
        const float inX = SDL_clamp(x, view.x, view.x + view.width), inY = SDL_clamp(y, view.y, view.y + view.height);
        v->uv[0] += (inX - x) * 256 / view.width;
        v->uv[1] += (inY - y) * 192 / view.height;
        v->clip[0] = inX * 2 / PC_CANVAS_WIDTH - 1;
        v->clip[1] = 1 - inY * 2 / PC_CANVAS_HEIGHT;
    }
}

bool PcMenu_DrawTwoScreens(void) {
    if (!TwoScreens())
        return false;
    // The main engine draws the lower screen while the game has the two the other way round
    const bool swapped = GX_GetDispSelect() == GX_DISP_SELECT_SUB_MAIN;
    PcGx.scene_viewport = swapped ? lowerScreen : upperScreen;
    for (unsigned engine = 0; engine < 2; engine++)
        PcMenu_DrawScreen(engine, (engine == 0) == swapped ? lowerScreen : upperScreen);
    return true;
}
