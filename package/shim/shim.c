#include <ft2build.h>
#include <librsvg/rsvg.h>
#include "names.h"

typedef struct {
    FT_GlyphSlot glyph;
    Uint8 *data;
    size_t size;
} Face;

int FT_Init_FreeType(FT_Library *library) {
    *library = library;
    return 0;
}
int FT_Done_FreeType(FT_Library library) {
    (void)library;
    return 0;
}
int FT_New_Face(FT_Library library, const char *path, long index, FT_Face *out) {
    (void)library;
    (void)index;
    char name[1100];
    SDL_snprintf(name, sizeof(name), "%s.glyphs", path);
    Face *face = SDL_calloc(1, sizeof(*face));
    if (face) {
        face->glyph = SDL_calloc(1, sizeof(*face->glyph));
        face->data = SDL_LoadFile(name, &face->size);
    }
    *out = (FT_Face)face;
    if (face && face->glyph && face->data)
        return 0;
    if (face)
        FT_Done_Face(*out);
    return 1;
}
int FT_Done_Face(FT_Face face) {
    SDL_free(((Face *)face)->data);
    SDL_free(face->glyph);
    SDL_free(face);
    return 0;
}
int FT_Set_Pixel_Sizes(FT_Face face, unsigned width, unsigned height) {
    (void)face;
    return width || height != 16;
}

static bool Find(const Face *face, unsigned long code, ShimGlyph *glyph, size_t *bits) {
    for (size_t at = 0; at + sizeof(*glyph) <= face->size; at = *bits + (size_t)glyph->rows * glyph->pitch) {
        SDL_memcpy(glyph, face->data + at, sizeof(*glyph));
        *bits = at + sizeof(*glyph);
        if (glyph->code == code)
            return true;
    }
    return false;
}
unsigned FT_Get_Char_Index(FT_Face face, unsigned long code) {
    ShimGlyph glyph;
    size_t bits;
    return code && Find((Face *)face, code, &glyph, &bits);
}
int FT_Load_Char(FT_Face face, unsigned long code, int flags) {
    (void)flags;
    ShimGlyph glyph;
    size_t bits;
    if (!Find((Face *)face, code, &glyph, &bits) && !Find((Face *)face, 0, &glyph, &bits))
        return 1;
    FT_GlyphSlot slot = face->glyph;
    slot->advance.x = glyph.advance;
    slot->bitmap_left = glyph.left;
    slot->bitmap_top = glyph.top;
    slot->bitmap.width = glyph.width;
    slot->bitmap.rows = glyph.rows;
    slot->bitmap.pitch = glyph.pitch;
    slot->bitmap.buffer = ((Face *)face)->data + bits;
    return 0;
}

RsvgHandle *rsvg_handle_new_from_data(const guint8 *text, size_t length, GError **error) {
    static GError missing = { "it was not drawn when this version was made" };
    char path[1100];
    SDL_Surface *picture = ShimPicturePath(path, sizeof(path), text, length) ? SDL_LoadPNG(path) : NULL;
    SDL_Surface *converted = picture ? SDL_ConvertSurface(picture, SDL_PIXELFORMAT_ARGB8888) : NULL;
    SDL_DestroySurface(picture);
    if (!converted)
        *error = &missing;
    return converted;
}
bool rsvg_handle_get_intrinsic_size_in_pixels(RsvgHandle *picture, double *width, double *height) {
    // Drawn at twice its size, as the game asks
    *width = picture->w / 2.0;
    *height = picture->h / 2.0;
    return true;
}
bool rsvg_handle_render_document(RsvgHandle *picture, cairo_t *context, const RsvgRectangle *bounds, GError **error) {
    (void)bounds;
    (void)error;
    if (!context || context->w != picture->w || context->h != picture->h)
        return false;
    for (int y = 0; y < picture->h; y++)
        SDL_memcpy((Uint8 *)context->pixels + y * context->pitch, (Uint8 *)picture->pixels + y * picture->pitch,
                   (size_t)picture->w * 4);
    return true;
}
