#include "pokestar.h"
#include "../ui_assets.h"
#include "../ui_motion.h"
#include "app/pkwd_selectscreen.h"
#include "constants/arc.h"
#include "constants/text_banks.h"
#include "gfl/arc_util.h"
#include "gfl/heap.h"
#include "gfl/key.h"
#include "gfl/str.h"
#include "pml/poke_graphic.h"
#include "pml/poke_party.h"
#include "system/app_taskmenu.h"
#include "system/poke_icon.h"
#include "system/str_tool.h"
#include "text/system/pokewood_lines.h"

MsgData *PcFilm_Bank(void) {
    static MsgData *lines;
    if (!lines)
        lines = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_POKEWOOD_LINES, HEAPID_SYSTEM);
    return lines;
}

WordSet *PcFilm_Words(void) {
    static WordSet *words;
    if (!words)
        words = GFL_WordSetSystemCreateDefault(HEAPID_SYSTEM);
    return words;
}

const u16 *PcFilm_Text(MsgData *bank, u32 id, WordSet *words) {
    static u16 text[256];
    StrBuf *message = GFL_MsgDataLoadStrbufNew(bank, id), *filled = GFL_StrBufCreate(SDL_arraysize(text), HEAPID_USER);
    if (words)
        GFL_WordSetFormatStrbuf(words, filled, message);
    else
        GFL_StrBufUncompress(filled, message);
    GFL_StrBufStoreString(filled, text, SDL_arraysize(text));
    GFL_StrBufFree(filled);
    GFL_StrBufFree(message);
    return text;
}

const u16 *PcFilm_Title(u32 movie) {
    return PcFilm_Text(PcFilm_Bank(), PokewoodLines_Text_BrycenMan + movie, NULL);
}

const u16 *PcFilm_Gross(s32 gross) {
    WordSet *words = PcFilm_Words();
    WordSetNumber(words, 2, gross, 4, 0, TRUE);
    WordSetNumber(words, 3, gross / 10, 3, 0, TRUE);
    WordSetNumber(words, 4, SDL_abs(gross) % 10, 1, 2, TRUE);
    return PcFilm_Text(PcFilm_Bank(), PokewoodLines_Text_Billion, words);
}

u32 PcFilm_Color(u32 movie) {
    static const u32 colors[] = { PC_UI_FILM_ORANGE, PC_UI_FILM_GREEN, PC_UI_FILM_PINK, PC_UI_FILM_PURPLE };
    PkwdNativePoster poster;
    PkwdSelectScreen_GetNativePoster(movie, &poster);
    return colors[poster.series % SDL_arraysize(colors)];
}

enum { STRIP_EDGE = 34, STRIP_BAR = 14, ROW_GAP = 8 };

void PcFilm_Strip(PcUiRect panel, u32 first, u32 rows, u32 count) {
    const float width = panel.width - STRIP_BAR;
    PcUi_CutPanel(panel.x, panel.y, width, panel.height, 6, PC_UI_BORDER, 1, PC_UI_PANEL_LINE, 1, -0.36f);
    // The holes a film is drawn along by, which go up and down with the list
    const float step = 24, lift = (float)(first % 3) * 8;
    for (float y = panel.y + 10; y < panel.y + panel.height - 20; y += step)
        for (int side = 0; side < 2; side++)
            PcUi_CutPanel(side ? panel.x + width - 24 : panel.x + 10, y + lift, 14, 12, 3, PC_UI_PANEL_LINE, 0.8f, PC_UI_PANEL_LINE, 0, -0.37f);
    if (count <= rows)
        return;
    const float x = panel.x + panel.width - 8;
    PcUi_Fill(x, panel.y, 8, panel.height, -0.36f, PC_UI_BORDER, 1);
    static char thumb;
    const float at = PcUi_Glide(&thumb, count, (float)first / count, PC_UI_MOTION_VALUE);
    PcUi_Fill(x, panel.y + panel.height * at, 8, panel.height * rows / count, -0.37f, PcUi_Category()->accent, 1);
}

PcUiRect PcFilm_Row(PcUiRect panel, u32 row, u32 rows) {
    const float height = SDL_floorf((panel.height - 2 * ROW_GAP + ROW_GAP) / rows);
    return (PcUiRect){ panel.x + STRIP_EDGE, panel.y + ROW_GAP + height * row, panel.width - STRIP_BAR - 2 * STRIP_EDGE, height - ROW_GAP };
}

void PcFilm_Frame(PcUiRect rect, u32 color, bool selected, PcUiAction action) {
    const float lit = selected ? PcUi_Lit(rect) : 0;
    PcUi_CutPanel(rect.x, rect.y, rect.width, rect.height, 8, PcUi_Mix(color, PC_UI_PANEL, 0.74f - 0.34f * lit), 1,
                  selected ? PC_UI_WHITE : PcUi_Mix(color, PC_UI_PANEL, 0.3f), selected ? 3 : 1, -0.38f);
    PcUi_Fill(rect.x + 8, rect.y + 4, PC_FILM_ROW_HEAD - 12, rect.height - 8, -0.39f, PC_UI_MUTED, 0.55f);
    PcUi_Fill(rect.x + PC_FILM_ROW_HEAD, rect.y + 4, 4, rect.height - 8, -0.39f, color, 1);
    PcUi_Control(PcUi_CutShape(rect, 8), action);
}

enum { SIDE = PC_UI_PICTURE_SIDE, POSTER_TOP = 16, POSTER_HEIGHT = 160, ICONS_TOP = 192, MARKS_TOP = 224 };

static u16 *Picture(u32 x, u32 y) {
    return (u16 *)(PcUiTextures + PC_UI_PICTURE_BASE) + y * SIDE + x;
}

void PcFilm_Poster(Font *font, PcUiRect rect, u32 movie, const u16 *line) {
    // The picture between the black bands above and below it, and a row more for the quad's edge to fall on
    static u16 pixels[(POSTER_HEIGHT + 1) * SIDE];
    static u32 held = ~0u;
    if (held != movie) {
        held = movie;
        SDL_zeroa(pixels);
        PkwdNativePoster files;
        PkwdSelectScreen_GetNativePoster(movie, &files);
        NNSG2dCharacterData *chars;
        NNSG2dScreenData *screen;
        NNSG2dPaletteData *palette;
        void *charFile = GFL_G2DIOReadBGNCGR(ARCID_PKWD_COUNT, files.chars, FALSE, &chars, HEAPID_USER);
        void *screenFile = GFL_G2DIOReadNSCR(ARCID_PKWD_COUNT, files.screen, FALSE, &screen, HEAPID_USER);
        void *paletteFile = GFL_G2DIOReadNCLR(ARCID_PKWD_COUNT, files.palette, &palette, HEAPID_USER);
        if (charFile && screenFile && paletteFile)
            for (u32 y = 0; y < POSTER_HEIGHT; y++)
                for (u32 x = 0; x < SIDE; x++) {
                    const u32 row = y + POSTER_TOP;
                    const u16 entry = ((const u16 *)screen->rawData)[row / 8 * (screen->screenWidth / 8) + x / 8];
                    const u32 tx = entry & 0x400 ? 7 - (x & 7) : x & 7, ty = entry & 0x800 ? 7 - (row & 7) : row & 7;
                    const u32 offset = (entry & 0x3ff) * 32 + ty * 4 + tx / 2;
                    if (offset < chars->szByte)
                        pixels[y * SIDE + x] = ((const u16 *)palette->pRawData)[(entry >> 12) * 16 + ((((const u8 *)chars->pRawData)[offset] >> ((tx & 1) * 4)) & 15)] | 0x8000;
                }
        if (charFile)
            GFL_HeapFree(charFile);
        if (screenFile)
            GFL_HeapFree(screenFile);
        if (paletteFile)
            GFL_HeapFree(paletteFile);
    }
    SDL_memcpy(Picture(0, 0), pixels, sizeof(pixels));
    PcUi_Fill(rect.x + 6, rect.y + 6, rect.width, rect.height, -0.375f, PC_UI_PURE_BLACK, 0.45f);
    PcUi_Quad(rect.x, rect.y, rect.width, rect.height, -0.38f, 1, 1, 1, PcUi_PictureTexture(), 0, 0, SIDE, POSTER_HEIGHT);
    const float scale = rect.height / POSTER_HEIGHT;
    PcUi_BoxText(font, PcFilm_Title(movie), (PcUiRect){ rect.x, rect.y + 104 * scale, rect.width, 28 * scale }, 16, PC_UI_BORDER, PC_UI_TEXT_PANEL_TITLE);
    if (line)
        PcUi_BoxText(font, line, (PcUiRect){ rect.x, rect.y + 131 * scale, rect.width, 22 * scale }, 16, PC_UI_DIALOGUE_INK, PC_UI_TEXT_BODY);
}

static void Tiles(const u8 *tiles, const u16 *colors, u32 width, u32 height, u32 x, u32 y) {
    for (u32 py = 0; py < height; py++)
        for (u32 px = 0; px < width; px++) {
            const u32 index = tiles[(py / 8 * (width / 8) + px / 8) * 32 + (py & 7) * 4 + (px & 7) / 2] >> ((px & 1) * 4) & 15;
            *Picture(x + px, y + py) = index ? colors[index] | 0x8000 : 0;
        }
}

void PcFilm_Mark(u32 mark, float x, float y, float scale) {
    // The marks the game's own sprites show on these screens, from their common sheet: the first tile (in fours), the
    // palette and the size
    static const struct {
        u8 tile, palette, width, height;
    } marks[PC_FILM_MARKS] = {
        [PC_FILM_NEW] = { 1, 0, 32, 16 },    [PC_FILM_FAMOUS] = { 24, 2, 16, 16 },   [PC_FILM_BEST] = { 13, 2, 24, 16 },
        [PC_FILM_RECORD] = { 9, 0, 24, 16 }, [PC_FILM_STAR] = { 34, 2, 32, 32 }, [PC_FILM_STAR + 1] = { 38, 2, 32, 32 }, [PC_FILM_STAR + 2] = { 42, 2, 32, 32 },
    };
    static u8 sheet[64 * 128];
    static u16 colors[3 * 16];
    static bool loaded;
    if (!loaded) {
        loaded = true;
        NNSG2dCharacterData *chars;
        NNSG2dPaletteData *palette;
        void *charFile = GFL_G2DIOReadOBJNCGR(ARCID_PKWD, 21, FALSE, &chars, HEAPID_USER);
        void *paletteFile = GFL_G2DIOReadNCLR(ARCID_PKWD, 2, &palette, HEAPID_USER);
        if (charFile && paletteFile) {
            SDL_memcpy(sheet, chars->pRawData, SDL_min(sizeof(sheet), chars->szByte));
            SDL_memcpy(colors, palette->pRawData, SDL_min(sizeof(colors), palette->szByte));
        }
        if (charFile)
            GFL_HeapFree(charFile);
        if (paletteFile)
            GFL_HeapFree(paletteFile);
    }
    const u32 width = marks[mark].width, height = marks[mark].height;
    const u8 *tiles = sheet + marks[mark].tile * 128;
    const u16 *palette = colors + marks[mark].palette * 16;
    // One of 24 is two sprites, of 16 and of 8
    Tiles(tiles, palette, width == 24 ? 16 : width, height, mark * 36, MARKS_TOP);
    if (width == 24)
        Tiles(tiles + 128, palette, 8, height, mark * 36 + 16, MARKS_TOP);
    PcUi_Quad(x, y, width * scale, height * scale, -0.45f, 1, 1, 1, PcUi_PictureTexture(), mark * 36, MARKS_TOP, width, height);
}

void PcFilm_Icon(u32 slot, u32 species, u32 form, u32 sex, float x, float y, float size) {
    static struct {
        u32 file, palette;
        u16 pixels[32 * 32];
    } icons[6];
    const u32 file = PokeParty_GetIconIndex(species, form, sex, FALSE), row = PokeIcon_GetPalette(species, form, sex, FALSE);
    if (icons[slot].file != file || icons[slot].palette != row) {
        NNSG2dCharacterData *chars;
        NNSG2dPaletteData *palette;
        void *charFile = GFL_G2DIOReadOBJNCGR(ARCID_POKEICON, file, FALSE, &chars, HEAPID_USER);
        void *paletteFile = GFL_G2DIOReadNCLR(ARCID_POKEICON, PokeIcon_GetPaletteFile(), &palette, HEAPID_USER);
        SDL_zero(icons[slot]);
        icons[slot].file = file;
        icons[slot].palette = row;
        if (charFile && paletteFile && chars->szByte >= 512)
            PcUi_DecodeIconTiles(chars->pRawData, (const u16 *)palette->pRawData + row * 16, 32, icons[slot].pixels, 32);
        if (charFile)
            GFL_HeapFree(charFile);
        if (paletteFile)
            GFL_HeapFree(paletteFile);
    }
    for (u32 line = 0; line < 32; line++)
        SDL_memcpy(Picture(slot * 40, ICONS_TOP + line), icons[slot].pixels + line * 32, 32 * sizeof(u16));
    PcUi_Quad(x, y, size, size, -0.45f, 1, 1, 1, PcUi_PictureTexture(), slot * 40, ICONS_TOP, 32, 32);
}

void PcFilm_Trainer(u32 trainerClass, float center, float floor, float scale) {
    // The figure's six sprites one after another in its tiles: where each stands in the 80 by 80 and its size
    enum { FIGURE = 80, TILES = FIGURE * FIGURE / 2 };
    static const u8 parts[][4] = { { 0, 0, 64, 64 }, { 64, 0, 16, 32 }, { 64, 32, 16, 32 }, { 0, 64, 32, 16 }, { 32, 64, 32, 16 }, { 64, 64, 16, 16 } };
    static u8 tiles[TILES];
    static u16 colors[16];
    static u32 held = ~0u;
    if (held != trainerClass) {
        held = trainerClass;
        SDL_zeroa(tiles);
        NNSG2dCharacterData *chars;
        NNSG2dPaletteData *palette;
        const u32 arc = GetTrainerSpriteARCID(FALSE);
        // The first of the class's files, before its second characters
        void *charFile = GFL_G2DIOReadOBJNCGR(arc, GetTrSpriteCharacter2DatID(trainerClass, 0) - 1, TRUE, &chars, HEAPID_USER);
        void *paletteFile = GFL_G2DIOReadNCLR(arc, GetTrSpritePaletteDatID(trainerClass, 0), &palette, HEAPID_USER);
        if (charFile && paletteFile && chars->szByte >= TILES) {
            SDL_memcpy(tiles, chars->pRawData, TILES);
            SDL_memcpy(colors, palette->pRawData, sizeof(colors));
        }
        if (charFile)
            GFL_HeapFree(charFile);
        if (paletteFile)
            GFL_HeapFree(paletteFile);
    }
    const u8 *part = tiles;
    for (u32 i = 0; i < SDL_arraysize(parts); i++) {
        Tiles(part, colors, parts[i][2], parts[i][3], parts[i][0], parts[i][1]);
        part += parts[i][2] * parts[i][3] / 2;
    }
    PcUi_Quad(center - FIGURE * scale / 2, floor - FIGURE * scale, FIGURE * scale, FIGURE * scale, -0.45f, 1, 1, 1, PcUi_PictureTexture(), 0, 0, FIGURE, FIGURE);
}

float PcFilm_Section(Font *font, u32 heading, const u16 *text, PcUiRect rect, u32 lines) {
    u16 label[64];
    GFL_MsgDataLoadRawStr(PcFilm_Bank(), heading, label, SDL_arraysize(label));
    PcUi_LineText(font, label, rect.x, rect.y, rect.x + rect.width, PcUi_Category()->accent, PC_UI_TEXT_LABEL);
    if (text && lines == 1)
        PcUi_LineText(font, text, rect.x, rect.y + 26, rect.x + rect.width, PC_UI_INK, PC_UI_TEXT_VALUE);
    else if (text)
        PcUi_RoleParagraph(font, text, rect.x, rect.y + 26, rect.x + rect.width, rect.y + 26 + lines * 28, PC_UI_INK, PC_UI_TEXT_BODY);
    return rect.y + 26 + lines * 28 + PC_UI_SPACE_SM;
}

// A question and its answers, each from the foot as it comes
static void Rise(PcUiMotion from, unsigned part) {
    static char asked;
    const float in = PcUi_Shown(&asked, part, 0, PC_UI_MOTION_PANEL);
    PcUi_MotionEnd(from, 0, (1 - in) * PC_UI_MOTION_TRAVEL, in);
}

void PcFilm_Question(Font *font, const u16 *question, AppTaskMenu *menu, PcUiRect rect) {
    if (question) {
        const PcUiMotion words = PcUi_MotionBegin();
        PcUi_RoleParagraph(font, question, rect.x, rect.y, rect.x + rect.width, rect.y + 58, PC_UI_INK, PC_UI_TEXT_BODY);
        Rise(words, 0);
    }
    AppTaskMenuNativeState state;
    if (!AppTaskMenu_GetNativeState(menu, &state))
        return;
    const PcUiMotion answers = PcUi_MotionBegin();
    for (u32 i = 0; i < state.count; i++)
        PcUi_Button(font, state.labels[i], PcUi_RowRect((PcUiRect){ rect.x, rect.y + rect.height - 48 * state.count + 8, rect.width, 40 }, 48, i),
                    i == state.cursor, (PcUiAction){ state.ready ? PC_UI_ACTION_MENU : PC_UI_ACTION_NONE, i });
    Rise(answers, 1);
}

Uint16 PcFilm_Answer(AppTaskMenu *menu, PcUiAction action) {
    AppTaskMenuNativeState state;
    if (action.kind != PC_UI_ACTION_MENU || !AppTaskMenu_GetNativeState(menu, &state) || !state.ready || (u32)action.value >= state.count)
        return 0;
    AppTaskMenu_SetCursorPos(menu, action.value);
    return PAD_BUTTON_A;
}

Uint16 PcFilm_KeysRound(Uint16 keys, Uint16 pressed, int selected, int count) {
    // The direction that went round, which the list is not to see until it is let go
    static Uint16 turned;
    turned &= keys;
    if (count > 1 && (pressed & PAD_KEY_UP) && selected == 0) {
        turned = PAD_KEY_UP;
        keys |= PAD_BUTTON_R;
    } else if (count > 1 && (pressed & PAD_KEY_DOWN) && selected == count - 1) {
        turned = PAD_KEY_DOWN;
        keys |= PAD_BUTTON_L;
    }
    return keys & ~turned;
}
