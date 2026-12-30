// Stairs. The field draws a flight as one slope with steps painted on it, and nothing under it; its high camera takes that
// for steps. In a battle each flight has treads and risers instead, as many as are painted, with the lit part of a painted
// step on its tread and the dark part on its riser, and it is closed down to its foot. This comes after the place is found,
// and has no part in finding it.
#include "../stair_pictures.h"
#include "shapes.h"
#include <SDL3/SDL.h>
#include <math.h>

// A triangle of a flight's slope
typedef struct {
    PcGxVertex t[3];
    float normal[3];
    // The picture's way that goes down the slope (0 or 1)
    int along;
    PcStairs_Paint lines;
    // How wide it is along a step
    float wide;
    // From where to where it lies, in plan
    float low[2], high[2];
    u32 flight;
    // Whether it stays as it is
    bool stays;
} Slope;
typedef struct {
    Slope *items;
    u32 count, room;
} Slopes;

// Whether a triangle slopes, and how its picture lies on it
static bool Read(const PcGxVertex t[3], float steps, Slope *slope) {
    float a[3], b[3], *n = slope->normal;
    for (int i = 0; i < 3; i++) {
        a[i] = t[1].clip[i] - t[0].clip[i];
        b[i] = t[2].clip[i] - t[0].clip[i];
    }
    n[0] = a[1] * b[2] - a[2] * b[1];
    n[1] = a[2] * b[0] - a[0] * b[2];
    n[2] = a[0] * b[1] - a[1] * b[0];
    const float length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (length < 1e-3f)
        return false;
    // Upward, whichever way round the triangle is
    const float scale = n[1] < 0 ? -length : length;
    for (int i = 0; i < 3; i++)
        n[i] /= scale;
    if (n[1] < 0.3f || n[1] > 0.97f)
        return false;
    // One map unit of height straight down the slope, in plan
    const float flat = n[0] * n[0] + n[2] * n[2], down[2] = { n[0] * n[1] / flat, n[2] * n[1] / flat };
    const float area = a[0] * b[2] - a[2] * b[0], p = (down[0] * b[2] - down[1] * b[0]) / area, q = (a[0] * down[1] - a[2] * down[0]) / area;
    // The same for one map unit along a step
    const float level[2] = { -n[2] / sqrtf(flat), n[0] / sqrtf(flat) };
    const float r = (level[0] * b[2] - level[1] * b[0]) / area, s = (a[0] * level[1] - a[2] * level[0]) / area;
    float same[2], ends[3];
    for (int i = 0; i < 2; i++)
        same[i] = r * (t[1].uv[i] - t[0].uv[i]) + s * (t[2].uv[i] - t[0].uv[i]);
    for (int c = 0; c < 3; c++)
        ends[c] = t[c].clip[0] * level[0] + t[c].clip[2] * level[1];
    slope->wide = fmaxf(ends[0], fmaxf(ends[1], ends[2])) - fminf(ends[0], fminf(ends[1], ends[2]));
    const float across[2] = { p * (t[1].uv[0] - t[0].uv[0]) + q * (t[2].uv[0] - t[0].uv[0]), p * (t[1].uv[1] - t[0].uv[1]) + q * (t[2].uv[1] - t[0].uv[1]) };
    const u32 texture = t[0].texture;
    // The way that stays the same along a step. The other may change down the slope too, where the picture lies skewed. Where
    // neither changes along a step, the one that goes down
    const float still = 0.01f;
    slope->along = fabsf(across[1]) * (fabsf(same[0]) + still) >= fabsf(across[0]) * (fabsf(same[1]) + still);
    slope->lines.rate = across[slope->along];
    slope->lines.step = (float)(slope->along ? PcBwTexels_Height(texture) : PcBwTexels_Width(texture)) / steps;
    // The painted steps lie across the slope
    slope->stays = fabsf(same[slope->along]) > 0.25f * fabsf(slope->lines.rate) * sqrtf(flat) / n[1];
    slope->lines.zero = t[0].uv[slope->along] + slope->lines.rate * t[0].clip[1];
    slope->lines.top = fmaxf(t[0].clip[1], fmaxf(t[1].clip[1], t[2].clip[1]));
    slope->lines.foot = fminf(t[0].clip[1], fminf(t[1].clip[1], t[2].clip[1]));
    for (int i = 0; i < 2; i++) {
        slope->low[i] = fminf(t[0].clip[i * 2], fminf(t[1].clip[i * 2], t[2].clip[i * 2]));
        slope->high[i] = fmaxf(t[0].clip[i * 2], fmaxf(t[1].clip[i * 2], t[2].clip[i * 2]));
    }
    SDL_memcpy(slope->t, t, sizeof(slope->t));
    return true;
}

static bool SameCorner(const float a[4], const float b[4]) {
    return fabsf(a[0] - b[0]) < 0.3f && fabsf(a[1] - b[1]) < 0.3f && fabsf(a[2] - b[2]) < 0.3f;
}

static int SharedCorners(const Slope *one, const Slope *other) {
    // Most are nowhere near each other: well over how far apart two corners may be that are one
    const float apart = 0.5f;
    if (one->low[0] > other->high[0] + apart || other->low[0] > one->high[0] + apart ||
        one->low[1] > other->high[1] + apart || other->low[1] > one->high[1] + apart)
        return 0;
    int shared = 0;
    for (int c = 0; c < 9; c++)
        shared += SameCorner(one->t[c / 3].clip, other->t[c % 3].clip);
    return shared;
}

// Slopes in one plane that share a corner are one flight. So are two that share an edge, where the flight winds or turns round a
// corner.
static void Join(Slopes *slopes) {
    for (u32 i = 0; i < slopes->count; i++) {
        Slope *own = &slopes->items[i];
        own->flight = i;
        for (u32 before = 0; before < i; before++) {
            const Slope *other = &slopes->items[before];
            const float turn = own->normal[0] * other->normal[0] + own->normal[1] * other->normal[1] + own->normal[2] * other->normal[2];
            const int needed = turn > 0.999f ? 1 : 2;
            const bool touch = own->flight != other->flight && SharedCorners(own, other) >= needed;
            const u32 from = other->flight, to = own->flight;
            for (u32 member = 0; touch && member <= i; member++)
                if (slopes->items[member].flight == from)
                    slopes->items[member].flight = to;
        }
    }
}

// How light a row of the picture is, or a column, whichever crosses the slope, in the middle of what the slope shows
static float Bright(const PcBwSnapshot *snapshot, const Slope *slope, int at) {
    const u32 texture = slope->t[0].texture, format = (texture >> 26) & 7;
    const int size = slope->along ? PcBwTexels_Width(texture) : PcBwTexels_Height(texture);
    const float a = slope->t[0].uv[!slope->along], b = slope->t[1].uv[!slope->along], c = slope->t[2].uv[!slope->along];
    const float low = fminf(a, fminf(b, c)), wide = fminf(fmaxf(a, fmaxf(b, c)) - low, (float)size);
    const int first = (int)floorf(low + wide / 4), last = SDL_max((int)ceilf(low + wide * 3 / 4), first + 1);
    float sum = 0;
    for (int i = first; i < last; i++) {
        const u32 colour = PcBwTexels_Colour(snapshot, texture, slope->along ? i : at, slope->along ? at : i);
        const u32 entry = ((slope->t[0].palette & 0xffff) * (format == 2 ? 8 : 16) + colour * 2) % PC_GX_PLTT_BYTES;
        const u32 color = snapshot->palettes[entry] | snapshot->palettes[entry + 1] << 8;
        sum += (float)(3 * (color & 31) + 6 * (color >> 5 & 31) + (color >> 10 & 31));
    }
    return sum;
}

// The texel where a painted step's tread begins, on this slope
static float Begin(const PcBwSnapshot *snapshot, const Slope *slope) {
    enum { ROWS = 128 };
    const PcStairs_Paint *lines = &slope->lines;
    const u32 texture = slope->t[0].texture, format = (texture >> 26) & 7;
    const int way = lines->rate < 0 ? -1 : 1, rows = SDL_min((int)(fmaxf(fabsf(lines->rate) * (lines->top - lines->foot), lines->step) + 0.5f), ROWS);
    const float from = floorf(lines->zero - lines->rate * lines->top + 0.5f);
    float bright[ROWS] = { 0 };
    for (int row = 0; row < rows && format >= 2 && format <= 4; row++)
        bright[row] = Bright(snapshot, slope, (int)from + (way > 0 ? row : -1 - row));
    // A picture that does not repeat ends where the slope does
    const bool repeats = texture >> (16 + slope->along) & 1;
    return from + way * PcStairs_Begin(bright, rows, lines->step, repeats ? ROWS : rows - (int)lines->step);
}

static PcBwCorner Corner(const PcGxVertex *from, float y, int along, float texel, float light) {
    PcBwCorner corner = { { from->clip[0], y, from->clip[2] }, { from->uv[0], from->uv[1] }, light };
    corner.uv[along] = texel;
    return corner;
}

// Whether a triangle is the top of a curb that runs down beside a flight, as high as its slope or over it, but well under where
// its steps would come to
static bool LowCurb(const Slope *slope, const PcGxVertex t[3], float rise) {
    const float *n = slope->normal, *on = slope->t[0].clip;
    for (int c = 0; c < 3; c++) {
        const float *at = t[c].clip;
        const float over = (n[0] * (at[0] - on[0]) + n[1] * (at[1] - on[1]) + n[2] * (at[2] - on[2])) / n[1];
        if (over < -0.6f || over > rise - 1.5f)
            return false;
    }
    const float flat = hypotf(n[0], n[2]);
    float own[2] = { 1e30f, -1e30f }, its[2] = { 1e30f, -1e30f }, top = -1e30f, foot = 1e30f;
    for (int c = 0; c < 3; c++) {
        const float *at = t[c].clip, *from = slope->t[c].clip;
        const float along = (at[2] * n[0] - at[0] * n[2]) / flat, mine = (from[2] * n[0] - from[0] * n[2]) / flat;
        its[0] = fminf(its[0], along);
        its[1] = fmaxf(its[1], along);
        own[0] = fminf(own[0], mine);
        own[1] = fmaxf(own[1], mine);
        top = fmaxf(top, at[1]);
        foot = fminf(foot, at[1]);
    }
    // It may cover the edge of the slope, but not lie on it, as a carpet does
    const float gap = fmaxf(its[0] - own[1], own[0] - its[1]), past = fmaxf(its[1] - own[1], own[0] - its[0]);
    return past > 0.5f && gap > -4 && gap < 2 && fminf(top, slope->lines.top) - fmaxf(foot, slope->lines.foot) > rise;
}

// Whether a flight has one, between its top and its foot
static bool HasLowCurb(const PcBwSnapshot *snapshot, const Slopes *slopes, u32 flight, float top, float foot,
                       float rise) {
    // The triangles that go up beside it by more than a step, which are few, and then each part of the flight with
    // those
    const PcGxVertex **beside = NULL;
    u32 count = 0, room = 0;
    bool found = false;
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        for (u32 v = 0; v + 2 < object->vertexCount && !(object->flags & PC_BW_OBJECT_HIDDEN); v += 3) {
            const PcGxVertex *t = &snapshot->vertices[object->firstVertex + v];
            const float a = t[0].clip[1], b = t[1].clip[1], c = t[2].clip[1];
            if (fminf(fmaxf(a, fmaxf(b, c)), top) - fmaxf(fminf(a, fminf(b, c)), foot) <= rise)
                continue;
            if (count == room) {
                room = SDL_max(room * 2, 256u);
                const PcGxVertex **grown = SDL_realloc(beside, room * sizeof(*grown));
                if (!grown) {
                    SDL_free(beside);
                    return false;
                }
                beside = grown;
            }
            beside[count++] = t;
        }
    }
    for (u32 part = 0; part < slopes->count && !found; part++) {
        const Slope *slope = &slopes->items[part];
        if (slope->flight != flight || slope->stays)
            continue;
        // A curb may have the steps' picture too
        for (u32 i = 0; i < slopes->count && !found; i++)
            found = slopes->items[i].flight != flight && LowCurb(slope, slopes->items[i].t, rise);
        for (u32 i = 0; i < count && !found; i++)
            found = LowCurb(slope, beside[i], rise);
    }
    SDL_free(beside);
    return found;
}

// The steps over one triangle of a flight between top and foot. They stand on its slope or, sunk, are cut into it
static void Steps(PcBwSnapshot *snapshot, const Slope *slope, float top, float foot, u32 count, float start, bool sunk) {
    const float rise = (top - foot) / count, half = (slope->lines.rate < 0 ? -1 : 1) * slope->lines.step / 2;
    const float dim = PcBwShape_Light((float[3]){ slope->normal[0], 0, slope->normal[2] }) * 0.92f;
    for (u32 step = 0; step < count; step++) {
        const float high = top - rise * step, low = step + 1 < count ? high - rise : foot;
        PcGxVertex over[4], part[5];
        const u32 left = PcBwShape_Cut(slope->t, 3, 1, low, true, over), corners = PcBwShape_Cut(over, left, 1, high, false, part);
        if (corners < 3)
            continue;
        const float begin = PcStairs_StepAt(&slope->lines, start, high);
        PcBwCorner tread[5];
        // The two ends of its riser: at its nose, or at its back where it is sunk
        const PcGxVertex *ends[2] = { NULL, NULL };
        for (u32 c = 0; c < corners; c++) {
            tread[c] = Corner(&part[c], sunk ? low : high, slope->along, begin + half * SDL_clamp((high - part[c].clip[1]) / rise, 0.0f, 1.0f), 1);
            if (sunk ? part[c].clip[1] > high - 0.01f : part[c].clip[1] < low + 0.01f)
                ends[ends[0] ? 1 : 0] = &part[c];
        }
        PcBwShape_Face(snapshot, &slope->t[0], tread, corners);
        if (!ends[1])
            continue;
        const PcBwCorner riser[4] = { Corner(ends[0], high, slope->along, begin + half, dim), Corner(ends[1], high, slope->along, begin + half, dim),
                                      Corner(ends[1], low, slope->along, begin + half * 2, dim), Corner(ends[0], low, slope->along, begin + half * 2, dim) };
        PcBwShape_Face(snapshot, &slope->t[0], riser, 4);
    }
}

// Closes a flight along an edge that no other triangle of it has: from the treads, or from the slope where they are sunk, down to
// its foot
static void Side(PcBwSnapshot *snapshot, const Slope *slope, int edge, float top, float foot, u32 count, float begin, bool sunk) {
    // A little inside, for a wall the flight may have there already
    const float within = 0.15f, rise = (top - foot) / count;
    const PcGxVertex *a = &slope->t[edge], *b = &slope->t[(edge + 1) % 3], *c = &slope->t[(edge + 2) % 3];
    float out[3] = { b->clip[2] - a->clip[2], 0, a->clip[0] - b->clip[0] };
    const float length = hypotf(out[0], out[2]);
    if (length < 0.01f || fabsf(a->clip[1] - b->clip[1]) < 0.1f)
        return;
    const float facing = out[0] * (c->clip[0] - a->clip[0]) + out[2] * (c->clip[2] - a->clip[2]);
    for (int i = 0; i < 3; i++)
        out[i] /= facing > 0 ? -length : length;
    const float texel = begin + (slope->lines.rate < 0 ? -1 : 1) * slope->lines.step * 0.8f, light = PcBwShape_Light(out) * 0.85f;
    for (u32 step = 0; step < count; step++) {
        const float high = top - rise * step, span = b->clip[1] - a->clip[1];
        float from = (high - a->clip[1]) / span, to = (high - rise - a->clip[1]) / span;
        from = SDL_clamp(from, 0.0f, 1.0f);
        to = SDL_clamp(to, 0.0f, 1.0f);
        if (fabsf(to - from) < 1e-3f)
            continue;
        PcBwCorner face[4];
        for (int i = 0; i < 4; i++) {
            const float part = i == 1 || i == 2 ? to : from;
            face[i] = (PcBwCorner){ { a->clip[0] + (b->clip[0] - a->clip[0]) * part - out[0] * within,
                                      i > 1 ? foot : sunk ? a->clip[1] + span * part : high,
                                      a->clip[2] + (b->clip[2] - a->clip[2]) * part - out[2] * within },
                                    { (a->uv[0] + b->uv[0] + c->uv[0]) / 3, (a->uv[1] + b->uv[1] + c->uv[1]) / 3 }, light };
            face[i].uv[slope->along] = texel;
        }
        PcBwShape_Face(snapshot, &slope->t[0], face, 4);
    }
}

bool PcBwStairs_Cover(const PcBwSnapshot *snapshot, float x, float z) {
    for (u32 i = 0; i < snapshot->coverCount; i++) {
        const float *cover = snapshot->covers[i];
        if (x > cover[0] && x < cover[2] && z > cover[1] && z < cover[3])
            return true;
    }
    return false;
}

// Notes what a triangle of a flight lies over
static void Cover(PcBwSnapshot *snapshot, const PcGxVertex t[3]) {
    float cover[4];
    for (int i = 0; i < 2; i++) {
        cover[i] = fminf(t[0].clip[i * 2], fminf(t[1].clip[i * 2], t[2].clip[i * 2]));
        cover[i + 2] = fmaxf(t[0].clip[i * 2], fmaxf(t[1].clip[i * 2], t[2].clip[i * 2]));
    }
    // The two halves of a rectangle lie over the same
    if (snapshot->coverCount && !SDL_memcmp(snapshot->covers[snapshot->coverCount - 1], cover, sizeof(cover)))
        return;
    if (cover[2] - cover[0] > 1 && cover[3] - cover[1] > 1 && snapshot->coverCount < PC_BW_COVERS)
        SDL_memcpy(snapshot->covers[snapshot->coverCount++], cover, sizeof(cover));
}

// The curbs beside a flight go on past its head, where the field has them sink to the ground as wedges. Here their tops are
// level there, a little over the ground, and end upright; and their feet, which hang over the ground, come down to it
static void Level(PcBwSnapshot *snapshot, const Slopes *slopes, const Slope *slope, float top, float foot) {
    enum { MOST = 16 };
    static const float lip = 1.3f, highest = 4;
    // Where the wedges end on the ground, and where they are highest
    float backs[MOST][3], crests[MOST][3];
    u32 backCount = 0, crestCount = 0;
    const float run = slope->normal[1] / (slope->normal[0] * slope->normal[0] + slope->normal[2] * slope->normal[2]);
    for (u32 pass = 0; pass < 2; pass++) {
        const u32 objects = snapshot->objectCount;
        for (u32 i = 0; i < objects; i++) {
            const PcBwObject *object = &snapshot->objects[i];
            for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount && !(object->flags & PC_BW_OBJECT_HIDDEN); v += 3) {
                if (snapshot->vertices[v].texture != slope->t[0].texture)
                    continue;
                PcGxVertex t[3];
                SDL_memcpy(t, &snapshot->vertices[v], sizeof(t));
                const float a[3] = { t[1].clip[0] - t[0].clip[0], t[1].clip[1] - t[0].clip[1], t[1].clip[2] - t[0].clip[2] };
                const float b[3] = { t[2].clip[0] - t[0].clip[0], t[2].clip[1] - t[0].clip[1], t[2].clip[2] - t[0].clip[2] };
                const float n[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
                const float up = fabsf(n[1]) / SDL_max(sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]), 1e-6f);
                if (up > 0.9995f)
                    continue;
                bool near = false, moved = false;
                // Beside any part of the flight: a wide one has a curb far from each of its triangles
                for (u32 part = 0; part < slopes->count && !near; part++)
                    for (int c = 0; c < 9 && slopes->items[part].flight == slope->flight && !near; c++) {
                        const float *at = t[c / 3].clip, *to = slopes->items[part].t[c % 3].clip;
                        const float x = at[0] - to[0], z = at[2] - to[2];
                        near = fabsf(x) < 12 && fabsf(z) < 12 && hypotf(x, z) < 12;
                    }
                for (int c = 0; c < 3 && near; c++) {
                    const float over = t[c].clip[1] - top;
                    if (!pass && up > 0.9f && over > -0.3f && over <= highest) {
                        float (*list)[3] = over < 0.3f ? backs : crests;
                        u32 *count = over < 0.3f ? &backCount : &crestCount;
                        if (over < 0.3f || over > lip) {
                            bool known = false;
                            for (u32 k = 0; k < *count; k++)
                                known |= SameCorner(list[k], t[c].clip);
                            if (!known && *count < MOST)
                                SDL_memcpy(list[(*count)++], t[c].clip, sizeof(list[0]));
                        }
                    }
                    for (u32 k = 0; pass && k < crestCount && !(over < 0.3f); k++)
                        if (SameCorner(crests[k], t[c].clip)) {
                            // Down along the curb's own slope
                            t[c].clip[0] += slope->normal[0] * run * (over - lip);
                            t[c].clip[2] += slope->normal[2] * run * (over - lip);
                            t[c].clip[1] = top + lip;
                            moved = true;
                            break;
                        }
                    const float hangs = t[c].clip[1] - foot;
                    if (pass && hangs > 0.3f && hangs < 2) {
                        t[c].clip[0] += slope->normal[0] * run * hangs;
                        t[c].clip[2] += slope->normal[2] * run * hangs;
                        t[c].clip[1] = foot;
                        moved = true;
                        continue;
                    }
                    for (u32 k = 0; pass && k < backCount && fabsf(over) < 0.3f; k++)
                        if (SameCorner(backs[k], t[c].clip)) {
                            t[c].clip[1] = top + lip;
                            moved = true;
                            break;
                        }
                }
                if (moved)
                    SDL_memcpy(&snapshot->vertices[v], t, sizeof(t));
            }
        }
        if (!backCount || !crestCount)
            return;
    }
    // The upright end of each, between the two corners of a wedge, and what its sides leave open over the ground there
    const float dim = PcBwShape_Light((float[3]){ -slope->normal[0], 0, -slope->normal[2] }) * 0.85f, along[2] = { slope->normal[0], slope->normal[2] };
    const float begin = Begin(snapshot, slope), texel = begin + (slope->lines.rate < 0 ? -1 : 1) * slope->lines.step * 0.8f, length = hypotf(along[0], along[1]);
    for (u32 i = 0; i < backCount; i++) {
        const float *a = backs[i];
        PcBwCorner face[4];
        for (int c = 0; c < 4; c++) {
            face[c] = (PcBwCorner){ { a[0], c == 1 ? a[1] - 0.3f : top + lip, a[2] }, { slope->t[0].uv[0], slope->t[0].uv[1] }, dim };
            face[c].uv[slope->along] = texel;
        }
        // The curb's sides go down from their back corner; this is under that line
        face[2].at[0] += along[0] / length * lip * 1.5f;
        face[2].at[1] = top - 0.3f;
        face[2].at[2] += along[1] / length * lip * 1.5f;
        PcBwShape_Face(snapshot, &slope->t[0], face, 3);
        for (u32 other = 0; other < i; other++) {
            const float *b = backs[other];
            const float wide = hypotf(a[0] - b[0], a[2] - b[2]);
            if (wide > 5 || fabsf((a[0] - b[0]) * along[0] + (a[2] - b[2]) * along[1]) > 0.5f * length)
                continue;
            for (int c = 0; c < 4; c++) {
                const float *at = c == 1 || c == 2 ? b : a;
                face[c].at[0] = at[0];
                face[c].at[1] = c < 2 ? top + lip : top - 0.3f;
                face[c].at[2] = at[2];
            }
            PcBwShape_Face(snapshot, &slope->t[0], face, 4);
        }
    }
}

// Whether another triangle of the flight has an edge too. Some maps have a part of a flight twice, which is no neighbour of itself
static bool SharedEdge(const Slopes *slopes, const Slope *slope, int edge) {
    const float *from = slope->t[edge].clip, *to = slope->t[(edge + 1) % 3].clip;
    for (u32 i = 0; i < slopes->count; i++) {
        const Slope *other = &slopes->items[i];
        if (other->flight != slope->flight || other->stays || SharedCorners(slope, other) == 3)
            continue;
        for (int with = 0; with < 3; with++) {
            const float *a = other->t[with].clip, *b = other->t[(with + 1) % 3].clip;
            if ((SameCorner(a, from) && SameCorner(b, to)) || (SameCorner(a, to) && SameCorner(b, from)))
                return true;
        }
    }
    return false;
}

// Takes the triangles of flights out of the map, but for what only has their picture
static void TakeOut(PcBwSnapshot *snapshot, Slopes *slopes) {
    // Of the last picture, for a thing's faces follow one another
    u32 texture = 0;
    float steps = 0;
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        PcBwObject *object = &snapshot->objects[i];
        if (object->flags & PC_BW_OBJECT_HIDDEN)
            continue;
        u32 left = 0;
        for (u32 v = 0; v + 2 < object->vertexCount; v += 3) {
            PcGxVertex *t = &snapshot->vertices[object->firstVertex + v];
            if (t->texture != texture) {
                texture = t->texture;
                steps = PcStairs_Count(PcBwSnapshot_TextureName(snapshot, texture));
            }
            Slope slope;
            // The landing at a flight's head has the picture too; one texel drawn out over a floor is no step
            if (steps > 0 && (fabsf(t[0].uv[0] - t[1].uv[0]) + fabsf(t[0].uv[1] - t[1].uv[1]) > 0.5f || fabsf(t[0].uv[0] - t[2].uv[0]) + fabsf(t[0].uv[1] - t[2].uv[1]) > 0.5f))
                Cover(snapshot, t);
            const bool sloped = steps > 0 && Read(t, steps, &slope);
            // A rail beside the steps has a texel or two of the picture
            bool goes = sloped && (slope.lines.top - slope.lines.foot) * fabsf(slope.lines.rate) > slope.lines.step * 0.75f;
            if (goes && slopes->count == slopes->room) {
                const u32 room = slopes->room ? slopes->room * 2 : 64;
                Slope *grown = SDL_realloc(slopes->items, room * sizeof(*grown));
                if (grown) {
                    slopes->items = grown;
                    slopes->room = room;
                } else {
                    goes = false;
                }
            }
            if (goes) {
                slopes->items[slopes->count++] = slope;
                continue;
            }
            if (left != v)
                SDL_memmove(&snapshot->vertices[object->firstVertex + left], t, 3 * sizeof(*t));
            left += 3;
        }
        object->vertexCount = left;
    }
}

// Gives one flight its steps. Returns whether it is one, and whether they are cut into its slope
static bool Stand(PcBwSnapshot *snapshot, const Slopes *slopes, u32 flight, bool *sunk) {
    // The largest part says how high the steps are
    const Slope *main = NULL;
    float top = -1e30f, foot = 1e30f, largest = 0;
    for (u32 i = 0; i < slopes->count; i++) {
        const Slope *slope = &slopes->items[i];
        const float size = slope->wide * (slope->lines.top - slope->lines.foot);
        if (slope->flight == flight && !slope->stays && size > largest) {
            largest = size;
            main = slope;
        }
    }
    const float rate = main ? fabsf(main->lines.rate) / main->lines.step : 0;
    for (u32 i = 0; i < slopes->count; i++) {
        Slope *slope = &slopes->items[i];
        if (slope->flight != flight)
            continue;
        // One as narrow as this is a rail beside the steps, and so is a part with next to nothing painted across it
        slope->stays |= !main || main->wide < 3 || fabsf(slope->lines.rate) / slope->lines.step * 1.5f < rate;
        if (slope->stays) {
            PcBwSnapshot_AddVertices(snapshot, slope->t, 3);
            continue;
        }
        top = fmaxf(top, slope->lines.top);
        foot = fminf(foot, slope->lines.foot);
    }
    if (top < foot)
        return false;
    Level(snapshot, slopes, main, top, foot);
    const u32 count = SDL_clamp((u32)((top - foot) * rate + 0.5f), 1u, 400u);
    const float start = Begin(snapshot, main);
    *sunk = HasLowCurb(snapshot, slopes, flight, top, foot, (top - foot) / count);
    for (u32 i = 0; i < slopes->count; i++) {
        const Slope *slope = &slopes->items[i];
        if (slope->flight != flight || slope->stays)
            continue;
        // A part may have the picture the other way up
        const float begin = (slope->lines.rate < 0) == (main->lines.rate < 0) ? start : Begin(snapshot, slope);
        Steps(snapshot, slope, top, foot, count, begin, *sunk);
        for (int edge = 0; edge < 3; edge++)
            if (!SharedEdge(slopes, slope, edge))
                Side(snapshot, slope, edge, top, foot, count, begin, *sunk);
    }
    return true;
}

void PcBwStairs_Stand(PcBwSnapshot *snapshot) {
    Slopes slopes = { 0 };
    TakeOut(snapshot, &slopes);
    Join(&slopes);
    const u32 first = snapshot->vertexCount;
    u32 flights = 0, cut = 0;
    for (u32 flight = 0; flight < slopes.count; flight++) {
        bool sunk = false;
        flights += Stand(snapshot, &slopes, flight, &sunk);
        cut += sunk;
    }
    SDL_free(slopes.items);
    // Nothing else adds to the list meanwhile, so what was added is its end
    const u32 added = snapshot->vertexCount - first;
    PcBwObject *object = added ? PcBwSnapshot_AddObject(snapshot, PC_BW_TERRAIN, 0) : NULL;
    if (!object)
        return;
    object->firstVertex = first;
    object->vertexCount = added;
    object->flags = PC_BW_OBJECT_ADDED;
    SDL_Log("Battle world: %u flights of stairs were given steps, %u of them cut into the slope, %u triangles", (unsigned)flights, (unsigned)cut, (unsigned)(added / 3));
}
