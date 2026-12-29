#include "../gx_backend.h"
#include "../ui_draw.h"
#include "../ui_widgets.h"
#include "check.h"
#include "system/gf_font.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdio.h>

// This test owns a CPU-only frame and exercises FreeType glyphs without an original game font archive.
PcGxFrame PcGx;

bool PcGx_HasRoom(u32 count) {
    return PcGx.vertex_count + count <= PC_GX_MAX_VERTICES;
}

// No game font is loaded: asking one for anything is a fault
void GFL_FontGetGlyph(Font *font, u16 code, void *dest, GlyphInfo *info) {
    (void)font, (void)code, (void)dest, (void)info;
    abort();
}
void GFL_TextRndGetGlobalColors(u8 *letter, u8 *shadow, u8 *background) {
    (void)letter, (void)shadow, (void)background;
    abort();
}
void GFL_TextRndUpdateColorIndexLUT(u8 letter, u8 shadow, u8 background) {
    (void)letter, (void)shadow, (void)background;
    abort();
}

static void Clear(void) {
    PcGx.vertex_count = 0;
}

// Whether what was drawn since Clear is this many glyphs or fills
static bool Quads(u32 count) {
    return PcGx.vertex_count == count * 6;
}

static bool Within(float left, float top, float right, float bottom) {
    for (u32 i = 0; i < PcGx.vertex_count; i++) {
        float x = (PcGx.vertices[i].clip[0] + 1) * PC_UI_WIDTH / 2;
        float y = (1 - PcGx.vertices[i].clip[1]) * PC_UI_HEIGHT / 2;
        if (x < left - 0.001f || x > right + 0.001f || y < top - 0.001f || y > bottom + 0.001f)
            return false;
    }
    return true;
}

// Every glyph drawn since Clear shows the whole height of its cell: none was made smaller or cut
static bool FullSize(void) {
    for (u32 i = 0; i < PcGx.vertex_count; i += 6)
        if (fabsf(PcGx.vertices[i + 2].uv[1] - PcGx.vertices[i].uv[1] - 16) >= 0.001f)
            return false;
    return true;
}

static const u16 *Texel(float u, float v) {
    return (const u16 *)PcUiTextures + (u32)v * PC_UI_ATLAS_WIDTH + (u32)u;
}

// Every glyph drawn since Clear has ink where its quad reads
static bool Inked(void) {
    for (u32 i = 0; i < PcGx.vertex_count; i += 6) {
        const float *from = PcGx.vertices[i].uv, *to = PcGx.vertices[i + 2].uv;
        u32 ink = 0;
        for (float v = from[1]; v < to[1]; v++)
            for (float u = from[0]; u < to[0]; u++)
                ink += *Texel(u, v) != 0;
        if (!ink)
            return false;
    }
    return true;
}

static const u16 two[] = { 'W', 'W', 0xffff };
static const u16 multiline[] = { 'W', '\n', 'W', 'W', 0xffff };
static const u16 commands[] = { 'W', 0xf000, 0xbeef, 2, 'Z', 'Z', 1, '\r', 'W', 0xffff };

// The design standard's numbers (pc/UI_DESIGN.md): spacing on a grid of four, the footer's keys 24 high from 12 in on
// the middle line of a strip of 32, and rectangles placed by one rule
static void DesignNumbers(void) {
    CHECK(PC_UI_SPACE_XS % 4 == 0 && PC_UI_SPACE_SM % 4 == 0 && PC_UI_SPACE_MD % 4 == 0 && PC_UI_SPACE_LG % 4 == 0);
    CHECK(PC_UI_SPACE_XL % 4 == 0 && PC_UI_SPACE_XXL % 4 == 0 && PC_UI_SPACE_SECTION % 4 == 0);
    CHECK(PC_UI_FOOTER_HINT_LEFT == 12 && PC_UI_FOOTER_HINT_CENTER - PC_UI_KEY_HEIGHT / 2 == 692);
    CHECK(PC_UI_FOOTER_BAR_TOP + PC_UI_FOOTER_BAR_HEIGHT == PC_UI_HEIGHT && PC_UI_KEY_GAP == 8);
    CHECK(PC_UI_KEY_GROUP_GAP == 20 && PC_UI_KEY_STEP - PC_UI_KEY_WIDTH == 3);
}

// With the second face missing, each retry must release the first face, the atlas and the FreeType library
static void LoadFailure(const char *assets) {
    char temporary[512], directory[1024], source[1024], destination[1024];
    SDL_snprintf(temporary, sizeof(temporary), "ui-font-test-%llu/", (unsigned long long)SDL_GetPerformanceCounter());
    SDL_snprintf(directory, sizeof(directory), "%sassets/fonts", temporary);
    CHECK(SDL_CreateDirectory(directory));
    SDL_snprintf(source, sizeof(source), "%sassets/fonts/PixelOperator.ttf", assets);
    SDL_snprintf(destination, sizeof(destination), "%s/PixelOperator.ttf", directory);
    CHECK(SDL_CopyFile(source, destination));
    for (unsigned i = 0; i < 3; i++) {
        CHECK(!PcUi_LoadFonts(temporary));
        CHECK(PcUi_LabelWidth(NULL, "Text", PC_UI_FONT_BOLD, 1) == 0);
    }
    CHECK(SDL_RemovePath(destination));
    CHECK(SDL_RemovePath(directory));
    SDL_snprintf(directory, sizeof(directory), "%sassets", temporary);
    CHECK(SDL_RemovePath(directory));
    CHECK(SDL_RemovePath(temporary));
}

// A line is centred on the middle of its capitals: within a pixel of a box's middle for every role, whatever the text,
// so that a lit button and a plain one hold their words at one height
static void Centering(void) {
    for (int role = 0; role < PC_UI_TEXT_ROLE_COUNT; role++) {
        float scale = PcUi_Style((PcUiTextRole)role)->scale;
        float middle = PcUi_CapitalMiddle(NULL, PcUi_Style((PcUiTextRole)role)->font);
        CHECK(middle > 2 && middle < 14);
        for (float center = 100; center < 103; center += 0.5f) {
            float top = PcUi_RoleLineTop(NULL, (PcUiTextRole)role, scale, center);
            CHECK(top + middle * scale - center <= 1 && center - top - middle * scale <= 1);
        }
    }
}

// Line breaks and the game's string commands
static void Strings(void) {
    const float pair = PcUi_TextWidth(NULL, two, PC_UI_FONT_BOLD, 1);
    CHECK(pair > 0);
    CHECK(PcUi_TextWidth(NULL, multiline, PC_UI_FONT_BOLD, 1) == pair);
    CHECK(PcUi_LabelWidth(NULL, "W\nWW", PC_UI_FONT_BOLD, 1) == pair);
    CHECK(PcUi_TextWidth(NULL, commands, PC_UI_FONT_BOLD, 1) == pair);
    Clear();
    PcUi_Text(NULL, commands, 10, 10, 300, 100, 0xffffff, 1, PC_UI_FONT_BOLD);
    CHECK(Quads(2) && Within(10, 10, 300, 26) && Inked());
    Clear();
    CHECK(PcUi_Text(NULL, multiline, 10, 10, 300, 100, 0xffffff, 1, PC_UI_FONT_BOLD) == 26);
    CHECK(Quads(3) && Within(10, 10, 300, 42));
    // DS line breaks reflow into paragraph spaces; ordinary text above keeps explicit line breaks.
    Clear();
    PcUi_Paragraph(NULL, multiline, 10, 10, 300, 100, 0xffffff, 1, 20);
    CHECK(Quads(3) && Within(10, 10, 300, 26));
    // Commands do not consume layout space, and a paragraph that already fits keeps its nominal scale.
    Clear();
    PcUi_FittedParagraph(NULL, commands, 10, 10, 300, 100, 0xffffff, 1, 17, PC_UI_FONT_BOLD);
    CHECK(Quads(2) && Within(10, 10, 300, 26));
    CHECK(fabsf((PcGx.vertices[0].clip[1] - PcGx.vertices[2].clip[1]) * PC_UI_HEIGHT / 2 - 16) < 0.001f);
}

// Text longer than its place: wrapped, cut at the box, or made smaller
static void LongText(void) {
    u16 longword[81];
    for (u32 i = 0; i < 80; i++)
        longword[i] = 'W';
    longword[80] = 0xffff;
    Clear();
    PcUi_Paragraph(NULL, longword, 10, 10, 35, 73, 0xffffff, 1, 20);
    CHECK(PcGx.vertex_count > 3 * 6 && PcGx.vertex_count < 80 * 6 && Within(10, 10, 35, 73));
    // Fitted, every letter is there; asked again, from the size remembered
    for (int again = 0; again < 2; again++) {
        Clear();
        PcUi_FittedParagraph(NULL, longword, 10, 10, 35, 73, 0xffffff, 1, 20, PC_UI_FONT_BOLD);
        CHECK(Quads(80) && Within(10, 10, 35, 73) && FullSize());
    }
    Clear();
    PcUi_Text(NULL, two, 10, 10, 12, 23, 0xffffff, 1, PC_UI_FONT_BOLD);
    CHECK(PcGx.vertex_count > 0 && Within(10, 10, 12, 23));
    Clear();
    PcUi_FittedText(NULL, longword, 10, 10, 100, 26, 0xffffff, 1, PC_UI_FONT_BOLD);
    CHECK(Quads(80) && Within(10, 10, 100, 26));
    Clear();
    PcUi_CenteredLabel(NULL, "WW", 10, 10, 100, 26, 0xffffff, 1);
    CHECK(Quads(2) && Within(10, 10, 100, 26));
    float first = (PcGx.vertices[0].clip[0] + 1) * PC_UI_WIDTH / 2;
    float last = (PcGx.vertices[8].clip[0] + 1) * PC_UI_WIDTH / 2;
    CHECK(fabsf((first + last) / 2 - 55) < 0.001f);
    // A label is read as far as 512 characters
    char longlabel[601];
    SDL_memset(longlabel, 'W', 600);
    longlabel[600] = 0;
    const float capped = PcUi_LabelWidth(NULL, longlabel, PC_UI_FONT_BOLD, 1);
    longlabel[512] = 0;
    CHECK(capped == PcUi_LabelWidth(NULL, longlabel, PC_UI_FONT_BOLD, 1));
    longlabel[512] = 'W';
    Clear();
    PcUi_FittedLabel(NULL, longlabel, 10, 10, 1200, 26, 0xffffff, 1, PC_UI_FONT_BOLD);
    CHECK(Quads(512) && Within(10, 10, 1200, 26));
    CHECK(PcUi_LabelWidth(NULL, "\xc3\xa9", PC_UI_FONT_BOLD, 1) > 0);
}

// This real Black 2/White 2 entry loses its final words at the nominal size in the Pokédex panel.
static void PokedexEntry(void) {
    const char *entry = "This pitiless Pokémon commands a group\n"
                        "of Pawniard to hound prey into immobility.\n"
                        "It then moves in to finish the prey off.";
    u16 bisharp[256];
    u32 length = 0, glyphs = 0;
    while (*entry) {
        u32 code = SDL_StepUTF8(&entry, NULL);
        bisharp[length++] = (u16)code;
        glyphs += code != ' ' && code != '\n';
    }
    bisharp[length] = 0xffff;
    Clear();
    PcUi_RoleParagraph(NULL, bisharp, 853, 445, 1238, 613, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_VALUE);
    CHECK(Quads(glyphs) && Within(853, 445, 1238, 613) && FullSize() && Inked());
}

// Every semantic role fits long localized labels into the component's bounds
static void Roles(void) {
    for (PcUiTextRole role = 0; role < PC_UI_TEXT_ROLE_COUNT; role++) {
        const PcUiTextStyle *style = PcUi_Style(role);
        CHECK(style->font != PC_UI_FONT_REGULAR && style->scale > 0);
        Clear();
        PcUi_RoleLabel(NULL, "A very long label that cannot fit at its preferred size", 10, 10, 120, 34,
                       PC_UI_DEFAULT_COLOR, role);
        CHECK(PcGx.vertex_count && Within(10, 10, 120, 34));
        Clear();
        // A centred label is centred down on its capitals (section 3), so its glyphs' cells, which leave room under
        // the line for tails, may reach past a box no taller than the text: across, it stays inside; down,
        // Centering holds its capitals to the box's middle
        PcUi_RoleCenteredLabel(NULL, "WW", 10, 10, 120, 34, PC_UI_DEFAULT_COLOR, role);
        CHECK(PcGx.vertex_count && Within(10, 10 - 8, 120, 34 + 8));
        Clear();
        PcUi_RightLabel(NULL, "WW", 10, 10, 120, 34, PC_UI_DEFAULT_COLOR, role);
        CHECK(PcGx.vertex_count && Within(10, 10, 120, 34));
    }
    Clear();
    PcUi_StatRow(NULL, "Sp. Defense", "999 / 999", (PcUiRect){ 10, 10, 190, 34 }, true);
    CHECK(PcGx.vertex_count && Within(10, 10, 200, 44));
}

// Paragraphs honor both the role's face and its horizontal metrics, including condensed headings
static void ParagraphRoles(void) {
    const u16 spaced[] = { 'W', ' ', 'W', 0xffff };
    const PcUiTextRole roles[] = { PC_UI_TEXT_BODY, PC_UI_TEXT_SCREEN_TITLE };
    for (u32 r = 0; r < SDL_arraysize(roles); r++) {
        const PcUiTextStyle *style = PcUi_Style(roles[r]);
        Clear();
        PcUi_RoleText(NULL, spaced, 10, 10, 300, 100, PC_UI_DEFAULT_COLOR, roles[r]);
        CHECK(Quads(2));
        PcGxVertex line[12];
        SDL_memcpy(line, PcGx.vertices, sizeof(line));
        Clear();
        PcUi_RoleParagraph(NULL, spaced, 10, 10, 300, 100, PC_UI_DEFAULT_COLOR, roles[r]);
        CHECK(Quads(2) && Within(10, 10, 300, 100));
        CHECK((PcGx.vertices[0].uv[1] >= 128) == (style->font == PC_UI_FONT_HEADING));
        for (u32 i = 0; i < 12; i++) {
            CHECK(fabsf(PcGx.vertices[i].clip[0] - line[i].clip[0]) < 0.000001f);
            CHECK(fabsf(PcGx.vertices[i].clip[1] - line[i].clip[1]) < 0.000001f);
            CHECK(PcGx.vertices[i].uv[0] == line[i].uv[0] && PcGx.vertices[i].uv[1] == line[i].uv[1]);
        }
    }
    Clear();
    PcUi_FittedParagraph(NULL, two, 10, 10, 300, 100, 0xffffff, 1, 17, PC_UI_FONT_COUNT);
    PcUi_FittedParagraph(NULL, two, 10, 10, 300, 100, 0xffffff, 1, 17, (PcUiFont)-1);
    CHECK(Quads(0));
}

// Beginning a frame leaves the atlas as it is: glyphs stay where they were written, and so do the icons others wrote
static void KeptAtlas(void) {
    static u16 before[PC_UI_ATLAS_WIDTH * PC_UI_ATLAS_HEIGHT];
    u16 *atlas = (u16 *)(PcUiTextures + PC_UI_ATLAS_BASE);
    atlas[128 * PC_UI_ATLAS_WIDTH] = 0x8123;
    SDL_memcpy(before, atlas, sizeof(before));
    CHECK(PcUi_Begin());
    CHECK(!SDL_memcmp(before, atlas, sizeof(before)));
}

// More glyphs in a frame than a face's page holds: those already drawn keep their cells and the rest are '?'
static void FullPage(void) {
    u16 many[201];
    for (u32 i = 0; i < 200; i++)
        many[i] = (u16)(0xa1 + i);
    many[200] = 0xffff;
    CHECK(PcUi_Begin());
    Clear();
    PcUi_Text(NULL, two, 0, 0, 1280, 720, 0xffffff, 1, PC_UI_FONT_BOLD);
    const float u = PcGx.vertices[0].uv[0], v = PcGx.vertices[0].uv[1];
    Clear();
    PcUi_Text(NULL, many, 0, 0, 1280, 720, 0xffffff, 1, PC_UI_FONT_BOLD);
    CHECK(Quads(200) && Inked());
    Clear();
    PcUi_Text(NULL, two, 0, 0, 1280, 720, 0xffffff, 1, PC_UI_FONT_BOLD);
    CHECK(Quads(2) && PcGx.vertices[0].uv[0] == u && PcGx.vertices[0].uv[1] == v && Inked());
}

int main(int argc, char **argv) {
    DesignNumbers();
    CHECK(argc == 2 && SDL_Init(0));
    // The game owns the console's texture and palette memory, all of it: nothing the port draws may change a byte.
    static u8 gameTextures[PC_GX_TEX_BYTES], gamePalettes[PC_GX_PLTT_BYTES];
    for (u32 i = 0; i < PC_GX_TEX_BYTES; i++)
        gameTextures[i] = PcGx.textures[i] = (u8)(i * 31 + (i >> 9) + 1);
    for (u32 i = 0; i < PC_GX_PLTT_BYTES; i++)
        gamePalettes[i] = PcGx.palettes[i] = (u8)(i * 13 + (i >> 7) + 5);
    LoadFailure(argv[1]);
    CHECK(PcUi_LoadFonts(argv[1]) && PcUi_Begin());
    Centering();
    Strings();
    LongText();
    PokedexEntry();
    Roles();
    ParagraphRoles();
    KeptAtlas();
    FullPage();
    const float pair = PcUi_TextWidth(NULL, two, PC_UI_FONT_BOLD, 1);
    PcUi_Shutdown();
    PcUi_Shutdown();
    CHECK(PcUi_LabelWidth(NULL, "WW", PC_UI_FONT_BOLD, 1) == 0);
    for (u32 i = 0; i < PC_UI_TEX_BYTES; i++)
        CHECK(PcUiTextures[i] == 0);
    CHECK(PcUi_LoadFonts(argv[1]) && PcUi_Begin());
    CHECK(PcUi_TextWidth(NULL, two, PC_UI_FONT_BOLD, 1) == pair);
    // Glyphs and fills are in the port's own pictures, and every quad says to read them from there.
    Clear();
    PcUi_Text(NULL, two, 10, 10, 300, 100, 0xffffff, 1, PC_UI_FONT_BOLD);
    PcUi_Solid(0, 0, 10, 10, 0xffffff, 1);
    CHECK(Quads(3) && Inked());
    for (u32 i = 0; i < PcGx.vertex_count; i++)
        CHECK(PcGx.vertices[i].polygon & PC_GX_POLYGON_UI_TEXTURE);
    CHECK(*Texel(255, 255) == 0xffff);
    PcUi_Shutdown();
    CHECK(!SDL_memcmp(PcGx.textures, gameTextures, sizeof(gameTextures)));
    CHECK(!SDL_memcmp(PcGx.palettes, gamePalettes, sizeof(gamePalettes)));
    SDL_Quit();
    puts("Font failure recovery, cleanup, wrapping, metrics and bounded text passed");
    return 0;
}
