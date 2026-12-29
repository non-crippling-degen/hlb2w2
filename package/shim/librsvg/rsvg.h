// Stands in for librsvg and cairo in the self-contained versions: the calls pc/dex_skin.c makes, answered from the
// pictures that package/prerender.c drew with the real libraries.
#ifndef SHIM_RSVG_H
#define SHIM_RSVG_H
#include <SDL3/SDL.h>
#include <stdbool.h>

typedef unsigned char guint8;
typedef struct {
    const char *message;
} GError;
typedef SDL_Surface RsvgHandle;
typedef SDL_Surface cairo_surface_t;
typedef SDL_Surface cairo_t;
typedef struct {
    double x, y, width, height;
} RsvgRectangle;
enum { CAIRO_FORMAT_ARGB32, CAIRO_STATUS_SUCCESS = 0 };

RsvgHandle *rsvg_handle_new_from_data(const guint8 *text, size_t length, GError **error);
bool rsvg_handle_get_intrinsic_size_in_pixels(RsvgHandle *picture, double *width, double *height);
bool rsvg_handle_render_document(RsvgHandle *picture, cairo_t *context, const RsvgRectangle *bounds, GError **error);
#define g_object_unref(picture) SDL_DestroySurface(picture)
#define g_clear_error(error) ((void)(error))
#define cairo_image_surface_create(format, width, height) SDL_CreateSurface(width, height, SDL_PIXELFORMAT_ARGB8888)
#define cairo_create(surface) (surface)
#define cairo_destroy(context) ((void)(context))
#define cairo_surface_flush(surface) ((void)(surface))
#define cairo_surface_status(surface) ((surface) ? CAIRO_STATUS_SUCCESS : 1)
#define cairo_status_to_string(status) ((void)(status), SDL_GetError())
#define cairo_image_surface_get_data(surface) ((surface)->pixels)
#define cairo_image_surface_get_width(surface) ((surface)->w)
#define cairo_image_surface_get_height(surface) ((surface)->h)
#define cairo_image_surface_get_stride(surface) ((surface)->pitch)
#define cairo_surface_destroy(surface) SDL_DestroySurface(surface)
#endif
