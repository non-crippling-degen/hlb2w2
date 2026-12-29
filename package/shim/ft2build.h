// Stands in for FreeType in the self-contained versions: the calls pc/ui_draw.c makes, answered from glyphs that
// package/prerender.c drew with the real library.
#ifndef SHIM_FT2BUILD_H
#define SHIM_FT2BUILD_H
#define FT_FREETYPE_H <ft2build.h>
#define FT_LOAD_RENDER 1
#define FT_LOAD_TARGET_MONO 2

typedef struct {
    unsigned rows, width;
    int pitch;
    const unsigned char *buffer;
} FT_Bitmap;
typedef struct {
    struct {
        long x;
    } advance;
    FT_Bitmap bitmap;
    int bitmap_left, bitmap_top;
} *FT_GlyphSlot;
typedef struct {
    FT_GlyphSlot glyph;
} *FT_Face;
typedef void *FT_Library;

int FT_Init_FreeType(FT_Library *library);
int FT_Done_FreeType(FT_Library library);
int FT_New_Face(FT_Library library, const char *path, long index, FT_Face *face);
int FT_Done_Face(FT_Face face);
int FT_Set_Pixel_Sizes(FT_Face face, unsigned width, unsigned height);
unsigned FT_Get_Char_Index(FT_Face face, unsigned long code);
int FT_Load_Char(FT_Face face, unsigned long code, int flags);
#endif
