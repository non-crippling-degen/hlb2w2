// What a snapshot holds, and how it grows while the map is read.
#include "world.h"
#include <SDL3/SDL.h>

void PcBwSnapshot_Free(PcBwSnapshot *snapshot) {
    if (!snapshot)
        return;
    SDL_free(snapshot->vertices);
    SDL_free(snapshot->objects);
    SDL_free(snapshot->trees);
    SDL_free(snapshot->grid.tiles);
    SDL_free(snapshot->grid.heights);
    SDL_free(snapshot->textures);
    SDL_free(snapshot->palettes);
    SDL_free(snapshot);
}

bool PcBwSnapshot_AddVertices(PcBwSnapshot *snapshot, const PcGxVertex *vertices, u32 count) {
    if (snapshot->vertexCount + count > snapshot->vertexCapacity) {
        u32 capacity = SDL_max(snapshot->vertexCapacity * 2, snapshot->vertexCount + count + 4096);
        PcGxVertex *grown = SDL_realloc(snapshot->vertices, capacity * sizeof(*grown));
        if (!grown)
            return false;
        snapshot->vertices = grown;
        snapshot->vertexCapacity = capacity;
    }
    SDL_memcpy(snapshot->vertices + snapshot->vertexCount, vertices, count * sizeof(*vertices));
    snapshot->vertexCount += count;
    return true;
}

PcBwObject *PcBwSnapshot_AddObject(PcBwSnapshot *snapshot, u8 kind, u32 model) {
    if (snapshot->objectCount == snapshot->objectCapacity) {
        u32 capacity = snapshot->objectCapacity ? snapshot->objectCapacity * 2 : 256;
        PcBwObject *grown = SDL_realloc(snapshot->objects, capacity * sizeof(*grown));
        if (!grown)
            return NULL;
        snapshot->objects = grown;
        snapshot->objectCapacity = capacity;
    }
    PcBwObject *object = &snapshot->objects[snapshot->objectCount++];
    *object = (PcBwObject){ .firstVertex = snapshot->vertexCount, .kind = kind, .model = model };
    return object;
}

const char *PcBwSnapshot_TextureName(const PcBwSnapshot *snapshot, u32 texture) {
    for (u32 i = 0; i < snapshot->textureNameCount; i++)
        if (snapshot->textureNames[i].texture == (texture & PC_BW_TEXTURE_BITS))
            return snapshot->textureNames[i].name;
    return "";
}
