#include "field_stairs.h"
#include "gx_backend.h"
#include "nnsys/g3d.h"
#include "stair_pictures.h"
#include "texture_detail.h"
#include <SDL3/SDL.h>
#include <math.h>

enum { TEXTURE_BITS = 0x3ff0ffff, NOTES = 16, MOST_TEXELS = 128 * 128, MOST_SLOPES = 512, MOST_STEPS = 128 };
// In place of a slope's number
enum { NONE = MOST_SLOPES };

static struct {
    u32 texture;
    float steps;
} notes[NOTES];
static u32 noteCount;

// A corner in a space like the camera's but with y up, so that a tread is level in it
typedef struct {
    float at[3], uv[2], color[4];
} Point;

// A triangle of a flight's slope
typedef struct {
    Point t[3];
    PcGxVertex paint;
    float normal[3];
    PcStairs_Paint lines;
    // How wide it is along a step
    float wide;
    // Which of u and v goes down the slope
    int along;
    // How far off its plane is
    float away;
    u32 vertex, flight;
    // The first of the flight with its number, and the next of its own flight, or NONE
    u32 first, next;
    // Whether it stays as it is, or steps have taken its place
    bool stays, stood;
    // Which of its edges another triangle of the flight has too
    bool shared[3];
} Slope;
static Slope slopes[MOST_SLOPES];
static u32 slopeCount;
// The boxes round them, by themselves: each is held against many others
typedef struct {
    float low[3], high[3];
} Box;
static Box boxes[MOST_SLOPES];
// The pairs near enough to share a corner, each slope with itself too. Few of these there could be are ever used
static u16 near[MOST_SLOPES * (MOST_SLOPES + 1) / 2][2];
static u32 nearCount;

static struct {
    float projection[4][4], axes[3][3], scale[2], shift;
    // The world's x and z in that space, and how far along them its origin is
    float across[2][3], origin[2];
} view;

void PcFieldStairs_NoteTexture(const char name[16], u32 texture) {
    if (PcGx.eye_capture || noteCount == NOTES || !(texture >> 26 & 7))
        return;
    const float steps = PcStairs_Count(name);
    const char *value = steps ? SDL_getenv("POKEBW2_FIELD_STAIRS") : NULL;
    if (!steps || (value && !SDL_atoi(value)) || (64 << (texture >> 20 & 7) << (texture >> 23 & 7)) > MOST_TEXELS)
        return;
    notes[noteCount].texture = texture & TEXTURE_BITS;
    notes[noteCount++].steps = steps;
}

static float Dot(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void Unproject(const float clip[4], float level[3]) {
    const float (*p)[4] = view.projection;
    float at[3];
    at[2] = (clip[3] - p[3][3]) / p[2][3];
    at[0] = (clip[0] / view.scale[0] - at[2] * p[2][0] - p[3][0]) / p[0][0];
    at[1] = ((clip[1] - clip[3] * view.shift) / view.scale[1] - at[2] * p[2][1] - p[3][1]) / p[1][1];
    for (int i = 0; i < 3; i++)
        level[i] = Dot(at, view.axes[i]);
}

// Where a corner is drawn, and as deep as if it were so many times as far off
static void Project(const float level[3], float further, float clip[restrict 4]) {
    const float (*p)[4] = view.projection;
    float at[3];
    for (int i = 0; i < 3; i++)
        at[i] = level[0] * view.axes[0][i] + level[1] * view.axes[1][i] + level[2] * view.axes[2][i];
    for (int j = 0; j < 4; j++)
        clip[j] = at[0] * view.projection[0][j] + at[1] * view.projection[1][j] + at[2] * view.projection[2][j] +
                  view.projection[3][j];
    clip[0] *= view.scale[0];
    clip[1] = clip[1] * view.scale[1] + clip[3] * view.shift;
    const float behind = at[2] * (1 - further);
    clip[2] = (clip[2] - p[2][2] * behind) / (clip[3] - p[2][3] * behind) * clip[3];
}

// Whether a triangle is part of a slope with steps painted on it
static bool Read(u32 vertex, float steps, Slope *slope, Box *box) {
    const PcGxVertex *v = &PcGx.vertices[vertex];
    for (int c = 0; c < 3; c++) {
        if (v[c].clip[3] <= 0)
            return false;
        Unproject(v[c].clip, slope->t[c].at);
        SDL_memcpy(slope->t[c].uv, v[c].uv, sizeof(v[c].uv));
        SDL_memcpy(slope->t[c].color, v[c].color, sizeof(v[c].color));
    }
    float a[3], b[3], *n = slope->normal;
    for (int i = 0; i < 3; i++) {
        a[i] = slope->t[1].at[i] - slope->t[0].at[i];
        b[i] = slope->t[2].at[i] - slope->t[0].at[i];
    }
    n[0] = a[1] * b[2] - a[2] * b[1];
    n[1] = a[2] * b[0] - a[0] * b[2];
    n[2] = a[0] * b[1] - a[1] * b[0];
    const float length = sqrtf(Dot(n, n));
    if (length < 1e-3f)
        return false;
    // Upward, whichever way round the triangle is
    const float scale = n[1] < 0 ? -length : length;
    for (int i = 0; i < 3; i++)
        n[i] /= scale;
    if (n[1] < 0.3f || n[1] > 0.97f)
        return false;
    // How the picture changes over one unit of height straight down the slope, and over one unit level along it
    const float flat = n[0] * n[0] + n[2] * n[2], down[2] = { n[0] * n[1] / flat, n[2] * n[1] / flat };
    const float level[2] = { -n[2] / sqrtf(flat), n[0] / sqrtf(flat) }, area = a[0] * b[2] - a[2] * b[0];
    float change[2][2];
    for (int way = 0; way < 2; way++) {
        const float *d = way ? level : down;
        const float p = (d[0] * b[2] - d[1] * b[0]) / area, q = (a[0] * d[1] - a[2] * d[0]) / area;
        for (int i = 0; i < 2; i++)
            change[way][i] = p * (v[1].uv[i] - v[0].uv[i]) + q * (v[2].uv[i] - v[0].uv[i]);
    }
    // The way that stays the same along a step. The other may change down the slope too, where the picture lies skewed.
    // Where neither changes along a step, the one that goes down
    const float still = 0.01f;
    slope->along = fabsf(change[0][1]) * (fabsf(change[1][0]) + still) >=
                   fabsf(change[0][0]) * (fabsf(change[1][1]) + still);
    slope->lines.rate = change[0][slope->along];
    slope->lines.step = (float)(8 << (v->texture >> (slope->along ? 23 : 20) & 7)) / steps;
    float ends[3];
    for (int c = 0; c < 3; c++)
        ends[c] = slope->t[c].at[0] * level[0] + slope->t[c].at[2] * level[1];
    slope->wide = SDL_max(ends[0], SDL_max(ends[1], ends[2])) - SDL_min(ends[0], SDL_min(ends[1], ends[2]));
    slope->lines.zero = v[0].uv[slope->along] + slope->lines.rate * slope->t[0].at[1];
    for (int i = 0; i < 3; i++) {
        box->low[i] = SDL_min(slope->t[0].at[i], SDL_min(slope->t[1].at[i], slope->t[2].at[i]));
        box->high[i] = SDL_max(slope->t[0].at[i], SDL_max(slope->t[1].at[i], slope->t[2].at[i]));
    }
    slope->lines.top = box->high[1];
    slope->lines.foot = box->low[1];
    slope->paint = *v;
    // Its steps are seen from either side
    slope->paint.polygon |= 192;
    slope->away = Dot(n, slope->t[0].at);
    slope->vertex = vertex;
    slope->stood = false;
    SDL_zeroa(slope->shared);
    // The painted steps lie across the slope
    slope->stays = fabsf(change[1][slope->along]) > 0.25f * fabsf(slope->lines.rate) * sqrtf(flat) / n[1];
    // A rail beside the steps has a texel or two of the picture
    return (slope->lines.top - slope->lines.foot) * fabsf(slope->lines.rate) > slope->lines.step * 0.75f;
}

// Corners nearer than this along each axis are one
static const float one_place = 0.3f;

static bool SameCorner(const float a[3], const float b[3]) {
    return fabsf(a[0] - b[0]) < one_place && fabsf(a[1] - b[1]) < one_place && fabsf(a[2] - b[2]) < one_place;
}

// Whether two are too far apart to share a corner: nearly all are
static bool Apart(const Box *one, const Box *other) {
    for (int i = 0; i < 3; i++)
        if (one->low[i] - other->high[i] >= one_place || other->low[i] - one->high[i] >= one_place)
            return true;
    return false;
}

// How many corners two share, and which
static int SharedCorners(const Slope *one, const Slope *other, bool same[3][3]) {
    int shared = 0;
    for (int c = 0; c < 9; c++)
        shared += same[c / 3][c % 3] = SameCorner(one->t[c / 3].at, other->t[c % 3].at);
    return shared;
}

static int SDLCALL ByFoot(const void *a, const void *b) {
    const float one = boxes[*(const u16 *)a].low[1], other = boxes[*(const u16 *)b].low[1];
    return (one > other) - (one < other);
}

// The last slope of a flight. Until all are joined each leads to a later one, and the last to itself
static u32 Last(u32 slope) {
    while (slopes[slope].flight != slope)
        slope = slopes[slope].flight;
    return slope;
}

// Slopes in one plane that share a corner are one flight. So are two that share an edge, where the flight winds or
// turns round a corner. A flight has the number of its last slope.
static void Join(void) {
    // From the lowest up, so that each need only be held against those that begin under its top
    u16 order[MOST_SLOPES];
    for (u32 i = 0; i < slopeCount; i++) {
        order[i] = (u16)i;
        slopes[i].flight = i;
    }
    SDL_qsort(order, slopeCount, sizeof(order[0]), ByFoot);
    nearCount = 0;
    for (u32 n = 0; n < slopeCount; n++) {
        const u32 one = order[n];
        const Box *box = &boxes[one];
        for (u32 m = n; m < slopeCount && boxes[order[m]].low[1] - box->high[1] < one_place; m++) {
            const u32 other = order[m];
            if (Apart(box, &boxes[other]))
                continue;
            near[nearCount][0] = (u16)one;
            near[nearCount++][1] = (u16)other;
            const u32 last = Last(one), too = Last(other);
            bool same[3][3];
            if (last != too && SharedCorners(&slopes[one], &slopes[other], same) >=
                                   (Dot(slopes[one].normal, slopes[other].normal) > 0.999f ? 1 : 2))
                slopes[SDL_min(last, too)].flight = SDL_max(last, too);
        }
    }
    for (u32 i = 0; i < slopeCount; i++)
        slopes[i].first = NONE;
    for (u32 i = slopeCount; i-- > 0;) {
        slopes[i].flight = slopes[slopes[i].flight].flight;
        u32 *first = &slopes[slopes[i].flight].first;
        slopes[i].next = *first;
        *first = i;
    }
}

// Finds the edges that two of a flight have. Some maps have a part of a flight twice, which is no neighbour of itself
static void ShareEdges(void) {
    for (u32 n = 0; n < nearCount; n++) {
        Slope *one = &slopes[near[n][0]], *other = &slopes[near[n][1]];
        bool same[3][3];
        if (one->flight != other->flight || one->stays || other->stays || SharedCorners(one, other, same) == 3)
            continue;
        for (int c = 0; c < 9; c++) {
            const int edge = c / 3, to = (edge + 1) % 3, with = c % 3, after = (with + 1) % 3;
            const bool shared = (same[edge][with] && same[to][after]) || (same[to][with] && same[edge][after]);
            one->shared[edge] |= shared;
            other->shared[with] |= shared;
        }
    }
}

// A picture's texels. Those of the last few are kept, and found again by all that they were read from
static const u32 *Texels(u32 texture, u32 palette) {
    static struct {
        u64 hash;
        u32 texels[MOST_TEXELS];
    } kept[8];
    static u32 oldest;
    const u64 hash = PcTextureDetail_Hash(texture, palette, PcGx.textures, PcGx.palettes);
    for (u32 i = 0; hash && i < SDL_arraysize(kept); i++)
        if (kept[i].hash == hash)
            return kept[i].texels;
    const u32 i = oldest++ % SDL_arraysize(kept);
    kept[i].hash = hash;
    PcTextureDetail_Read(texture, palette, PcGx.textures, PcGx.palettes, kept[i].texels);
    return kept[i].texels;
}

// The texel where a painted step's tread begins, on one slope of a flight
static float Begin(const Slope *slope) {
    const u32 word = slope->paint.texture;
    const int along = slope->along, width = 8 << (word >> 20 & 7), height = 8 << (word >> 23 & 7),
              way = slope->lines.rate < 0 ? -1 : 1, sizes[2] = { width, height };
    const u32 *texels = Texels(word, slope->paint.palette & 0xffff);
    const float length = fabsf(slope->lines.rate) * (slope->lines.top - slope->lines.foot);
    const int rows = SDL_min((int)(SDL_max(length, slope->lines.step) + 0.5f), PC_STAIRS_ROWS);
    const float from = floorf(slope->lines.zero - slope->lines.rate * slope->lines.top + 0.5f);
    // How light each row of the picture is, or column, whichever crosses the slope, in the middle of what the slope
    // shows
    const float a = slope->t[0].uv[!along], b = slope->t[1].uv[!along], c = slope->t[2].uv[!along];
    const float low = SDL_min(a, SDL_min(b, c)), wide = SDL_min(SDL_max(a, SDL_max(b, c)) - low, (float)sizes[!along]);
    const int first = (int)floorf(low + wide / 4), last = (int)ceilf(low + wide * 3 / 4);
    float bright[PC_STAIRS_ROWS] = { 0 };
    for (int row = 0; row < rows; row++)
        for (int i = first; i < SDL_max(last, first + 1); i++) {
            int at[2];
            at[along] = (int)from + (way > 0 ? row : -1 - row);
            at[!along] = i;
            for (int axis = 0; axis < 2; axis++) {
                const bool turned = (word >> (18 + axis) & 1) && at[axis] & sizes[axis];
                at[axis] &= sizes[axis] - 1;
                if (turned)
                    at[axis] = sizes[axis] - 1 - at[axis];
            }
            const u32 colour = texels[at[1] * width + at[0]];
            bright[row] += (float)(3 * (colour >> 3 & 31) + 6 * (colour >> 11 & 31) + (colour >> 19 & 31));
        }
    // A picture that does not repeat ends where the slope does
    const bool repeats = word >> (16 + along) & 1;
    const int most = repeats ? PC_STAIRS_ROWS : rows - (int)slope->lines.step;
    return from + (float)way * PcStairs_Begin(bright, rows, slope->lines.step, most);
}

static Point Between(const Point *a, const Point *b, float part) {
    Point p;
    for (int i = 0; i < 3; i++)
        p.at[i] = a->at[i] + (b->at[i] - a->at[i]) * part;
    for (int i = 0; i < 2; i++)
        p.uv[i] = a->uv[i] + (b->uv[i] - a->uv[i]) * part;
    for (int i = 0; i < 4; i++)
        p.color[i] = a->color[i] + (b->color[i] - a->color[i]) * part;
    return p;
}

// What of a polygon lies over a height, or under it: the polygon itself if all of it does, as most do
static const Point *Cut(const Point *shape, int *count, float height, bool over, Point *out) {
    float past[7];
    bool whole = true;
    for (int i = 0; i < *count; i++) {
        past[i] = (shape[i].at[1] - height) * (over ? 1 : -1);
        whole &= past[i] >= 0;
    }
    if (whole)
        return shape;
    int kept = 0;
    for (int i = 0; i < *count; i++) {
        const int next = i + 1 < *count ? i + 1 : 0;
        const float da = past[i], db = past[next];
        if (da >= 0)
            out[kept++] = shape[i];
        if ((da > 0 && db < 0) || (da < 0 && db > 0))
            out[kept++] = Between(&shape[i], &shape[next], da / (da - db));
    }
    *count = kept;
    return out;
}

// The steps lie under the slope, and so may the ground there; a wall beside the flight lies in the same place as its
// sides. So that none of that comes through, the steps are as deep as the slope is where they are seen, but for a
// little of their own depth, which keeps them in order.
static float Further(const Slope *slope, const float at[3]) {
    return 1 + (slope->away / Dot(slope->normal, at) - 1) * 0.9f;
}

static void Face(const Slope *slope, const Point *corners, int count, float light) {
    if (count < 3)
        return;
    // A fan of triangles. Each corner is written where it is the newest, then the first and the one before beside it
    PcGxVertex *fan = &PcGx.vertices[PcGx.vertex_count];
    for (int c = 0; c < count; c++) {
        PcGxVertex *v = &fan[c < 2 ? c : c * 3 - 4];
        *v = slope->paint;
        Project(corners[c].at, Further(slope, corners[c].at), v->clip);
        SDL_memcpy(v->uv, corners[c].uv, sizeof(v->uv));
        for (int channel = 0; channel < 4; channel++)
            v->color[channel] = corners[c].color[channel] * (channel < 3 ? light : 1);
        if (c > 2) {
            v[-2] = fan[0];
            v[-1] = v[-3];
        }
    }
    PcGx.vertex_count += 3 * ((u32)count - 2);
}

static Point Set(const Point *from, float height, int along, float texel) {
    Point p = *from;
    p.at[1] = height;
    p.uv[along] = texel;
    return p;
}

// The part of a tread between two heights of its slope. Its picture goes from texel to texel over that part.
static void Tread(const Slope *slope, const Point *part, int corners, const float heights[2], float low,
                  const float texels[2]) {
    Point over[6], under[7], tread[7];
    part = Cut(part, &corners, heights[1], true, over);
    part = Cut(part, &corners, heights[0], false, under);
    for (int c = 0; c < corners; c++)
        tread[c] =
            Set(&part[c], low, slope->along,
                texels[0] + (texels[1] - texels[0]) *
                                SDL_clamp((heights[0] - part[c].at[1]) / (heights[0] - heights[1]), 0.0f, 1.0f));
    Face(slope, tread, corners, 1);
}

// The first of a flight's steps that can reach as high as this. One too early does no harm
static u32 FirstStep(float top, float rise, float height) {
    return (u32)SDL_max((top - height) / rise - 1, 0.0f);
}

// The steps over one triangle of a flight between top and foot
static void Steps(const Slope *slope, float top, float foot, u32 count, float start) {
    const float rise = (top - foot) / (float)count, half = (slope->lines.rate < 0 ? -1 : 1) * slope->lines.step / 2;
    // The camera looks up a flight that comes down toward it, and sees its risers. Of one that goes another way it sees
    // little but the treads: those keep the whole painted step, or its lines would go with the risers.
    const float *n = slope->normal, flat = sqrtf(n[0] * n[0] + n[2] * n[2]);
    const bool facing = n[2] > 0.7f * flat;
    // Of one that goes away from the camera, the tread above hides this much of each: the lines are on the rest
    const float *up = view.axes[1], hidden = SDL_clamp(-n[2] / n[1] * up[1] / SDL_max(up[2], 0.01f), 0.0f, 0.9f);
    for (u32 step = FirstStep(top, rise, slope->lines.top); step < count; step++) {
        const float high = top - rise * (float)step, low = step + 1 < count ? high - rise : foot;
        if (high < slope->lines.foot)
            break;
        Point over[4], under[5];
        int corners = 3;
        const Point *part = Cut(slope->t, &corners, low, true, over);
        part = Cut(part, &corners, high, false, under);
        if (corners < 3)
            continue;
        const float begin = PcStairs_StepAt(&slope->lines, start, high);
        // The two ends of its back, where its riser stands: a tread lies at the foot of its part of the slope, so that
        // nothing of a step comes over the slope the walkers and their shadows keep to
        const Point *ends[2] = { NULL, NULL };
        for (int c = 0; c < corners; c++)
            if (part[c].at[1] > high - 0.01f)
                ends[ends[0] ? 1 : 0] = &part[c];
        // How far the camera, which is at 0, is in front of the riser. It sees little of the treads of a flight that
        // rises as steeply as it looks down: part of their light half then goes to the top of the risers, or they would
        // all be dark
        const float front = ends[0] ? -(n[0] * ends[0]->at[0] + n[2] * ends[0]->at[2]) / flat : 0;
        const float share = front > 0 ? SDL_max(-low * n[1], 0.0f) / (SDL_max(-low * n[1], 0.0f) + front * flat) : 1;
        const float light = facing ? half * SDL_min(share * 3, 1.0f) : half, tread_span = facing ? light : half * 2;
        const float seen = high - rise * hidden;
        if (hidden > 0)
            Tread(slope, part, corners, (float[2]){ high, seen }, low, (float[2]){ begin, begin });
        Tread(slope, part, corners, (float[2]){ seen, low }, low, (float[2]){ begin, begin + tread_span });
        // A riser that faces away is under the tread before it
        if (!ends[1] || front <= 0)
            continue;
        const float edge = low + rise * half / (half * 2 - light);
        if (light != half) {
            const Point top_part[4] = { Set(ends[0], high, slope->along, begin + light),
                                        Set(ends[1], high, slope->along, begin + light),
                                        Set(ends[1], edge, slope->along, begin + half),
                                        Set(ends[0], edge, slope->along, begin + half) };
            Face(slope, top_part, 4, 1);
        }
        const Point riser[4] = { Set(ends[0], edge, slope->along, begin + half),
                                 Set(ends[1], edge, slope->along, begin + half),
                                 Set(ends[1], low, slope->along, begin + half * 2),
                                 Set(ends[0], low, slope->along, begin + half * 2) };
        Face(slope, riser, 4, 0.78f);
    }
}

// Whether an edge lies where one piece of the map meets the next, which are 512 wide: the flight goes on there.
// Pokéstar Studios' carpet goes half a tile further before the next piece takes over
static bool Seam(const float a[3], const float b[3]) {
    for (int i = 0; i < 2; i++) {
        const float at = Dot(a, view.across[i]) - view.origin[i], to = Dot(b, view.across[i]) - view.origin[i];
        const float seam = roundf(at / 512) * 512;
        const float past = at - seam;
        if (fabsf(at - to) < 0.5f && (fabsf(past) < 0.5f || fabsf(past - 8) < 0.5f))
            return true;
    }
    return false;
}

// Closes a flight along an edge that no other triangle of it has: what lies between the slope, which a wall beside it
// may end at, and the steps. Under those it stays as the game has it, which may be open.
static void Side(const Slope *slope, int edge, float top, float foot, u32 count, float begin) {
    const float rise = (top - foot) / (float)count;
    const Point *a = &slope->t[edge], *b = &slope->t[(edge + 1) % 3], *c = &slope->t[(edge + 2) % 3];
    const float span = b->at[1] - a->at[1];
    if (fabsf(span) < 0.1f)
        return;
    const float highest = SDL_max(a->at[1], b->at[1]), lowest = SDL_min(a->at[1], b->at[1]);
    for (u32 step = FirstStep(top, rise, highest); step < count; step++) {
        const float high = top - rise * (float)step, low = high - rise;
        if (high < lowest)
            break;
        const float from = SDL_clamp((high - a->at[1]) / span, 0.0f, 1.0f),
                    to = SDL_clamp((low - a->at[1]) / span, 0.0f, 1.0f);
        if (fabsf(to - from) < 1e-3f)
            continue;
        Point face[3] = { Between(a, b, from), Between(a, b, to), Between(a, b, from) };
        face[2].at[1] = SDL_max(low, foot);
        for (int i = 0; i < 3; i++) {
            face[i].uv[!slope->along] = (a->uv[!slope->along] + b->uv[!slope->along] + c->uv[!slope->along]) / 3;
            face[i].uv[slope->along] = begin + (slope->lines.rate < 0 ? -1 : 1) * slope->lines.step * 0.8f;
        }
        Face(slope, face, 3, 0.78f);
    }
}

// The largest part of a flight, which says how high the steps are
static const Slope *Largest(u32 flight) {
    const Slope *main = NULL;
    float largest = 0;
    for (u32 i = slopes[flight].first; i != NONE; i = slopes[i].next) {
        const Slope *slope = &slopes[i];
        const float size = slope->wide * (slope->lines.top - slope->lines.foot);
        if (!slope->stays && size > largest) {
            largest = size;
            main = slope;
        }
    }
    return main;
}

// How many painted steps go to a unit of height
static float Rate(const Slope *slope) {
    return fabsf(slope->lines.rate) / slope->lines.step;
}

// A part of a flight with next to nothing painted across it stays
static void LeaveBare(u32 flight) {
    const Slope *main = Largest(flight);
    for (u32 i = slopes[flight].first; main && i != NONE; i = slopes[i].next)
        slopes[i].stays |= Rate(&slopes[i]) * 1.5f < Rate(main);
}

static void Stand(u32 flight) {
    const Slope *main = Largest(flight);
    // One as narrow as this is a rail beside the steps
    if (!main || main->wide < 3)
        return;
    const u32 first = slopes[flight].first;
    const float rate = Rate(main);
    float top = -1e30f, foot = 1e30f, needed = 0;
    for (u32 i = first; i != NONE; i = slopes[i].next) {
        const Slope *slope = &slopes[i];
        if (slope->stays)
            continue;
        // Seen along the slope or from under it, the game's slope does: there is no telling a step's depth
        for (int c = 0; c < 3; c++)
            if (Dot(slope->normal, slope->t[c].at) > -0.12f * sqrtf(Dot(slope->t[c].at, slope->t[c].at)))
                return;
        top = SDL_max(top, slope->lines.top);
        foot = SDL_min(foot, slope->lines.foot);
        // Of one triangle a step is at most fourteen: seven of tread, four of riser and three of sides
        needed += ((slope->lines.top - slope->lines.foot) * rate + 2) * 42;
    }
    const u32 count = (u32)SDL_min((top - foot) * rate + 0.5f, (float)(MOST_STEPS + 1));
    if (!count || count > MOST_STEPS || (float)PcGx.vertex_count + needed > PC_GX_SCENE_VERTICES)
        return;
    const float start = Begin(main);
    for (u32 i = first; i != NONE; i = slopes[i].next) {
        Slope *slope = &slopes[i];
        if (slope->stays)
            continue;
        // A part may have the picture the other way up
        const float begin = (slope->lines.rate < 0) == (main->lines.rate < 0) ? start : Begin(slope);
        Steps(slope, top, foot, count, begin);
        for (int edge = 0; edge < 3; edge++)
            if (!slope->shared[edge] && !Seam(slope->t[edge].at, slope->t[(edge + 1) % 3].at))
                Side(slope, edge, top, foot, count, begin);
        slope->stood = true;
    }
}

void PcFieldStairs_Give(u32 first, const float projection[4][4], const float world[4][3]) {
    const float *up = world[1];
    const bool wide = PcGx.wide_scene || PcGx.edge_extend;
    SDL_memcpy(view.projection, projection, sizeof(view.projection));
    view.scale[0] = wide ? PcGx.projection_scale_x : 1;
    view.scale[1] = wide ? PcGx.projection_scale_y : 1;
    view.shift = wide ? PcGx.projection_shift_y : 0;
    // Level across the camera's view, up, and level toward it
    float *x = view.axes[0], *y = view.axes[1], *z = view.axes[2];
    SDL_memcpy(y, up, sizeof(view.axes[1]));
    for (int i = 0; i < 3; i++)
        x[i] = (i == 0) - up[0] * up[i];
    const float length = sqrtf(Dot(x, x));
    const u32 count = noteCount, end = PcGx.vertex_count;
    noteCount = 0;
    // Only a perspective view can be undone here
    if (!count || length < 1e-3f || !projection[2][3])
        return;
    for (int i = 0; i < 3; i++)
        x[i] /= length;
    z[0] = x[1] * y[2] - x[2] * y[1];
    z[1] = x[2] * y[0] - x[0] * y[2];
    z[2] = x[0] * y[1] - x[1] * y[0];
    for (int i = 0; i < 2; i++) {
        for (int axis = 0; axis < 3; axis++)
            view.across[i][axis] = Dot(world[i * 2], view.axes[axis]);
        view.origin[i] = Dot(world[i * 2], world[3]);
    }
    slopeCount = 0;
    // Triangles come in runs of one texture
    u32 texture = ~0u, note = count;
    for (u32 i = first; i + 2 < end; i += 3) {
        if ((PcGx.vertices[i].texture & TEXTURE_BITS) != texture) {
            texture = PcGx.vertices[i].texture & TEXTURE_BITS;
            for (note = 0; note < count && notes[note].texture != texture;)
                note++;
        }
        if (note == count)
            continue;
        // With more than there is room for, a flight could be half read: the model stays as it is
        if (slopeCount == MOST_SLOPES)
            return;
        if (Read(i, notes[note].steps, &slopes[slopeCount], &boxes[slopeCount]))
            slopeCount++;
    }
    Join();
    for (u32 i = 0; i < slopeCount; i++)
        if (slopes[i].flight == i)
            LeaveBare(i);
    ShareEdges();
    for (u32 i = 0; i < slopeCount; i++)
        if (slopes[i].flight == i)
            Stand(i);
    // The game's triangles go where steps stand
    u32 kept = 0, from = 0;
    for (u32 i = 0; i <= slopeCount; i++) {
        if (i < slopeCount && !slopes[i].stood)
            continue;
        const u32 to = i < slopeCount ? slopes[i].vertex : PcGx.vertex_count;
        if (kept != from)
            SDL_memmove(&PcGx.vertices[kept], &PcGx.vertices[from], (to - from) * sizeof(PcGx.vertices[0]));
        kept += to - from;
        from = to + 3;
    }
    PcGx.vertex_count = kept;
}

u32 PcFieldStairs_Begin(void) {
    if (noteCount)
        NNS_G3dGeFlushBuffer();
    return PcGx.vertex_count;
}

void PcFieldStairs_End(u32 first) {
    if (!noteCount)
        return;
    NNS_G3dGeFlushBuffer();
    float projection[4][4], world[4][3];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            projection[i][j] = (float)NNS_G3dGlb.projMtx.m[i][j] / FX32_ONE;
    for (int row = 0; row < 4; row++)
        for (int i = 0; i < 3; i++)
            world[row][i] = (float)NNS_G3dGlb.cameraMtx.m[row][i] / FX32_ONE;
    PcFieldStairs_Give(first, projection, world);
}
