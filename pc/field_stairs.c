#include "field_stairs.h"
#include "gx_backend.h"
#include "nnsys/g3d.h"
#include "stair_pictures.h"
#include "texture_detail.h"
#include <SDL3/SDL.h>

enum { TEXTURE_BITS = 0x3ff0ffff, NOTES = 16, MOST_TEXELS = 128 * 128, MOST_SLOPES = 512, MOST_STEPS = 128 };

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
    u32 vertex, flight;
    // Whether it stays as it is
    bool stays;
} Slope;
static Slope slopes[MOST_SLOPES];
static u32 slopeCount;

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
static void Project(const float level[3], float further, float clip[4]) {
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
static bool Read(u32 vertex, float steps, Slope *slope) {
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
    const float length = SDL_sqrtf(Dot(n, n));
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
    const float level[2] = { -n[2] / SDL_sqrtf(flat), n[0] / SDL_sqrtf(flat) }, area = a[0] * b[2] - a[2] * b[0];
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
    slope->along = SDL_fabsf(change[0][1]) * (SDL_fabsf(change[1][0]) + still) >=
                   SDL_fabsf(change[0][0]) * (SDL_fabsf(change[1][1]) + still);
    slope->lines.rate = change[0][slope->along];
    slope->lines.step = (float)(8 << (v->texture >> (slope->along ? 23 : 20) & 7)) / steps;
    float ends[3];
    for (int c = 0; c < 3; c++)
        ends[c] = slope->t[c].at[0] * level[0] + slope->t[c].at[2] * level[1];
    slope->wide = SDL_max(ends[0], SDL_max(ends[1], ends[2])) - SDL_min(ends[0], SDL_min(ends[1], ends[2]));
    slope->lines.zero = v[0].uv[slope->along] + slope->lines.rate * slope->t[0].at[1];
    slope->lines.top = SDL_max(slope->t[0].at[1], SDL_max(slope->t[1].at[1], slope->t[2].at[1]));
    slope->lines.foot = SDL_min(slope->t[0].at[1], SDL_min(slope->t[1].at[1], slope->t[2].at[1]));
    slope->paint = *v;
    slope->vertex = vertex;
    // The painted steps lie across the slope
    slope->stays = SDL_fabsf(change[1][slope->along]) > 0.25f * SDL_fabsf(slope->lines.rate) * SDL_sqrtf(flat) / n[1];
    // A rail beside the steps has a texel or two of the picture
    return (slope->lines.top - slope->lines.foot) * SDL_fabsf(slope->lines.rate) > slope->lines.step * 0.75f;
}

static bool SameCorner(const float a[3], const float b[3]) {
    return SDL_fabsf(a[0] - b[0]) < 0.3f && SDL_fabsf(a[1] - b[1]) < 0.3f && SDL_fabsf(a[2] - b[2]) < 0.3f;
}

static int SharedCorners(const Slope *one, const Slope *other) {
    int shared = 0;
    for (int c = 0; c < 9; c++)
        shared += SameCorner(one->t[c / 3].at, other->t[c % 3].at);
    return shared;
}

// Slopes in one plane that share a corner are one flight. So are two that share an edge, where the flight winds or
// turns round a corner.
static void Join(void) {
    for (u32 i = 0; i < slopeCount; i++) {
        Slope *own = &slopes[i];
        own->flight = i;
        for (u32 before = 0; before < i; before++) {
            const Slope *other = &slopes[before];
            const int shared = SharedCorners(own, other);
            const u32 from = other->flight;
            const bool joined = shared >= (Dot(own->normal, other->normal) > 0.999f ? 1 : 2);
            for (u32 member = 0; joined && from != own->flight && member <= i; member++)
                if (slopes[member].flight == from)
                    slopes[member].flight = own->flight;
        }
    }
}

// The texel where a painted step's tread begins, on one slope of a flight
static float Begin(const Slope *slope) {
    static u32 texels[MOST_TEXELS];
    enum { ROWS = 128 };
    const u32 word = slope->paint.texture;
    const int along = slope->along, width = 8 << (word >> 20 & 7), height = 8 << (word >> 23 & 7),
              way = slope->lines.rate < 0 ? -1 : 1, sizes[2] = { width, height };
    PcTextureDetail_Read(word, slope->paint.palette & 0xffff, PcGx.textures, PcGx.palettes, texels);
    const float length = SDL_fabsf(slope->lines.rate) * (slope->lines.top - slope->lines.foot);
    const int rows = SDL_min((int)(SDL_max(length, slope->lines.step) + 0.5f), ROWS);
    const float from = SDL_floorf(slope->lines.zero - slope->lines.rate * slope->lines.top + 0.5f);
    // How light each row of the picture is, or column, whichever crosses the slope, in the middle of what the slope
    // shows
    const float a = slope->t[0].uv[!along], b = slope->t[1].uv[!along], c = slope->t[2].uv[!along];
    const float low = SDL_min(a, SDL_min(b, c)), wide = SDL_min(SDL_max(a, SDL_max(b, c)) - low, (float)sizes[!along]);
    const int first = (int)SDL_floorf(low + wide / 4), last = (int)SDL_ceilf(low + wide * 3 / 4);
    float bright[ROWS] = { 0 };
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
    return from +
           (float)way * PcStairs_Begin(bright, rows, slope->lines.step, repeats ? ROWS : rows - (int)slope->lines.step);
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

// What of a polygon lies over a height, or under it
static int Cut(const Point *shape, int count, float height, bool over, Point *out) {
    int kept = 0;
    for (int i = 0; i < count; i++) {
        const Point *a = &shape[i], *b = &shape[(i + 1) % count];
        const float da = (a->at[1] - height) * (over ? 1 : -1), db = (b->at[1] - height) * (over ? 1 : -1);
        if (da >= 0)
            out[kept++] = *a;
        if ((da > 0 && db < 0) || (da < 0 && db > 0))
            out[kept++] = Between(a, b, da / (da - db));
    }
    return kept;
}

// The steps lie under the slope, and so may the ground there; a wall beside the flight lies in the same place as its
// sides. So that none of that comes through, the steps are as deep as the slope is where they are seen, but for a
// little of their own depth, which keeps them in order.
static float Further(const Slope *slope, const float at[3]) {
    return 1 + (Dot(slope->normal, slope->t[0].at) / Dot(slope->normal, at) - 1) * 0.9f;
}

static void Face(const Slope *slope, const Point *corners, int count, float light) {
    for (int i = 2; i < count; i++) {
        const Point *of[3] = { &corners[0], &corners[i - 1], &corners[i] };
        for (int c = 0; c < 3; c++) {
            PcGxVertex v = slope->paint;
            Project(of[c]->at, Further(slope, of[c]->at), v.clip);
            SDL_memcpy(v.uv, of[c]->uv, sizeof(v.uv));
            for (int channel = 0; channel < 4; channel++)
                v.color[channel] = of[c]->color[channel] * (channel < 3 ? light : 1);
            // Seen from either side
            v.polygon |= 192;
            PcGx.vertices[PcGx.vertex_count++] = v;
        }
    }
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
    Point over[6], tread[7];
    corners = Cut(part, corners, heights[1], true, over);
    corners = Cut(over, corners, heights[0], false, tread);
    for (int c = 0; c < corners; c++)
        tread[c] =
            Set(&tread[c], low, slope->along,
                texels[0] + (texels[1] - texels[0]) *
                                SDL_clamp((heights[0] - tread[c].at[1]) / (heights[0] - heights[1]), 0.0f, 1.0f));
    Face(slope, tread, corners, 1);
}

// The steps over one triangle of a flight between top and foot
static void Steps(const Slope *slope, float top, float foot, u32 count, float start) {
    const float rise = (top - foot) / (float)count, half = (slope->lines.rate < 0 ? -1 : 1) * slope->lines.step / 2;
    // The camera looks up a flight that comes down toward it, and sees its risers. Of one that goes another way it sees
    // little but the treads: those keep the whole painted step, or its lines would go with the risers.
    const float *n = slope->normal, flat = SDL_sqrtf(n[0] * n[0] + n[2] * n[2]);
    const bool facing = n[2] > 0.7f * flat;
    // Of one that goes away from the camera, the tread above hides this much of each: the lines are on the rest
    const float *up = view.axes[1], hidden = SDL_clamp(-n[2] / n[1] * up[1] / SDL_max(up[2], 0.01f), 0.0f, 0.9f);
    for (u32 step = 0; step < count; step++) {
        const float high = top - rise * (float)step, low = step + 1 < count ? high - rise : foot;
        Point over[4], part[5];
        const int left = Cut(slope->t, 3, low, true, over), corners = Cut(over, left, high, false, part);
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
        const float seam = SDL_roundf(at / 512) * 512;
        const float past = at - seam;
        if (SDL_fabsf(at - to) < 0.5f && (SDL_fabsf(past) < 0.5f || SDL_fabsf(past - 8) < 0.5f))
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
    if (SDL_fabsf(span) < 0.1f)
        return;
    for (u32 step = 0; step < count; step++) {
        const float high = top - rise * (float)step, low = high - rise;
        const float from = SDL_clamp((high - a->at[1]) / span, 0.0f, 1.0f),
                    to = SDL_clamp((low - a->at[1]) / span, 0.0f, 1.0f);
        if (SDL_fabsf(to - from) < 1e-3f)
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

// Whether another triangle of the flight has an edge too. Some maps have a part of a flight twice, which is no
// neighbour of itself
static bool SharedEdge(const Slope *slope, int edge) {
    const float *from = slope->t[edge].at, *to = slope->t[(edge + 1) % 3].at;
    for (u32 i = 0; i < slopeCount; i++) {
        if (slopes[i].flight != slope->flight || slopes[i].stays || SharedCorners(slope, &slopes[i]) == 3)
            continue;
        for (int with = 0; with < 3; with++) {
            const float *a = slopes[i].t[with].at, *b = slopes[i].t[(with + 1) % 3].at;
            if ((SameCorner(a, from) && SameCorner(b, to)) || (SameCorner(a, to) && SameCorner(b, from)))
                return true;
        }
    }
    return false;
}

static void Stand(u32 flight) {
    // The largest part says how high the steps are
    const Slope *main = NULL;
    float largest = 0, rate = 0;
    for (u32 i = 0; i < slopeCount; i++) {
        const Slope *slope = &slopes[i];
        const float size = slope->wide * (slope->lines.top - slope->lines.foot);
        if (slope->flight == flight && !slope->stays && size > largest) {
            largest = size;
            main = slope;
            rate = SDL_fabsf(slope->lines.rate) / slope->lines.step;
        }
    }
    // One as narrow as this is a rail beside the steps
    if (!main || main->wide < 3)
        return;
    float top = -1e30f, foot = 1e30f, needed = 0;
    for (u32 i = 0; i < slopeCount; i++) {
        Slope *slope = &slopes[i];
        if (slope->flight != flight)
            continue;
        // So is a part with next to nothing painted across it
        slope->stays |= SDL_fabsf(slope->lines.rate) / slope->lines.step * 1.5f < rate;
        if (slope->stays)
            continue;
        // Seen along the slope or from under it, the game's slope does: there is no telling a step's depth
        for (int c = 0; c < 3; c++)
            if (Dot(slope->normal, slope->t[c].at) > -0.12f * SDL_sqrtf(Dot(slope->t[c].at, slope->t[c].at)))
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
    for (u32 i = 0; i < slopeCount; i++) {
        const Slope *slope = &slopes[i];
        if (slope->flight != flight || slope->stays)
            continue;
        // A part may have the picture the other way up
        const float begin = (slope->lines.rate < 0) == (main->lines.rate < 0) ? start : Begin(slope);
        Steps(slope, top, foot, count, begin);
        for (int edge = 0; edge < 3; edge++)
            if (!SharedEdge(slope, edge) && !Seam(slope->t[edge].at, slope->t[(edge + 1) % 3].at))
                Side(slope, edge, top, foot, count, begin);
        // The game's triangle goes
        for (int c = 0; c < 3; c++)
            PcGx.vertices[slope->vertex + c].polygon = ~0u;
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
    const float length = SDL_sqrtf(Dot(x, x));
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
    for (u32 i = first; i + 2 < end; i += 3)
        for (u32 n = 0; n < count; n++)
            if (notes[n].texture == (PcGx.vertices[i].texture & TEXTURE_BITS)) {
                // With more than there is room for, a flight could be half read: the model stays as it is
                if (slopeCount == MOST_SLOPES)
                    return;
                if (Read(i, notes[n].steps, &slopes[slopeCount]))
                    slopeCount++;
                break;
            }
    Join();
    for (u32 i = 0; i < slopeCount; i++)
        if (slopes[i].flight == i)
            Stand(i);
    u32 kept = first;
    for (u32 i = first; i < PcGx.vertex_count; i++)
        if (PcGx.vertices[i].polygon != ~0u)
            PcGx.vertices[kept++] = PcGx.vertices[i];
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
