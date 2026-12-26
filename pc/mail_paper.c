// The game's papers for Mail, read from its files as the program runs and written on with its font
#include "constants/arc.h"
#include "constants/text_banks.h"
#include "gfl/arc_util.h"
#include "gfl/bmp.h"
#include "gfl/heap.h"
#include "gfl/str.h"
#include "mail_paper.h"
#include "menu_apps.h"
#include "nitro/host_gx.h"
#include "nnsys/g2d.h"
#include "pml/item.h"
#include "pml/mail.h"
#include "system/pms_word.h"
#include "system/printsys.h"
#include "ui_assets.h"
#include "ui_frame.h"
#include <SDL3/SDL.h>

enum {
    WIDTH = 256,
    HEIGHT = 192,
    TILE = 8,
    // The files of ARCID_MAILBOX: a paper's palettes at its own number, its tiles and its screen after them, and the
    // mailbox's upper screen's
    PAPER_CHARS = 12,
    PAPER_SCREEN = 24,
    ENVELOPE_PALETTE = 43,
    ENVELOPE_CHARS = 42,
    ENVELOPE_SCREEN = 41,
    // The files of ARCID_PMSI with the words that are pictures
    ICON_PALETTE = 1,
    ICON_CELLS = 0x21,
    ICON_ANIMS = 0x27,
    ICON_CHARS = 0x2d,
    LINE = 16,
    ICON = 32
};
static u16 picture[WIDTH * HEIGHT];
static struct {
    u32 kind;
    PMSData sentences[PC_MAIL_SENTENCES];
    u16 word, writer[16];
} drawn;
static MsgData *itemNames;
static u16 description[256];
static u32 describedItem;
enum { DRAWN_NONE, DRAWN_ENVELOPE, DRAWN_PAPER };

static u32 TilePixel(const NNSG2dCharacterData *chars, u32 offset, u32 x) {
    return offset < chars->szByte ? ((const u8 *)chars->pRawData)[offset] >> ((x & 1) * 4) & 15 : 0;
}

// A console screen of 4-bit tiles; ink takes the colours of the palette that writing on a paper uses
static void ReadScreen(u32 paletteId, u32 charsId, u32 screenId, u16 *ink) {
    NNSG2dPaletteData *palette;
    NNSG2dCharacterData *chars;
    NNSG2dScreenData *screen;
    void *paletteFile = GFL_G2DIOReadNCLR(ARCID_MAILBOX, paletteId, &palette, HEAPID_USER);
    void *charFile = GFL_G2DIOReadBGNCGR(ARCID_MAILBOX, charsId, TRUE, &chars, HEAPID_USER);
    void *screenFile = GFL_G2DIOReadNSCR(ARCID_MAILBOX, screenId, TRUE, &screen, HEAPID_USER);
    SDL_zeroa(picture);
    if (paletteFile && charFile && screenFile) {
        const u16 *colors = palette->pRawData, *entries = (const u16 *)screen->rawData;
        const u32 count = palette->szByte / sizeof(u16);
        for (u32 y = 0; y < HEIGHT; y++)
            for (u32 x = 0; x < WIDTH; x++) {
                const u32 at = y / TILE * (screen->screenWidth / TILE) + x / TILE;
                if (at * sizeof(u16) >= screen->szByte)
                    continue;
                const u16 tile = entries[at];
                const u32 sx = tile & 0x400 ? TILE - 1 - x % TILE : x % TILE, sy = tile & 0x800 ? TILE - 1 - y % TILE : y % TILE;
                const u32 index = TilePixel(chars, (tile & 1023) * 32 + sy * 4 + sx / 2, sx);
                const u32 color = (tile >> 12) * 16 + index;
                picture[y * WIDTH + x] = (index && color < count ? colors[color] : colors[0]) | 0x8000;
            }
        for (u32 i = 0; ink && i < 16; i++)
            ink[i] = 16 + i < count ? colors[16 + i] | 0x8000 : 0;
    }
    if (paletteFile)
        GFL_HeapFree(paletteFile);
    if (charFile)
        GFL_HeapFree(charFile);
    if (screenFile)
        GFL_HeapFree(screenFile);
}

static void Put(int x, int y, u16 color) {
    if (x >= 0 && x < WIDTH && y >= 0 && y < HEIGHT)
        picture[y * WIDTH + x] = color | 0x8000;
}

// The game's font in a window of tiles, as the mailbox writes: letters of colour 1 with a shadow of 2
static void Write(Font *font, const StrBuf *text, const u16 *ink, int left, int top, u32 width, u32 height) {
    GFLBitmap *bitmap = GFL_BitmapCreate(width, height, 0x20, HEAPID_USER);
    GFL_BitmapFill(bitmap, 0);
    GFL_TextRendererDrawToBitmapEx(bitmap, 0, 0, text, font, PRINT_COLOR(1, 2, 0));
    const u8 *tiles = GFL_BitmapGetPixelData(bitmap);
    for (u32 y = 0; y < height * TILE; y++)
        for (u32 x = 0; x < width * TILE; x++) {
            const u32 index = tiles[(y / TILE * width + x / TILE) * 32 + y % TILE * 4 + x % TILE / 2] >> ((x & 1) * 4) & 15;
            if (index)
                Put(left + (int)x, top + (int)y, ink[index]);
        }
    GFL_BitmapFree(bitmap);
}

// A word that is a picture: the first frame of its cells
static void DrawIcon(u32 icon, int left, int top) {
    NNSG2dPaletteData *palette;
    NNSG2dCharacterData *chars;
    NNSG2dCellDataBank *cells;
    NNSG2dAnimBankData *anims;
    void *paletteFile = GFL_G2DIOReadNCLR(ARCID_PMSI, ICON_PALETTE, &palette, HEAPID_USER);
    void *charFile = GFL_G2DIOReadOBJNCGR(ARCID_PMSI, ICON_CHARS, FALSE, &chars, HEAPID_USER);
    void *cellFile = GFL_G2DIOReadNCER(ARCID_PMSI, ICON_CELLS, FALSE, &cells, HEAPID_USER);
    void *animFile = GFL_G2DIOReadNANR(ARCID_PMSI, ICON_ANIMS, FALSE, &anims, HEAPID_USER);
    const NNSG2dAnimSequenceData *sequence =
        paletteFile && charFile && cellFile && animFile ? NNS_G2dGetAnimSequenceByIdx(anims, (u16)icon) : NULL;
    const NNSG2dCellData *cell =
        sequence && sequence->numFrames ? NNS_G2dGetCellDataByIdx(cells, *(const u16 *)sequence->pAnmFrameArray[0].pContent) : NULL;
    // The first of a cell's parts is in front
    for (int i = cell ? cell->numOAMAttrs - 1 : -1; i >= 0; i--) {
        GXOamAttr oam;
        NNS_G2dCopyCellAsOamAttr(cell, (u16)i, &oam);
        const GXOamShape shape = (GXOamShape)(oam.attr0 | ((u32)oam.attr1 << 16));
        const int width = NNS_G2dGetOamSizeX(&shape), height = NNS_G2dGetOamSizeY(&shape);
        const int ox = ((oam.attr1 & 511) ^ 256) - 256, oy = ((oam.attr0 & 255) ^ 128) - 128;
        const u32 base = (oam.attr2 & 1023) * (32u << cells->mappingMode), colors = (oam.attr2 >> 12) * 16u;
        for (int y = 0; y < height; y++)
            for (int x = 0; x < width; x++) {
                const int sx = oam.attr1 & 0x1000 ? width - 1 - x : x, sy = oam.attr1 & 0x2000 ? height - 1 - y : y;
                const u32 index = TilePixel(chars, base + (u32)((sy / TILE * (width / TILE) + sx / TILE) * 32 + sy % TILE * 4 + sx % TILE / 2), (u32)sx);
                if (index && (colors + index) * sizeof(u16) < palette->szByte)
                    Put(left + ox + x, top + oy + y, ((const u16 *)palette->pRawData)[colors + index]);
            }
    }
    if (paletteFile)
        GFL_HeapFree(paletteFile);
    if (charFile)
        GFL_HeapFree(charFile);
    if (cellFile)
        GFL_HeapFree(cellFile);
    if (animFile)
        GFL_HeapFree(animFile);
}

// As PMSDrawSlot_Print of the game's pms_draw.c lays a sentence out
static void WriteSentence(Font *font, const PMSData *source, const u16 *ink, int left, int top, u32 width, u32 height) {
    PMSData sentence;
    PMSData_Copy(&sentence, source);
    PMSData_Validate(&sentence, TRUE, HEAPID_USER);
    StrBuf *format = PMSData_GetSentenceString(&sentence, HEAPID_USER);
    const int words = SDL_min((int)(u8)GFL_StrCmdGetWordSetCommandCount(format), PMS_SENTENCE_WORD_MAX);
    StrBuf *text = PMSData_ToStringWithWords(&sentence, HEAPID_USER, words);
    Write(font, text, ink, left, top, width, height);
    for (int i = 0; i < words; i++)
        if (PMSData_IsWordNumber(&sentence, (u32)i))
            DrawIcon(PMSData_GetWordIndex(&sentence, (u32)i) - 1u, left + GFL_StrCmdGetStrWidthUntilWordSetIndex(format, (u8)i, font, 0),
                     top + GFL_StrCmdCountLinesUntilWordSetIndex(format, (u8)i) * LINE);
    GFL_StrBufFree(text);
    GFL_StrBufFree(format);
}

void PcMailPaper_Free(void) {
    if (itemNames)
        GFL_MsgDataFree(itemNames);
    itemNames = NULL;
    describedItem = 0;
}

static void Show(PcUiRect rect, PcUiRect source) {
    u16 *out = (u16 *)(PcUiTextures + PC_UI_PICTURE_BASE);
    SDL_memcpy(out, picture, sizeof(picture));
    PcUi_Quad(rect.x, rect.y, rect.width, rect.height, -0.40f, 1, 1, 1, PcUi_PictureTexture(), source.x, source.y, source.width,
              source.height);
}

void PcMailPaper_Draw(Font *font, const PcMail *mail, PcUiRect rect) {
    const u32 design = mail->design;
    const PMSData *sentences = mail->sentences;
    const u16 word = mail->word, *writer = mail->writer;
    u16 name[SDL_arraysize(drawn.writer)] = { 0 };
    for (u32 i = 0; i + 1 < SDL_arraysize(name); i++) {
        name[i] = writer[i];
        if (writer[i] == 0xffff)
            break;
    }
    name[SDL_arraysize(name) - 1] = 0xffff;
    if (drawn.kind != DRAWN_PAPER + design || drawn.word != word || SDL_memcmp(drawn.sentences, sentences, sizeof(drawn.sentences)) ||
        SDL_memcmp(drawn.writer, name, sizeof(name))) {
        u16 ink[16];
        ReadScreen(design, design + PAPER_CHARS, design + PAPER_SCREEN, ink);
        // Where the mailbox's windows stand (src/ov215/mb_bmp.c), in tiles
        for (u32 i = 0; i < PC_MAIL_SENTENCES; i++)
            if (PMSData_IsNotEmpty(&sentences[i]))
                WriteSentence(font, &sentences[i], ink, 3 * TILE, (int)(3 + 5 * i) * TILE, 26, 4);
        if (word && word != PMS_WORD_NULL)
            WriteSentence(font, &(PMSData){ 6, 0, { word, PMS_WORD_NULL } }, ink, 8 * TILE, 19 * TILE, 11, 2);
        StrBuf *text = GFL_StrBufCreate(SDL_arraysize(name), HEAPID_USER);
        GFL_StrBufLoadString(text, name);
        Write(font, text, ink, 21 * TILE, 19 * TILE + 2, 8, 2);
        GFL_StrBufFree(text);
        drawn.kind = DRAWN_PAPER + design;
        drawn.word = word;
        SDL_memcpy(drawn.sentences, sentences, sizeof(drawn.sentences));
        SDL_memcpy(drawn.writer, name, sizeof(name));
    }
    Show(rect, (PcUiRect){ 0, 0, WIDTH, HEIGHT });
}

void PcMailPaper_DrawEnvelope(PcUiRect rect) {
    if (drawn.kind != DRAWN_ENVELOPE) {
        ReadScreen(ENVELOPE_PALETTE, ENVELOPE_CHARS, ENVELOPE_SCREEN, NULL);
        drawn.kind = DRAWN_ENVELOPE;
    }
    // Inside the console's frame, which has a label in its corner
    PcUi_CutPanel(rect.x, rect.y, rect.width, rect.height, 6, PC_UI_PANEL, 1, PC_UI_PANEL_LINE, 2, -0.38f);
    Show(PcUi_InsetRect(rect, 4), (PcUiRect){ 40, 38, 176, 132 });
}

// The icons stand in the screen's own picture, under the paper
void PcMailPaper_Icon(u32 design, u32 slot, float x, float y, float size) {
    static u16 icons[MAIL_DESIGN_COUNT][ICON * ICON];
    static bool loaded[MAIL_DESIGN_COUNT];
    if (design >= MAIL_DESIGN_COUNT)
        return;
    if (!loaded[design]) {
        const u16 item = PML_ItemGetMailItemID((u8)design);
        NNSG2dCharacterData *chars;
        NNSG2dPaletteData *palette;
        void *charFile = GFL_G2DIOReadOBJNCGR(PML_ItemGetIconArcID(), GetItemGraphicsDatID(item, ITEM_FILE_ICON_CHAR), FALSE, &chars, HEAPID_USER);
        void *paletteFile = GFL_G2DIOReadNCLR(PML_ItemGetIconArcID(), GetItemGraphicsDatID(item, ITEM_FILE_ICON_PLTT), &palette, HEAPID_USER);
        if (charFile && paletteFile)
            PcUi_DecodeIconTiles(chars->pRawData, palette->pRawData, ICON, icons[design], ICON);
        if (charFile)
            GFL_HeapFree(charFile);
        if (paletteFile)
            GFL_HeapFree(paletteFile);
        loaded[design] = true;
    }
    const u32 tx = slot % 8 * ICON, ty = 192 + slot / 8 * ICON;
    u16 *out = (u16 *)(PcUiTextures + PC_UI_PICTURE_BASE) + ty * PC_UI_PICTURE_SIDE + tx;
    for (u32 row = 0; row < ICON; row++)
        SDL_memcpy(out + row * PC_UI_PICTURE_SIDE, icons[design] + row * ICON, ICON * sizeof(u16));
    PcUi_Quad(x, y, size, size, -0.45f, 1, 1, 1, PcUi_PictureTexture(), (float)tx, (float)ty, ICON, ICON);
}
void PcMailPaper_Name(Font *font, u32 design, float x, float y, float right, u32 color, PcUiTextRole role) {
    if (!itemNames)
        itemNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ITEM_NAMES, HEAPID_USER);
    PcMenu_Name(font, itemNames, PML_ItemGetMailItemID((u8)design), x, y, right, color, role);
}
void PcMailPaper_About(Font *font, u32 design, float left, float top, float right, float bottom) {
    const u32 item = PML_ItemGetMailItemID((u8)design);
    if (describedItem != item) {
        StrBuf *text = GFL_StrBufCreate(SDL_arraysize(description), HEAPID_USER);
        setItemDescriptionTextToStrbuf(text, item, HEAPID_USER);
        GFL_StrBufStoreString(text, description, SDL_arraysize(description));
        GFL_StrBufFree(text);
        describedItem = item;
    }
    PcUi_RoleParagraph(font, description, left, top, right, bottom, PC_UI_SECONDARY, PC_UI_TEXT_BODY);
}

void PcMailPaper_DrawReading(Font *font, const PcMail *mail, PcUiRect area) {
    const PcUiRect paper = { area.x, area.y, 704, 528 };
    const PcUiRect side = { paper.x + paper.width + PC_UI_SPACE_LG, area.y, area.width - paper.width - PC_UI_SPACE_LG, paper.height };
    PcMailPaper_Draw(font, mail, paper);
    PcUiFrame_SubPanel(side);
    const float left = side.x + PC_UI_SPACE_XL, right = side.x + side.width - PC_UI_SPACE_XL;
    PcMailPaper_Icon(mail->design, 0, side.x + side.width / 2 - 48, side.y + PC_UI_SPACE_XL + 16, 128);
    PcUi_LineLabel(font, "FROM", left, side.y + 180, right, PC_UI_MUTED, PC_UI_TEXT_LABEL);
    PcUi_LineText(font, mail->writer, left, side.y + 204, right, mail->writerColor, PC_UI_TEXT_HERO_VALUE);
    PcUi_Fill(left, side.y + 268, right - left, 2, -0.42f, PC_UI_DIVIDER, 1);
    PcMailPaper_Name(font, mail->design, left, side.y + 288, right, PcUi_Category()->pale, PC_UI_TEXT_CARD_TITLE);
    PcMailPaper_About(font, mail->design, left, side.y + 334, right, side.y + side.height - PC_UI_SPACE_LG);
}
