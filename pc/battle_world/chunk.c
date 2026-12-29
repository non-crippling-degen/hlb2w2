// A chunk's mesh holds more than ground: most outdoor maps build their trees, signs and lamps into it. The battle
// treats those as objects (their bounds are kept clear, and one goes whole or not at all), so a chunk's triangles are
// joined into pieces by the corners they share, as Project Eidos's trees.c does, and the pieces that stand up from
// the ground and are no wider than a few squares become objects of their own. What lies over such a piece, as a
// tree's leaf layers and the shadow under it do, goes with it.
#include "world.h"
#include <SDL3/SDL.h>
#include <math.h>

typedef struct {
    float min[3], max[3];
    u32 triangles, group;
    bool stands;
} Piece;

static u32 Root(u32 *parent, u32 at) {
    while (parent[at] != at) {
        parent[at] = parent[parent[at]];
        at = parent[at];
    }
    return at;
}

static float Overlap(const Piece *a, const Piece *b) {
    float x = fminf(a->max[0], b->max[0]) - fmaxf(a->min[0], b->min[0]);
    float z = fminf(a->max[2], b->max[2]) - fmaxf(a->min[2], b->min[2]);
    return x > 0 && z > 0 ? x * z : 0;
}

static float Footprint(const Piece *piece) {
    return fmaxf(piece->max[0] - piece->min[0], 1) * fmaxf(piece->max[2] - piece->min[2], 1);
}

static float Area(const PcGxVertex *t) {
    float a[3], b[3];
    for (int axis = 0; axis < 3; axis++) {
        a[axis] = t[1].clip[axis] - t[0].clip[axis];
        b[axis] = t[2].clip[axis] - t[0].clip[axis];
    }
    float x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
    return sqrtf(x * x + y * y + z * z) / 2;
}

// A piece has no number of its own: the texture that covers the most of it says what it is
static u32 MainTexture(const PcGxVertex *vertices, u32 count) {
    struct {
        u32 texture;
        float area;
    } used[16] = { { 0, 0 } };
    u32 kinds = 0, best = 0;
    for (u32 v = 0; v + 2 < count; v += 3) {
        u32 texture = vertices[v].texture & PC_BW_TEXTURE_BITS, kind = 0;
        while (kind < kinds && used[kind].texture != texture)
            kind++;
        if (kind == SDL_arraysize(used))
            continue;
        if (kind == kinds)
            used[kinds++].texture = texture;
        used[kind].area += Area(&vertices[v]);
        if (used[kind].area > used[best].area)
            best = kind;
    }
    return used[best].texture;
}

// A board or a post of it that leans back toward the field's camera, so that it is read from above, is stood upright: at a
// battle's level view it is a slab that falls over. It turns about the ground, so that a board and its posts stay together. A
// picture without a thickness is not one, nor a flight of stairs or a ramp, which leads up to ground.
static void StandBoard(PcBwSnapshot *snapshot, PcBwObject *object) {
    const float thinnest = 1, thickest = 8, tall = 10, leans = 0.27f;
    PcGxVertex *vertices = snapshot->vertices + object->firstVertex;
    float y = 0, z = 0, yy = 0, yz = 0, low = 1e30f, high = -1e30f;
    const float count = (float)object->vertexCount;
    for (u32 v = 0; v < object->vertexCount; v++) {
        const float up = vertices[v].clip[1] - object->min[1], south = vertices[v].clip[2] - object->min[2];
        y += up / count, z += south / count, yy += up * up / count, yz += up * south / count;
    }
    const float slope = (yz - y * z) / fmaxf(yy - y * y, 0.01f);
    if (object->max[1] - object->min[1] < tall || fabsf(slope) < leans || fabsf(slope) > 1 / leans)
        return;
    const float x = (object->min[0] + object->max[0]) / 2, top = slope < 0 ? object->min[2] : object->max[2];
    const float ground = PcBwGrid_Height(&snapshot->grid, x, slope < 0 ? object->max[2] : object->min[2], object->min[1]);
    for (u32 v = 0; v < object->vertexCount; v++) {
        const float foot = vertices[v].clip[2] - slope * (vertices[v].clip[1] - ground);
        low = fminf(low, foot);
        high = fmaxf(high, foot);
    }
    if (high - low < thinnest || high - low > thickest || PcBwGrid_Height(&snapshot->grid, x, top, ground) > ground + tall / 2)
        return;
    for (u32 v = 0; v < object->vertexCount; v++)
        vertices[v].clip[2] -= slope * (vertices[v].clip[1] - ground);
    object->min[2] = low;
    object->max[2] = high;
}

u32 PcBwChunk_Split(PcBwSnapshot *snapshot, u32 objectIndex) {
    // How tall a piece must stand, how wide it may be, and how far over the ground it may begin
    const float tall = 10, widest = 6 * PC_BW_TILE, lifted = 2 * PC_BW_TILE;
    PcBwObject terrain = snapshot->objects[objectIndex];
    u32 triangles = terrain.vertexCount / 3, made = 0;
    if (triangles < 2)
        return 0;
    PcGxVertex *vertices = snapshot->vertices + terrain.firstVertex;
    u32 tableSize = 1;
    while (tableSize < triangles * 6)
        tableSize <<= 1;
    u32 *parent = SDL_malloc(triangles * sizeof(u32)), *table = SDL_malloc(tableSize * sizeof(u32));
    u32 *pieceOf = SDL_malloc(triangles * sizeof(u32));
    Piece *pieces = NULL;
    PcGxVertex *sorted = NULL;
    if (!parent || !table || !pieceOf)
        goto done;
    SDL_memset(table, 0xff, tableSize * sizeof(u32));
    for (u32 i = 0; i < triangles; i++)
        parent[i] = i;
    // Triangles that share a corner, to a quarter of a unit, are one piece
    for (u32 i = 0; i < triangles * 3; i++) {
        int key[3];
        for (int axis = 0; axis < 3; axis++)
            key[axis] = (int)floorf(vertices[i].clip[axis] * 4 + 0.5f);
        u32 hash = ((u32)key[0] * 73856093u) ^ ((u32)key[1] * 19349663u) ^ ((u32)key[2] * 83492791u);
        for (u32 slot = hash & (tableSize - 1);; slot = (slot + 1) & (tableSize - 1)) {
            if (table[slot] == 0xffffffff) {
                table[slot] = i;
                break;
            }
            const float *other = vertices[table[slot]].clip;
            if ((int)floorf(other[0] * 4 + 0.5f) == key[0] && (int)floorf(other[1] * 4 + 0.5f) == key[1] &&
                (int)floorf(other[2] * 4 + 0.5f) == key[2]) {
                u32 a = Root(parent, i / 3), b = Root(parent, table[slot] / 3);
                if (a != b)
                    parent[a] = b;
                break;
            }
        }
    }
    u32 pieceCount = 0;
    for (u32 i = 0; i < triangles; i++)
        if (Root(parent, i) == i)
            pieceOf[i] = pieceCount++;
    pieces = SDL_calloc(pieceCount, sizeof(Piece));
    sorted = SDL_malloc(terrain.vertexCount * sizeof(PcGxVertex));
    if (!pieces || !sorted)
        goto done;
    for (u32 i = 0; i < pieceCount; i++) {
        for (int axis = 0; axis < 3; axis++) {
            pieces[i].min[axis] = 1e30f;
            pieces[i].max[axis] = -1e30f;
        }
        pieces[i].group = i;
    }
    u32 largest = 0;
    for (u32 i = 0; i < triangles; i++) {
        Piece *piece = &pieces[pieceOf[Root(parent, i)]];
        piece->triangles++;
        for (u32 corner = 0; corner < 3; corner++)
            for (int axis = 0; axis < 3; axis++) {
                piece->min[axis] = fminf(piece->min[axis], vertices[i * 3 + corner].clip[axis]);
                piece->max[axis] = fmaxf(piece->max[axis], vertices[i * 3 + corner].clip[axis]);
            }
    }
    // The ground is the piece that covers the most of the chunk
    for (u32 i = 1; i < pieceCount; i++)
        if (Footprint(&pieces[i]) > Footprint(&pieces[largest]))
            largest = i;
    for (u32 i = 0; i < pieceCount; i++) {
        Piece *piece = &pieces[i];
        float ground = PcBwGrid_Height(&snapshot->grid, (piece->min[0] + piece->max[0]) / 2,
                                       (piece->min[2] + piece->max[2]) / 2, piece->min[1]);
        float width = fmaxf(piece->max[0] - piece->min[0], piece->max[2] - piece->min[2]);
        piece->stands = i != largest && width <= widest && piece->max[1] - ground >= tall &&
                        piece->min[1] - ground <= lifted && piece->max[1] - piece->min[1] >= tall / 2;
    }
    // Standing pieces in one another's place are one thing: a trunk and its crown, the cards of one tree
    for (bool joined = true; joined;) {
        joined = false;
        for (u32 a = 0; a < pieceCount; a++) {
            for (u32 b = a + 1; pieces[a].stands && b < pieceCount; b++) {
                if (!pieces[b].stands || pieces[a].group == pieces[b].group ||
                    Overlap(&pieces[a], &pieces[b]) < 0.25f * fminf(Footprint(&pieces[a]), Footprint(&pieces[b])))
                    continue;
                u32 from = pieces[b].group, to = pieces[a].group;
                for (u32 i = 0; i < pieceCount; i++)
                    if (pieces[i].group == from)
                        pieces[i].group = to;
                joined = true;
            }
        }
    }
    // What lies flat over or under a standing piece and within its place goes with it
    for (u32 flat = 0; flat < pieceCount; flat++) {
        Piece *piece = &pieces[flat];
        if (piece->stands || flat == largest ||
            fmaxf(piece->max[0] - piece->min[0], piece->max[2] - piece->min[2]) > widest)
            continue;
        for (u32 other = 0; other < pieceCount; other++) {
            if (pieces[other].stands && Overlap(piece, &pieces[other]) >= 0.6f * Footprint(piece)) {
                piece->group = pieces[other].group;
                piece->stands = true;
                break;
            }
        }
    }
    // The ground first, then each object's triangles together
    u32 count = 0;
    for (u32 i = 0; i < triangles; i++)
        if (!pieces[pieceOf[Root(parent, i)]].stands) {
            SDL_memcpy(sorted + count, vertices + i * 3, 3 * sizeof(PcGxVertex));
            count += 3;
        }
    snapshot->objects[objectIndex].vertexCount = count;
    for (u32 group = 0; group < pieceCount; group++) {
        u32 first = count;
        for (u32 i = 0; i < triangles; i++) {
            const Piece *piece = &pieces[pieceOf[Root(parent, i)]];
            if (piece->stands && piece->group == group) {
                SDL_memcpy(sorted + count, vertices + i * 3, 3 * sizeof(PcGxVertex));
                count += 3;
            }
        }
        if (count == first)
            continue;
        PcBwObject *object = PcBwSnapshot_AddObject(snapshot, PC_BW_BUILDING, PC_BW_PIECE + (objectIndex << 8) + made);
        if (!object)
            break;
        made++;
        object->firstVertex = terrain.firstVertex + first;
        object->vertexCount = count - first;
        SDL_strlcpy(object->name, PcBwSnapshot_TextureName(snapshot, MainTexture(sorted + first, count - first)),
                    sizeof(object->name));
        for (int axis = 0; axis < 3; axis++) {
            object->min[axis] = 1e30f;
            object->max[axis] = -1e30f;
        }
        for (u32 i = first; i < count; i++)
            for (int axis = 0; axis < 3; axis++) {
                object->min[axis] = fminf(object->min[axis], sorted[i].clip[axis]);
                object->max[axis] = fmaxf(object->max[axis], sorted[i].clip[axis]);
            }
    }
    // Where one of the objects could not be recorded, all of it stays the ground
    if (count == terrain.vertexCount) {
        SDL_memcpy(vertices, sorted, count * sizeof(PcGxVertex));
        for (u32 i = snapshot->objectCount - made; i < snapshot->objectCount; i++)
            StandBoard(snapshot, &snapshot->objects[i]);
    } else {
        snapshot->objects[objectIndex].vertexCount = terrain.vertexCount;
        snapshot->objectCount -= made;
        made = 0;
    }
done:
    SDL_free(parent);
    SDL_free(table);
    SDL_free(pieceOf);
    SDL_free(pieces);
    SDL_free(sorted);
    return made;
}
