// The bodies the battle's map is mended with. All are closed, stand on the ground they are given and keep within the
// thing they replace.
#include "shapes.h"
#include <SDL3/SDL.h>
#include <math.h>

float PcBwShape_Chance(float x, float z, u32 purpose) {
    u32 hash = (u32)(int)floorf(x) * 73856093u ^ (u32)(int)floorf(z) * 19349663u ^ purpose * 83492791u;
    hash = (hash ^ hash >> 13) * 1274126177u;
    return (float)((hash ^ hash >> 16) & 0xffff) / 65535.0f;
}

// The pictures carry their own light from above. What is added is what tells a round thing from a flat one: a light
// from the south-west, where the field's camera stands, and little of it below.
float PcBwShape_Light(const float normal[3]) {
    static const float sun[3] = { -0.40f, 0.76f, 0.51f };
    float length = sqrtf(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
    if (length < 1e-6f)
        return 1;
    float facing = (normal[0] * sun[0] + normal[1] * sun[1] + normal[2] * sun[2]) / length;
    return 0.88f + (facing > 0 ? 0.22f : 0.20f) * facing;
}

bool PcBwShape_Face(PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwCorner *corners, u32 count) {
    for (u32 i = 1; i + 1 < count; i++) {
        const PcBwCorner *of[3] = { &corners[0], &corners[i], &corners[i + 1] };
        PcGxVertex triangle[3];
        for (int c = 0; c < 3; c++) {
            triangle[c] = *paint;
            SDL_memcpy(triangle[c].clip, of[c]->at, sizeof(of[c]->at));
            SDL_memcpy(triangle[c].uv, of[c]->uv, sizeof(of[c]->uv));
            triangle[c].clip[3] = 1;
            triangle[c].polygon |= 0xc0;
            for (int channel = 0; channel < 3; channel++)
                triangle[c].color[channel] = SDL_min(paint->color[channel] * of[c]->light, 1.0f);
        }
        if (!PcBwSnapshot_AddVertices(snapshot, triangle, 3))
            return false;
    }
    return true;
}

bool PcBwShape_Turned(PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwTurned *shape) {
    enum { SIDES = 16 };
    const u32 sides = SDL_min(shape->sides, SIDES);
    const float *foot = shape->foot, turn = PcBwShape_Chance(foot[0], foot[2], 0) * 2 * SDL_PI_F;
    PcBwCorner rings[2][SIDES + 1];
    for (u32 r = 0; r < shape->ringCount; r++) {
        const PcBwRing *ring = &shape->rings[r], *over = r ? ring - 1 : ring;
        const PcBwRing *under = r + 1 < shape->ringCount ? ring + 1 : ring;
        PcBwCorner *row = rings[r & 1], *above = rings[~r & 1];
        for (u32 side = 0; side <= sides; side++) {
            u32 k = side % sides;
            float angle = turn + 2 * SDL_PI_F * k / sides;
            // Every other corner stands in, over one that stands out, and each strays a little by itself: boughs
            float stray = ((k + r) & 1 ? -1.0f : 0.0f) + 0.8f * (PcBwShape_Chance(foot[0] + k, foot[2], 1 + r) - 0.5f);
            float radius = ring->radius * (1 + ring->ragged * stray);
            const float normal[3] = { cosf(angle) * (over->y - under->y), under->radius - over->radius,
                                      sinf(angle) * (over->y - under->y) };
            // The picture once over each half: from its left edge to its right one, and back
            float wave = 1 - fabsf(remainderf(4.0f * side / sides, 4));
            row[side] = (PcBwCorner){ { foot[0] + cosf(angle) * radius, foot[1] + ring->y + ring->ragged * ring->radius * stray * 0.5f,
                                        foot[2] + sinf(angle) * radius },
                                      { shape->axis + wave * ring->reach, ring->v },
                                      PcBwShape_Light(normal) * (1 + ring->ragged * (stray + 0.5f)) };
        }
        for (u32 side = 0; r && side < sides; side++) {
            const PcBwCorner face[4] = { above[side], above[side + 1], row[side + 1], row[side] };
            if (!PcBwShape_Face(snapshot, paint, face, 4))
                return false;
        }
        if ((over == ring || under == ring) && !PcBwShape_Face(snapshot, paint, row, sides))
            return false;
    }
    return true;
}

static PcGxVertex Between(const PcGxVertex *a, const PcGxVertex *b, float part) {
    PcGxVertex v = *a;
    for (int i = 0; i < 4; i++) {
        v.clip[i] += (b->clip[i] - a->clip[i]) * part;
        v.color[i] += (b->color[i] - a->color[i]) * part;
    }
    for (int i = 0; i < 2; i++)
        v.uv[i] += (b->uv[i] - a->uv[i]) * part;
    return v;
}

u32 PcBwShape_Cut(const PcGxVertex *from, u32 count, int axis, float at, bool over, PcGxVertex *to) {
    u32 kept = 0;
    for (u32 i = 0; i < count; i++) {
        const PcGxVertex *a = &from[i], *b = &from[(i + 1) % count];
        const float x = over ? a->clip[axis] - at : at - a->clip[axis], y = over ? b->clip[axis] - at : at - b->clip[axis];
        if (x >= 0)
            to[kept++] = *a;
        if ((x > 0 && y < 0) || (x < 0 && y > 0))
            to[kept++] = Between(a, b, x / (x - y));
    }
    return kept;
}

bool PcBwCard_Read(const PcGxVertex t[3], PcBwCard *card) {
    float u1 = t[1].uv[0] - t[0].uv[0], v1 = t[1].uv[1] - t[0].uv[1];
    float u2 = t[2].uv[0] - t[0].uv[0], v2 = t[2].uv[1] - t[0].uv[1], area = u1 * v2 - u2 * v1;
    if (fabsf(area) < 1e-3f)
        return false;
    for (int i = 0; i < 3; i++) {
        float a = t[1].clip[i] - t[0].clip[i], b = t[2].clip[i] - t[0].clip[i];
        card->across[i] = (a * v2 - b * v1) / area;
        card->down[i] = (b * u1 - a * u2) / area;
        card->origin[i] = t[0].clip[i] - card->across[i] * t[0].uv[0] - card->down[i] * t[0].uv[1];
    }
    for (int i = 0; i < 2; i++) {
        card->from[i] = fminf(t[0].uv[i], fminf(t[1].uv[i], t[2].uv[i]));
        card->to[i] = fmaxf(t[0].uv[i], fmaxf(t[1].uv[i], t[2].uv[i]));
    }
    return true;
}

void PcBwCard_At(const PcBwCard *card, float u, float v, float at[3]) {
    for (int i = 0; i < 3; i++)
        at[i] = card->origin[i] + card->across[i] * u + card->down[i] * v;
}

bool PcBwShape_Flat(PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwCard *card) {
    const float corners[4][2] = { { card->from[0], card->from[1] }, { card->to[0], card->from[1] },
                                  { card->to[0], card->to[1] },     { card->from[0], card->to[1] } };
    PcBwCorner face[4];
    for (int c = 0; c < 4; c++) {
        PcBwCard_At(card, corners[c][0], corners[c][1], face[c].at);
        SDL_memcpy(face[c].uv, corners[c], sizeof(corners[c]));
        face[c].light = 1;
    }
    return PcBwShape_Face(snapshot, paint, face, 4);
}

// One side of a thick card, along the edge from (u0, v0) to (u1, v1), painted with the texels beside it
static bool Side(PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwCard *card, const float half[3], float u0,
                 float v0, float u1, float v1, float inU, float inV, float light) {
    const float ends[4][3] = { { u0, v0, 1 }, { u1, v1, 1 }, { u1, v1, -1 }, { u0, v0, -1 } };
    PcBwCorner face[4];
    for (int c = 0; c < 4; c++) {
        // At the card's own edge where that lies within a texel
        PcBwCard_At(card, SDL_clamp(ends[c][0], card->from[0], card->to[0]), SDL_clamp(ends[c][1], card->from[1], card->to[1]), face[c].at);
        for (int i = 0; i < 3; i++)
            face[c].at[i] += half[i] * ends[c][2];
        face[c].uv[0] = ends[c][0] + inU;
        face[c].uv[1] = ends[c][1] + inV;
        face[c].light = light;
    }
    return PcBwShape_Face(snapshot, paint, face, 4);
}

bool PcBwShape_Thick(PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwCard *card, float thickness) {
    const float *a = card->across, *d = card->down;
    float half[3] = { a[1] * d[2] - a[2] * d[1], a[2] * d[0] - a[0] * d[2], a[0] * d[1] - a[1] * d[0] };
    float length = sqrtf(half[0] * half[0] + half[1] * half[1] + half[2] * half[2]);
    if (length < 1e-6f)
        return false;
    for (int i = 0; i < 3; i++)
        half[i] *= thickness / 2 / length;
    int left = (int)floorf(card->from[0] + 0.5f), right = (int)floorf(card->to[0] + 0.5f);
    int top = (int)floorf(card->from[1] + 0.5f), bottom = (int)floorf(card->to[1] + 0.5f);
#define SOLID(x, y)                                                                                                    \
    ((x) >= left && (x) < right && (y) >= top && (y) < bottom && PcBwTexels_Alpha(snapshot, paint->texture, x, y) >= 128)
    for (int side = -1; side <= 1; side += 2) {
        PcBwCard face = *card;
        for (int i = 0; i < 3; i++)
            face.origin[i] += half[i] * side;
        if (!PcBwShape_Flat(snapshot, paint, &face))
            return false;
    }
    // Which way the picture's sides look, for their light
    const float up[3] = { -d[0], -d[1], -d[2] }, back[3] = { -a[0], -a[1], -a[2] };
    const float over = PcBwShape_Light(up), under = PcBwShape_Light(d) * 0.8f, ahead = PcBwShape_Light(a) * 0.85f, behind = PcBwShape_Light(back) * 0.85f;
    for (int y = top; y <= bottom; y++)
        for (int x = left; x < right;) {
            bool here = SOLID(x, y), above = SOLID(x, y - 1);
            int end = x + 1;
            while (end < right && SOLID(end, y) == here && SOLID(end, y - 1) == above)
                end++;
            if (here != above && !Side(snapshot, paint, card, half, (float)x, (float)y, (float)end, (float)y, 0,
                                       here ? 0.5f : -0.5f, here ? over : under))
                return false;
            x = end;
        }
    for (int x = left; x <= right; x++)
        for (int y = top; y < bottom;) {
            bool here = SOLID(x, y), before = SOLID(x - 1, y);
            int end = y + 1;
            while (end < bottom && SOLID(x, end) == here && SOLID(x - 1, end) == before)
                end++;
            if (here != before && !Side(snapshot, paint, card, half, (float)x, (float)y, (float)x, (float)end,
                                        here ? 0.5f : -0.5f, 0, here ? behind : ahead))
                return false;
            y = end;
        }
#undef SOLID
    return true;
}
