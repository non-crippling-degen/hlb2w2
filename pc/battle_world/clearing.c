// Room for a ball on the ground. Most wild battles are in tall grass, which would hide it: while it is thrown, the
// tufts round it and between it and each camera are left out of the draws. The vertices stay as they are, so nothing
// is uploaded again. Whether the cameras then see it is asked of the triangles that are left.
#include "world.h"
#include <SDL3/SDL.h>
#include <math.h>

// In battle units: the circle that is cleared round the spot, how far over it an eye must see, and how near an eye
// nothing may be
static const float room = 1.6f, seen = 0.4f, lens = 0.6f;

void PcBwClearing_Note(const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place, u32 vertex,
                       u32 first, u32 count, PcBwTuft *placed, u32 *placedCount) {
    // The tufts were added after all of the field's own
    if (!snapshot->tuftCount || vertex < snapshot->tufts[0].first)
        return;
    // The last tuft that begins at the vertex or before it
    u32 low = 0, high = snapshot->tuftCount;
    while (low < high) {
        const u32 middle = (low + high) / 2;
        if (snapshot->tufts[middle].first <= vertex)
            low = middle + 1;
        else
            high = middle;
    }
    if (vertex >= snapshot->tufts[low - 1].first + snapshot->tufts[low - 1].count)
        return;
    float root[3];
    PcBwPlace_ToBattle(layout, place, snapshot->tufts[low - 1].root, root);
    PcBwTuft *last = *placedCount ? &placed[*placedCount - 1] : NULL;
    if (last && last->first + last->count == first && !SDL_memcmp(last->root, root, sizeof(root)))
        last->count += count;
    else if (*placedCount < PC_BW_TUFTS)
        placed[(*placedCount)++] = (PcBwTuft){ first, count, { root[0], root[1], root[2] } };
}

// The run that speaks for a tuft: its leaves. The shadow under it has runs of its own, with the same root, after them
static const PcBwTuft *Leaves(const PcBwPlaced *map, u32 tuft) {
    const float *root = map->tufts[tuft].root;
    u32 first = 0;
    while (map->tufts[first].root[0] != root[0] ||
           SDL_memcmp(map->tufts[first].root, root, sizeof(map->tufts[first].root)))
        first++;
    return &map->tufts[first];
}

// Whether a tuft goes: rooted in the circle round the spot or in the wedge that narrows from there to an eye, or with
// leaves that would cross a line or reach a lens
static bool InTheWay(const PcGxVertex *vertices, const PcBwTuft *tuft, const float spot[3], const float (*eyes)[3],
                     u32 eyeCount) {
    // The furthest of its corners from its root, by the squares: those are exact as doubles
    double most = -1;
    u32 furthest = tuft->first;
    for (u32 i = tuft->first; i < tuft->first + tuft->count; i++) {
        const double x = vertices[i].clip[0] - tuft->root[0], z = vertices[i].clip[2] - tuft->root[2];
        const double away = x * x + z * z;
        if (away > most) {
            most = away;
            furthest = i;
        }
    }
    const float *at = vertices[furthest].clip, reach = hypotf(at[0] - tuft->root[0], at[2] - tuft->root[2]);
    const float x = tuft->root[0] - spot[0], z = tuft->root[2] - spot[2];
    for (u32 eye = 0; eye < eyeCount; eye++) {
        const float wayX = eyes[eye][0] - spot[0], wayZ = eyes[eye][2] - spot[2];
        const float along = SDL_clamp((x * wayX + z * wayZ) / SDL_max(wayX * wayX + wayZ * wayZ, 1e-6f), 0.0f, 1.0f);
        const float aside = hypotf(x - along * wayX, z - along * wayZ);
        if (aside <= SDL_max(room * (1 - along), reach) || hypotf(x - wayX, z - wayZ) <= reach + lens)
            return true;
    }
    return false;
}

static void Sub(const float a[3], const float b[3], float out[3]) {
    for (int i = 0; i < 3; i++)
        out[i] = a[i] - b[i];
}

static float Dot(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void Cross(const float a[3], const float b[3], float out[3]) {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

// Whether the line from .. to goes through a triangle, from either side
static bool Crosses(const float from[3], const float to[3], const float *a, const float *b, const float *c) {
    float way[3], one[3], two[3], start[3], p[3], q[3];
    Sub(to, from, way);
    Sub(b, a, one);
    Sub(c, a, two);
    Sub(from, a, start);
    Cross(way, two, p);
    const float det = Dot(one, p);
    if (fabsf(det) < 1e-9f)
        return false;
    const float u = Dot(start, p) / det;
    Cross(start, one, q);
    const float v = Dot(way, q) / det, t = Dot(two, q) / det;
    return u >= 0 && v >= 0 && u + v <= 1 && t >= 0 && t <= 1;
}

// How far a point is from the line a .. b, squared
static float FromEdge(const float point[3], const float *a, const float *b) {
    float edge[3], to[3];
    Sub(b, a, edge);
    Sub(point, a, to);
    const float t = SDL_clamp(Dot(to, edge) / SDL_max(Dot(edge, edge), 1e-12f), 0.0f, 1.0f);
    for (int i = 0; i < 3; i++)
        to[i] -= t * edge[i];
    return Dot(to, to);
}

// The same from a triangle: from its plane where the point is over its inside, else from its nearest edge
static float FromTriangle(const float point[3], const float *a, const float *b, const float *c) {
    const float *corner[3] = { a, b, c };
    float one[3], two[3], normal[3], to[3];
    Sub(b, a, one);
    Sub(c, a, two);
    Cross(one, two, normal);
    const float length = Dot(normal, normal);
    bool inside = length > 1e-12f;
    for (int i = 0; i < 3 && inside; i++) {
        float edge[3], in[3];
        Sub(corner[(i + 1) % 3], corner[i], edge);
        Sub(point, corner[i], to);
        Cross(normal, edge, in);
        inside = Dot(in, to) >= 0;
    }
    if (inside) {
        Sub(point, a, to);
        return Dot(to, normal) * Dot(to, normal) / length;
    }
    return SDL_min(SDL_min(FromEdge(point, a, b), FromEdge(point, b, c)), FromEdge(point, c, a));
}

// Whether a box reaches into another
static bool Overlap(const float low[3], const float high[3], const float otherLow[3], const float otherHigh[3]) {
    return low[0] <= otherHigh[0] && high[0] >= otherLow[0] && low[2] <= otherHigh[2] && high[2] >= otherLow[2] &&
           low[1] <= otherHigh[1] && high[1] >= otherLow[1];
}

// Whether every eye sees over the spot, with nothing at its lens. One under the ground does not: the ground is on its
// line. One pass over the triangles, most of which are nowhere near any line
static bool Sees(const PcGxVertex *vertices, const PcBwDraw *draws, u32 drawCount, const float spot[3],
                 const float (*eyes)[3], u32 eyeCount) {
    const float target[3] = { spot[0], spot[1] + seen, spot[2] };
    float allLow[3], allHigh[3];
    for (int i = 0; i < 3; i++) {
        allLow[i] = allHigh[i] = target[i];
        for (u32 eye = 0; eye < eyeCount; eye++) {
            allLow[i] = SDL_min(allLow[i], eyes[eye][i] - lens);
            allHigh[i] = SDL_max(allHigh[i], eyes[eye][i] + lens);
        }
    }
    for (u32 draw = 0; draw < drawCount; draw++) {
        for (u32 v = draws[draw].first; v + 2 < draws[draw].first + draws[draw].count; v += 3) {
            const float *a = vertices[v].clip, *b = vertices[v + 1].clip, *c = vertices[v + 2].clip;
            // Most lie wholly to one side of it all
            if ((a[0] > allHigh[0] && b[0] > allHigh[0] && c[0] > allHigh[0]) ||
                (a[0] < allLow[0] && b[0] < allLow[0] && c[0] < allLow[0]) ||
                (a[2] > allHigh[2] && b[2] > allHigh[2] && c[2] > allHigh[2]) ||
                (a[2] < allLow[2] && b[2] < allLow[2] && c[2] < allLow[2]))
                continue;
            float low[3], high[3];
            for (int i = 0; i < 3; i++) {
                low[i] = SDL_min(SDL_min(a[i], b[i]), c[i]);
                high[i] = SDL_max(SDL_max(a[i], b[i]), c[i]);
            }
            if (!Overlap(low, high, allLow, allHigh))
                continue;
            for (u32 eye = 0; eye < eyeCount; eye++) {
                float lineLow[3], lineHigh[3], lensLow[3], lensHigh[3];
                for (int i = 0; i < 3; i++) {
                    lineLow[i] = SDL_min(eyes[eye][i], target[i]);
                    lineHigh[i] = SDL_max(eyes[eye][i], target[i]);
                    lensLow[i] = eyes[eye][i] - lens;
                    lensHigh[i] = eyes[eye][i] + lens;
                }
                if (Overlap(low, high, lineLow, lineHigh) && Crosses(eyes[eye], target, a, b, c))
                    return false;
                if (Overlap(low, high, lensLow, lensHigh) && FromTriangle(eyes[eye], a, b, c) < lens * lens)
                    return false;
            }
        }
    }
    return true;
}

bool PcBwClearing_Open(PcBwClearing *clearing, const PcBwPlaced *map, const float spot[3], const float (*eyes)[3],
                       u32 eyeCount) {
    PcBwClearing_Close(clearing);
    // Each tuft left out parts a run in two at most
    PcBwDraw *draws = SDL_malloc((map->drawCount + map->tuftCount + 1) * sizeof(*draws));
    if (!draws)
        return false;
    u32 count = 0, tuft = 0;
    for (u32 i = 0; i < map->drawCount; i++) {
        const PcBwDraw *draw = &map->draws[i];
        const u32 end = draw->first + draw->count;
        u32 from = draw->first;
        for (; tuft < map->tuftCount && map->tufts[tuft].first < end; tuft++) {
            const PcBwTuft *at = &map->tufts[tuft];
            if (!InTheWay(map->vertices, Leaves(map, tuft), spot, eyes, eyeCount))
                continue;
            if (at->first > from)
                draws[count++] = (PcBwDraw){ from, at->first - from, draw->pipeline };
            from = at->first + at->count;
        }
        if (end > from)
            draws[count++] = (PcBwDraw){ from, end - from, draw->pipeline };
    }
    clearing->draws = draws;
    clearing->count = count;
    return Sees(map->vertices, draws, count, spot, eyes, eyeCount);
}

void PcBwClearing_Close(PcBwClearing *clearing) {
    SDL_free(clearing->draws);
    *clearing = (PcBwClearing){ 0 };
}

const PcBwDraw *PcBwClearing_Draws(const PcBwClearing *clearing, const PcBwPlaced *map, u32 *count) {
    *count = clearing->draws ? clearing->count : map->drawCount;
    return clearing->draws ? clearing->draws : map->draws;
}
