// Lavender and dry bushes. The field draws a row of lavender as one leaning picture and a bush as a few that cross, which
// its high camera takes for plants; a battle's low camera sees the sheets. In a battle each plant has stalks, leaves and
// twigs of its own instead, about as big as its picture, in the colours of that picture at the same height. What a plant is
// like follows from where it stands, so it is always the same one. This comes after the place is found, and has no part in
// finding it: what goes from before a camera is still the pictures.
#include "shapes.h"
#include <SDL3/SDL.h>
#include <math.h>

// Past this many map units from the battle the pictures stay
static const float reach = 22 * PC_BW_TILE;
// Past this many a plant has fewer parts
static const float fine = 10 * PC_BW_TILE;

typedef struct {
    PcBwSnapshot *snapshot;
    PcGxVertex paint;
    float foot[3], height, wide;
    // The solid texels of the picture that are leaf or wood, and those that are flower, from its top row to its last
    u8 (*wood)[2], (*flower)[2];
    u32 woodCount, flowerCount, purpose;
    bool near;
} Plant;

static float Chance(Plant *plant, float from, float to) {
    return from + PcBwShape_Chance(plant->foot[0], plant->foot[2], plant->purpose++) * (to - from);
}

// A length of stalk, leaf or flower, thinner or wider toward its end. Each side has one colour, a texel of the picture
static void Limb(Plant *plant, const float a[3], const float b[3], float wideA, float wideB, u32 sides, bool flower) {
    float way[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, turn = Chance(plant, 0, 2 * SDL_PI_F);
    const float length = SDL_sqrtf(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]), flat = hypotf(way[0], way[2]);
    if (length < 0.01f)
        return;
    // Two ways across it
    const float one[3] = { flat > 0.01f ? -way[2] / flat : 1, 0, flat > 0.01f ? way[0] / flat : 0 };
    const float two[3] = { (way[1] * one[2] - way[2] * one[1]) / length, (way[2] * one[0] - way[0] * one[2]) / length,
                           (way[0] * one[1] - way[1] * one[0]) / length };
    // A picture without a flower's colours, as one in bud, is drawn in those it has
    flower = flower && plant->flowerCount;
    const u32 count = flower ? plant->flowerCount : plant->woodCount;
    const float low = 1 - ((a[1] + b[1]) / 2 - plant->foot[1]) / plant->height;
    for (u32 side = 0; side < sides; side++) {
        PcBwCorner face[4];
        float normal[3];
        for (int corner = 0; corner < 4; corner++) {
            const bool end = corner == 1 || corner == 2;
            const float angle = turn + 2 * SDL_PI_F * (side + (corner > 1)) / sides, wide = end ? wideB : wideA;
            for (int i = 0; i < 3; i++)
                face[corner].at[i] = (end ? b : a)[i] + (cosf(angle) * one[i] + sinf(angle) * two[i]) * wide;
        }
        const float middle = turn + 2 * SDL_PI_F * (side + 0.5f) / sides;
        for (int i = 0; i < 3; i++)
            normal[i] = cosf(middle) * one[i] + sinf(middle) * two[i];
        const float at = flower ? Chance(plant, 0, 1) : low + Chance(plant, -0.04f, 0.04f);
        const u8 *texel = (flower ? plant->flower : plant->wood)[(u32)(SDL_clamp(at, 0.0f, 0.999f) * count)];
        for (int corner = 0; corner < 4; corner++) {
            face[corner].uv[0] = texel[0] + 0.5f;
            face[corner].uv[1] = texel[1] + 0.5f;
            face[corner].light = PcBwShape_Light(normal);
        }
        PcBwShape_Face(plant->snapshot, &plant->paint, face, 4);
    }
}

// A place so far along from another, turned to a side and down from upright
static void Along(const float from[3], float yaw, float lean, float length, float to[3]) {
    to[0] = from[0] + cosf(yaw) * sinf(lean) * length;
    to[1] = from[1] + cosf(lean) * length;
    to[2] = from[2] + sinf(yaw) * sinf(lean) * length;
}

static void Lavender(Plant *plant) {
    const u32 stalks = plant->near ? 5 : 3, leaves = plant->near ? 8 : 4, whorls = plant->near ? 7 : 3;
    const float turn = Chance(plant, 0, 2 * SDL_PI_F), high = plant->height;
    for (u32 i = 0; i < stalks; i++) {
        const float yaw = turn + 2 * SDL_PI_F * i / stalks + Chance(plant, -0.5f, 0.5f), lean = Chance(plant, 0.10f, 0.34f);
        const float grown = Chance(plant, 0.72f, 1);
        float root[3], from[3], to[3];
        Along(plant->foot, yaw, SDL_PI_F / 2, Chance(plant, 0.6f, 2.6f), root);
        Along(root, yaw, lean, high * grown * 0.55f, from);
        Limb(plant, root, from, 0.34f, 0.28f, 3, false);
        // The flower: rings of blossom one over the other, each wider at its foot
        for (u32 whorl = 0; whorl < whorls; whorl++) {
            const float part = (whorl + 1.0f) / whorls, wide = 1.05f * SDL_sqrtf(1.12f - part);
            Along(root, yaw, lean, high * grown * (0.55f + 0.45f * part), to);
            Limb(plant, from, to, wide, wide * 0.62f, 4, true);
            SDL_memcpy(from, to, sizeof(from));
        }
    }
    for (u32 i = 0; i < leaves; i++) {
        const float yaw = turn + 2.39996f * i, lean = Chance(plant, 0.25f, 0.75f), length = high * Chance(plant, 0.34f, 0.56f);
        float middle[3], tip[3];
        Along(plant->foot, yaw, lean, length * 0.55f, middle);
        Along(middle, yaw, lean + Chance(plant, 0.1f, 0.5f), length * 0.45f, tip);
        Limb(plant, plant->foot, middle, 0.40f, 0.55f, 3, false);
        Limb(plant, middle, tip, 0.55f, 0.06f, 3, false);
    }
}

// A bough and what grows out of it, each time shorter, thinner and further out
static void Bough(Plant *plant, const float from[3], float yaw, float lean, float length, float wide, u32 forks) {
    float bend[3], end[3];
    Along(from, yaw, lean, length * 0.5f, bend);
    // The twigs turn up again
    Along(bend, yaw + Chance(plant, -0.25f, 0.25f), lean * 0.6f, length * 0.5f, end);
    const u32 sides = forks ? 4 : 3;
    Limb(plant, from, bend, wide, wide * 0.85f, sides, false);
    Limb(plant, bend, end, wide * 0.85f, forks ? wide * 0.68f : 0.16f, sides, false);
    for (u32 i = 0; forks && i < (plant->near ? 4u : 3u); i++)
        Bough(plant, i < 2 ? end : bend, yaw + (i & 1 ? -0.8f : 0.8f) * (i < 2 ? 1 : 2) + Chance(plant, -0.4f, 0.4f),
              SDL_min(lean * 0.7f + Chance(plant, 0.15f, 0.5f), 0.95f), length * Chance(plant, 0.62f, 0.82f), wide * 0.6f, forks - 1);
}

static void DryBush(Plant *plant) {
    const u32 stems = plant->near ? 5 : 4;
    const float turn = Chance(plant, 0, 2 * SDL_PI_F);
    for (u32 i = 0; i < stems; i++)
        // One stands in the middle
        Bough(plant, plant->foot, turn + 2 * SDL_PI_F * i / (stems - 1), i == stems - 1 ? 0.06f : Chance(plant, 0.34f, 0.52f),
              plant->height * Chance(plant, 0.40f, 0.47f), plant->wide * 0.042f, 2);
}

static const struct {
    // Its picture's name
    PcBwName name;
    void (*make)(Plant *plant);
} kinds[] = { { "54lav", Lavender }, { "out57_kusa02", DryBush } };

// Whether a picture is of the kind whose colours can be read here
static bool Readable(u32 texture) {
    const u32 format = (texture >> 26) & 7;
    return format >= 2 && format <= 4 && PcBwTexels_Width(texture) <= 256 && PcBwTexels_Height(texture) <= 256;
}

// Sorts the picture's solid texels into flower, which has less green than blue, and the rest
static bool ReadColours(Plant *plant) {
    const u32 texture = plant->paint.texture, format = (texture >> 26) & 7;
    const int width = PcBwTexels_Width(texture), height = PcBwTexels_Height(texture);
    plant->woodCount = plant->flowerCount = 0;
    plant->wood = SDL_malloc((size_t)width * height * sizeof(*plant->wood));
    plant->flower = SDL_malloc((size_t)width * height * sizeof(*plant->flower));
    for (int i = 0; plant->wood && plant->flower && i < width * height; i++) {
        const int x = i % width, y = i / width;
        if (PcBwTexels_Alpha(plant->snapshot, texture & ~0xf0000u, x, y) < 128)
            continue;
        // The palette's word has more in it than its place (gx_backend.h)
        const u32 at = ((plant->paint.palette & 0xffff) * (format == 2 ? 8 : 16) + PcBwTexels_Colour(plant->snapshot, texture & ~0xf0000u, x, y) * 2) % PC_GX_PLTT_BYTES;
        const u32 colour = plant->snapshot->palettes[at] | plant->snapshot->palettes[at + 1] << 8;
        const bool flower = (colour >> 10 & 31) > (colour >> 5 & 31);
        u8 *texel = flower ? plant->flower[plant->flowerCount++] : plant->wood[plant->woodCount++];
        texel[0] = (u8)x;
        texel[1] = (u8)y;
    }
    return plant->woodCount;
}

typedef struct {
    PcGxVertex paint;
    float foot[3], height, wide;
    u32 kind;
} Spot;
typedef struct {
    Spot *items;
    u32 count, room;
} Spots;

// Every repeat of the picture is a plant; pictures that cross are one. False where there is no memory for it
static bool Add(Spots *spots, const PcGxVertex *paint, const PcBwCard *card, u32 kind) {
    const float width = (float)PcBwTexels_Width(paint->texture);
    const u32 repeats = SDL_max((u32)((card->to[0] - card->from[0]) / width + 0.5f), 1u);
    for (u32 i = 0; i < repeats; i++) {
        const float u = card->from[0] + (card->to[0] - card->from[0]) * (i + 0.5f) / repeats;
        float top[3], low[3];
        PcBwCard_At(card, u, card->from[1], top);
        PcBwCard_At(card, u, card->to[1], low);
        const Spot spot = { *paint, { (top[0] + low[0]) / 2, low[1], (top[2] + low[2]) / 2 }, top[1] - low[1],
                            hypotf(card->across[0], card->across[2]) * width, kind };
        bool known = false;
        for (u32 other = 0; other < spots->count && !known; other++) {
            Spot *there = &spots->items[other];
            known = there->kind == kind && fabsf(there->foot[1] - spot.foot[1]) < 4 &&
                    hypotf(there->foot[0] - spot.foot[0], there->foot[2] - spot.foot[2]) < spot.wide * 0.35f;
            // An upright one says best where the plant is
            if (known && hypotf(top[0] - low[0], top[2] - low[2]) < 1)
                *there = spot;
        }
        if (known)
            continue;
        if (spots->count == spots->room) {
            const u32 room = spots->room ? spots->room * 2 : 64;
            Spot *grown = SDL_realloc(spots->items, room * sizeof(*grown));
            if (!grown)
                return false;
            spots->items = grown;
            spots->room = room;
        }
        spots->items[spots->count++] = spot;
    }
    return true;
}

void PcBwPlants_Stand(PcBwSnapshot *snapshot, const PcBwPlacement *place) {
    Spots spots = { 0 };
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        PcBwObject *object = &snapshot->objects[i];
        u32 left = 0;
        if (object->flags & PC_BW_OBJECT_HIDDEN)
            continue;
        for (u32 v = 0; v < object->vertexCount;) {
            PcGxVertex *t = &snapshot->vertices[object->firstVertex + v];
            const u32 size = SDL_min(object->vertexCount - v, 6u);
            const char *name = PcBwSnapshot_TextureName(snapshot, t->texture);
            u32 kind = 0, taken = 0;
            while (kind < SDL_arraysize(kinds) && SDL_strcmp(kinds[kind].name, name))
                kind++;
            PcBwCard card;
            // A picture is two triangles, whose first has three of its corners
            if (kind < SDL_arraysize(kinds) && size == 6 && t[3].texture == t->texture && Readable(t->texture) && PcBwCard_Read(t, &card) && card.down[1] < 0 &&
                hypotf(t->clip[0] - place->x, t->clip[2] - place->z) < reach && Add(&spots, t, &card, kind))
                taken = 6;
            const u32 stays = taken ? 0 : SDL_min(size, 3u);
            SDL_memmove(&snapshot->vertices[object->firstVertex + left], t, stays * sizeof(*t));
            left += stays;
            v += taken ? taken : stays;
        }
        object->vertexCount = left;
    }
    const u32 first = snapshot->vertexCount;
    Plant plant = { .snapshot = snapshot };
    for (u32 i = 0; i < spots.count; i++) {
        const Spot *spot = &spots.items[i];
        const bool read = plant.wood && plant.paint.texture == spot->paint.texture && plant.paint.palette == spot->paint.palette;
        plant.paint = spot->paint;
        SDL_memcpy(plant.foot, spot->foot, sizeof(plant.foot));
        plant.height = spot->height;
        plant.wide = spot->wide;
        plant.purpose = 200;
        plant.near = hypotf(spot->foot[0] - place->x, spot->foot[2] - place->z) < fine;
        if (!read) {
            SDL_free(plant.wood);
            SDL_free(plant.flower);
            plant.wood = plant.flower = NULL;
            if (!ReadColours(&plant))
                continue;
        }
        const u32 start = snapshot->vertexCount;
        kinds[spot->kind].make(&plant);
        PcBwSnapshot_AddTuft(snapshot, start, plant.foot);
    }
    SDL_free(plant.wood);
    SDL_free(plant.flower);
    SDL_free(spots.items);
    // Nothing else adds to the list meanwhile, so what was added is its end
    const u32 added = snapshot->vertexCount - first;
    PcBwObject *object = added ? PcBwSnapshot_AddObject(snapshot, PC_BW_TERRAIN, 0) : NULL;
    if (!object)
        return;
    object->firstVertex = first;
    object->vertexCount = added;
    object->flags = PC_BW_OBJECT_ADDED;
    SDL_Log("Battle world: %u plants stood up, %u triangles", (unsigned)spots.count, (unsigned)(added / 3));
}
