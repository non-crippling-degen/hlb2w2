#include "registration_ui.h"

#include <SDL3/SDL.h>

#include "app/pokedex_info.h"
#include "app/pokedex_nickname.h"
#include "app/pokedex_registration.h"
#include "constants/arc.h"
#include "constants/pokemon.h"
#include "constants/text_banks.h"
#include "dex_ui.h"
#include "gfl/arc_util.h"
#include "gfl/fade.h"
#include "gfl/heap.h"
#include "gfl/key.h"
#include "gfl/msg.h"
#include "gx_backend.h"
#include "pml/personal.h"
#include "pml/poke_party.h"
#include "pml/species_names.h"
#include "start_ui.h"
#include "text/system/btl_server_flow_title.h"
#include "ui_assets.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_space.h"
#include "ui_widgets.h"

// One pixel of the picture is this many logical ones. The picture is 320 by 180, and goes on above and below that in
// a window that is taller.
enum { PIXEL = 4, ACROSS = PC_UI_WIDTH / PIXEL, FIRST_ROW = -32, LAST_ROW = 212 };
enum { SLIDE = 320, WORDS_AT = SLIDE, REVEAL_AT = 900, REVEAL = 600 };
// Where the Pokémon stands
enum { MIDDLE = PC_UI_WIDTH / 2, FLOOR = 520 };
enum { BLACK_HALF, WHITE_HALF, HALVES };
enum { LINE = 40, LEFT = 56, RIGHT = 880, RIGHT_END = 1232 };
static const u32 BLACK = 0x121216, WHITE = 0xf4f4f6, ON_BLACK = 0xa9a9b4, ON_WHITE = 0x5b5b66;

// The screen's own picture (PcUi_PictureTexture) holds the Pokémon at its corner, and beside it what is drawn in one
// colour: the Pokémon's outline and its footprint
enum { OUTLINE_LEFT = 104, FOOTPRINT_LEFT = 208, FOOTPRINT = 16 };

typedef struct {
    s16 row, from, to;
    u8 half;
    u32 color;
} Run;

static struct {
    PokedexRegistrationParam *param;
    // When the picture was first drawn, the entry read and the question answered; 0 for not yet
    Uint64 shown, read, left;
    bool asked;
    u16 species, form;
    u8 types[2];
    u16 title[48], name[24], category[48], height[24], weight[24], entry[256];
    char number[8];
    SDL_Rect picture;
    int scale;
    bool footprint;
} state;

// The game's process is this file's (pc/CMakeLists.txt gives its table and three of its calls other names in
// pokedex_registration.c)
extern const GameProcFunctions PcRegistration_Game;
void PcRegistration_SetReady(PokedexInfo *info);
void PcRegistration_Ask(PokedexNickname *nickname);
void PcRegistration_Fade(u32 mode, s32 from, s32 to, s32 slowness);

void PcRegistration_SetReady(PokedexInfo *info) {
    state.read = SDL_GetTicks();
    PokedexInfo_SetReady(info);
}

void PcRegistration_Ask(PokedexNickname *nickname) {
    state.asked = true;
    PokedexNickname_Start(nickname);
}

void PcRegistration_Fade(u32 mode, s32 from, s32 to, s32 slowness) {
    if (to)
        state.left = SDL_GetTicks();
    GFL_FadeSet(mode, from, to, slowness);
}

static void Message(u16 bank, u32 id, u16 *text, u32 size) {
    MsgData *messages = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, bank, HEAPID_USER);
    GFL_MsgDataLoadRawStr(messages, id, text, size);
    GFL_MsgDataFree(messages);
}

static void LoadWords(void) {
    PartyPkm *pkm = state.param->pkm;
    state.species = (u16)PokeParty_GetParam(pkm, PKM_PARAM_SPECIES, NULL);
    state.form = (u16)PokeParty_GetParam(pkm, PKM_PARAM_FORM, NULL);
    state.types[0] = (u8)PML_PersonalGetParamSingle(state.species, state.form, PERSONAL_TYPE_1);
    state.types[1] = (u8)PML_PersonalGetParamSingle(state.species, state.form, PERSONAL_TYPE_2);
    // As the game's entry has it: a form's messages follow its species' through a table of next forms (pokedex_info.c)
    enum { NEXT_FORMS_ARC = 97 };
    u16 *next = GFL_ArcSysReadHeapNew(NEXT_FORMS_ARC, 0, HEAPID_USER), message = state.species;
    for (u32 i = 0; i < state.form && message; i++)
        message = next[message];
    GFL_HeapFree(next);
    if (!message)
        message = state.species;
    u16 number = state.species;
    if (!state.param->nationalDex) {
        u16 *regional = PML_PersonalLoadRegionalDexTable(HEAPID_USER, NULL);
        number = regional[state.species];
        GFL_HeapFree(regional);
    }
    enum { NO_NUMBER = 999 };
    if (number == NO_NUMBER)
        SDL_strlcpy(state.number, "---", sizeof(state.number));
    else
        SDL_snprintf(state.number, sizeof(state.number), "%03u", number);
    Message(TEXT_BANK_BTL_SERVER_FLOW_TITLE, BtlServerFlowTitle_Text_PokedexRegistrationCompleted, state.title, SDL_arraysize(state.title));
    GFL_MsgDataLoadRawStr(g_PMLSpeciesNamesResident, state.species, state.name, SDL_arraysize(state.name));
    Message(TEXT_BANK_SPECIES_CATEGORIES, state.species, state.category, SDL_arraysize(state.category));
    Message(TEXT_BANK_POKEDEX_HEIGHTS, message, state.height, SDL_arraysize(state.height));
    Message(TEXT_BANK_POKEDEX_WEIGHTS, message, state.weight, SDL_arraysize(state.weight));
    Message(TEXT_BANK_POKEDEX_ENTRIES, message, state.entry, SDL_arraysize(state.entry));
}

static BOOL Init(GameProc *proc, u32 *step, void *param, void *work) {
    SDL_zero(state);
    state.param = param;
    LoadWords();
    return PcRegistration_Game.init(proc, step, param, work);
}

// The game's own picture takes two seconds to open before the cry and two more to give way to the question. Nobody sees
// it: its steps are taken faster, for the cry to come with the colours and the question when the words are gone.
static BOOL Main(GameProc *proc, u32 *step, void *param, void *work) {
    enum { OPENING = 2, CLOSING = 6 };
    BOOL done = FALSE;
    for (int i = 0; !done && i < (state.asked ? 1 : state.read ? CLOSING : OPENING); i++)
        done = PcRegistration_Game.main(proc, step, param, work);
    return done;
}

static BOOL Exit(GameProc *proc, u32 *step, void *param, void *work) {
    state.param = NULL;
    return PcRegistration_Game.exit(proc, step, param, work);
}

const GameProcFunctions POKEDEX_REGISTRATION_PROC_FUNCTIONS = { Init, Main, Exit };

bool PcRegistration_Leaving(void) {
    return state.param && state.left;
}

// From 0 to 1 over the milliseconds after a delay, fast at first
static float Out(Uint64 since, unsigned delay, unsigned milliseconds) {
    const Uint64 now = SDL_GetTicks();
    if (PcUi_ReducedMotion() || now >= since + delay + milliseconds)
        return 1;
    const float left = now > since + delay ? 1 - (float)(now - since - delay) / milliseconds : 1;
    return 1 - left * left * left;
}

// The seam runs from the top right to the bottom left: its place across at a row
static float Seam(float row) {
    return 214 - 0.6f * row;
}

typedef struct {
    float x, y;
} Point;

static bool Inside(const Point *corner, Point at) {
    bool more = false, less = false;
    for (int i = 0; i < 3; i++) {
        const Point a = corner[i], b = corner[(i + 1) % 3];
        const float side = (b.x - a.x) * (at.y - a.y) - (b.y - a.y) * (at.x - a.x);
        more |= side > 0;
        less |= side < 0;
    }
    return !(more && less);
}

// The outline of a Poké Ball behind the Pokémon
static bool OnBall(float x, float y) {
    const float down = y - 84.5f, away = SDL_sqrtf((x - 159.5f) * (x - 159.5f) + down * down);
    return (away > 76 && away < 82) || (away > 20 && away < 26) || (SDL_fabsf(down) < 3 && away >= 26 && away <= 76);
}

static u32 PixelColor(int half, int x, int y) {
    // The crystals that stand out of the seam to its left; those to its right are the same in another order
    static const struct {
        s16 row, length, width, rise;
    } ice[] = { { -29, 26, 8, 10 }, { -17, 38, 7, 16 }, { -4, 30, 8, 4 },   { 12, 17, 6, 12 },  { 25, 36, 8, 14 },  { 41, 20, 6, 6 },
                { 53, 44, 9, 20 },  { 70, 25, 7, 4 },   { 82, 50, 10, 16 }, { 99, 27, 7, 18 },  { 111, 40, 9, 6 },  { 127, 20, 6, 12 },
                { 138, 34, 8, 16 }, { 153, 18, 6, 4 },  { 164, 30, 8, 10 }, { 177, 22, 7, 8 },  { 190, 36, 8, 4 }, { 204, 24, 7, 6 } };
    static const u32 lit[HALVES] = { 0x3fb4d6, 0xd4f7fd }, dark[HALVES] = { 0x175f86, 0x8fdcee }, edge[HALVES] = { 0x0d3a57, 0x4cbbd8 },
                     ground[HALVES] = { 0x121216, 0xf4f4f6 }, ball[HALVES] = { 0x212129, 0xe0e0e6 };
    const float side = half == WHITE_HALF ? 1 : -1;
    const Point at = { (float)x, (float)y };
    for (u32 i = 0; i < SDL_arraysize(ice); i++) {
        const u32 other = half == WHITE_HALF ? (i * 5 + 3) % SDL_arraysize(ice) : i;
        const float row = ice[i].row, width = ice[i].width, rise = half == WHITE_HALF ? -0.8f * ice[other].rise : ice[other].rise;
        const Point tip = { Seam(row) + side * ice[other].length, row - rise }, middle = { Seam(row) - side * 3, row - side * width / 4 };
        const Point upper[3] = { { Seam(row - width) - side * 3, row - width }, middle, tip },
                    lower[3] = { middle, { Seam(row + width) - side * 3, row + width }, tip };
        if (Inside(upper, at))
            return lit[half];
        if (Inside(lower, at))
            return dark[half];
    }
    if ((half == WHITE_HALF) == (x < Seam(at.y)))
        return 0;
    return SDL_fabsf(x - Seam(at.y)) < 3 ? edge[half] : OnBall(at.x, at.y) ? ball[half] : ground[half];
}

// The two halves as runs of one colour, worked out once
static void DrawHalves(const float *bounds, const float *offsets) {
    static Run runs[8192];
    static u32 count;
    if (!count)
        for (int half = 0; half < HALVES; half++)
            for (int row = FIRST_ROW; row < LAST_ROW; row++)
                for (int x = 0, from = 0; x < ACROSS && count < SDL_arraysize(runs); from = x) {
                    const u32 color = PixelColor(half, from, row);
                    while (x < ACROSS && PixelColor(half, x, row) == color)
                        x++;
                    if (color)
                        runs[count++] = (Run){ (s16)row, (s16)from, (s16)x, (u8)half, color };
                }
    for (u32 i = 0; i < count; i++) {
        const Run *run = &runs[i];
        const float top = (float)run->row * PIXEL;
        if (top >= bounds[3] || top + PIXEL <= bounds[1])
            continue;
        // The ground goes on to the window's edges
        const float from = run->from ? (float)run->from * PIXEL : SDL_min(bounds[0], 0.0f), to = run->to < ACROSS ? (float)run->to * PIXEL : SDL_max(bounds[2], (float)PC_UI_WIDTH);
        PcUi_Fill(from + offsets[run->half], top, to - from, PIXEL, run->half == WHITE_HALF ? -0.31f : -0.30f, run->color, 1);
    }
}

static void LoadPictures(void) {
    PartyPkm *pkm = state.param->pkm;
    u16 *pixels = (u16 *)(PcUiTextures + PC_UI_PICTURE_BASE);
    if (!PcUi_LoadPokemonFront(state.species, state.form, PokeParty_GetParam(pkm, PKM_PARAM_SEX, NULL), PokeParty_IsRare(pkm), &state.picture))
        return;
    const SDL_Rect shown = state.picture;
    for (int y = 0; y < shown.h; y++)
        for (int x = 0; x < shown.w; x++)
            pixels[y * PC_UI_PICTURE_SIDE + OUTLINE_LEFT + x] = pixels[(shown.y + y) * PC_UI_PICTURE_SIDE + shown.x + x] & 0x8000 ? 0xffff : 0;
    enum { ROOM_ACROSS = 440, ROOM_UP = 420 };
    state.scale = SDL_clamp(SDL_min(ROOM_ACROSS / shown.w, ROOM_UP / shown.h), 4, 8);
    const u16 *footprint = PcDexUi_Footprint(state.species, state.form);
    state.footprint = false;
    for (int i = 0; i < FOOTPRINT * FOOTPRINT; i++) {
        pixels[i / FOOTPRINT * PC_UI_PICTURE_SIDE + FOOTPRINT_LEFT + i % FOOTPRINT] = footprint[i] ? 0xffff : 0;
        state.footprint |= footprint[i] != 0;
    }
}

static void Picture(float x, float y, float width, float height, float depth, u32 color, int left, int top, int across, int down) {
    PcUi_Quad(x, y, width, height, depth, ((color >> 16) & 255) / 255.0f, ((color >> 8) & 255) / 255.0f, (color & 255) / 255.0f, PcUi_PictureTexture(),
              (float)left, (float)top, (float)across, (float)down);
}

// The Pokémon is cut by the seam and comes and goes with the halves. Its colours reach down to a row; under that it is
// an outline, on each half in the other's colour.
static void DrawPokemon(const float *offsets, int colored) {
    const SDL_Rect shown = state.picture;
    const int scale = state.scale, left = (MIDDLE - shown.w * scale / 2) / PIXEL * PIXEL, top = FLOOR - shown.h * scale;
    // Its shadow
    enum { SHADOW_WIDTH = 72, SHADOW_ROWS = 10, SHADOW_LEFT = MIDDLE / PIXEL - SHADOW_WIDTH / 2, SHADOW_TOP = (FLOOR - 20) / PIXEL };
    for (int row = 0; row < SHADOW_ROWS; row++) {
        const float up = (row - 4.5f) / (SHADOW_ROWS / 2), reach = SDL_floorf(SHADOW_WIDTH / 2 * SDL_sqrtf(1 - up * up) + 0.5f);
        const float middle = SHADOW_LEFT + SHADOW_WIDTH / 2, from = middle - reach, to = middle + reach;
        const float cut = SDL_clamp(SDL_ceilf(Seam((float)(SHADOW_TOP + row))), from, to), y = (float)(SHADOW_TOP + row) * PIXEL;
        PcUi_Fill(from * PIXEL + offsets[BLACK_HALF], y, (cut - from) * PIXEL, PIXEL, -0.35f, 0x000004, 1);
        PcUi_Fill(cut * PIXEL + offsets[WHITE_HALF], y, (to - cut) * PIXEL, PIXEL, -0.35f, 0xb9b9c4, 1);
    }
    for (int row = 0; row < shown.h; row++) {
        const float y = (float)(top + row * scale), seam = Seam((y + scale / 2.0f) / PIXEL) * PIXEL;
        const int cut = SDL_clamp((int)SDL_ceilf((seam - left) / scale - 0.5f), 0, shown.w);
        for (int half = 0; half < HALVES; half++) {
            const int from = half ? cut : 0, across = half ? shown.w - cut : cut;
            if (!across)
                continue;
            const float x = left + from * scale + offsets[half];
            if (row < colored)
                Picture(x, y, (float)across * scale, (float)scale, -0.40f, PC_UI_PURE_WHITE, shown.x + from, shown.y + row, across, 1);
            else
                Picture(x, y, (float)across * scale, (float)scale, -0.40f, half ? BLACK : WHITE, OUTLINE_LEFT + from, row, across, 1);
        }
    }
    if (colored > 0 && colored < shown.h)
        PcUi_Fill(left - 24.0f, (float)(top + colored * scale - 4), (float)(shown.w * scale + 48), 8, -0.41f, 0x7fe3f5, 1);
}

static void DrawWords(Font *font, float offset) {
    enum { TITLE_TOP = 44, NAME_TOP = 104, BAR_TOP = 176, BAR_WIDTH = 312, GAP = 8, CATEGORY_TOP = 200, TYPE_TOP = 252, FOOTPRINT_TOP = 332,
           SIZE_TOP = 332, RULE_TOP = SIZE_TOP + 2 * LINE + 8, ENTRY_TOP = RULE_TOP + 16, ENTRY_END = 672 };
    enum { NAME_SCALE = 4, NUMBER_SCALE = 8, TEXT_SCALE = 2, CELL = 16 };
    const bool two = state.types[0] != state.types[1];
    PcUiMotion motion = PcUi_MotionBegin();
    PcUi_Text(font, state.title, LEFT, TITLE_TOP, 700, TITLE_TOP + LINE, ON_BLACK, TEXT_SCALE, PC_UI_FONT_BOLD);
    PcUi_FittedText(font, state.name, LEFT, NAME_TOP, LEFT + 400, NAME_TOP + CELL * NAME_SCALE + 1, WHITE, NAME_SCALE, PC_UI_FONT_BOLD);
    for (int i = 0; i <= two; i++) {
        const float width = two ? (BAR_WIDTH - GAP) / 2.0f : BAR_WIDTH;
        PcUi_Fill(LEFT + i * (width + GAP), BAR_TOP, width, 8, -0.45f, PcUi_TypeColor(state.types[i]), 1);
        PcUi_TypeBadge(state.types[i], (u32)i, 6, LEFT + i * (width + GAP), TYPE_TOP, 128, 64);
    }
    PcUi_Text(font, state.category, LEFT, CATEGORY_TOP, 600, CATEGORY_TOP + LINE, WHITE, TEXT_SCALE, PC_UI_FONT_BOLD);
    if (state.footprint)
        Picture(LEFT, FOOTPRINT_TOP, FOOTPRINT * PIXEL, FOOTPRINT * PIXEL, -0.45f, WHITE, FOOTPRINT_LEFT, 0, FOOTPRINT, FOOTPRINT);
    PcUiFrame_ButtonCap(font, PAD_BUTTON_A, "Continue", LEFT, 664);
    PcUi_MotionEnd(motion, -offset, 0);

    motion = PcUi_MotionBegin();
    const float number = PcUi_LabelWidth(font, state.number, PC_UI_FONT_BOLD, NUMBER_SCALE);
    PcUi_AlignedLabel(font, state.number, RIGHT, 36, RIGHT_END, 36 + CELL * NUMBER_SCALE + 1, BLACK, NUMBER_SCALE, PC_UI_FONT_BOLD, 1);
    PcUi_AlignedLabel(font, "No.", RIGHT - 80, 100, RIGHT_END - number - 16, 100 + LINE, ON_WHITE, TEXT_SCALE, PC_UI_FONT_BOLD, 1);
    const u16 *const sizes[2] = { state.height, state.weight };
    for (int i = 0; i < 2; i++) {
        const float top = (float)(SIZE_TOP + i * LINE);
        PcUi_StyledLabel(font, i ? "WT" : "HT", RIGHT, top, RIGHT + 80, top + LINE, ON_WHITE, TEXT_SCALE, PC_UI_FONT_BOLD);
        PcUi_AlignedText(font, sizes[i], RIGHT + 80, top, RIGHT_END, top + LINE, BLACK, TEXT_SCALE, PC_UI_FONT_BOLD, 1);
    }
    PcUi_Fill(RIGHT, RULE_TOP, RIGHT_END - RIGHT, PIXEL, -0.45f, BLACK, 1);
    PcUi_FittedParagraph(font, state.entry, RIGHT, ENTRY_TOP, RIGHT_END, ENTRY_END, BLACK, TEXT_SCALE, LINE / (float)TEXT_SCALE, PC_UI_FONT_BOLD);
    PcUi_MotionEnd(motion, offset, 0);
}

void PcRegistration_Draw(void) {
    if (!state.param || (!PcUi_Started() && !PcUi_Begin()))
        return;
    PcGx.battle_ui = true;
    if (!state.shown) {
        state.shown = SDL_GetTicks();
        LoadPictures();
    }
    float bounds[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, bounds);
    const float whole = SDL_max(bounds[2] - bounds[0], (float)PC_UI_WIDTH);
    const bool entry = state.param->mode == 0;
    PcUi_Fill(bounds[0], bounds[1], bounds[2] - bounds[0], bounds[3] - bounds[1], -0.29f, PC_UI_PURE_BLACK, 1);
    const float apart = SDL_roundf((state.left ? Out(state.left, 0, SLIDE) : 1 - Out(state.shown, 0, SLIDE)) * whole / PIXEL) * PIXEL;
    if (apart >= whole)
        return;
    const float offsets[HALVES] = { -apart, apart };
    DrawHalves(bounds, offsets);
    if (state.picture.w) {
        // The colours come at one pace; a key that ends the entry brings the rest at once
        const Uint64 since = SDL_GetTicks() - state.shown;
        const bool all = !entry || state.read || PcUi_ReducedMotion() || since >= REVEAL_AT + REVEAL;
        DrawPokemon(offsets, all ? state.picture.h : since < REVEAL_AT ? 0 : (int)(since - REVEAL_AT) * state.picture.h / REVEAL);
    }
    if (!entry)
        return;
    const float away = state.read ? Out(state.read, 0, SLIDE) : 1 - Out(state.shown, WORDS_AT, SLIDE);
    if (away >= 1)
        return;
    DrawWords(PcStartUi_HostFont(), SDL_roundf(away * whole / PIXEL) * PIXEL);
}
