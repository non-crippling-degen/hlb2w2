// Lavender and dry bushes, and the flowers, tufts, stones and snow that lie about. The field draws a row of lavender as
// one leaning picture and a bush as a few that cross, which its high camera takes for plants; a battle's low camera
// sees the sheets. In a battle each plant has stalks, leaves and twigs of its own instead, about as big as its picture,
// in the colours of that picture at the same height. What a plant is like follows from where it stands, so it is always
// the same one. What lies on the ground as a picture seen from above is taken for what is drawn on it: each blossom
// gets a stalk and leaves under it, each clump of grass its blades, and each stone or patch of snow is raised under its
// own pixels. This comes after the place is found, and has no part in finding it: what goes from before a camera is
// still the pictures.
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
    // How much darker the next limb begins than it ends
    float shade;
    bool near;
    // Of one drawn from above: each part of its picture, and where that lies on the ground
    struct Part *parts;
    u32 partCount;
    PcBwCard card;
    // How much a blossom's head rises along x and along z
    float tilt[2];
} Plant;

static float Chance(Plant *plant, float from, float to) {
    return from + PcBwShape_Chance(plant->foot[0], plant->foot[2], plant->purpose++) * (to - from);
}

// A length of stalk, leaf or flower, thinner or wider toward its end. Each side has one colour, a texel of the picture
static void Limb(Plant *plant, const float a[3], const float b[3], float wideA, float wideB, u32 sides, bool flower) {
    float way[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, turn = Chance(plant, 0, 2 * SDL_PI_F);
    const float length = sqrtf(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]), flat = hypotf(way[0], way[2]);
    if (length < 0.01f)
        return;
    // Two ways across it
    const float one[3] = { flat > 0.01f ? -way[2] / flat : 1, 0, flat > 0.01f ? way[0] / flat : 0 };
    const float two[3] = { (way[1] * one[2] - way[2] * one[1]) / length, (way[2] * one[0] - way[0] * one[2]) / length,
                           (way[0] * one[1] - way[1] * one[0]) / length };
    // A picture without a flower's colours, as one in bud, is drawn in those it has
    flower = (flower && plant->flowerCount) || !plant->woodCount;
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
            face[corner].light = PcBwShape_Light(normal) * (corner == 1 || corner == 2 ? 1 : 1 - plant->shade);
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
            const float part = (whorl + 1.0f) / whorls, wide = 1.05f * sqrtf(1.12f - part);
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

// One thing in a picture from above: how many texels it has, where its middle is, how far it goes each way from there, and how far
// it does without a gap
enum { WAYS = 12 };
typedef struct Part {
    u32 count;
    float middle[2], reach[WAYS], solid[WAYS];
} Part;

// Something round under its own pixels: rings of its outline, each a share of its reach and so far over the foot. What is
// whole has none of the holes at its picture's rim. How much its sides differ in light is shade
static void Raise(Plant *plant, const Part *part, const float shares[][2], u32 rings, bool whole, float shade, float light) {
    PcBwCorner before[WAYS], now[WAYS];
    for (u32 ring = 0; ring < rings; ring++) {
        for (u32 way = 0; way < WAYS; way++) {
            const float angle = 2 * SDL_PI_F * way / WAYS, far = part->reach[way] * shares[ring][0];
            now[way].uv[0] = part->middle[0] + cosf(angle) * far;
            now[way].uv[1] = part->middle[1] + sinf(angle) * far;
            PcBwCard_At(&plant->card, now[way].uv[0], now[way].uv[1], now[way].at);
            now[way].uv[0] = part->middle[0] + cosf(angle) * (whole ? fminf(far, part->solid[way] * 0.85f) : far);
            now[way].uv[1] = part->middle[1] + sinf(angle) * (whole ? fminf(far, part->solid[way] * 0.85f) : far);
            now[way].at[1] = plant->foot[1] + shares[ring][1] + (now[way].at[0] - plant->foot[0]) * plant->tilt[0] +
                             (now[way].at[2] - plant->foot[2]) * plant->tilt[1];
        }
        for (u32 way = 0; ring && way < WAYS; way++) {
            const u32 next = (way + 1) % WAYS;
            PcBwCorner face[4] = { before[way], before[next], now[next], now[way] };
            const float *a = face[0].at, *b = face[1].at, *c = face[3].at;
            float normal[3];
            for (int i = 0; i < 3; i++) {
                const int j = (i + 1) % 3, k = (i + 2) % 3;
                normal[i] = (b[j] - a[j]) * (c[k] - a[k]) - (b[k] - a[k]) * (c[j] - a[j]);
            }
            const float length = sqrtf(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
            for (int i = 0; i < 3 && length > 0; i++)
                normal[i] /= normal[1] < 0 ? -length : length;
            for (int corner = 0; corner < 4; corner++)
                face[corner].light = (1 + (length > 0 ? PcBwShape_Light(normal) - 1 : 0) * shade) * light;
            // The last ring closes it, in a point
            PcBwShape_Face(plant->snapshot, &plant->paint, face, shares[ring][0] > 0 ? 4 : 3);
        }
        SDL_memcpy(before, now, sizeof(before));
    }
}

// How far a part goes from its middle, on average, in map units
static float Size(const Plant *plant, const Part *part) {
    float sum = 0;
    for (u32 way = 0; way < WAYS; way++)
        sum += part->reach[way] / WAYS;
    return sum * hypotf(plant->card.across[0], plant->card.across[2]);
}

static void Stone(Plant *plant, const Part *part) {
    const float high = SDL_min(Size(plant, part) * Chance(plant, 0.62f, 0.80f), 5.0f);
    Raise(plant, part, (const float[][2]){ { 1, -0.3f }, { 0.97f, high * 0.42f }, { 0.68f, high * 0.86f }, { 0, high } }, 4, true, 1, 1);
}

static void Snow(Plant *plant, const Part *part) {
    const float high = SDL_min(Size(plant, part) * 0.2f, 1.2f);
    // Out to where its picture has faded into the ground
    Raise(plant, part, (const float[][2]){ { 1.35f, 0 }, { 0.9f, high * 0.35f }, { 0.55f, high * 0.85f }, { 0, high } }, 4, false, 0.35f, 1);
}

// Blades out of one root, each bent over at its end
static void Blades(Plant *plant, u32 count, float length, float wide, float low) {
    const float turn = Chance(plant, 0, 2 * SDL_PI_F);
    for (u32 i = 0; i < count; i++) {
        const float yaw = turn + 2.39996f * i, out = sqrtf((i + 0.5f) / count), lean = low + out * Chance(plant, 0.35f, 0.65f);
        const float grown = length * (1.1f - 0.35f * out) * Chance(plant, 0.8f, 1.15f);
        float root[3], middle[3], tip[3];
        Along(plant->foot, yaw, SDL_PI_F / 2, out * length * 0.18f, root);
        Along(root, yaw, lean, grown * 0.55f, middle);
        Along(middle, yaw, lean + Chance(plant, 0.3f, 0.7f), grown * 0.45f, tip);
        // Dark at its root, or it could not be told from the ground, whose colours it has
        plant->shade = 0.4f;
        Limb(plant, root, middle, wide * 0.7f, wide, 3, false);
        plant->shade = 0;
        Limb(plant, middle, tip, wide, 0.05f, 3, false);
    }
}

static void Clump(Plant *plant, const Part *part) {
    const float size = Size(plant, part);
    plant->height = SDL_clamp(size * 1.15f, 3.0f, 8.0f);
    Blades(plant, plant->near ? 9 : 5, plant->height, plant->height * 0.085f, 0.05f);
}

static void Blossom(Plant *plant, const Part *part) {
    // Frosted, in winter, it has leaves only, and none of them green
    if (!plant->woodCount || !plant->flowerCount) {
        Clump(plant, part);
        return;
    }
    const float size = Size(plant, part), high = 1.6f + size * Chance(plant, 0.75f, 1.05f), sway = Chance(plant, 0, 2 * SDL_PI_F);
    plant->height = high;
    float head[3];
    Along(plant->foot, sway, 0.12f, high, head);
    Limb(plant, plant->foot, head, 0.22f + size * 0.03f, 0.2f + size * 0.02f, 3, false);
    Blades(plant, plant->near ? 5 : 3, size * 1.15f, 0.25f + size * 0.12f, 0.55f);
    // A cup of its own pixels, its heart raised, which nods to a side
    const float nods = Chance(plant, 0, 2 * SDL_PI_F);
    plant->tilt[0] = 0.38f * cosf(nods);
    plant->tilt[1] = 0.38f * sinf(nods);
    const float cup[][2] = { { 1.08f, high + size * 0.30f }, { 0.62f, high + size * 0.04f }, { 0.3f, high + size * 0.12f }, { 0, high + size * 0.2f } };
    Raise(plant, part, cup, SDL_arraysize(cup), false, 1, 1.04f);
    plant->tilt[0] = plant->tilt[1] = 0;
}

typedef enum {
    STANDING,
    // Drawn from above: what is one thing in the picture is all that is solid and hangs together, clumps that nearly touch, or
    // the blossoms alone
    PIECES,
    CLUMPS,
    BLOSSOMS,
} Drawn;
static const struct {
    // Its picture's name
    PcBwName name;
    Drawn drawn;
    void (*make)(Plant *plant);
    void (*lay)(Plant *plant, const Part *part);
} kinds[] = {
    { "54lav", STANDING, Lavender, NULL },     { "out57_kusa02", STANDING, DryBush, NULL }, { "ue_grass00", CLUMPS, NULL, Clump },
    { "ue_grass01", CLUMPS, NULL, Clump },     { "d0kusa01", CLUMPS, NULL, Clump },         { "out25_kusa02", CLUMPS, NULL, Clump },
    { "out25_kusa03", CLUMPS, NULL, Clump },   { "out26kusa", CLUMPS, NULL, Clump },        { "hana01.1", BLOSSOMS, NULL, Blossom },
    { "hana01", BLOSSOMS, NULL, Blossom },     { "kisetu_hana", BLOSSOMS, NULL, Blossom },  { "out25_hana01", BLOSSOMS, NULL, Blossom },
    { "out37_hana01", BLOSSOMS, NULL, Blossom }, { "michi_isi", PIECES, NULL, Stone },      { "d0yuka_op1", PIECES, NULL, Stone },
    { "d0yuka_op2", PIECES, NULL, Stone },     { "d29_yukaop1", PIECES, NULL, Stone },      { "d29_gake3", PIECES, NULL, Stone },
    { "d29_gake3b", PIECES, NULL, Stone },     { "kisetu_yuki", PIECES, NULL, Snow },
};

// Whether a picture is of the kind whose colours can be read here
static bool Readable(u32 texture) {
    const u32 format = (texture >> 26) & 7;
    return ((format >= 1 && format <= 4) || format == 6) && PcBwTexels_Width(texture) <= 256 && PcBwTexels_Height(texture) <= 256;
}

// Finds the things in a picture drawn from above, by which of its texels hang together
static void ReadParts(Plant *plant, Drawn drawn) {
    const u32 texture = plant->paint.texture & ~0xf0000u;
    const int width = PcBwTexels_Width(texture), height = PcBwTexels_Height(texture), gap = drawn == CLUMPS ? 4 : 1;
    // 1 for what counts, 2 once it is part of something
    u8 *marks = SDL_calloc((size_t)width * height, 1);
    int *found = SDL_malloc((size_t)width * height * sizeof(*found));
    for (u32 pass = 0; marks && pass < (drawn == BLOSSOMS ? 1u : 2u); pass++) {
        // A picture without blossoms, as in winter, has its leaves
        const bool flower = drawn == BLOSSOMS ? plant->flowerCount > 0 : pass;
        for (u32 i = 0; i < (flower ? plant->flowerCount : plant->woodCount); i++) {
            const u8 *texel = (flower ? plant->flower : plant->wood)[i];
            marks[texel[1] * width + texel[0]] = 1;
        }
    }
    plant->partCount = 0;
    for (int from = 0; marks && found && from < width * height; from++) {
        if (marks[from] != 1)
            continue;
        int count = 1;
        found[0] = from;
        marks[from] = 2;
        Part part = { 0 };
        for (int at = 0; at < count; at++) {
            const int x = found[at] % width, y = found[at] / width;
            part.middle[0] += x + 0.5f;
            part.middle[1] += y + 0.5f;
            for (int v = SDL_max(y - gap, 0); v <= SDL_min(y + gap, height - 1); v++)
                for (int u = SDL_max(x - gap, 0); u <= SDL_min(x + gap, width - 1); u++)
                    // A blossom's petals touch by their sides
                    if (marks[v * width + u] == 1 && (drawn != BLOSSOMS || u == x || v == y)) {
                        marks[v * width + u] = 2;
                        found[count++] = v * width + u;
                    }
        }
        // A petal or a crumb by itself
        if (count < 5)
            continue;
        part.count = (u32)count;
        part.middle[0] /= count;
        part.middle[1] /= count;
        for (int way = 0; way < WAYS; way++) {
            const float angle = 2 * SDL_PI_F * way / WAYS, to[2] = { cosf(angle), sinf(angle) };
            part.reach[way] = 0.5f;
            for (int at = 0; at < count; at++) {
                const float x = found[at] % width + 0.5f - part.middle[0], y = found[at] / width + 0.5f - part.middle[1];
                const float along = x * to[0] + y * to[1], aside = fabsf(x * to[1] - y * to[0]);
                if (aside <= along * 0.27f + 0.5f)
                    part.reach[way] = fmaxf(part.reach[way], along + 0.5f);
            }
            // What is part of this one is marked, and nothing clear is
            for (float far = 0.25f; far < part.reach[way]; far += 0.25f) {
                const int x = (int)floorf(part.middle[0] + to[0] * far), y = (int)floorf(part.middle[1] + to[1] * far);
                if (x < 0 || y < 0 || x >= width || y >= height || !marks[y * width + x])
                    break;
                part.solid[way] = far;
            }
        }
        Part *grown = SDL_realloc(plant->parts, (plant->partCount + 1) * sizeof(*grown));
        if (!grown)
            break;
        plant->parts = grown;
        plant->parts[plant->partCount++] = part;
    }
    SDL_free(marks);
    SDL_free(found);
}

// Makes what is drawn on one lying picture, over each of its repeats
static void Lie(Plant *plant, const PcBwPlacement *place, void (*make)(Plant *plant, const Part *part)) {
    const u32 texture = plant->paint.texture;
    const int size[2] = { PcBwTexels_Width(texture), PcBwTexels_Height(texture) };
    const PcBwCard *card = &plant->card;
    int from[2], to[2];
    for (int i = 0; i < 2; i++) {
        from[i] = (int)floorf(card->from[i] / size[i] + 0.01f);
        to[i] = SDL_min((int)ceilf(card->to[i] / size[i] - 0.01f), from[i] + 32);
        // One that is not repeated is drawn once
        if (!(texture & 1u << (16 + i))) {
            from[i] = 0;
            to[i] = 1;
        }
    }
    for (int cell = 0; cell < (to[0] - from[0]) * (to[1] - from[1]); cell++) {
        const int at[2] = { from[0] + cell % (to[0] - from[0]), from[1] + cell / (to[0] - from[0]) };
        for (u32 i = 0; i < plant->partCount; i++) {
            Part part = plant->parts[i];
            bool within = true;
            for (int axis = 0; axis < 2; axis++) {
                // Every other one may be turned about
                if (texture & 1u << (18 + axis) && at[axis] & 1) {
                    part.middle[axis] = size[axis] - part.middle[axis];
                    const Part before = part;
                    for (int way = 0; way < WAYS; way++) {
                        const int turned = axis ? (WAYS - way) % WAYS : (WAYS + WAYS / 2 - way) % WAYS;
                        part.reach[way] = before.reach[turned];
                        part.solid[way] = before.solid[turned];
                    }
                }
                part.middle[axis] += (float)(at[axis] * size[axis]);
                within = within && part.middle[axis] > card->from[axis] && part.middle[axis] < card->to[axis];
            }
            if (!within)
                continue;
            PcBwCard_At(card, part.middle[0], part.middle[1], plant->foot);
            plant->purpose = 200;
            plant->near = hypotf(plant->foot[0] - place->x, plant->foot[2] - place->z) < fine;
            if (PcBwStairs_Cover(plant->snapshot, plant->foot[0], plant->foot[2]))
                continue;
            const u32 start = plant->snapshot->vertexCount;
            make(plant, &part);
            PcBwSnapshot_AddTuft(plant->snapshot, start, plant->foot);
        }
    }
}

// Sorts the picture's solid texels into flower, which has less green than blue, and the rest. From above, a flower is
// whatever is not green, or grey with frost
static bool ReadColours(Plant *plant, bool above) {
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
        const u32 red = colour & 31, green = colour >> 5 & 31, blue = colour >> 10 & 31;
        const bool flower = above ? green <= red || green + 1 < blue : blue > green;
        u8 *texel = flower ? plant->flower[plant->flowerCount++] : plant->wood[plant->woodCount++];
        texel[0] = (u8)x;
        texel[1] = (u8)y;
    }
    return plant->woodCount || (above && plant->flowerCount);
}

typedef struct {
    PcGxVertex paint;
    float foot[3], height, wide;
    u32 kind;
    PcBwCard card;
} Spot;
typedef struct {
    Spot *items;
    u32 count, room;
} Spots;

static bool Keep(Spots *spots, const Spot *spot) {
    if (spots->count == spots->room) {
        const u32 room = spots->room ? spots->room * 2 : 64;
        Spot *grown = SDL_realloc(spots->items, room * sizeof(*grown));
        if (!grown)
            return false;
        spots->items = grown;
        spots->room = room;
    }
    spots->items[spots->count++] = *spot;
    return true;
}

// Every repeat of the picture is a plant; pictures that cross are one. False where there is no memory for it
static bool Add(Spots *spots, const PcGxVertex *paint, const PcBwCard *card, u32 kind) {
    const float width = (float)PcBwTexels_Width(paint->texture);
    // One from above is seen to whole (Lie)
    const bool above = kinds[kind].drawn != STANDING;
    const u32 repeats = above ? 1 : SDL_max((u32)((card->to[0] - card->from[0]) / width + 0.5f), 1u);
    for (u32 i = 0; i < repeats; i++) {
        const float u = card->from[0] + (card->to[0] - card->from[0]) * (i + 0.5f) / repeats;
        float top[3], low[3];
        PcBwCard_At(card, u, card->from[1], top);
        PcBwCard_At(card, u, card->to[1], low);
        const Spot spot = { *paint, { (top[0] + low[0]) / 2, low[1], (top[2] + low[2]) / 2 }, top[1] - low[1],
                            hypotf(card->across[0], card->across[2]) * width, kind, *card };
        bool known = false;
        for (u32 other = 0; !above && other < spots->count && !known; other++) {
            Spot *there = &spots->items[other];
            known = there->kind == kind && fabsf(there->foot[1] - spot.foot[1]) < 4 &&
                    hypotf(there->foot[0] - spot.foot[0], there->foot[2] - spot.foot[2]) < spot.wide * 0.35f;
            // An upright one says best where the plant is
            if (known && hypotf(top[0] - low[0], top[2] - low[2]) < 1)
                *there = spot;
        }
        if (known)
            continue;
        if (!Keep(spots, &spot))
            return false;
    }
    return true;
}

static bool Level(const PcGxVertex t[3]) {
    return fmaxf(fabsf(t[0].clip[1] - t[1].clip[1]), fabsf(t[0].clip[1] - t[2].clip[1])) < 0.5f;
}

// The kind of each of the map's textures, SDL_arraysize(kinds) for none; false where no texture is of any
static bool ReadKinds(const PcBwSnapshot *snapshot, u8 *of) {
    bool any = false;
    for (u32 i = 0; i < snapshot->textureNameCount; i++) {
        const char *name = snapshot->textureNames[i].name;
        of[i] = 0;
        while (of[i] < SDL_arraysize(kinds) && (*kinds[of[i]].name != *name || SDL_strcmp(kinds[of[i]].name, name)))
            of[i]++;
        any |= of[i] < SDL_arraysize(kinds);
    }
    return any;
}

static u32 KindOf(const PcBwSnapshot *snapshot, const u8 *of, u32 texture) {
    for (u32 i = 0; i < snapshot->textureNameCount; i++)
        if (snapshot->textureNames[i].texture == (texture & PC_BW_TEXTURE_BITS))
            return of[i];
    return SDL_arraysize(kinds);
}

void PcBwPlants_Stand(PcBwSnapshot *snapshot, const PcBwPlacement *place) {
    Spots spots = { 0 };
    u8 of[PC_BW_TEXTURE_NAMES];
    // Most maps have none
    if (!ReadKinds(snapshot, of))
        return;
    u32 texture = 0, kind = KindOf(snapshot, of, texture);
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        PcBwObject *object = &snapshot->objects[i];
        u32 left = 0;
        // A tree is all leaves
        if (object->flags & (PC_BW_OBJECT_HIDDEN | PC_BW_OBJECT_TREE))
            continue;
        for (u32 v = 0; v < object->vertexCount;) {
            PcGxVertex *t = &snapshot->vertices[object->firstVertex + v];
            const u32 size = SDL_min(object->vertexCount - v, 6u);
            u32 taken = 0;
            if (t->texture != texture) {
                texture = t->texture;
                kind = KindOf(snapshot, of, texture);
            }
            PcBwCard card;
            // A picture is two triangles, whose first has three of its corners
            if (kind < SDL_arraysize(kinds) && size == 6 && t[3].texture == t->texture && Readable(t->texture) && PcBwCard_Read(t, &card) &&
                (kinds[kind].drawn == STANDING ? card.down[1] < 0 : Level(t)) &&
                hypotf(t->clip[0] - place->x, t->clip[2] - place->z) < reach && Add(&spots, t, &card, kind))
                taken = 6;
            const u32 stays = taken ? 0 : SDL_min(size, 3u);
            if (left != v)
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
        const Drawn drawn = kinds[spot->kind].drawn;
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
            plant.partCount = 0;
            if (!ReadColours(&plant, drawn != STANDING))
                continue;
            if (drawn != STANDING)
                ReadParts(&plant, drawn);
        }
        plant.card = spot->card;
        if (drawn != STANDING) {
            Lie(&plant, place, kinds[spot->kind].lay);
            continue;
        }
        const u32 start = snapshot->vertexCount;
        kinds[spot->kind].make(&plant);
        PcBwSnapshot_AddTuft(snapshot, start, plant.foot);
    }
    SDL_free(plant.wood);
    SDL_free(plant.flower);
    SDL_free(plant.parts);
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
