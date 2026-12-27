#ifndef POKEBW2_PC_FIELD_FENCES_H
#define POKEBW2_PC_FIELD_FENCES_H
#include "fence_art.h"
#include "gx_backend.h"
#include "nnsys/g3d.h"

// The field's lattice fences, shown with the port's own drawings of them (fence_art.c). The game's cards, their places and
// their light are as they were: only which picture their triangles read is changed, as the frame goes to the GPU. A
// drawing is made from the picture the game has loaded, and again if that changes. POKEBW2_FIELD_FENCES=0 leaves the
// game's own.
enum { PC_FIELD_FENCES_SLOTS = 16 };
enum { PC_FIELD_FENCES_TEX_BYTES = PC_FIELD_FENCES_SLOTS * PC_FENCE_MOST_TEXELS,
       PC_FIELD_FENCES_PLTT_BYTES = PC_FIELD_FENCES_SLOTS * PC_FENCE_COLORS * 2 };
// They follow the game's textures and palettes in the GPU's copies of them
extern u8 PcFieldFenceTextures[PC_FIELD_FENCES_TEX_BYTES];
extern u16 PcFieldFencePalettes[PC_FIELD_FENCES_PLTT_BYTES / 2];

// A model of the map is about to be drawn: where its fences' textures lie is kept until the frame is shown.
void PcFieldFences_Note(const NNSG3dResMdl *model);
// The same for one texture, by its name
void PcFieldFences_NoteTexture(const char name[16], u32 texture);
// Turns the frame's fences to their drawings. Says whether there is a new one for the GPU. version changes when the
// texture or palette memory may have.
bool PcFieldFences_Resolve(PcGxVertex *vertices, u32 count, const u8 *textures, const u8 *palettes, u64 version);
#endif
