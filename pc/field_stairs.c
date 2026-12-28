#include "field_stairs.h"
#include "gx_backend.h"
#include "nnsys/g3d.h"
#include "texture_detail.h"
#include <SDL3/SDL.h>

enum { TEXTURE_BITS = 0x3ff0ffff, NOTES = 16, MOST_TEXELS = 128 * 128, MOST_SLOPES = 512, MOST_STEPS = 64 };

// The pictures of steps, by the name each has in the game's files, and how many steps one shows. The same list as the
// battle's (battle_world/stairs.c).
static const struct {
    const char *name;
    u32 steps;
} kinds[] = {
    { "kaidan01a", 1 },     { "d0kaidan_01", 1 },   { "17kaidan00", 1 },    { "in77_kaidan", 1 },
    { "in66_kaidan01", 1 }, { "in65_kaidan01", 1 }, { "in81_kaidan", 1 },   { "in85_kaidan", 1 },
    { "c13kaidan", 1 },     { "c8k_dan01w", 1 },    { "d6kaidan_001", 1 },  { "out07_kaidan", 1 },
    { "h1_kaidan", 1 },     { "t02kaidan", 1 },     { "in39_kaidan2", 1 },  { "in6_kaidan", 1 },
    { "c4g_kaidan1", 1 },   { "in20_kaidan", 1 },   { "in20_kaidan02", 1 }, { "out57_kaidan", 1 },
    { "in80_kaidan", 1 },   { "out36_kaidan", 1 },  { "out18_dan01", 1 },   { "out69_kaidan", 1 },
    { "in40_kaidan01", 1 }, { "in30_dan01", 2 },    { "gs_slope_b", 2 },    { "c15_kaidan02", 2 },
    { "kaidan", 2 },        { "in33w_stair1", 2 },  { "step", 2 },          { "in45_step", 2 },
    { "c12_step", 2 },      { "in48_step", 2 },     { "in02_step", 2 },     { "in76_step", 2 },
    { "out34_step", 2 },    { "cafe_step01", 2 },   { "step01", 2 },        { "step02", 2 },
    { "step03", 2 },        { "out56_step", 2 },    { "tg_stair", 2 },      { "in14_slope_a", 3 },
    { "bs_slope_b", 3 },    { "bs_slope_a", 3 },    { "maq_slope_a", 3 },   { "o23_slope_a", 3 },
    { "out32_u_kaida", 4 }, { "h04_stair", 4 },     { "slope2", 4 },        { "slope3", 4 },
    { "in65_stair", 4 },    { "in81_stair", 4 },
};

static struct {
    u32 texture, steps;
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
    // How many texels go by for each unit of height, down the slope, in which of u and v, and the texels of one step
    float texels, step;
    int along;
    u32 vertex, flight;
    // Whether its flight is no plain one
    bool odd;
} Slope;
static Slope slopes[MOST_SLOPES];
static u32 slopeCount;

static struct {
    float projection[4][4], axes[3][3], scale[2], shift;
} view;

void PcFieldStairs_NoteTexture(const char name[16], u32 texture) {
    if (PcGx.eye_capture || noteCount == NOTES || !(texture >> 26 & 7))
        return;
    for (u32 i = 0; i < SDL_arraysize(kinds); i++)
        if (!SDL_strncmp(name, kinds[i].name, 16)) {
            const char *value = SDL_getenv("POKEBW2_FIELD_STAIRS");
            if ((value && !SDL_atoi(value)) || (64 << (texture >> 20 & 7) << (texture >> 23 & 7)) > MOST_TEXELS)
                return;
            notes[noteCount].texture = texture & TEXTURE_BITS;
            notes[noteCount++].steps = kinds[i].steps;
            return;
        }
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

static void Project(const float level[3], float clip[4]) {
    float at[3];
    for (int i = 0; i < 3; i++)
        at[i] = level[0] * view.axes[0][i] + level[1] * view.axes[1][i] + level[2] * view.axes[2][i];
    for (int j = 0; j < 4; j++)
        clip[j] = at[0] * view.projection[0][j] + at[1] * view.projection[1][j] + at[2] * view.projection[2][j] +
                  view.projection[3][j];
    clip[0] *= view.scale[0];
    clip[1] = clip[1] * view.scale[1] + clip[3] * view.shift;
}

// Whether a triangle is part of a slope with steps painted on it
static bool Read(u32 vertex, u32 steps, Slope *slope) {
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
    slope->along = SDL_fabsf(change[0][1]) >= SDL_fabsf(change[0][0]);
    slope->texels = change[0][slope->along];
    slope->step = (float)(8 << (v->texture >> (slope->along ? 23 : 20) & 7)) / (float)steps;
    slope->paint = *v;
    slope->vertex = vertex;
    // The painted steps lie across the slope
    slope->odd = SDL_fabsf(change[1][slope->along]) > 0.25f * SDL_fabsf(slope->texels) * SDL_sqrtf(flat) / n[1];
    // A rail beside the steps has a texel or two of the picture
    float high = 0;
    for (int c = 0; c < 3; c++)
        high = SDL_max(high, SDL_fabsf(slope->t[c].at[1] - slope->t[(c + 1) % 3].at[1]));
    return high * SDL_fabsf(slope->texels) > slope->step * 0.75f;
}

static bool SameCorner(const float a[3], const float b[3]) {
    return SDL_fabsf(a[0] - b[0]) < 0.3f && SDL_fabsf(a[1] - b[1]) < 0.3f && SDL_fabsf(a[2] - b[2]) < 0.3f;
}

// Slopes in one plane that share a corner are one flight. One that shares an edge with a slope in another plane winds,
// or folds, and so does all of its flight.
static void Join(void) {
    for (u32 i = 0; i < slopeCount; i++) {
        Slope *own = &slopes[i];
        own->flight = i;
        for (u32 before = 0; before < i; before++) {
            Slope *other = &slopes[before];
            int shared = 0;
            for (int c = 0; c < 3; c++)
                shared += SameCorner(own->t[c].at, other->t[0].at) || SameCorner(own->t[c].at, other->t[1].at) ||
                          SameCorner(own->t[c].at, other->t[2].at);
            if (Dot(own->normal, other->normal) <= 0.999f) {
                if (shared > 1)
                    own->odd = other->odd = true;
                continue;
            }
            const u32 from = other->flight;
            for (u32 member = 0; shared && from != own->flight && member <= i; member++)
                if (slopes[member].flight == from)
                    slopes[member].flight = own->flight;
        }
    }
    for (u32 i = 0; i < slopeCount; i++)
        for (u32 j = 0; j < slopeCount && slopes[i].odd; j++)
            if (slopes[j].flight == slopes[i].flight)
                slopes[j].odd = true;
}

// The texel where a painted step's tread begins, going down the slope: the lighter half of a step is its tread
static float Begin(const Slope *slope) {
    static u32 texels[MOST_TEXELS];
    const u32 word = slope->paint.texture;
    const int width = 8 << (word >> 20 & 7), height = 8 << (word >> 23 & 7), step = (int)slope->step,
              way = slope->texels < 0 ? -1 : 1;
    // A picture that does not repeat has one place for its first step
    if (!(word >> (16 + slope->along) & 1))
        return way > 0 ? 0 : (float)step;
    PcTextureDetail_Read(word, slope->paint.palette & 0xffff, PcGx.textures, PcGx.palettes, texels);
    const int size = slope->along ? height : width, other = slope->along ? width : height;
    // How light each row of the picture is, or column, whichever crosses the slope
    float bright[128] = { 0 };
    for (int at = 0; at < size && at < 128; at++)
        for (int i = other / 4; i < other * 3 / 4; i++) {
            const u32 colour = texels[slope->along ? at * width + i : i * width + at];
            bright[at] += (float)(3 * (colour >> 3 & 31) + 6 * (colour >> 11 & 31) + (colour >> 19 & 31));
        }
    float best = -1e30f;
    int found = 0;
    for (int first = 0; first < step; first++) {
        float sum = 0;
        for (int i = 0; i < step; i++)
            sum += (i < step / 2 ? 1 : -1) * bright[(way > 0 ? first + i : first - 1 - i + size) % size % 128];
        if (sum > best + 0.5f) {
            best = sum;
            found = first;
        }
    }
    return (float)found;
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

static void Face(const Slope *slope, const Point *corners, int count, float light) {
    for (int i = 2; i < count; i++) {
        const Point *of[3] = { &corners[0], &corners[i - 1], &corners[i] };
        for (int c = 0; c < 3; c++) {
            PcGxVertex v = slope->paint;
            Project(of[c]->at, v.clip);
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

// The steps over one triangle of a flight between top and foot
static void Steps(const Slope *slope, float top, float foot, u32 count, float begin) {
    const float rise = (top - foot) / (float)count, half = (slope->texels < 0 ? -1 : 1) * slope->step / 2;
    // The camera looks up a flight that comes down toward it, and sees its risers. Of one that goes another way it sees
    // little but the treads: those keep the whole painted step, or its lines would go with the risers.
    const float *n = slope->normal, tread_span = n[2] > 0.7f * SDL_sqrtf(n[0] * n[0] + n[2] * n[2]) ? half : half * 2;
    for (u32 step = 0; step < count; step++) {
        const float high = top - rise * (float)step, low = step + 1 < count ? high - rise : foot;
        Point over[4], part[5], tread[5];
        const int left = Cut(slope->t, 3, low, true, over), corners = Cut(over, left, high, false, part);
        if (corners < 3)
            continue;
        // The two ends of its back, where its riser stands: a tread lies at the foot of its part of the slope, so that
        // nothing of a step comes over the slope the walkers and their shadows keep to
        const Point *ends[2] = { NULL, NULL };
        for (int c = 0; c < corners; c++) {
            tread[c] = Set(&part[c], low, slope->along,
                           begin + tread_span * SDL_clamp((high - part[c].at[1]) / rise, 0.0f, 1.0f));
            if (part[c].at[1] > high - 0.01f)
                ends[ends[0] ? 1 : 0] = &part[c];
        }
        Face(slope, tread, corners, 1);
        if (!ends[1])
            continue;
        const Point riser[4] = { Set(ends[0], high, slope->along, begin + half),
                                 Set(ends[1], high, slope->along, begin + half),
                                 Set(ends[1], low, slope->along, begin + half * 2),
                                 Set(ends[0], low, slope->along, begin + half * 2) };
        Face(slope, riser, 4, 0.78f);
    }
}

// Closes a flight along an edge that no other triangle of it has: from the treads down to its foot
static void Side(const Slope *slope, int edge, float top, float foot, u32 count, float begin) {
    // A little inside, for a wall the flight may have there already
    const float within = 0.15f, rise = (top - foot) / (float)count;
    const Point *a = &slope->t[edge], *b = &slope->t[(edge + 1) % 3], *c = &slope->t[(edge + 2) % 3];
    float out[3] = { b->at[2] - a->at[2], 0, a->at[0] - b->at[0] };
    const float length = SDL_sqrtf(Dot(out, out)), span = b->at[1] - a->at[1];
    if (length < 0.01f || SDL_fabsf(span) < 0.1f)
        return;
    const float facing = out[0] * (c->at[0] - a->at[0]) + out[2] * (c->at[2] - a->at[2]);
    for (int i = 0; i < 3; i++)
        out[i] /= facing > 0 ? -length : length;
    const float texel = begin + (slope->texels < 0 ? -1 : 1) * slope->step * 0.8f;
    for (u32 step = 0; step < count; step++) {
        const float high = top - rise * (float)step;
        const float from = SDL_clamp((high - a->at[1]) / span, 0.0f, 1.0f),
                    to = SDL_clamp((high - rise - a->at[1]) / span, 0.0f, 1.0f);
        if (SDL_fabsf(to - from) < 1e-3f)
            continue;
        Point face[4];
        for (int i = 0; i < 4; i++) {
            face[i] = Between(a, b, i == 1 || i == 2 ? to : from);
            face[i].at[0] -= out[0] * within;
            face[i].at[1] = i < 2 ? high : foot;
            face[i].at[2] -= out[2] * within;
            face[i].uv[!slope->along] = (a->uv[!slope->along] + b->uv[!slope->along] + c->uv[!slope->along]) / 3;
            face[i].uv[slope->along] = texel;
        }
        Face(slope, face, 4, 0.78f);
    }
}

static bool SharedEdge(const Slope *slope, int edge) {
    const float *from = slope->t[edge].at, *to = slope->t[(edge + 1) % 3].at;
    for (u32 i = 0; i < slopeCount; i++)
        for (int with = 0; with < 3 && &slopes[i] != slope && slopes[i].flight == slope->flight; with++) {
            const float *a = slopes[i].t[with].at, *b = slopes[i].t[(with + 1) % 3].at;
            if ((SameCorner(a, from) && SameCorner(b, to)) || (SameCorner(a, to) && SameCorner(b, from)))
                return true;
        }
    return false;
}

static void Stand(u32 flight) {
    float top = -1e30f, foot = 1e30f, texels = 0;
    u32 members = 0;
    for (u32 i = 0; i < slopeCount; i++) {
        const Slope *slope = &slopes[i];
        if (slope->flight != flight || slope->odd)
            continue;
        members++;
        texels = SDL_max(texels, SDL_fabsf(slope->texels) / slope->step);
        for (int c = 0; c < 3; c++) {
            top = SDL_max(top, slope->t[c].at[1]);
            foot = SDL_min(foot, slope->t[c].at[1]);
        }
    }
    if (!members)
        return;
    const u32 count = (u32)SDL_min((top - foot) * texels + 0.5f, (float)(MOST_STEPS + 1));
    // A step of one triangle is at most eleven: three of tread, two of riser and six of sides
    if (!count || count > MOST_STEPS || PcGx.vertex_count + members * count * 33 > PC_GX_SCENE_VERTICES)
        return;
    const float begin = Begin(&slopes[flight]);
    for (u32 i = 0; i < slopeCount; i++) {
        Slope *slope = &slopes[i];
        if (slope->flight != flight)
            continue;
        Steps(slope, top, foot, count, begin);
        for (int edge = 0; edge < 3; edge++)
            if (!SharedEdge(slope, edge))
                Side(slope, edge, top, foot, count, begin);
        // The game's triangle goes
        for (int c = 0; c < 3; c++)
            PcGx.vertices[slope->vertex + c].polygon = ~0u;
    }
}

void PcFieldStairs_Give(u32 first, const float projection[4][4], const float up[3]) {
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
    float projection[4][4], up[3];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            projection[i][j] = (float)NNS_G3dGlb.projMtx.m[i][j] / FX32_ONE;
    for (int i = 0; i < 3; i++)
        up[i] = (float)NNS_G3dGlb.cameraMtx.m[1][i] / FX32_ONE;
    PcFieldStairs_Give(first, projection, up);
}
