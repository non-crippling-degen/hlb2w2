#ifndef POKEBW2_PC_TEXTURE_DETAIL_H
#define POKEBW2_PC_TEXTURE_DETAIL_H
#include "gfl/g3d.h"
#include "gx_backend.h"

// Scenery's textures drawn from enlarged copies with smaller versions of each, made as the game's own are used
// (docs/pc-port.md, "Texture detail"). Off unless POKEBW2_TEXTURE_DETAIL=1: nothing here then changes a picture.
bool PcTextureDetail_Enabled(void);

// The game's model drawing for the files that draw scenery (pc/CMakeLists.txt renames their calls): what is drawn
// between is marked as scenery. Characters, Pokémon, effects, menus and text are never marked.
void PcTextureDetail_DispatchDraw(NNSG3dRenderObj *object);
void PcTextureDetail_DrawObj(G3DActor *object, const SRTMatrix *matrix);
BOOL PcTextureDetail_DrawObjBBoxCull(G3DActor *object, SRTMatrix *matrix);
// The mark is bit 31 of a vertex's palette word (PcGx.scenery_mark). The bits under it, down to bit 16, then say where
// the enlarged copy stands, in blocks of the buffer (0: none).
enum { PC_TEXTURE_DETAIL_BLOCK = 1024 };

// The frame's own textures, and those kept with a battle's map
enum { PC_TEXTURE_DETAIL_FRAME, PC_TEXTURE_DETAIL_WORLD, PC_TEXTURE_DETAIL_SETS };
// Finds or makes the copies the vertices need and writes their places into them. version changes when the texture or
// palette memory may have.
void PcTextureDetail_Resolve(unsigned set, PcGxVertex *vertices, u32 count, const u8 *textures, const u8 *palettes,
                             u64 version);
void PcTextureDetail_Upload(SDL_GPUDevice *device, SDL_GPUCopyPass *copy, unsigned set);
void PcTextureDetail_Bind(SDL_GPUDevice *device, SDL_GPURenderPass *pass, unsigned set);
void PcTextureDetail_Destroy(SDL_GPUDevice *device);

// A texture's texels as the console would show them, 8 bits a channel, red lowest, rows from the top
void PcTextureDetail_Read(u32 texture, u32 palette, const u8 *textures, const u8 *palettes, u32 *out);
// A number for all that those texels and the way they repeat come from, wherever it lies, or 0 for a texture that runs
// past the memory. What was made of a texture is good for as long as this stays the same
u64 PcTextureDetail_Hash(u32 texture, u32 palette, const u8 *textures, const u8 *palettes);

// A picture of w x h texels, 8 bits a channel, made twice as wide and tall. repeat and mirror are per axis.
void PcTextureDetail_Double(const u32 *from, int w, int h, const bool repeat[2], const bool mirror[2], u32 *to);
#endif
