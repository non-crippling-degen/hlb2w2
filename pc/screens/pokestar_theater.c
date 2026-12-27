#include "pokestar.h"
#include "../menu_apps.h"
#include "../ui_motion.h"
#include "app/pkwd_selectscreen.h"
#include "constants/sound.h"
#include "gfl/key.h"
#include "gfl/sound.h"
#include "gfl/ui.h"
#include "save/player_info.h"
#include "text/system/pokewood_lines.h"

// The theater's eight screens, two pages of the game's in one list: the movie on each, to watch, to take off or to read
// about.

enum { ROWS = 8, PAGE = 4 };
static PcUiInput input;
// The row a click or a step to the other page asked for, or -1, and whether to pick the movie once there
static int target = -1;
static bool pick;
static unsigned phase;

static const void *Owner(void) {
    PkwdSelectScreenNativeState state;
    return PkwdSelectScreen_GetNativeState(&state) ? state.owner : NULL;
}
static void Reset(void) {
    input = (PcUiInput){ 0 };
    target = -1;
}
static void Sync(const PkwdSelectScreenNativeState *state) {
    PcUiInput_Sync(&input, state->owner, state->details ? 2 : state->menu != NULL);
}
static int Selected(const PkwdSelectScreenNativeState *state) {
    return state->cursor < 0 ? -1 : (int)state->page * PAGE + state->cursor;
}

static void DrawDate(Font *font, const PkwdSelectScreenNativeMovie *movie, float x, float y) {
    WordSet *words = PcFilm_Words();
    WordSetNumber(words, 0, 2000 + (u8)(movie->date >> 24), 4, 0, TRUE);
    WordSetNumber(words, 1, (u8)(movie->date >> 16), 2, 2, TRUE);
    WordSetNumber(words, 2, (u8)(movie->date >> 8), 2, 2, TRUE);
    PcUi_LineText(font, PcFilm_Text(PcFilm_Bank(), PokewoodLines_Text_Empty_14, words), x, y, x + 170, PC_UI_INK, PC_UI_TEXT_VALUE);
    WordSetNumber(words, 0, (u8)(movie->time >> 16), 2, 2, TRUE);
    WordSetNumber(words, 1, (u8)(movie->time >> 8), 2, 2, TRUE);
    PcUi_LineText(font, PcFilm_Text(PcFilm_Bank(), PokewoodLines_Text_Empty_15, words), x + 180, y, x + 280, PC_UI_INK, PC_UI_TEXT_VALUE);
}

static void DrawMovie(const PkwdSelectScreenNativeState *state, PcUiRect rest, const PkwdSelectScreenNativeMovie *movie) {
    Font *font = state->font;
    const PcUiRect poster = { rest.x + 8, rest.y, 464, 290 };
    PkwdNativePoster looks;
    PkwdSelectScreen_GetNativePoster(movie->movie, &looks);
    // The line and the title are one after the other in PcFilm_Text's string, so the line is kept here
    u16 line[256];
    SDL_memcpy(line, PcFilm_Text(PcFilm_Bank(), looks.lines[getTrainerGender(state->playerInfo) != 0], movie->wordSet), sizeof(line));
    PcFilm_Poster(font, poster, movie->movie, line);
    // What the audience made of it, once it was watched
    static const u8 ranks[] = { 1, 0, 2, 2 };
    if (movie->watched)
        PcFilm_Mark(PC_FILM_STAR + ranks[movie->rank & 3], poster.x + poster.width - 74, poster.y + 10, 2);
    rest.height -= poster.height + 18;
    rest.y += poster.height + 18;
    if (state->question) {
        PcFilm_Question(font, state->question, state->menu, rest);
        return;
    }
    for (u32 i = 0; i < 6; i++)
        if (movie->cast[i])
            PcFilm_Icon(i, movie->cast[i], 0, 0, rest.x + i * 80, rest.y + 14, 64);
    PcFilm_Section(font, PokewoodLines_Text_Featuring, NULL, rest, 0);
    rest.y += 86;
    // What is below fades over as the details open and close
    const float alpha = 1 - PcUi_Changed(&phase, 0, state->details, PC_UI_MOTION_PANEL);
    if (state->details) {
        // The takings count up, by themselves
        const u16 *gross = movie->watched ? PcFilm_Gross((s32)(movie->gross * PcUi_Shown(&pick, movie->movie, 0, PC_UI_MOTION_VALUE)))
                                          : PcFilm_Text(PcFilm_Bank(), PokewoodLines_Text_Billion_2, NULL);
        PcUi_LineText(font, gross, rest.x + 230, rest.y - 3, rest.x + rest.width, PC_UI_INK, PC_UI_TEXT_VALUE);
        const PcUiMotion motion = PcUi_MotionBegin();
        PcFilm_Section(font, PokewoodLines_Text_BoxOfficeGrosses, NULL, rest, 0);
        rest.y += 32;
        PcFilm_Section(font, PokewoodLines_Text_Summary, PcFilm_Text(PcFilm_Bank(), movie->movie, NULL), rest, 2);
        PcUi_MotionEnd(motion, 0, 0, alpha);
        return;
    }
    const PcUiMotion motion = PcUi_MotionBegin();
    PcFilm_Section(font, PokewoodLines_Text_ReleaseDate, NULL, rest, 0);
    DrawDate(font, movie, rest.x, rest.y + 28);
    PcUi_MotionEnd(motion, 0, 0, alpha);
}

static bool Draw(void) {
    PkwdSelectScreenNativeState state;
    if (!PkwdSelectScreen_GetNativeState(&state))
        return false;
    Sync(&state);
    Font *font = state.font;
    PcUi_BeginControls(input.owner, input.phase);
    const int selected = target >= 0 && !pick ? target : Selected(&state);
    PkwdSelectScreenNativeMovie movies[ROWS];
    bool showing[ROWS];
    u32 count = 0;
    for (u32 i = 0; i < ROWS; i++)
        count += showing[i] = PkwdSelectScreen_GetNativeMovie(i, &movies[i]);
    char counter[32];
    SDL_snprintf(counter, sizeof(counter), "%u %s", count, count == 1 ? "MOVIE" : "MOVIES");
    const PcUiMenuFrame frame = PcUiFrame_Panel(font, "POKÉSTAR STUDIOS", state.mode == PKWD_SELECTSCREEN_MODE_WATCH ? "NOW SHOWING" : "REMOVE A MOVIE",
                                                counter, PC_UI_CATEGORY_VERSION,
                                                state.details ? "{B}: Back"
                                                : state.menu  ? "Up/Down: Choose   {A}: Select   {B}: Back"
                                                              : "Up/Down: Screen   {A}: Choose   {B}: Back");
    PcFilm_Strip(frame.left, 0, ROWS, 0);
    for (u32 row = 0; row < ROWS; row++) {
        const PcUiRect rect = PcFilm_Row(frame.left, row, ROWS);
        const bool list = !state.menu && !state.details && !state.question;
        const PcUiMotion motion = PcUi_MotionBegin();
        const float in = PcUi_Shown(&input, row, row * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
        PcFilm_Frame(rect, showing[row] ? PcFilm_Color(movies[row].movie) : PC_UI_DIVIDER, (int)row == selected && showing[row],
                     (PcUiAction){ showing[row] && list ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, row });
        const float text = rect.x + PC_FILM_ROW_HEAD + 20, right = rect.x + rect.width - 12;
        PcUi_LineText(font, PcFilm_Text(PcFilm_Bank(), PokewoodLines_Text_Screen1 + row, NULL), text, rect.y + 3, right, showing[row] ? PC_UI_SECONDARY : PC_UI_DISABLED,
                      PC_UI_TEXT_CAPTION);
        if (!showing[row]) {
            PcUi_MotionEnd(motion, (in - 1) * PC_UI_MOTION_TRAVEL, 0, in);
            continue;
        }
        if (!movies[row].watched)
            PcFilm_Mark(PC_FILM_NEW, rect.x + 9, rect.y + rect.height / 2 - 16, 2);
        PcUi_LineText(font, PcFilm_Title(movies[row].movie), text, rect.y + 23, right, PC_UI_WHITE, PC_UI_TEXT_VALUE);
        PcUi_MotionEnd(motion, (in - 1) * PC_UI_MOTION_TRAVEL, 0, in);
    }
    PcUiFrame_SubPanel(frame.right);
    const PcUiRect rest = PcUi_InsetRect(frame.right, PC_UI_SPACE_LG);
    // Another screen's movie fades in over the last one's place
    const PcUiMotion details = PcUi_MotionBegin();
    const float alpha = 1 - PcUi_Changed(&target, 0, selected + 1, PC_UI_MOTION_PANEL);
    if (selected >= 0 && showing[selected])
        DrawMovie(&state, rest, &movies[selected]);
    else
        PcUi_BoxLabel(font, count ? "Choose a screen." : "No movies are showing.", rest, 0, PC_UI_MUTED, PC_UI_TEXT_BODY);
    PcUi_MotionEnd(details, 0, 0, alpha);
    return true;
}

static bool Event(PcVideo *video, const SDL_Event *event) {
    PkwdSelectScreenNativeState state;
    if (!PkwdSelectScreen_GetNativeState(&state))
        return false;
    Sync(&state);
    return PcUiInput_Event(&input, video, event);
}

static bool Showing(int screen) {
    PkwdSelectScreenNativeMovie movie;
    return screen >= 0 && screen < ROWS && PkwdSelectScreen_GetNativeMovie(screen, &movie);
}

static Uint16 Filter(Uint16 keys) {
    PkwdSelectScreenNativeState state;
    if (!PkwdSelectScreen_GetNativeState(&state))
        return keys;
    Sync(&state);
    Uint16 pressed;
    PcUiAction action;
    keys = PcUiInput_Read(&input, keys, &pressed, &action);
    if (keys)
        GCTX_HIDSetUsingTouch(FALSE);
    keys |= PcFilm_Answer(state.menu, action);
    if (!state.ready) {
        if (state.menu || state.details)
            target = -1;
        return target < 0 ? keys : 0;
    }
    const int selected = Selected(&state);
    if (action.kind == PC_UI_ACTION_ROW) {
        target = action.value;
        pick = true;
        phase = 0;
    }
    if (target < 0) {
        // The game turns the page with Left and Right and keeps the row: past a page's end the list goes on here, and past
        // its own end it goes round
        const int step = pressed & PAD_KEY_DOWN ? 1 : pressed & PAD_KEY_UP ? -1 : 0;
        int next = (selected + step + ROWS) % ROWS;
        keys &= ~(PAD_KEY_LEFT | PAD_KEY_RIGHT);
        if (!step || selected < 0)
            return keys;
        while (!Showing(next) && next != selected)
            next = (next + step + ROWS) % ROWS;
        // A step inside the page is the game's
        if (next == selected || (next == selected + step && next / PAGE == selected / PAGE))
            return keys;
        GFL_SndSEPlay(SEQ_SE_SELECT1);
        target = next;
        pick = false;
        phase = 0;
    }
    // Two ticks down and two up for each step, as PcUiWalk_Keys does, for no longer than the longest way takes
    const unsigned beat = phase++;
    PcUiWalk_Mute();
    if (beat > 120 || (selected == target && !pick)) {
        target = -1;
        return 0;
    }
    if (beat % 4 >= 2)
        return 0;
    if (selected == target) {
        target = -1;
        return PAD_BUTTON_A;
    }
    if (selected < 0)
        return PAD_KEY_DOWN;
    if ((int)state.page != target / PAGE)
        return state.page ? PAD_KEY_LEFT : PAD_KEY_RIGHT;
    return selected < target ? PAD_KEY_DOWN : PAD_KEY_UP;
}

const PcScreen PcPokestarTheater = { Owner, Reset, Draw, Filter, Event };
