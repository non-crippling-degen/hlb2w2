#include "pokestar.h"
#include "../ui_motion.h"
#include "app/pkwd_record_monitor.h"
#include "app/pkwd_selectscreen.h"
#include "gfl/key.h"
#include "gfl/ui.h"
#include "save/player_info.h"
#include "save/pokewood.h"
#include "system/poke_icon.h"
#include "text/system/pokewood_lines.h"

// The record monitor in the studio's lobby: the most each movie has earned, and who played in it then.

enum { ROWS = 7, CAST = 6 };
static PcUiInput input;
static PcUiWalk walk = { .target = -1 };
static u32 start;

static const void *Owner(void) {
    PkwdRecordMonitorNativeState state;
    return PkwdRecordMonitor_GetNativeState(&state) ? state.owner : NULL;
}
static void Reset(void) {
    input = (PcUiInput){ 0 };
    walk = (PcUiWalk){ .target = -1 };
    start = 0;
}

// The record fades in as another is chosen, but for its takings, which count up instead
static void DrawRecord(const PkwdRecordMonitorNativeState *state, PcUiRect rest) {
    const float alpha = 1 - PcUi_Changed(&input, 0, state->selected, PC_UI_MOTION_PANEL);
    PcUiMotion motion = PcUi_MotionBegin();
    Font *font = state->font;
    PkwdRecordMonitorNativeMovie movie;
    PkwdRecordMonitor_GetNativeMovie(state->selected, &movie);
    const PokewoodRecord *record = PokewoodSave_GetRecord(state->save, movie.movie);
    const PcUiRect poster = { rest.x + 8, rest.y, 464, 290 };
    const float right = rest.x + rest.width;
    PkwdNativePoster looks;
    PkwdSelectScreen_GetNativePoster(movie.movie, &looks);
    u32 species, form, sex;
    PokeIcon_UnpackSpecies(record->cast[0], &species, &form, &sex);
    WordSet_LoadSpeciesName(PcFilm_Words(), 0, species);
    copyVarForText(PcFilm_Words(), 1, state->playerInfo);
    u16 line[256];
    SDL_memcpy(line, PcFilm_Text(PcFilm_Bank(), looks.lines[getTrainerGender(state->playerInfo) != 0], PcFilm_Words()), sizeof(line));
    PcFilm_Poster(font, poster, movie.movie, line);
    if (movie.best) {
        // Red, as the original's band for it
        PcUi_Fill(poster.x, poster.y, poster.width, 32, -0.39f, PC_UI_FIGHT, 1);
        PcFilm_Mark(PC_FILM_BEST, poster.x + 8, poster.y, 2);
        PcFilm_Mark(PC_FILM_BEST, poster.x + poster.width - 56, poster.y, 2);
        PcUi_BoxText(font, PcFilm_Text(PcFilm_Bank(), PokewoodLines_Text_HighestGrossingFilm, NULL), (PcUiRect){ poster.x + 56, poster.y, poster.width - 112, 32 }, 4,
                     PC_UI_WHITE, PC_UI_TEXT_BUTTON);
    }
    rest.y += poster.height + 18;
    PcFilm_Section(font, PokewoodLines_Text_RecordBoxOfficeGross, NULL, rest, 0);
    PcUi_MotionEnd(motion, 0, 0, alpha);
    const float grown = PcUi_Shown(&walk, movie.movie, 0, PC_UI_MOTION_VALUE);
    const u16 *gross = PcFilm_Gross((s32)(SDL_clamp(record->score, -9998, 9999) * grown));
    PcUi_LineText(font, gross, rest.x, rest.y + 30, rest.x + 300, PC_UI_WHITE, PC_UI_TEXT_HERO_VALUE);
    motion = PcUi_MotionBegin();
    for (u32 i = 0; i < 3; i++)
        if (movie.stars & 1u << i)
            PcFilm_Mark(PC_FILM_STAR + i, right - 192 + i * 64, rest.y + 14, 2);
    rest.y += 98;
    PcFilm_Section(font, PokewoodLines_Text_Featuring_2, NULL, rest, 0);
    PcUi_LineText(font, PcFilm_Text(PcFilm_Bank(), PokewoodLines_Text_Empty_13, PcFilm_Words()), rest.x + 120, rest.y - 2, right, PC_UI_INK, PC_UI_TEXT_VALUE);
    for (u32 i = 0; i < CAST; i++) {
        PokeIcon_UnpackSpecies(record->cast[i], &species, &form, &sex);
        if (!species)
            continue;
        PcFilm_Icon(i, species, form, sex, rest.x + i * 80, rest.y + 20, 64);
        if (record->famousCast & 1 << i)
            PcFilm_Mark(PC_FILM_FAMOUS, rest.x + i * 80 + 44, rest.y + 58, 2);
    }
    PcUi_MotionEnd(motion, 0, 0, alpha);
}

static bool Draw(void) {
    PkwdRecordMonitorNativeState state;
    if (!PkwdRecordMonitor_GetNativeState(&state))
        return false;
    PcUiInput_Sync(&input, state.owner, 0);
    PcUi_BeginControls(input.owner, input.phase);
    char counter[32];
    SDL_snprintf(counter, sizeof(counter), "%d / %d", SDL_min(state.selected + 1, state.count), state.count);
    const PcUiMenuFrame frame = PcUiFrame_Panel(state.font, "POKÉSTAR STUDIOS", "BOX-OFFICE RECORDS", counter, PC_UI_CATEGORY_VERSION,
                                                "Up/Down: Movie   Left/Right: Page   {B}: Back");
    start = PcUi_ListStart(start, state.selected, ROWS, state.count);
    PcFilm_Strip(frame.left, start, ROWS, state.count);
    for (u32 row = 0; row < ROWS && start + row < (u32)state.count; row++) {
        const u32 index = start + row;
        PkwdRecordMonitorNativeMovie movie;
        PkwdRecordMonitor_GetNativeMovie(index, &movie);
        const PcUiRect rect = PcFilm_Row(frame.left, row, ROWS);
        const PcUiMotion motion = PcUi_MotionBegin();
        PcFilm_Frame(rect, PcFilm_Color(movie.movie), index == (u32)state.selected, (PcUiAction){ PC_UI_ACTION_ROW, index });
        if (movie.isNew || movie.isNewRecord)
            PcFilm_Mark(movie.isNew ? PC_FILM_NEW : PC_FILM_RECORD, rect.x + (movie.isNew ? 9 : 17), rect.y + rect.height / 2 - 16, 2);
        PcUi_BoxText(state.font, PcFilm_Title(movie.movie), (PcUiRect){ rect.x + PC_FILM_ROW_HEAD, rect.y, rect.width - PC_FILM_ROW_HEAD, rect.height }, 16,
                     PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
        // The rows come up one after another; a list that scrolls stays
        const float in = PcUi_Shown(&start, row, row * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
        PcUi_MotionEnd(motion, (in - 1) * PC_UI_MOTION_TRAVEL, 0, in);
    }
    PcUiFrame_SubPanel(frame.right);
    if (state.count)
        DrawRecord(&state, PcUi_InsetRect(frame.right, PC_UI_SPACE_LG));
    return true;
}

static bool Event(PcVideo *video, const SDL_Event *event) {
    PkwdRecordMonitorNativeState state;
    if (!PkwdRecordMonitor_GetNativeState(&state))
        return false;
    PcUiInput_Sync(&input, state.owner, 0);
    return PcUiInput_Event(&input, video, event);
}

static Uint16 Filter(Uint16 keys) {
    PkwdRecordMonitorNativeState state;
    if (!PkwdRecordMonitor_GetNativeState(&state))
        return keys;
    PcUiInput_Sync(&input, state.owner, 0);
    Uint16 pressed;
    PcUiAction action;
    keys = PcUiInput_Read(&input, keys, &pressed, &action);
    if (action.kind == PC_UI_ACTION_ROW)
        walk = (PcUiWalk){ .target = action.value };
    else if (pressed)
        walk.target = -1;
    // The game drops a key while it still writes the page of the last one, so a click's walk waits for it
    if (walk.target >= 0 && !state.ready)
        return 0;
    keys = PcFilm_KeysRound(keys, state.ready ? pressed : 0, state.selected, state.count);
    keys = PcUiWalk_Keys(&walk, state.selected, keys, PAD_KEY_UP, PAD_KEY_DOWN);
    if (keys)
        GCTX_HIDSetUsingTouch(FALSE);
    return keys;
}

const PcScreen PcPokestarRecords = { Owner, Reset, Draw, Filter, Event };
