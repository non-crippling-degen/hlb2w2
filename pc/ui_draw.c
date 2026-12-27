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
static u16 fontPixels[PC_UI_ATLAS_WIDTH * PC_UI_ATLAS_HEIGHT];
static bool fontReady;
static FT_Library fontLibrary;
static FT_Face fontFaces[PC_UI_FONT_COUNT];
static struct {
    u16 code;
    u8 advance, left, right;
    // The rows of its cell that hold ink: the first, and one past the last
    u8 top, bottom;
    u32 used;
    bool loaded;
    // The game font the glyph was drawn from, and which font that was (PcGlyph_Generation); NULL for the bundled
    // fallback faces.
    Font *source;
    u32 generation;
} glyphs[PC_UI_FONT_COUNT][128];
// Where a glyph was last found, by a hash of its character and font: checked before it is believed
static u8 lookup[PC_UI_FONT_COUNT][256];
static u32 glyphFrame;

// The layout view's list of what was written this tick: each text's ink, whether some of it was cut away by its box, and
// how much smaller than asked it was made to fit
typedef struct {
    float left, top, right, bottom, baseline, shrunk;
    bool cut;
    char start[28];
} WrittenText;
static WrittenText written[512], *writing;
static u32 writtenCount;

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

void PcUi_Quad(float x, float y, float w, float h, float z, float r, float g, float b, u32 texture, float u, float v,
               float tw, float th) {
    static const u8 corners[6] = { 0, 1, 2, 0, 2, 3 };
    x += originX;
    y += originY;
    if (!PcGx_HasRoom(6))
        return;
    // The one place the port's logical pixels become positions: through the frame's space and the group in force
    const PcUiSpace *space = PcUiSpace_Get();
    PcUiAnchor anchor = PcUiSpace_Current();
    float edges[4];
    PcUiSpace_ToClip(space, anchor, x, y, &edges[0], &edges[1]);
    PcUiSpace_ToClip(space, anchor, x + w, y + h, &edges[2], &edges[3]);
    for (u32 i = 0; i < 6; i++) {
        u32 corner = corners[i];
        float right = corner == 1 || corner == 2;
        float bottom = corner >= 2;
        PcGx.vertices[PcGx.vertex_count++] = (PcGxVertex){ .clip = { right ? edges[2] : edges[0],
                                                                     bottom ? edges[3] : edges[1], z, 1 },
                                                           .uv = { u + right * tw, v + bottom * th },
                                                           .color = { r, g, b, 1 },
                                                           .texture = texture,
                                                           .palette = 0,
                                                           .polygon = PC_GX_POLYGON_UI | PC_GX_POLYGON_UI_TEXTURE | 192 | (31 << 16) };
    }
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
    SDL_memset(glyphs, 0, sizeof(glyphs));
    SDL_memset(fontPixels, 0, sizeof(fontPixels));
    SDL_memset(PcUiTextures + PC_UI_ATLAS_BASE, 0, sizeof(fontPixels));
}

static void GlyphBounds(u32 style, u32 slot, const u16 *bitmap, u32 pitch) {
    u8 left = 16, right = 0, top = 16, bottom = 0;
    for (u32 y = 0; y < 16; y++) {
        for (u32 x = 0; x < 16; x++) {
            if (bitmap[y * pitch + x]) {
                left = SDL_min(left, x);
                right = SDL_max(right, x + 1);
                top = SDL_min(top, y);
                bottom = y + 1;
            }
        }
    }
    glyphs[style][slot].left = right ? left : 0;
    glyphs[style][slot].right = right;
    glyphs[style][slot].top = right ? top : 0;
    glyphs[style][slot].bottom = bottom;
}

bool PcUi_LoadFonts(const char *basePath) {
    if (!fontReady) {
        char path[1024];
        if (!basePath || FT_Init_FreeType(&fontLibrary)) {
            PcUi_Shutdown();
            return false;
        }
        static const char *const files[] = { "PixelOperator.ttf", "PixelOperator-Bold.ttf", "PixelOperatorHB8.ttf" };
        bool okay = true;
        for (u32 weight = 0; weight < PC_UI_FONT_COUNT && okay; weight++) {
            FT_Face face;
            SDL_snprintf(path, sizeof(path), "%sassets/fonts/%s", basePath, files[weight]);
            if (FT_New_Face(fontLibrary, path, 0, &face)) {
                okay = false;
                break;
            }
            fontFaces[weight] = face;
            okay = FT_Set_Pixel_Sizes(face, 0, 16) == 0;
            for (u32 c = 32; c < 128 && okay; c++) {
                okay = FT_Load_Char(face, c == 127 ? 0xe9 : c, FT_LOAD_RENDER | FT_LOAD_TARGET_MONO) == 0;
                if (!okay)
                    break;
                FT_GlyphSlot glyph = face->glyph;
                glyphs[weight][c].code = c == 127 ? 0xe9 : c;
                glyphs[weight][c].advance = (u8)(glyph->advance.x / 64);
                glyphs[weight][c].loaded = true;
                for (u32 y = 0; y < glyph->bitmap.rows; y++) {
                    for (u32 x = 0; x < glyph->bitmap.width; x++) {
                        int px = glyph->bitmap_left + (int)x;
                        int py = (weight == PC_UI_FONT_HEADING ? 14 : 12) - glyph->bitmap_top + (int)y;
                        if (px >= 0 && px < 16 && py >= 0 && py < 16 &&
                            (glyph->bitmap.buffer[y * glyph->bitmap.pitch + x / 8] & (0x80 >> (x & 7))))
                            fontPixels[((c >> 4) * 16 + py + (weight == PC_UI_FONT_HEADING ? 128 : 0)) *
                                           PC_UI_ATLAS_WIDTH +
                                       (weight ? 256 : 0) + (c & 15) * 16 + px] = 0xffff;
                    }
                }
            }
        }
        if (!okay) {
            PcUi_Shutdown();
            return false;
        }
        for (u32 style = 0; style < PC_UI_FONT_COUNT; style++) {
            for (u32 slot = 32; slot < 128; slot++) {
                u32 tx = (slot & 15) * 16 + (style ? 256 : 0);
                u32 ty = (slot >> 4) * 16 + (style == PC_UI_FONT_HEADING ? 128 : 0);
                GlyphBounds(style, slot, fontPixels + ty * PC_UI_ATLAS_WIDTH + tx, PC_UI_ATLAS_WIDTH);
            }
        }
        glyphFrame = 1;
        fontReady = true;
    }
    return true;
}

static bool started;
// Text is drawn at one depth, in front of every panel; a panel over other text needs its own text nearer still
static float textDepth = -0.6f;
bool PcUi_Begin(void) {
    if (!PcUi_LoadFonts(SDL_GetBasePath()))
        return false;
    u16 *atlas = (u16 *)(PcUiTextures + PC_UI_ATLAS_BASE);
    // The whole atlas is the glyph masks again (fontPixels is all of it): icons of the last frame go with it
    SDL_memcpy(atlas, fontPixels, sizeof(fontPixels));
    atlas[255 * PC_UI_ATLAS_WIDTH + 255] = 0xffff;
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

static bool Is(PcUiFont style, u32 slot, Font *font, u32 generation, u16 code) {
    return glyphs[style][slot].loaded && glyphs[style][slot].code == code && glyphs[style][slot].source == font &&
           glyphs[style][slot].generation == generation;
}

static u32 Glyph(Font *font, u16 code, PcUiFont style) {
    u32 slot = 0;
    const u32 generation = font ? PcGlyph_Generation(font) : 0;
    u8 *found = &lookup[style][(code * 31u + generation * 131u) % SDL_arraysize(lookup[style])];
    if (Is(style, *found, font, generation, code)) {
        glyphs[style][*found].used = glyphFrame;
        return *found;
    }
    for (u32 i = 0; i < 128; i++) {
        if (Is(style, i, font, generation, code)) {
            glyphs[style][i].used = glyphFrame;
            *found = (u8)i;
            return i;
        }
        // The fallback face's '?' stays loaded as the last resort.
        if ((glyphs[style][i].code != '?' || glyphs[style][i].source) &&
            (!glyphs[style][i].loaded || glyphs[style][i].used < glyphs[style][slot].used))
            slot = i;
    }
    if (glyphs[style][slot].used == glyphFrame)
        return Glyph(NULL, '?', style);
    u32 tx = (slot & 15) * 16 + (style ? 256 : 0);
    u32 ty = (slot >> 4) * 16 + (style == PC_UI_FONT_HEADING ? 128 : 0);
    u16 bitmap[16 * 16] = { 0 };
    // Text is drawn in the game's own font (pc/glyph.c), its letter without its shadow: menus, battle and labels
    // are set plain, and only dialogue keeps the shadow (pc/dialogue_text.c). The bundled faces cover screens that
    // have no font loaded and the few characters the game's fonts lack, which they draw as their '?'.
    FT_Face face = fontFaces[style];
    bool drawn = false;
    if (font) {
        PcGlyph glyph;
        PcGlyph_Extract(font, code, &glyph);
        drawn = !glyph.missing;
        for (u32 i = 0; drawn && i < 16 * 16; i++)
            bitmap[i] = glyph.pixels[i] == PC_GLYPH_LETTER ? 0xffff : 0;
        if (drawn)
            glyphs[style][slot].advance = glyph.advance;
    }
    if (drawn) {
    } else if (FT_Get_Char_Index(face, code) && !FT_Load_Char(face, code, FT_LOAD_RENDER | FT_LOAD_TARGET_MONO)) {
        FT_GlyphSlot glyph = face->glyph;
        glyphs[style][slot].advance = glyph->advance.x / 64;
        for (u32 y = 0; y < glyph->bitmap.rows; y++) {
            for (u32 x = 0; x < glyph->bitmap.width; x++) {
                int px = glyph->bitmap_left + (int)x;
                int py = (style == PC_UI_FONT_HEADING ? 14 : 12) - glyph->bitmap_top + (int)y;
                if (px >= 0 && px < 16 && py >= 0 && py < 16 &&
                    (glyph->bitmap.buffer[y * glyph->bitmap.pitch + x / 8] & (0x80 >> (x & 7))))
                    bitmap[py * 16 + px] = 0xffff;
            }
        }
    } else {
        return Glyph(NULL, '?', style);
    }
    GlyphBounds(style, slot, bitmap, 16);
    glyphs[style][slot].code = code;
    glyphs[style][slot].source = font;
    glyphs[style][slot].generation = generation;
    glyphs[style][slot].loaded = true;
    glyphs[style][slot].used = glyphFrame;
    *found = (u8)slot;
    u16 *atlas = (u16 *)(PcUiTextures + PC_UI_ATLAS_BASE);
    for (u32 y = 0; y < 16; y++) {
        SDL_memcpy(fontPixels + (ty + y) * PC_UI_ATLAS_WIDTH + tx, bitmap + y * 16, 32);
        SDL_memcpy(atlas + (ty + y) * PC_UI_ATLAS_WIDTH + tx, bitmap + y * 16, 32);
    }
    return slot;
}

u32 PcUi_FontTexture(void) {
    return (7u << 26) | (5u << 23) | (6u << 20) | (PC_UI_ATLAS_BASE / 8);
}
u32 PcUi_PictureTexture(void) {
    return (7u << 26) | (5u << 23) | (5u << 20) | (PC_UI_PICTURE_BASE / 8);
}

enum { TEXT_LIMIT = 512 };

static bool NextCharacter(const u16 *text, u32 *index, u16 *code) {
    while (*index < TEXT_LIMIT && text[*index] && text[*index] != 0xffff) {
        u16 c = text[(*index)++];
        if (c == 0xf000) {
            u32 command = *index - 1;
            if (command + 3 > TEXT_LIMIT || text[command + 2] > TEXT_LIMIT - command - 3) {
                *index = TEXT_LIMIT;
                return false;
            }
            // Original string commands have a marker, command ID, argument count, then arguments.
            *index = command + 3 + text[command + 2];
            continue;
        }
        if (c == '\n' || c == 0xe000 || c == 0xfffe) {
            *code = '\n';
            return true;
        }
        if (c == '\t' || c == 0x3000)
            c = ' ';
        if (c < 32 || c >= 0xe000)
            continue;
        *code = c;
        return true;
    }
    return false;
}

static void DecodeLabel(const char *text, u16 wide[TEXT_LIMIT + 1]) {
    u32 count = 0;
    if (text) {
        while (*text && count < TEXT_LIMIT) {
            u32 codepoint = SDL_StepUTF8(&text, NULL);
            wide[count++] = codepoint < 0xe000 || (codepoint > 0xf8ff && codepoint < 0xfffe) ? (u16)codepoint : '?';
        }
    }
    wide[count] = 0xffff;
}

typedef struct {
    float width, inkLeft, inkRight;
    bool hasInk;
} TextMetrics;

static TextMetrics Measure(Font *font, const u16 *text, PcUiFont style, bool singleLine) {
    TextMetrics metrics = { 0 };
    float x = 0;
    u32 index = 0;
    u16 code;
    while (NextCharacter(text, &index, &code)) {
        if (code == '\n') {
            if (!singleLine) {
                x = 0;
                continue;
            }
            code = ' ';
        }
        u32 glyph = Glyph(font, code, style);
        if (glyphs[style][glyph].right) {
            if (!metrics.hasInk)
                metrics.inkLeft = x + glyphs[style][glyph].left;
            metrics.hasInk = true;
            metrics.inkRight = SDL_max(metrics.inkRight, x + glyphs[style][glyph].right);
        }
        metrics.width = SDL_max(metrics.width, x + glyphs[style][glyph].right);
        x += glyphs[style][glyph].advance;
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
static void BeginWriting(const u16 *text, float shrunk) {
    writing = NULL;
    if (!PcUi_DebugLayout() || writtenCount == SDL_arraysize(written))
        return;
    writing = &written[writtenCount];
    *writing = (WrittenText){ .left = 1e6f, .top = 1e6f, .right = -1e6f, .bottom = -1e6f, .shrunk = shrunk };
    u32 index = 0, length = 0;
    u16 code;
    while (length + 1 < sizeof(writing->start) && NextCharacter(text, &index, &code))
        writing->start[length++] = code >= ' ' && code < 127 ? (char)code : '?';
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
static void DrawGlyph(u32 glyph, PcUiFont style, float x, float y, float right, float bottom, u32 color, float scale) {
    float horizontal = scale * Stretch(glyphs[style][glyph].source, style);
    float left = glyphs[style][glyph].left;
    x += left * horizontal;
    float width = SDL_min((glyphs[style][glyph].right - left) * horizontal, right - x);
    float height = SDL_min(16 * scale, bottom - y);
    if (writing && glyphs[style][glyph].right) {
        const float inkBottom = y + glyphs[style][glyph].bottom * scale;
        if (width + 0.5f < (glyphs[style][glyph].right - left) * horizontal || inkBottom > bottom + 0.5f)
            writing->cut = true;
        writing->left = SDL_min(writing->left, x);
        writing->right = SDL_max(writing->right, x + SDL_max(width, 0));
        writing->top = SDL_min(writing->top, y + glyphs[style][glyph].top * scale);
        writing->bottom = SDL_max(writing->bottom, SDL_min(inkBottom, bottom));
    }
    if (width <= 0 || height <= 0)
        return;
    PcUi_Quad(x, y, width, height, textDepth, ((color >> 16) & 255) / 255.0f, ((color >> 8) & 255) / 255.0f,
              (color & 255) / 255.0f, PcUi_FontTexture(), (glyph & 15) * 16 + (style ? 256 : 0) + left,
              (glyph >> 4) * 16 + (style == PC_UI_FONT_HEADING ? 128 : 0), width / horizontal, height / scale);
}

float PcUi_Text(Font *font, const u16 *text, float x, float y, float right, float bottom, u32 color, float scale,
                PcUiFont style) {
    if (!fontReady || !text || scale <= 0 || right <= x || bottom <= y || style >= PC_UI_FONT_COUNT)
        return y;
    float start = x;
    float horizontal = scale * Stretch(font, style);
    u32 index = 0;
    u16 code;
    BeginWriting(text, 1);
    while (NextCharacter(text, &index, &code)) {
        if (code == '\n') {
            x = start;
            y += 16 * scale;
            continue;
        }
        u32 glyph = Glyph(font, code, style);
        float advance = glyphs[style][glyph].advance * horizontal;
        float extent = SDL_max(glyphs[style][glyph].advance, glyphs[style][glyph].right) * horizontal;
        if (x > start && x + extent > right) {
            x = start;
            y += 16 * scale;
        }
        if (y + 12 * scale > bottom) {
            if (writing)
                writing->cut = true;
            break;
        }
        DrawGlyph(glyph, style, x, y, right, bottom, color, scale);
        x += advance;
    }
    EndWriting();
    return y;
}

static bool LayoutParagraph(Font *font, const u16 *text, float x, float y, float right, float bottom, u32 color,
                            float scale, float lineHeight, PcUiFont style, bool draw) {
    bool fits = true;
    float horizontal = scale * Stretch(font, style);
    float start = x;
    u32 index = 0;
    u16 code;
    while (NextCharacter(text, &index, &code)) {
        // Game strings contain hard wraps for the DS screen; native paragraphs reflow them as spaces.
        if (code == ' ' || code == '\n') {
            x += glyphs[style][Glyph(font, ' ', style)].advance * horizontal;
            continue;
        }
        u32 glyph = Glyph(font, code, style);
        float width = glyphs[style][glyph].advance * horizontal;
        if (code < 0x2e80) {
            u32 lookahead = index;
            u16 next;
            while (NextCharacter(text, &lookahead, &next) && next != ' ' && next != '\n' && next < 0x2e80)
                width += glyphs[style][Glyph(font, next, style)].advance * horizontal;
        }
        if (x > start && x + width > right) {
            x = start;
            y += lineHeight * scale;
        }
        for (;;) {
            glyph = Glyph(font, code, style);
            float advance = glyphs[style][glyph].advance * horizontal;
            float extent = SDL_max(glyphs[style][glyph].advance, glyphs[style][glyph].right) * horizontal;
            if (x > start && x + extent > right) {
                x = start;
                y += lineHeight * scale;
            }
            if (glyphs[style][glyph].right) {
                if (x + glyphs[style][glyph].right * horizontal > right || y + 16 * scale > bottom) {
                    if (!draw)
                        return false;
                    fits = false;
                }
                if (draw) {
                    if (y + 12 * scale > bottom) {
                        if (writing)
                            writing->cut = true;
                        return false;
                    }
                    DrawGlyph(glyph, style, x, y, right, bottom, color, scale);
                }
            }
            x += advance;
            u32 nextIndex = index;
            u16 next;
            if (code >= 0x2e80 || !NextCharacter(text, &nextIndex, &next) || next == ' ' || next == '\n' ||
                next >= 0x2e80)
                break;
            index = nextIndex;
            code = next;
        }
    }
    return fits;
}

void PcUi_Paragraph(Font *font, const u16 *text, float x, float y, float right, float bottom, u32 color, float scale,
                    float lineHeight) {
    if (!fontReady || !text || scale <= 0 || lineHeight <= 0 || right <= x || bottom <= y)
        return;
    BeginWriting(text, 1);
    LayoutParagraph(font, text, x, y, right, bottom, color, scale, lineHeight, PC_UI_FONT_BOLD, true);
    EndWriting();
}

// The size found last for a paragraph too long for its place, which takes some twenty layouts to find: the same for as
// long as its characters, its place and its font are
typedef struct {
    Font *font;
    u32 generation, length;
    PcUiFont style;
    float x, y, right, bottom, asked, lineHeight;
    u16 text[TEXT_LIMIT];
} Paragraph;
static struct {
    Paragraph paragraph;
    float scale;
} fitted[4];
static u32 nextFitted;

static bool SameParagraph(const Paragraph *a, const Paragraph *b) {
    return a->font == b->font && a->generation == b->generation && a->length == b->length && a->style == b->style &&
           a->x == b->x && a->y == b->y && a->right == b->right && a->bottom == b->bottom && a->asked == b->asked &&
           a->lineHeight == b->lineHeight && !SDL_memcmp(a->text, b->text, a->length * sizeof(a->text[0]));
}

void PcUi_FittedParagraph(Font *font, const u16 *text, float x, float y, float right, float bottom, u32 color,
                          float scale, float lineHeight, PcUiFont style) {
    if (!fontReady || !text || scale <= 0 || lineHeight <= 0 || right <= x || bottom <= y ||
        (unsigned)style >= PC_UI_FONT_COUNT)
        return;
    const float asked = scale;
    if (!LayoutParagraph(font, text, x, y, right, bottom, color, scale, lineHeight, style, false)) {
        Paragraph paragraph = { font, font ? PcGlyph_Generation(font) : 0, 0, style, x, y, right, bottom, asked, lineHeight, { 0 } };
        u32 index = 0;
        while (NextCharacter(text, &index, &paragraph.text[paragraph.length]))
            paragraph.length++;
        u32 known = 0;
        while (known < SDL_arraysize(fitted) && !SameParagraph(&fitted[known].paragraph, &paragraph))
            known++;
        if (known < SDL_arraysize(fitted)) {
            scale = fitted[known].scale;
        } else {
            float upper = scale;
            // First find a fitting bracket. This also accommodates a single glyph wider than the whole column.
            do {
                scale *= 0.5f;
                if (scale == 0)
                    return;
            } while (!LayoutParagraph(font, text, x, y, right, bottom, color, scale, lineHeight, style, false));
            float lower = scale;
            for (unsigned i = 0; i < 20; i++) {
                float candidate = lower + (upper - lower) / 2;
                if (LayoutParagraph(font, text, x, y, right, bottom, color, candidate, lineHeight, style, false))
                    lower = candidate;
                else
                    upper = candidate;
            }
            scale = lower;
            fitted[nextFitted].paragraph = paragraph;
            fitted[nextFitted].scale = scale;
            nextFitted = (nextFitted + 1) % SDL_arraysize(fitted);
        }
    }
    BeginWriting(text, scale / asked);
    LayoutParagraph(font, text, x, y, right, bottom, color, scale, lineHeight, style, true);
    EndWriting();
}

void PcUi_StyledLabel(Font *font, const char *text, float x, float y, float right, float bottom, u32 color, float scale,
                      PcUiFont style) {
    u16 wide[TEXT_LIMIT + 1];
    DecodeLabel(text, wide);
    PcUi_Text(font, wide, x, y, right, bottom, color, scale, style);
}

void PcUi_Label(Font *font, const char *text, float x, float y, float right, float bottom, u32 color, float scale) {
    PcUi_StyledLabel(font, text, x, y, right, bottom, color, scale, PC_UI_FONT_BOLD);
}

float PcUi_TextWidth(Font *font, const u16 *text, PcUiFont style, float scale) {
    if (!fontReady || !text || scale <= 0 || style >= PC_UI_FONT_COUNT)
        return 0;
    return Measure(font, text, style, false).width * scale * Stretch(font, style);
}

float PcUi_SingleLineTextWidth(Font *font, const u16 *text, PcUiFont style, float scale) {
    if (!fontReady || !text || scale <= 0 || style >= PC_UI_FONT_COUNT)
        return 0;
    return Measure(font, text, style, true).width * scale * Stretch(font, style);
}
float PcUi_SingleLineLabelWidth(Font *font, const char *text, PcUiFont style, float scale) {
    u16 wide[TEXT_LIMIT + 1];
    DecodeLabel(text, wide);
    return PcUi_SingleLineTextWidth(font, wide, style, scale);
}

float PcUi_LabelWidth(Font *font, const char *text, PcUiFont style, float scale) {
    u16 wide[TEXT_LIMIT + 1];
    DecodeLabel(text, wide);
    return PcUi_TextWidth(font, wide, style, scale);
}

static void FittedText(Font *font, const u16 *text, float left, float y, float right, float bottom, u32 color,
                       float scale, PcUiFont style, float alignment) {
    if (!fontReady || !text || scale <= 0 || right <= left || bottom <= y || style >= PC_UI_FONT_COUNT)
        return;
    TextMetrics metrics = Measure(font, text, style, true);
    const float asked = scale;
    float horizontal = Stretch(font, style);
    float width = alignment > 0 && metrics.hasInk ? metrics.inkRight - metrics.inkLeft : metrics.width;
    if (width > 0)
        scale = SDL_min(scale, (right - left) / (width * horizontal));
    scale = SDL_min(scale, (bottom - y) / 16);
    float x = left;
    if (alignment > 0 && metrics.hasInk)
        x += (right - left - width * scale * horizontal) * alignment - metrics.inkLeft * scale * horizontal;
    BeginWriting(text, scale / asked);
    if (writing)
        writing->baseline = y + glyphs[style][Glyph(font, 'H', style)].bottom * scale;
    u32 index = 0;
    u16 code;
    while (NextCharacter(text, &index, &code)) {
        u32 glyph = Glyph(font, code == '\n' ? ' ' : code, style);
        DrawGlyph(glyph, style, x, y, right, bottom, color, scale);
        x += glyphs[style][glyph].advance * scale * horizontal;
    }
    EndWriting();
}

float PcUi_CapitalMiddle(Font *font, PcUiFont style) {
    if (!fontReady || style >= PC_UI_FONT_COUNT)
        return 8;
    u32 glyph = Glyph(font, 'H', style);
    if (!glyphs[style][glyph].bottom)
        return 8;
    return (glyphs[style][glyph].top + glyphs[style][glyph].bottom) / 2.0f;
}

// How tall a capital of a face is drawn, in the font's own pixels: the visible height of a role is this times its
// scale (pc/UI_DESIGN.md, section 4)
float PcUi_CapitalHeight(Font *font, PcUiFont style) {
    if (!fontReady || style >= PC_UI_FONT_COUNT)
        return 8;
    u32 glyph = Glyph(font, 'H', style);
    if (!glyphs[style][glyph].bottom)
        return 8;
    return glyphs[style][glyph].bottom - glyphs[style][glyph].top;
}

void PcUi_AlignedText(Font *font, const u16 *text, float left, float y, float right, float bottom, u32 color,
                      float scale, PcUiFont style, float alignment) {
    FittedText(font, text, left, y, right, bottom, color, scale, style, SDL_clamp(alignment, 0, 1));
}
void PcUi_AlignedLabel(Font *font, const char *text, float left, float y, float right, float bottom, u32 color,
                       float scale, PcUiFont style, float alignment) {
    u16 wide[TEXT_LIMIT + 1];
    DecodeLabel(text, wide);
    PcUi_AlignedText(font, wide, left, y, right, bottom, color, scale, style, alignment);
}

void PcUi_FittedText(Font *font, const u16 *text, float x, float y, float right, float bottom, u32 color, float scale,
                     PcUiFont style) {
    FittedText(font, text, x, y, right, bottom, color, scale, style, false);
}

void PcUi_FittedLabel(Font *font, const char *text, float x, float y, float right, float bottom, u32 color, float scale,
                      PcUiFont style) {
    u16 wide[TEXT_LIMIT + 1];
    DecodeLabel(text, wide);
    PcUi_FittedText(font, wide, x, y, right, bottom, color, scale, style);
}

void PcUi_CenteredText(Font *font, const u16 *text, float left, float y, float right, float bottom, u32 color,
                       float scale) {
    FittedText(font, text, left, y, right, bottom, color, scale, PC_UI_FONT_BOLD, 0.5f);
}

void PcUi_CenteredLabel(Font *font, const char *text, float left, float y, float right, float bottom, u32 color,
                        float scale) {
    u16 wide[TEXT_LIMIT + 1];
    DecodeLabel(text, wide);
    PcUi_CenteredText(font, wide, left, y, right, bottom, color, scale);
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
    u32 first = PcGx.vertex_count;
    PcUi_Quad(x, y, width, height, -0.61f, ((color >> 16) & 255) / 255.0f, ((color >> 8) & 255) / 255.0f,
              (color & 255) / 255.0f, PcUi_FontTexture(), 255, 255, 1, 1);
    for (u32 i = first; i < PcGx.vertex_count; i++)
        PcGx.vertices[i].color[3] = alpha;
}

void PcUi_Fill(float x, float y, float width, float height, float depth, u32 color, float alpha) {
    u32 first = PcGx.vertex_count;
    if (width <= 0 || height <= 0)
        return;
    PcUi_Quad(x, y, width, height, depth, ((color >> 16) & 255) / 255.0f, ((color >> 8) & 255) / 255.0f,
              (color & 255) / 255.0f, PcUi_FontTexture(), 255, 255, 1, 1);
    for (u32 i = first; i < PcGx.vertex_count; i++)
        PcGx.vertices[i].color[3] = alpha;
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
