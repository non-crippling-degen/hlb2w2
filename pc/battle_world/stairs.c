// Stairs. The field draws a flight as one slope with steps painted on it, and nothing under it; its high camera takes that
// for steps. In a battle each flight has treads and risers instead, as many as are painted, with the lit part of a painted
// step on its tread and the dark part on its riser, and it is closed down to its foot. This comes after the place is found,
// and has no part in finding it.
#include "shapes.h"
#include <SDL3/SDL.h>
#include <math.h>

// The pictures of steps, by the name each has in the game's files, and how many steps one shows
static const struct {
    PcBwName name;
    u32 steps;
} pictures[] = {
    { "kaidan01a", 1 },    { "d0kaidan_01", 1 },   { "17kaidan00", 1 },   { "in77_kaidan", 1 },   { "in66_kaidan01", 1 }, { "in65_kaidan01", 1 },
    { "in81_kaidan", 1 },  { "in85_kaidan", 1 },   { "c13kaidan", 1 },    { "c8k_dan01w", 1 },    { "d6kaidan_001", 1 },  { "out07_kaidan", 1 },
    { "h1_kaidan", 1 },    { "t02kaidan", 1 },     { "in39_kaidan2", 1 }, { "in6_kaidan", 1 },    { "c4g_kaidan1", 1 },   { "in20_kaidan", 1 },
    { "in20_kaidan02", 1 }, { "out57_kaidan", 1 }, { "in80_kaidan", 1 },  { "out36_kaidan", 1 },  { "out18_dan01", 1 },   { "out69_kaidan", 1 },
    { "in40_kaidan01", 1 }, { "in30_dan01", 2 },   { "gs_slope_b", 2 },   { "c15_kaidan02", 2 },  { "kaidan", 2 },        { "in33w_stair1", 2 },
    { "step", 2 },         { "in45_step", 2 },     { "c12_step", 2 },     { "in48_step", 2 },     { "in02_step", 2 },     { "in76_step", 2 },
    { "out34_step", 2 },   { "cafe_step01", 2 },   { "step01", 2 },       { "step02", 2 },        { "step03", 2 },        { "out56_step", 2 },
    { "tg_stair", 2 },     { "in14_slope_a", 3 },  { "bs_slope_b", 3 },   { "bs_slope_a", 3 },    { "maq_slope_a", 3 },   { "o23_slope_a", 3 },
    { "out32_u_kaida", 4 }, { "h04_stair", 4 },    { "slope2", 4 },       { "slope3", 4 },        { "in65_stair", 4 },    { "in81_stair", 4 },
};

// A triangle of a flight's slope
typedef struct {
    PcGxVertex t[3];
    float normal[3];
    // The picture's way that goes down the slope (0 or 1), the texels to a map unit of height along it, below 0 where they are
    // counted upward, and the texels of one painted step
    int along;
    float texels, step;
    u32 flight;
} Slope;
typedef struct {
    Slope *items;
    u32 count, room;
} Slopes;

static u32 StepsOf(const PcBwSnapshot *snapshot, u32 texture) {
    const char *name = PcBwSnapshot_TextureName(snapshot, texture);
    for (u32 i = 0; i < SDL_arraysize(pictures); i++)
        if (!SDL_strcmp(pictures[i].name, name))
            return pictures[i].steps;
    return 0;
}

// Whether a triangle slopes, and how its picture lies on it
static bool Read(const PcGxVertex t[3], u32 steps, Slope *slope) {
    float a[3], b[3], *n = slope->normal;
    for (int i = 0; i < 3; i++) {
        a[i] = t[1].clip[i] - t[0].clip[i];
        b[i] = t[2].clip[i] - t[0].clip[i];
    }
    n[0] = a[1] * b[2] - a[2] * b[1];
    n[1] = a[2] * b[0] - a[0] * b[2];
    n[2] = a[0] * b[1] - a[1] * b[0];
    const float length = SDL_sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (length < 1e-3f)
        return false;
    for (int i = 0; i < 3; i++)
        n[i] /= n[1] < 0 ? -length : length;
    if (n[1] < 0.3f || n[1] > 0.97f)
        return false;
    // One map unit of height straight down the slope, in plan
    const float flat = n[0] * n[0] + n[2] * n[2], down[2] = { n[0] * n[1] / flat, n[2] * n[1] / flat };
    const float area = a[0] * b[2] - a[2] * b[0], p = (down[0] * b[2] - down[1] * b[0]) / area, q = (a[0] * down[1] - a[2] * down[0]) / area;
    const float across[2] = { p * (t[1].uv[0] - t[0].uv[0]) + q * (t[2].uv[0] - t[0].uv[0]), p * (t[1].uv[1] - t[0].uv[1]) + q * (t[2].uv[1] - t[0].uv[1]) };
    const u32 texture = t[0].texture;
    slope->along = fabsf(across[1]) >= fabsf(across[0]);
    slope->texels = across[slope->along];
    slope->step = (float)(slope->along ? PcBwTexels_Height(texture) : PcBwTexels_Width(texture)) / steps;
    SDL_memcpy(slope->t, t, sizeof(slope->t));
    return true;
}

static bool SameCorner(const float a[4], const float b[4]) {
    return fabsf(a[0] - b[0]) < 0.3f && fabsf(a[1] - b[1]) < 0.3f && fabsf(a[2] - b[2]) < 0.3f;
}

// Slopes in one plane that share a corner are one flight
static void Join(Slopes *slopes) {
    for (u32 i = 0; i < slopes->count; i++) {
        Slope *own = &slopes->items[i];
        own->flight = i;
        for (u32 before = 0; before < i; before++) {
            const Slope *other = &slopes->items[before];
            const float turn = own->normal[0] * other->normal[0] + own->normal[1] * other->normal[1] + own->normal[2] * other->normal[2];
            bool touch = false;
            for (int c = 0; turn > 0.999f && own->flight != other->flight && c < 9 && !touch; c++)
                touch = SameCorner(own->t[c / 3].clip, other->t[c % 3].clip);
            const u32 from = other->flight, to = own->flight;
            for (u32 member = 0; touch && member <= i; member++)
                if (slopes->items[member].flight == from)
                    slopes->items[member].flight = to;
        }
    }
}

// How light a row of the picture is, or a column, whichever crosses the slope
static float Bright(const PcBwSnapshot *snapshot, const Slope *slope, int at) {
    const u32 texture = slope->t[0].texture, format = (texture >> 26) & 7;
    const int size = slope->along ? PcBwTexels_Width(texture) : PcBwTexels_Height(texture);
    float sum = 0;
    for (int i = size / 4; i < size * 3 / 4; i++) {
        const u32 colour = PcBwTexels_Colour(snapshot, texture, slope->along ? i : at, slope->along ? at : i);
        const u32 entry = ((slope->t[0].palette & 0xffff) * (format == 2 ? 8 : 16) + colour * 2) % PC_GX_PLTT_BYTES;
        const u32 color = snapshot->palettes[entry] | snapshot->palettes[entry + 1] << 8;
        sum += (float)(3 * (color & 31) + 6 * (color >> 5 & 31) + (color >> 10 & 31));
    }
    return sum;
}

// The texel where a painted step's tread begins, going down the slope: the lighter half of a step is its tread
static float Begin(const PcBwSnapshot *snapshot, const Slope *slope) {
    const u32 format = (slope->t[0].texture >> 26) & 7;
    const int step = (int)slope->step, way = slope->texels < 0 ? -1 : 1;
    float best = -1e30f;
    int found = 0;
    for (int first = 0; first < step && format >= 2 && format <= 4; first++) {
        float sum = 0;
        for (int i = 0; i < step; i++)
            sum += (i < step / 2 ? 1 : -1) * Bright(snapshot, slope, way > 0 ? first + i : first - 1 - i);
        if (sum > best + 0.5f) {
            best = sum;
            found = first;
        }
    }
    return (float)found;
}

static PcBwCorner Corner(const PcGxVertex *from, float y, int along, float texel, float light) {
    PcBwCorner corner = { { from->clip[0], y, from->clip[2] }, { from->uv[0], from->uv[1] }, light };
    corner.uv[along] = texel;
    return corner;
}

// The steps over one triangle of a flight between top and foot
static void Steps(PcBwSnapshot *snapshot, const Slope *slope, float top, float foot, u32 count) {
    const float rise = (top - foot) / count, begin = Begin(snapshot, slope), half = (slope->texels < 0 ? -1 : 1) * slope->step / 2;
    const float dim = PcBwShape_Light((float[3]){ slope->normal[0], 0, slope->normal[2] }) * 0.92f;
    for (u32 step = 0; step < count; step++) {
        const float high = top - rise * step, low = step + 1 < count ? high - rise : foot;
        PcGxVertex over[4], part[5];
        const u32 left = PcBwShape_Cut(slope->t, 3, 1, low, true, over), corners = PcBwShape_Cut(over, left, 1, high, false, part);
        if (corners < 3)
            continue;
        PcBwCorner tread[5];
        // The two ends of its nose
        const PcGxVertex *ends[2] = { NULL, NULL };
        for (u32 c = 0; c < corners; c++) {
            tread[c] = Corner(&part[c], high, slope->along, begin + half * SDL_clamp((high - part[c].clip[1]) / rise, 0.0f, 1.0f), 1);
            if (part[c].clip[1] < low + 0.01f)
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

// Closes a flight along an edge that no other triangle of it has: from the treads down to its foot
static void Side(PcBwSnapshot *snapshot, const Slope *slope, int edge, float top, float foot, u32 count) {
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
    const float texel = Begin(snapshot, slope) + (slope->texels < 0 ? -1 : 1) * slope->step * 0.8f, light = PcBwShape_Light(out) * 0.85f;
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
            face[i] = (PcBwCorner){ { a->clip[0] + (b->clip[0] - a->clip[0]) * part - out[0] * within, i < 2 ? high : foot,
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
                PcGxVertex t[3];
                SDL_memcpy(t, &snapshot->vertices[v], sizeof(t));
                if (t[0].texture != slope->t[0].texture)
                    continue;
                const float a[3] = { t[1].clip[0] - t[0].clip[0], t[1].clip[1] - t[0].clip[1], t[1].clip[2] - t[0].clip[2] };
                const float b[3] = { t[2].clip[0] - t[0].clip[0], t[2].clip[1] - t[0].clip[1], t[2].clip[2] - t[0].clip[2] };
                const float n[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
                const float up = fabsf(n[1]) / SDL_max(SDL_sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]), 1e-6f);
                if (up > 0.9995f)
                    continue;
                bool near = false, moved = false;
                // Beside any part of the flight: a wide one has a curb far from each of its triangles
                for (u32 part = 0; part < slopes->count && !near; part++)
                    for (int c = 0; c < 9 && slopes->items[part].flight == slope->flight && !near; c++)
                        near = hypotf(t[c / 3].clip[0] - slopes->items[part].t[c % 3].clip[0], t[c / 3].clip[2] - slopes->items[part].t[c % 3].clip[2]) < 12;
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
    const float begin = Begin(snapshot, slope), texel = begin + (slope->texels < 0 ? -1 : 1) * slope->step * 0.8f, length = hypotf(along[0], along[1]);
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

void PcBwStairs_Stand(PcBwSnapshot *snapshot) {
    Slopes slopes = { 0 };
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        PcBwObject *object = &snapshot->objects[i];
        u32 left = 0;
        for (u32 v = 0; v + 2 < object->vertexCount && !(object->flags & PC_BW_OBJECT_HIDDEN); v += 3) {
            PcGxVertex *t = &snapshot->vertices[object->firstVertex + v];
            const u32 steps = StepsOf(snapshot, t->texture);
            Slope slope;
            // The landing at a flight's head has the picture too; one texel drawn out over a floor is no step
            if (steps && (fabsf(t[0].uv[0] - t[1].uv[0]) + fabsf(t[0].uv[1] - t[1].uv[1]) > 0.5f || fabsf(t[0].uv[0] - t[2].uv[0]) + fabsf(t[0].uv[1] - t[2].uv[1]) > 0.5f))
                Cover(snapshot, t);
            const bool sloped = steps && Read(t, steps, &slope);
            float high = 0;
            for (int c = 0; c < 3; c++)
                high = fmaxf(high, fabsf(t[c].clip[1] - t[(c + 1) % 3].clip[1]));
            // A rail beside the steps has a texel or two of the picture
            bool goes = sloped && high * fabsf(slope.texels) > slope.step * 0.75f;
            if (goes && slopes.count == slopes.room) {
                Slope *grown = SDL_realloc(slopes.items, (slopes.room ? slopes.room * 2 : 64) * sizeof(*grown));
                if (grown) {
                    slopes.items = grown;
                    slopes.room = slopes.room ? slopes.room * 2 : 64;
                } else {
                    goes = false;
                }
            }
            if (goes) {
                slopes.items[slopes.count++] = slope;
            } else {
                SDL_memmove(&snapshot->vertices[object->firstVertex + left], t, 3 * sizeof(*t));
                left += 3;
            }
        }
        if (!(object->flags & PC_BW_OBJECT_HIDDEN))
            object->vertexCount = left;
    }
    Join(&slopes);
    const u32 first = snapshot->vertexCount;
    u32 flights = 0;
    for (u32 flight = 0; flight < slopes.count; flight++) {
        float top = -1e30f, foot = 1e30f, texels = 0;
        for (u32 i = 0; i < slopes.count; i++) {
            const Slope *slope = &slopes.items[i];
            for (int c = 0; c < 3 && slope->flight == flight; c++) {
                top = fmaxf(top, slope->t[c].clip[1]);
                foot = fminf(foot, slope->t[c].clip[1]);
                texels = fmaxf(texels, fabsf(slope->texels) / slope->step);
            }
        }
        if (top < foot)
            continue;
        flights++;
        // By value: the list moves as it grows
        const Slope any = slopes.items[flight];
        Level(snapshot, &slopes, &any, top, foot);
        const u32 count = SDL_clamp((u32)((top - foot) * texels + 0.5f), 1u, 400u);
        for (u32 i = 0; i < slopes.count; i++) {
            const Slope *slope = &slopes.items[i];
            if (slope->flight != flight)
                continue;
            Steps(snapshot, slope, top, foot, count);
            for (int edge = 0; edge < 3; edge++) {
                bool shared = false;
                for (u32 other = 0; other < slopes.count && !shared; other++)
                    for (int with = 0; with < 3 && other != i && slopes.items[other].flight == flight && !shared; with++) {
                        const float *a = slopes.items[other].t[with].clip, *b = slopes.items[other].t[(with + 1) % 3].clip;
                        const float *from = slope->t[edge].clip, *to = slope->t[(edge + 1) % 3].clip;
                        shared = (SameCorner(a, from) && SameCorner(b, to)) || (SameCorner(a, to) && SameCorner(b, from));
                    }
                if (!shared)
                    Side(snapshot, slope, edge, top, foot, count);
            }
        }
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
    SDL_Log("Battle world: %u flights of stairs were given steps, %u triangles", (unsigned)flights, (unsigned)(added / 3));
}
