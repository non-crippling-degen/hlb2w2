// Run when a self-contained version is made, never by the player: draws the port's pictures and font glyphs with the
// real librsvg and FreeType, for package/shim/shim.c to load. It takes the pictures' names and colours from
// pc/dex_skin.c itself, by standing between it and librsvg. Run it beside a copy of pc/assets.
#include <librsvg/rsvg.h>
#include <ft2build.h>
#include FT_FREETYPE_H
#include "shim/names.h"

static int drawn;
static RsvgHandle *DrawAndSave(const guint8 *text, gsize length, GError **error) {
    RsvgHandle *document = rsvg_handle_new_from_data(text, length, error);
    double width, height;
    char path[1100];
    if (!document || !rsvg_handle_get_intrinsic_size_in_pixels(document, &width, &height) ||
        !ShimPicturePath(path, sizeof(path), text, length))
        return NULL;
    cairo_surface_t *bitmap = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, (int)(width * 2), (int)(height * 2));
    cairo_t *context = cairo_create(bitmap);
    RsvgRectangle bounds = { 0, 0, width * 2, height * 2 };
    if (rsvg_handle_render_document(document, context, &bounds, error)) {
        cairo_surface_flush(bitmap);
        SDL_Surface *surface = SDL_CreateSurfaceFrom((int)bounds.width, (int)bounds.height, SDL_PIXELFORMAT_ARGB8888,
                                                     cairo_image_surface_get_data(bitmap),
                                                     cairo_image_surface_get_stride(bitmap));
        drawn += surface && SDL_SavePNG(surface, path);
        SDL_DestroySurface(surface);
    }
    cairo_destroy(context);
    cairo_surface_destroy(bitmap);
    g_object_unref(document);
    return NULL;
}
#define rsvg_handle_new_from_data DrawAndSave
#include "../pc/dex_skin.c"

static bool Glyph(SDL_IOStream *out, FT_Face face, Uint32 code) {
    if (FT_Load_Char(face, code, FT_LOAD_RENDER | FT_LOAD_TARGET_MONO))
        return false;
    FT_GlyphSlot slot = face->glyph;
    ShimGlyph glyph = { .code = code, .advance = (Sint32)slot->advance.x, .left = (Sint16)slot->bitmap_left,
                        .top = (Sint16)slot->bitmap_top, .width = (Uint16)slot->bitmap.width,
                        .rows = (Uint16)slot->bitmap.rows, .pitch = (Uint16)slot->bitmap.pitch };
    size_t size = (size_t)glyph.rows * glyph.pitch;
    return SDL_WriteIO(out, &glyph, sizeof(glyph)) == sizeof(glyph) &&
           SDL_WriteIO(out, slot->bitmap.buffer, size) == size;
}

int main(int argc, char **argv) {
    FT_Library library;
    bool okay = !FT_Init_FreeType(&library);
    for (int i = 1; i < argc && okay; i++) {
        char path[1100];
        FT_Face face;
        SDL_snprintf(path, sizeof(path), "%s.glyphs", argv[i]);
        SDL_IOStream *out = SDL_IOFromFile(path, "wb");
        okay = out && !FT_New_Face(library, argv[i], 0, &face) && !FT_Set_Pixel_Sizes(face, 0, 16) &&
               Glyph(out, face, 0);
        FT_UInt index;
        for (FT_ULong code = okay ? FT_Get_First_Char(face, &index) : 0; okay && index;
             code = FT_Get_Next_Char(face, code, &index))
            okay = !code || Glyph(out, face, (Uint32)code);
        okay = SDL_CloseIO(out) && okay;
    }
    making.basePath = SDL_GetBasePath();
    for (int i = 0; i < PC_MENU_SKIN_COUNT; i++)
        Rasterize(skinNames[i]);
    SDL_Log("%d of %d pictures drawn", drawn, PC_MENU_SKIN_COUNT);
    return !okay || drawn != PC_MENU_SKIN_COUNT;
}
