// Things the field draws as pictures or as shells, made whole for a battle's low camera. What a thing is, is known by
// its name in the game's files: a building's model, or, for what is built into a block's mesh and has no model, its
// texture. assets/battle_world/repairs.tsv says which name becomes what; a name it does not have stays as it is. The
// colours and the outline are read from the thing's own picture when the battle begins.
#include "shapes.h"
#include <SDL3/SDL.h>
#include <math.h>

// Past this many map units from the encounter, trees and fences stay pictures
static const float reach = 20 * PC_BW_TILE;
// How far over the ground the field may draw what lies or stands on it
enum { LIFT = 7 };
// And how far where no row says that a thing stands
static const float LOOSE = 5;

static bool IsMesh(const PcBwObject *object) {
    return object->kind == PC_BW_TERRAIN || object->model >= PC_BW_PIECE;
}

static bool IsTexture(const PcBwSnapshot *snapshot, const PcGxVertex *vertex, const char *name) {
    return *name && !SDL_strcmp(PcBwSnapshot_TextureName(snapshot, vertex->texture), name);
}

static bool SeeThrough(const PcBwSnapshot *snapshot, const PcGxVertex *vertex) {
    const u32 format = (vertex->texture >> 26) & 7;
    if (vertex->color[3] < 1 || format == 1 || format == 6)
        return true;
    if (format < 2 || format > 4 || !(vertex->texture & 1u << 29))
        return false;
    for (u32 i = 0; i < snapshot->textureNameCount; i++)
        if (snapshot->textureNames[i].texture == (vertex->texture & PC_BW_TEXTURE_BITS))
            return !snapshot->textureNames[i].whole;
    return true;
}

// Ground is often drawn with a picture that may have holes and has none
static void FindWhole(PcBwSnapshot *snapshot) {
    for (u32 i = 0; i < snapshot->textureNameCount; i++) {
        PcBwTextureName *entry = &snapshot->textureNames[i];
        const u32 format = (entry->texture >> 26) & 7;
        entry->whole = format >= 2 && format <= 4;
        for (int y = 0; y < PcBwTexels_Height(entry->texture) && entry->whole; y++)
            for (int x = 0; x < PcBwTexels_Width(entry->texture) && entry->whole; x++)
                entry->whole = PcBwTexels_Alpha(snapshot, entry->texture, x, y) != 0;
    }
}

static float Low(const PcGxVertex t[3]) {
    return fminf(t[0].clip[1], fminf(t[1].clip[1], t[2].clip[1]));
}

static float High(const PcGxVertex t[3]) {
    return fmaxf(t[0].clip[1], fmaxf(t[1].clip[1], t[2].clip[1]));
}

// How far under a point the ground, or anything at all, is, up to most; -1 where there is none so near
static float DropOnto(const PcBwSnapshot *snapshot, const float at[3], float most, bool anything) {
    float drop = most;
    bool found = false;
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        if (anything ? object->flags & PC_BW_OBJECT_HIDDEN : object->kind != PC_BW_TERRAIN)
            continue;
        if (at[0] < object->min[0] || at[0] > object->max[0] || at[2] < object->min[2] || at[2] > object->max[2])
            continue;
        for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3) {
            const PcGxVertex *t = &snapshot->vertices[v];
            const float *a = t[0].clip, *b = t[1].clip, *c = t[2].clip;
            const float bx = b[0] - a[0], bz = b[2] - a[2], cx = c[0] - a[0], cz = c[2] - a[2], px = at[0] - a[0], pz = at[2] - a[2];
            const float area = bx * cz - cx * bz, u = px * cz - cx * pz, w = bx * pz - px * bz;
            if (area > 0 ? u < 0 || w < 0 || u + w > area : u > 0 || w > 0 || u + w < area)
                continue;
            if (fabsf(area) < 1e-3f || SeeThrough(snapshot, t))
                continue;
            const float under = at[1] - (a[1] + (b[1] - a[1]) * u / area + (c[1] - a[1]) * w / area);
            if (under > -0.01f && under < drop) {
                drop = under;
                found = true;
            }
        }
    }
    return found ? fmaxf(drop, 0) : -1;
}

static float Drop(const PcBwSnapshot *snapshot, const float at[3], float most) {
    return DropOnto(snapshot, at, most, false);
}

void PcBwRebuild_Settle(const PcBwSnapshot *snapshot, const PcBwLayout *layout, PcBwPlacement *place) {
    // A mat a little over the feet is what they stand on
    const float over = 1;
    float sinks[2] = { LIFT, LIFT };
    bool known[2] = { false, false };
    for (u32 slot = 0; slot < layout->slotCount; slot++) {
        const bool foe = slot >= layout->ownCount;
        float at[3];
        PcBwPlace_ToMap(layout, place, layout->slots[slot], at);
        at[1] = place->ground + (foe ? place->foeLift / layout->scale : 0) + over;
        const float drop = DropOnto(snapshot, at, LIFT + over, true);
        if (drop >= 0) {
            sinks[foe] = fminf(sinks[foe], fmaxf(drop - over, 0));
            known[foe] = true;
        }
    }
    const float own = known[0] ? sinks[0] : 0, foes = known[1] ? sinks[1] : 0;
    place->ground -= own;
    place->foeLift += (own - foes) * layout->scale;
}

static void Bound(const PcBwSnapshot *snapshot, PcBwObject *object) {
    for (int axis = 0; axis < 3; axis++) {
        object->min[axis] = 1e30f;
        object->max[axis] = -1e30f;
        for (u32 v = object->firstVertex; v < object->firstVertex + object->vertexCount; v++) {
            object->min[axis] = fminf(object->min[axis], snapshot->vertices[v].clip[axis]);
            object->max[axis] = fmaxf(object->max[axis], snapshot->vertices[v].clip[axis]);
        }
    }
}

// What was added to the list since first becomes an object
static void Keep(PcBwSnapshot *snapshot, u32 first, const char *name) {
    PcBwObject *object = snapshot->vertexCount > first
                             ? PcBwSnapshot_AddObject(snapshot, PC_BW_BUILDING, PC_BW_PIECE + snapshot->objectCount)
                             : NULL;
    if (!object)
        return;
    object->firstVertex = first;
    object->vertexCount = snapshot->vertexCount - first;
    object->flags = PC_BW_OBJECT_ADDED;
    SDL_strlcpy(object->name, name, sizeof(object->name));
    Bound(snapshot, object);
}

static float Away(const PcBwSnapshot *snapshot, float x, float z) {
    return hypotf(x - snapshot->encounter.player[0], z - snapshot->encounter.player[2]);
}

// Takes the triangles of a mesh that have one of the textures out of it, into a list of their own
typedef struct {
    PcGxVertex *vertices;
    u32 count;
} Taken;
static Taken TakeOut(PcBwSnapshot *snapshot, const PcBwRule *rule) {
    Taken taken = { NULL, 0 };
    // Every block of the map has its own copy of a texture
    u32 words[64], wordCount = 0;
    for (u32 i = 0; i < snapshot->textureNameCount; i++) {
        const char *name = snapshot->textureNames[i].name;
        bool wanted = !SDL_strcmp(name, rule->name);
        for (u32 with = 0; with < PC_BW_RULE_NAMES; with++)
            wanted |= *rule->with[with] && !SDL_strcmp(name, rule->with[with]);
        if (wanted && wordCount < SDL_arraysize(words))
            words[wordCount++] = snapshot->textureNames[i].texture;
    }
    if (!wordCount)
        return taken;
    taken.vertices = SDL_malloc(snapshot->vertexCount * sizeof(*taken.vertices));
    for (u32 i = 0; taken.vertices && i < snapshot->objectCount; i++) {
        PcBwObject *object = &snapshot->objects[i];
        if (!IsMesh(object) || (object->flags & PC_BW_OBJECT_ADDED))
            continue;
        u32 left = 0;
        for (u32 v = 0; v + 2 < object->vertexCount; v += 3) {
            PcGxVertex *triangle = &snapshot->vertices[object->firstVertex + v];
            bool goes = false;
            for (u32 word = 0; word < wordCount && !goes; word++)
                goes = (triangle->texture & PC_BW_TEXTURE_BITS) == words[word];
            if (goes) {
                SDL_memcpy(taken.vertices + taken.count, triangle, 3 * sizeof(*triangle));
                taken.count += 3;
            } else {
                SDL_memmove(&snapshot->vertices[object->firstVertex + left], triangle, 3 * sizeof(*triangle));
                left += 3;
            }
        }
        if (left != object->vertexCount) {
            object->vertexCount = left;
            Bound(snapshot, object);
        }
    }
    return taken;
}

// Puts triangles back that no body could be made of
static void PutBack(PcBwSnapshot *snapshot, const PcGxVertex *vertices, u32 count, const char *name) {
    u32 first = snapshot->vertexCount;
    if (PcBwSnapshot_AddVertices(snapshot, vertices, count))
        Keep(snapshot, first, name);
}

// A tree's outline, read from its picture: how far it reaches from its trunk in each row, and how far without a gap
enum { ROWS = 256 };
typedef struct {
    float axis, reach[ROWS], solid[ROWS];
    int top, bottom;
} Outline;
static bool ReadOutline(const PcBwSnapshot *snapshot, u32 texture, Outline *outline) {
    const int width = PcBwTexels_Width(texture), height = SDL_min(PcBwTexels_Height(texture), ROWS);
    const u32 plain = texture & ~0xf0000u;
    int first[ROWS], last[ROWS];
    outline->top = height;
    outline->bottom = -1;
    for (int y = 0; y < height; y++) {
        first[y] = width;
        last[y] = -1;
        for (int x = 0; x < width; x++)
            if (PcBwTexels_Alpha(snapshot, plain, x, y) >= 128) {
                first[y] = SDL_min(first[y], x);
                last[y] = x;
            }
        if (last[y] >= 0) {
            outline->top = SDL_min(outline->top, y);
            outline->bottom = y;
        }
    }
    if (outline->bottom <= outline->top)
        return false;
    // Half a tree, which the texture turns over: its trunk is cut by the picture's side
    outline->axis = (texture & 1u << 18) && last[outline->bottom] == width - 1 ? (float)width
                    : (texture & 1u << 18) && first[outline->bottom] == 0      ? 0
                                                                               : width / 2.0f;
    for (int y = outline->top; y <= outline->bottom; y++)
        outline->reach[y] = last[y] < 0 ? 0 : fmaxf(outline->axis - first[y], last[y] + 1 - outline->axis);
    // Tips of boughs can lie apart from the rest of their row. In half a tree the trunk lies there too, not the leaves.
    for (int y = outline->top; y <= outline->bottom; y++) {
        int left = width / 2, right = left;
        while (left > 0 && PcBwTexels_Alpha(snapshot, plain, left - 1, y) >= 128)
            left--;
        while (right < width && PcBwTexels_Alpha(snapshot, plain, right, y) >= 128)
            right++;
        outline->solid[y] = outline->axis == width / 2.0f ? (float)SDL_min(width / 2 - left, right - width / 2) : outline->reach[y];
    }
    return true;
}

// What a tree is made from, kept for when the battle has its place
typedef struct PcBwStandingTree {
    u32 model;
    PcGxVertex paint;
    const PcBwRule *rule;
    float foot[3], across, down;
    bool half;
} StandingTree;

static bool Grow(PcBwSnapshot *snapshot, const StandingTree *from, const Outline *outline, u32 leaves) {
    const PcBwTree tree = { { from->foot[0], from->foot[1], from->foot[2] }, from->across, from->down, outline->reach, outline->solid,
                            outline->bottom, outline->axis, &from->rule->tiers, from->half, leaves };
    return PcBwShape_Tree(snapshot, &from->paint, &tree);
}

static void Remember(PcBwSnapshot *snapshot, const StandingTree *tree) {
    if (snapshot->treeCount == snapshot->treeCapacity) {
        const u32 room = snapshot->treeCapacity ? snapshot->treeCapacity * 2 : 256;
        StandingTree *grown = SDL_realloc(snapshot->trees, room * sizeof(*grown));
        if (!grown)
            return;
        snapshot->trees = grown;
        snapshot->treeCapacity = room;
    }
    snapshot->trees[snapshot->treeCount++] = *tree;
}

void PcBwRebuild_Dress(PcBwSnapshot *snapshot) {
    Outline outline;
    u32 read = 0, leaves = 0, object = 0;
    for (u32 i = 0; i < snapshot->treeCount; i++) {
        const StandingTree *tree = &snapshot->trees[i];
        // Both lists are in the order the trees were made in. A piece cut from a block can have a tree's number
        while (object < snapshot->objectCount &&
               (snapshot->objects[object].model != tree->model || !(snapshot->objects[object].flags & PC_BW_OBJECT_ADDED)))
            object++;
        if (object == snapshot->objectCount)
            return;
        if (snapshot->objects[object].flags & PC_BW_OBJECT_HIDDEN)
            continue;
        if (tree->paint.texture != read) {
            read = 0;
            if (!ReadOutline(snapshot, tree->paint.texture, &outline))
                continue;
            read = tree->paint.texture;
            leaves = PcBwShape_Leaves(snapshot, read, outline.axis, &tree->rule->tiers);
        }
        const u32 first = snapshot->vertexCount;
        if (leaves && Grow(snapshot, tree, &outline, leaves)) {
            snapshot->objects[object].firstVertex = first;
            snapshot->objects[object].vertexCount = snapshot->vertexCount - first;
            Bound(snapshot, &snapshot->objects[object]);
        }
    }
}

// Rows of trees are drawn as long pictures that cross, with a flat ring of leaves at two heights: a tree stands in
// every repeat of the picture, and each becomes a body of its own (trees.c).
static void Trees(PcBwSnapshot *snapshot, const PcBwRule *rule, const Taken *taken) {
    typedef struct {
        float at[3];
    } Spot;
    Spot *spots = NULL;
    u32 spotCount = 0, spotRoom = 0;
    Outline outline;
    u32 read = 0;
    for (u32 v = 0; v + 2 < taken->count; v += 3) {
        const PcGxVertex *paint = &taken->vertices[v];
        PcBwCard card;
        if (!IsTexture(snapshot, paint, rule->name) || !PcBwCard_Read(paint, &card))
            continue;
        if (!read) {
            if (!rule->tiers.count || !ReadOutline(snapshot, paint->texture, &outline) || rule->tiers.lip[rule->tiers.count - 1] >= outline.bottom - 1)
                break;
            read = paint->texture;
        }
        const float width = (float)PcBwTexels_Width(read), period = outline.axis == width / 2 ? width : 2 * width;
        const float tall = outline.bottom + 1 - card.from[1], unit = -card.down[1];
        // Lying down, it is no tree
        if (unit * tall <= 0.2f)
            continue;
        const float across = sqrtf(card.across[0] * card.across[0] + card.across[1] * card.across[1] + card.across[2] * card.across[2]);
        for (float k = ceilf((card.from[0] - outline.axis) / period); outline.axis + k * period <= card.to[0]; k++) {
            float u = outline.axis + k * period;
            Spot spot;
            PcBwCard_At(&card, u, (float)(outline.bottom + 1), spot.at);
            bool known = false;
            for (u32 i = 0; i < spotCount && !known; i++)
                known = hypotf(spots[i].at[0] - spot.at[0], spots[i].at[2] - spot.at[2]) < 0.3f * period * across &&
                        fabsf(spots[i].at[1] - spot.at[1]) < 20 * unit;
            // The end of a row, where the next one's trunk begins
            if (known || u - card.from[0] < 0.2f * width || card.to[0] - u < 0.2f * width)
                continue;
            if (spotCount == spotRoom) {
                Spot *grown = SDL_realloc(spots, (spotRoom ? spotRoom * 2 : 256) * sizeof(*spots));
                if (!grown)
                    break;
                spots = grown;
                spotRoom = spotRoom ? spotRoom * 2 : 256;
            }
            spots[spotCount++] = spot;
            const float drop = Drop(snapshot, spot.at, LIFT);
            spot.at[1] -= fmaxf(drop, 0);
            const float away = Away(snapshot, spot.at[0], spot.at[2]);
            if (away > reach) {
                // One picture, turned to where the battle is
                const float side[2] = { (spot.at[2] - snapshot->encounter.player[2]) / away, (snapshot->encounter.player[0] - spot.at[0]) / away };
                PcBwCard flat = { .across = { side[0] * across, 0, side[1] * across }, .down = { 0, -unit, 0 },
                                  .from = { outline.axis - width / 2, 0 }, .to = { outline.axis + width / 2, outline.bottom + 1 } };
                if (period > width) {
                    flat.from[0] = outline.axis - width;
                    flat.to[0] = outline.axis + width;
                }
                for (int i = 0; i < 3; i++)
                    flat.origin[i] = spot.at[i] - flat.across[i] * outline.axis - flat.down[i] * (outline.bottom + 1);
                u32 first = snapshot->vertexCount;
                if (PcBwShape_Flat(snapshot, paint, &flat))
                    Keep(snapshot, first, rule->name);
                continue;
            }
            // No two trees are of quite one size
            const float size = 0.94f + 0.12f * PcBwShape_Chance(spot.at[0], spot.at[2], 9);
            const StandingTree tree = { PC_BW_PIECE + snapshot->objectCount, *paint, rule, { spot.at[0], spot.at[1], spot.at[2] }, across * size,
                                        unit * size, period > width };
            u32 first = snapshot->vertexCount;
            if (Grow(snapshot, &tree, &outline, 0))
                Keep(snapshot, first, rule->name);
            if (snapshot->vertexCount > first) {
                snapshot->objects[snapshot->objectCount - 1].flags |= PC_BW_OBJECT_TREE;
                Remember(snapshot, &tree);
            }
        }
    }
    SDL_free(spots);
}

static bool SameCard(const PcBwCard *a, const PcBwCard *b) {
    float corner[2][3];
    if (fabsf(a->from[0] - b->from[0]) + fabsf(a->from[1] - b->from[1]) + fabsf(a->to[0] - b->to[0]) + fabsf(a->to[1] - b->to[1]) > 0.5f)
        return false;
    for (int end = 0; end < 2; end++) {
        PcBwCard_At(a, end ? a->to[0] : a->from[0], end ? a->to[1] : a->from[1], corner[0]);
        PcBwCard_At(b, end ? b->to[0] : b->from[0], end ? b->to[1] : b->from[1], corner[1]);
        if (fabsf(corner[0][0] - corner[1][0]) + fabsf(corner[0][1] - corner[1][1]) + fabsf(corner[0][2] - corner[1][2]) > 0.5f)
            return false;
    }
    return true;
}

// A dome with the picture of a rock round it: its top in the middle, and its lower edge along the ground. The picture
// ends in a rim of so many texels that is not rock: its shadow, or, where it stands in the sea, surf and the water under
// it. The surf goes round the dome's foot as a line.
static bool Boulder(PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwCard *card, int rim, bool surf) {
    enum { DOME = 6 };
    static const float rise[DOME] = { 0.98f, 0.90f, 0.72f, 0.48f, 0.22f, 0 };
    Outline outline;
    if (!ReadOutline(snapshot, paint->texture, &outline))
        return false;
    float widest = 0;
    for (int y = outline.top; y <= outline.bottom; y++)
        widest = fmaxf(widest, outline.reach[y]);
    PcBwTurned rock = { .sides = 12, .axis = outline.axis };
    PcBwCard_At(card, outline.axis, (outline.top + outline.bottom + 1) / 2.0f, rock.foot);
    float low[3];
    PcBwCard_At(card, card->from[0], card->to[1], low);
    rock.foot[1] = low[1];
    rock.foot[1] -= fmaxf(Drop(snapshot, rock.foot, LIFT), 0);
    const float unit = sqrtf(card->across[0] * card->across[0] + card->across[1] * card->across[1] + card->across[2] * card->across[2]);
    PcBwRing rings[DOME + 3];
    const int foot = SDL_max(outline.bottom - rim, outline.top + 1);
    for (int i = 0; i < DOME; i++) {
        const float row = foot - rise[i] * (foot - outline.top) * 0.75f;
        // The rim follows the outline, so the rock reaches as far as the outline does that much lower
        const float reach = outline.reach[SDL_min((int)row + rim, outline.bottom)];
        rings[i] = (PcBwRing){ rise[i] * widest * unit * 0.8f, SDL_sqrtf(1 - rise[i] * rise[i]) * widest * unit, row + 0.5f,
                               fmaxf(reach * 0.88f * SDL_sqrtf(1 - rise[i] * rise[i]), 0.3f), i ? 0.10f : 0 };
    }
    u32 count = DOME;
    if (surf) {
        // Even, or the rings' own strays would be more than the line's height
        rings[DOME - 1].y = 1.5f * unit;
        rings[DOME - 1].ragged = 0;
        // The surf climbs at the picture's sides: near the foot only its middle is rock
        rings[DOME - 1].reach *= 0.3f;
        rings[DOME - 2].reach *= 0.6f;
        for (int i = 0; i < 2; i++, count++) {
            rings[count] = rings[DOME - 1];
            rings[count].v = foot + 2.5f;
            rings[count].reach = 0.3f;
        }
        rings[count - 1].y = 0;
    }
    rings[count] = rings[count - 1];
    // Water lets through what is under it
    rings[count].y = surf ? -0.4f : -2;
    rock.ringCount = count + 1;
    rock.rings = rings;
    return PcBwShape_Turned(snapshot, paint, &rock);
}

// Reads the picture at a place in the list, which is drawn as two triangles; false for one alone
static bool ReadCard(const PcBwSnapshot *snapshot, const PcBwRule *rule, const Taken *taken, u32 v, PcBwCard *card) {
    PcBwCard other;
    const PcGxVertex *t = &taken->vertices[v];
    // A model's picture can be one that changes (the surf round a rock), which is not in the list of names every time
    return v + 5 < taken->count && (!rule->texture || IsTexture(snapshot, t, rule->name)) && t[3].texture == t->texture && PcBwCard_Read(t, card) &&
           PcBwCard_Read(t + 3, &other) && SameCard(card, &other);
}

static float Length(const float way[3]) {
    return SDL_sqrtf(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
}

// How much a way in map space goes up: 1 upright, 0 level
static float Upward(const float way[3]) {
    return fabsf(way[1]) / fmaxf(SDL_sqrtf(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]), 1e-6f);
}

static float Top(const PcBwCard *card) {
    float corner[2][3];
    PcBwCard_At(card, card->from[0], card->from[1], corner[0]);
    PcBwCard_At(card, card->to[0], card->to[1], corner[1]);
    return fmaxf(corner[0][1], corner[1][1]);
}

// Long pictures are cut into pieces, so that what stands before a camera is left out without the rest of its row. A
// fence's piece is one thing with what lies along it, its rail and shadow as they are seen from above, and with the posts that
// are pictures of their own.
typedef struct {
    PcBwCard card;
    PcGxVertex paint;
    float middle[3];
    // Its two ends in plan
    float ends[2][3];
    bool stands, post;
    // One side of a post that is drawn round a corner, on a picture for each side; inside: where that picture
    // was, which has the post's inner side
    bool corner;
    PcBwCard inside;
    // The piece it goes with, or -1, and how far it was moved for that
    int with;
    float slid[3];
    PcBwFence fence;
} Piece;

// A triangle of a row that is no rectangle's half, as where a rail's top is mitred at a corner, cut across every tile
// along it. Each part goes with the standing piece it lies over, for that one to be left out whole
typedef struct {
    PcGxVertex corners[3];
    int piece;
} Loose;
typedef struct {
    Loose *items;
    u32 count, room;
} LooseList;

static bool AddLoose(LooseList *list, const PcGxVertex t[3]) {
    const float x[2] = { fminf(t[0].clip[0], fminf(t[1].clip[0], t[2].clip[0])), fmaxf(t[0].clip[0], fmaxf(t[1].clip[0], t[2].clip[0])) };
    const float z[2] = { fminf(t[0].clip[2], fminf(t[1].clip[2], t[2].clip[2])), fmaxf(t[0].clip[2], fmaxf(t[1].clip[2], t[2].clip[2])) };
    const int axis = x[1] - x[0] > z[1] - z[0] ? 0 : 2;
    const float *range = axis ? z : x;
    const u32 cuts = SDL_max((u32)((range[1] - range[0]) / PC_BW_TILE + 0.5f), 1u);
    for (u32 i = 0; i < cuts; i++) {
        PcGxVertex half[4], part[5];
        const u32 left = PcBwShape_Cut(t, 3, axis, range[0] + (range[1] - range[0]) * i / cuts, true, half);
        const u32 corners = PcBwShape_Cut(half, left, axis, i + 1 < cuts ? range[0] + (range[1] - range[0]) * (i + 1) / cuts : range[1], false, part);
        for (u32 c = 2; c < corners; c++) {
            if (list->count == list->room) {
                Loose *grown = SDL_realloc(list->items, (list->room ? list->room * 2 : 64) * sizeof(*grown));
                if (!grown)
                    return false;
                list->items = grown;
                list->room = list->room ? list->room * 2 : 64;
            }
            list->items[list->count++] = (Loose){ { part[0], part[c - 1], part[c] }, -1 };
        }
    }
    return true;
}

// The standing piece that is nearest to a place and reaches along it
static int Under(const Piece *pieces, u32 count, const float at[3], float reach, bool posts) {
    float nearest = PC_BW_TILE / 2;
    int found = -1;
    for (u32 i = 0; i < count; i++) {
        const float(*ends)[3] = pieces[i].ends;
        if (!pieces[i].stands || (pieces[i].post && !posts) || fabsf(pieces[i].middle[1] - at[1]) > reach)
            continue;
        const float x = ends[1][0] - ends[0][0], z = ends[1][2] - ends[0][2];
        const float along = SDL_clamp(((at[0] - ends[0][0]) * x + (at[2] - ends[0][2]) * z) / fmaxf(x * x + z * z, 1e-3f), 0.0f, 1.0f);
        const float away = hypotf(at[0] - ends[0][0] - x * along, at[2] - ends[0][2] - z * along);
        if (away < nearest) {
            nearest = away;
            found = (int)i;
        }
    }
    return found;
}

// Where two standing lengths meet, as a model of the fence's kind needs it: the straightest way on from an end counts. One
// that comes from the side upon two that go straight on ends between them
static void Join(Piece *pieces, u32 count, u32 index, int end) {
    const float near = 4.5f, *at = pieces[index].ends[end], *off = pieces[index].ends[!end], *across = pieces[index].card.across;
    PcBwFence *fence = &pieces[index].fence;
    const float length = fmaxf(hypotf(at[0] - off[0], at[2] - off[2]), 1e-3f), x = (at[0] - off[0]) / length, z = (at[2] - off[2]) / length;
    float best = -0.5f;
    u32 others = 0;
    for (u32 j = 0; j < count; j++)
        for (int side = 0; side < 2 && j != index && pieces[j].stands && !pieces[j].post; side++) {
            const float *to = pieces[j].ends[side], *on = pieces[j].ends[!side];
            if (hypotf(at[0] - to[0], at[2] - to[2]) > near || fabsf(at[1] - to[1]) > near)
                continue;
            const float far = fmaxf(hypotf(on[0] - to[0], on[2] - to[2]), 1e-3f), nextX = (on[0] - to[0]) / far, nextZ = (on[2] - to[2]) / far;
            const float turn = x * nextX + z * nextZ, cross = x * nextZ - z * nextX;
            // Two in one line with a gap between them are two fences
            if (turn <= -0.5f || (fabsf(cross) < 0.1f && hypotf(at[0] - to[0], at[2] - to[2]) > 1))
                continue;
            others++;
            if (turn <= best)
                continue;
            best = turn;
            // The way across, as the panel has it: at a right angle to the picture's two
            const float *down = pieces[index].card.down;
            const float normal[2] = { across[1] * down[2] - across[2] * down[1], across[0] * down[1] - across[1] * down[0] };
            const float out = (normal[0] * nextX + normal[1] * nextZ) / fmaxf(hypotf(normal[0], normal[1]), 1e-6f);
            fence->joined[end] = true;
            fence->corner[end] = turn < 0.5f;
            fence->yields[end] = index > j;
            fence->on[end] = fabsf(cross) > 0.1f ? SDL_clamp(((to[0] - at[0]) * nextZ - (to[2] - at[2]) * nextX) / cross, -near, near) : 0;
            fence->mitre[end] = fabsf(out) > 0.01f ? (turn - 1) / out : 0;
        }
    if (others > 1 && best < 0.5f) {
        fence->yields[end] = true;
        fence->mitre[end] = 0;
    }
}

// Where two lengths meet at a corner the first has it and the other ends at its side; in a bend both go on until their
// outer sides meet
static void Meet(Piece *pieces, u32 count) {
    for (u32 i = 0; i < count; i++)
        for (int end = 0; end < 2 && pieces[i].stands && !pieces[i].post; end++) {
            Join(pieces, count, i, end);
            const float *at = pieces[i].ends[end], *off = pieces[i].ends[!end];
            for (u32 j = 0; j < count; j++)
                for (int side = 0; side < 2 && j != i && pieces[j].stands && !pieces[j].post; side++) {
                    const float *to = pieces[j].ends[side], *on = pieces[j].ends[!side];
                    if (hypotf(at[0] - to[0], at[2] - to[2]) > 1 || fabsf(at[1] - to[1]) > 1)
                        continue;
                    const float x = at[0] - off[0], z = at[2] - off[2], nextX = on[0] - to[0], nextZ = on[2] - to[2];
                    const float turn = (x * nextX + z * nextZ) / fmaxf(hypotf(x, z) * hypotf(nextX, nextZ), 1e-3f);
                    if (turn > -0.5f)
                        pieces[i].fence.ends[end] = turn > 0.5f ? SDL_sqrtf((1 - SDL_min(turn, 1.0f)) / (1 + turn)) : i < j ? 1 : -1;
                }
        }
}

// Draws a side of a post that is drawn round a corner over the ends of the rails: out by half their depth, away from where
// the other side goes, and on past the corner by as much, to meet that one
static void Wrap(Piece *side, int end, const float away[2]) {
    const float out = side->fence.depth / 2 + 0.05f, *a = side->card.across, *d = side->card.down;
    const int along = fabsf(a[1]) < fabsf(d[1]) ? 0 : 1;
    const float *way = along ? d : a, more = out / SDL_sqrtf(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
    side->corner = true;
    side->inside = side->card;
    side->slid[0] = away[0] * out;
    side->slid[2] = away[1] * out;
    if (end)
        side->card.to[along] += more;
    else
        side->card.from[along] -= more;
}

// Posts that share an edge at a right angle are the sides of one, and are drawn as sides
static void Corners(Piece *pieces, u32 count) {
    for (u32 i = 0; i < count; i++)
        for (u32 j = 0; j < i && pieces[i].post && !pieces[i].corner; j++)
            for (int ends = 0; ends < 4 && pieces[j].post && !pieces[j].corner; ends++) {
                const float *at = pieces[i].ends[ends & 1], *off = pieces[i].ends[!(ends & 1)];
                const float *to = pieces[j].ends[ends >> 1], *on = pieces[j].ends[!(ends >> 1)];
                const float x = at[0] - off[0], z = at[2] - off[2], nextX = to[0] - on[0], nextZ = to[2] - on[2];
                const float length = hypotf(x, z), next = hypotf(nextX, nextZ);
                if (hypotf(at[0] - to[0], at[2] - to[2]) > 1 || fabsf(at[1] - to[1]) > 1 || length < 1 || next < 1 ||
                    fabsf(x * nextX + z * nextZ) > 0.1f * length * next)
                    continue;
                Wrap(&pieces[i], ends & 1, (float[2]){ nextX / next, nextZ / next });
                Wrap(&pieces[j], ends >> 1, (float[2]){ x / length, z / length });
            }
    for (u32 i = 0; i < count; i++)
        pieces[i].post &= !pieces[i].corner;
}

// Moves a post up to the rails it carries, whose picture is before or behind them
static void Lean(Piece *post, const Piece *rail) {
    const float(*ends)[3] = rail->ends;
    const float x = ends[1][0] - ends[0][0], z = ends[1][2] - ends[0][2], length = fmaxf(hypotf(x, z), 1e-3f);
    const float away = ((post->middle[0] - ends[0][0]) * z - (post->middle[2] - ends[0][2]) * x) / length;
    const float half = hypotf(post->ends[1][0] - post->ends[0][0], post->ends[1][2] - post->ends[0][2]) / 2;
    const float over = fabsf(away) - (half + rail->fence.depth / 2 - 0.5f);
    if (over <= 0 || post == rail)
        return;
    post->slid[0] = (away > 0 ? -z : z) / length * over;
    post->slid[2] = (away > 0 ? x : -x) / length * over;
}

static float Tall(const Piece *piece) {
    const int up = Upward(piece->card.down) > Upward(piece->card.across);
    return fabsf((up ? piece->card.down : piece->card.across)[1]) * (piece->card.to[up] - piece->card.from[up]);
}

// How high a level picture lies over the top of a piece's own picture; far less if it lies on the ground
static float Above(const Piece *lying, const Piece *under) {
    const float(*ends)[3] = under->ends, x = ends[1][0] - ends[0][0], z = ends[1][2] - ends[0][2];
    const float along = SDL_clamp(((lying->middle[0] - ends[0][0]) * x + (lying->middle[2] - ends[0][2]) * z) / fmaxf(x * x + z * z, 1e-3f), 0.0f, 1.0f);
    return lying->middle[1] - (ends[0][1] + (ends[1][1] - ends[0][1]) * along) - Tall(under) / 2;
}

// Whether it is the piece's top as it is seen from above, and not on the ground
static bool IsTop(const Piece *lying, const Piece *under) {
    return Above(lying, under) > 3 - Tall(under);
}

// Puts what lies over a piece onto the part of it that it is the top of
static float Onto(const PcBwFence *fence, float at) {
    float best = -1e30f;
    for (u32 i = 0; i < fence->topCount; i++)
        if (fence->tops[i] < at + 0.6f && fence->tops[i] > at - 4)
            best = fmaxf(best, fence->tops[i]);
    return best > -1e29f ? best + 0.05f - at : 0;
}

static void Fences(PcBwSnapshot *snapshot, const PcBwRule *rule, const Taken *taken) {
    enum { PIECE = 4 * PC_BW_TILE };
    Piece *pieces = NULL;
    LooseList loose = { 0 };
    PcBwFencePaints paints = { 0 };
    u32 count = 0, room = 0;
    for (u32 v = 0; v + 2 < taken->count; v += 3) {
        PcBwCard card;
        if (!ReadCard(snapshot, rule, taken, v, &card)) {
            const u32 whole = loose.count;
            if (!AddLoose(&loose, &taken->vertices[v])) {
                loose.count = whole;
                PutBack(snapshot, &taken->vertices[v], 3, rule->name);
            }
            continue;
        }
        const int length = Upward(card.down) > 0.5f || (Upward(card.across) < 0.5f && card.to[0] - card.from[0] > card.to[1] - card.from[1]) ? 0 : 1;
        const float *way = length ? card.down : card.across, *other = length ? card.across : card.down;
        const float unit = Length(way), whole = card.to[length] - card.from[length];
        const u32 cuts = SDL_max((u32)(whole * unit / PIECE + 0.5f), 1u);
        // Between two repeats of the picture
        const u32 texture = taken->vertices[v].texture;
        const float period = (float)(length ? PcBwTexels_Height(texture) : PcBwTexels_Width(texture)), step = ceilf(whole / cuts / period) * period;
        for (float from = card.from[length], to; from < card.to[length] - 0.01f; from = to) {
            to = fminf(floorf((from + step) / period + 0.5f) * period, card.to[length]);
            if (card.to[length] - to < period / 2)
                to = card.to[length];
            if (count == room) {
                Piece *grown = SDL_realloc(pieces, (room ? room * 2 : 64) * sizeof(*pieces));
                if (!grown)
                    break;
                pieces = grown;
                room = room ? room * 2 : 64;
            }
            Piece *piece = &pieces[count++];
            *piece = (Piece){ .card = card, .paint = taken->vertices[v], .stands = Upward(other) > 0.8f, .with = -1, .fence = { .depth = rule->amount } };
            piece->card.from[length] = from;
            piece->card.to[length] = to;
            // The plain boards round a fence's corners are its picture's post, drawn out to half a panel's width. A model has
            // half a panel there
            const float tall = Length(other);
            if (piece->stands && *rule->with[0] && unit > 3 * tall) {
                const float wide = tall * 0.8f / unit;
                float *axis = length ? piece->card.down : piece->card.across;
                for (int i = 0; i < 3; i++) {
                    piece->card.origin[i] += axis[i] * from * (1 - wide);
                    axis[i] *= wide;
                }
                piece->card.to[length] = to = from + (to - from) / wide;
            }
            piece->post = piece->stands && PcBwShape_IsPost(snapshot, &piece->paint, &piece->card);
            for (int end = 0; end < 2; end++) {
                const float along = end ? to : from, middle = (card.from[!length] + card.to[!length]) / 2;
                PcBwCard_At(&piece->card, length ? middle : along, length ? along : middle, piece->ends[end]);
            }
            for (int i = 0; i < 3; i++)
                piece->middle[i] = (piece->ends[0][i] + piece->ends[1][i]) / 2;
        }
        v += 3;
    }
    Corners(pieces, count);
    Meet(pieces, count);
    for (u32 i = 0; i < count; i++)
        if (!pieces[i].stands || pieces[i].post)
            pieces[i].with = Under(pieces, count, pieces[i].middle, PIECE / 2, !pieces[i].stands);
    for (u32 i = 0; i < loose.count; i++) {
        float at[3];
        for (int axis = 0; axis < 3; axis++)
            at[axis] = (loose.items[i].corners[0].clip[axis] + loose.items[i].corners[1].clip[axis] + loose.items[i].corners[2].clip[axis]) / 3;
        loose.items[i].piece = Under(pieces, count, at, PIECE / 2, true);
        if (loose.items[i].piece < 0)
            PutBack(snapshot, loose.items[i].corners, 3, rule->name);
    }
    u32 solidOf = 0, solid = 0;
    for (u32 i = 0; i < count; i++) {
        if (pieces[i].with >= 0)
            continue;
#define OF(k) ((k) == (int)i || ((k) >= 0 && pieces[k].with == (int)i))
        const u32 first = snapshot->vertexCount;
        const bool near = Away(snapshot, pieces[i].middle[0], pieces[i].middle[2]) < reach;
        // It goes down by the least that any part of it is over the ground: a rail is not drawn down to it
        float drop = LIFT, foot = 1e30f;
        for (u32 part = 0; part < count; part++) {
            const Piece *piece = &pieces[part];
            if (!piece->stands || !OF((int)part))
                continue;
            const float at[3] = { piece->middle[0], 2 * piece->middle[1] - Top(&piece->card), piece->middle[2] }, over = Drop(snapshot, at, LIFT);
            foot = fminf(foot, at[1]);
            drop = over >= 0 ? fminf(drop, over) : drop;
        }
        if (drop == LIFT)
            drop = 0;
        for (u32 part = 0; part < count; part++)
            if (pieces[part].stands && OF((int)part)) {
                pieces[part].card.origin[1] -= drop;
                pieces[part].inside.origin[1] -= drop;
            }
        for (u32 part = 0; part < count; part++) {
            Piece *piece = &pieces[part];
            if (!piece->stands || !OF((int)part))
                continue;
            if (piece->post)
                Lean(piece, &pieces[i]);
            for (int axis = 0; axis < 3; axis += 2)
                piece->card.origin[axis] += piece->slid[axis];
            // The top that lies over it has its own place
            if (piece->corner)
                SDL_zeroa(piece->slid);
            if (!near || piece->corner) {
                PcBwShape_Flat(snapshot, &piece->paint, &piece->card);
                if (near)
                    PcBwShape_Thick(snapshot, &piece->paint, &piece->inside, rule->amount);
                continue;
            }
            PcGxVertex paint = piece->paint;
            if (paint.texture != solidOf) {
                solidOf = paint.texture;
                solid = PcBwTexels_CutOut(snapshot, paint.texture, paint.palette);
            }
            if (solid)
                paint.texture = solid;
            piece->fence.paints = &paints;
            if (piece->post && part != i) {
                piece->fence.yields[0] = true;
                piece->fence.carries = &pieces[i].card;
            }
            // Its own top, or that of one like it: the two are not always cut at the same places
            for (u32 top = 0; top < count; top++) {
                const Piece *under = pieces[top].with >= 0 ? &pieces[pieces[top].with] : NULL;
                if (pieces[top].stands || !under || !under->stands || under->post != piece->post || (piece->fence.over && under != piece) || !IsTop(&pieces[top], under))
                    continue;
                piece->fence.over = &pieces[top].card;
                piece->fence.above = Above(&pieces[top], under);
            }
            const u32 before = snapshot->vertexCount;
            if (!PcBwFence_Model(snapshot, &paint, &piece->card, &piece->fence, rule->with[0])) {
                snapshot->vertexCount = before;
                PcBwShape_Thick(snapshot, &paint, &piece->card, rule->amount);
            }
        }
        for (u32 part = 0; part < count; part++) {
            Piece *lying = &pieces[part];
            if (lying->stands || !(part == i || OF(lying->with)))
                continue;
            const Piece *under = part != i ? &pieces[lying->with] : lying;
            if (part != i && under->fence.capped && IsTop(lying, under))
                continue;
            for (int axis = 0; axis < 3; axis += 2)
                lying->card.origin[axis] += under->slid[axis];
            // The shadow lies on the ground, and what is seen from above is the top of a part
            if (part != i)
                lying->card.origin[1] += lying->middle[1] < foot + 3 ? 0.15f - fmaxf(Drop(snapshot, lying->middle, LIFT), 0.15f)
                                                                     : Onto(&under->fence, lying->middle[1] - drop) - drop;
            PcBwShape_Flat(snapshot, &lying->paint, &lying->card);
        }
        for (u32 part = 0; part < loose.count; part++) {
            PcGxVertex *corners = loose.items[part].corners;
            if (!OF(loose.items[part].piece))
                continue;
            // The top or the end of a piece that has its own
            if (pieces[loose.items[part].piece].fence.capped && (Low(corners) > foot + 3 || High(corners) - Low(corners) > 3))
                continue;
            const float down = Low(corners) < foot + 3 ? fmaxf(Drop(snapshot, corners[0].clip, LIFT), 0.15f) - 0.15f
                                                       : drop - Onto(&pieces[loose.items[part].piece].fence, Low(corners) - drop);
            for (int corner = 0; corner < 3; corner++)
                corners[corner].clip[1] -= down;
            PcBwSnapshot_AddVertices(snapshot, corners, 3);
        }
#undef OF
        Keep(snapshot, first, rule->name);
    }
    SDL_free(pieces);
    SDL_free(loose.items);
}

static void Rocks(PcBwSnapshot *snapshot, const PcBwRule *rule, const Taken *taken) {
    for (u32 v = 0; v + 2 < taken->count; v += 3) {
        const PcGxVertex *triangle = &taken->vertices[v];
        PcBwCard card;
        const bool whole = ReadCard(snapshot, rule, taken, v, &card);
        u32 first = snapshot->vertexCount;
        if (whole && Boulder(snapshot, triangle, &card, (int)rule->amount, !SDL_strcmp(rule->with[0], "surf")))
            Keep(snapshot, first, rule->name);
        else
            PutBack(snapshot, triangle, whole ? 6 : 3, rule->name);
        if (whole)
            v += 3;
    }
}

// A thing modelled round but for its back: its own wall once more, turned half about, a little inside the first
static void Close(PcBwSnapshot *snapshot, u32 index) {
    const PcBwObject object = snapshot->objects[index];
    float min[2] = { 1e30f, 1e30f }, max[2] = { -1e30f, -1e30f };
    // The rim is whole: its middle is the thing's
    for (u32 v = object.firstVertex; v < object.firstVertex + object.vertexCount; v++) {
        const float *at = snapshot->vertices[v].clip;
        for (int i = 0; i < 2 && at[1] > object.max[1] - 0.5f; i++) {
            min[i] = fminf(min[i], at[i * 2]);
            max[i] = fmaxf(max[i], at[i * 2]);
        }
    }
    const float x = (min[0] + max[0]) / 2, z = (min[1] + max[1]) / 2, within = 0.985f;
    u32 first = snapshot->vertexCount;
    if (!PcBwSnapshot_AddVertices(snapshot, snapshot->vertices + object.firstVertex, 0))
        return;
    for (u32 v = object.firstVertex; v + 2 < object.firstVertex + object.vertexCount; v += 3) {
        PcGxVertex t[3];
        SDL_memcpy(t, &snapshot->vertices[v], sizeof(t));
        if (High(t) - Low(t) < 1)
            continue;
        for (int c = 0; c < 3; c++) {
            t[c].clip[0] = x - (t[c].clip[0] - x) * within;
            t[c].clip[2] = z - (t[c].clip[2] - z) * within;
        }
        if (!PcBwSnapshot_AddVertices(snapshot, t, 3))
            return;
    }
    // The whole of it at the list's end, as one object
    u32 walls = snapshot->vertexCount - first;
    PcGxVertex *copy = SDL_malloc(object.vertexCount * sizeof(*copy));
    if (!copy)
        return;
    SDL_memcpy(copy, snapshot->vertices + object.firstVertex, object.vertexCount * sizeof(*copy));
    if (PcBwSnapshot_AddVertices(snapshot, copy, object.vertexCount)) {
        snapshot->objects[index].firstVertex = first;
        snapshot->objects[index].vertexCount = walls + object.vertexCount;
        Bound(snapshot, &snapshot->objects[index]);
    }
    SDL_free(copy);
}

// How far over the ground a level picture lies: over the highest of it, since one may hang over a cliff. -1 for none
static float Lift(const PcBwSnapshot *snapshot, const PcGxVertex t[3]) {
    float lift = -1;
    for (int corner = 0; corner < 4; corner++) {
        float at[3];
        for (int i = 0; i < 3; i++)
            at[i] = t[corner % 3].clip[i] * (corner < 3 ? 0.8f : 0) + (t[0].clip[i] + t[1].clip[i] + t[2].clip[i]) / 3 * (corner < 3 ? 0.2f : 1);
        const float drop = Drop(snapshot, at, LIFT);
        if (drop >= 0 && (lift < 0 || drop < lift))
            lift = drop;
    }
    return lift;
}

static bool OnLand(const PcBwGrid *grid, float x, float z) {
    int column = (int)floorf((x - grid->originX) / PC_BW_TILE), row = (int)floorf((z - grid->originZ) / PC_BW_TILE);
    if (column < 0 || row < 0 || column >= grid->width || row >= grid->depth)
        return true;
    // Tall grass has its own way down (grass.c)
    u8 tile = grid->tiles[row * grid->width + column];
    return (tile & PC_BW_TILE_KIND) != PC_BW_WATER && !(tile & PC_BW_TILE_ENCOUNTER);
}

// How far a thing that stands is over the ground; -1 where that cannot be told
static float Hang(const PcBwSnapshot *snapshot, const PcBwObject *object, float most, float *foot) {
    float at[3] = { (object->min[0] + object->max[0]) / 2, 1e30f, (object->min[2] + object->max[2]) / 2 };
    // Its shadow lies over the ground by itself
    for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3)
        if (!SeeThrough(snapshot, &snapshot->vertices[v]) || High(&snapshot->vertices[v]) - Low(&snapshot->vertices[v]) > 1)
            at[1] = fminf(at[1], Low(&snapshot->vertices[v]));
    *foot = at[1];
    return at[1] < 1e29f && OnLand(&snapshot->grid, at[0], at[2]) ? Drop(snapshot, at, most) : -1;
}

// Buildings that touch are one thing, a house with its door, and go down together by the least that any of them hangs
static void LowerBuildings(PcBwSnapshot *snapshot) {
    const u32 count = snapshot->objectCount;
    u32 *group = SDL_malloc(count * sizeof(*group));
    if (!group)
        return;
    for (u32 i = 0; i < count; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        group[i] = i;
        for (u32 before = 0; before < i && object->kind == PC_BW_BUILDING && !IsMesh(object); before++) {
            const PcBwObject *other = &snapshot->objects[before];
            bool touch = other->kind == PC_BW_BUILDING && !IsMesh(other);
            for (int axis = 0; axis < 3; axis++)
                touch = touch && object->min[axis] <= other->max[axis] + 1 && object->max[axis] >= other->min[axis] - 1;
            const u32 from = group[before], to = group[i];
            for (u32 member = 0; touch && from != to && member <= i; member++)
                if (group[member] == from)
                    group[member] = to;
        }
    }
    for (u32 first = 0; first < count; first++) {
        float least = LIFT;
        bool known = false, stays = false;
        for (u32 i = 0; i < count; i++) {
            const PcBwObject *object = &snapshot->objects[i];
            if (group[i] != first || object->kind != PC_BW_BUILDING || IsMesh(object))
                continue;
            // A bridge, or a street of houses, is where the ground expects it
            stays |= fmaxf(object->max[0] - object->min[0], object->max[2] - object->min[2]) > 16 * PC_BW_TILE;
            float foot;
            const float hang = Hang(snapshot, object, LIFT, &foot);
            if (hang >= 0) {
                least = fminf(least, hang);
                known = true;
            }
        }
        for (u32 i = 0; i < count && known && !stays && least > 0; i++) {
            PcBwObject *object = &snapshot->objects[i];
            if (group[i] != first || object->kind != PC_BW_BUILDING || IsMesh(object))
                continue;
            float foot;
            Hang(snapshot, object, LIFT, &foot);
            for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3)
                if (High(&snapshot->vertices[v]) > foot - 0.1f)
                    for (int corner = 0; corner < 3; corner++)
                        snapshot->vertices[v + corner].clip[1] -= least;
            Bound(snapshot, object);
        }
    }
    SDL_free(group);
}

// Whether a corner of a side has something of its own under it, as a counter's top has its base: a solid side that begins
// beside it and goes on down
static bool Borne(const PcBwSnapshot *snapshot, const float at[3]) {
    enum { BESIDE = 4 };
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        if (object->kind != PC_BW_TERRAIN || at[0] < object->min[0] - BESIDE || at[0] > object->max[0] + BESIDE ||
            at[2] < object->min[2] - BESIDE || at[2] > object->max[2] + BESIDE)
            continue;
        for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3) {
            const PcGxVertex *t = &snapshot->vertices[v];
            if (Low(t) > at[1] - 1 || High(t) < at[1] - 1.5f || High(t) - Low(t) < 1 || SeeThrough(snapshot, t))
                continue;
            bool beside = true;
            for (int axis = 0; axis < 3; axis += 2)
                beside = beside && fminf(t[0].clip[axis], fminf(t[1].clip[axis], t[2].clip[axis])) < at[axis] + BESIDE &&
                         fmaxf(t[0].clip[axis], fmaxf(t[1].clip[axis], t[2].clip[axis])) > at[axis] - BESIDE;
            if (beside)
                return true;
        }
    }
    return false;
}

// Whether a triangle of the ground's mesh is a part of a piece that stands in it: the block is cut by what hangs together,
// and a lamp's post can be left with the ground
static bool Within(const PcGxVertex t[3], const PcBwObject *piece, float foot) {
    bool within = Low(t) > foot - 0.1f && (High(t) > foot + 1 || High(t) - Low(t) > 0.1f);
    // A hedge's top reaches further out than its sides
    const float beyond = Low(t) > piece->max[1] - 2 ? 8 : 3;
    for (int corner = 0; corner < 3; corner++)
        within = within && t[corner].clip[0] > piece->min[0] - beyond && t[corner].clip[0] < piece->max[0] + beyond &&
                 t[corner].clip[2] > piece->min[2] - beyond && t[corner].clip[2] < piece->max[2] + beyond && t[corner].clip[1] < piece->max[1] + 9;
    return within;
}

// Whether a builder makes something of a piece, and lets it down itself; stands: how far
// over the ground it may be where a row says that it stands, or else 0
static bool Built(const PcBwSnapshot *snapshot, const PcBwRule *rules, u32 ruleCount, const PcBwObject *object, float *stands) {
    u32 last = 0;
    *stands = 0;
    for (u32 v = object->firstVertex; v < object->firstVertex + object->vertexCount; v += 3) {
        const PcGxVertex *t = &snapshot->vertices[v];
        if (v > object->firstVertex && t->texture == last)
            continue;
        last = t->texture;
        for (u32 rule = 0; rule < ruleCount; rule++) {
            const bool named = !SDL_strcmp(rules[rule].name, object->name);
            if (rules[rule].builder == PC_BW_BUILD_STAND)
                *stands = named ? fmaxf(rules[rule].amount, LIFT) : *stands;
            else if (named || (rules[rule].texture && rules[rule].builder < PC_BW_BUILD_STAND && IsTexture(snapshot, t, rules[rule].name)))
                return true;
        }
    }
    return false;
}

// How far a piece of a block's mesh may be let down for it to stand on the ground, where nothing says that it is held up:
// it is over land, over the ground at every one of its lowest corners, not walked on, and no wall of the ground comes up to
// it. -1 where any of that is not so, or cannot be told: a single picture that is higher than wide is a drip, a window or a
// scroll as well as a post, light and dust are seen through, and what is higher than a tree is part of a building
static float Loosely(const PcBwSnapshot *snapshot, const PcBwObject *piece, float foot) {
    enum { MOST = 96 };
    const float wide = piece->max[0] - piece->min[0], deep = piece->max[2] - piece->min[2], high = piece->max[1] - piece->min[1];
    bool drawn = false;
    for (u32 v = piece->firstVertex; v < piece->firstVertex + piece->vertexCount && !drawn; v += 3) {
        const u32 format = (snapshot->vertices[v].texture >> 26) & 7;
        drawn = format != 1 && format != 6;
    }
    if (!drawn || high > MOST || (fminf(wide, deep) < 2 && high > fmaxf(wide, deep)))
        return -1;
    const float x = (piece->min[0] + piece->max[0]) / 2, z = (piece->min[2] + piece->max[2]) / 2;
    float least = LIFT;
    if (PcBwGrid_Height(&snapshot->grid, x, z, foot) > foot + 1)
        return -1;
    for (u32 v = piece->firstVertex; v < piece->firstVertex + piece->vertexCount; v++) {
        const float *at = snapshot->vertices[v].clip;
        if (at[1] > foot + 0.1f || at[1] < foot - 0.1f)
            continue;
        const float drop = OnLand(&snapshot->grid, at[0], at[2]) ? Drop(snapshot, at, LIFT) : -1;
        if (drop < 0 || Borne(snapshot, at))
            return -1;
        least = fminf(least, drop);
    }
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        for (u32 v = object->firstVertex; object->kind == PC_BW_TERRAIN && v + 2 < object->firstVertex + object->vertexCount; v += 3) {
            const PcGxVertex *t = &snapshot->vertices[v];
            bool beside = High(t) > foot + 1 && High(t) - Low(t) > 1 && !SeeThrough(snapshot, t);
            for (int axis = 0; axis < 3 && beside; axis++)
                beside = fminf(t[0].clip[axis], fminf(t[1].clip[axis], t[2].clip[axis])) < piece->max[axis] + 1 &&
                         fmaxf(t[0].clip[axis], fmaxf(t[1].clip[axis], t[2].clip[axis])) > piece->min[axis] - 1;
            // A part of the piece that was left with the ground goes down with it
            if (beside && !Within(t, piece, foot))
                return -1;
        }
    }
    return least;
}

// Lets the pieces of the blocks' meshes that stand a little over the ground down to it. Pieces in one another's place are
// one thing, a cart and its wheels, and go together by the least that any of them hangs; if one of them stands already, or is
// held up, they all stay.
static void LowerPieces(PcBwSnapshot *snapshot, const PcBwRule *rules, u32 ruleCount) {
    typedef struct {
        u32 group;
        float foot, hang, stands;
        bool piece, held;
    } Standing;
    const u32 count = snapshot->objectCount;
    Standing *all = SDL_calloc(count, sizeof(*all));
    for (u32 i = 0; all && i < count; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        Standing *own = &all[i];
        own->group = i;
        own->piece = object->kind == PC_BW_BUILDING && IsMesh(object) && object->vertexCount && !Built(snapshot, rules, ruleCount, object, &own->stands);
        if (!own->piece)
            continue;
        own->hang = Hang(snapshot, object, fmaxf(own->stands, LIFT), &own->foot);
        for (u32 before = 0; before < i; before++) {
            const PcBwObject *other = &snapshot->objects[before];
            const float x = fminf(object->max[0], other->max[0]) - fmaxf(object->min[0], other->min[0]) + 1;
            const float z = fminf(object->max[2], other->max[2]) - fmaxf(object->min[2], other->min[2]) + 1;
            const float place = (object->max[0] - object->min[0] + 1) * (object->max[2] - object->min[2] + 1);
            const float others = (other->max[0] - other->min[0] + 1) * (other->max[2] - other->min[2] + 1);
            const u32 from = all[before].group, to = own->group;
            if (!all[before].piece || from == to || x <= 1 || z <= 1 || x * z < fminf(place, others) / 4 ||
                object->min[1] > other->max[1] + LIFT || object->max[1] < other->min[1] - LIFT)
                continue;
            for (u32 member = 0; member <= i; member++)
                if (all[member].group == from)
                    all[member].group = to;
        }
    }
    for (u32 first = 0; all && first < count; first++) {
        float least = LIFT, named = 1e30f, lowest = 1e30f;
        bool known = false, stays = false, stands = false, broken = false;
        for (u32 i = 0; i < count; i++)
            if (all[i].piece && all[i].group == first && all[i].hang >= 0)
                lowest = fminf(lowest, all[i].foot);
        for (u32 i = 0; i < count; i++) {
            if (!all[i].piece || all[i].group != first)
                continue;
            if (all[i].stands > 0 && all[i].hang >= 0) {
                named = fminf(named, all[i].hang);
                stands = true;
                broken |= all[i].stands > LIFT;
            }
            // What is further over the ground lies on the rest; what is as low as they are stands on something else, or in the
            // ground, and does not move
            if (all[i].hang < 0) {
                all[i].held = all[i].foot < lowest + 0.1f;
                stays |= all[i].held;
                continue;
            }
            known = true;
            const float drop = all[i].hang > 0.3f && !stays ? Loosely(snapshot, &snapshot->objects[i], all[i].foot) : -1;
            stays |= drop < 0;
            least = fminf(least, drop);
        }
        // Rubble lies in the floor's own dirt a little, not on a corner of itself
        const bool rubble = stands && broken;
        const float drop = stands ? named + (rubble ? 1.5f : 0) : least;
        if (!known || (!stands && (stays || drop > LOOSE)) || drop <= 0)
            continue;
        // What was left with the ground first, once each, while the pieces are where they were; what lies beside rubble is other
        // rubble
        for (u32 i = 0; i < count && !rubble; i++) {
            const PcBwObject *ground = &snapshot->objects[i];
            for (u32 v = ground->firstVertex; ground->kind == PC_BW_TERRAIN && v + 2 < ground->firstVertex + ground->vertexCount; v += 3) {
                bool goes = false;
                for (u32 member = 0; member < count && !goes; member++)
                    goes = all[member].piece && all[member].group == first && !all[member].held &&
                           Within(&snapshot->vertices[v], &snapshot->objects[member], all[member].foot);
                for (int corner = 0; goes && corner < 3; corner++)
                    snapshot->vertices[v + corner].clip[1] -= drop;
            }
        }
        for (u32 i = 0; i < count; i++) {
            if (!all[i].piece || all[i].group != first || all[i].held)
                continue;
            PcBwObject *object = &snapshot->objects[i];
            for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3) {
                PcGxVertex *t = &snapshot->vertices[v];
                // Its shadow stays where it lies, and one that is level with its foot keeps a little over the ground
                const bool lies = High(t) < all[i].foot + 0.1f && High(t) - Low(t) < 0.1f;
                const float down = High(t) <= all[i].foot - 0.1f ? 0 : lies ? fmaxf(drop - 0.15f, 0) : drop;
                for (int corner = 0; corner < 3; corner++)
                    t[corner].clip[1] -= down;
            }
            Bound(snapshot, object);
        }
    }
    SDL_free(all);
}

// The sides of what is built into the ground's mesh end a little over the ground, where only the shadow hid the gap:
// their lower edges are drawn out to it
static void Seal(PcBwSnapshot *snapshot) {
    enum { GAP = 5 };
    // Every corner is judged by the sides as they were, so that those that share it go down together
    float *drops = SDL_calloc(snapshot->vertexCount, sizeof(*drops));
    for (u32 i = 0; drops && i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        for (u32 v = object->firstVertex; object->kind == PC_BW_TERRAIN && v + 2 < object->firstVertex + object->vertexCount; v += 3) {
            const PcGxVertex *t = &snapshot->vertices[v];
            const float low = Low(t);
            if (SeeThrough(snapshot, t) || High(t) - low < 2)
                continue;
            for (int corner = 0; corner < 3; corner++) {
                // From a little under it, past the faces it belongs to
                const float at[3] = { t[corner].clip[0], t[corner].clip[1] - 0.3f, t[corner].clip[2] };
                const float gap = t[corner].clip[1] < low + 0.1f && OnLand(&snapshot->grid, at[0], at[2]) ? Drop(snapshot, at, GAP) : -1;
                // A low step would show its picture twice
                if (gap > 0 && gap < (High(t) - low) / 2 && !Borne(snapshot, t[corner].clip))
                    drops[v + corner] = gap + 0.3f;
            }
        }
    }
    for (u32 v = 0; drops && v < snapshot->vertexCount; v++)
        snapshot->vertices[v].clip[1] -= drops[v];
    SDL_free(drops);
}

// Whether a level face has to stay where it is: the same picture makes a steep wall that touches it, as in a wood's dark
// inside, or goes on beside it where there is no ground to lay it on, as in a cave's mouth. lifts has how far each
// triangle of the map is over the ground, below 0 for none
static bool Holds(const PcBwSnapshot *snapshot, const PcGxVertex floor[3], const float *lifts) {
    float min[2], max[2];
    for (int i = 0; i < 2; i++) {
        min[i] = fminf(floor[0].clip[i * 2], fminf(floor[1].clip[i * 2], floor[2].clip[i * 2])) - 1;
        max[i] = fmaxf(floor[0].clip[i * 2], fmaxf(floor[1].clip[i * 2], floor[2].clip[i * 2])) + 1;
    }
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        if (object->max[0] < min[0] || object->min[0] > max[0] || object->max[2] < min[1] || object->min[2] > max[1])
            continue;
        for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3) {
            const PcGxVertex *t = &snapshot->vertices[v];
            const float *a = t[0].clip, *b = t[1].clip, *c = t[2].clip;
            if (t->texture != floor->texture || fabsf(Low(t) - Low(floor)) > 4 || fmaxf(a[0], fmaxf(b[0], c[0])) < min[0] ||
                fminf(a[0], fminf(b[0], c[0])) > max[0] || fmaxf(a[2], fmaxf(b[2], c[2])) < min[1] || fminf(a[2], fminf(b[2], c[2])) > max[1])
                continue;
            const float x = (b[1] - a[1]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[1] - a[1]);
            const float y = (b[2] - a[2]) * (c[0] - a[0]) - (b[0] - a[0]) * (c[2] - a[2]);
            const float z = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
            if (High(t) - Low(t) <= 0.1f ? lifts[v / 3] < 0 : High(t) - Low(t) >= 4 && y * y < x * x + z * z)
                return true;
        }
    }
    return false;
}

// The pictures that lie: a tenth of the way they were over the ground, in the order they lay
static void Lay(PcBwSnapshot *snapshot) {
    const u32 count = snapshot->vertexCount / 3;
    float *lifts = SDL_malloc(count * sizeof(*lifts));
    bool *lies = SDL_calloc(count, sizeof(*lies));
    for (u32 i = 0; lifts && lies && i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3) {
            const PcGxVertex *t = &snapshot->vertices[v];
            const u32 format = (t->texture >> 26) & 7;
            // Of a building only its shadow: a door's sill is where its wall is
            lifts[v / 3] = object->kind != PC_BW_ACTOR && (object->kind == PC_BW_TERRAIN ? SeeThrough(snapshot, t) : format == 1 || format == 6) &&
                                   High(t) - Low(t) <= 0.1f &&
                                   OnLand(&snapshot->grid, (t[0].clip[0] + t[1].clip[0] + t[2].clip[0]) / 3, (t[0].clip[2] + t[1].clip[2] + t[2].clip[2]) / 3)
                               ? Lift(snapshot, t)
                               : -1;
        }
    }
    for (u32 i = 0; lifts && lies && i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3)
            lies[v / 3] = lifts[v / 3] > 0.3f && !Holds(snapshot, &snapshot->vertices[v], lifts);
    }
    for (u32 v = 0; lifts && lies && v < count * 3; v++)
        snapshot->vertices[v].clip[1] -= lies[v / 3] ? lifts[v / 3] * 0.9f : 0;
    SDL_free(lifts);
    SDL_free(lies);
}

void PcBwRebuild_Ground(PcBwSnapshot *snapshot, const PcBwRule *rules, u32 ruleCount) {
    FindWhole(snapshot);
    Lay(snapshot);
    // Then what stands, without its shadow, which now is under its foot
    Seal(snapshot);
    LowerBuildings(snapshot);
    LowerPieces(snapshot, rules, ruleCount);
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        PcBwObject *object = &snapshot->objects[i];
        bool stretches = false;
        for (u32 rule = 0; rule < ruleCount && object->model >= PC_BW_PIECE; rule++)
            stretches |= rules[rule].builder == PC_BW_BUILD_STRETCH && !SDL_strcmp(rules[rule].name, object->name);
        float foot;
        const float hang = stretches ? Hang(snapshot, object, LIFT, &foot) : -1;
        for (u32 v = 0; hang > 0 && v < object->vertexCount; v++) {
            float *at = snapshot->vertices[object->firstVertex + v].clip;
            at[1] -= at[1] < foot + 0.1f ? hang : 0;
        }
        if (hang > 0)
            Bound(snapshot, object);
    }
}

void PcBwRebuild_Run(PcBwSnapshot *snapshot, const PcBwRule *rules, u32 ruleCount) {
    u32 before = snapshot->objectCount;
    for (u32 r = 0; r < ruleCount; r++) {
        const PcBwRule *rule = &rules[r];
        for (u32 i = 0; !rule->texture && i < before; i++)
            if (snapshot->objects[i].kind == PC_BW_BUILDING && !IsMesh(&snapshot->objects[i]) && !SDL_strcmp(snapshot->objects[i].name, rule->name)) {
                if (rule->builder == PC_BW_BUILD_CLOSE) {
                    Close(snapshot, i);
                } else {
                    // A model that is nothing but a picture
                    const PcBwObject object = snapshot->objects[i];
                    Taken taken = { SDL_malloc(object.vertexCount * sizeof(PcGxVertex)), object.vertexCount };
                    if (!taken.vertices)
                        continue;
                    SDL_memcpy(taken.vertices, snapshot->vertices + object.firstVertex, object.vertexCount * sizeof(PcGxVertex));
                    snapshot->objects[i].vertexCount = 0;
                    Rocks(snapshot, rule, &taken);
                    SDL_free(taken.vertices);
                }
            }
        if (!rule->texture || rule->builder >= PC_BW_BUILD_STAND)
            continue;
        Taken taken = TakeOut(snapshot, rule);
        if (rule->builder == PC_BW_BUILD_TREE)
            Trees(snapshot, rule, &taken);
        else if (rule->builder == PC_BW_BUILD_FENCE)
            Fences(snapshot, rule, &taken);
        else
            Rocks(snapshot, rule, &taken);
        SDL_free(taken.vertices);
    }
    // What has nothing left of it goes
    u32 kept = 0;
    for (u32 i = 0; i < snapshot->objectCount; i++)
        if (snapshot->objects[i].vertexCount)
            snapshot->objects[kept++] = snapshot->objects[i];
    snapshot->objectCount = kept;
}
