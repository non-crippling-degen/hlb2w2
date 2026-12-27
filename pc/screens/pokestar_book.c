#include "pokestar.h"
#include "../menu_apps.h"
#include "../ui_motion.h"
#include "../ui_assets.h"
#include "app/pkwd_book.h"
#include "constants/arc.h"
#include "constants/pokemon.h"
#include "constants/text_banks.h"
#include "gfl/heap.h"
#include "gfl/key.h"
#include "gfl/ui.h"
#include "pml/poke_party.h"
#include "pml/species_names.h"
#include "pml/move.h"
#include "save/player_info.h"
#include "system/wordset.h"
#include "text/system/event_pass_power_startmenu.h"
#include "text/system/pokewood_lines.h"

// The book of scripts: the movies there are to film, each with its poster, its plot and its goal, and the cast that
// plays in it, a page for the people and one for each Pokémon.

enum { ROWS = 7 };
static PcUiInput input;
static PcUiWalk walk = { .target = -1 };
static u32 start;
static MsgData *itemNames, *abilityNames, *moveNames, *costars;

static const void *Owner(void) {
    PkwdBookNativeState state;
    return PkwdBook_GetNativeState(&state) ? state.owner : NULL;
}
static void Reset(void) {
    input = (PcUiInput){ 0 };
    walk = (PcUiWalk){ .target = -1 };
    start = 0;
}
static void Sync(const PkwdBookNativeState *state) {
    PcUiInput_Sync(&input, state->owner, state->details ? 2 : state->menu != NULL);
}

// A row of a list that comes up, after the rows above it
static void RowIn(PcUiMotion from, u32 row) {
    const float in = PcUi_Shown(&start, row, SDL_min(row % 16, 8u) * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
    PcUi_MotionEnd(from, (in - 1) * PC_UI_MOTION_TRAVEL, 0, in);
}

// What the script is about and what it asks for
static void DrawScript(Font *font, u32 movie, PcUiRect rest) {
    rest.y = PcFilm_Section(font, PokewoodLines_Text_Plot, PcFilm_Text(PcFilm_Bank(), PokewoodLines_Text_HeroBattlesMaskedMan + movie, NULL), rest, 2);
    PcFilm_Section(font, PokewoodLines_Text_Mission, PcFilm_Text(PcFilm_Bank(), PokewoodLines_Text_KnockOutOpponentEvery + movie, NULL), rest, 2);
}

static void DrawScripts(const PkwdBookNativeState *state, PcUiMenuFrame frame, u32 movie) {
    Font *font = state->font;
    start = PcUi_ListStart(start, state->selected, ROWS, state->count);
    PcFilm_Strip(frame.left, start, ROWS, state->count);
    for (u32 row = 0; row < ROWS && start + row < (u32)state->count; row++) {
        const u32 index = start + row;
        BOOL isNew;
        const u32 each = PkwdBook_GetNativeMovie(index, &isNew);
        const PcUiRect rect = PcFilm_Row(frame.left, row, ROWS);
        const PcUiMotion motion = PcUi_MotionBegin();
        PcFilm_Frame(rect, PcFilm_Color(each), index == (u32)state->selected, (PcUiAction){ state->menu ? PC_UI_ACTION_NONE : PC_UI_ACTION_ROW, index });
        if (isNew)
            PcFilm_Mark(PC_FILM_NEW, rect.x + 9, rect.y + rect.height / 2 - 16, 2);
        PcUi_BoxText(font, PcFilm_Title(each), (PcUiRect){ rect.x + PC_FILM_ROW_HEAD, rect.y, rect.width - PC_FILM_ROW_HEAD, rect.height }, 16, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
        RowIn(motion, row);
    }
    PcUiFrame_SubPanel(frame.right);
    PcUiRect rest = PcUi_InsetRect(frame.right, PC_UI_SPACE_LG);
    const PcUiRect poster = { rest.x + 8, rest.y, 464, 290 };
    // Another script fades in over the last one's place
    const PcUiMotion details = PcUi_MotionBegin();
    const float alpha = 1 - PcUi_Changed(&input, 0, movie, PC_UI_MOTION_PANEL);
    PcFilm_Poster(font, poster, movie, NULL);
    rest.height -= poster.height + 18;
    rest.y += poster.height + 18;
    if (state->menu) {
        loadPokewoodLineToStrbuf(PcFilm_Words(), 0, movie);
        PcFilm_Question(font, PcFilm_Text(PcFilm_Bank(), PokewoodLines_Text_FilmScript, PcFilm_Words()), state->menu, rest);
    } else
        DrawScript(font, movie, rest);
    PcUi_MotionEnd(details, 0, 0, alpha);
}

static void DrawPeople(const PkwdBookNativeState *state, PcUiRect rest, u32 movie) {
    Font *font = state->font;
    const u32 gender = getTrainerGender(state->playerInfo);
    PcUi_BoxText(font, PcFilm_Title(movie), (PcUiRect){ rest.x, rest.y, rest.width, 36 }, 0, PC_UI_WHITE, PC_UI_TEXT_PANEL_TITLE);
    // The costar in a spotlight
    PcUi_Fill(rest.x, rest.y + 48, rest.width, 376, -0.38f, PC_UI_CANVAS, 1);
    PcUi_Fill(rest.x, rest.y + 374, rest.width, 50, -0.385f, PcFilm_Color(movie), 0.35f);
    PcFilm_Trainer(state->trainerClass, rest.x + rest.width / 2, rest.y + 412, 4);
    rest.y += 438;
    // The costar's part is a trainer's class and name: "World Police" and "Mecha Cop"
    PcFilm_Section(font, PokewoodLines_Text_Role, state->role, rest, 1);
    PcUi_LineText(font, PcFilm_Text(costars, (gender ? EventPassPowerStartmenu_Text_BrycenMan_5 : EventPassPowerStartmenu_Text_BrycenMan) + movie, NULL),
                  rest.x + PcUi_RoleTextWidth(font, state->role, PC_UI_TEXT_VALUE) + 12, rest.y + 26, rest.x + rest.width, PC_UI_INK, PC_UI_TEXT_VALUE);
}

static void DrawPokemon(const PkwdBookNativeState *state, PcUiRect rest, PartyPkm *pkm) {
    Font *font = state->font;
    const float right = rest.x + rest.width, left = rest.x + 212;
    const u32 species = PokeParty_GetParam(pkm, PKM_PARAM_SPECIES, NULL), sex = PokeParty_GetSex(pkm);
    const u32 types[2] = { PokeParty_GetParam(pkm, PKM_PARAM_TYPE1, NULL), PokeParty_GetParam(pkm, PKM_PARAM_TYPE2, NULL) };
    PcUi_Fill(rest.x, rest.y, 200, 200, -0.38f, PC_UI_CANVAS, 1);
    PcUi_PokemonFront(species, PokeParty_GetParam(pkm, PKM_PARAM_FORM, NULL), sex, false, false, rest.x + 100, rest.y + 192, 184, -0.45f);
    PcMenu_Name(font, g_PMLSpeciesNamesResident, species, left, rest.y, right, PC_UI_WHITE, PC_UI_TEXT_PANEL_TITLE);
    WordSetNumber(PcFilm_Words(), 0, PokeParty_GetParam(pkm, PKM_PARAM_LEVEL, NULL), 3, 0, TRUE);
    PcUi_LineText(font, PcFilm_Text(PcFilm_Bank(), PokewoodLines_Text_Lv, PcFilm_Words()), left, rest.y + 46, right, PC_UI_SECONDARY, PC_UI_TEXT_VALUE);
    if (sex < 2)
        PcUi_BattleGender(sex, left + 110, rest.y + 48, 26);
    for (u32 i = 0; i < 2; i++)
        if (!i || types[1] != types[0])
            PcUi_TypeBadge(types[i], i, 6, left + i * 104, rest.y + 88, 96, 26);
    const u32 item = PokeParty_GetParam(pkm, PKM_PARAM_ITEM, NULL);
    PcUi_LineText(font, PcFilm_Text(PcFilm_Bank(), PokewoodLines_Text_Ability, NULL), left, rest.y + 134, right, PcUi_Category()->accent, PC_UI_TEXT_LABEL);
    PcMenu_Name(font, abilityNames, PokeParty_GetParam(pkm, PKM_PARAM_ABILITY, NULL), left, rest.y + 160, right, PC_UI_INK, PC_UI_TEXT_VALUE);
    PcUi_LineText(font, PcFilm_Text(PcFilm_Bank(), PokewoodLines_Text_HeldItems, NULL), rest.x, rest.y + 216, right, PcUi_Category()->accent, PC_UI_TEXT_LABEL);
    if (item)
        PcUi_ItemIcon(item, 6, rest.x, rest.y + 240, 40);
    PcMenu_Name(font, itemNames, item, rest.x + (item ? 52 : 0), rest.y + 244, right, PC_UI_INK, PC_UI_TEXT_VALUE);
    for (u32 i = 0; i < 4; i++) {
        const u32 move = PokeParty_GetParam(pkm, PKM_PARAM_MOVE1 + i, NULL);
        const PcUiRect row = PcUi_RowRect((PcUiRect){ rest.x, rest.y + 296, rest.width, 44 }, 50, i);
        PcUi_Fill(row.x, row.y, row.width, row.height, -0.38f, PC_UI_SURFACE, 1);
        if (!move)
            continue;
        PcUi_TypeBadge(PML_MoveGetParam(move, MOVE_PARAM_TYPE), 2 + i, 6, row.x + 10, row.y + 9, 96, 26);
        PcMenu_Name(font, moveNames, move, row.x + 122, row.y + 7, right - 12, PC_UI_INK, PC_UI_TEXT_VALUE);
    }
}

static void DrawCast(const PkwdBookNativeState *state, PcUiMenuFrame frame, u32 movie) {
    Font *font = state->font;
    const u32 count = PokeParty_GetPkmCount(state->cast), color = PcFilm_Color(movie);
    const PcUiRect last = PcFilm_Row(frame.left, count, ROWS);
    PcUiRect strip = frame.left, script = frame.left;
    // A small cast leaves room for what the script asks of it
    if (count < ROWS - 3) {
        strip.height = last.y + last.height + 10 - strip.y;
        script.y += strip.height + PC_UI_SPACE_MD;
        script.height -= strip.height + PC_UI_SPACE_MD;
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUiFrame_SubPanel(script);
        DrawScript(font, movie, PcUi_InsetRect(script, PC_UI_SPACE_LG));
        RowIn(motion, 16 + count + 1);
    }
    PcFilm_Strip(strip, 0, ROWS, 0);
    for (u32 row = 0; row <= count; row++) {
        const PcUiRect rect = PcFilm_Row(frame.left, row, ROWS);
        const float text = rect.x + PC_FILM_ROW_HEAD + 20, right = rect.x + rect.width - 16, y = rect.y + rect.height / 2 - 18;
        const PcUiMotion motion = PcUi_MotionBegin();
        PcFilm_Frame(rect, color, row == (u32)state->castPage, (PcUiAction){ PC_UI_ACTION_ROW, row });
        if (!row) {
            PcUi_LineText(font, PcFilm_Text(PcFilm_Bank(), PokewoodLines_Text_Cast, NULL), text, y, right, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
            RowIn(motion, 16);
            continue;
        }
        PartyPkm *pkm = PokeParty_GetPkm(state->cast, row - 1);
        const u32 sex = PokeParty_GetSex(pkm);
        PcFilm_Icon(row - 1, PokeParty_GetParam(pkm, PKM_PARAM_SPECIES, NULL), PokeParty_GetParam(pkm, PKM_PARAM_FORM, NULL), sex, rect.x + 8, rect.y - 4, 64);
        PcMenu_Name(font, g_PMLSpeciesNamesResident, PokeParty_GetParam(pkm, PKM_PARAM_SPECIES, NULL), text, y, right - 130, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
        if (sex < 2)
            PcUi_BattleGender(sex, right - 118, y + 4, 26);
        WordSetNumber(PcFilm_Words(), 0, PokeParty_GetParam(pkm, PKM_PARAM_LEVEL, NULL), 3, 0, TRUE);
        PcUi_LineText(font, PcFilm_Text(PcFilm_Bank(), PokewoodLines_Text_Lv, PcFilm_Words()), right - 86, y + 3, right, PC_UI_WHITE, PC_UI_TEXT_VALUE);
        RowIn(motion, 16 + row);
    }
    PcUiFrame_SubPanel(frame.right);
    const PcUiRect rest = PcUi_InsetRect(frame.right, PC_UI_SPACE_LG);
    if (state->castPage)
        DrawPokemon(state, rest, PokeParty_GetPkm(state->cast, state->castPage - 1));
    else
        DrawPeople(state, rest, movie);
}

static bool Draw(void) {
    PkwdBookNativeState state;
    if (!PkwdBook_GetNativeState(&state))
        return false;
    if (!costars) {
        itemNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ITEM_NAMES, HEAPID_SYSTEM);
        abilityNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ABILITY_NAMES, HEAPID_SYSTEM);
        moveNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_MOVE_NAMES, HEAPID_SYSTEM);
        costars = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_EVENT_PASS_POWER_STARTMENU, HEAPID_SYSTEM);
    }
    Sync(&state);
    PcUi_BeginControls(input.owner, input.phase);
    char counter[32];
    if (state.details)
        SDL_snprintf(counter, sizeof(counter), "%d / %u", state.castPage + 1, PokeParty_GetPkmCount(state.cast) + 1);
    else
        SDL_snprintf(counter, sizeof(counter), "%d / %d", state.selected + 1, state.count);
    const PcUiMenuFrame frame = PcUiFrame_Panel(state.font, "POKÉSTAR STUDIOS", state.details ? "CAST" : "SCRIPTS", counter, PC_UI_CATEGORY_VERSION,
                                                state.details ? "Up/Down: Cast   {B}: Back to the scripts"
                                                : state.menu  ? "Up/Down: Choose   {A}: Select   {B}: Back"
                                                              : "Up/Down: Script   Left/Right: Page   {A}: Choose   {B}: Back");
    BOOL isNew;
    const u32 movie = PkwdBook_GetNativeMovie(state.selected, &isNew);
    // The scripts are one page of the right side and each of the cast's another
    PcUiFrame_Page(state.details ? 1 + state.castPage : 0, frame.right);
    if (state.details)
        DrawCast(&state, frame, movie);
    else
        DrawScripts(&state, frame, movie);
    return true;
}

static bool Event(PcVideo *video, const SDL_Event *event) {
    PkwdBookNativeState state;
    if (!PkwdBook_GetNativeState(&state))
        return false;
    Sync(&state);
    return PcUiInput_Event(&input, video, event);
}

static Uint16 Filter(Uint16 keys) {
    PkwdBookNativeState state;
    if (!PkwdBook_GetNativeState(&state))
        return keys;
    Sync(&state);
    Uint16 pressed;
    PcUiAction action;
    keys = PcUiInput_Read(&input, keys, &pressed, &action);
    if (action.kind == PC_UI_ACTION_ROW)
        walk = (PcUiWalk){ .target = action.value };
    else if (pressed || state.menu)
        walk.target = -1;
    keys |= PcFilm_Answer(state.menu, action);
    if (state.details) {
        // The pages of the cast, which the game turns with Left and Right, stand one under the other here
        const Uint16 up = keys & PAD_KEY_UP ? PAD_KEY_LEFT : 0, down = keys & PAD_KEY_DOWN ? PAD_KEY_RIGHT : 0;
        keys = (keys & ~(PAD_KEY_UP | PAD_KEY_DOWN)) | up | down;
    }
    // The game drops a key while it still writes the page of the last one, so a click's walk waits for it
    if (walk.target >= 0 && !state.ready)
        return 0;
    if (state.details)
        keys = PcUiWalk_Keys(&walk, state.castPage, keys, PAD_KEY_LEFT, PAD_KEY_RIGHT);
    else if (!state.menu) {
        keys = PcFilm_KeysRound(keys, state.ready ? pressed : 0, state.selected, state.count);
        keys = PcUiWalk_Keys(&walk, state.selected, keys, PAD_KEY_UP, PAD_KEY_DOWN);
    }
    if (keys)
        GCTX_HIDSetUsingTouch(FALSE);
    return keys;
}

const PcScreen PcPokestarBook = { Owner, Reset, Draw, Filter, Event };
