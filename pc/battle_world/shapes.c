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

// A fence's picture, read along the fence (columns) and upward (rows), whichever way it lies in the texture
enum { COLUMNS = 512, HEIGHT = 128 };
typedef struct {
    PcBwSnapshot *snapshot;
    const PcGxVertex *paint;
    PcBwCard card;
    // The texture's axis that goes up, and whether its rows are counted downward
    int up;
    bool turned;
    int left, right, low, high;
    // Map units to a texel, along and up; and the way across the fence, one unit long
    float wide, tall, across[3];
    bool okay;
} Panel;

static int Texel(const Panel *p, int row) {
    return p->turned ? -row - 1 : row;
}

static bool Solid(const Panel *p, int column, int row) {
    const int at = Texel(p, row);
    return row >= p->low && row < p->high && PcBwTexels_Alpha(p->snapshot, p->paint->texture, p->up ? column : at, p->up ? at : column) >= 128;
}

static u32 Colour(const Panel *p, int column, int row) {
    const int at = Texel(p, row);
    return PcBwTexels_Colour(p->snapshot, p->paint->texture, p->up ? column : at, p->up ? at : column);
}

static PcBwCorner Corner(const Panel *p, const float at[2], float out, float column, float row, float light) {
    PcBwCorner corner = { .light = light };
    const float place[2] = { at[0], p->turned ? -at[1] : at[1] }, texel[2] = { column, p->turned ? -row : row };
    PcBwCard_At(&p->card, place[!p->up], place[p->up], corner.at);
    for (int i = 0; i < 3; i++)
        corner.at[i] += p->across[i] * out;
    corner.uv[0] = texel[!p->up];
    corner.uv[1] = texel[p->up];
    return corner;
}

// One part of a fence: an outline on the panel, in columns and rows and anticlockwise, so deep to both sides of it. The
// outline's faces show what the picture has there. The narrow sides show as much of the picture beside them as they are deep:
// upright ones the columns about the middle of the part (from .. to), level ones the rows from top down.
static void Part(Panel *p, const float (*outline)[2], u32 count, float depth, float from, float to, float top) {
    PcBwCorner face[2][5];
    const float half = depth / 2, columns = depth / p->wide, first = (from + to - columns) / 2;
    const float *along = p->card.across, *up = p->card.down;
    if (p->up == 0) {
        along = p->card.down;
        up = p->card.across;
    }
    for (u32 i = 0; i < count; i++) {
        const float *a = outline[i], *b = outline[(i + 1) % count];
        face[0][i] = Corner(p, a, -half, a[0], a[1], 1);
        face[1][i] = Corner(p, a, half, a[0], a[1], 1);
        const float right = (b[1] - a[1]) * p->tall, rise = (a[0] - b[0]) * p->wide;
        float normal[3];
        for (int axis = 0; axis < 3; axis++)
            normal[axis] = along[axis] / p->wide * right + (p->turned ? -up[axis] : up[axis]) / p->tall * rise;
        const float light = PcBwShape_Light(normal) * (rise > 0.1f ? 1 : rise < -0.1f ? 0.8f : 0.85f);
        float uv[4][2];
        if (fabsf(right) > 0.01f) {
            // A slope is longer than it is high, and its picture goes on down
            const float high = fmaxf(a[1], b[1]), over = rise > 0.1f ? SDL_min(high, top) - high : 0, rows = SDL_sqrtf(right * right + rise * rise) / p->tall;
            const float ends[2] = { high + over - (a[1] < b[1] ? rows : 0), high + over - (a[1] < b[1] ? 0 : rows) };
            for (int c = 0; c < 4; c++) {
                uv[c][0] = first + (c == 0 || c == 1 ? 0 : columns);
                uv[c][1] = ends[c == 1 || c == 2];
            }
        } else {
            const float edge = rise > 0 ? fminf(a[1], top) : a[1] + depth / p->tall;
            for (int c = 0; c < 4; c++) {
                uv[c][0] = c == 1 || c == 2 ? b[0] : a[0];
                uv[c][1] = edge - (c < 2 ? 0 : depth / p->tall);
            }
        }
        const PcBwCorner side[4] = { Corner(p, a, -half, uv[0][0], uv[0][1], light), Corner(p, b, -half, uv[1][0], uv[1][1], light),
                                     Corner(p, b, half, uv[2][0], uv[2][1], light), Corner(p, a, half, uv[3][0], uv[3][1], light) };
        p->okay = p->okay && PcBwShape_Face(p->snapshot, p->paint, side, 4);
    }
    for (int i = 0; i < 2; i++)
        p->okay = p->okay && PcBwShape_Face(p->snapshot, p->paint, face[i], count);
}

static void Beam(Panel *p, float left, float right, float low, float high, float depth, float from, float to) {
    const float outline[4][2] = { { left, low }, { right, low }, { right, high }, { left, high } };
    Part(p, outline, 4, depth, from, to, high);
}

// How far the picture is drawn to one side (-1, 1) of a place in a row, up to so many columns
static int Drawn(const Panel *p, float at, int side, int row, int most) {
    int count = 0;
    while (count < most && Solid(p, side < 0 ? (int)ceilf(at) - 1 - count : (int)floorf(at) + count, row))
        count++;
    return count;
}

// An upright, from the ground to its top. Where the picture narrows above it, it has a pointed top with straight edges,
// inside the drawn ones: in the middle, or at the side if it is cut aslant.
static void Post(Panel *p, int left, int right, int from, int to, float low, int top, int peak, float depth) {
    // Half a post, at a length's end, has a flat top
    if (peak == top || left != from || right != to) {
        Beam(p, (float)left, (float)right, low, (float)top, depth, (float)from, (float)to);
        return;
    }
    int first = from, last = to;
    while (first < to - 1 && !Solid(p, first, peak - 1))
        first++;
    while (last > first + 1 && !Solid(p, last - 1, peak - 1))
        last--;
    const float tip = first == from ? (float)from : last == to ? (float)to : (from + to) / 2.0f;
    const float reach[2] = { tip - from, to - tip };
    float shoulders[2] = { (float)peak, (float)peak };
    int whole = top;
    for (int side = 0; side < 2; side++) {
        float steep = 1e6f;
        for (int row = top; row < peak && reach[side] > 0; row++)
            steep = fminf(steep, fmaxf((float)Drawn(p, tip, side * 2 - 1, row, (int)reach[side]), 0.5f) / (peak - row));
        shoulders[side] = fmaxf(peak - reach[side] / steep, low + 1);
    }
    while (whole < peak && (Drawn(p, tip, -1, whole, to - from) + Drawn(p, tip, 1, whole, to - from)) * p->wide >= depth)
        whole++;
    const float outline[5][2] = { { (float)left, low }, { (float)right, low }, { (float)right, shoulders[1] }, { tip, (float)peak }, { (float)left, shoulders[0] } };
    if (tip == from)
        Part(p, outline, 4, depth, (float)from, (float)to, (float)whole);
    else if (tip == to)
        Part(p, (const float[4][2]){ { (float)left, low }, { (float)right, low }, { tip, (float)peak }, { (float)left, shoulders[0] } }, 4, depth, (float)from,
             (float)to, (float)whole);
    else
        Part(p, outline, 5, depth, (float)from, (float)to, (float)whole);
}

// What is drawn between posts and rails. A few bars have a thickness of their own; a mesh, whose every hole would need
// sides, is two sheets
static void Fill(Panel *p, int left, int right, int low, int high, float depth) {
    u32 edges = 0;
    bool any = false;
    for (int row = low; row < high; row++)
        for (int column = left; column < right; column++) {
            const bool here = Solid(p, column, row);
            any |= here;
            edges += (column > left && here != Solid(p, column - 1, row)) + (row > low && here != Solid(p, column, row - 1));
        }
    if (!any)
        return;
    if (edges > (u32)((right - left) * (high - low)) / 3) {
        Beam(p, (float)left, (float)right, (float)low, (float)high, depth, (float)left, (float)right);
        return;
    }
    PcBwCard bars = p->card;
    const float ends[2] = { p->turned ? (float)-high : (float)low, p->turned ? (float)-low : (float)high };
    bars.from[!p->up] = (float)left;
    bars.to[!p->up] = (float)right;
    bars.from[p->up] = ends[0];
    bars.to[p->up] = ends[1];
    p->okay = p->okay && PcBwShape_Thick(p->snapshot, p->paint, &bars, depth);
}

// In the middle of the length, for a railing on stairs goes down along it
static void Top(const Panel *p, PcBwFence *fence, float row) {
    float at[3];
    const PcBwCorner corner = Corner(p, (float[2]){ (p->left + p->right) / 2.0f, row }, 0, 0, 0, 1);
    SDL_memcpy(at, corner.at, sizeof(at));
    if (fence->topCount < SDL_arraysize(fence->tops))
        fence->tops[fence->topCount++] = at[1];
}

static bool Read(Panel *p, PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwCard *card) {
    *p = (Panel){ .snapshot = snapshot, .paint = paint, .card = *card, .okay = true };
    const float *a = card->across, *d = card->down;
    p->up = fabsf(d[1]) > fabsf(a[1]);
    p->turned = (p->up ? d : a)[1] < 0;
    const float sizes[2] = { SDL_sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]), SDL_sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]) };
    p->wide = sizes[!p->up];
    p->tall = sizes[p->up];
    const float normal[3] = { a[1] * d[2] - a[2] * d[1], a[2] * d[0] - a[0] * d[2], a[0] * d[1] - a[1] * d[0] };
    const float length = SDL_sqrtf(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
    if (length < 1e-6f)
        return false;
    for (int i = 0; i < 3; i++)
        p->across[i] = normal[i] / length;
    p->left = (int)floorf(card->from[!p->up] + 0.5f);
    p->right = (int)floorf(card->to[!p->up] + 0.5f);
    p->low = (int)floorf((p->turned ? -card->to[p->up] : card->from[p->up]) + 0.5f);
    p->high = (int)floorf((p->turned ? -card->from[p->up] : card->to[p->up]) + 0.5f);
    return p->right > p->left && p->right - p->left <= COLUMNS && p->high > p->low && p->high - p->low <= HEIGHT;
}

// Whether a picture is of one post and nothing else, and the columns and rows it fills
static bool OnePost(const Panel *p, int *from, int *to, int *low, int *top) {
    const int middle = (p->low + p->high) / 2;
    if ((p->right - p->left) * p->wide > (p->high - p->low) * p->tall / 2)
        return false;
    *from = *to = (p->left + p->right) / 2;
    *from -= Drawn(p, (float)*from, -1, middle, *from - p->left);
    *to += Drawn(p, (float)*to, 1, middle, p->right - *to);
    *low = p->high;
    *top = p->low;
    for (int row = p->low; row < p->high; row++) {
        bool whole = *to > *from;
        for (int column = p->left; column < p->right; column++) {
            const bool within = column >= *from && column < *to, here = Solid(p, column, row);
            if (here && !within)
                return false;
            whole = whole && (here || !within);
        }
        if (whole) {
            *low = SDL_min(*low, row);
            *top = row + 1;
        }
    }
    return (*top - *low) * 2 > p->high - p->low;
}

bool PcBwShape_IsPost(PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwCard *card) {
    Panel p;
    int columns[2], rows[2];
    return Read(&p, snapshot, paint, card) && OnePost(&p, &columns[0], &columns[1], &rows[0], &rows[1]);
}

bool PcBwShape_Fence(PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwCard *card, PcBwFence *fence) {
    enum { RAILS = 6 };
    Panel p;
    fence->topCount = 0;
    if (!Read(&p, snapshot, paint, card))
        return false;
    int from, to, low, top;
    if (OnePost(&p, &from, &to, &low, &top)) {
        p.card.origin[1] -= (low - p.low) * p.tall + 0.3f;
        Beam(&p, (float)from, (float)to, (float)low, (float)top, (to - from) * p.wide, (float)from, (float)to);
        Top(&p, fence, (float)top);
        return p.okay;
    }

    // The rows that are drawn from end to end are rails
    int rails[RAILS][2], railCount = 0, foot = p.high;
    for (int row = p.low; row < p.high; row++) {
        int drawn = 0;
        for (int column = p.left; column < p.right; column++)
            drawn += Solid(&p, column, row);
        if (drawn)
            foot = SDL_min(foot, row);
        if (drawn < p.right - p.left)
            continue;
        if (railCount && rails[railCount - 1][1] == row)
            rails[railCount - 1][1]++;
        else if (railCount < RAILS)
            SDL_memcpy(rails[railCount++], (int[2]){ row, row + 1 }, sizeof(rails[0]));
    }
    if (!railCount)
        return false;

    // Columns drawn from the ground to a rail are posts; how high each is drawn without a gap
    int tops[COLUMNS];
    bool stands = false;
    for (int column = p.left; column < p.right; column++) {
        int *top = &tops[column - p.left];
        for (*top = foot; *top < p.high && Solid(&p, column, *top);)
            ++*top;
        if (foot == rails[0][0] || *top < rails[0][1])
            *top = 0x7fff;
        stands |= *top != 0x7fff;
    }
    // Their drawn foot stands in the ground
    if (stands)
        p.card.origin[1] -= (foot - p.low) * p.tall + 0.3f;
    int before = p.left;
    for (int column = p.left; column <= p.right;) {
        int end = column, peak = p.low;
        top = 0x7fff;
        for (; end < p.right && tops[end - p.left] != 0x7fff; end++) {
            top = SDL_min(top, tops[end - p.left]);
            peak = SDL_max(peak, tops[end - p.left]);
        }
        if (end == column && column < p.right) {
            column++;
            continue;
        }
        // Up to this post
        for (int gap = 0; gap <= railCount && column > before; gap++) {
            const int low = gap ? rails[gap - 1][1] : foot, high = gap < railCount ? rails[gap][0] : p.high;
            if (high > low)
                Fill(&p, before, column, low, high, fence->depth * 0.35f);
        }
        before = end;
        if (end == column)
            break;
        // The whole of it, where the length was cut through one
        int differ = 0, rows = 0;
        from = column;
        to = end;
        while (column == p.left && from > column - 8 && Solid(&p, from - 1, foot) && Solid(&p, from - 1, rails[0][0] - 1))
            from--;
        while (end == p.right && to < end + 8 && Solid(&p, to, foot) && Solid(&p, to, rails[0][0] - 1))
            to++;
        // It is before the rails if they are not drawn across it
        int beside = p.left;
        while (beside < p.right && tops[beside - p.left] != 0x7fff)
            beside++;
        for (int rail = 0; rail < railCount && beside < p.right; rail++)
            for (int row = rails[rail][0]; row < rails[rail][1]; row++)
                for (int at = column; at < end; at++, rows++)
                    differ += Colour(&p, at, row) != Colour(&p, beside, row);
        const bool ahead = differ * 3 > rows;
        const float depth = fminf((to - from) * p.wide, fence->depth * (ahead ? 2 : 0.6f));
        // A rail that lies on it hides its end
        if (!ahead && peak == rails[railCount - 1][1])
            top = --peak;
        float left = (float)column, right = (float)end;
        const bool given = (column == p.left && fence->ends[0] < 0) || (end == p.right && fence->ends[1] < 0);
        // One that gives the corner away keeps what is left of it beside the other's
        if (ahead && column == p.left)
            left -= fence->ends[0] * depth / 2 / p.wide;
        if (ahead && end == p.right)
            right += fence->ends[1] * depth / 2 / p.wide;
        if (ahead && (left != column || right != end) && right > left)
            Beam(&p, left, right, (float)foot, (float)top, depth, (float)from, (float)to);
        else if (!given)
            Post(&p, column, end, from, to, (float)foot, top, peak, depth);
        if (ahead)
            Top(&p, fence, (float)top);
        column = end;
    }
    const float reach = fence->depth / 2 / p.wide;
    for (int i = 0; i < railCount; i++) {
        // A rail that is deeper than it is drawn high is laid of beams side by side, or its top would need more rows
        const int beams = SDL_max((int)ceilf(fence->depth / ((rails[i][1] - rails[i][0]) * p.tall) - 0.15f), 1);
        for (int beam = 0; beam < beams; beam++) {
            Panel half = p;
            for (int axis = 0; axis < 3; axis++)
                half.card.origin[axis] += p.across[axis] * fence->depth * ((beam + 0.5f) / beams - 0.5f);
            Beam(&half, p.left - fence->ends[0] * reach, p.right + fence->ends[1] * reach, (float)rails[i][0], (float)rails[i][1], fence->depth / beams,
                 (float)p.left, (float)p.left + 2 * reach / beams);
            p.okay = half.okay;
        }
        Top(&p, fence, (float)rails[i][1]);
    }
    return p.okay;
}
