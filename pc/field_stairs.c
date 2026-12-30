#include "field_stairs.h"
#include "gx_backend.h"
#include "nnsys/g3d.h"
#include "stair_pictures.h"
#include "texture_detail.h"
#include <SDL3/SDL.h>
#include <math.h>

enum {
    TEXTURE_BITS = 0x3ff0ffff,
    NOTES = 16,
    MOST_TEXELS = 128 * 128,
    MOST_SLOPES = 512,
    MOST_STEPS = 128,
    PLANS = 64
};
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

// A triangle of a flight's slope. What is under "each frame" follows the camera; the rest is found once
typedef struct {
    PcStairs_Paint lines;
    // How wide it is along a step
    float wide;
    // Which of u and v goes down the slope
    int along;
    // Its first vertex, counted from the model's
    u32 vertex, flight;
    // The first of the flight with its number, and the next of its own flight, or NONE
    u32 first, next;
    // Whether it stays as it is
    bool stays;
    // Which of its edges another triangle of the flight has too, or the map's next piece goes on from
    bool shared[3];
    // The flight's head, its foot, how high its steps are and the texel where they begin. All heights are from the
    // triangle's first corner
    float top, foot, rise, begin;
    // Each frame
    Point t[3];
    PcGxVertex paint;
    float normal[3];
    // How far off its plane is
    float away;
    // Whether steps have taken its place
    bool stood;
} Slope;
// The part of a step over one of those triangles
typedef struct {
    u32 slope;
    float high, low, begin;
    // Its corners, by how much each has of the triangle's three, and which two its riser stands at, if it has one
    float of[5][3];
    int corners, back[2];
    bool riser;
} Step;
// All that is known of a model's flights. It holds for as long as the model's triangles stand where they stood with the
// same pictures on them, so that nothing about a flight is settled anew as the camera moves
typedef struct {
    // How many vertices the model has, where in the world its first slope is, and its flights' pictures
    u32 vertices, slopeCount, stepCount, used;
    float place[3];
    u64 pictures;
    Slope *slopes;
    Step *steps;
} Plan;
static Plan plans[PLANS];
static u32 uses;

// The slopes of the model being looked at, and what is found out on the way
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
static Step *steps;
static u32 stepCount, stepRoom;

static struct {
    float projection[4][4], axes[3][3], scale[2], shift;
    // The world's x and z in that space, and how far along them its origin is
    float across[2][3], origin[2], height;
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
    const float(*p)[4] = view.projection;
    float at[3];
    at[2] = (clip[3] - p[3][3]) / p[2][3];
    at[0] = (clip[0] / view.scale[0] - at[2] * p[2][0] - p[3][0]) / p[0][0];
    at[1] = ((clip[1] - clip[3] * view.shift) / view.scale[1] - at[2] * p[2][1] - p[3][1]) / p[1][1];
    for (int i = 0; i < 3; i++)
        level[i] = Dot(at, view.axes[i]);
}

// Where a corner is drawn, and as deep as if it were so many times as far off
static void Project(const float level[3], float further, float clip[restrict 4]) {
    const float(*p)[4] = view.projection;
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

// Where a triangle is as the camera sees it now. False if it has no area
static bool See(Slope *slope, const PcGxVertex *v) {
    for (int c = 0; c < 3; c++) {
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
    slope->away = Dot(n, slope->t[0].at);
    slope->paint = *v;
    // Its steps are seen from either side
    slope->paint.polygon |= 192;
    slope->stood = false;
    return true;
}

// Whether a triangle is part of a slope with steps painted on it
static bool Read(const PcGxVertex *v, float steps, Slope *slope, Box *box) {
    if (!See(slope, v))
        return false;
    const float *n = slope->normal;
    if (n[1] < 0.3f || n[1] > 0.97f)
        return false;
    float a[3], b[3];
    for (int i = 0; i < 3; i++) {
        a[i] = slope->t[1].at[i] - slope->t[0].at[i];
        b[i] = slope->t[2].at[i] - slope->t[0].at[i];
    }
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
    slope->along =
        fabsf(change[0][1]) * (fabsf(change[1][0]) + still) >= fabsf(change[0][0]) * (fabsf(change[1][1]) + still);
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
    SDL_zeroa(slope->shared);
    slope->rise = 0;
    // The painted steps lie across the slope
    slope->stays = fabsf(change[1][slope->along]) > 0.25f * fabsf(slope->lines.rate) * sqrtf(flat) / n[1];
    return true;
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
        tread[c] = Set(&part[c], low, slope->along,
                       texels[0] + (texels[1] - texels[0]) *
                                       SDL_clamp((heights[0] - part[c].at[1]) / (heights[0] - heights[1]), 0.0f, 1.0f));
    Face(slope, tread, corners, 1);
}

static Point Mix(const Slope *slope, const float of[3]) {
    Point p;
    SDL_zero(p);
    for (int c = 0; c < 3; c++) {
        for (int i = 0; i < 3; i++)
            p.at[i] += slope->t[c].at[i] * of[c];
        for (int i = 0; i < 2; i++)
            p.uv[i] += slope->t[c].uv[i] * of[c];
        for (int i = 0; i < 4; i++)
            p.color[i] += slope->t[c].color[i] * of[c];
    }
    return p;
}

static void DrawStep(const Slope *slope, const Step *step) {
    const float half = (slope->lines.rate < 0 ? -1 : 1) * slope->lines.step / 2, begin = step->begin;
    const float high = slope->t[0].at[1] + step->high, low = slope->t[0].at[1] + step->low, rise = high - low;
    // The camera looks up a flight that comes down toward it, and sees its risers. Of one that goes another way it sees
    // little but the treads: those keep the whole painted step, or its lines would go with the risers.
    const float *n = slope->normal, flat = sqrtf(n[0] * n[0] + n[2] * n[2]);
    const bool facing = n[2] > 0.7f * flat;
    Point part[5];
    for (int c = 0; c < step->corners; c++)
        part[c] = Mix(slope, step->of[c]);
    const Point *ends[2] = { &part[step->back[0]], &part[step->back[1]] };
    // How far the camera, which is at 0, is in front of the riser. It sees little of the treads of a flight that rises
    // as steeply as it looks down: part of their light half then goes to the top of the risers, or they would all be
    // dark
    const float front = step->riser ? -(n[0] * ends[0]->at[0] + n[2] * ends[0]->at[2]) / flat : 0;
    const float share = front > 0 ? SDL_max(-low * n[1], 0.0f) / (SDL_max(-low * n[1], 0.0f) + front * flat) : 1;
    const float light = facing ? half * SDL_min(share * 3, 1.0f) : half, span = facing ? light : half * 2;
    // Of a flight that goes away from the camera, what is over a tread hides it down to this height of the slope: the
    // lines are on the rest. The part hidden is left out, or it would be drawn over the floor at the flight's head
    const float level = slope->away / n[1], hidden = level - (level - high) * low / high + rise * 0.02f;
    Tread(slope, part, step->corners, (float[2]){ SDL_clamp(hidden, low, high), low }, low,
          (float[2]){ begin, begin + span });
    // A riser that faces away is under the tread before it
    if (!step->riser || front <= 0)
        return;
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

// Finds the parts of a flight's steps over one of its triangles
static bool FindSteps(u32 number, float top, float foot, u32 count, float start) {
    const Slope *slope = &slopes[number];
    const float rise = (top - foot) / (float)count, from = slope->t[0].at[1];
    // In place of its colours each corner has how much of each it is, which goes with it as the triangle is cut
    Point whole[3];
    for (int c = 0; c < 3; c++) {
        whole[c] = slope->t[c];
        for (int i = 0; i < 3; i++)
            whole[c].color[i] = i == c;
    }
    for (u32 i = (u32)SDL_max((top - slope->lines.top) / rise - 1, 0.0f); i < count; i++) {
        const float high = top - rise * (float)i, low = i + 1 < count ? high - rise : foot;
        if (high < slope->lines.foot)
            break;
        Point over[4], under[5];
        int corners = 3;
        const Point *part = Cut(whole, &corners, low, true, over);
        part = Cut(part, &corners, high, false, under);
        if (corners < 3)
            continue;
        if (stepCount == stepRoom) {
            const u32 room = stepRoom ? stepRoom * 2 : 256;
            Step *more = SDL_realloc(steps, room * sizeof(*steps));
            if (!more)
                return false;
            steps = more;
            stepRoom = room;
        }
        Step *step = &steps[stepCount++];
        *step = (Step){ .slope = number,
                        .high = high - from,
                        .low = low - from,
                        .begin = PcStairs_StepAt(&slope->lines, start, high),
                        .corners = corners };
        // The two ends of its back, where its riser stands: a tread lies at the foot of its part of the slope, so that
        // nothing of a step comes over the slope the walkers and their shadows keep to
        int ends = 0;
        for (int c = 0; c < corners; c++) {
            SDL_memcpy(step->of[c], part[c].color, sizeof(step->of[c]));
            if (part[c].at[1] > high - 0.01f && ends < 2)
                step->back[ends++] = c;
        }
        step->riser = ends == 2;
    }
    return true;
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

// Closes a flight along an edge that no other triangle of it has, from the slope, which a wall beside it may end at,
// down past all that shows of the steps. Under that it stays as the game has it, which may be open.
static void DrawSide(const Slope *slope, int edge) {
    const Point *a = &slope->t[edge], *b = &slope->t[(edge + 1) % 3], *c = &slope->t[(edge + 2) % 3];
    const float span = b->at[1] - a->at[1];
    if (fabsf(span) < 0.1f)
        return;
    // The floor at the flight's head hides what is as far as that under the slope, down to this height of it
    const float level = slope->away / slope->normal[1], top = slope->t[0].at[1] + slope->top;
    const float hidden = top + (level - top) * slope->rise / level;
    Point face[4] = { *a, *b, *b, *a };
    for (int i = 0; i < 4; i++) {
        if (i > 1) {
            if (face[i].at[1] > hidden)
                face[i] = Between(a, b, SDL_clamp((hidden - a->at[1]) / span, 0.0f, 1.0f));
            face[i].at[1] -= slope->rise;
        }
        face[i].uv[!slope->along] = (a->uv[!slope->along] + b->uv[!slope->along] + c->uv[!slope->along]) / 3;
        face[i].uv[slope->along] = slope->begin + (slope->lines.rate < 0 ? -1 : 1) * slope->lines.step * 0.8f;
    }
    Point over[5];
    int corners = 4;
    const Point *shape = Cut(face, &corners, slope->t[0].at[1] + slope->foot, true, over);
    Face(slope, shape, corners, 0.78f);
}

// How large a part of its flight one is
static float Size(const Slope *slope) {
    return slope->wide * (slope->lines.top - slope->lines.foot);
}

// The largest part of a flight, which says where its steps begin
static const Slope *Largest(u32 flight) {
    const Slope *main = NULL;
    float largest = 0;
    for (u32 i = slopes[flight].first; i != NONE; i = slopes[i].next) {
        const Slope *slope = &slopes[i];
        const float size = Size(slope);
        // Of two as large the first, whatever the camera's place does to the last digits
        if (!slope->stays && size > largest * 1.01f) {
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

// Settles how many steps a flight has and where each is. A flight that is to stay has none
static bool PlanFlight(u32 flight) {
    const Slope *main = Largest(flight);
    // One as narrow as this is a rail beside the steps, and one with less than a step has a texel or two of the
    // picture. A flight may be cut into pieces as low as that
    if (!main || main->wide < 3 || (main->lines.top - main->lines.foot) * Rate(main) <= 0.75f)
        return true;
    const u32 first = slopes[flight].first;
    float top = -1e30f, foot = 1e30f, painted = 0, size = 0;
    for (u32 i = first; i != NONE; i = slopes[i].next) {
        const Slope *slope = &slopes[i];
        if (slope->stays)
            continue;
        top = SDL_max(top, slope->lines.top);
        foot = SDL_min(foot, slope->lines.foot);
        painted += Size(slope) * Rate(slope);
        size += Size(slope);
    }
    // Of all its parts together: they may differ a little, and flights side by side should have as many steps. Many a
    // flight has half a step over, which always counts for none
    const u32 count = (u32)SDL_min((top - foot) * painted / size + 0.47f, (float)(MOST_STEPS + 1));
    if (!count || count > MOST_STEPS)
        return true;
    const float start = Begin(main);
    for (u32 i = first; i != NONE; i = slopes[i].next) {
        Slope *slope = &slopes[i];
        if (slope->stays)
            continue;
        // A part may have the picture the other way up
        slope->begin = (slope->lines.rate < 0) == (main->lines.rate < 0) ? start : Begin(slope);
        slope->rise = (top - foot) / (float)count;
        slope->top = top - slope->t[0].at[1];
        slope->foot = foot - slope->t[0].at[1];
        for (int edge = 0; edge < 3; edge++)
            slope->shared[edge] |= Seam(slope->t[edge].at, slope->t[(edge + 1) % 3].at);
        if (!FindSteps(i, top, foot, count, slope->begin))
            return false;
    }
    return true;
}

static void PlaceInWorld(const Slope *slope, float place[3]) {
    for (int i = 0; i < 2; i++)
        place[i * 2] = Dot(slope->t[0].at, view.across[i]) - view.origin[i];
    place[1] = slope->t[0].at[1] - view.height;
}

// A number for the pictures of a model's slopes
static u64 Pictures(const Slope *all, u32 count, const PcGxVertex *model) {
    u64 number = 1;
    u32 texture = 0, palette = 0;
    for (u32 i = 0; i < count; i++) {
        const PcGxVertex *v = &model[all[i].vertex];
        if (i && v->texture == texture && v->palette == palette)
            continue;
        texture = v->texture;
        palette = v->palette;
        number = number * 31 + PcTextureDetail_Hash(texture, palette & 0xffff, PcGx.textures, PcGx.palettes);
    }
    return number;
}

// Whether a plan is of this model, and brings its slopes to where they are now
static bool Fits(Plan *plan, const PcGxVertex *model, u32 vertices) {
    if (!plan->used || plan->vertices != vertices)
        return false;
    for (u32 i = 0; i < plan->slopeCount; i++) {
        Slope *slope = &plan->slopes[i];
        const PcGxVertex *v = &model[slope->vertex];
        if (v->texture != slope->paint.texture)
            return false;
        for (int c = 0; c < 3; c++)
            if (v[c].uv[0] != slope->t[c].uv[0] || v[c].uv[1] != slope->t[c].uv[1])
                return false;
    }
    float place[3];
    if (plan->slopeCount) {
        Slope now = plan->slopes[0];
        if (!See(&now, &model[now.vertex]))
            return false;
        PlaceInWorld(&now, place);
        for (int i = 0; i < 3; i++)
            if (fabsf(place[i] - plan->place[i]) > 1)
                return false;
    }
    if (Pictures(plan->slopes, plan->slopeCount, model) != plan->pictures)
        return false;
    for (u32 i = 0; i < plan->slopeCount; i++)
        See(&plan->slopes[i], &model[plan->slopes[i].vertex]);
    return true;
}

static Plan *MakePlan(const PcGxVertex *model, u32 vertices, u32 noted) {
    slopeCount = stepCount = 0;
    // Triangles come in runs of one texture
    u32 texture = ~0u, note = noted;
    for (u32 i = 0; i + 2 < vertices; i += 3) {
        if ((model[i].texture & TEXTURE_BITS) != texture) {
            texture = model[i].texture & TEXTURE_BITS;
            for (note = 0; note < noted && notes[note].texture != texture;)
                note++;
        }
        if (note == noted)
            continue;
        // With more than there is room for, a flight could be half read: the model stays as it is
        if (slopeCount == MOST_SLOPES) {
            slopeCount = 0;
            break;
        }
        slopes[slopeCount].vertex = i;
        if (Read(&model[i], notes[note].steps, &slopes[slopeCount], &boxes[slopeCount]))
            slopeCount++;
    }
    // Nothing to keep: a model whose slopes have no steps is looked through again, which is quick
    if (!slopeCount)
        return NULL;
    Join();
    for (u32 i = 0; i < slopeCount; i++)
        if (slopes[i].flight == i)
            LeaveBare(i);
    ShareEdges();
    for (u32 i = 0; i < slopeCount; i++)
        if (slopes[i].flight == i && !PlanFlight(i))
            return NULL;
    Plan *plan = &plans[0];
    for (u32 i = 1; i < PLANS; i++)
        if (plans[i].used < plan->used)
            plan = &plans[i];
    plan->used = 0;
    Slope *kept = SDL_realloc(plan->slopes, slopeCount * sizeof(*kept));
    if (!kept)
        return NULL;
    plan->slopes = kept;
    Step *parts = SDL_realloc(plan->steps, SDL_max(stepCount, 1) * sizeof(*parts));
    if (!parts)
        return NULL;
    plan->steps = parts;
    SDL_memcpy(kept, slopes, slopeCount * sizeof(*kept));
    if (stepCount)
        SDL_memcpy(parts, steps, stepCount * sizeof(*parts));
    plan->vertices = vertices;
    plan->slopeCount = slopeCount;
    plan->stepCount = stepCount;
    plan->pictures = Pictures(kept, slopeCount, model);
    PlaceInWorld(&kept[0], plan->place);
    return plan;
}

// Whether a flight's steps can be drawn from here. Seen along the slope or from under it, the game's slope is: there is
// no telling a step's depth
static bool Seen(const Plan *plan, const PcGxVertex *model, u32 flight) {
    for (u32 i = plan->slopes[flight].first; i != NONE; i = plan->slopes[i].next) {
        const Slope *slope = &plan->slopes[i];
        for (int c = 0; c < 3 && !slope->stays; c++)
            if (model[slope->vertex + (u32)c].clip[3] <= 0 ||
                Dot(slope->normal, slope->t[c].at) > -0.12f * sqrtf(Dot(slope->t[c].at, slope->t[c].at)))
                return false;
    }
    return true;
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
    view.height = Dot(world[1], world[3]);
    const PcGxVertex *model = &PcGx.vertices[first];
    Plan *plan = NULL;
    for (u32 i = 0; i < PLANS && !plan; i++)
        if (Fits(&plans[i], model, end - first))
            plan = &plans[i];
    if (!plan && !(plan = MakePlan(model, end - first, count)))
        return;
    plan->used = ++uses;
    // A step has at most five triangles of tread over one of the slope's and four of riser, and each of its sides two
    if (PcGx.vertex_count + (plan->stepCount * 9 + plan->slopeCount * 6) * 3 > PC_GX_SCENE_VERTICES)
        return;
    for (u32 i = 0; i < plan->slopeCount; i++) {
        if (plan->slopes[i].flight != i || !Seen(plan, model, i))
            continue;
        for (u32 of = plan->slopes[i].first; of != NONE; of = plan->slopes[of].next)
            plan->slopes[of].stood = !plan->slopes[of].stays && plan->slopes[of].rise > 0;
    }
    for (u32 i = 0; i < plan->stepCount; i++)
        if (plan->slopes[plan->steps[i].slope].stood)
            DrawStep(&plan->slopes[plan->steps[i].slope], &plan->steps[i]);
    for (u32 i = 0; i < plan->slopeCount; i++)
        for (int edge = 0; edge < 3; edge++)
            if (plan->slopes[i].stood && !plan->slopes[i].shared[edge])
                DrawSide(&plan->slopes[i], edge);
    // The game's triangles go where steps stand
    u32 kept = 0, from = 0;
    for (u32 i = 0; i <= plan->slopeCount; i++) {
        if (i < plan->slopeCount && !plan->slopes[i].stood)
            continue;
        const u32 to = i < plan->slopeCount ? first + plan->slopes[i].vertex : PcGx.vertex_count;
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
