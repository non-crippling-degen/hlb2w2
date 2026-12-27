#include "link_ui.h"
#include "app/unova_link.h"
#include "constants/sound.h"
#include "gfl/key.h"
#include "gfl/proc.h"
#include "gfl/sound.h"
#include "gx_backend.h"
#include "system/bmp_menulist.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_space.h"
#include "ui_theme.h"
#include "ui_widgets.h"

// Unova Link kept the lower screen for a list of wide rows, a title over them, a line of explanation under them and,
// now and then, a question. The game still runs all of it; the port reads its windows' words, which rows are the
// list's and where the cursor is, and draws them in the standard's panel (pc/UI_DESIGN.md, section 13): the list in
// the left column, what the game says about the row in hand in the right, the question's answers under that.
extern const GameProcFunctions UNOVA_LINK_PROC_FUNCTIONS;

static int owner;
static int pendingRow = -1, pendingAnswer = -1;
static Uint16 pendingKeys;
static int answerCursor, answerCount;
// The game's cursor on its way to the row the player sent it to, in the question's answers or else in the list
static PcUiWalk walk = { .target = -1 };
static bool walkAsked;

bool PcLinkUi_IsActive(void) {
    return GCTX_ProcMgrCurrentFunctions() == &UNOVA_LINK_PROC_FUNCTIONS;
}

bool PcLinkUi_Draw(void) {
    KeySystemNativeState state;
    if (!PcLinkUi_IsActive())
        return false;
    PcGx.vertex_count = 0;
    PcGx.menu_layer_count = 0;
    PcGx.composite_scene = false;
    PcGx.battle_ui = false;
    if (!PcUi_Begin())
        return false;
    bool known = KeySystem_GetNativeState(&state) && state.font;
    PcUi_BeginControls(&owner, known ? state.listCount + 1 : 0);
    if (!known) {
        // Between its scenes the game has nothing up: the canvas alone, as its own black was
        PcUi_Fill(0, 0, PC_UI_WIDTH, PC_UI_HEIGHT, -0.30f, PC_UI_CANVAS, 1);
        return true;
    }
    Font *font = state.font;
    // The title is the window the game keeps at the top of its screen
    const KeySystemNativeWin *title = NULL;
    for (u32 i = 0; i < state.count; i++)
        if (state.wins[i].row == 0xff && state.wins[i].y <= 3 && (!title || state.wins[i].y < title->y))
            title = &state.wins[i];
    char section[64] = "";
    if (title) {
        u32 n = 0;
        for (; title->text[n] && title->text[n] != 0xffff && title->text[n] != 0xfffe && n + 1 < sizeof(section); n++)
            section[n] = title->text[n] < 128 ? (char)SDL_toupper(title->text[n]) : '?';
        section[n] = 0;
    }
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "UNOVA LINK", section, NULL, PC_UI_CATEGORY_VERSION,
                                          state.listCount ? "Up/Down: Choose   {A}: Confirm   {B}: Back" : "{A}: Continue   {B}: Back");
    // The game goes from one of its screens to another under the same heading's place: a page of the menu
    u32 page = state.listCount;
    for (const char *c = section; *c; c++)
        page = page * 31 + (u8)*c;
    PcUiFrame_Page(page, frame.content);
    PcUiFrame_SubPanel(frame.left);
    PcUiFrame_SubPanel(frame.right);
    // The list: rows of 48 with gutters of 8
    const int chosen = walk.target >= 0 && !walkAsked ? walk.target : state.listCursor;
    for (u32 i = 0; i < state.count; i++) {
        const KeySystemNativeWin *win = &state.wins[i];
        if (win->row == 0xff)
            continue;
        const PcUiRect row = { frame.left.x + PC_UI_SPACE_LG, frame.left.y + PC_UI_SPACE_LG + win->row * 56.0f,
                               frame.left.width - 2 * PC_UI_SPACE_LG, 48 };
        PcUi_SkinControl(PC_MENU_ROW, row, win->row == chosen, (PcUiAction){ PC_UI_ACTION_ROW, win->row });
        PcUi_RoleText(font, win->text, row.x + 24, row.y + 11, row.x + row.width - 16, row.y + row.height, PC_UI_WHITE, PC_UI_TEXT_BODY);
    }
    // What else the game has up, from the top of its screen down
    float y = frame.right.y + PC_UI_SPACE_LG;
    const float left = frame.right.x + PC_UI_SPACE_LG, right = frame.right.x + frame.right.width - PC_UI_SPACE_LG;
    for (u32 pass = 0; pass < 24; pass++) {
        const KeySystemNativeWin *next = NULL;
        for (u32 i = 0; i < state.count; i++) {
            const KeySystemNativeWin *win = &state.wins[i];
            if (win->row != 0xff || win == title || win->y != pass || !win->text[0] || win->text[0] == 0xffff)
                continue;
            next = win;
            float height = SDL_max(60.0f, win->height * 30.0f);
            if (y + height > frame.right.y + frame.right.height - 110)
                height = frame.right.y + frame.right.height - 110 - y;
            if (height > 24)
                PcUi_RoleParagraph(font, next->text, left, y, right, y + height, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
            y += height + PC_UI_SPACE_MD;
        }
    }
    // The game's own sprites (the keys, the marks of a link under way) stand in the right column, in the shape of
    // the screen they were drawn for, over the panel
    {
        const PcViewport sprites = { (int)((frame.right.x + 96) * PC_CANVAS_WIDTH / PC_UI_WIDTH), (int)(250 * PC_CANVAS_HEIGHT / PC_UI_HEIGHT),
                                     96, 72 };
        u32 first = PcGx.vertex_count;
        PcGx_DrawObjects(0, sprites);
        for (u32 i = first; i < PcGx.vertex_count; i++) {
            PcGx.vertices[i].polygon |= PC_GX_POLYGON_UI;
            PcGx.vertices[i].clip[2] = -0.5f;
            PcUiSpace_FrameClipToScene(PcUiSpace_Get(), &PcGx.vertices[i].clip[0], &PcGx.vertices[i].clip[1]);
        }
    }
    // A question's answers, at the foot of the right column
    u8 bg;
    int rect[4], stride;
    answerCount = 0;
    if (BmpMenuList_GetNativeCursor(&bg, rect) && BmpMenuList_GetNativeRows(&answerCursor, &answerCount, &stride)) {
        answerCount = SDL_min(answerCount, 3);
        for (int i = 0; i < answerCount; i++) {
            BOOL label;
            Font *listFont;
            const u16 *text = BmpMenuList_GetNativeOption(i, &label, &listFont);
            const PcUiRect button = { left, frame.right.y + frame.right.height - PC_UI_SPACE_LG - (answerCount - i) * 44.0f + 8, right - left, 36 };
            // The answers come up from the foot of the column, one after another
            const float shown = PcUi_Shown(&answerCount, i, i * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
            const PcUiMotion motion = PcUi_MotionBegin();
            PcUi_SkinControl(PC_MENU_BUTTON, button, i == (walk.target >= 0 && walkAsked ? walk.target : answerCursor), (PcUiAction){ PC_UI_ACTION_MENU, i });
            if (text)
                PcUi_BoxText(font, text, button, PC_UI_SPACE_MD, PC_UI_WHITE, PC_UI_TEXT_BUTTON);
            PcUi_MotionEnd(motion, 0, (1 - shown) * PC_UI_MOTION_TRAVEL, shown);
        }
    } else if (!state.listCount) {
        // Nothing to choose: a click anywhere is the confirming key
        PcUi_Control((PcUiShape){ .rect = frame.content }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
    }
    return true;
}

bool PcLinkUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    if (!PcLinkUi_IsActive())
        return false;
    if (event->type == SDL_EVENT_KEY_DOWN) {
        pendingKeys |= PcUi_EventKey(event);
        return true;
    }
    if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN && event->button.button == SDL_BUTTON_LEFT) {
        KeySystemNativeState state;
        bool known = KeySystem_GetNativeState(&state) && state.font;
        PcUiAction action = PcUi_PointerAction(video, event, &owner, known ? state.listCount + 1 : 0);
        if (action.kind == PC_UI_ACTION_ROW)
            pendingRow = action.value;
        else if (action.kind == PC_UI_ACTION_MENU)
            pendingAnswer = action.value;
        else if (action.kind == PC_UI_ACTION_KEY)
            pendingKeys |= (Uint16)action.value;
        return true;
    }
    return false;
}

// The list and a question's answers are each one column: the port takes up and down, one move and one sound a press, and
// the game's own cursor follows unheard, which also keeps the game's words about the row in step
Uint16 PcLinkUi_FilterKeys(Uint16 keys) {
    static PcUiRepeat repeat = { .previous = PC_UI_KEYS_CARRIED };
    // A or B that a walk has kept from the game: given back while still held it would be a new press to the game,
    // which could confirm or cancel by itself. So it stays out until it is let go.
    static Uint16 spent;
    spent &= keys;
    keys &= ~spent;
    if (!PcLinkUi_IsActive()) {
        pendingRow = pendingAnswer = -1;
        pendingKeys = 0;
        walk.target = -1;
        repeat.previous = PC_UI_KEYS_CARRIED;
        return keys;
    }
    keys |= pendingKeys;
    pendingKeys = 0;
    const Uint16 fresh = keys & ~repeat.previous;
    const Uint16 moves = PcUiRepeat_Read(&repeat, keys) & (PAD_KEY_UP | PAD_KEY_DOWN);
    if (pendingRow >= 0) {
        KeySystem_SetNativeListCursor(pendingRow);
        keys |= PAD_BUTTON_A;
        pendingRow = -1;
        walk.target = -1;
    }
    KeySystemNativeState state;
    const bool known = KeySystem_GetNativeState(&state);
    const bool asked = answerCount != 0;
    const int count = asked ? answerCount : known ? state.listCount : 0;
    const int cursor = asked ? answerCursor : known ? state.listCursor : 0;
    if (walkAsked != asked)
        walk.target = -1;
    walkAsked = asked;
    // A clicked answer: the list's own cursor is walked to it and confirmed
    if (pendingAnswer >= 0 && asked)
        walk = (PcUiWalk){ .target = pendingAnswer };
    pendingAnswer = -1;
    if (!count) {
        walk.target = -1;
        return keys;
    }
    // Going back waits for nothing
    if (fresh & PAD_BUTTON_B)
        walk.target = -1;
    // A walk begun on the tick of a B would swallow it
    if (moves && count > 1 && !(fresh & PAD_BUTTON_B)) {
        const int to = PcUi_GridMove(walk.target >= 0 ? walk.target : cursor, count, 1, moves);
        if (walk.target < 0)
            walk = (PcUiWalk){ 0 };
        walk.target = to;
        walk.stay = true;
        GFL_SndSEPlay(SEQ_SE_SELECT1);
    }
    // Confirm pressed while the game's cursor is still on its way is for the row drawn as chosen
    if (walk.target >= 0 && (fresh & PAD_BUTTON_A))
        walk.stay = false;
    Uint16 back = PAD_KEY_UP, forward = PAD_KEY_DOWN;
    // The list goes round by itself, so it is sent the short way; the question's does not
    if (!asked && walk.target >= 0)
        back = forward = (walk.target - cursor + count) % count * 2 <= count ? PAD_KEY_DOWN : PAD_KEY_UP;
    if (walk.target >= 0)
        spent |= keys & (PAD_BUTTON_A | PAD_BUTTON_B);
    keys = PcUiWalk_Keys(&walk, cursor, keys & ~spent, back, forward);
    return walk.target >= 0 ? keys : keys & ~(PAD_KEY_UP | PAD_KEY_DOWN);
}
