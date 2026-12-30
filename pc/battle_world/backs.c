// The field's camera looks down from the south, and the map's things were modelled for that view alone: a house has no
// north wall, a tank is half a cylinder, a crate has three sides. A battle's low camera looks from anywhere and sees
// into them. Every thing of the map gets its missing sides here, by one rule and without a list of names:
//   - the corners of a thing are welded, and an edge that one face alone uses is open;
//   - a level cut through the thing at any height is a line that ends where it crosses an open edge. A face goes round
//     its corners against the clock, so one such end is where the line comes in and the other where it goes out; a wall
//     from an end to the nearest end of the other kind closes the cut, and has its front outside;
//   - under an open edge that does not stand, a wall hangs down to the edge under it, to the thing or to its foot;
//   - a wall is made only where looks through it from outside meet the inside of the thing's own faces first. Where
//     they meet a face from its front (the eaves over a porch) or nothing (a table, a parasol), where the thing is there
//     already, and where the field's camera saw the wall's front, nothing is missing. A part that lies in one plane is
//     a single picture: it has no inside and gets no sides.
// A thing that is round but for its back (a tank, a pipe: its sides turn steadily about one line, upright or level)
// gets its own faces once more instead, turned half about that line. The wall shows the picture of the side it starts
// from, texel for texel and at the same height, read back and forth over that side's own length so that nothing else of
// the texture comes into it, and is a little darker.
// The ground's own mesh is left as it is, but for its thin parts that hang clear of the ground (MendHanging).
#include "shapes.h"
#include <SDL3/SDL.h>
#include <math.h>

// Corners nearer than an eighth of a unit are one
static const float weld = 8;
// How much darker a side is that the field's light was never worked out for, and an underside
static const float shade = 0.85f, underShade = 0.6f;

typedef struct {
    float at[3][3], normal[3], low, high;
    // How far past its corners a look may still be taken to meet it (MeetsAny)
    float past;
    u32 corners[3];
    // Its first vertex among the thing's, or NONE for one made here
    u32 vertex, part;
    // No area; see-through, which has no sides of its own to give; and one of a part that lies all in one plane, a
    // single picture, which has no inside either
    bool flat, clear, picture;
} Face;

typedef struct {
    // The way its face goes along it
    u32 from, to, face;
} Edge;

static const u32 NONE = 0xffffffffu;

typedef struct {
    const PcBwSnapshot *snapshot;
    const PcGxVertex *vertices;
    Face *faces;
    u32 faceCount, faceRoom;
    float (*corners)[3];
    u32 cornerCount;
    Edge *open;
    u32 openCount;
    PcGxVertex *made;
    u32 madeCount, madeRoom;
    struct Ledge *ledges;
    u32 ledgeCount, ledgeRoom;
    // The parts that were made round, which get no walls, and those that were found not to be
    u32 round[16], roundCount, square[32], squareCount;
    // The faces that the looks of one question may meet (Missing), in their order
    u32 *near, nearRoom;
    // How low the thing goes
    float foot;
    // It is thin and has nothing close under it
    bool hangs, failed;
} Thing;

static float Dot(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void Cross(const float a[3], const float b[3], float out[3]) {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

static void Along(const float a[3], const float b[3], float part, float out[3]) {
    for (int i = 0; i < 3; i++)
        out[i] = a[i] + (b[i] - a[i]) * part;
}

static void SetFace(Face *face) {
    float e1[3], e2[3];
    for (int i = 0; i < 3; i++) {
        e1[i] = face->at[1][i] - face->at[0][i];
        e2[i] = face->at[2][i] - face->at[0][i];
    }
    Cross(e1, e2, face->normal);
    const float length = sqrtf(Dot(face->normal, face->normal));
    face->flat = length < 1e-3f;
    for (int i = 0; i < 3 && !face->flat; i++)
        face->normal[i] /= length;
    face->low = fminf(face->at[0][1], fminf(face->at[1][1], face->at[2][1]));
    face->high = fmaxf(face->at[0][1], fmaxf(face->at[1][1], face->at[2][1]));
    // MeetsAny lets each of a point's three shares of the face be under 0 by 1e-4 / length: that is so much of the
    // face's own size, and a little for the rounding
    float size = 0;
    for (int i = 0; i < 3; i++)
        size = fmaxf(size, fmaxf(fabsf(e1[i]), fmaxf(fabsf(e2[i]), fabsf(e2[i] - e1[i]))));
    face->past = 0.05f + (face->flat ? 0 : 4e-4f * size / length);
}

// Whether a face lets what is behind it show: glass, light and shadow, or a picture that is more holes than not where
// the face is. Such a face has no sides of its own to give
static bool SeeThrough(const PcBwSnapshot *snapshot, const PcGxVertex t[3]) {
    const u32 format = (t->texture >> 26) & 7;
    if (t->color[3] < 1 || format == 1 || format == 6)
        return true;
    if (!format || (format != 5 && format != 7 && !(t->texture & 1u << 29)))
        return false;
    // Its corners, drawn in a little, the middles of its edges and its own middle
    static const float spots[7][3] = { { 0.8f, 0.1f, 0.1f },   { 0.1f, 0.8f, 0.1f },   { 0.1f, 0.1f, 0.8f },
                                       { 0.45f, 0.45f, 0.1f }, { 0.1f, 0.45f, 0.45f }, { 0.45f, 0.1f, 0.45f },
                                       { 0.34f, 0.33f, 0.33f } };
    u32 holes = 0;
    for (u32 i = 0; i < SDL_arraysize(spots); i++) {
        const float u = t[0].uv[0] * spots[i][0] + t[1].uv[0] * spots[i][1] + t[2].uv[0] * spots[i][2];
        const float v = t[0].uv[1] * spots[i][0] + t[1].uv[1] * spots[i][1] + t[2].uv[1] * spots[i][2];
        holes += PcBwTexels_Alpha(snapshot, t->texture, (int)floorf(u), (int)floorf(v)) < 128;
    }
    return holes > SDL_arraysize(spots) / 2;
}

static u32 Root(u32 *parent, u32 at) {
    while (parent[at] != at) {
        parent[at] = parent[parent[at]];
        at = parent[at];
    }
    return at;
}

static void Free(Thing *thing) {
    SDL_free(thing->faces);
    SDL_free(thing->corners);
    SDL_free(thing->open);
    SDL_free(thing->made);
    SDL_free(thing->ledges);
    SDL_free(thing->near);
}

// An edge that is looked for among a thing's
typedef struct {
    // Its two corners, how many faces use it, and the last of them
    u32 low, high, face, uses;
} Side;
// The edges that one face alone uses. sides has size entries, all empty, and size is a power of two
static void FindOpen(Thing *thing, Side *sides, u32 size) {
    for (u32 f = 0; f < thing->faceCount; f++) {
        const Face *face = &thing->faces[f];
        for (u32 c = 0; c < 3; c++) {
            const u32 a = face->corners[c], b = face->corners[(c + 1) % 3], low = SDL_min(a, b), high = SDL_max(a, b);
            if (a == b)
                continue;
            u32 slot = (low * 73856093u ^ high * 19349663u) & (size - 1);
            while (sides[slot].uses && (sides[slot].low != low || sides[slot].high != high))
                slot = (slot + 1) & (size - 1);
            sides[slot] = (Side){ low, high, f, sides[slot].uses + 1 };
        }
    }
    for (u32 slot = 0; slot < size; slot++) {
        if (sides[slot].uses != 1)
            continue;
        const Face *face = &thing->faces[sides[slot].face];
        for (u32 c = 0; c < 3; c++) {
            const u32 a = face->corners[c], b = face->corners[(c + 1) % 3];
            if (SDL_min(a, b) == sides[slot].low && SDL_max(a, b) == sides[slot].high)
                thing->open[thing->openCount++] = (Edge){ a, b, sides[slot].face };
        }
    }
}

// Finds the parts that lie in one plane. leads has room for a number for each corner
static void FindPictures(Thing *thing, u32 *leads) {
    // A part by its first face, until a face of it lies another way
    const u32 bent = NONE - 1;
    for (u32 c = 0; c < thing->cornerCount; c++)
        leads[c] = NONE;
    for (u32 f = 0; f < thing->faceCount; f++) {
        const Face *face = &thing->faces[f];
        const u32 first = leads[face->part];
        if (first == NONE) {
            leads[face->part] = f;
        } else if (first != bent && !face->flat) {
            const Face *lead = &thing->faces[first];
            const float off[3] = { face->at[0][0] - lead->at[0][0], face->at[0][1] - lead->at[0][1],
                                   face->at[0][2] - lead->at[0][2] };
            if (lead->flat || fabsf(Dot(face->normal, lead->normal)) < 0.98f || fabsf(Dot(off, lead->normal)) > 0.3f)
                leads[face->part] = bent;
        }
    }
    for (u32 f = 0; f < thing->faceCount; f++) {
        Face *face = &thing->faces[f];
        face->picture = leads[face->part] != bent;
        face->clear |= face->picture;
    }
}

// Welds a run of triangles: its faces, their corners, the parts that hang together and the edges that are open
static bool Weld(Thing *thing, const PcBwSnapshot *snapshot, const PcGxVertex *vertices, u32 count) {
    const u32 faces = count / 3;
    u32 size = 16;
    while (size < faces * 8)
        size <<= 1;
    *thing = (Thing){ .snapshot = snapshot, .vertices = vertices, .faceRoom = faces * 2 + 64 };
    thing->faces = SDL_malloc(thing->faceRoom * sizeof(*thing->faces));
    thing->corners = SDL_malloc(faces * 3 * sizeof(*thing->corners));
    thing->open = SDL_malloc(faces * 3 * sizeof(*thing->open));
    u32 *table = SDL_malloc(size * sizeof(*table)), *parent = SDL_malloc(faces * 3 * sizeof(*parent));
    int(*keys)[3] = SDL_malloc(faces * 3 * sizeof(*keys));
    Side *sides = SDL_calloc(size, sizeof(*sides));
    const bool okay = thing->faces && thing->corners && thing->open && table && parent && keys && sides;
    if (okay) {
        SDL_memset(table, 0xff, size * sizeof(*table));
        for (u32 f = 0; f < faces; f++) {
            Face *face = &thing->faces[f];
            for (u32 c = 0; c < 3; c++) {
                const float *at = vertices[f * 3 + c].clip;
                const int key[3] = { (int)floorf(at[0] * weld + 0.5f), (int)floorf(at[1] * weld + 0.5f),
                                     (int)floorf(at[2] * weld + 0.5f) };
                u32 slot = ((u32)key[0] * 73856093u ^ (u32)key[1] * 19349663u ^ (u32)key[2] * 83492791u) & (size - 1);
                while (table[slot] != NONE && SDL_memcmp(keys[table[slot]], key, sizeof(key)))
                    slot = (slot + 1) & (size - 1);
                if (table[slot] == NONE) {
                    table[slot] = thing->cornerCount;
                    SDL_memcpy(keys[thing->cornerCount], key, sizeof(key));
                    SDL_memcpy(thing->corners[thing->cornerCount], at, sizeof(*thing->corners));
                    parent[thing->cornerCount] = thing->cornerCount;
                    thing->cornerCount++;
                }
                face->corners[c] = table[slot];
                SDL_memcpy(face->at[c], thing->corners[table[slot]], sizeof(face->at[c]));
            }
            SetFace(face);
            face->vertex = f * 3;
            face->clear = SeeThrough(snapshot, &vertices[f * 3]);
            parent[Root(parent, face->corners[1])] = Root(parent, face->corners[0]);
            parent[Root(parent, face->corners[2])] = Root(parent, face->corners[0]);
        }
        thing->faceCount = faces;
        thing->foot = 1e30f;
        for (u32 f = 0; f < faces; f++) {
            Face *face = &thing->faces[f];
            face->part = Root(parent, face->corners[0]);
            thing->foot = fminf(thing->foot, face->low);
        }
        FindOpen(thing, sides, size);
        FindPictures(thing, table);
    }
    SDL_free(table);
    SDL_free(parent);
    SDL_free(keys);
    SDL_free(sides);
    return okay;
}

// What a ray meets first of the thing's faces, from a little way along it up to most: how far, and whether it comes at
// the face from behind. way is one unit long. Of all the faces, or of some
typedef struct {
    const u32 *faces;
    u32 count;
} Some;
static bool MeetsAny(const Thing *thing, const Some *some, const float from[3], const float way[3], float most,
                     bool pictures, float *along, bool *behind) {
    // Not the face it starts from
    const float least = 0.03f;
    bool met = false;
    const u32 count = some ? some->count : thing->faceCount;
    for (u32 i = 0; i < count; i++) {
        const Face *face = &thing->faces[some ? some->faces[i] : i];
        if (face->flat || (face->picture && !pictures) || (way[1] == 0 && (from[1] < face->low || from[1] > face->high)))
            continue;
        const float facing = Dot(way, face->normal);
        if (fabsf(facing) < 1e-5f)
            continue;
        const float to[3] = { face->at[0][0] - from[0], face->at[0][1] - from[1], face->at[0][2] - from[2] };
        const float far = Dot(to, face->normal) / facing;
        if (far < least || far >= most)
            continue;
        // Within the face: on the same side of each of its edges
        bool within = true;
        for (int c = 0; c < 3 && within; c++) {
            const float *a = face->at[c], *b = face->at[(c + 1) % 3];
            const float edge[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] };
            const float spot[3] = { from[0] + way[0] * far - a[0], from[1] + way[1] * far - a[1],
                                    from[2] + way[2] * far - a[2] };
            float turn[3];
            Cross(edge, spot, turn);
            within = Dot(turn, face->normal) >= -1e-4f;
        }
        if (!within)
            continue;
        most = far;
        *along = far;
        *behind = facing > 0;
        met = true;
    }
    return met;
}

static bool Meets(const Thing *thing, const float from[3], const float way[3], float most, float *along, bool *behind) {
    return MeetsAny(thing, NULL, from, way, most, false, along, behind);
}

static PcGxVertex *Room(Thing *thing, u32 count) {
    if (thing->madeCount + count > thing->madeRoom) {
        const u32 room = thing->madeRoom * 2 + count + 96;
        PcGxVertex *grown = SDL_realloc(thing->made, room * sizeof(*grown));
        if (!grown) {
            thing->failed = true;
            return NULL;
        }
        thing->made = grown;
        thing->madeRoom = room;
    }
    thing->madeCount += count;
    return thing->made + thing->madeCount - count;
}

// One more face that hides, for the looks that come after it
static void Note(Thing *thing, const PcGxVertex t[3]) {
    if (thing->faceCount == thing->faceRoom) {
        const u32 room = thing->faceRoom * 2;
        Face *grown = SDL_realloc(thing->faces, room * sizeof(*grown));
        if (!grown)
            return;
        thing->faces = grown;
        thing->faceRoom = room;
    }
    Face *face = &thing->faces[thing->faceCount++];
    *face = (Face){ .vertex = NONE, .part = NONE };
    for (int c = 0; c < 3; c++)
        SDL_memcpy(face->at[c], t[c].clip, sizeof(face->at[c]));
    SetFace(face);
}

// Whose picture a wall shows: a face of the thing, the level way along that face in which the picture is read from
// where the wall starts, and how far it goes that way before it is read back
typedef struct {
    const PcGxVertex *face;
    float back[3], length, colour[3];
    // Read from the end the wall goes to instead
    bool turned;
    // A face that lies: one texel of it is all that shows
    bool plain;
} Paint;

// A point of a wall: where it is, the point of the painted face's plane at its height where the wall starts, and how
// far along the wall it is from there
typedef struct {
    float at[3], start[3], along;
} Spot;

// The texel a point of the painted face's plane has, on or off the face, and the light there, which stays within the
// face's own
static void Texel(const PcGxVertex *t, const float at[3], float uv[2], float colour[3]) {
    float e1[3], e2[3], w[3];
    for (int i = 0; i < 3; i++) {
        e1[i] = t[1].clip[i] - t[0].clip[i];
        e2[i] = t[2].clip[i] - t[0].clip[i];
        w[i] = at[i] - t[0].clip[i];
    }
    const float d11 = Dot(e1, e1), d12 = Dot(e1, e2), d22 = Dot(e2, e2), w1 = Dot(w, e1), w2 = Dot(w, e2);
    const float area = d11 * d22 - d12 * d12;
    const float b1 = area > 1e-9f ? (d22 * w1 - d12 * w2) / area : 0,
                b2 = area > 1e-9f ? (d11 * w2 - d12 * w1) / area : 0;
    for (int i = 0; i < 2; i++)
        uv[i] = t[0].uv[i] + b1 * (t[1].uv[i] - t[0].uv[i]) + b2 * (t[2].uv[i] - t[0].uv[i]);
    for (int i = 0; i < 3; i++) {
        const float a = t[0].color[i], b = t[1].color[i], c = t[2].color[i];
        colour[i] = SDL_clamp(a + b1 * (b - a) + b2 * (c - a), fminf(a, fminf(b, c)), fmaxf(a, fmaxf(b, c)));
    }
}

// The part of a polygon whose points are before or past a distance along the wall
static u32 Part(const Spot *from, u32 count, float at, bool past, Spot *to) {
    u32 made = 0;
    for (u32 i = 0; i < count; i++) {
        const Spot *a = &from[i], *b = &from[(i + 1) % count];
        const bool in = past ? a->along >= at : a->along <= at, next = past ? b->along >= at : b->along <= at;
        if (in)
            to[made++] = *a;
        if (in != next) {
            const float part = (at - a->along) / (b->along - a->along);
            Along(a->at, b->at, part, to[made].at);
            Along(a->start, b->start, part, to[made].start);
            to[made++].along = at;
        }
    }
    return made;
}

// Adds a flat piece of wall, its corners against the clock as seen from outside, cut where the picture turns back
static void Paste(Thing *thing, const Paint *paint, const Spot *spots, u32 count) {
    float least = 1e30f, most = -1e30f;
    for (u32 i = 0; i < count; i++) {
        least = fminf(least, spots[i].along);
        most = fmaxf(most, spots[i].along);
    }
    // No more lengths than a few: a long wall beside a short side reads past the side's end instead
    const float length = fmaxf(paint->length, most / 6);
    for (int turn = (int)floorf(least / length); turn * length < most; turn++) {
        Spot cut[8], piece[8];
        u32 corners = Part(spots, count, turn * length, true, cut);
        corners = Part(cut, corners, (turn + 1) * length, false, piece);
        for (u32 i = 1; i + 1 < corners; i++) {
            const Spot *of[3] = { &piece[0], &piece[i], &piece[i + 1] };
            PcGxVertex *t = Room(thing, 3);
            if (!t)
                return;
            for (int c = 0; c < 3; c++) {
                const float within = turn & 1 ? (turn + 1) * length - of[c]->along : of[c]->along - turn * length;
                float at[3];
                for (int axis = 0; axis < 3; axis++)
                    at[axis] = paint->plain ? paint->face->clip[axis] : of[c]->start[axis] + paint->back[axis] * within;
                t[c] = *paint->face;
                float light[3];
                Texel(paint->face, at, t[c].uv, light);
                SDL_memcpy(t[c].clip, of[c]->at, sizeof(of[c]->at));
                t[c].clip[3] = 1;
                t[c].polygon |= 0xc0;
                // The light along a pipe's side is what makes it look round
                for (int i = 0; i < 3; i++)
                    t[c].color[i] = thing->hangs ? light[i] : paint->colour[i];
                t[c].color[3] = 1;
            }
            Note(thing, t);
        }
    }
}

static bool Steep(const Face *face) {
    return !face->flat && !face->clear && fabsf(face->normal[1]) < 0.5f;
}

// The picture of a face for a wall that starts at one of its points and leaves it there
static Paint PaintOf(const Thing *thing, u32 index, const float start[3]) {
    const Face *face = &thing->faces[index];
    const PcGxVertex *t = &thing->vertices[face->vertex];
    Paint paint = { .face = t, .length = 1e30f };
    for (int i = 0; i < 3; i++)
        paint.colour[i] = (t[0].color[i] + t[1].color[i] + t[2].color[i]) / 3 * shade;
    const float up[3] = { 0, 1, 0 };
    Cross(face->normal, up, paint.back);
    const float level = sqrtf(Dot(paint.back, paint.back));
    if (level < 0.1f) {
        paint.plain = true;
        return paint;
    }
    float middle[3], to[3];
    for (int i = 0; i < 3; i++) {
        paint.back[i] /= level;
        middle[i] = (face->at[0][i] + face->at[1][i] + face->at[2][i]) / 3;
        to[i] = middle[i] - start[i];
    }
    if (Dot(to, paint.back) < 0)
        for (int i = 0; i < 3; i++)
            paint.back[i] = -paint.back[i];
    // As far as the same picture goes on in the face's plane
    float length = 0;
    for (u32 f = 0; f < thing->faceCount; f++) {
        const Face *other = &thing->faces[f];
        if (other->vertex == NONE || other->part != face->part || other->flat ||
            thing->vertices[other->vertex].texture != t->texture || Dot(other->normal, face->normal) < 0.98f)
            continue;
        const float off[3] = { other->at[0][0] - face->at[0][0], other->at[0][1] - face->at[0][1],
                               other->at[0][2] - face->at[0][2] };
        if (fabsf(Dot(off, face->normal)) > 0.5f)
            continue;
        for (int c = 0; c < 3; c++) {
            const float from[3] = { other->at[c][0] - start[0], other->at[c][1] - start[1],
                                    other->at[c][2] - start[2] };
            length = fmaxf(length, Dot(from, paint.back));
        }
    }
    if (length > 1)
        paint.length = length;
    return paint;
}

// A point of a face's plane taken up or down in that plane to a height
static void Lift(const float normal[3], const float at[3], float height, float out[3]) {
    const float steep = 1 - normal[1] * normal[1], rise = height - at[1];
    out[0] = at[0] - normal[0] * normal[1] / steep * rise;
    out[1] = height;
    out[2] = at[2] - normal[2] * normal[1] / steep * rise;
}

// The picture for a wall that no side of the thing leads up to: that of the nearest side that stands, one across the
// wall's own way before one along it (the front, with its door); a hanging part has no front, and its other side is
// what this one looks like. where gets the corner of it that the wall starts from
static Paint Borrow(const Thing *thing, const float out[3], const float near[3], u32 fallback, float where[3]) {
    u32 best = NONE, corner = 0;
    float least = 1e30f;
    for (u32 f = 0; f < thing->faceCount; f++) {
        const Face *face = &thing->faces[f];
        if (face->vertex == NONE || !Steep(face))
            continue;
        for (u32 c = 0; c < 3; c++) {
            const float away = hypotf(face->at[c][0] - near[0], face->at[c][2] - near[2]) +
                               fabsf(face->at[c][1] - near[1]) * 0.25f +
                               (fabsf(Dot(face->normal, out)) > 0.8f != thing->hangs ? 4096.0f : 0.0f);
            if (away < least) {
                least = away;
                best = f;
                corner = c;
            }
        }
    }
    if (best == NONE) {
        Paint paint = PaintOf(thing, fallback, near);
        paint.plain = true;
        SDL_memcpy(where, near, 3 * sizeof(float));
        return paint;
    }
    SDL_memcpy(where, thing->faces[best].at[corner], 3 * sizeof(float));
    return PaintOf(thing, best, where);
}

// An open edge that a level cut crosses, by its lower and its upper corner
typedef struct {
    u32 edge, part;
    const float *low, *high;
    // Its face goes down it: a level cut's line through the faces ends here, and begins at one whose face goes up
    bool down;
} Rail;

// An edge that a wall may hang from, the way its face goes along it, or that one may come down to
typedef struct Ledge {
    float from[3], to[3];
    // Its face, or NONE for the foot of a wall made here, which has its picture and where that starts at each end
    u32 face;
    Paint paint;
    float starts[2][3];
    // The top of a wall made here: nothing hangs from it
    bool top;
} Ledge;

static Ledge *AddLedge(Thing *thing) {
    if (thing->ledgeCount == thing->ledgeRoom) {
        const u32 room = thing->ledgeRoom * 2 + 64;
        Ledge *grown = SDL_realloc(thing->ledges, room * sizeof(*grown));
        if (!grown)
            return NULL;
        thing->ledges = grown;
        thing->ledgeRoom = room;
    }
    return &thing->ledges[thing->ledgeCount++];
}

static void RailAt(const Rail *rail, float height, float at[3]) {
    Along(rail->low, rail->high, (height - rail->low[1]) / (rail->high[1] - rail->low[1]), at);
    at[1] = height;
}

// The level way a wall from d to u faces, one unit long
static bool Outward(const float d[3], const float u[3], float out[3]) {
    out[0] = u[2] - d[2];
    out[1] = 0;
    out[2] = -(u[0] - d[0]);
    const float length = hypotf(out[0], out[2]);
    if (length < 1e-4f)
        return false;
    out[0] /= length;
    out[2] /= length;
    return true;
}

// The faces that a level look along a way, or back, may meet if it starts between four corners: as high as those, and
// not aside of them. All the looks of one wall are asked of these alone. False without the memory
static bool Near(Thing *thing, const float *const corners[4], const float way[3], Some *near) {
    if (thing->nearRoom < thing->faceCount) {
        SDL_free(thing->near);
        thing->near = SDL_malloc(thing->faceRoom * sizeof(*thing->near));
        thing->nearRoom = thing->near ? thing->faceRoom : 0;
        if (!thing->near)
            return false;
    }
    float low = 1e30f, high = -1e30f, left = 1e30f, right = -1e30f;
    for (int c = 0; c < 4; c++) {
        const float aside = (corners[c][0] - corners[0][0]) * way[2] - (corners[c][2] - corners[0][2]) * way[0];
        low = fminf(low, corners[c][1]);
        high = fmaxf(high, corners[c][1]);
        left = fminf(left, aside);
        right = fmaxf(right, aside);
    }
    u32 count = 0;
    for (u32 f = 0; f < thing->faceCount; f++) {
        const Face *face = &thing->faces[f];
        if (face->high < low - 0.05f || face->low > high + 0.05f)
            continue;
        float from = 1e30f, to = -1e30f;
        for (int c = 0; c < 3; c++) {
            const float aside = (face->at[c][0] - corners[0][0]) * way[2] - (face->at[c][2] - corners[0][2]) * way[0];
            from = fminf(from, aside);
            to = fmaxf(to, aside);
        }
        if (!face->flat && to >= left - 2 * face->past && from <= right + 2 * face->past)
            thing->near[count++] = f;
    }
    *near = (Some){ thing->near, count };
    return true;
}

// Where one of the looks through a wall starts: three heights at three places, or three places along a line
static void LookFrom(const float d0[3], const float d1[3], const float u1[3], const float u0[3], int look, bool just,
                     float from[3]) {
    float low[3], high[3];
    Along(d0, u0, 0.2f + 0.3f * (look % 3), low);
    Along(d1, u1, 0.2f + 0.3f * (look % 3), high);
    Along(low, high, just ? 0 : 0.2f + 0.3f * (look / 3), from);
}

// Whether a wall is missing, by its two feet and its two tops: level looks through all of it from outside meet the
// inside of the thing first. Not where they meet nothing (an arch to walk through, the air under a parasol) or a front
// (the eaves over a porch), nor where the thing's own faces lie in the wall's place already (a single picture), nor
// where a face shuts it right outside. just is for a first look, along a line under an edge: any inside there will do
static bool Missing(Thing *thing, const float d0[3], const float d1[3], const float u1[3], const float u0[3],
                    bool just) {
    float out[3], along;
    bool behind;
    const bool wider = hypotf(u0[0] - d0[0], u0[2] - d0[2]) > hypotf(u1[0] - d1[0], u1[2] - d1[2]);
    if (!Outward(wider ? d0 : d1, wider ? u0 : u1, out))
        return false;
    const float in[3] = { -out[0], 0, -out[2] };
    const float *corners[4] = { d0, d1, u1, u0 };
    Some near;
    const Some *some = Near(thing, corners, out, &near) ? &near : NULL;
    const int looks = just ? 3 : 9;
    int inside = 0, front = 0, there = 0, covered = 0;
    // A slab that hangs may lack the sides across from each other too, so that a look through it meets nothing
    for (int look = 0; look < looks && !thing->hangs; look++) {
        float from[3];
        LookFrom(d0, d1, u1, u0, look, just, from);
        if (MeetsAny(thing, some, from, in, 1e30f, false, &along, &behind))
            behind ? inside++ : front++;
        if (!just && inside + looks - 1 - look < 6)
            return false;
    }
    if (just && !thing->hangs && (!inside || inside < front))
        return false;
    for (int look = 0; look < looks; look++) {
        float from[3];
        LookFrom(d0, d1, u1, u0, look, just, from);
        const float before[3] = { from[0] + out[0] * 0.05f, from[1], from[2] + out[2] * 0.05f };
        // A panel of its own that fills the place; a window or a sign on it does not
        if (!MeetsAny(thing, some, before, in, 0.1f, true, &along, &behind))
            continue;
        covered++;
        there += MeetsAny(thing, some, before, in, 0.1f, false, &along, &behind);
        if (there > 1 || (!just && covered > 5))
            return false;
    }
    float low[3], high[3], from[3];
    Along(d0, u0, 0.5f, low);
    Along(d1, u1, 0.5f, high);
    Along(low, high, 0.5f, from);
    return !(MeetsAny(thing, some, from, out, 1, false, &along, &behind) && !behind);
}

static int SDLCALL Rising(const void *a, const void *b) {
    const float x = *(const float *)a, y = *(const float *)b;
    return (x > y) - (x < y);
}

typedef struct {
    float apart;
    u32 d, u;
} Pair;
static int SDLCALL Nearest(const void *a, const void *b) {
    const Pair *x = a, *y = b;
    return (x->apart > y->apart) - (x->apart < y->apart);
}

// The third corner of an open edge's face, which is where the face lies as seen from the edge
static const float *Beside(const Thing *thing, const Edge *edge) {
    const Face *face = &thing->faces[edge->face];
    for (int c = 0; c < 3; c++)
        if (face->corners[c] != edge->from && face->corners[c] != edge->to)
            return face->at[c];
    return face->at[0];
}

// Whether a point lies on a face
static bool On(const Face *face, const float at[3], float within) {
    const float to[3] = { at[0] - face->at[0][0], at[1] - face->at[0][1], at[2] - face->at[0][2] };
    if (face->flat || fabsf(Dot(to, face->normal)) > within)
        return false;
    for (int c = 0; c < 3; c++) {
        const float *a = face->at[c], *b = face->at[(c + 1) % 3];
        const float edge[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] },
                    spot[3] = { at[0] - a[0], at[1] - a[1], at[2] - a[2] };
        float turn[3];
        Cross(edge, spot, turn);
        const float inside = Dot(turn, face->normal);
        if (inside < 0 && inside < -within * sqrtf(Dot(edge, edge)))
            return false;
    }
    return true;
}

// Whether an open edge is shut all the same: it runs along another face of the thing, as a wall's end against a porch
static bool Shut(const Thing *thing, const Edge *edge) {
    const float *a = thing->corners[edge->from], *b = thing->corners[edge->to];
    const float middle[3] = { (a[0] + b[0]) / 2, (a[1] + b[1]) / 2, (a[2] + b[2]) / 2 };
    for (u32 f = 0; f < thing->faceCount; f++) {
        const Face *face = &thing->faces[f];
        if (!On(face, middle, 0.15f))
            continue;
        bool shares = f == edge->face;
        for (int c = 0; c < 3; c++)
            shares |= face->corners[c] == edge->from || face->corners[c] == edge->to;
        if (!shares)
            return true;
    }
    return false;
}

// One height's worth of a wall between two rails, from d to u
static void Band(Thing *thing, const Rail *down, const Rail *up, float low, float high) {
    float d0[3], d1[3], u0[3], u1[3], out[3];
    RailAt(down, low, d0);
    RailAt(down, high, d1);
    RailAt(up, low, u0);
    RailAt(up, high, u1);
    const float w0 = hypotf(u0[0] - d0[0], u0[2] - d0[2]), w1 = hypotf(u1[0] - d1[0], u1[2] - d1[2]);
    if (!Outward(w0 > w1 ? d0 : d1, w0 > w1 ? u0 : u1, out))
        return;
    // The picture of the side it starts from, or of the one it goes to, if that stands; else the nearest that does
    const u32 sides[2] = { thing->open[down->edge].face, thing->open[up->edge].face };
    const bool turned = !Steep(&thing->faces[sides[0]]) && Steep(&thing->faces[sides[1]]);
    const bool own = Steep(&thing->faces[sides[turned]]);
    float where[3], starts[2][3];
    const Paint paint = own ? PaintOf(thing, sides[turned], turned ? u0 : d0) : Borrow(thing, out, d0, sides[0], where);
    for (int end = 0; end < 2; end++) {
        if (own)
            SDL_memcpy(starts[end], turned ? (end ? u1 : u0) : (end ? d1 : d0), sizeof(starts[end]));
        else if (!paint.plain)
            Lift(thing->faces[(u32)(paint.face - thing->vertices) / 3].normal, where, end ? high : low, starts[end]);
        else
            SDL_memcpy(starts[end], where, sizeof(where));
    }
    Spot wall[4] = { { .along = turned ? w0 : 0 },
                     { .along = turned ? w1 : 0 },
                     { .along = turned ? 0 : w1 },
                     { .along = turned ? 0 : w0 } };
    SDL_memcpy(wall[0].at, d0, sizeof(d0));
    SDL_memcpy(wall[1].at, d1, sizeof(d1));
    SDL_memcpy(wall[2].at, u1, sizeof(u1));
    SDL_memcpy(wall[3].at, u0, sizeof(u0));
    for (int c = 0; c < 4; c++)
        SDL_memcpy(wall[c].start, starts[c == 1 || c == 2], sizeof(wall[c].start));
    Paste(thing, &paint, wall, 4);
    // More may hang from its foot, and what hangs over it comes down to its top
    Ledge *foot = AddLedge(thing);
    if (foot) {
        *foot = (Ledge){ .face = NONE, .paint = paint };
        SDL_memcpy(foot->from, u0, sizeof(u0));
        SDL_memcpy(foot->to, d0, sizeof(d0));
        // Where the picture is read from at the wall's start, and what that is at its other end
        SDL_memcpy(foot->starts[0], starts[0], sizeof(starts[0]));
        foot->paint.turned = turned;
    }
    Ledge *top = AddLedge(thing);
    if (top) {
        *top = (Ledge){ .face = NONE, .top = true };
        SDL_memcpy(top->from, d1, sizeof(d1));
        SDL_memcpy(top->to, u1, sizeof(u1));
    }
}

// How high the ground is under a point, or far below where there is none
static float Ground(const PcBwSnapshot *snapshot, const float at[3]) {
    float highest = -1e30f;
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        if (object->kind != PC_BW_TERRAIN || (object->flags & PC_BW_OBJECT_HIDDEN) || at[0] < object->min[0] ||
            at[0] > object->max[0] || at[2] < object->min[2] || at[2] > object->max[2])
            continue;
        for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3) {
            const float *a = snapshot->vertices[v].clip, *b = snapshot->vertices[v + 1].clip,
                        *c = snapshot->vertices[v + 2].clip;
            const float area = (b[0] - a[0]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[0] - a[0]);
            if (fabsf(area) < 1e-6f)
                continue;
            const float overS = (at[0] - a[0]) * (c[2] - a[2]) - (at[2] - a[2]) * (c[0] - a[0]);
            const float overT = (b[0] - a[0]) * (at[2] - a[2]) - (b[2] - a[2]) * (at[0] - a[0]);
            // Most triangles are elsewhere, which their signs tell without a division
            const float sign = area < 0 ? -1 : 1;
            if ((overS * sign < 0) | (overT * sign < 0))
                continue;
            const float s = overS / area, t = overT / area;
            if (s + t > 1)
                continue;
            const float height = a[1] + s * (b[1] - a[1]) + t * (c[1] - a[1]);
            if (height < at[1])
                highest = fmaxf(highest, height);
        }
    }
    return highest;
}

// A line that a part is round about: where it is at two places along the way it goes, since a can may lean
typedef struct {
    float way[3], at[2][3], along[2];
} Line;

// A point turned half about a line: what lies along it stays, the rest goes to the other side
static void Turn(const Line *line, const float at[3], float out[3]) {
    const float along = Dot(at, line->way), part = (along - line->along[0]) / (line->along[1] - line->along[0]);
    for (int i = 0; i < 3; i++) {
        const float centre = line->at[0][i] + (line->at[1][i] - line->at[0][i]) * part;
        out[i] = 2 * (centre + line->way[i] * along) - at[i];
    }
}

// A part that may be round: the way its line goes, the way its faces look, on the whole, and the way across both; where
// it begins and ends along the line; and the line
typedef struct {
    u32 part;
    float axis[3], mean[3], across[3], ends[2], radius;
    Line line;
} Bend;

// Whether a face goes along the line, and has a side to it
static bool GoesAlong(const Bend *bend, const Face *face) {
    return face->part == bend->part && !face->flat && !face->clear && !(fabsf(Dot(face->normal, bend->axis)) > 0.5f);
}

// Finds the line, which goes through where the part is widest across the way its faces look, at its one end and at its
// other: between the two open rims of half a round, and further to the front the more of the round there is
static bool FindLine(const Thing *thing, Bend *bend) {
    const float *axis = bend->axis;
    float *mean = bend->mean, *ends = bend->ends;
    u32 sides = 0;
    ends[0] = 1e30f;
    ends[1] = -1e30f;
    for (u32 f = 0; f < thing->faceCount; f++) {
        const Face *face = &thing->faces[f];
        if (face->part != bend->part || face->flat)
            continue;
        for (int c = 0; c < 3; c++) {
            ends[0] = fminf(ends[0], Dot(face->at[c], axis));
            ends[1] = fmaxf(ends[1], Dot(face->at[c], axis));
        }
        if (!GoesAlong(bend, face))
            continue;
        sides++;
        for (int i = 0; i < 3; i++)
            mean[i] += face->normal[i] - axis[i] * Dot(face->normal, axis);
    }
    const float length = sqrtf(Dot(mean, mean)), run = ends[1] - ends[0];
    // They look one way more than the other: a whole ring has no back to give
    if (sides < 3 || length < 1.5f || run < 1)
        return false;
    for (int i = 0; i < 3; i++)
        mean[i] /= length;
    Cross(axis, mean, bend->across);
    Line *line = &bend->line;
    line->along[0] = ends[0] + run / 8;
    line->along[1] = ends[1] - run / 8;
    SDL_memcpy(line->way, axis, sizeof(line->way));
    for (int end = 0; end < 2; end++) {
        float reach[2] = { 1e30f, -1e30f }, depth = 0;
        u32 reached = 0;
        for (int pass = 0; pass < 2; pass++)
            for (u32 f = 0; f < thing->faceCount; f++)
                for (int c = 0; c < 3 && thing->faces[f].part == bend->part; c++) {
                    const float *corner = thing->faces[f].at[c], at = Dot(corner, bend->across);
                    if (fabsf(Dot(corner, axis) - line->along[end]) > run / 8) {
                        continue;
                    } else if (!pass) {
                        reach[0] = fminf(reach[0], at);
                        reach[1] = fmaxf(reach[1], at);
                    } else if (at < reach[0] + 0.15f || at > reach[1] - 0.15f) {
                        depth += Dot(corner, mean);
                        reached++;
                    }
                }
        if (!reached || reach[1] - reach[0] < 1)
            return false;
        bend->radius = fmaxf(bend->radius, (reach[1] - reach[0]) / 2);
        for (int i = 0; i < 3; i++)
            line->at[end][i] = bend->across[i] * (reach[0] + reach[1]) / 2 + mean[i] * depth / reached;
    }
    return true;
}

// Whether the faces that look away from the line (a can has an inner wall too) are narrow for how far from it they are,
// and turn about it by small steps over a third of the way round or more. They are looked at between two places along
// it
static bool Steady(const Thing *thing, const Bend *bend, float from, float to) {
    enum { SIDES = 256 };
    float angles[SIDES];
    u32 sides = 0;
    for (u32 f = 0; f < thing->faceCount; f++) {
        const Face *face = &thing->faces[f];
        if (!GoesAlong(bend, face))
            continue;
        float middle[3], turned[3], off[3];
        for (int i = 0; i < 3; i++)
            middle[i] = (face->at[0][i] + face->at[1][i] + face->at[2][i]) / 3;
        Turn(&bend->line, middle, turned);
        for (int i = 0; i < 3; i++)
            off[i] = (middle[i] - turned[i]) / 2;
        const float away = Dot(off, face->normal), along = Dot(middle, bend->axis);
        if (away < 0.1f * sqrtf(Dot(off, off)) || along < from || along > to)
            continue;
        float wide[3], width[2] = { 1e30f, -1e30f };
        Cross(bend->axis, face->normal, wide);
        for (int c = 0; c < 3; c++) {
            width[0] = fminf(width[0], Dot(face->at[c], wide));
            width[1] = fmaxf(width[1], Dot(face->at[c], wide));
        }
        if (width[1] - width[0] > 1.3f * away || sides == SIDES)
            return false;
        angles[sides++] = SDL_atan2f(Dot(face->normal, bend->across), Dot(face->normal, bend->mean));
    }
    if (sides < 3)
        return false;
    SDL_qsort(angles, sides, sizeof(*angles), Rising);
    const float step = 1.1f, least = 2.0f, pi = 3.14159265f;
    // The widest step from one face to the next is over the open back, and no other is wide
    float widest = angles[0] + 2 * pi - angles[sides - 1], next = 0;
    for (u32 i = 1; i < sides; i++) {
        const float gap = angles[i] - angles[i - 1];
        if (gap > widest) {
            next = widest;
            widest = gap;
        } else if (gap > next) {
            next = gap;
        }
    }
    return !(next > step || 2 * pi - widest < least || widest < step * 1.2f);
}

// Whether a point lies on the part
static bool OnPart(const Thing *thing, u32 faces, u32 part, const float at[3], float within) {
    for (u32 f = 0; f < faces; f++)
        if (thing->faces[f].part == part && On(&thing->faces[f], at, within))
            return true;
    return false;
}

// Whether there is room for the other half where the line is: the part's open rims, turned about it, lie on the part
// again, and a pipe that lies has open air under it
static bool Fits(const Thing *thing, const Bend *bend) {
    const Line *line = &bend->line;
    const float *axis = bend->axis;
    for (u32 i = 0; i < thing->openCount; i++) {
        const Edge *edge = &thing->open[i];
        const float *a = thing->corners[edge->from], *b = thing->corners[edge->to];
        const float rim[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] },
                    middle[3] = { (a[0] + b[0]) / 2, (a[1] + b[1]) / 2, (a[2] + b[2]) / 2 };
        if (thing->faces[edge->face].part != bend->part || fabsf(Dot(rim, axis)) < 0.9f * sqrtf(Dot(rim, rim)))
            continue;
        float turned[3];
        Turn(line, middle, turned);
        if (!OnPart(thing, thing->faceCount, bend->part, turned, 0.3f))
            return false;
    }
    // Nothing of the thing, and no ground that its other half would go into
    const float run = bend->ends[1] - bend->ends[0];
    for (int look = 0; look < 3 && axis[1] == 0; look++) {
        const float along = bend->ends[0] + run * (0.2f + 0.3f * look),
                    back[3] = { -bend->mean[0], -bend->mean[1], -bend->mean[2] };
        float under[3], far;
        bool behind;
        for (int i = 0; i < 3; i++)
            under[i] = line->at[0][i] + (line->at[1][i] - line->at[0][i]) * (along - line->along[0]) /
                                            (line->along[1] - line->along[0]) +
                       axis[i] * along + back[i] * 0.1f;
        const float over[3] = { under[0], under[1] + bend->radius, under[2] };
        if (Meets(thing, under, back, bend->radius * 1.2f, &far, &behind) ||
            Ground(thing->snapshot, over) > under[1] - bend->radius - 0.5f)
            return false;
    }
    return true;
}

// Makes a part round that is round but for its back, as a tank and a pipe are and a crate or a house is not. Each face
// is made once more, turned half about the line, where the part is not there already. The line goes the way given; the
// back is open between two places along it, and there the faces are looked at
static bool Round(Thing *thing, u32 part, const float axis[3], float from, float to) {
    Bend bend = { .part = part, .axis = { axis[0], axis[1], axis[2] } };
    if (!FindLine(thing, &bend) || !Steady(thing, &bend, from, to) || !Fits(thing, &bend))
        return false;
    const u32 faces = thing->faceCount;
    for (u32 f = 0; f < faces && !thing->failed; f++) {
        const Face *face = &thing->faces[f];
        if (face->part != part || face->flat || face->vertex == NONE)
            continue;
        PcGxVertex t[3];
        float middle[3] = { 0, 0, 0 };
        for (int c = 0; c < 3; c++) {
            t[c] = thing->vertices[face->vertex + c];
            Turn(&bend.line, face->at[c], t[c].clip);
            // The under half of a pipe that lies has the picture of its lit top at the bottom: it goes darker down to
            // there, and is as light as the half over it where they meet
            const float down = (face->at[c][1] - t[c].clip[1]) / (2 * bend.radius),
                        dark = axis[1] == 0 ? 1 - 0.6f * fminf(fmaxf(down, 0), 1) : shade;
            for (int i = 0; i < 3; i++) {
                middle[i] += t[c].clip[i] / 3;
                t[c].color[i] *= dark;
            }
            t[c].polygon |= 0xc0;
        }
        // Not where the part is whole already, as a lid is
        PcGxVertex *made = OnPart(thing, faces, part, middle, 0.15f) ? NULL : Room(thing, 3);
        if (made) {
            SDL_memcpy(made, t, sizeof(t));
            Note(thing, made);
        }
    }
    return true;
}

// Whether the field's camera, which looks down from the south, never saw the front of a wall that faces this way. A
// thing's sides it did see, mostly: a wall that closes a cut may face east or west, one that only hangs may not
static bool Unseen(const float out[3], bool hangs) {
    return out[2] < (hangs ? -0.3f : 0.3f);
}

// The most ends of one kind that a level cut's lines have
enum { ENDS = 64 };
// Two ends this near are one place: a seam, where the faces were not joined
static const float seam = 0.2f;

// Those of a cut: the rails that go through it, and where
typedef struct {
    u32 rails[ENDS], count;
    float at[ENDS][3];
} Ends;

static void AddEnd(Ends *ends, const Rail *rails, u32 rail, float height) {
    if (ends->count == ENDS)
        return;
    RailAt(&rails[rail], height, ends->at[ends->count]);
    ends->rails[ends->count++] = rail;
}

// The ends a wall may join, the nearest first
static u32 PairUp(const Thing *thing, const Rail *rails, const Ends *downs, const Ends *ups, Pair *pairs) {
    u32 count = 0;
    for (u32 a = 0; a < downs->count; a++)
        for (u32 b = 0; b < ups->count; b++) {
            const Rail *down = &rails[downs->rails[a]], *up = &rails[ups->rails[b]];
            const float *d = downs->at[a], *u = ups->at[b], apart = hypotf(u[0] - d[0], u[2] - d[2]);
            float out[3];
            // The faces a wall joins lie behind it or in it, and the camera never saw its front
            bool fits = apart < seam;
            if (!fits && Outward(d, u, out) && Unseen(out, false)) {
                const float *sides[2] = { Beside(thing, &thing->open[down->edge]),
                                          Beside(thing, &thing->open[up->edge]) };
                fits = true;
                for (int side = 0; side < 2; side++) {
                    const float *end = side ? u : d;
                    const float to[3] = { sides[side][0] - end[0], sides[side][1] - end[1], sides[side][2] - end[2] };
                    fits &= Dot(to, out) <= 0.1f * sqrtf(Dot(to, to));
                }
            }
            // Sooner an end of the same part
            if (fits)
                pairs[count++] = (Pair){ apart < seam || down->part == up->part ? apart : apart * 1.5f + 1, a, b };
        }
    SDL_qsort(pairs, count, sizeof(*pairs), Nearest);
    return count;
}

// Whether the wall between two rails is missing, over all the height they share
static bool MissingBetween(Thing *thing, const Rail *down, const Rail *up) {
    const float foot = fmaxf(down->low[1], up->low[1]), top = fminf(down->high[1], up->high[1]);
    float corners[4][3];
    RailAt(down, foot, corners[0]);
    RailAt(down, top, corners[1]);
    RailAt(up, top, corners[2]);
    RailAt(up, foot, corners[3]);
    return Missing(thing, corners[0], corners[1], corners[2], corners[3], false);
}

static bool Has(const u32 *parts, u32 count, u32 part) {
    for (u32 i = 0; i < count; i++)
        if (parts[i] == part)
            return true;
    return false;
}

// Makes a part round instead of closing it, if it is one for that. Each is tried once
static bool TryRound(Thing *thing, const Rail *down, const Rail *up) {
    const float upright[3] = { 0, 1, 0 };
    if (down->part != up->part || thing->roundCount == SDL_arraysize(thing->round) ||
        thing->squareCount == SDL_arraysize(thing->square) || Has(thing->square, thing->squareCount, down->part))
        return false;
    if (Round(thing, down->part, upright, fmaxf(down->low[1], up->low[1]), fminf(down->high[1], up->high[1]))) {
        thing->round[thing->roundCount++] = down->part;
        return true;
    }
    thing->square[thing->squareCount++] = down->part;
    return false;
}

// Closes the level cuts through the thing. Between two heights where corners are, each of the rails that go through is
// an end of a cut's line: a wall joins each end where a line stops to the nearest where one starts
static void Close(Thing *thing, const Rail *rails, u32 count) {
    enum { JUDGED = 256 };
    float *heights = SDL_malloc(count * 2 * sizeof(*heights));
    Pair *pairs = SDL_malloc(ENDS * ENDS * sizeof(*pairs));
    // What was found of a pair of edges holds for all their height
    struct Judged {
        u32 d, u;
        bool missing;
    } judged[JUDGED];
    // The walls that go on from the height before, each between two rails: one wall for all the heights they share
    struct Going {
        u32 d, u;
        float low, high;
    } going[ENDS];
    u32 judgedCount = 0, levels = 0, goingCount = 0;
    for (u32 i = 0; heights && pairs && i < count; i++) {
        heights[levels++] = rails[i].low[1];
        heights[levels++] = rails[i].high[1];
    }
    SDL_qsort(heights, levels, sizeof(*heights), Rising);
    for (u32 level = 0; level + 1 < levels; level++) {
        const float low = heights[level], high = heights[level + 1], middle = (low + high) / 2;
        if (high - low < 0.05f)
            continue;
        Ends downs, ups;
        downs.count = ups.count = 0;
        for (u32 i = 0; i < count; i++)
            if (rails[i].low[1] <= low + 0.01f && rails[i].high[1] >= high - 0.01f)
                AddEnd(rails[i].down ? &downs : &ups, rails, i, middle);
        const u32 pairCount = PairUp(thing, rails, &downs, &ups, pairs);
        bool downDone[ENDS] = { false }, upDone[ENDS] = { false };
        for (u32 p = 0; p < pairCount; p++) {
            if (downDone[pairs[p].d] || upDone[pairs[p].u])
                continue;
            const u32 downRail = downs.rails[pairs[p].d], upRail = ups.rails[pairs[p].u];
            const Rail *down = &rails[downRail], *up = &rails[upRail];
            // Each end closes once, with the nearest that fits it, or stays as it is
            downDone[pairs[p].d] = true;
            const float *d = downs.at[pairs[p].d], *u = ups.at[pairs[p].u];
            if (hypotf(u[0] - d[0], u[2] - d[2]) < seam) {
                upDone[pairs[p].u] = true;
                continue;
            }
            u32 known = 0;
            while (known < judgedCount && (judged[known].d != down->edge || judged[known].u != up->edge))
                known++;
            const bool missing = known < judgedCount ? judged[known].missing : MissingBetween(thing, down, up);
            if (known == judgedCount && judgedCount < JUDGED)
                judged[judgedCount++] = (struct Judged){ down->edge, up->edge, missing };
            if (!missing || Has(thing->round, thing->roundCount, down->part) ||
                Has(thing->round, thing->roundCount, up->part))
                continue;
            upDone[pairs[p].u] = true;
            if (TryRound(thing, down, up))
                continue;
            u32 same = 0;
            while (same < goingCount && (going[same].d != downRail || going[same].u != upRail ||
                                         fabsf(going[same].high - low) > 0.06f))
                same++;
            if (same < goingCount) {
                going[same].high = high;
            } else if (goingCount < ENDS) {
                going[goingCount++] = (struct Going){ downRail, upRail, low, high };
            } else {
                Band(thing, down, up, low, high);
            }
        }
        // Those that end here
        u32 kept = 0;
        for (u32 i = 0; i < goingCount; i++) {
            if (going[i].high == high)
                going[kept++] = going[i];
            else
                Band(thing, &rails[going[i].d], &rails[going[i].u], going[i].low, going[i].high);
        }
        goingCount = kept;
    }
    for (u32 i = 0; i < goingCount; i++)
        Band(thing, &rails[going[i].d], &rails[going[i].u], going[i].low, going[i].high);
    SDL_free(heights);
    SDL_free(pairs);
}

// What a wall may come down to: from where to where along the edge it hangs from, in shares of that, and how high at
// each
enum { FLOORS = 24 };
typedef struct {
    float from, to, heights[2];
} Floor;

// Where other edges lie under one that goes from d to u, in its own upright plane. run is how long it is in plan
static u32 FloorsUnder(const Thing *thing, u32 index, const float d[3], const float u[3], const float out[3], float run,
                       Floor *floors) {
    u32 count = 0;
    for (u32 other = 0; other < thing->ledgeCount && count < FLOORS; other++) {
        const Ledge *lower = &thing->ledges[other];
        const float *ends[2] = { lower->from, lower->to };
        float along[2];
        bool beside = other != index;
        for (int end = 0; end < 2 && beside; end++) {
            const float to[3] = { ends[end][0] - d[0], 0, ends[end][2] - d[2] };
            beside = fabsf(Dot(to, out)) < 0.3f;
            along[end] = (to[0] * (u[0] - d[0]) + to[2] * (u[2] - d[2])) / (run * run);
        }
        if (!beside || fabsf(along[1] - along[0]) * run < 0.1f)
            continue;
        const int near = along[1] < along[0];
        Floor floor = { fmaxf(along[near], 0), fminf(along[!near], 1), { 0, 0 } };
        if ((floor.to - floor.from) * run < 0.25f)
            continue;
        for (int end = 0; end < 2; end++) {
            const float at = end ? floor.to : floor.from;
            floor.heights[end] = ends[near][1] +
                                 (ends[!near][1] - ends[near][1]) * (at - along[near]) / (along[!near] - along[near]);
        }
        const float middle = (floor.from + floor.to) / 2;
        if ((floor.heights[0] + floor.heights[1]) / 2 > d[1] + (u[1] - d[1]) * middle - 0.05f)
            continue;
        floors[count++] = floor;
    }
    return count;
}

// The highest of them at a place along the edge, or NULL
static const Floor *Highest(const Floor *floors, u32 count, float at) {
    const Floor *best = NULL;
    float highest = -1e30f;
    for (const Floor *floor = floors; floor < floors + count; floor++) {
        if (floor->from > at || floor->to < at)
            continue;
        const float height = floor->heights[0] +
                             (floor->heights[1] - floor->heights[0]) * (at - floor->from) / (floor->to - floor->from);
        if (height > highest) {
            highest = height;
            best = floor;
        }
    }
    return best;
}

// Hangs a wall from each edge that the inside shows under: down to the edge under it, to what of the thing lies under
// it, or to the thing's foot
static void Hang(Thing *thing) {
    const float down[3] = { 0, -1, 0 };
    // Those made here hang too: more are added while this goes
    for (u32 index = 0; index < thing->ledgeCount && !thing->failed; index++) {
        const Ledge ledge = thing->ledges[index];
        const float *d = ledge.to, *u = ledge.from;
        const float run = hypotf(u[0] - d[0], u[2] - d[2]);
        float out[3];
        if (ledge.top || run < 0.25f || fmaxf(d[1], u[1]) - thing->foot < 0.3f || !Outward(d, u, out) ||
            !Unseen(out, !thing->hangs))
            continue;
        if (ledge.face != NONE) {
            // Not the back of its own face, where that goes down from it
            const Face *face = &thing->faces[ledge.face];
            if (Has(thing->round, thing->roundCount, face->part) || face->clear ||
                (fabsf(Dot(face->normal, out)) > 0.9f && face->low < fminf(d[1], u[1]) - 0.05f))
                continue;
        }
        const float under[2][3] = { { d[0], d[1] - 0.5f, d[2] }, { u[0], u[1] - 0.5f, u[2] } };
        if (!Missing(thing, under[0], under[0], under[1], under[1], true))
            continue;
        Floor floors[FLOORS];
        float cuts[FLOORS * 2 + 2] = { 0, 1 };
        const u32 floorCount = FloorsUnder(thing, index, d, u, out, run, floors);
        u32 cutCount = 2;
        for (u32 i = 0; i < floorCount; i++) {
            cuts[cutCount++] = floors[i].from;
            cuts[cutCount++] = floors[i].to;
        }
        SDL_qsort(cuts, cutCount, sizeof(*cuts), Rising);
        // Its picture: its own, if it is the foot of a wall made here
        float where[3];
        Paint paint = ledge.paint;
        if (ledge.face != NONE)
            paint = Borrow(thing, out, d, ledge.face, where);
        else
            SDL_memcpy(where, ledge.starts[0], sizeof(where));
        // Kept apart: the faces move as more are made
        float lie[3];
        SDL_memcpy(lie, thing->faces[(u32)(paint.face - thing->vertices) / 3].normal, sizeof(lie));
        for (u32 cut = 0; cut + 1 < cutCount; cut++) {
            const float from = cuts[cut], to = cuts[cut + 1], middle = (from + to) / 2;
            if ((to - from) * run < 0.1f)
                continue;
            float tops[2][3], feet[2];
            Along(d, u, from, tops[0]);
            Along(d, u, to, tops[1]);
            const Floor *best = Highest(floors, floorCount, middle);
            for (int end = 0; end < 2; end++) {
                const float at = end ? to : from;
                if (best) {
                    feet[end] = best->heights[0] +
                                (best->heights[1] - best->heights[0]) * (at - best->from) / (best->to - best->from);
                    continue;
                }
                // A little in from the end and out from the edge, so as not to slide down a side
                float spot[3], along;
                bool behind;
                Along(d, u, at + (middle - at) * 0.1f, spot);
                spot[0] += out[0] * 0.05f;
                spot[1] -= 0.05f;
                spot[2] += out[2] * 0.05f;
                feet[end] =
                    Meets(thing, spot, down, spot[1] - thing->foot, &along, &behind) ? spot[1] - along : thing->foot;
            }
            if (tops[0][1] - feet[0] < 0.3f && tops[1][1] - feet[1] < 0.3f)
                continue;
            const float ends[2][3] = { { tops[0][0], fminf(feet[0], tops[0][1]), tops[0][2] },
                                       { tops[1][0], fminf(feet[1], tops[1][1]), tops[1][2] } };
            if (!Missing(thing, ends[0], tops[0], tops[1], ends[1], false))
                continue;
            Spot wall[4] = { { .along = paint.turned ? run * (1 - from) : run * from },
                             { .along = paint.turned ? run * (1 - from) : run * from },
                             { .along = paint.turned ? run * (1 - to) : run * to },
                             { .along = paint.turned ? run * (1 - to) : run * to } };
            for (int c = 0; c < 4; c++) {
                const int end = c > 1;
                SDL_memcpy(wall[c].at, tops[end], sizeof(wall[c].at));
                if (c == 0 || c == 3)
                    wall[c].at[1] = fminf(feet[end], tops[end][1]);
                if (paint.plain)
                    SDL_memcpy(wall[c].start, where, sizeof(where));
                else
                    Lift(lie, where, wall[c].at[1], wall[c].start);
            }
            Paste(thing, &paint, wall, 4);
        }
    }
}

// The back of a thin panel that slopes, as the rail of a flight of stairs: walls are made level by level and would lay the
// rail's picture flat across the slope. Where the strip along its top is open behind, what stands under the strip's other
// edge is made once more on this one, turned about
static void Slant(Thing *thing) {
    const u32 faces = thing->faceCount;
    for (u32 i = 0; i < thing->openCount && !thing->failed; i++) {
        const Edge *edge = &thing->open[i];
        const Face *strip = &thing->faces[edge->face];
        const float *from = thing->corners[edge->from], *to = thing->corners[edge->to];
        const float run = hypotf(to[0] - from[0], to[2] - from[2]);
        if (strip->flat || strip->clear || strip->normal[1] < 0.3f || fabsf(to[1] - from[1]) < 1 || run < 1 ||
            Shut(thing, edge))
            continue;
        for (u32 f = 0; f < faces; f++) {
            const Face *front = &thing->faces[f];
            const float off[3] = { front->at[0][0] - from[0], 0, front->at[0][2] - from[2] };
            const float way[3] = { (to[0] - from[0]) / run, 0, (to[2] - from[2]) / run };
            const float deep = Dot(off, front->normal);
            if (!Steep(front) || front->part != strip->part || fabsf(Dot(way, front->normal)) > 0.02f || deep < 0.5f ||
                deep > PC_BW_TILE / 4)
                continue;
            // The strip's other edge is the front's
            int ends = 0;
            for (int c = 0; c < 3; c++)
                for (int end = 0; end < 2; end++) {
                    const float *at = end ? to : from;
                    ends += fabsf(front->at[c][0] - at[0] - front->normal[0] * deep) < 0.15f &&
                            fabsf(front->at[c][1] - at[1]) < 0.15f &&
                            fabsf(front->at[c][2] - at[2] - front->normal[2] * deep) < 0.15f;
                }
            if (ends < 2)
                continue;
            const float normal[3] = { front->normal[0], 0, front->normal[2] }, plane = Dot(front->at[0], normal);
            // The list of faces may move as the back's are added
            const u32 part = strip->part;
            for (u32 other = 0; other < faces; other++) {
                const Face *face = &thing->faces[other];
                bool under = Steep(face) && face->part == part && Dot(face->normal, normal) > 0.98f;
                for (int c = 0; c < 3 && under; c++) {
                    const float past[3] = { face->at[c][0] - from[0], 0, face->at[c][2] - from[2] };
                    const float along = Dot(past, way);
                    under = fabsf(Dot(face->at[c], normal) - plane) < 0.15f && along > -0.15f && along < run + 0.15f;
                }
                PcGxVertex *t = under ? Room(thing, 3) : NULL;
                if (!t)
                    continue;
                for (int c = 0; c < 3; c++) {
                    t[c] = thing->vertices[face->vertex + (c ? 3 - c : 0)];
                    for (int axis = 0; axis < 3; axis++) {
                        t[c].clip[axis] -= normal[axis] * deep;
                        t[c].color[axis] *= shade;
                    }
                    t[c].polygon |= 0xc0;
                }
                Note(thing, t);
            }
            break;
        }
    }
}

// Gives one thing its walls: they are thing->made
static void Mend(Thing *thing) {
    Slant(thing);
    Rail *rails = SDL_malloc((thing->openCount + 1) * sizeof(*rails));
    u32 count = 0;
    for (u32 i = 0; rails && i < thing->openCount; i++) {
        const Edge *edge = &thing->open[i];
        const Face *face = &thing->faces[edge->face];
        const float *from = thing->corners[edge->from], *to = thing->corners[edge->to];
        if (face->clear || face->flat || Shut(thing, edge))
            continue;
        // An edge that is not upright may have a wall hang from it
        Ledge *ledge = AddLedge(thing);
        if (ledge) {
            *ledge = (Ledge){ .face = edge->face };
            SDL_memcpy(ledge->from, from, sizeof(ledge->from));
            SDL_memcpy(ledge->to, to, sizeof(ledge->to));
        }
        const bool down = from[1] > to[1];
        if (fabsf(from[1] - to[1]) >= 0.05f)
            rails[count++] = (Rail){ i, face->part, down ? to : from, down ? from : to, down };
    }
    // A pipe that lies: its rims are level and long. Each part is tried once, along the longest of its level open edges
    struct Lying {
        u32 part;
        float length, way[3];
    } lying[16];
    u32 lyingCount = 0;
    for (u32 i = 0; i < thing->openCount; i++) {
        const Edge *edge = &thing->open[i];
        const float *from = thing->corners[edge->from], *to = thing->corners[edge->to];
        const u32 part = thing->faces[edge->face].part;
        const float length = hypotf(to[0] - from[0], to[2] - from[2]);
        if (fabsf(to[1] - from[1]) > 0.05f || length < 4)
            continue;
        u32 at = 0;
        while (at < lyingCount && lying[at].part != part)
            at++;
        if (at == SDL_arraysize(lying))
            continue;
        if (at == lyingCount)
            lying[lyingCount++] = (struct Lying){ .part = part };
        if (length > lying[at].length)
            lying[at] = (struct Lying){ part, length, { (to[0] - from[0]) / length, 0, (to[2] - from[2]) / length } };
    }
    for (u32 i = 0; i < lyingCount; i++)
        if (Round(thing, lying[i].part, lying[i].way, -1e30f, 1e30f))
            thing->round[thing->roundCount++] = lying[i].part;
    if (rails && count)
        Close(thing, rails, count);
    Hang(thing);
    SDL_free(rails);
}

// What a hanging part shows from above, once more as its underside. What was made round has one
static void Under(Thing *thing) {
    const u32 faces = thing->faceCount;
    if (thing->roundCount)
        return;
    for (u32 f = 0; f < faces; f++) {
        const Face *face = &thing->faces[f];
        // One is there
        if (!face->flat && face->normal[1] < -0.5f)
            return;
    }
    for (u32 f = 0; f < faces; f++) {
        const Face *face = &thing->faces[f];
        if (face->vertex == NONE || face->flat || face->normal[1] < 0.05f)
            continue;
        PcGxVertex *t = Room(thing, 3);
        if (!t)
            return;
        for (int c = 0; c < 3; c++) {
            t[c] = thing->vertices[face->vertex + (c ? 3 - c : 0)];
            t[c].clip[1] = thing->foot;
            t[c].polygon |= 0xc0;
            for (int i = 0; i < 3; i++)
                t[c].color[i] *= underShade;
        }
    }
}

// Whether a run of triangles is a thin slab with nothing close under it: it has upright sides, and they all go down to
// one height, unlike an arch's or a pond's
static bool Hangs(const PcBwSnapshot *snapshot, const PcGxVertex *vertices, u32 count) {
    float low = 1e30f, high = -1e30f;
    for (u32 v = 0; v < count; v++) {
        low = fminf(low, vertices[v].clip[1]);
        high = fmaxf(high, vertices[v].clip[1]);
    }
    if (high - low < 2 || high - low > PC_BW_TILE)
        return false;
    bool sides = false;
    for (u32 v = 0; v < count; v += 3) {
        const PcGxVertex *t = &vertices[v];
        Face face;
        for (int c = 0; c < 3; c++)
            SDL_memcpy(face.at[c], t[c].clip, sizeof(face.at[c]));
        SetFace(&face);
        if (SeeThrough(snapshot, t))
            return false;
        if (!face.flat && fabsf(face.normal[1]) < 0.05f) {
            if (face.low > low + 1)
                return false;
            sides = true;
        }
    }
    // The ground last: it is all looked through for each
    for (u32 v = 0; v < count && sides; v += 3) {
        const PcGxVertex *t = &vertices[v];
        const float under[3] = { (t[0].clip[0] + t[1].clip[0] + t[2].clip[0]) / 3, low + 0.5f,
                                 (t[0].clip[2] + t[1].clip[2] + t[2].clip[2]) / 3 };
        if (Ground(snapshot, under) > low - PC_BW_TILE / 4)
            return false;
    }
    return sides;
}

// The thin parts of a block's own mesh that hang clear of the ground, too long to be things (chunk.c): the pipes and
// the raised walkways of a works. They get their missing sides as a thing does, and an underside, as a battle's camera
// comes lower than they are. What is made is the ground's, as they are
static u32 MendHanging(PcBwSnapshot *snapshot, const PcBwObject *block) {
    Thing mesh;
    u32 parts = 0;
    PcGxVertex *part = SDL_malloc(block->vertexCount * sizeof(*part));
    bool *done = SDL_calloc(block->vertexCount, sizeof(*done));
    if (Weld(&mesh, snapshot, snapshot->vertices + block->firstVertex, block->vertexCount) && part && done) {
        const u32 faces = mesh.faceCount;
        for (u32 first = 0; first < faces; first++) {
            const u32 name = mesh.faces[first].part;
            if (done[name])
                continue;
            done[name] = true;
            u32 count = 0;
            for (u32 f = first; f < faces; f++)
                if (mesh.faces[f].part == name) {
                    SDL_memcpy(part + count, mesh.vertices + mesh.faces[f].vertex, 3 * sizeof(*part));
                    count += 3;
                }
            if (count < 9 || mesh.faces[first].picture || !Hangs(snapshot, part, count))
                continue;
            Thing thing;
            if (Weld(&thing, snapshot, part, count)) {
                thing.hangs = true;
                Mend(&thing);
                Under(&thing);
                if (thing.madeCount && !thing.failed &&
                    PcBwSnapshot_AddVertices(snapshot, thing.made, thing.madeCount)) {
                    parts++;
                    // The list may have moved
                    mesh.vertices = snapshot->vertices + block->firstVertex;
                }
            }
            Free(&thing);
        }
    }
    Free(&mesh);
    SDL_free(part);
    SDL_free(done);
    return parts;
}

void PcBwBacks_Run(PcBwSnapshot *snapshot) {
    const u32 count = snapshot->objectCount;
    const Uint64 start = SDL_GetPerformanceCounter();
    u32 things = 0, triangles = 0;
    for (u32 i = 0; i < count; i++) {
        const PcBwObject object = snapshot->objects[i];
        // What a builder made is whole, and a picture that turns to the camera has no back
        if (object.kind != PC_BW_BUILDING || object.vertexCount < 9 ||
            (object.flags & (PC_BW_OBJECT_HIDDEN | PC_BW_OBJECT_BILLBOARD | PC_BW_OBJECT_ADDED)))
            continue;
        // A face that is drawn from its back alone, as a mirrored model's are, has its front there
        for (u32 v = object.firstVertex; v + 2 < object.firstVertex + object.vertexCount; v += 3) {
            PcGxVertex *t = &snapshot->vertices[v];
            if ((t->polygon & 0xc0) != 0x40)
                continue;
            const PcGxVertex second = t[1];
            t[1] = t[2];
            t[2] = second;
            for (int c = 0; c < 3; c++)
                t[c].polygon ^= 0xc0;
        }
        const bool hangs = object.model >= PC_BW_PIECE &&
                           Hangs(snapshot, snapshot->vertices + object.firstVertex, object.vertexCount);
        Thing thing;
        bool mended = Weld(&thing, snapshot, snapshot->vertices + object.firstVertex, object.vertexCount);
        if (mended) {
            thing.hangs = hangs;
            Mend(&thing);
            if (hangs)
                Under(&thing);
            mended = thing.madeCount && !thing.failed;
        }
        if (mended) {
            // The whole of it at the list's end, so that it stays one thing that goes or stays whole
            PcGxVertex *whole = SDL_malloc((object.vertexCount + thing.madeCount) * sizeof(*whole));
            if (whole) {
                SDL_memcpy(whole, snapshot->vertices + object.firstVertex, object.vertexCount * sizeof(*whole));
                SDL_memcpy(whole + object.vertexCount, thing.made, thing.madeCount * sizeof(*whole));
                const u32 first = snapshot->vertexCount;
                if (PcBwSnapshot_AddVertices(snapshot, whole, object.vertexCount + thing.madeCount)) {
                    snapshot->objects[i].firstVertex = first;
                    snapshot->objects[i].vertexCount = object.vertexCount + thing.madeCount;
                    for (u32 v = 0; v < thing.madeCount; v++)
                        for (int axis = 0; axis < 3; axis++) {
                            snapshot->objects[i].min[axis] =
                                fminf(snapshot->objects[i].min[axis], thing.made[v].clip[axis]);
                            snapshot->objects[i].max[axis] =
                                fmaxf(snapshot->objects[i].max[axis], thing.made[v].clip[axis]);
                        }
                    // What it was stays in the list, where the search for a place would meet it as nobody's: each
                    // face of that is drawn in to a point
                    PcGxVertex *old = snapshot->vertices + object.firstVertex;
                    for (u32 v = 0; v + 2 < object.vertexCount; v += 3) {
                        SDL_memcpy(old[v + 1].clip, old[v].clip, sizeof(old[v].clip));
                        SDL_memcpy(old[v + 2].clip, old[v].clip, sizeof(old[v].clip));
                    }
                    things++;
                    triangles += thing.madeCount / 3;
                }
                SDL_free(whole);
            }
        }
        Free(&thing);
    }
    const u32 first = snapshot->vertexCount;
    for (u32 i = 0; i < count; i++) {
        const PcBwObject block = snapshot->objects[i];
        if (block.kind == PC_BW_TERRAIN && block.vertexCount >= 9 &&
            !(block.flags & (PC_BW_OBJECT_HIDDEN | PC_BW_OBJECT_ADDED)))
            things += MendHanging(snapshot, &block);
    }
    PcBwObject *sides = snapshot->vertexCount > first ? PcBwSnapshot_AddObject(snapshot, PC_BW_TERRAIN, 0) : NULL;
    if (sides) {
        sides->firstVertex = first;
        sides->vertexCount = snapshot->vertexCount - first;
        sides->flags = PC_BW_OBJECT_ADDED;
        for (int axis = 0; axis < 3; axis++) {
            sides->min[axis] = 1e30f;
            sides->max[axis] = -1e30f;
            for (u32 v = first; v < snapshot->vertexCount; v++) {
                sides->min[axis] = fminf(sides->min[axis], snapshot->vertices[v].clip[axis]);
                sides->max[axis] = fmaxf(sides->max[axis], snapshot->vertices[v].clip[axis]);
            }
        }
        triangles += sides->vertexCount / 3;
    }
    if (things)
        SDL_Log("Battle world: %u things got their missing sides, %u triangles, %.1f ms", things, triangles,
                (double)(SDL_GetPerformanceCounter() - start) * 1000.0 / (double)SDL_GetPerformanceFrequency());
}
