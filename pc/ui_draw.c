#include "ui_space.h"
#include "ui_draw.h"
#include "ui_theme.h"
#include "glyph.h"
#include "gfl/graphics.h"
#include "gx_backend.h"
#include "system/gf_font.h"
#include <SDL3/SDL.h>
#include <ft2build.h>
#include FT_FREETYPE_H

u8 PcUiTextures[PC_UI_TEX_BYTES];

// The layout view's list of what was written this tick: each text's ink, whether some of it was cut away by its box, and
// how much smaller than asked it was made to fit
typedef struct {
    float left, top, right, bottom, baseline, shrunk;
    bool cut;
    char start[28];
} WrittenText;
static WrittenText written[512], *writing;
static u32 writtenCount;

// The glyph masks live in the atlas itself: a page of 16 by 8 cells for each face, written when a glyph is first asked
// for and left there. The atlas's fourth quadrant is the icons' (ui_draw.h), with the white pixel in its corner.
enum { CELL = 16, ACROSS = 16, CELLS = 128, BUCKETS = 256, WHITE_PIXEL = 255 };
static const struct {
    const char *file;
    u16 x, y;
    // The row of a cell that the bundled face's letters stand on
    u8 baseline;
} faces[PC_UI_FONT_COUNT] = { { "PixelOperator.ttf", 0, 0, 12 },
                              { "PixelOperator-Bold.ttf", 256, 0, 12 },
                              { "PixelOperatorHB8.ttf", 256, 128, 14 } };
typedef struct {
    // The game font the glyph was drawn from, and which font that was (PcGlyph_Generation); NULL for the bundled
    // fallback faces.
    Font *font;
    u32 generation;
    // The last frame that drew or measured it: this frame's quads point at its cell, which is not given up
    u32 used;
    // 0 for an empty cell
    u16 code;
    // The next cell of its bucket, counted from 1; 0 at the end
    u8 next;
    u8 advance;
    // The columns and rows that hold ink: the first, and one past the last (0 for none)
    u8 left, right, top, bottom;
} Cell;
// Cell 0 of each page is the bundled face's '?', the last resort, which is never given up
static struct {
    Cell cells[CELLS];
    u8 first[BUCKETS];
} pages[PC_UI_FONT_COUNT];
static bool fontReady;
static FT_Library fontLibrary;
static FT_Face fontFaces[PC_UI_FONT_COUNT];
static u32 glyphFrame;

static u16 *Atlas(void) {
    return (u16 *)(PcUiTextures + PC_UI_ATLAS_BASE);
}

static u32 Bucket(u16 code, u32 generation) {
    return (code * 31u + generation * 131u) % BUCKETS;
}

static float originX, originY;
void PcUi_Origin(float x, float y) {
    originX = x;
    originY = y;
}
float PcUi_OriginX(void) {
    return originX;
}
float PcUi_OriginY(void) {
    return originY;
}

// The one place the port's logical pixels become positions: through the frame's space and the group in force
static void Emit(PcUiRect at, float depth, PcUiRect from, u32 texture, const float color[4]) {
    // Two triangles round the rectangle: whether each corner is on its right and on its bottom
    static const u8 corners[6][2] = { { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 0 }, { 1, 1 }, { 0, 1 } };
    if (!PcGx_HasRoom(SDL_arraysize(corners)))
        return;
    const PcUiSpace *space = PcUiSpace_Get();
    const PcUiAnchor anchor = PcUiSpace_Current();
    const float x = at.x + originX, y = at.y + originY;
    float across[2], down[2];
    PcUiSpace_ToClip(space, anchor, x, y, &across[0], &down[0]);
    PcUiSpace_ToClip(space, anchor, x + at.width, y + at.height, &across[1], &down[1]);
    for (u32 i = 0; i < SDL_arraysize(corners); i++) {
        const u8 right = corners[i][0], bottom = corners[i][1];
        PcGx.vertices[PcGx.vertex_count++] =
            (PcGxVertex){ .clip = { across[right], down[bottom], depth, 1 },
                          .uv = { from.x + right * from.width, from.y + bottom * from.height },
                          .color = { color[0], color[1], color[2], color[3] },
                          .texture = texture,
                          .polygon = PC_GX_POLYGON_UI | PC_GX_POLYGON_UI_TEXTURE | 192 | (31 << 16) };
    }
}

void PcUi_Quad(float x, float y, float w, float h, float z, float r, float g, float b, u32 texture, float u, float v,
               float tw, float th) {
    Emit((PcUiRect){ x, y, w, h }, z, (PcUiRect){ u, v, tw, th }, texture, (const float[4]){ r, g, b, 1 });
}

// A colour of 0xrrggbb over the atlas's white pixel
static void Flat(float x, float y, float width, float height, float depth, u32 color, float alpha) {
    const float channels[4] = { ((color >> 16) & 255) / 255.0f, ((color >> 8) & 255) / 255.0f, (color & 255) / 255.0f,
                                alpha };
    Emit((PcUiRect){ x, y, width, height }, depth, (PcUiRect){ WHITE_PIXEL, WHITE_PIXEL, 1, 1 }, PcUi_FontTexture(),
         channels);
}

void PcUi_Shutdown(void) {
    for (u32 style = 0; style < PC_UI_FONT_COUNT; style++) {
        if (fontFaces[style])
            FT_Done_Face(fontFaces[style]);
        fontFaces[style] = NULL;
    }
    if (fontLibrary)
        FT_Done_FreeType(fontLibrary);
    fontLibrary = NULL;
    fontReady = false;
    glyphFrame = 0;
    SDL_zeroa(pages);
    SDL_memset(Atlas(), 0, PC_UI_ATLAS_WIDTH * PC_UI_ATLAS_HEIGHT * sizeof(u16));
}

// A glyph of the game's own font (pc/glyph.c), its letter without its shadow: menus, battle and labels are set plain,
// and only dialogue keeps the shadow (pc/dialogue_text.c). False if the font has no such character.
static bool FromGameFont(Font *font, u16 code, u16 pixels[CELL * CELL], u8 *advance) {
    PcGlyph glyph;
    PcGlyph_Extract(font, code, &glyph);
    if (glyph.missing)
        return false;
    for (u32 i = 0; i < CELL * CELL; i++)
        pixels[i] = glyph.pixels[i] == PC_GLYPH_LETTER ? 0xffff : 0;
    *advance = glyph.advance;
    return true;
}

static bool FromBundledFace(PcUiFont style, u16 code, u16 pixels[CELL * CELL], u8 *advance) {
    FT_Face face = fontFaces[style];
    if (!FT_Get_Char_Index(face, code) || FT_Load_Char(face, code, FT_LOAD_RENDER | FT_LOAD_TARGET_MONO))
        return false;
    const FT_GlyphSlot glyph = face->glyph;
    const FT_Bitmap *bitmap = &glyph->bitmap;
    const int left = glyph->bitmap_left, top = faces[style].baseline - glyph->bitmap_top;
    for (u32 y = 0; y < bitmap->rows; y++) {
        const u8 *row = bitmap->buffer + (int)y * bitmap->pitch;
        for (u32 x = 0; x < bitmap->width; x++) {
            const int column = left + (int)x, line = top + (int)y;
            if (column >= 0 && column < CELL && line >= 0 && line < CELL && (row[x / 8] & (0x80 >> (x & 7))))
                pixels[line * CELL + column] = 0xffff;
        }
    }
    *advance = (u8)(glyph->advance.x / 64);
    return true;
}

// The bundled faces cover screens that have no font loaded and the few characters the game's fonts lack, which they
// draw as their '?'
static bool Rasterize(Font *font, u16 code, PcUiFont style, u16 pixels[CELL * CELL], u8 *advance) {
    return (font && FromGameFont(font, code, pixels, advance)) || FromBundledFace(style, code, pixels, advance);
}

// Puts a glyph's pixels in a cell and the cell in its bucket
static void Store(PcUiFont style, u32 index, Font *font, u32 generation, u16 code, const u16 pixels[CELL * CELL],
                  u8 advance) {
    Cell *cell = &pages[style].cells[index];
    u8 *first = &pages[style].first[Bucket(code, generation)];
    *cell = (Cell){ .font = font,
                    .generation = generation,
                    .code = code,
                    .next = *first,
                    .advance = advance,
                    .left = CELL,
                    .top = CELL };
    *first = (u8)(index + 1);
    u16 *to =
        Atlas() + (faces[style].y + index / ACROSS * CELL) * PC_UI_ATLAS_WIDTH + faces[style].x + index % ACROSS * CELL;
    for (u32 y = 0; y < CELL; y++) {
        SDL_memcpy(to + y * PC_UI_ATLAS_WIDTH, pixels + y * CELL, CELL * sizeof(u16));
        for (u32 x = 0; x < CELL; x++) {
            if (!pixels[y * CELL + x])
                continue;
            cell->left = SDL_min(cell->left, x);
            cell->right = SDL_max(cell->right, x + 1);
            cell->top = SDL_min(cell->top, y);
            cell->bottom = (u8)(y + 1);
        }
    }
    if (!cell->right)
        cell->left = cell->top = 0;
}

// The cell that has gone unused longest, taken out of its bucket; 0 if every one is in this frame's quads
static u32 Claim(PcUiFont style) {
    Cell *cells = pages[style].cells;
    u32 oldest = 1;
    for (u32 i = 2; i < CELLS; i++)
        if (cells[i].used < cells[oldest].used)
            oldest = i;
    if (cells[oldest].used == glyphFrame)
        return 0;
    if (cells[oldest].code) {
        u8 *link = &pages[style].first[Bucket(cells[oldest].code, cells[oldest].generation)];
        while (*link != oldest + 1)
            link = &cells[*link - 1].next;
        *link = cells[oldest].next;
    }
    return oldest;
}

static const Cell *Glyph(Font *font, u16 code, PcUiFont style) {
    const u32 generation = font ? PcGlyph_Generation(font) : 0;
    Cell *cells = pages[style].cells;
    for (u8 i = pages[style].first[Bucket(code, generation)]; i; i = cells[i - 1].next) {
        Cell *cell = &cells[i - 1];
        if (cell->code == code && cell->font == font && cell->generation == generation) {
            cell->used = glyphFrame;
            return cell;
        }
    }
    u16 pixels[CELL * CELL] = { 0 };
    u8 advance = 0;
    u32 index = 0;
    if (!Rasterize(font, code, style, pixels, &advance) || !(index = Claim(style)))
        return &cells[0];
    Store(style, index, font, generation, code, pixels, advance);
    cells[index].used = glyphFrame;
    return &cells[index];
}

static bool OpenFace(const char *basePath, PcUiFont style) {
    char path[1024];
    SDL_snprintf(path, sizeof(path), "%sassets/fonts/%s", basePath, faces[style].file);
    u16 pixels[CELL * CELL] = { 0 };
    u8 advance = 0;
    if (FT_New_Face(fontLibrary, path, 0, &fontFaces[style]) || FT_Set_Pixel_Sizes(fontFaces[style], 0, CELL) ||
        !FromBundledFace(style, '?', pixels, &advance))
        return false;
    Store(style, 0, NULL, 0, '?', pixels, advance);
    return true;
}

bool PcUi_LoadFonts(const char *basePath) {
    if (fontReady)
        return true;
    bool okay = basePath && !FT_Init_FreeType(&fontLibrary);
    for (u32 style = 0; style < PC_UI_FONT_COUNT && okay; style++)
        okay = OpenFace(basePath, (PcUiFont)style);
    if (!okay) {
        PcUi_Shutdown();
        return false;
    }
    Atlas()[WHITE_PIXEL * PC_UI_ATLAS_WIDTH + WHITE_PIXEL] = 0xffff;
    glyphFrame = 1;
    fontReady = true;
    return true;
}

static bool started;
// Text is drawn at one depth, in front of every panel; a panel over other text needs its own text nearer still
static float textDepth = -0.6f;
bool PcUi_Begin(void) {
    if (!PcUi_LoadFonts(SDL_GetBasePath()))
        return false;
    glyphFrame++;
    started = true;
    return true;
}
bool PcUi_Started(void) {
    return started;
}
void PcUi_NewFrame(void) {
    started = false;
    writtenCount = 0;
    textDepth = -0.6f;
}

// The hardware's texture word for one of the port's pictures: 16-bit colour, 256 high, and 8 << widthCode wide
static u32 Picture(u32 base, u32 widthCode) {
    return (7u << 26) | (5u << 23) | (widthCode << 20) | (base / 8);
}
u32 PcUi_FontTexture(void) {
    return Picture(PC_UI_ATLAS_BASE, 6);
}
u32 PcUi_PictureTexture(void) {
    return Picture(PC_UI_PICTURE_BASE, 5);
}

enum { TEXT_LIMIT = 512 };
// What is drawn of a string: its characters, with '\n' for every kind of line break and no commands
typedef struct {
    u32 count;
    u16 codes[TEXT_LIMIT];
} Chars;

static void Decode(const u16 *text, Chars *out) {
    out->count = 0;
    for (u32 at = 0; at < TEXT_LIMIT && text[at] && text[at] != 0xffff;) {
        u16 code = text[at];
        // Original string commands have a marker, command ID, argument count, then arguments.
        if (code == 0xf000) {
            if (at + 3 > TEXT_LIMIT || text[at + 2] > TEXT_LIMIT - at - 3)
                break;
            at += 3 + text[at + 2];
            continue;
        }
        at++;
        if (code == '\n' || code == 0xe000 || code == 0xfffe)
            code = '\n';
        else if (code == '\t' || code == 0x3000)
            code = ' ';
        else if (code < 32 || code >= 0xe000)
            continue;
        out->codes[out->count++] = code;
    }
}

// A label of the port's own, in UTF-8; what the game's strings cannot hold becomes '?'
static void DecodeLabel(const char *text, Chars *out) {
    u16 wide[TEXT_LIMIT + 1];
    u32 count = 0;
    while (text && *text && count < TEXT_LIMIT) {
        const u32 point = SDL_StepUTF8(&text, NULL);
        wide[count++] = point < 0xe000 || (point > 0xf8ff && point < 0xfffe) ? (u16)point : '?';
    }
    wide[count] = 0xffff;
    Decode(wide, out);
}

typedef struct {
    float width, inkLeft, inkRight;
    bool hasInk;
} TextMetrics;

// In the font's own pixels; the widest line, or with singleLine the whole string on one, its breaks as spaces
static TextMetrics Measure(Font *font, const Chars *chars, PcUiFont style, bool singleLine) {
    TextMetrics metrics = { 0 };
    float x = 0;
    for (u32 i = 0; i < chars->count; i++) {
        u16 code = chars->codes[i];
        if (code == '\n') {
            if (!singleLine) {
                x = 0;
                continue;
            }
            code = ' ';
        }
        const Cell *glyph = Glyph(font, code, style);
        if (glyph->right) {
            if (!metrics.hasInk)
                metrics.inkLeft = x + glyph->left;
            metrics.hasInk = true;
            metrics.inkRight = SDL_max(metrics.inkRight, x + glyph->right);
        }
        metrics.width = SDL_max(metrics.width, x + glyph->right);
        x += glyph->advance;
        metrics.width = SDL_max(metrics.width, x);
    }
    return metrics;
}

// The bundled heading face is wide and is drawn narrowed; the game's fonts keep their own widths.
static float Stretch(Font *font, PcUiFont style) {
    return !font && style == PC_UI_FONT_HEADING ? 0.8f : 1;
}

void PcUi_FrontText(bool front) {
    textDepth = front ? -0.7f : -0.6f;
}
static void BeginWriting(const Chars *chars, float shrunk) {
    writing = NULL;
    if (!PcUi_DebugLayout() || writtenCount == SDL_arraysize(written))
        return;
    writing = &written[writtenCount];
    *writing = (WrittenText){ .left = 1e6f, .top = 1e6f, .right = -1e6f, .bottom = -1e6f, .shrunk = shrunk };
    for (u32 i = 0; i < chars->count && i + 1 < sizeof(writing->start); i++) {
        const u16 code = chars->codes[i];
        writing->start[i] = code >= ' ' && code < 127 ? (char)code : '?';
    }
}

static void EndWriting(void) {
    if (writing && writing->right > writing->left) {
        writtenCount++;
        if (PcUi_DebugLayout() >= 2) {
            PcUi_DebugRect(writing->left, writing->top, writing->right - writing->left, writing->bottom - writing->top, PC_UI_DEBUG_INK, false);
            PcUi_Fill(writing->left, writing->baseline, writing->right - writing->left, 1, -0.695f, PC_UI_DEBUG_MARGIN, 1);
        }
        // The list is of the frame's coordinates, whatever group and origin the text was drawn in
        const PcUiSpace *space = PcUiSpace_Get();
        float x, y;
        PcUiSpace_ToPixels(space, PcUiSpace_Current(), writing->left + originX, writing->top + originY, &x, &y);
        PcUiSpace_ToLogical(space, PC_UI_ANCHOR_FRAME, x, y, &writing->left, &writing->top);
        PcUiSpace_ToPixels(space, PcUiSpace_Current(), writing->right + originX, writing->bottom + originY, &x, &y);
        PcUiSpace_ToLogical(space, PC_UI_ANCHOR_FRAME, x, y, &writing->right, &writing->bottom);
    }
    writing = NULL;
}

void PcUi_AuditText(void) {
    float bounds[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, bounds);
    for (u32 i = 0; i < writtenCount; i++) {
        const WrittenText *a = &written[i], *b = NULL;
        const char *fault = a->cut                 ? "cut by its box"
                            : a->shrunk < 0.75f    ? "made much smaller to fit"
                            : a->left < bounds[0] - 1 || a->top < bounds[1] - 1 || a->right > bounds[2] + 1 || a->bottom > bounds[3] + 1
                                ? "outside the window"
                                : NULL;
        for (u32 j = i + 1; j < writtenCount && !fault; j++) {
            b = &written[j];
            if (SDL_min(a->right, b->right) - SDL_max(a->left, b->left) > 1 && SDL_min(a->bottom, b->bottom) - SDL_max(a->top, b->top) > 1)
                fault = "over other text";
        }
        // Each fault is said once
        static u32 said[256], saidCount;
        const u32 key = fault ? SDL_crc32(SDL_crc32(0, a->start, sizeof(a->start)), fault, SDL_strlen(fault)) : 0;
        bool known = !fault || saidCount == SDL_arraysize(said);
        for (u32 j = 0; j < saidCount && !known; j++)
            known = said[j] == key;
        if (known)
            continue;
        said[saidCount++] = key;
        SDL_Log("Layout check: text \"%s\" %s, at (%.0f, %.0f) to (%.0f, %.0f)%s%s", a->start, fault, a->left, a->top, a->right, a->bottom,
                b && !SDL_strcmp(fault, "over other text") ? ": " : "", b && !SDL_strcmp(fault, "over other text") ? b->start : "");
    }
}
// A string's box and the way it is set
typedef struct {
    Font *font;
    PcUiFont style;
    float x, y, right, bottom, scale;
    u32 color;
} Block;

static bool Drawable(const Block *block) {
    return fontReady && block->scale > 0 && block->right > block->x && block->bottom > block->y &&
           (unsigned)block->style < PC_UI_FONT_COUNT;
}

static void DrawGlyph(const Block *block, const Cell *glyph, float x, float y) {
    const u32 index = (u32)(glyph - pages[block->style].cells);
    const float scale = block->scale, horizontal = scale * Stretch(glyph->font, block->style);
    const float left = glyph->left, inked = (glyph->right - left) * horizontal;
    x += left * horizontal;
    const float width = SDL_min(inked, block->right - x);
    const float height = SDL_min(CELL * scale, block->bottom - y);
    if (writing && glyph->right) {
        const float inkBottom = y + glyph->bottom * scale;
        if (width + 0.5f < inked || inkBottom > block->bottom + 0.5f)
            writing->cut = true;
        writing->left = SDL_min(writing->left, x);
        writing->right = SDL_max(writing->right, x + SDL_max(width, 0));
        writing->top = SDL_min(writing->top, y + glyph->top * scale);
        writing->bottom = SDL_max(writing->bottom, SDL_min(inkBottom, block->bottom));
    }
    if (width <= 0 || height <= 0)
        return;
    const u32 color = block->color;
    PcUi_Quad(x, y, width, height, textDepth, ((color >> 16) & 255) / 255.0f, ((color >> 8) & 255) / 255.0f,
              (color & 255) / 255.0f, PcUi_FontTexture(), faces[block->style].x + index % ACROSS * CELL + left,
              faces[block->style].y + index / ACROSS * CELL, width / horizontal, height / scale);
}

// Lines as the string has them, broken again between characters where one is too long for the box
static float DrawLines(const Block *block, const Chars *chars) {
    const float scale = block->scale, horizontal = scale * Stretch(block->font, block->style);
    float x = block->x, y = block->y;
    BeginWriting(chars, 1);
    for (u32 i = 0; i < chars->count; i++) {
        if (chars->codes[i] == '\n') {
            x = block->x;
            y += CELL * scale;
            continue;
        }
        const Cell *glyph = Glyph(block->font, chars->codes[i], block->style);
        // The advance and extent are rounded by themselves, not fused into the sums: what just fits a box depends on it
        const float advance = glyph->advance * horizontal, extent = SDL_max(glyph->advance, glyph->right) * horizontal;
        if (x > block->x && x + extent > block->right) {
            x = block->x;
            y += CELL * scale;
        }
        if (y + 12 * scale > block->bottom) {
            if (writing)
                writing->cut = true;
            break;
        }
        DrawGlyph(block, glyph, x, y);
        x += advance;
    }
    EndWriting();
    return y;
}

float PcUi_Text(Font *font, const u16 *text, float x, float y, float right, float bottom, u32 color, float scale,
                PcUiFont style) {
    const Block block = { font, style, x, y, right, bottom, scale, color };
    if (!text || !Drawable(&block))
        return y;
    Chars chars;
    Decode(text, &chars);
    return DrawLines(&block, &chars);
}

static bool Blank(u16 code) {
    return code == ' ' || code == '\n';
}

// Chinese, Japanese and Korean characters break anywhere; the rest keep their words whole
static bool InWord(u16 code) {
    return !Blank(code) && code < 0x2e80;
}

// Sets the string as a paragraph: the game's strings hold hard wraps for the DS screen, which are spaces here. With
// draw it is drawn as far as it goes; without, the answer is whether all its ink stays in the box.
static bool Flow(const Block *block, const Chars *chars, float lineHeight, bool draw) {
    const float scale = block->scale, horizontal = scale * Stretch(block->font, block->style);
    float x = block->x, y = block->y;
    for (u32 i = 0; i < chars->count;) {
        const u16 code = chars->codes[i];
        if (Blank(code)) {
            x += Glyph(block->font, ' ', block->style)->advance * horizontal;
            i++;
            continue;
        }
        u32 end = i + 1;
        float width = Glyph(block->font, code, block->style)->advance * horizontal;
        if (InWord(code))
            for (; end < chars->count && InWord(chars->codes[end]); end++)
                width += Glyph(block->font, chars->codes[end], block->style)->advance * horizontal;
        if (x > block->x && x + width > block->right) {
            x = block->x;
            y += lineHeight * scale;
        }
        for (; i < end; i++) {
            const Cell *glyph = Glyph(block->font, chars->codes[i], block->style);
            const float advance = glyph->advance * horizontal,
                        extent = SDL_max(glyph->advance, glyph->right) * horizontal;
            // A word wider than the box is broken where it reaches the edge
            if (x > block->x && x + extent > block->right) {
                x = block->x;
                y += lineHeight * scale;
            }
            if (glyph->right) {
                if (!draw) {
                    if (x + glyph->right * horizontal > block->right || y + CELL * scale > block->bottom)
                        return false;
                } else if (y + 12 * scale > block->bottom) {
                    if (writing)
                        writing->cut = true;
                    return false;
                } else {
                    DrawGlyph(block, glyph, x, y);
                }
            }
            x += advance;
        }
    }
    return true;
}

static void DrawParagraph(const Block *block, const Chars *chars, float lineHeight, float shrunk) {
    BeginWriting(chars, shrunk);
    Flow(block, chars, lineHeight, true);
    EndWriting();
}

void PcUi_Paragraph(Font *font, const u16 *text, float x, float y, float right, float bottom, u32 color, float scale,
                    float lineHeight) {
    const Block block = { font, PC_UI_FONT_BOLD, x, y, right, bottom, scale, color };
    if (!text || lineHeight <= 0 || !Drawable(&block))
        return;
    Chars chars;
    Decode(text, &chars);
    DrawParagraph(&block, &chars, lineHeight, 1);
}

// A scale under the block's own at which the paragraph fits, as large as twenty rounds of closing in find, or 0. Until
// one fits, the scale is halved, which also takes a single glyph wider than the whole column.
static float FittingScale(Block block, const Chars *chars, float lineHeight) {
    const float asked = block.scale;
    float lower = 0, upper = asked;
    for (u32 rounds = 0; rounds <= 20; rounds += lower > 0) {
        block.scale = lower > 0 ? lower + (upper - lower) / 2 : block.scale * 0.5f;
        if (block.scale == 0)
            return 0;
        if (Flow(&block, chars, lineHeight, false))
            lower = block.scale;
        else if (lower > 0)
            upper = block.scale;
    }
    return lower;
}

// The size found last for a paragraph too long for its place, which takes some twenty layouts to find: the same for as
// long as its characters, its place and its font are
typedef struct {
    Font *font;
    u32 generation;
    PcUiFont style;
    float x, y, right, bottom, asked, lineHeight;
    Chars chars;
} Paragraph;
static struct {
    Paragraph paragraph;
    float scale;
} fitted[4];
static u32 nextFitted;

static bool SameParagraph(const Paragraph *a, const Paragraph *b) {
    return a->font == b->font && a->generation == b->generation && a->chars.count == b->chars.count &&
           a->style == b->style && a->x == b->x && a->y == b->y && a->right == b->right && a->bottom == b->bottom &&
           a->asked == b->asked && a->lineHeight == b->lineHeight &&
           !SDL_memcmp(a->chars.codes, b->chars.codes, a->chars.count * sizeof(a->chars.codes[0]));
}

static float RememberedScale(const Block *block, const Chars *chars, float lineHeight) {
    const Paragraph paragraph = { block->font,   block->font ? PcGlyph_Generation(block->font) : 0,
                                  block->style,  block->x,
                                  block->y,      block->right,
                                  block->bottom, block->scale,
                                  lineHeight,    *chars };
    for (u32 i = 0; i < SDL_arraysize(fitted); i++)
        if (SameParagraph(&fitted[i].paragraph, &paragraph))
            return fitted[i].scale;
    const float scale = FittingScale(*block, chars, lineHeight);
    if (scale > 0) {
        fitted[nextFitted].paragraph = paragraph;
        fitted[nextFitted].scale = scale;
        nextFitted = (nextFitted + 1) % SDL_arraysize(fitted);
    }
    return scale;
}

void PcUi_FittedParagraph(Font *font, const u16 *text, float x, float y, float right, float bottom, u32 color,
                          float scale, float lineHeight, PcUiFont style) {
    Block block = { font, style, x, y, right, bottom, scale, color };
    if (!text || lineHeight <= 0 || !Drawable(&block))
        return;
    Chars chars;
    Decode(text, &chars);
    if (!Flow(&block, &chars, lineHeight, false))
        block.scale = RememberedScale(&block, &chars, lineHeight);
    if (block.scale > 0)
        DrawParagraph(&block, &chars, lineHeight, block.scale / scale);
}

void PcUi_StyledLabel(Font *font, const char *text, float x, float y, float right, float bottom, u32 color, float scale,
                      PcUiFont style) {
    const Block block = { font, style, x, y, right, bottom, scale, color };
    if (!Drawable(&block))
        return;
    Chars chars;
    DecodeLabel(text, &chars);
    DrawLines(&block, &chars);
}

void PcUi_Label(Font *font, const char *text, float x, float y, float right, float bottom, u32 color, float scale) {
    PcUi_StyledLabel(font, text, x, y, right, bottom, color, scale, PC_UI_FONT_BOLD);
}

static float Width(Font *font, const Chars *chars, PcUiFont style, float scale, bool singleLine) {
    return Measure(font, chars, style, singleLine).width * scale * Stretch(font, style);
}
static bool Measurable(const void *text, PcUiFont style, float scale) {
    return fontReady && text && scale > 0 && style < PC_UI_FONT_COUNT;
}
static float TextWidth(Font *font, const u16 *text, PcUiFont style, float scale, bool singleLine) {
    if (!Measurable(text, style, scale))
        return 0;
    Chars chars;
    Decode(text, &chars);
    return Width(font, &chars, style, scale, singleLine);
}
static float LabelWidth(Font *font, const char *text, PcUiFont style, float scale, bool singleLine) {
    if (!Measurable(text, style, scale))
        return 0;
    Chars chars;
    DecodeLabel(text, &chars);
    return Width(font, &chars, style, scale, singleLine);
}

float PcUi_TextWidth(Font *font, const u16 *text, PcUiFont style, float scale) {
    return TextWidth(font, text, style, scale, false);
}
float PcUi_SingleLineTextWidth(Font *font, const u16 *text, PcUiFont style, float scale) {
    return TextWidth(font, text, style, scale, true);
}
float PcUi_SingleLineLabelWidth(Font *font, const char *text, PcUiFont style, float scale) {
    return LabelWidth(font, text, style, scale, true);
}
float PcUi_LabelWidth(Font *font, const char *text, PcUiFont style, float scale) {
    return LabelWidth(font, text, style, scale, false);
}

// One line made small enough for its box; the block's scale is the most it may be
static void FitLine(Block block, const Chars *chars, float alignment) {
    const TextMetrics metrics = Measure(block.font, chars, block.style, true);
    const float asked = block.scale, horizontal = Stretch(block.font, block.style), boxed = block.right - block.x;
    const float width = alignment > 0 && metrics.hasInk ? metrics.inkRight - metrics.inkLeft : metrics.width;
    if (width > 0)
        block.scale = SDL_min(block.scale, boxed / (width * horizontal));
    block.scale = SDL_min(block.scale, (block.bottom - block.y) / CELL);
    float x = block.x;
    if (alignment > 0 && metrics.hasInk)
        x += (boxed - width * block.scale * horizontal) * alignment - metrics.inkLeft * block.scale * horizontal;
    BeginWriting(chars, block.scale / asked);
    if (writing)
        writing->baseline = block.y + Glyph(block.font, 'H', block.style)->bottom * block.scale;
    for (u32 i = 0; i < chars->count; i++) {
        const Cell *glyph = Glyph(block.font, chars->codes[i] == '\n' ? ' ' : chars->codes[i], block.style);
        DrawGlyph(&block, glyph, x, block.y);
        x += glyph->advance * block.scale * horizontal;
    }
    EndWriting();
}

// The bundled face's capital, or the game font's: NULL where there is none to go by
static const Cell *Capital(Font *font, PcUiFont style) {
    if (!fontReady || style >= PC_UI_FONT_COUNT)
        return NULL;
    const Cell *glyph = Glyph(font, 'H', style);
    return glyph->bottom ? glyph : NULL;
}

float PcUi_CapitalMiddle(Font *font, PcUiFont style) {
    const Cell *glyph = Capital(font, style);
    return glyph ? (glyph->top + glyph->bottom) / 2.0f : 8;
}

// How tall a capital of a face is drawn, in the font's own pixels: the visible height of a role is this times its
// scale (pc/UI_DESIGN.md, section 4)
float PcUi_CapitalHeight(Font *font, PcUiFont style) {
    const Cell *glyph = Capital(font, style);
    return glyph ? glyph->bottom - glyph->top : 8;
}

void PcUi_AlignedText(Font *font, const u16 *text, float left, float y, float right, float bottom, u32 color,
                      float scale, PcUiFont style, float alignment) {
    const Block block = { font, style, left, y, right, bottom, scale, color };
    if (!text || !Drawable(&block))
        return;
    Chars chars;
    Decode(text, &chars);
    FitLine(block, &chars, SDL_clamp(alignment, 0, 1));
}
void PcUi_AlignedLabel(Font *font, const char *text, float left, float y, float right, float bottom, u32 color,
                       float scale, PcUiFont style, float alignment) {
    const Block block = { font, style, left, y, right, bottom, scale, color };
    if (!Drawable(&block))
        return;
    Chars chars;
    DecodeLabel(text, &chars);
    FitLine(block, &chars, SDL_clamp(alignment, 0, 1));
}

void PcUi_FittedText(Font *font, const u16 *text, float x, float y, float right, float bottom, u32 color, float scale,
                     PcUiFont style) {
    PcUi_AlignedText(font, text, x, y, right, bottom, color, scale, style, 0);
}

void PcUi_FittedLabel(Font *font, const char *text, float x, float y, float right, float bottom, u32 color, float scale,
                      PcUiFont style) {
    PcUi_AlignedLabel(font, text, x, y, right, bottom, color, scale, style, 0);
}

void PcUi_CenteredText(Font *font, const u16 *text, float left, float y, float right, float bottom, u32 color,
                       float scale) {
    PcUi_AlignedText(font, text, left, y, right, bottom, color, scale, PC_UI_FONT_BOLD, 0.5f);
}

void PcUi_CenteredLabel(Font *font, const char *text, float left, float y, float right, float bottom, u32 color,
                        float scale) {
    PcUi_AlignedLabel(font, text, left, y, right, bottom, color, scale, PC_UI_FONT_BOLD, 0.5f);
}

u32 PcUi_Mix(u32 from, u32 to, float amount) {
    u32 color = 0;
    amount = SDL_clamp(amount, 0.0f, 1.0f);
    for (unsigned shift = 0; shift < 24; shift += 8) {
        float a = (from >> shift) & 255, b = (to >> shift) & 255;
        color |= (u32)(a + (b - a) * amount) << shift;
    }
    return color;
}

void PcUi_Slant(float x, float y, float width, float height, float lean, float depth, u32 color, float alpha) {
    const float step = 2;
    for (float row = 0; row < height; row += step) {
        float rows = SDL_min(step, height - row);
        PcUi_Fill(x + lean * (1 - (row + rows / 2) / height), y + row, width, rows, depth, color, alpha);
    }
}

int PcUi_DebugLayout(void) {
    static int level = -1;
    if (level < 0) {
        const char *value = SDL_getenv("POKEBW2_UI_DEBUG_LAYOUT");
        level = value ? SDL_max(SDL_atoi(value), 0) : 0;
    }
    return level;
}

void PcUi_DebugRect(float x, float y, float width, float height, u32 color, bool middle) {
    const float depth = -0.695f;
    PcUi_Fill(x, y, width, 1, depth, color, 1);
    PcUi_Fill(x, y + height - 1, width, 1, depth, color, 1);
    PcUi_Fill(x, y, 1, height, depth, color, 1);
    PcUi_Fill(x + width - 1, y, 1, height, depth, color, 1);
    if (middle)
        PcUi_Fill(x, y + height / 2, width, 1, depth, color, 0.6f);
}

void PcUi_Solid(float x, float y, float width, float height, u32 color, float alpha) {
    Flat(x, y, width, height, -0.61f, color, alpha);
}

void PcUi_Fill(float x, float y, float width, float height, float depth, u32 color, float alpha) {
    if (width > 0 && height > 0)
        Flat(x, y, width, height, depth, color, alpha);
}

// The cut corners as bands one step high: each band starts a step further in at the top left, and ends a step
// further in at the bottom right.
static void CutFill(float x, float y, float width, float height, float cut, float depth, u32 color, float alpha) {
    const float step = 4;
    cut = SDL_min(cut, SDL_min(width, height) / 2);
    for (float row = 0; row < cut; row += step)
        PcUi_Fill(x + cut - row, y + row, width - (cut - row), SDL_min(step, cut - row), depth, color, alpha);
    PcUi_Fill(x, y + cut, width, height - 2 * cut, depth, color, alpha);
    for (float row = 0; row < cut; row += step)
        PcUi_Fill(x, y + height - cut + row, width - row - step, SDL_min(step, cut - row), depth, color, alpha);
}

// The border of a cut panel by itself, a pixel over the fill's edge. A panel that fades would show the whole of a
// border drawn as a shape under it. Takes a cut wider than the border.
static void CutBorder(float x, float y, float width, float height, float cut, float border, float depth, u32 color) {
    const float step = 4;
    cut = SDL_min(cut, SDL_min(width, height) / 2);
    for (float row = 0; row < cut; row += step) {
        const float left = x + cut - row, top = y + row, tall = SDL_min(step, cut - row);
        const float foot = y + height - cut + row, end = x + width - row - step;
        const bool whole = row < border, last = row + step > cut - border;
        PcUi_Fill(left, top, whole ? x + width - left : border + step + 1, tall, depth, color, 1);
        if (!whole)
            PcUi_Fill(x + width - border - 1, top, border + 1, tall, depth, color, 1);
        PcUi_Fill(x, foot, last ? end - x : border + 1, tall, depth, color, 1);
        if (!last)
            PcUi_Fill(end - border - 1, foot, border + 1, tall, depth, color, 1);
    }
    PcUi_Fill(x, y + cut, border + 1, height - 2 * cut, depth, color, 1);
    PcUi_Fill(x + width - border - 1, y + cut, border + 1, height - 2 * cut, depth, color, 1);
}

void PcUi_CutPanel(float x, float y, float width, float height, float cut, u32 fill, float fillAlpha, u32 border,
                   float borderWidth, float depth) {
    if (borderWidth > 0 && fillAlpha > 0.9f && SDL_min(cut, SDL_min(width, height) / 2) > borderWidth)
        CutBorder(x, y, width, height, cut, borderWidth, depth, border);
    else if (borderWidth > 0)
        CutFill(x, y, width, height, cut, depth, border, 1);
    CutFill(x + borderWidth, y + borderWidth, width - 2 * borderWidth, height - 2 * borderWidth,
            SDL_max(cut - borderWidth, 0), depth - 0.01f, fill, fillAlpha);
}
