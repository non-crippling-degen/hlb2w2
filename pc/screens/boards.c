// The Battle Subway's and the Marine Tube's boards: the game's own pictures, hung on a wall of the place they are in.
// Their small letters are drawn as mere strokes, so there is nothing in them to set anew.
#include "../dialogue_window.h"
#include "../ui_frame.h"
#include "app/marine_tube_board.h"
#include "app/subway_map.h"
#include "gfl/key.h"
#include "picture.h"
#include "screens.h"
#include <math.h>

static PcUiInput input;
// The page of the Marine Tube's message in the game's window, which stays there once the message has ended: its words,
// how many of them are printed, and how many are there in all
static struct {
    u16 words[PC_DIALOGUE_WORDS];
    u32 printed, length;
    bool waiting, ended;
} page;

static const void *Owner(void) {
    MarineTubeBoardNativeState tube;
    const Font *map = SubwayMap_GetNativeFont();
    return map ? map : MarineTubeBoard_GetNativeState(&tube) ? tube.font : NULL;
}

// A station's wall: tiles in rows, each half a tile along from the last, brightest where the lamp over the board
// falls on them, and a dark band at the height of the board's middle
static void StationWall(PcUiRect room) {
    enum { TILE_WIDTH = 80, TILE_HEIGHT = 40, JOINT = 2 };
    const float middleX = room.x + room.width / 2, lampY = room.y + room.height * 0.3f;
    PcUi_Fill(room.x, room.y, room.width, room.height, -0.20f, PC_UI_PANEL_RAISED, 1);
    for (int row = 0; row * TILE_HEIGHT < room.height; row++) {
        const float y = room.y + row * TILE_HEIGHT;
        const float height = SDL_min((float)(TILE_HEIGHT - JOINT), room.y + room.height - y);
        const int middleRow = (int)(room.height / TILE_HEIGHT / 2);
        const bool band = row == middleRow || row == middleRow + 1;
        const int reach = (int)(room.width / 2 / TILE_WIDTH) + 1;
        for (int column = -reach - 1; column <= reach; column++) {
            float x = middleX + column * TILE_WIDTH + (row & 1 ? TILE_WIDTH / 2 : 0), right = x + TILE_WIDTH - JOINT;
            x = SDL_max(x, room.x);
            right = SDL_min(right, room.x + room.width);
            if (right <= x)
                continue;
            const float away = SDL_max(fabsf((x + right) / 2 - middleX) / 1000, fabsf(y - lampY) / 900);
            const float lit = 0.62f - 0.5f * SDL_min(away, 1.0f);
            const u32 tile = PcUi_Mix(PC_UI_SURFACE, band ? PC_UI_BOX : PC_UI_SECONDARY, band ? lit * 0.6f : lit);
            PcUi_Fill(x, y, right - x, height, -0.21f, tile, 1);
            PcUi_Fill(x, y, right - x, SDL_min(height, 2.0f), -0.22f, PC_UI_PURE_WHITE, 0.10f);
        }
    }
}

// Under the sea, seen through the tube's glass: darker with the depth, with shafts of light from above
static void SeaWall(PcUiRect room) {
    enum { BANDS = 48 };
    for (int i = 0; i < BANDS; i++) {
        const float deep = (float)i / (BANDS - 1);
        PcUi_Fill(room.x, room.y + room.height * i / BANDS, room.width, room.height / BANDS + 0.5f, -0.20f,
                  PcUi_Mix(PcUi_Mix(PC_UI_CANVAS, PC_UI_TYPE_WATER, 0.62f), PC_UI_CANVAS, 0.15f + 0.65f * deep), 1);
    }
    static const struct {
        float at, width;
    } shafts[] = { { -0.02f, 90 }, { 0.13f, 40 }, { 0.42f, 120 }, { 0.63f, 50 }, { 0.80f, 140 }, { 0.98f, 60 } };
    for (u32 i = 0; i < SDL_arraysize(shafts); i++)
        PcUi_Slant(room.x + room.width * shafts[i].at, room.y, shafts[i].width, room.height, 220, -0.21f, PC_UI_TYPE_WATER, 0.09f);
}

static void DrawSubwayMap(Font *font) {
    // The board's frame ends short of the picture's top and foot, which are black
    enum { BLACK = 2 };
    const PcUiRect room = PcPicture_Room();
    PcUiRect board = PcPicture_Fit(room, PC_UI_SPACE_SM);
    const float black = BLACK * board.height / 192;
    board.y += black;
    board.height -= 2 * black;
    StationWall(room);
    PcPicture_Shadow(board, -0.30f);
    PcPicture_Layers(6, (SDL_FRect){ 0, BLACK, 256, 192 - 2 * BLACK }, board, -0.40f);
    PcPicture_End(font, "{A}/{B}: Close");
}

static void ReadPage(PrintStream *stream) {
    page.waiting = false;
    if (!stream) {
        page.ended = page.length != 0;
        return;
    }
    PrintStreamNativeState state;
    PrintStream_GetNativeState(stream, &state);
    if (*state.page == 0xffff)
        return;
    // To the end of the page: the words not yet printed count for where its lines break
    const u16 *end = state.page;
    const u16 command = GFL_StrCmdGetIdentChar();
    while (*end != 0xffff && !(*end == command && GFL_StrCmdGetCommandCategory(end) == STRCMD_CATEGORY_STREAM))
        end = *end == command ? GFL_StrCmdSkipCommand(end) : end + 1;
    static u8 tint[PC_DIALOGUE_WORDS];
    page.printed = PcDialogue_Words(state.page, SDL_min(state.cursor, end), page.words, tint, PC_DIALOGUE_WORDS);
    const u32 length = PcDialogue_Words(state.page, end, page.words, tint, PC_DIALOGUE_WORDS);
    // The game's line breaks, made for its own window, become spaces, or nothing within a word that they divide
    page.length = 0;
    for (u32 i = 0, printed = page.printed; i < length; i++) {
        if (page.words[i] == 0xfffe && i && page.words[i - 1] == '-') {
            page.printed -= i < printed;
            continue;
        }
        page.words[page.length++] = page.words[i] == 0xfffe ? ' ' : page.words[i];
    }
    page.waiting = state.state == PRINT_STREAM_PAUSED;
}

// The page's words up to the last one printed, in lines as wide as the area, broken where the whole page's would be
static void DrawPage(Font *font, PcUiRect area, float scale, float pitch) {
    enum { LINES = 12, LINE = 128 };
    static u16 lines[LINES][LINE];
    u32 start = 0;
    for (u32 line = 0; line < LINES && start < page.printed; line++) {
        u16 *text = lines[line];
        u32 end = start;
        for (u32 at = start; at <= page.length && at - start + 1 < LINE; at++) {
            // A line can end at a space, or after a word's hyphen
            if (at == page.length || page.words[at] == ' ' || (at > start && page.words[at - 1] == '-')) {
                text[at - start] = 0xffff;
                if (end > start && PcUi_TextWidth(font, text, PC_UI_FONT_BOLD, scale) > area.width)
                    break;
                end = at;
            }
            text[at - start] = page.words[at];
        }
        text[SDL_min(end, page.printed) - start] = 0xffff;
        const float y = area.y + line * pitch;
        PcUi_Text(font, text, area.x, y, area.x + area.width + 8, y + 16 * scale + 1, PC_UI_DIALOGUE_INK, scale, PC_UI_FONT_BOLD);
        start = end + (page.words[end] == ' ');
    }
}

static void DrawMarineTube(const MarineTubeBoardNativeState *state) {
    // The board, and beside it the plate with what it says
    enum { MARGIN = 20, GAP = 28, PLATE_LEAST = 336, PLATE_MOST = 420, PLATE_HEIGHT = 380, PAD = 24 };
    const PcUiRect room = PcPicture_Room();
    const float across = room.width - 2 * PC_UI_SPACE_XL;
    PcUiRect board = PcPicture_Fit((PcUiRect){ 0, room.y, across - GAP - PLATE_LEAST, room.height }, 0);
    if (board.height > room.height - 2 * MARGIN)
        board = PcPicture_Fit((PcUiRect){ 0, room.y, across, room.height }, MARGIN);
    const float width = SDL_clamp(across - GAP - board.width, (float)PLATE_LEAST, (float)PLATE_MOST);
    board.x = room.x + (room.width - board.width - GAP - width) / 2;
    const PcUiRect plate = { board.x + board.width + GAP, room.y + (room.height - PLATE_HEIGHT) / 2, width, PLATE_HEIGHT };
    SeaWall(room);
    PcPicture_Shadow(board, -0.30f);
    PcPicture_Layers(1u << 1, (SDL_FRect){ 0, 0, 256, 192 }, board, -0.40f);
    PcPicture_Shadow(plate, -0.30f);
    PcUi_CutPanel(plate.x, plate.y, plate.width, plate.height, 12, PC_UI_SPEECH_PAPER, 1, PC_UI_SPEECH_BORDER, 3, -0.40f);
    PcUi_CutPanel(plate.x + 5, plate.y + 5, plate.width - 10, plate.height - 10, 10, PC_UI_SPEECH_PAPER, 1, PC_UI_SPEECH_EDGE, 2, -0.42f);
    ReadPage(state->stream);
    DrawPage(state->font, (PcUiRect){ plate.x + PAD, plate.y + PAD, plate.width - 2 * PAD, plate.height - 2 * PAD }, 2.6f, 42);
    if (page.waiting)
        PcUiFrame_ReadOnKey(state->font, PAD_BUTTON_A, plate.x + plate.width - PC_UI_SPACE_LG, plate.y + plate.height - 34, false);
    PcPicture_End(state->font, page.ended ? "{A}/{B}: Close" : "{A}/{B}: Read on");
}

static void Reset(void) {
    input = (PcUiInput){ 0 };
    SDL_zero(page);
}

static bool Draw(void) {
    const void *owner = Owner();
    MarineTubeBoardNativeState tube;
    PcUiInput_Sync(&input, owner, 0);
    PcUi_BeginControls(owner, 0);
    if (SubwayMap_GetNativeFont())
        DrawSubwayMap(SubwayMap_GetNativeFont());
    else if (MarineTubeBoard_GetNativeState(&tube))
        DrawMarineTube(&tube);
    return true;
}

static Uint16 Filter(Uint16 keys) {
    return PcPicture_Keys(&input, Owner(), keys);
}

static bool Event(PcVideo *video, const SDL_Event *event) {
    return PcPicture_Event(&input, Owner(), video, event);
}

const PcScreen PcScreenBoards = { Owner, Reset, Draw, Filter, Event };
