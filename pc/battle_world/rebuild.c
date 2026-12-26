// Things the field draws as pictures or as shells, made whole for a battle's low camera. What a thing is, is known by
// its name in the game's files: a building's model, or, for what is built into a block's mesh and has no model, its
// texture. assets/battle_world/repairs.tsv says which name becomes what; a name it does not have stays as it is. The
// colours and the outline are read from the thing's own picture when the battle begins.
#include "shapes.h"
#include <SDL3/SDL.h>
#include <math.h>

// Past this many map units from every camera a tree has fewer boughs. Past the second from the encounter, trees and
// fences stay pictures.
static const float fine = 8 * PC_BW_TILE, reach = 20 * PC_BW_TILE;
// How far over the ground the field may draw what lies or stands on it
enum { LIFT = 7 };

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

static bool Grow(PcBwSnapshot *snapshot, const StandingTree *from, const Outline *outline, int detail) {
    const PcBwTree tree = { { from->foot[0], from->foot[1], from->foot[2] }, from->across, from->down, outline->reach, outline->solid,
                            outline->bottom, outline->axis, &from->rule->tiers, from->half, detail };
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

void PcBwRebuild_Dress(PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place) {
    Outline outline;
    u32 read = 0, object = 0;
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
        }
        float away = reach;
        for (u32 eye = 0; eye < layout->eyeCount; eye++) {
            PcBwView view;
            PcBwPlace_View(layout, place, eye, &view);
            away = fminf(away, hypotf(tree->foot[0] - view.from[0], tree->foot[2] - view.from[2]));
        }
        const u32 first = snapshot->vertexCount;
        if (Grow(snapshot, tree, &outline, away < fine ? PC_BW_TREE_NEAR : PC_BW_TREE_FAR)) {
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
            if (Grow(snapshot, &tree, &outline, PC_BW_TREE_PLAIN))
                Keep(snapshot, first, rule->name);
            if (snapshot->vertexCount > first)
                Remember(snapshot, &tree);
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
// fence's piece is one thing with what lies along it: its rail and shadow as they are seen from above.
typedef struct {
    PcBwCard card;
    PcGxVertex paint;
    float middle[3];
    bool stands, used;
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

// The standing piece that is nearest to a part and reaches along it
static int Under(const Piece *pieces, u32 count, const PcGxVertex t[3], float reach) {
    float at[3], nearest = PC_BW_TILE / 2;
    int found = -1;
    for (int i = 0; i < 3; i++)
        at[i] = (t[0].clip[i] + t[1].clip[i] + t[2].clip[i]) / 3;
    for (u32 i = 0; i < count; i++) {
        float ends[2][3];
        const PcBwCard *card = &pieces[i].card;
        if (!pieces[i].stands || fabsf(pieces[i].middle[1] - at[1]) > reach)
            continue;
        PcBwCard_At(card, card->from[0], card->from[1], ends[0]);
        PcBwCard_At(card, card->to[0], card->to[1], ends[1]);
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

static void Fences(PcBwSnapshot *snapshot, const PcBwRule *rule, const Taken *taken) {
    enum { PIECE = 4 * PC_BW_TILE };
    Piece *pieces = NULL;
    LooseList loose = { 0 };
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
        const float *way = length ? card.down : card.across;
        const float unit = SDL_sqrtf(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]), whole = card.to[length] - card.from[length];
        const u32 cuts = SDL_max((u32)(whole * unit / PIECE + 0.5f), 1u);
        const float step = ceilf(whole / cuts / 8) * 8;
        for (float from = card.from[length]; from < card.from[length] + whole - 0.01f; from += step) {
            if (count == room) {
                Piece *grown = SDL_realloc(pieces, (room = room ? room * 2 : 64) * sizeof(*pieces));
                if (!grown)
                    break;
                pieces = grown;
            }
            Piece *piece = &pieces[count++];
            *piece = (Piece){ .card = card, .paint = taken->vertices[v], .stands = Upward(length ? card.across : card.down) > 0.8f };
            piece->card.from[length] = from;
            piece->card.to[length] = fminf(from + step, card.from[length] + whole);
            PcBwCard_At(&piece->card, (piece->card.from[0] + piece->card.to[0]) / 2, (piece->card.from[1] + piece->card.to[1]) / 2, piece->middle);
        }
        v += 3;
    }
    for (u32 i = 0; i < loose.count; i++) {
        loose.items[i].piece = Under(pieces, count, loose.items[i].corners, PIECE / 2);
        if (loose.items[i].piece < 0)
            PutBack(snapshot, loose.items[i].corners, 3, rule->name);
    }
    u32 solidOf = 0, solid = 0;
    for (u32 pass = 0; pass < 2; pass++)
        for (u32 i = 0; i < count; i++) {
            Piece *piece = &pieces[i];
            if (piece->used || (!piece->stands && !pass))
                continue;
            u32 first = snapshot->vertexCount;
            piece->used = true;
            float foot[3] = { piece->middle[0], fminf(piece->middle[1], 2 * piece->middle[1] - Top(&piece->card)), piece->middle[2] };
            const float drop = piece->stands ? fmaxf(Drop(snapshot, foot, LIFT), 0) : 0;
            piece->card.origin[1] -= drop;
            if (piece->stands && Away(snapshot, piece->middle[0], piece->middle[2]) < reach) {
                PcGxVertex paint = piece->paint;
                if (paint.texture != solidOf) {
                    solidOf = paint.texture;
                    solid = PcBwTexels_CutOut(snapshot, paint.texture, paint.palette);
                }
                if (solid)
                    paint.texture = solid;
                PcBwShape_Thick(snapshot, &paint, &piece->card, rule->amount);
            } else {
                PcBwShape_Flat(snapshot, &piece->paint, &piece->card);
            }
            for (u32 other = 0; other < count && piece->stands; other++) {
                Piece *lying = &pieces[other];
                if (lying->used || lying->stands || fabsf(lying->middle[0] - piece->middle[0]) + fabsf(lying->middle[2] - piece->middle[2]) > PIECE / 2 ||
                    fabsf(lying->middle[1] - piece->middle[1]) > PIECE / 2)
                    continue;
                lying->used = true;
                if (lying->middle[1] > foot[1] + 1)
                    lying->card.origin[1] -= drop;
                PcBwShape_Flat(snapshot, &lying->paint, &lying->card);
            }
            for (u32 part = 0; part < loose.count; part++) {
                PcGxVertex *corners = loose.items[part].corners;
                if (loose.items[part].piece != (int)i)
                    continue;
                const float down = Low(corners) > foot[1] + 1 ? drop : 0;
                for (int corner = 0; corner < 3; corner++)
                    corners[corner].clip[1] -= down;
                PcBwSnapshot_AddVertices(snapshot, corners, 3);
            }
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
static float Hang(const PcBwSnapshot *snapshot, const PcBwObject *object, float *foot) {
    float at[3] = { (object->min[0] + object->max[0]) / 2, 1e30f, (object->min[2] + object->max[2]) / 2 };
    // Its shadow lies over the ground by itself
    for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3)
        if (!SeeThrough(snapshot, &snapshot->vertices[v]) || High(&snapshot->vertices[v]) - Low(&snapshot->vertices[v]) > 1)
            at[1] = fminf(at[1], Low(&snapshot->vertices[v]));
    *foot = at[1];
    return at[1] < 1e29f && OnLand(&snapshot->grid, at[0], at[2]) ? Drop(snapshot, at, LIFT) : -1;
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
            const float hang = Hang(snapshot, object, &foot);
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
            Hang(snapshot, object, &foot);
            for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3)
                if (High(&snapshot->vertices[v]) > foot - 0.1f)
                    for (int corner = 0; corner < 3; corner++)
                        snapshot->vertices[v + corner].clip[1] -= least;
            Bound(snapshot, object);
        }
    }
    SDL_free(group);
}

// Lets a piece of a block's mesh down, and with it the triangles of the mesh inside its bounds: the block is cut by what
// hangs together, and a lamp's post can be left with the ground
static void Lower(PcBwSnapshot *snapshot, u32 index, float foot, float drop) {
    const PcBwObject piece = snapshot->objects[index];
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        PcBwObject *object = &snapshot->objects[i];
        for (u32 v = 0; IsMesh(object) && v + 2 < object->vertexCount; v += 3) {
            PcGxVertex *t = &snapshot->vertices[object->firstVertex + v];
            bool goes = Low(t) > foot - 0.1f && (High(t) > foot + 1 || !SeeThrough(snapshot, t));
            for (int corner = 0; corner < 3; corner++)
                goes = goes && t[corner].clip[0] > piece.min[0] - 3 && t[corner].clip[0] < piece.max[0] + 3 &&
                       t[corner].clip[2] > piece.min[2] - 3 && t[corner].clip[2] < piece.max[2] + 3 && t[corner].clip[1] < piece.max[1] + 9;
            goes |= i == index && High(t) > foot - 0.1f;
            for (int corner = 0; goes && corner < 3; corner++)
                t[corner].clip[1] -= drop;
        }
    }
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
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        PcBwObject *object = &snapshot->objects[i];
        bool stands = false, stretches = false;
        for (u32 rule = 0; rule < ruleCount && object->model >= PC_BW_PIECE; rule++)
            if (!SDL_strcmp(rules[rule].name, object->name)) {
                stands |= rules[rule].builder == PC_BW_BUILD_STAND;
                stretches |= rules[rule].builder == PC_BW_BUILD_STRETCH;
            }
        float foot;
        const float hang = stands || stretches ? Hang(snapshot, object, &foot) : -1;
        if (hang <= 0)
            continue;
        if (stands)
            Lower(snapshot, i, foot, hang);
        for (u32 v = 0; stretches && v < object->vertexCount; v++) {
            float *at = snapshot->vertices[object->firstVertex + v].clip;
            at[1] -= at[1] < foot + 0.1f ? hang : 0;
        }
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
        else if (rule->builder == PC_BW_BUILD_THICK)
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
