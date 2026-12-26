// What package/prerender.c writes and package/shim/shim.c reads. All the systems this is for are little-endian.
#ifndef SHIM_NAMES_H
#define SHIM_NAMES_H
#include <SDL3/SDL.h>

// Beside a font, FONT.glyphs: these by rising code, each followed by rows * pitch bytes. Code 0 is what stands for a
// character the font does not have.
typedef struct {
    Uint32 code;
    Sint32 advance;
    Sint16 left, top;
    Uint16 width, rows, pitch, unused;
} ShimGlyph;

// A picture's file is named after its text as the game completes it, so that one it was not drawn for is not found
static inline bool ShimPicturePath(char *path, size_t size, const unsigned char *text, size_t length) {
    Uint64 hash = 0xcbf29ce484222325u;
    for (size_t i = 0; i < length; i++)
        hash = (hash ^ text[i]) * 0x100000001b3u;
    return SDL_snprintf(path, size, "%sassets/pictures/%016" SDL_PRIx64 ".png", SDL_GetBasePath(), hash) < (int)size;
}
#endif
