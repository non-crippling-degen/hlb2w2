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

// Most names differ in their first letter already
static bool Same(const char *a, const char *b) {
    return *a == *b && !SDL_strcmp(a, b);
}

static bool IsTexture(const PcBwSnapshot *snapshot, const PcGxVertex *vertex, const char *name) {
    return *name && Same(PcBwSnapshot_TextureName(snapshot, vertex->texture), name);
}

// Whether a picture has something clear in it
static bool HasHoles(const PcBwSnapshot *snapshot, u32 texture) {
    const u32 format = (texture >> 26) & 7;
    if (format == 1 || format == 6)
        return true;
    if (format < 2 || format > 4 || !(texture & 1u << 29))
        return false;
    for (u32 i = 0; i < snapshot->textureNameCount; i++)
        if (snapshot->textureNames[i].texture == (texture & PC_BW_TEXTURE_BITS))
            return !snapshot->textureNames[i].whole;
    return true;
}

static bool SeeThrough(const PcBwSnapshot *snapshot, const PcGxVertex *vertex) {
    return vertex->color[3] < 1 || HasHoles(snapshot, vertex->texture);
}

// Ground is often drawn with a picture that may have holes and has none
static void FindWhole(PcBwSnapshot *snapshot) {
    for (u32 i = 0; i < snapshot->textureNameCount; i++) {
        PcBwTextureName *entry = &snapshot->textureNames[i];
        const u32 format = (entry->texture >> 26) & 7;
        entry->whole = format >= 2 && format <= 4;
        if (!entry->whole || !(entry->texture & 1u << 29))
            continue;
        // The clear colour is number 0: a byte has it if taking 1 from each of its texels borrows from one that had none
        const u32 bits = PcBwTexels_Bits(entry->texture), bytes = PcBwTexels_Bytes(entry->texture), start = (entry->texture & 0xffff) * 8;
        const u32 ones = bits == 2 ? 0x55 : bits == 4 ? 0x11 : 0x01;
        for (u32 at = 0; at < bytes && entry->whole; at++) {
            const u32 texels = snapshot->textures[(start + at) % PC_GX_TEX_BYTES];
            entry->whole = !((texels - ones) & ~texels & ones << (bits - 1));
        }
    }
}

// Room for one more in a list, twice as much each time it is full; NULL, with the list as it was, where there is none
static void *Room(void *items, u32 count, u32 *room, size_t size) {
    if (count < *room)
        return items;
    void *grown = SDL_realloc(items, (*room ? *room * 2 : 64) * size);
    if (grown)
        *room = *room ? *room * 2 : 64;
    return grown;
}

static float Low(const PcGxVertex t[3]) {
    return fminf(t[0].clip[1], fminf(t[1].clip[1], t[2].clip[1]));
}

static float High(const PcGxVertex t[3]) {
    return fmaxf(t[0].clip[1], fmaxf(t[1].clip[1], t[2].clip[1]));
}

// A triangle as a point over it needs it: a corner, the ways to the other two and how much each rises, and twice its area
typedef struct {
    float at[3], bx, bz, cx, cz, riseB, riseC, area;
    u32 object;
    // The squares it lies over (Floor)
    u8 left, right, top, bottom;
} Slab;

// False for one that stands upright
static bool ReadSlab(const PcGxVertex t[3], Slab *slab) {
    const float *a = t[0].clip, *b = t[1].clip, *c = t[2].clip;
    const float bx = b[0] - a[0], bz = b[2] - a[2], cx = c[0] - a[0], cz = c[2] - a[2];
    *slab = (Slab){ { a[0], a[1], a[2] }, bx, bz, cx, cz, b[1] - a[1], c[1] - a[1], bx * cz - cx * bz, 0, 0, 0, 0, 0 };
    return fabsf(slab->area) >= 1e-3f;
}

// How far a point is over a triangle, 1e30 where it is beside it
static float Over(const Slab *slab, const float at[3]) {
    const float bx = slab->bx, bz = slab->bz, cx = slab->cx, cz = slab->cz, area = slab->area, px = at[0] - slab->at[0], pz = at[2] - slab->at[2];
    const float u = px * cz - cx * pz, w = bx * pz - px * bz;
    if (area > 0 ? u < 0 || w < 0 || u + w > area : u > 0 || w > 0 || u + w < area)
        return 1e30f;
    return at[1] - (slab->at[1] + slab->riseB * u / area + slab->riseC * w / area);
}

static bool IsOver(const PcBwObject *object, const float at[3]) {
    return at[0] >= object->min[0] && at[0] <= object->max[0] && at[2] >= object->min[2] && at[2] <= object->max[2];
}

// The solid triangles of the blocks' meshes, for the many points that are let down onto them: what can bear something by
// the squares of the map it lies over, and the sides, which are at least 1 high. They are copies. Whoever moves or takes
// out a solid triangle of a mesh forgets them (Forget), and the next to ask reads them anew.
typedef struct {
    float min[3], max[3];
    u32 vertex;
} Side;
typedef struct {
    const PcBwSnapshot *snapshot;
    bool read;
    Slab *slabs;
    Side *sides;
    u32 slabCount, sideCount;
    // What lies over a square is in list from starts[square] up to starts[square + 1]
    u32 *starts, *list;
    float min[2], max[2], size;
    int width, depth;
} Floor;

static void Forget(Floor *floor) {
    SDL_free(floor->slabs);
    SDL_free(floor->sides);
    SDL_free(floor->starts);
    SDL_free(floor->list);
    *floor = (Floor){ .snapshot = floor->snapshot };
}

static int Column(const Floor *floor, float x) {
    return SDL_clamp((int)((x - floor->min[0]) / floor->size), 0, floor->width - 1);
}

static int Row(const Floor *floor, float z) {
    return SDL_clamp((int)((z - floor->min[1]) / floor->size), 0, floor->depth - 1);
}

static void Extent(const PcGxVertex t[3], float min[3], float max[3]) {
    for (int axis = 0; axis < 3; axis++) {
        min[axis] = fminf(t[0].clip[axis], fminf(t[1].clip[axis], t[2].clip[axis]));
        max[axis] = fmaxf(t[0].clip[axis], fmaxf(t[1].clip[axis], t[2].clip[axis]));
    }
}

static void ReadTriangles(Floor *floor) {
    const PcBwSnapshot *snapshot = floor->snapshot;
    u32 texture = 0;
    bool holes = HasHoles(snapshot, texture);
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        for (u32 v = object->firstVertex; object->kind == PC_BW_TERRAIN && v + 2 < object->firstVertex + object->vertexCount; v += 3) {
            const PcGxVertex *t = &snapshot->vertices[v];
            if (t->texture != texture) {
                texture = t->texture;
                holes = HasHoles(snapshot, texture);
            }
            if (holes || t->color[3] < 1)
                continue;
            Side *side = &floor->sides[floor->sideCount];
            Extent(t, side->min, side->max);
            side->vertex = v;
            Slab *slab = &floor->slabs[floor->slabCount];
            if (ReadSlab(t, slab)) {
                // A point beside one that is all but a line can count as over it, by the rounding: that one is looked at
                // all over its object
                const float wide = fmaxf(side->max[0] - side->min[0], side->max[2] - side->min[2]);
                const bool line = fabsf(slab->area) < wide * wide * wide * 1e-6f;
                slab->object = i;
                slab->left = (u8)Column(floor, line ? object->min[0] : side->min[0] - 1);
                slab->right = (u8)Column(floor, line ? object->max[0] : side->max[0] + 1);
                slab->top = (u8)Row(floor, line ? object->min[2] : side->min[2] - 1);
                slab->bottom = (u8)Row(floor, line ? object->max[2] : side->max[2] + 1);
                floor->slabCount++;
            }
            floor->sideCount += side->max[1] - side->min[1] >= 1;
        }
    }
}

static void ReadFloor(Floor *floor) {
    enum { SQUARE = 32, MOST = 128 };
    const PcBwSnapshot *snapshot = floor->snapshot;
    if (floor->read)
        return;
    u32 triangles = 0;
    float min[2] = { 1e30f, 1e30f }, max[2] = { -1e30f, -1e30f };
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        if (object->kind != PC_BW_TERRAIN || !object->vertexCount)
            continue;
        triangles += object->vertexCount / 3;
        for (int axis = 0; axis < 2; axis++) {
            min[axis] = fminf(min[axis], object->min[axis * 2]);
            max[axis] = fmaxf(max[axis], object->max[axis * 2]);
        }
    }
    floor->read = true;
    if (!triangles)
        return;
    SDL_memcpy(floor->min, min, sizeof(min));
    SDL_memcpy(floor->max, max, sizeof(max));
    floor->size = fmaxf(SQUARE, fmaxf(max[0] - min[0], max[1] - min[1]) / (MOST - 1));
    floor->width = SDL_min((int)((max[0] - min[0]) / floor->size) + 1, MOST);
    floor->depth = SDL_min((int)((max[1] - min[1]) / floor->size) + 1, MOST);
    // One more than there are: a triangle is read before it is known to be of use
    floor->slabs = SDL_malloc((triangles + 1) * sizeof(*floor->slabs));
    floor->sides = SDL_malloc((triangles + 1) * sizeof(*floor->sides));
    const u32 squares = (u32)(floor->width * floor->depth);
    floor->starts = SDL_calloc(squares + 1, sizeof(*floor->starts));
    if (!floor->slabs || !floor->sides || !floor->starts)
        return;
    ReadTriangles(floor);
    for (u32 i = 0; i < floor->slabCount; i++)
        for (int row = floor->slabs[i].top; row <= floor->slabs[i].bottom; row++)
            for (int column = floor->slabs[i].left; column <= floor->slabs[i].right; column++)
                floor->starts[row * floor->width + column]++;
    for (u32 square = 1; square <= squares; square++)
        floor->starts[square] += floor->starts[square - 1];
    floor->list = SDL_malloc((floor->starts[squares] + 1) * sizeof(*floor->list));
    // From the last on, each start coming down to where its square's list begins
    for (u32 i = floor->slabCount; floor->list && i-- > 0;)
        for (int row = floor->slabs[i].top; row <= floor->slabs[i].bottom; row++)
            for (int column = floor->slabs[i].left; column <= floor->slabs[i].right; column++)
                floor->list[--floor->starts[row * floor->width + column]] = i;
}

// How far under a point the ground is, up to most; -1 where there is none so near
static float Drop(Floor *floor, const float at[3], float most) {
    ReadFloor(floor);
    if (!floor->list || at[0] < floor->min[0] || at[0] > floor->max[0] || at[2] < floor->min[1] || at[2] > floor->max[1])
        return -1;
    float drop = most;
    bool found = false;
    const u32 *start = &floor->starts[Row(floor, at[2]) * floor->width + Column(floor, at[0])];
    for (u32 i = start[0]; i < start[1]; i++) {
        const Slab *slab = &floor->slabs[floor->list[i]];
        const float under = Over(slab, at);
        if (under > -0.01f && under < drop && IsOver(&floor->snapshot->objects[slab->object], at)) {
            drop = under;
            found = true;
        }
    }
    return found ? fmaxf(drop, 0) : -1;
}

// The same for anything that is drawn, for the few points of a place
static float DropOnto(const PcBwSnapshot *snapshot, const float at[3], float most) {
    float drop = most;
    bool found = false;
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        if (object->flags & PC_BW_OBJECT_HIDDEN || !IsOver(object, at))
            continue;
        for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3) {
            Slab slab;
            if (!ReadSlab(&snapshot->vertices[v], &slab))
                continue;
            const float under = Over(&slab, at);
            if (under > -0.01f && under < drop && !SeeThrough(snapshot, &snapshot->vertices[v])) {
                drop = under;
                found = true;
            }
        }
    }
    return found ? fmaxf(drop, 0) : -1;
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
        const float drop = DropOnto(snapshot, at, LIFT + over);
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
    float min[3] = { 1e30f, 1e30f, 1e30f }, max[3] = { -1e30f, -1e30f, -1e30f };
    for (u32 v = object->firstVertex; v < object->firstVertex + object->vertexCount; v++)
        for (int axis = 0; axis < 3; axis++) {
            min[axis] = fminf(min[axis], snapshot->vertices[v].clip[axis]);
            max[axis] = fmaxf(max[axis], snapshot->vertices[v].clip[axis]);
        }
    SDL_memcpy(object->min, min, sizeof(min));
    SDL_memcpy(object->max, max, sizeof(max));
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
    // The texture that was asked for last, and whether it has the rule's own name
    u32 texture;
    bool own;
} Taken;
static Taken TakeOut(PcBwSnapshot *snapshot, const PcBwRule *rule) {
    Taken taken = { 0 };
    // Every block of the map has its own copy of a texture
    u32 words[64], wordCount = 0;
    for (u32 i = 0; i < snapshot->textureNameCount; i++) {
        const char *name = snapshot->textureNames[i].name;
        bool wanted = Same(name, rule->name);
        for (u32 with = 0; with < PC_BW_RULE_NAMES && *rule->with[with]; with++)
            wanted |= Same(name, rule->with[with]);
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
        u32 left = 0, texture = 0;
        bool goes = false;
        for (u32 v = 0; v + 2 < object->vertexCount; v += 3) {
            PcGxVertex *triangle = &snapshot->vertices[object->firstVertex + v];
            if (!v || triangle->texture != texture) {
                texture = triangle->texture;
                goes = false;
                for (u32 word = 0; word < wordCount && !goes; word++)
                    goes = (texture & PC_BW_TEXTURE_BITS) == words[word];
            }
            if (goes) {
                SDL_memcpy(taken.vertices + taken.count, triangle, 3 * sizeof(*triangle));
                taken.count += 3;
            } else {
                if (left != v)
                    SDL_memcpy(&snapshot->vertices[object->firstVertex + left], triangle, 3 * sizeof(*triangle));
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

// Whether a triangle has the picture that gives the rule its name, and not one that goes with it
static bool IsOwn(const PcBwSnapshot *snapshot, const PcBwRule *rule, Taken *taken, const PcGxVertex *t) {
    if (t->texture != taken->texture) {
        taken->texture = t->texture;
        taken->own = IsTexture(snapshot, t, rule->name);
    }
    return taken->own;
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
    StandingTree *grown = Room(snapshot->trees, snapshot->treeCount, &snapshot->treeCapacity, sizeof(*grown));
    if (!grown)
        return;
    snapshot->trees = grown;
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
static void Trees(PcBwSnapshot *snapshot, const PcBwRule *rule, Taken *taken, Floor *floor) {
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
        if (!IsOwn(snapshot, rule, taken, paint) || !PcBwCard_Read(paint, &card))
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
            const float close = 0.3f * period * across;
            for (u32 i = 0; i < spotCount && !known; i++)
                known = fabsf(spots[i].at[0] - spot.at[0]) < close && fabsf(spots[i].at[2] - spot.at[2]) < close &&
                        hypotf(spots[i].at[0] - spot.at[0], spots[i].at[2] - spot.at[2]) < close && fabsf(spots[i].at[1] - spot.at[1]) < 20 * unit;
            // The end of a row, where the next one's trunk begins
            if (known || u - card.from[0] < 0.2f * width || card.to[0] - u < 0.2f * width)
                continue;
            Spot *grown = Room(spots, spotCount, &spotRoom, sizeof(*spots));
            if (!grown)
                break;
            spots = grown;
            spots[spotCount++] = spot;
            const float drop = Drop(floor, spot.at, LIFT);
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
static bool Boulder(PcBwSnapshot *snapshot, Floor *floor, const PcGxVertex *paint, const PcBwCard *card, int rim, bool surf) {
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
    rock.foot[1] -= fmaxf(Drop(floor, rock.foot, LIFT), 0);
    const float unit = sqrtf(card->across[0] * card->across[0] + card->across[1] * card->across[1] + card->across[2] * card->across[2]);
    PcBwRing rings[DOME + 3];
    const int foot = SDL_max(outline.bottom - rim, outline.top + 1);
    for (int i = 0; i < DOME; i++) {
        const float row = foot - rise[i] * (foot - outline.top) * 0.75f;
        // The rim follows the outline, so the rock reaches as far as the outline does that much lower
        const float reach = outline.reach[SDL_min((int)row + rim, outline.bottom)];
        rings[i] = (PcBwRing){ rise[i] * widest * unit * 0.8f, sqrtf(1 - rise[i] * rise[i]) * widest * unit, row + 0.5f,
                               fmaxf(reach * 0.88f * sqrtf(1 - rise[i] * rise[i]), 0.3f), i ? 0.10f : 0 };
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
static bool ReadCard(const PcBwSnapshot *snapshot, const PcBwRule *rule, Taken *taken, u32 v, PcBwCard *card) {
    PcBwCard other;
    const PcGxVertex *t = &taken->vertices[v];
    // A model's picture can be one that changes (the surf round a rock), which is not in the list of names every time
    return v + 5 < taken->count && (!rule->texture || IsOwn(snapshot, rule, taken, t)) && t[3].texture == t->texture && PcBwCard_Read(t, card) &&
           PcBwCard_Read(t + 3, &other) && SameCard(card, &other);
}

static float Length(const float way[3]) {
    return sqrtf(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
}

// How much a way in map space goes up: 1 upright, 0 level
static float Upward(const float way[3]) {
    return fabsf(way[1]) / fmaxf(sqrtf(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]), 1e-6f);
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
    // The first of the pieces and of the loose triangles that go with it at last, itself among them, and the next that goes
    // with the same one; -1 ends each
    int parts, loose, next;
    PcBwFence fence;
} Piece;

// A triangle of a row that is no rectangle's half, as where a rail's top is mitred at a corner, cut across every tile
// along it. Each part goes with the standing piece it lies over, for that one to be left out whole
typedef struct {
    PcGxVertex corners[3];
    int piece, next;
} Loose;

// All the fences of one kind on the map
enum { PIECE = 4 * PC_BW_TILE };
typedef struct {
    PcBwSnapshot *snapshot;
    const PcBwRule *rule;
    Floor *floor;
    Piece *pieces;
    Loose *loose;
    u32 count, room, looseCount, looseRoom;
    PcBwFencePaints paints;
    // The picture that was made a cut-out last, and that cut-out
    u32 solidOf, solid;
} Rows;

static bool AddLoose(Rows *rows, const PcGxVertex t[3]) {
    float min[3], max[3];
    Extent(t, min, max);
    const int axis = max[0] - min[0] > max[2] - min[2] ? 0 : 2;
    const float range[2] = { min[axis], max[axis] };
    const u32 cuts = SDL_max((u32)((range[1] - range[0]) / PC_BW_TILE + 0.5f), 1u);
    for (u32 i = 0; i < cuts; i++) {
        PcGxVertex half[4], part[5];
        const u32 left = PcBwShape_Cut(t, 3, axis, range[0] + (range[1] - range[0]) * i / cuts, true, half);
        const u32 corners = PcBwShape_Cut(half, left, axis, i + 1 < cuts ? range[0] + (range[1] - range[0]) * (i + 1) / cuts : range[1], false, part);
        for (u32 c = 2; c < corners; c++) {
            Loose *grown = Room(rows->loose, rows->looseCount, &rows->looseRoom, sizeof(*grown));
            if (!grown)
                return false;
            rows->loose = grown;
            rows->loose[rows->looseCount++] = (Loose){ { part[0], part[c - 1], part[c] }, -1, -1 };
        }
    }
    return true;
}

// How far along a piece, from 0 to 1, a place is
static float Along(const Piece *piece, const float at[3]) {
    const float(*ends)[3] = piece->ends, x = ends[1][0] - ends[0][0], z = ends[1][2] - ends[0][2];
    return SDL_clamp(((at[0] - ends[0][0]) * x + (at[2] - ends[0][2]) * z) / fmaxf(x * x + z * z, 1e-3f), 0.0f, 1.0f);
}

// The standing piece that is nearest to a place and reaches along it
static int Under(const Rows *rows, const float at[3], bool posts) {
    float nearest = PC_BW_TILE / 2;
    int found = -1;
    for (u32 i = 0; i < rows->count; i++) {
        const Piece *piece = &rows->pieces[i];
        const float(*ends)[3] = piece->ends;
        if (!piece->stands || (piece->post && !posts) || fabsf(piece->middle[1] - at[1]) > PIECE / 2)
            continue;
        // Most are further off than any that counts
        if (at[0] < fminf(ends[0][0], ends[1][0]) - PC_BW_TILE || at[0] > fmaxf(ends[0][0], ends[1][0]) + PC_BW_TILE ||
            at[2] < fminf(ends[0][2], ends[1][2]) - PC_BW_TILE || at[2] > fmaxf(ends[0][2], ends[1][2]) + PC_BW_TILE)
            continue;
        const float x = ends[1][0] - ends[0][0], z = ends[1][2] - ends[0][2], along = Along(piece, at);
        const float away = hypotf(at[0] - ends[0][0] - x * along, at[2] - ends[0][2] - z * along);
        if (away < nearest) {
            nearest = away;
            found = (int)i;
        }
    }
    return found;
}

// Whether two ends are further from each other than so much, in plan or in height
static bool Apart(const float a[3], const float b[3], float most) {
    return fabsf(a[0] - b[0]) > most || fabsf(a[2] - b[2]) > most || fabsf(a[1] - b[1]) > most || hypotf(a[0] - b[0], a[2] - b[2]) > most;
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
            if (Apart(at, to, near))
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
                    if (Apart(at, to, 1))
                        continue;
                    const float x = at[0] - off[0], z = at[2] - off[2], nextX = on[0] - to[0], nextZ = on[2] - to[2];
                    const float turn = (x * nextX + z * nextZ) / fmaxf(hypotf(x, z) * hypotf(nextX, nextZ), 1e-3f);
                    if (turn > -0.5f)
                        pieces[i].fence.ends[end] = turn > 0.5f ? sqrtf((1 - SDL_min(turn, 1.0f)) / (1 + turn)) : i < j ? 1 : -1;
                }
        }
}

// Draws a side of a post that is drawn round a corner over the ends of the rails: out by half their depth, away from where
// the other side goes, and on past the corner by as much, to meet that one
static void Wrap(Piece *side, int end, const float away[2]) {
    const float out = side->fence.depth / 2 + 0.05f, *a = side->card.across, *d = side->card.down;
    const int along = fabsf(a[1]) < fabsf(d[1]) ? 0 : 1;
    const float *way = along ? d : a, more = out / sqrtf(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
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
                if (Apart(at, to, 1))
                    continue;
                const float x = at[0] - off[0], z = at[2] - off[2], nextX = to[0] - on[0], nextZ = to[2] - on[2];
                const float length = hypotf(x, z), next = hypotf(nextX, nextZ);
                if (length < 1 || next < 1 || fabsf(x * nextX + z * nextZ) > 0.1f * length * next)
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
    const float(*ends)[3] = under->ends, along = Along(under, lying->middle);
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

// Cuts a picture into pieces between two repeats of it
static void AddPieces(Rows *rows, const PcGxVertex *paint, const PcBwCard *card) {
    const int length = Upward(card->down) > 0.5f || (Upward(card->across) < 0.5f && card->to[0] - card->from[0] > card->to[1] - card->from[1]) ? 0 : 1;
    const float *way = length ? card->down : card->across, *other = length ? card->across : card->down;
    const float unit = Length(way), whole = card->to[length] - card->from[length], tall = Length(other), wide = tall * 0.8f / unit;
    const u32 cuts = SDL_max((u32)(whole * unit / PIECE + 0.5f), 1u);
    const float period = (float)(length ? PcBwTexels_Height(paint->texture) : PcBwTexels_Width(paint->texture));
    const float step = ceilf(whole / cuts / period) * period;
    for (float from = card->from[length], to; from < card->to[length] - 0.01f; from = to) {
        to = fminf(floorf((from + step) / period + 0.5f) * period, card->to[length]);
        if (card->to[length] - to < period / 2)
            to = card->to[length];
        Piece *grown = Room(rows->pieces, rows->count, &rows->room, sizeof(*grown));
        if (!grown)
            break;
        rows->pieces = grown;
        Piece *piece = &rows->pieces[rows->count++];
        *piece = (Piece){ .card = *card, .paint = *paint, .stands = Upward(other) > 0.8f, .with = -1, .parts = -1, .loose = -1,
                          .fence = { .depth = rows->rule->amount } };
        piece->card.from[length] = from;
        piece->card.to[length] = to;
        // The plain boards round a fence's corners are its picture's post, drawn out to half a panel's width. A model has
        // half a panel there
        if (piece->stands && *rows->rule->with[0] && unit > 3 * tall) {
            float *axis = length ? piece->card.down : piece->card.across;
            for (int i = 0; i < 3; i++) {
                piece->card.origin[i] += axis[i] * from * (1 - wide);
                axis[i] *= wide;
            }
            piece->card.to[length] = to = from + (to - from) / wide;
        }
        piece->post = piece->stands && PcBwShape_IsPost(rows->snapshot, &piece->paint, &piece->card);
        for (int end = 0; end < 2; end++) {
            const float along = end ? to : from, middle = (card->from[!length] + card->to[!length]) / 2;
            PcBwCard_At(&piece->card, length ? middle : along, length ? along : middle, piece->ends[end]);
        }
        for (int i = 0; i < 3; i++)
            piece->middle[i] = (piece->ends[0][i] + piece->ends[1][i]) / 2;
    }
}

// Says of each piece and each loose triangle what it goes with. One that goes with a post goes with that post's rails
static void Gather(Rows *rows) {
    Piece *pieces = rows->pieces;
    for (u32 i = 0; i < rows->count; i++)
        if (!pieces[i].stands || pieces[i].post)
            pieces[i].with = Under(rows, pieces[i].middle, !pieces[i].stands);
    // From the last on, so that each list is in the order of the pieces
    for (u32 i = rows->count; i-- > 0;) {
        int head = (int)i;
        while (pieces[head].with >= 0)
            head = pieces[head].with;
        pieces[i].next = pieces[head].parts;
        pieces[head].parts = (int)i;
    }
    for (u32 i = 0; i < rows->looseCount; i++) {
        Loose *loose = &rows->loose[i];
        float at[3];
        for (int axis = 0; axis < 3; axis++)
            at[axis] = (loose->corners[0].clip[axis] + loose->corners[1].clip[axis] + loose->corners[2].clip[axis]) / 3;
        loose->piece = Under(rows, at, true);
        if (loose->piece < 0)
            PutBack(rows->snapshot, loose->corners, 3, rows->rule->name);
    }
    for (u32 i = rows->looseCount; i-- > 0;) {
        int head = rows->loose[i].piece;
        if (head < 0)
            continue;
        while (pieces[head].with >= 0)
            head = pieces[head].with;
        rows->loose[i].next = pieces[head].loose;
        pieces[head].loose = (int)i;
    }
}

// Gives each standing piece its top as the field draws it from above: the last that lies on it, or else the first on one like
// it, for the two are not always cut at the same places
static void FindTops(Rows *rows) {
    const Piece *first[2] = { NULL, NULL };
    for (u32 i = 0; i < rows->count; i++) {
        const Piece *lying = &rows->pieces[i];
        Piece *under = lying->with >= 0 ? &rows->pieces[lying->with] : NULL;
        if (lying->stands || !under || !IsTop(lying, under))
            continue;
        if (!first[under->post])
            first[under->post] = lying;
        under->fence.over = &lying->card;
        under->fence.above = Above(lying, under);
    }
    for (u32 i = 0; i < rows->count; i++) {
        Piece *piece = &rows->pieces[i];
        const Piece *lying = first[piece->post];
        if (!piece->stands || piece->fence.over || !lying)
            continue;
        piece->fence.over = &lying->card;
        piece->fence.above = Above(lying, &rows->pieces[lying->with]);
    }
}

// Makes the body of a piece that stands
static void StandPiece(Rows *rows, Piece *piece, const Piece *head, bool near) {
    PcBwSnapshot *snapshot = rows->snapshot;
    const float amount = rows->rule->amount;
    if (piece->post)
        Lean(piece, head);
    for (int axis = 0; axis < 3; axis += 2)
        piece->card.origin[axis] += piece->slid[axis];
    // The top that lies over it has its own place
    if (piece->corner)
        SDL_zeroa(piece->slid);
    if (!near || piece->corner) {
        PcBwShape_Flat(snapshot, &piece->paint, &piece->card);
        if (near)
            PcBwShape_Thick(snapshot, &piece->paint, &piece->inside, amount);
        return;
    }
    PcGxVertex paint = piece->paint;
    if (paint.texture != rows->solidOf) {
        rows->solidOf = paint.texture;
        rows->solid = PcBwTexels_CutOut(snapshot, paint.texture, paint.palette);
    }
    if (rows->solid)
        paint.texture = rows->solid;
    piece->fence.paints = &rows->paints;
    if (piece->post && piece != head) {
        piece->fence.yields[0] = true;
        piece->fence.carries = &head->card;
    }
    const u32 before = snapshot->vertexCount;
    if (!PcBwFence_Model(snapshot, &paint, &piece->card, &piece->fence, rows->rule->with[0])) {
        snapshot->vertexCount = before;
        PcBwShape_Thick(snapshot, &paint, &piece->card, amount);
    }
}

// Lays what is drawn from above: the shadow on the ground, and the top of a part onto that part, unless the piece has its own
static void LayPieces(Rows *rows, const Piece *head, float foot, float drop) {
    PcBwSnapshot *snapshot = rows->snapshot;
    for (int part = head->parts; part >= 0; part = rows->pieces[part].next) {
        Piece *lying = &rows->pieces[part];
        if (lying->stands)
            continue;
        const Piece *under = lying != head ? &rows->pieces[lying->with] : lying;
        if (lying != head && under->fence.capped && IsTop(lying, under))
            continue;
        for (int axis = 0; axis < 3; axis += 2)
            lying->card.origin[axis] += under->slid[axis];
        if (lying != head)
            lying->card.origin[1] += lying->middle[1] < foot + 3 ? 0.15f - fmaxf(Drop(rows->floor, lying->middle, LIFT), 0.15f)
                                                                 : Onto(&under->fence, lying->middle[1] - drop) - drop;
        PcBwShape_Flat(snapshot, &lying->paint, &lying->card);
    }
    for (int part = head->loose; part >= 0; part = rows->loose[part].next) {
        PcGxVertex *corners = rows->loose[part].corners;
        const PcBwFence *fence = &rows->pieces[rows->loose[part].piece].fence;
        const float low = Low(corners);
        // The top or the end of a piece that has its own
        if (fence->capped && (low > foot + 3 || High(corners) - low > 3))
            continue;
        const float down = low < foot + 3 ? fmaxf(Drop(rows->floor, corners[0].clip, LIFT), 0.15f) - 0.15f : drop - Onto(fence, low - drop);
        for (int corner = 0; corner < 3; corner++)
            corners[corner].clip[1] -= down;
        PcBwSnapshot_AddVertices(snapshot, corners, 3);
    }
}

static void Fences(PcBwSnapshot *snapshot, const PcBwRule *rule, Taken *taken, Floor *floor) {
    Rows rows = { .snapshot = snapshot, .rule = rule, .floor = floor };
    for (u32 v = 0; v + 2 < taken->count; v += 3) {
        const PcGxVertex *t = &taken->vertices[v];
        PcBwCard card;
        if (ReadCard(snapshot, rule, taken, v, &card)) {
            AddPieces(&rows, t, &card);
            v += 3;
            continue;
        }
        const u32 whole = rows.looseCount;
        if (!AddLoose(&rows, t)) {
            rows.looseCount = whole;
            PutBack(snapshot, t, 3, rule->name);
        }
    }
    Corners(rows.pieces, rows.count);
    Meet(rows.pieces, rows.count);
    Gather(&rows);
    FindTops(&rows);
    for (u32 i = 0; i < rows.count; i++) {
        Piece *head = &rows.pieces[i];
        if (head->with >= 0)
            continue;
        const u32 first = snapshot->vertexCount;
        const bool near = Away(snapshot, head->middle[0], head->middle[2]) < reach;
        // It goes down by the least that any part of it is over the ground: a rail is not drawn down to it
        float drop = LIFT, foot = 1e30f;
        for (int part = head->parts; part >= 0; part = rows.pieces[part].next) {
            const Piece *piece = &rows.pieces[part];
            if (!piece->stands)
                continue;
            const float at[3] = { piece->middle[0], 2 * piece->middle[1] - Top(&piece->card), piece->middle[2] }, over = Drop(floor, at, LIFT);
            foot = fminf(foot, at[1]);
            drop = over >= 0 ? fminf(drop, over) : drop;
        }
        if (drop == LIFT)
            drop = 0;
        for (int part = head->parts; part >= 0; part = rows.pieces[part].next)
            if (rows.pieces[part].stands) {
                rows.pieces[part].card.origin[1] -= drop;
                rows.pieces[part].inside.origin[1] -= drop;
            }
        for (int part = head->parts; part >= 0; part = rows.pieces[part].next)
            if (rows.pieces[part].stands)
                StandPiece(&rows, &rows.pieces[part], head, near);
        LayPieces(&rows, head, foot, drop);
        Keep(snapshot, first, rule->name);
    }
    SDL_free(rows.pieces);
    SDL_free(rows.loose);
}

static void Rocks(PcBwSnapshot *snapshot, const PcBwRule *rule, Taken *taken, Floor *floor) {
    for (u32 v = 0; v + 2 < taken->count; v += 3) {
        const PcGxVertex *triangle = &taken->vertices[v];
        PcBwCard card;
        const bool whole = ReadCard(snapshot, rule, taken, v, &card);
        u32 first = snapshot->vertexCount;
        if (whole && Boulder(snapshot, floor, triangle, &card, (int)rule->amount, !SDL_strcmp(rule->with[0], "surf")))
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
static float Lift(Floor *floor, const PcGxVertex t[3]) {
    float lift = -1;
    for (int corner = 0; corner < 4; corner++) {
        float at[3];
        for (int i = 0; i < 3; i++)
            at[i] = t[corner % 3].clip[i] * (corner < 3 ? 0.8f : 0) + (t[0].clip[i] + t[1].clip[i] + t[2].clip[i]) / 3 * (corner < 3 ? 0.2f : 1);
        const float drop = Drop(floor, at, LIFT);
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
static float Hang(Floor *floor, const PcBwObject *object, float most, float *foot) {
    const PcBwSnapshot *snapshot = floor->snapshot;
    float at[3] = { (object->min[0] + object->max[0]) / 2, 1e30f, (object->min[2] + object->max[2]) / 2 };
    // Its shadow lies over the ground by itself
    for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3) {
        const PcGxVertex *t = &snapshot->vertices[v];
        const float low = Low(t);
        if (low < at[1] && (High(t) - low > 1 || !SeeThrough(snapshot, t)))
            at[1] = low;
    }
    *foot = at[1];
    return at[1] < 1e29f && OnLand(&snapshot->grid, at[0], at[2]) ? Drop(floor, at, most) : -1;
}

// A thing that stands, by its place in the list, and what it goes down together with: things of one group have the place in
// their own list of the last of them. foot is its lowest height, hang how far that is over the ground, -1 where that cannot be
// told, and stands how far it may be where a row says that it stands, or else 0
typedef struct {
    u32 object, group;
    float foot, hang, stands;
    bool held;
} Standing;

static void Unite(Standing *all, u32 from, u32 to) {
    for (u32 member = 0; member <= to; member++)
        if (all[member].group == from)
            all[member].group = to;
}

// The next of a group from a place in the list on
static u32 Next(const Standing *all, u32 count, u32 group, u32 from) {
    while (from < count && all[from].group != group)
        from++;
    return from;
}

// Buildings that touch are one thing, a house with its door, and go down together by the least that any of them hangs
static void LowerBuildings(PcBwSnapshot *snapshot, Floor *floor) {
    Standing *all = SDL_malloc((snapshot->objectCount + 1) * sizeof(*all));
    u32 count = 0;
    for (u32 i = 0; all && i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        if (object->kind != PC_BW_BUILDING || IsMesh(object))
            continue;
        all[count] = (Standing){ .object = i, .group = count };
        all[count].hang = Hang(floor, object, LIFT, &all[count].foot);
        for (u32 before = 0; before < count; before++) {
            const PcBwObject *other = &snapshot->objects[all[before].object];
            bool touch = all[before].group != count;
            for (int axis = 0; axis < 3 && touch; axis++)
                touch = object->min[axis] <= other->max[axis] + 1 && object->max[axis] >= other->min[axis] - 1;
            if (touch)
                Unite(all, all[before].group, count);
        }
        count++;
    }
    for (u32 group = 0; group < count; group++) {
        float least = LIFT;
        bool known = false, stays = false;
        for (u32 i = Next(all, count, group, 0); i < count; i = Next(all, count, group, i + 1)) {
            const PcBwObject *object = &snapshot->objects[all[i].object];
            // A bridge, or a street of houses, is where the ground expects it
            stays |= fmaxf(object->max[0] - object->min[0], object->max[2] - object->min[2]) > 16 * PC_BW_TILE;
            if (all[i].hang >= 0) {
                least = fminf(least, all[i].hang);
                known = true;
            }
        }
        if (!known || stays || least <= 0)
            continue;
        for (u32 i = Next(all, count, group, 0); i < count; i = Next(all, count, group, i + 1)) {
            PcBwObject *object = &snapshot->objects[all[i].object];
            for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3)
                if (High(&snapshot->vertices[v]) > all[i].foot - 0.1f)
                    for (int corner = 0; corner < 3; corner++)
                        snapshot->vertices[v + corner].clip[1] -= least;
            Bound(snapshot, object);
        }
    }
    SDL_free(all);
}

// Whether a corner of a side has something of its own under it, as a counter's top has its base: a solid side that begins
// beside it and goes on down
static bool Borne(Floor *floor, const float at[3]) {
    enum { BESIDE = 4 };
    ReadFloor(floor);
    for (u32 i = 0; i < floor->sideCount; i++) {
        const Side *side = &floor->sides[i];
        if (side->min[0] < at[0] + BESIDE && side->max[0] > at[0] - BESIDE && side->min[2] < at[2] + BESIDE && side->max[2] > at[2] - BESIDE &&
            side->min[1] <= at[1] - 1 && side->max[1] >= at[1] - 1.5f)
            return true;
    }
    return false;
}

// Whether a triangle of the ground's mesh is a part of a piece that stands in it: the block is cut by what hangs together,
// and a lamp's post can be left with the ground
static bool Within(const PcGxVertex t[3], const PcBwObject *piece, float foot) {
    const float low = Low(t), high = High(t);
    bool within = low > foot - 0.1f && (high > foot + 1 || high - low > 0.1f);
    // A hedge's top reaches further out than its sides
    const float beyond = low > piece->max[1] - 2 ? 8 : 3;
    for (int corner = 0; corner < 3 && within; corner++)
        within = t[corner].clip[0] > piece->min[0] - beyond && t[corner].clip[0] < piece->max[0] + beyond &&
                 t[corner].clip[2] > piece->min[2] - beyond && t[corner].clip[2] < piece->max[2] + beyond && t[corner].clip[1] < piece->max[1] + 9;
    return within;
}

// Whether a builder makes something of a piece, and lets it down itself. built has the textures one makes something of
static bool Built(const PcBwSnapshot *snapshot, const PcBwRule *rules, u32 ruleCount, const bool *built, const PcBwObject *object, float *stands) {
    *stands = 0;
    for (u32 rule = 0; rule < ruleCount; rule++) {
        if (!Same(rules[rule].name, object->name))
            continue;
        if (rules[rule].builder != PC_BW_BUILD_STAND)
            return true;
        *stands = fmaxf(rules[rule].amount, LIFT);
    }
    u32 last = 0;
    for (u32 v = object->firstVertex; v < object->firstVertex + object->vertexCount; v += 3) {
        const u32 texture = snapshot->vertices[v].texture;
        if (v > object->firstVertex && texture == last)
            continue;
        last = texture;
        u32 name = 0;
        while (name < snapshot->textureNameCount && snapshot->textureNames[name].texture != (texture & PC_BW_TEXTURE_BITS))
            name++;
        if (name < snapshot->textureNameCount && built[name])
            return true;
    }
    return false;
}

// How far a piece of a block's mesh may be let down for it to stand on the ground, where nothing says that it is held up:
// it is over land, over the ground at every one of its lowest corners, not walked on, and no wall of the ground comes up to
// it. -1 where any of that is not so, or cannot be told: a single picture that is higher than wide is a drip, a window or a
// scroll as well as a post, light and dust are seen through, and what is higher than a tree is part of a building
static float Loosely(Floor *floor, const PcBwObject *piece, float foot) {
    enum { MOST = 96 };
    const PcBwSnapshot *snapshot = floor->snapshot;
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
        const float drop = OnLand(&snapshot->grid, at[0], at[2]) ? Drop(floor, at, LIFT) : -1;
        if (drop < 0 || Borne(floor, at))
            return -1;
        least = fminf(least, drop);
    }
    ReadFloor(floor);
    for (u32 i = 0; i < floor->sideCount; i++) {
        const Side *side = &floor->sides[i];
        bool beside = side->max[1] > foot + 1 && side->max[1] - side->min[1] > 1;
        for (int axis = 0; axis < 3 && beside; axis++)
            beside = side->min[axis] < piece->max[axis] + 1 && side->max[axis] > piece->min[axis] - 1;
        // A part of the piece that was left with the ground goes down with it
        if (beside && !Within(&snapshot->vertices[side->vertex], piece, foot))
            return -1;
    }
    return least;
}

// Whether two pieces are in one another's place
static bool Share(const PcBwObject *a, const PcBwObject *b) {
    const float x = fminf(a->max[0], b->max[0]) - fmaxf(a->min[0], b->min[0]) + 1;
    const float z = fminf(a->max[2], b->max[2]) - fmaxf(a->min[2], b->min[2]) + 1;
    if (x <= 1 || z <= 1 || a->min[1] > b->max[1] + LIFT || a->max[1] < b->min[1] - LIFT)
        return false;
    const float place = (a->max[0] - a->min[0] + 1) * (a->max[2] - a->min[2] + 1);
    const float other = (b->max[0] - b->min[0] + 1) * (b->max[2] - b->min[2] + 1);
    return x * z >= fminf(place, other) / 4;
}

// The pieces of the blocks' meshes that no builder makes something of
static u32 FindPieces(Floor *floor, const PcBwRule *rules, u32 ruleCount, Standing *all) {
    const PcBwSnapshot *snapshot = floor->snapshot;
    bool built[PC_BW_TEXTURE_NAMES] = { false };
    for (u32 rule = 0; rule < ruleCount; rule++)
        for (u32 i = 0; rules[rule].texture && rules[rule].builder < PC_BW_BUILD_STAND && *rules[rule].name && i < snapshot->textureNameCount; i++)
            built[i] |= Same(snapshot->textureNames[i].name, rules[rule].name);
    u32 count = 0;
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        Standing *own = &all[count];
        *own = (Standing){ .object = i, .group = count };
        if (object->kind != PC_BW_BUILDING || !IsMesh(object) || !object->vertexCount || Built(snapshot, rules, ruleCount, built, object, &own->stands))
            continue;
        own->hang = Hang(floor, object, fmaxf(own->stands, LIFT), &own->foot);
        for (u32 before = 0; before < count; before++)
            if (all[before].group != count && Share(object, &snapshot->objects[all[before].object]))
                Unite(all, all[before].group, count);
        count++;
    }
    return count;
}

// How far a group goes down, 0 where it stays; rubble: whether it is what lies about broken. Notes which of it are held up
static float Fall(Floor *floor, Standing *all, u32 count, u32 group, bool *rubble) {
    float least = LIFT, named = 1e30f, lowest = 1e30f;
    bool known = false, stays = false, stands = false, broken = false;
    for (u32 i = Next(all, count, group, 0); i < count; i = Next(all, count, group, i + 1))
        if (all[i].hang >= 0)
            lowest = fminf(lowest, all[i].foot);
    for (u32 i = Next(all, count, group, 0); i < count; i = Next(all, count, group, i + 1)) {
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
        const float drop = all[i].hang > 0.3f && !stays ? Loosely(floor, &floor->snapshot->objects[all[i].object], all[i].foot) : -1;
        stays |= drop < 0;
        least = fminf(least, drop);
    }
    // Rubble lies in the floor's own dirt a little, not on a corner of itself
    *rubble = stands && broken;
    const float drop = stands ? named + (*rubble ? 1.5f : 0) : least;
    return !known || (!stands && (stays || drop > LOOSE)) || drop <= 0 ? 0 : drop;
}

// Whether two triangles have a corner in common
static bool Joined(const PcGxVertex a[3], const PcGxVertex b[3]) {
    for (int i = 0; i < 9; i++) {
        const float *at = a[i / 3].clip, *by = b[i % 3].clip;
        if (fabsf(at[0] - by[0]) < 0.05f && fabsf(at[1] - by[1]) < 0.05f && fabsf(at[2] - by[2]) < 0.05f)
            return true;
    }
    return false;
}

// Lets down what was left with the ground of a group's pieces, once each, while the pieces are where they were. What would be torn
// from the rest of what it is a part of stays: the edge of a table that reaches over a stool. false, and nothing moves, where a
// piece is what holds that up: the table's leg
static bool LowerParts(PcBwSnapshot *snapshot, Floor *floor, const Standing *all, u32 count, u32 group, float drop) {
    // Where any of it can be: no part reaches out further than that (Within). And how high over the foot what stays has to be for
    // another to be torn from it: a side that reaches down is only pushed in
    enum { BEYOND = 8, CLEAR = 4, LEG = PC_BW_TILE / 2 };
    typedef struct {
        u32 vertex;
        bool goes;
    } Part;
    float min[2] = { 1e30f, 1e30f }, max[2] = { -1e30f, -1e30f }, foot = 1e30f, top = -1e30f;
    for (u32 i = Next(all, count, group, 0); i < count; i = Next(all, count, group, i + 1)) {
        const PcBwObject *piece = &snapshot->objects[all[i].object];
        top = all[i].held ? top : fmaxf(top, piece->max[1]);
        for (int axis = 0; axis < 2 && !all[i].held; axis++) {
            min[axis] = fminf(min[axis], piece->min[axis * 2] - BEYOND);
            max[axis] = fmaxf(max[axis], piece->max[axis * 2] + BEYOND);
        }
        foot = all[i].held ? foot : fminf(foot, all[i].foot - 0.1f);
    }
    Part *parts = SDL_malloc((snapshot->vertexCount / 3 + 1) * sizeof(*parts));
    u32 partCount = 0;
    for (u32 i = 0; parts && i < snapshot->objectCount; i++) {
        const PcBwObject *ground = &snapshot->objects[i];
        for (u32 v = ground->firstVertex; ground->kind == PC_BW_TERRAIN && v + 2 < ground->firstVertex + ground->vertexCount; v += 3) {
            const PcGxVertex *t = &snapshot->vertices[v];
            float low[3], high[3];
            Extent(t, low, high);
            if (high[1] <= foot || high[0] <= min[0] || low[0] >= max[0] || high[2] <= min[1] || low[2] >= max[1])
                continue;
            bool goes = false;
            for (u32 member = Next(all, count, group, 0); member < count && !goes; member = Next(all, count, group, member + 1))
                goes = !all[member].held && Within(t, &snapshot->objects[all[member].object], all[member].foot);
            if (goes || low[1] > foot + CLEAR)
                parts[partCount++] = (Part){ v, goes };
        }
    }
    // What is kept, the place it takes up
    float from[2] = { 1e30f, 1e30f }, to[2] = { -1e30f, -1e30f };
    for (bool more = true; more;) {
        more = false;
        for (u32 i = 0; i < partCount; i++) {
            const PcGxVertex *t = &snapshot->vertices[parts[i].vertex];
            // Only what is over the pieces is a part of something else
            const bool over = parts[i].goes && Low(t) > top - 1;
            bool torn = false;
            for (u32 by = 0; by < partCount && over && !torn; by++) {
                const PcGxVertex *other = &snapshot->vertices[parts[by].vertex];
                torn = !parts[by].goes && Low(other) > foot + CLEAR && Joined(t, other);
            }
            if (!torn)
                continue;
            float low[3], high[3];
            Extent(t, low, high);
            for (int axis = 0; axis < 2; axis++) {
                from[axis] = fminf(from[axis], low[axis * 2]);
                to[axis] = fmaxf(to[axis], high[axis * 2]);
            }
            parts[i].goes = false;
            more = true;
        }
    }
    // A fence under a roof's edge is no leg
    bool holds = !parts;
    for (u32 i = Next(all, count, group, 0); i < count && !holds; i = Next(all, count, group, i + 1)) {
        const PcBwObject *piece = &snapshot->objects[all[i].object];
        const float x = (piece->min[0] + piece->max[0]) / 2, z = (piece->min[2] + piece->max[2]) / 2;
        holds = !all[i].held && fmaxf(piece->max[0] - piece->min[0], piece->max[2] - piece->min[2]) < LEG && x > from[0] && x < to[0] && z > from[1] && z < to[1];
    }
    bool moved = false;
    for (u32 i = 0; i < partCount && !holds; i++) {
        for (int corner = 0; corner < 3 && parts[i].goes; corner++)
            snapshot->vertices[parts[i].vertex + corner].clip[1] -= drop;
        moved |= parts[i].goes;
    }
    if (moved)
        Forget(floor);
    SDL_free(parts);
    return !holds;
}

// Lets the pieces of the blocks' meshes that stand a little over the ground down to it. Pieces in one another's place are
// one thing, a cart and its wheels, and go together by the least that any of them hangs; if one of them stands already, or is
// held up, they all stay.
static void LowerPieces(PcBwSnapshot *snapshot, Floor *floor, const PcBwRule *rules, u32 ruleCount) {
    // One more than there are: an object is noted before it is known to be a piece
    Standing *all = SDL_malloc((snapshot->objectCount + 1) * sizeof(*all));
    const u32 count = all ? FindPieces(floor, rules, ruleCount, all) : 0;
    for (u32 group = 0; group < count; group++) {
        bool rubble;
        const float drop = Fall(floor, all, count, group, &rubble);
        if (drop <= 0)
            continue;
        // What lies beside rubble is other rubble
        if (!rubble && !LowerParts(snapshot, floor, all, count, group, drop))
            continue;
        for (u32 i = Next(all, count, group, 0); i < count; i = Next(all, count, group, i + 1)) {
            if (all[i].held)
                continue;
            PcBwObject *object = &snapshot->objects[all[i].object];
            for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3) {
                PcGxVertex *t = &snapshot->vertices[v];
                // Its shadow stays where it lies, and one that is level with its foot keeps a little over the ground
                const float high = High(t);
                const bool lies = high < all[i].foot + 0.1f && high - Low(t) < 0.1f;
                const float down = high <= all[i].foot - 0.1f ? 0 : lies ? fmaxf(drop - 0.15f, 0) : drop;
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
static void Seal(PcBwSnapshot *snapshot, Floor *floor) {
    enum { GAP = 5 };
    typedef struct {
        u32 vertex;
        float drop;
    } Edge;
    ReadFloor(floor);
    // Every corner is judged by the sides as they were, so that those that share it go down together
    Edge *edges = SDL_malloc((floor->sideCount * 3 + 1) * sizeof(*edges));
    u32 count = 0;
    for (u32 i = 0; edges && i < floor->sideCount; i++) {
        const PcGxVertex *t = &snapshot->vertices[floor->sides[i].vertex];
        const float low = floor->sides[i].min[1], high = floor->sides[i].max[1];
        for (int corner = 0; corner < 3 && high - low >= 2; corner++) {
            // From a little under it, past the faces it belongs to
            const float at[3] = { t[corner].clip[0], t[corner].clip[1] - 0.3f, t[corner].clip[2] };
            const float gap = t[corner].clip[1] < low + 0.1f && OnLand(&snapshot->grid, at[0], at[2]) ? Drop(floor, at, GAP) : -1;
            // A low step would show its picture twice
            if (gap > 0 && gap < (high - low) / 2 && !Borne(floor, t[corner].clip))
                edges[count++] = (Edge){ floor->sides[i].vertex + (u32)corner, gap + 0.3f };
        }
    }
    for (u32 i = 0; i < count; i++)
        snapshot->vertices[edges[i].vertex].clip[1] -= edges[i].drop;
    if (count)
        Forget(floor);
    SDL_free(edges);
}

// A picture that lies, and how far it is over the ground
typedef struct {
    u32 vertex;
    float lift;
} Lying;
// What can hold one in its place (Holds)
typedef struct {
    u32 texture;
    float min[2], max[2], low;
} Holder;

// Whether a triangle can hold a lying one of the same picture: it makes a steep wall, or lies where there is no ground
static bool CanHold(const PcGxVertex t[3], float high, bool grounded) {
    const float *a = t[0].clip, *b = t[1].clip, *c = t[2].clip;
    if (high <= 0.1f)
        return !grounded;
    const float x = (b[1] - a[1]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[1] - a[1]);
    const float y = (b[2] - a[2]) * (c[0] - a[0]) - (b[0] - a[0]) * (c[2] - a[2]);
    const float z = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
    return high >= 4 && y * y < x * x + z * z;
}

// Whether a level face has to stay where it is: the same picture makes a steep wall that touches it, as in a wood's dark
// inside, or goes on beside it where there is no ground to lay it on, as in a cave's mouth
static bool Holds(const Holder *holders, u32 count, const PcGxVertex floor[3]) {
    float min[3], max[3];
    Extent(floor, min, max);
    for (u32 i = 0; i < count; i++) {
        const Holder *by = &holders[i];
        if (by->texture == floor->texture && fabsf(by->low - min[1]) <= 4 && by->max[0] >= min[0] - 1 && by->min[0] <= max[0] + 1 &&
            by->max[1] >= min[2] - 1 && by->min[1] <= max[2] + 1)
            return true;
    }
    return false;
}

// What can hold any of the lying pictures. lying is in the order of the list, and so tells which triangles have ground under them
static u32 FindHolders(const PcBwSnapshot *snapshot, const Lying *lying, u32 count, Holder *holders) {
    // The pictures that count: far fewer than there are names
    u32 words[PC_BW_TEXTURE_NAMES], wordCount = 0, found = 0, next = 0;
    for (u32 i = 0; i < count; i++) {
        const u32 texture = snapshot->vertices[lying[i].vertex].texture;
        u32 word = 0;
        while (word < wordCount && words[word] != texture)
            word++;
        if (word == wordCount && lying[i].lift > 0.3f && wordCount < SDL_arraysize(words))
            words[wordCount++] = texture;
    }
    for (u32 i = 0; i < snapshot->objectCount && wordCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        u32 last = 0;
        bool counts = false;
        for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3) {
            const PcGxVertex *t = &snapshot->vertices[v];
            const bool grounded = next < count && lying[next].vertex == v;
            next += grounded;
            if (v == object->firstVertex || t->texture != last) {
                last = t->texture;
                counts = false;
                for (u32 word = 0; word < wordCount && !counts; word++)
                    counts = words[word] == last;
            }
            float min[3], max[3];
            if (!counts)
                continue;
            Extent(t, min, max);
            if (CanHold(t, max[1] - min[1], grounded))
                holders[found++] = (Holder){ last, { min[0], min[2] }, { max[0], max[2] }, min[1] };
        }
    }
    return found;
}

// The pictures that lie: a tenth of the way they were over the ground, in the order they lay
static void LayDown(PcBwSnapshot *snapshot, Floor *floor) {
    const u32 triangles = snapshot->vertexCount / 3 + 1;
    Lying *lying = SDL_malloc(triangles * sizeof(*lying));
    Holder *holders = SDL_malloc(triangles * sizeof(*holders));
    u32 count = 0, texture = 0;
    bool holes = HasHoles(snapshot, texture);
    for (u32 i = 0; lying && holders && i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        for (u32 v = object->firstVertex; object->kind != PC_BW_ACTOR && v + 2 < object->firstVertex + object->vertexCount; v += 3) {
            const PcGxVertex *t = &snapshot->vertices[v];
            if (High(t) - Low(t) > 0.1f)
                continue;
            if (t->texture != texture) {
                texture = t->texture;
                holes = HasHoles(snapshot, texture);
            }
            const u32 format = (texture >> 26) & 7;
            // Of a building only its shadow: a door's sill is where its wall is
            if (!(object->kind == PC_BW_TERRAIN ? holes || t->color[3] < 1 : format == 1 || format == 6) ||
                !OnLand(&snapshot->grid, (t[0].clip[0] + t[1].clip[0] + t[2].clip[0]) / 3, (t[0].clip[2] + t[1].clip[2] + t[2].clip[2]) / 3))
                continue;
            const float lift = Lift(floor, t);
            if (lift >= 0)
                lying[count++] = (Lying){ v, lift };
        }
    }
    const u32 held = lying && holders ? FindHolders(snapshot, lying, count, holders) : 0;
    // What holds is a copy, so each can go down at once. None is solid: the floor stays as it was read
    for (u32 i = 0; i < count; i++) {
        PcGxVertex *t = &snapshot->vertices[lying[i].vertex];
        if (lying[i].lift <= 0.3f || Holds(holders, held, t))
            continue;
        const float down = lying[i].lift * 0.9f;
        for (int corner = 0; corner < 3; corner++)
            t[corner].clip[1] -= down;
    }
    SDL_free(lying);
    SDL_free(holders);
}

void PcBwRebuild_Ground(PcBwSnapshot *snapshot, const PcBwRule *rules, u32 ruleCount) {
    Floor floor = { .snapshot = snapshot };
    FindWhole(snapshot);
    LayDown(snapshot, &floor);
    // Then what stands, without its shadow, which now is under its foot
    Seal(snapshot, &floor);
    LowerBuildings(snapshot, &floor);
    LowerPieces(snapshot, &floor, rules, ruleCount);
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        PcBwObject *object = &snapshot->objects[i];
        bool stretches = false;
        for (u32 rule = 0; rule < ruleCount && object->model >= PC_BW_PIECE; rule++)
            stretches |= rules[rule].builder == PC_BW_BUILD_STRETCH && Same(rules[rule].name, object->name);
        float foot;
        const float hang = stretches ? Hang(&floor, object, LIFT, &foot) : -1;
        for (u32 v = 0; hang > 0 && v < object->vertexCount; v++) {
            float *at = snapshot->vertices[object->firstVertex + v].clip;
            at[1] -= at[1] < foot + 0.1f ? hang : 0;
        }
        if (hang > 0)
            Bound(snapshot, object);
    }
    Forget(&floor);
}

void PcBwRebuild_Run(PcBwSnapshot *snapshot, const PcBwRule *rules, u32 ruleCount) {
    u32 before = snapshot->objectCount;
    Floor floor = { .snapshot = snapshot };
    for (u32 r = 0; r < ruleCount; r++) {
        const PcBwRule *rule = &rules[r];
        for (u32 i = 0; !rule->texture && i < before; i++)
            if (snapshot->objects[i].kind == PC_BW_BUILDING && !IsMesh(&snapshot->objects[i]) && Same(snapshot->objects[i].name, rule->name)) {
                if (rule->builder == PC_BW_BUILD_CLOSE) {
                    Close(snapshot, i);
                } else {
                    // A model that is nothing but a picture
                    const PcBwObject object = snapshot->objects[i];
                    Taken taken = { .vertices = SDL_malloc(object.vertexCount * sizeof(PcGxVertex)), .count = object.vertexCount };
                    if (!taken.vertices)
                        continue;
                    SDL_memcpy(taken.vertices, snapshot->vertices + object.firstVertex, object.vertexCount * sizeof(PcGxVertex));
                    snapshot->objects[i].vertexCount = 0;
                    Rocks(snapshot, rule, &taken, &floor);
                    SDL_free(taken.vertices);
                }
            }
        if (!rule->texture || rule->builder >= PC_BW_BUILD_STAND)
            continue;
        Taken taken = TakeOut(snapshot, rule);
        if (!taken.count) {
            SDL_free(taken.vertices);
            continue;
        }
        Forget(&floor);
        if (rule->builder == PC_BW_BUILD_TREE)
            Trees(snapshot, rule, &taken, &floor);
        else if (rule->builder == PC_BW_BUILD_FENCE)
            Fences(snapshot, rule, &taken, &floor);
        else
            Rocks(snapshot, rule, &taken, &floor);
        SDL_free(taken.vertices);
    }
    Forget(&floor);
    // What has nothing left of it goes
    u32 kept = 0;
    for (u32 i = 0; i < snapshot->objectCount; i++)
        if (snapshot->objects[i].vertexCount)
            snapshot->objects[kept++] = snapshot->objects[i];
    snapshot->objectCount = kept;
}
