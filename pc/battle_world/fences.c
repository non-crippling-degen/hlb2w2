// Fences as models of their kind (see shapes.h). The fence's own picture says where its posts and rails stand, how high they
// are and what colours they have; the style says what they are made as: boards, logs, rods or laths. They are painted with
// small pictures made of the fence's colours, a texel of which is as large as the picture's own are along most fences.
#include "shapes.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdlib.h>

typedef enum {
    PICKETS,
    PLANKS,
    LOGS,
    BALUSTERS,
    STUBS,
    BARS,
    SCROLLS,
    ORNATE,
    LATTICE,
    FRAME,
    TUBES,
} Build;
typedef enum { WOOD, METAL, STONE } Material;
typedef struct {
    const char *name;
    Build build;
    Material material;
    // How deep the thickest of its parts is, in the row's amounts (repairs.tsv), and whether that is the top rail and
    // not the posts, as the field has it (fence_depth.c). 0 where its parts are measured off one another
    float thick;
    bool heavyTop;
} Style;
static const Style styles[] = {
    { "pickets", PICKETS, WOOD, 1.2f, false },
    { "planks", PLANKS, WOOD, 2.65f, false },
    { "logs", LOGS, WOOD, 0, false },
    { "balusters", BALUSTERS, METAL, 1, true },
    { "balustrade", BALUSTERS, STONE, 1, true },
    { "stubs", STUBS, METAL, 1, false },
    { "bars", BARS, METAL, 1, true },
    { "scrolls", SCROLLS, METAL, 1, true },
    { "ornate", ORNATE, METAL, 1.44f, false },
    { "lattice", LATTICE, WOOD, 1.6f, false },
    { "frame", FRAME, METAL, 1.8f, true },
    { "tubes", TUBES, METAL, 0, false },
};

// The picture its parts are painted with: strips, each with its grain along the columns. A post's is upright on it, from its
// foot on. Over a rail's front there is a strip for each rail.
enum { WIDE = 128, HIGH = 64, STRIP = 20 };
enum { POST, TOP, FILL, RAIL, RAILS = 5, STRIPS = RAIL + RAILS };
enum { POSTS = 8, PERIOD = 128, COLOURS = 256 };
// How many laths of a lattice begin in each panel, one way
enum { LATHS = 2 };
typedef PcBwFenceStrip Strip;
SDL_COMPILE_TIME_ASSERT(strips, STRIPS == PC_BW_FENCE_STRIPS);

typedef struct {
    float from, to;
    // How high it is drawn without a gap in all of its columns, and in the highest of them
    int whole, peak;
    // Which of its sides the highest is at: -1, 0 or 1
    int side;
} Upright;

typedef struct {
    PcBwPanel panel;
    const Style *style;
    PcBwFence *fence;
    PcGxVertex paint;
    int period, foot, top;
    // Rows that are drawn from end to end, or for tubes from post to post, and what stands under or between them
    int rails[RAILS][2];
    u32 railCount;
    Upright posts[POSTS];
    u32 postCount;
    // Whether the first rail lies on the ground, with the posts on it
    bool plinth;
    // Map units to a texel of the paint
    float unit;
    // How deep the posts, the top rail and everything else are: the thickest, six tenths of it and three tenths of it,
    // so that each part is seen to be its own
    float postDeep, railDeep, restDeep;
    Strip strips[STRIPS];
    // How far over the picture its top is drawn from above
    float above;
    // The rows of that drawing, as places in the picture
    int over[STRIP][2];
    int overCount;
    // Map space: the foot of column 0, and one unit along, up and across. level goes along without the slope
    float origin[3], along[3], across[3], level[3];
    // Whether a post of the picture's has been made at each end, and how far short of a free end the rails stay, inside it
    bool stood[2];
    float tuck;
    bool okay;
} Model;

static float High(const Model *m, float row) {
    return (row - m->foot) * m->panel.tall;
}

// ---- Reading

static void Place(const PcBwPanel *p, float column, float row, float at[3]) {
    const float place[2] = { column, p->turned ? -row : row };
    PcBwCard_At(&p->card, place[!p->up], place[p->up], at);
}

static bool Whole(const Model *m, int row) {
    if (m->style->build == TUBES)
        return PcBwPanel_Solid(&m->panel, m->period / 2, row);
    for (int column = 0; column < m->period; column++)
        if (!PcBwPanel_Solid(&m->panel, column, row))
            return false;
    return true;
}

static int Rise(const Model *m, int column, int from) {
    while (from < m->panel.high && PcBwPanel_Solid(&m->panel, column, from))
        from++;
    return from;
}

static void ReadPosts(Model *m) {
    // From the ground, or from what lies on it, to the next rail
    const u32 next = m->plinth ? 1 : 0;
    const int from = m->plinth ? m->rails[0][1] : m->foot, to = next < m->railCount ? m->rails[next][0] : m->foot + (m->top - m->foot) * 3 / 4;
    int gap = 0;
    while (gap < m->period && Rise(m, gap, from) >= to)
        gap++;
    if (to <= from || gap == m->period)
        return;
    for (int column = gap + 1; column < gap + m->period && m->postCount < POSTS; column++) {
        if (Rise(m, column, from) < to)
            continue;
        Upright *post = &m->posts[m->postCount++];
        *post = (Upright){ .from = (float)column, .whole = m->top, .peak = from };
        float peaks = 0, sum = 0;
        for (; Rise(m, column, from) >= to; column++) {
            const int rise = Rise(m, column, from);
            post->whole = SDL_min(post->whole, rise);
            if (rise > post->peak) {
                post->peak = rise;
                peaks = sum = 0;
            }
            if (rise == post->peak) {
                peaks++;
                sum += column + 0.5f;
            }
        }
        post->to = (float)column;
        const float off = sum / peaks - (post->from + post->to) / 2;
        post->side = fabsf(off) < 1.1f ? 0 : off < 0 ? -1 : 1;
    }
}

static float Length(const float way[3]) {
    return sqrtf(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
}

// The drawing of the fence's top from above: the texels across the fence that are drawn
static void ReadTop(Model *m) {
    const PcBwCard *over = m->fence->over;
    if (!over)
        return;
    const PcBwPanel *p = &m->panel;
    const float *ways[2] = { over->across, over->down };
    float dots[2];
    for (int i = 0; i < 2; i++)
        dots[i] = fabsf(ways[i][0] * m->across[0] + ways[i][2] * m->across[2]) / fmaxf(Length(ways[i]), 1e-6f);
    const int side = dots[0] > dots[1] ? 0 : 1, first = (int)floorf(over->from[side] + 0.5f), last = (int)floorf(over->to[side] + 0.5f);
    int middle[2];
    middle[!side] = (int)floorf((over->from[!side] + over->to[!side]) / 2);
    for (middle[side] = first; middle[side] < last && m->overCount < STRIP; middle[side]++)
        if (PcBwTexels_Alpha(p->snapshot, p->paint->texture, middle[0], middle[1]) >= 128)
            SDL_memcpy(m->over[m->overCount++], middle, sizeof(middle));
    m->above = SDL_clamp(m->fence->above, 0.0f, 3.0f);
}

static bool Read(Model *m, PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwCard *card) {
    PcBwPanel *p = &m->panel;
    if (!PcBwPanel_Read(p, snapshot, paint, card))
        return false;
    m->period = p->up ? PcBwTexels_Width(paint->texture) : PcBwTexels_Height(paint->texture);
    m->period = SDL_min(m->period, PERIOD);
    int columns[2], rows[2];
    if (PcBwPanel_OnePost(p, &columns[0], &columns[1], &rows[0], &rows[1])) {
        m->foot = rows[0];
        m->top = rows[1];
        m->posts[m->postCount++] = (Upright){ (float)columns[0], (float)columns[1], m->top, m->top, 0 };
    } else {
        m->foot = p->high;
        m->top = p->low;
        for (int row = p->low; row < p->high; row++) {
            bool any = false;
            for (int column = 0; column < m->period && !any; column++)
                any = PcBwPanel_Solid(p, column, row);
            if (!any)
                continue;
            m->foot = SDL_min(m->foot, row);
            m->top = row + 1;
            if (!Whole(m, row))
                continue;
            if (m->railCount && m->rails[m->railCount - 1][1] == row)
                m->rails[m->railCount - 1][1]++;
            else if (m->railCount < RAILS)
                SDL_memcpy(m->rails[m->railCount++], (int[2]){ row, row + 1 }, sizeof(m->rails[0]));
        }
        m->plinth = m->railCount && m->rails[0][0] == m->foot;
        if (m->style->build != TUBES && m->style->build != PLANKS)
            ReadPosts(m);
        if (!m->railCount && (!m->postCount || m->style->build != STUBS))
            return false;
    }

    float next[3];
    Place(p, 0, (float)m->foot, m->origin);
    Place(p, 1, (float)m->foot, next);
    for (int i = 0; i < 3; i++) {
        m->along[i] = (next[i] - m->origin[i]) / p->wide;
        m->across[i] = p->across[i];
    }
    const float run = hypotf(m->along[0], m->along[2]);
    m->level[0] = m->along[0] / fmaxf(run, 1e-3f);
    m->level[2] = m->along[2] / fmaxf(run, 1e-3f);
    // The tops of two that cross are not in one plane
    if (fabsf(m->along[2]) > fabsf(m->along[0]))
        m->origin[1] -= 0.04f;
    // What stands does so in the ground
    if (m->postCount)
        m->origin[1] -= (m->foot - p->low) * p->tall;
    ReadTop(m);
    m->unit = High(m, (float)m->top) > 24 ? 0.75f : 0.5f;
    return true;
}

// ---- Paint

// The colours of the picture, by how light they are
typedef struct {
    // 0 to 31 each
    int rgb[COLOURS][3], light[COLOURS];
    bool used[COLOURS];
    // Those the picture uses, in the palette's order
    int list[COLOURS], count;
    int palest, darkest;
} Colours;

static void ReadColours(const Model *m, Colours *c) {
    const PcBwPanel *p = &m->panel;
    const u32 texture = p->paint->texture & ~0xf0000u, bytes = (p->paint->palette & 0xffff) * (PcBwTexels_Bits(texture) == 2 ? 8 : 16);
    SDL_zerop(c);
    for (int y = 0; y < PcBwTexels_Height(texture); y++)
        for (int x = 0; x < PcBwTexels_Width(texture); x++)
            if (PcBwTexels_Alpha(p->snapshot, texture, x, y) >= 128)
                c->used[PcBwTexels_Colour(p->snapshot, texture, x, y) & (COLOURS - 1)] = true;
    c->palest = c->darkest = -1;
    for (int i = 0; i < COLOURS; i++) {
        const u8 *entry = p->snapshot->palettes + (bytes + i * 2) % PC_GX_PLTT_BYTES;
        for (int channel = 0; channel < 3; channel++)
            c->rgb[i][channel] = (entry[0] | entry[1] << 8) >> channel * 5 & 31;
        if (c->used[i])
            c->list[c->count++] = i;
        c->light[i] = 3 * c->rgb[i][0] + 6 * c->rgb[i][1] + c->rgb[i][2];
        if (c->used[i] && (c->palest < 0 || c->light[i] > c->light[c->palest]))
            c->palest = i;
        if (c->used[i] && (c->darkest < 0 || c->light[i] < c->light[c->darkest]))
            c->darkest = i;
    }
}

// The picture's nearest colour that is darker (-1) or lighter (1), or the same one where it has none like it
static int Shade(const Colours *c, int colour, int way) {
    int best = colour, least = 110;
    for (int at = 0; at < c->count; at++) {
        const int i = c->list[at], step = (c->light[i] - c->light[colour]) * way;
        if (step < 9)
            continue;
        int apart = step;
        for (int channel = 0; channel < 3; channel++)
            apart += 5 * abs(c->rgb[i][channel] - c->rgb[colour][channel] - way * step / 10);
        if (apart < least) {
            least = apart;
            best = i;
        }
    }
    return best;
}

// Whether a column of the picture is a post's, in any of its repeats
static bool OnPost(const Model *m, int column) {
    for (u32 i = 0; i < m->postCount; i++)
        for (int turn = -1; turn <= 1; turn++)
            if (column + 0.5f > m->posts[i].from + turn * m->period && column + 0.5f < m->posts[i].to + turn * m->period)
                return true;
    return false;
}

// What most of a row's drawn texels are between two columns, but for those of posts if asked; -1 where nothing is
static int Common(const Model *m, int row, int from, int to, bool posts) {
    int counts[COLOURS] = { 0 }, best = -1;
    for (int column = from; column < to; column++) {
        if (!PcBwPanel_Solid(&m->panel, column, row) || (!posts && OnPost(m, column)))
            continue;
        const int colour = (int)PcBwPanel_Colour(&m->panel, column, row) & (COLOURS - 1);
        if (best < 0 || ++counts[colour] > counts[best])
            best = colour;
    }
    return best;
}

static float Noise(int a, int b, u32 purpose) {
    return PcBwShape_Chance((float)a, (float)b, purpose + 40);
}

// How a texel strays from its place across the grain, and from its colour
static int Grain(const Model *m, const Colours *c, int colour, int u, int v, u32 purpose) {
    // Streaks and knots in wood, a few pits in stone; metal is even
    if (m->style->material == WOOD) {
        const int run = 7 + (int)(Noise(v, 0, purpose) * 9);
        const float chance = Noise((u + v * 5) / run, v, purpose + 1);
        return chance < 0.16f ? Shade(c, colour, -1) : chance > 0.92f ? Shade(c, colour, 1) : colour;
    }
    if (m->style->material == STONE) {
        const float chance = Noise(u / 2, v, purpose + 2);
        return chance < 0.035f ? Shade(c, colour, -1) : chance > 0.98f ? Shade(c, colour, 1) : colour;
    }
    return colour;
}

static int PostTexel(const Model *m, const Colours *c, int u, int v, int rows) {
    const Upright *post = &m->posts[0];
    const PcBwPanel *p = &m->panel;
    float row = m->foot + (u + 0.5f) * m->unit / p->tall;
    // The bands of the picture's own shading meet in steps, not in lines across
    if (m->style->material == WOOD)
        row += (Noise(v, u / 9, 5) - 0.5f) * 1.6f;
    int at = SDL_clamp((int)floorf(row), m->foot, post->peak - 1);
    // Not the rails before it
    for (u32 i = 0; i < m->railCount; i++)
        if (at >= m->rails[i][0] && at < m->rails[i][1] && m->rails[i][0] > m->foot)
            at = post->peak > m->rails[i][1] && at * 2 >= m->rails[i][0] + m->rails[i][1] ? m->rails[i][1] : m->rails[i][0] - 1;
    int column = (int)floorf(post->from + (v + 0.5f) / rows * (post->to - post->from)), middle = (int)floorf((post->from + post->to) / 2);
    if (post->side && !PcBwPanel_Solid(p, middle, at))
        middle = (int)(post->side < 0 ? post->from : post->to - 1);
    if (!PcBwPanel_Solid(p, column, at))
        column = middle;
    return Grain(m, c, (int)PcBwPanel_Colour(p, column, at) & (COLOURS - 1), u, v, 0);
}

// What is between the posts: its lighter colour over its darker one, each with an edge
static void FillColours(const Model *m, const Colours *c, int fill[2]) {
    int counts[COLOURS] = { 0 }, first = -1, second = -1;
    for (int row = m->foot; row < m->top; row++) {
        bool rail = false;
        for (u32 i = 0; i < m->railCount; i++)
            rail |= row >= m->rails[i][0] && row < m->rails[i][1];
        for (int column = 0; column < m->period && !rail; column++)
            if (!OnPost(m, column) && PcBwPanel_Solid(&m->panel, column, row))
                counts[PcBwPanel_Colour(&m->panel, column, row) & (COLOURS - 1)]++;
    }
    for (int i = 0; i < COLOURS; i++) {
        if (counts[i] && (first < 0 || counts[i] > counts[first])) {
            second = first;
            first = i;
        } else if (counts[i] && (second < 0 || counts[i] > counts[second])) {
            second = i;
        }
    }
    if (first < 0)
        first = Common(m, m->railCount ? m->rails[m->railCount - 1][0] : m->foot, 0, m->period, true);
    if (second < 0)
        second = Shade(c, first, -1);
    const bool lit = c->light[first] > c->light[second];
    fill[0] = lit ? first : second;
    fill[1] = lit ? second : first;
}

// The colour a row of a strip has before its grain. A post's follows from the column too (PostTexel)
static int RowColour(const Model *m, const Colours *c, int strip, int v, const int fill[2]) {
    const PcBwPanel *p = &m->panel;
    const int rows = m->strips[strip].rows;
    if (strip == POST)
        return m->postCount ? 0 : Common(m, m->rails[0][0], 0, m->period, true);
    if (strip == FILL)
        return fill[v >= rows / 2];
    if (strip == TOP && m->overCount) {
        const int *over = m->over[SDL_min(v * m->overCount / rows, m->overCount - 1)];
        return (int)PcBwTexels_Colour(p->snapshot, p->paint->texture, over[0], over[1]) & (COLOURS - 1);
    }
    if (strip == TOP) {
        const int colour = Common(m, (m->railCount ? m->rails[m->railCount - 1][1] : m->top) - 1, 0, m->period, true);
        return colour < 0 ? c->palest : colour;
    }
    const int *rail = m->rails[strip - RAIL];
    const int colour = Common(m, SDL_min(rail[0] + (int)((v + 0.5f) * m->unit / p->tall), rail[1] - 1), 0, m->period, false);
    return colour < 0 ? Common(m, rail[0], 0, m->period, true) : colour;
}

// Whether one of the nails that hold a rail is there: two in each picket
static bool IsNail(const Model *m, int u, int v, int rows) {
    if (m->style->build != PICKETS || (v != rows / 2 - 2 && v != rows / 2 + 1))
        return false;
    for (u32 i = 0; i < m->postCount; i++)
        if (u % m->period == (int)((m->posts[i].from + m->posts[i].to) / 2 * WIDE / (m->period * SDL_max(WIDE / m->period / 1, 1))) % m->period)
            return true;
    return false;
}

static int Texel(const Model *m, const Colours *c, int strip, int colour, int u, int v) {
    const int rows = m->strips[strip].rows;
    if (strip == POST)
        return m->postCount ? PostTexel(m, c, u, v, rows) : colour;
    if (strip == FILL)
        return m->style->build == PLANKS ? c->darkest : Grain(m, c, colour, u, v, 30);
    if (strip == TOP) {
        // The sawn end of a log has rings
        if (m->style->build == PLANKS && !m->railCount) {
            const int ring = SDL_max(abs(2 * v + 1 - rows), abs(2 * (u % rows) + 1 - rows)) / 2;
            return ring % 2 || !m->overCount ? c->palest : Shade(c, c->palest, -1);
        }
        return Grain(m, c, colour, u, v, 6);
    }
    return IsNail(m, u, v, rows) ? Shade(c, Shade(c, colour, -1), -1) : Grain(m, c, colour, u, v, 10 + (u32)strip * 3);
}

// Where each strip lies, the same for all lengths with one picture
static bool Plan(Model *m) {
    int row = 0;
    for (int i = 0; i < STRIPS; i++) {
        const float size = i == POST   ? m->postCount ? (m->posts[0].to - m->posts[0].from) * m->panel.wide : 1
                           : i == TOP  ? m->fence->depth * 1.5f
                           : i == FILL ? 8 * m->unit
                                       : 0;
        int rows = (int)ceilf(size / m->unit);
        if (i >= RAIL && i - RAIL < (int)m->railCount)
            rows = (int)ceilf((m->rails[i - RAIL][1] - m->rails[i - RAIL][0]) * m->panel.tall / m->unit);
        m->strips[i] = (Strip){ row, SDL_min(rows, STRIP) };
        row += m->strips[i].rows;
    }
    return row <= HIGH;
}

static u32 Sheet(Model *m) {
    const PcBwPanel *p = &m->panel;
    PcBwFencePaints *paints = m->fence->paints;
    const u32 texture = p->paint->texture, bits = PcBwTexels_Bits(texture), format = (texture >> 26) & 7;
    const bool post = !m->railCount && m->postCount == 1;
    // The same rows of the picture, however often it is repeated. A post by itself has the same drawing in all of them
    const int size = p->up ? PcBwTexels_Height(texture) : PcBwTexels_Width(texture), low = post ? 0 : m->foot & (size - 1), high = post ? 0 : low + m->top - m->foot;
    for (u32 i = 0; paints && i < paints->count; i++)
        if (paints->made[i].texture == texture && paints->made[i].palette == p->paint->palette && paints->made[i].low == low && paints->made[i].high == high) {
            SDL_memcpy(m->strips, paints->made[i].strips, sizeof(m->strips));
            return paints->made[i].sheet;
        }
    // In the picture's own format, one of the plain palette ones, for its palette is what it has
    u32 sheet = 0, address = 0, from = 0;
    const u32 own = (texture & 0xffff) * 8, bytes = WIDE * HIGH * bits / 8;
    bool room = format >= 2 && format <= 4 && Plan(m);
    // The picture may be a new one itself, that nothing is drawn with yet
    while (room && (room = PcBwTexels_Room(p->snapshot, from, bytes, &address)) && address < own + PcBwTexels_Bytes(texture) && address + bytes > own)
        from = own + PcBwTexels_Bytes(texture);
    if (room) {
        Colours *colours = SDL_malloc(sizeof(*colours));
        u8 *out = p->snapshot->textures + address;
        SDL_memset(out, 0, bytes);
        if (colours)
            ReadColours(m, colours);
        int fill[2] = { 0, 0 };
        if (colours && m->style->build != PLANKS)
            FillColours(m, colours, fill);
        for (int strip = 0; strip < STRIPS && colours; strip++)
            for (int v = 0; v < m->strips[strip].rows; v++) {
                const int colour = RowColour(m, colours, strip, v, fill);
                for (int u = 0; u < WIDE; u++) {
                    const u32 at = (u32)((m->strips[strip].first + v) * WIDE + u) * bits;
                    out[at / 8] |= (u8)((u32)Texel(m, colours, strip, colour, u, v) << at % 8);
                }
            }
        sheet = colours ? address / 8 | 1u << 16 | 4u << 20 | 3u << 23 | format << 26 : 0;
        SDL_free(colours);
    }
    if (paints && paints->count < SDL_arraysize(paints->made)) {
        paints->made[paints->count].texture = texture;
        paints->made[paints->count].palette = p->paint->palette;
        paints->made[paints->count].low = low;
        paints->made[paints->count].high = high;
        SDL_memcpy(paints->made[paints->count].strips, m->strips, sizeof(m->strips));
        paints->made[paints->count++].sheet = sheet;
    }
    return sheet;
}

// ---- Parts

// How a part is painted: which strip its sides and its top have, which way the grain goes (along, up), and the part's middle
typedef struct {
    int side, top;
    float grain[2], middle[3], shift;
    // A post's own frame stands upright at this column, and is sunk where the ground slopes
    bool upright;
    float column;
} Look;

static void ToMap(const Model *m, const Look *look, const float at[3], float map[3]) {
    const float *way = look->upright ? m->level : m->along, column = look->upright ? look->column * m->panel.wide : 0;
    for (int i = 0; i < 3; i++)
        map[i] = m->origin[i] + m->along[i] * column + way[i] * at[0] + m->across[i] * at[2];
    map[1] += at[1];
}

static void Face(Model *m, const Look *look, const float (*points)[3], u32 count) {
    PcBwCorner face[8];
    float normal[3] = { 0 }, world[3] = { 0 };
    u32 kept = 0;
    for (u32 i = 0; i < count; i++) {
        const float *a = points[i], *b = points[(i + 1) % count];
        if (!SDL_memcmp(a, b, 3 * sizeof(float)))
            continue;
        for (int axis = 0; axis < 3; axis++) {
            const int y = (axis + 1) % 3, z = (axis + 2) % 3;
            normal[axis] += (a[y] - b[y]) * (a[z] + b[z]);
        }
        SDL_memcpy(face[kept++].at, a, sizeof(face[0].at));
    }
    if (kept < 3)
        return;
    const float length = fmaxf(Length(normal), 1e-6f), *g = look->grain;
    const float ahead = (normal[0] * g[0] + normal[1] * g[1]) / length, side = (normal[1] * g[0] - normal[0] * g[1]) / length, out = normal[2] / length;
    const bool over = normal[1] > 0.5f * length, cut = fabsf(ahead) > 0.7f;
    const Strip *strip = &m->strips[over && (g[0] > 0.9f || cut) ? look->top : look->side];
    for (u32 i = 0; i < kept; i++) {
        const float x = face[i].at[0] - look->middle[0], y = face[i].at[1] - look->middle[1], z = face[i].at[2] - look->middle[2];
        const float along = cut && look->top == TOP ? z : face[i].at[0] * g[0] + face[i].at[1] * g[1], aside = y * g[0] - x * g[1];
        const float across = cut || fabsf(out) > fabsf(side) ? aside : z;
        face[i].uv[0] = along / m->unit + (cut && look->top == TOP ? strip->rows / 2.0f : look->shift);
        face[i].uv[1] = strip->first + SDL_clamp(across / m->unit + strip->rows / 2.0f, 0.02f, strip->rows - 0.02f);
    }
    for (int i = 0; i < 3; i++)
        world[i] = (look->upright ? m->level : m->along)[i] * normal[0] + m->across[i] * normal[2];
    world[1] += normal[1];
    // Less than a round thing's, for the picture's colours are those of its sides. A lamp has its own light
    const float light = m->style->build == TUBES ? 1 : 1 + (PcBwShape_Light(world) - 1) * 0.6f;
    for (u32 i = 0; i < kept; i++) {
        float map[3];
        ToMap(m, look, face[i].at, map);
        SDL_memcpy(face[i].at, map, sizeof(map));
        face[i].light = light;
    }
    m->okay = m->okay && PcBwShape_Face(m->panel.snapshot, &m->paint, face, kept);
}

// A closed body through rings of as many corners each, one after the other. They go round so that its outside is lit
static void Loft(Model *m, const Look *look, const float (*rings)[8][3], u32 count, u32 sides) {
    float turned[8][3];
    for (u32 ring = 0; ring + 1 < count; ring++)
        for (u32 side = 0; side < sides; side++) {
            const u32 next = (side + 1) % sides;
            float face[4][3];
            SDL_memcpy(face[0], rings[ring][side], sizeof(face[0]));
            SDL_memcpy(face[1], rings[ring][next], sizeof(face[1]));
            SDL_memcpy(face[2], rings[ring + 1][next], sizeof(face[2]));
            SDL_memcpy(face[3], rings[ring + 1][side], sizeof(face[3]));
            Face(m, look, face, 4);
        }
    for (u32 side = 0; side < sides; side++)
        SDL_memcpy(turned[side], rings[0][sides - 1 - side], sizeof(turned[side]));
    Face(m, look, turned, sides);
    Face(m, look, rings[count - 1], sides);
}

// A beam along the fence, between two places on it, with its edges taken off: the upper ones, which are what is seen of a
// board, or all of a round one's, where they are more than a quarter of its height. Its ends are cut aslant by so much
typedef struct {
    float from, to, cuts[2];
    float low, high, back, front, bevel;
} Beam;

static void Lay(Model *m, const Beam *b, int strip) {
    float rings[2][8][3];
    const float e = b->bevel;
    const bool round = e > (b->high - b->low) * 0.255f;
    const float under = round ? e : 0;
    const float profile[8][2] = { { b->low, b->front - under }, { b->low, b->back + under }, { b->high - e, b->back }, { b->high, b->back + e },
                                  { b->high, b->front - e }, { b->high - e, b->front }, { b->low + e, b->front }, { b->low + e, b->back } };
    static const u8 corners[3][8] = { { 0, 1, 3, 4 }, { 0, 1, 2, 3, 4, 5 }, { 0, 1, 7, 2, 3, 4, 5, 6 } };
    const u32 kind = round ? 2 : e > 0 ? 1 : 0, sides = 4 + kind * 2;
    for (int end = 0; end < 2; end++)
        for (u32 i = 0; i < sides; i++) {
            const float *at = profile[corners[kind][i]];
            rings[end][i][0] = (end ? b->to : b->from) + (end ? 1 : -1) * b->cuts[end] * at[1];
            rings[end][i][1] = at[0];
            rings[end][i][2] = at[1];
        }
    // A part of what the picture has as one rail shows its own rows of that
    const int *rail = strip >= RAIL ? m->rails[strip - RAIL] : NULL;
    const float middle = rail ? (High(m, (float)rail[0]) + High(m, (float)rail[1])) / 2 : (b->low + b->high) / 2;
    const Look look = { .side = strip, .top = TOP, .grain = { 1, 0 }, .middle = { 0, middle, (b->back + b->front) / 2 } };
    Loft(m, &look, rings, 2, sides);
}

// Where the length ends, in map units along: there where the next one begins
static float End(const Model *m, int end) {
    const PcBwPanel *p = &m->panel;
    const float on = m->fence->joined[end] ? m->fence->on[end] : -m->tuck;
    return end ? p->right * p->wide + on : p->left * p->wide - on;
}

// The same for all of the length
static void Rail(Model *m, float low, float high, float depth, float bevel, int strip) {
    const PcBwFence *fence = m->fence;
    const Beam beam = { End(m, 0), End(m, 1), { fence->mitre[0], fence->mitre[1] },
                        low, high, -depth / 2, depth / 2, bevel };
    Lay(m, &beam, strip);
}

// A post from its foot to its top, square or with its edges taken off, by rings of a height and a width each. One of no
// width is a point
typedef struct {
    float y, half;
} Ring;

static void Stand(Model *m, float column, const Ring *shape, u32 count, float depth, float edge) {
    float rings[8][8][3];
    const u32 sides = edge > 0 ? 8 : 4;
    // The highest point of the slope under it
    const float sunk = fabsf(m->along[1]) * shape[0].half;
    for (u32 r = 0; r < count; r++) {
        const float w = shape[r].half, d = w * depth, e = edge * fminf(w, d), y = shape[r].y - sunk;
        const float corners[8][2] = { { w, d - e }, { w, -d + e }, { w - e, -d }, { -w + e, -d }, { -w, -d + e }, { -w, d - e }, { -w + e, d }, { w - e, d } };
        static const u8 square[4] = { 0, 1, 4, 5 };
        for (u32 i = 0; i < sides; i++) {
            const float *at = corners[edge > 0 ? i : square[i]];
            SDL_memcpy(rings[r][i], ((float[3]){ w > 0 ? at[0] : 0, y, w > 0 ? at[1] : 0 }), sizeof(rings[r][i]));
        }
    }
    // Each board is cut from another place
    const Look look = { .side = POST, .top = TOP, .grain = { 0, 1 }, .upright = true, .column = column };
    Loft(m, &look, rings, count, sides);
}

// A flat piece with an outline of its own, as seen from before the fence and anticlockwise, with its edges taken off
static void Board(Model *m, float column, const float (*outline)[2], u32 count, float depth, float bevel) {
    float rings[4][8][3];
    for (u32 i = 0; i < count; i++) {
        const float *a = outline[(i + count - 1) % count], *b = outline[i], *c = outline[(i + 1) % count];
        const float ab = fmaxf(hypotf(b[0] - a[0], b[1] - a[1]), 1e-3f), bc = fmaxf(hypotf(c[0] - b[0], c[1] - b[1]), 1e-3f);
        // Away from both of the edges that meet there
        const float n[2][2] = { { -(b[1] - a[1]) / ab, (b[0] - a[0]) / ab }, { -(c[1] - b[1]) / bc, (c[0] - b[0]) / bc } };
        const float share = bevel / fmaxf(1 + n[0][0] * n[1][0] + n[0][1] * n[1][1], 0.3f);
        const float in[2] = { b[0] + (n[0][0] + n[1][0]) * share, b[1] + (n[0][1] + n[1][1]) * share };
        for (int layer = 0; layer < 4; layer++) {
            const bool edge = layer == 1 || layer == 2;
            const float z = (layer < 2 ? -1 : 1) * (edge ? depth / 2 - bevel : depth / 2);
            SDL_memcpy(rings[layer][i], ((float[3]){ edge ? b[0] : in[0], edge ? b[1] : in[1], z }), sizeof(rings[layer][i]));
        }
    }
    const Look look = { .side = POST, .top = POST, .grain = { 0, 1 }, .upright = true, .column = column };
    Loft(m, &look, rings, 4, count);
}

// A lath from one place on the fence to another, in map units along and up. With a ridge it is flat on one side, and has only
// an edge on the other: behind (-1) or before (1)
static void Lath(Model *m, const float from[2], const float to[2], float width, float back, float front, int ridge, bool lit) {
    const u32 sides = ridge ? 3 : 4;
    const float length = fmaxf(hypotf(to[0] - from[0], to[1] - from[1]), 1e-3f), g[2] = { (to[0] - from[0]) / length, (to[1] - from[1]) / length };
    float rings[2][8][3];
    for (int end = 0; end < 2; end++) {
        const float *at = end ? to : from;
        const float flat = ridge < 0 ? front : back, edge = ridge < 0 ? back : front;
        const float corners[4][2] = { { -width / 2, front }, { -width / 2, back }, { width / 2, back }, { width / 2, front } };
        const float ridged[3][2] = { { ridge < 0 ? -width / 2 : width / 2, flat }, { 0, edge }, { ridge < 0 ? width / 2 : -width / 2, flat } };
        for (u32 i = 0; i < sides; i++) {
            const float *corner = ridge ? ridged[i] : corners[i];
            rings[end][i][0] = at[0] - g[1] * corner[0];
            rings[end][i][1] = at[1] + g[0] * corner[0];
            rings[end][i][2] = corner[1];
        }
    }
    const float quarter = m->strips[FILL].rows / 4.0f * m->unit;
    // Its middle is moved so that it lies on its own half of the strip
    const Look look = { .side = FILL, .top = FILL, .grain = { g[0], g[1] },
                        .middle = { from[0] - g[1] * (lit ? quarter : -quarter), from[1] + g[0] * (lit ? quarter : -quarter), (back + front) / 2 + (lit ? quarter : -quarter) },
                        .shift = floorf(from[0] * 3) };
    Loft(m, &look, rings, 2, sides);
}

// ---- Styles

// Whether another length goes on another way from an end
static bool Turns(const Model *m, int end) {
    return m->fence->joined[end] && (m->fence->corner[end] || (m->style->build == LOGS && fabsf(m->fence->mitre[end]) > 0.05f));
}

// The next place a post stands at, in columns, after one; false past the length's end
static bool NextPost(Model *m, float half, u32 *index, float *column, const Upright **post) {
    const PcBwPanel *p = &m->panel;
    const int first = (int)floorf((float)p->left / m->period) - 1, last = p->right / m->period + 1;
    for (; m->postCount && first + (int)(*index / m->postCount) <= last;) {
        const Upright *next = &m->posts[*index % m->postCount];
        float at = (next->from + next->to) / 2 + (float)(first + (int)(*index / m->postCount)) * m->period;
        ++*index;
        const float reach = half / p->wide;
        if (at <= p->left - reach || at >= p->right + reach)
            continue;
        bool goes = true;
        for (int end = 0; end < 2 && goes; end++) {
            const float edge = (float)(end ? p->right : p->left), within = (end ? edge - at : at - edge), on = m->fence->on[end] / p->wide;
            if (Turns(m, end) && m->style->build == LOGS && within < 3 * reach) {
                // The post at the turn stands for it
                goes = false;
            } else if (m->fence->joined[end] && within < reach + 0.5f) {
                // The one at a joint is made by one of the lengths, and stands where they meet
                goes = !m->fence->yields[end];
                m->stood[end] = true;
                at = m->fence->corner[end] ? edge + (end ? on : -on) : at;
            } else if (within < reach) {
                goes = within > -reach / 2;
                at = end ? edge - reach : edge + reach;
                m->stood[end] |= goes;
            }
        }
        if (!goes)
            continue;
        *column = at;
        *post = next;
        return true;
    }
    return false;
}

// Those at a turn or at a free end that the picture has no post for
static void EndPosts(Model *m, const Ring *shape, u32 count, float edge, bool free) {
    const PcBwPanel *p = &m->panel;
    for (int end = 0; end < 2; end++)
        if (Turns(m, end) ? !m->fence->yields[end] && !m->stood[end] : !m->fence->joined[end] && free && !m->stood[end]) {
            const float on = Turns(m, end) ? m->fence->on[end] : -shape[1].half;
            Stand(m, end ? p->right + on / p->wide : p->left - on / p->wide, shape, count, 1, edge);
        }
}

static float RailLow(const Model *m, u32 rail) {
    return High(m, (float)m->rails[rail][0]);
}

static float RailHigh(const Model *m, u32 rail) {
    return High(m, (float)m->rails[rail][1]);
}

// Of a rail by its place from the foot: the last is the top one
static float Deep(const Model *m, u32 rail) {
    return rail + 1 == m->railCount ? m->railDeep : m->restDeep;
}

static void Pickets(Model *m) {
    const float depth = m->postDeep, wide = m->panel.wide;
    const Upright *post;
    float column, shoulder = 0;
    for (u32 i = 0; NextPost(m, (m->posts[0].to - m->posts[0].from) * wide / 2, &i, &column, &post);) {
        const float half = (post->to - post->from) * wide * 0.46f, top = High(m, (float)post->peak);
        shoulder = top - half * 1.15f;
        if (post->side) {
            const float left = post->side < 0 ? top : shoulder, right = post->side < 0 ? shoulder : top;
            Board(m, column, (const float[4][2]){ { -half, -0.3f }, { half, -0.3f }, { half, right }, { -half, left } },
                  4, depth, 0.2f);
        } else {
            Board(m, column,
                  (const float[5][2]){
                      { -half, -0.3f }, { half, -0.3f }, { half, shoulder }, { 0, top }, { -half, shoulder } },
                  5, depth, 0.2f);
        }
    }
    EndPosts(m, (Ring[]){ { -0.3f, depth / 2 }, { shoulder, depth / 2 }, { shoulder + depth * 0.375f, 0.05f } }, 3, 0,
             false);
    for (u32 i = 0; i < m->railCount; i++) {
        const float trim = (RailHigh(m, i) - RailLow(m, i)) * 0.12f;
        Rail(m, RailLow(m, i) + trim, RailHigh(m, i) - trim, Deep(m, i), 0.3f, RAIL + (int)i);
    }
}

static void Planks(Model *m) {
    for (u32 i = 0; i < m->railCount; i++)
        Rail(m, RailLow(m, i) + 0.1f, RailHigh(m, i) - 0.1f, Deep(m, i), 0.25f, RAIL + (int)i);
}

static void Logs(Model *m) {
    const Upright *post, *first = &m->posts[0];
    const float half = (first->to - first->from) * 0.42f * fminf(m->panel.wide, 0.7f), top = High(m, (float)first->peak);
    const Ring shape[] = { { -0.3f, half * 1.06f }, { top - half * 1.7f, half * 0.94f }, { top, 0.12f } };
    float column;
    for (u32 i = 0; m->postCount && NextPost(m, half, &i, &column, &post);)
        Stand(m, column, shape, SDL_arraysize(shape), 1, 0.58f);
    if (m->postCount)
        EndPosts(m, shape, SDL_arraysize(shape), 0.58f, false);
    for (u32 i = 0; i < m->railCount; i++) {
        // Round, against the posts
        const float size = half * 2 * (i + 1 == m->railCount ? 0.6f : 0.3f),
                    middle = (RailHigh(m, i) + RailLow(m, i)) / 2;
        Rail(m, middle - size / 2, middle + size / 2, size, size * 0.29f, RAIL + (int)i);
    }
}

static void Balusters(Model *m) {
    const Upright *post;
    const u32 rail = m->railCount - 1;
    const float low = RailLow(m, rail), wide = m->panel.wide;
    float column;
    for (u32 i = 0; NextPost(m, (m->posts[0].to - m->posts[0].from) * wide / 2, &i, &column, &post);) {
        // The shaft is as deep as a post
        const float half = (post->to - post->from) * wide * 0.48f, deep = m->postDeep / (half * 1.44f);
        Stand(m, column, (Ring[]){ { -0.3f, half }, { 1.1f, half }, { 1.7f, half * 0.72f }, { low - 0.8f, half * 0.72f } }, 4, deep, 0);
    }
    EndPosts(m, (Ring[]){ { -0.3f, m->postDeep / 2 }, { low, m->postDeep / 2 } }, 2, 0, false);
    // A board under the handrail, and the handrail
    Rail(m, low - 0.9f, low + 0.4f, m->restDeep, 0, RAIL + (int)rail);
    Rail(m, low, RailHigh(m, rail), m->railDeep, fminf(m->railDeep * 0.18f, 0.7f), RAIL + (int)rail);
}

static void Stubs(Model *m) {
    const Upright *post;
    const float top = High(m, (float)m->top) + m->above;
    float column;
    for (u32 i = 0; NextPost(m, (m->posts[0].to - m->posts[0].from) * m->panel.wide / 2, &i, &column, &post);) {
        const float half = (post->to - post->from) * m->panel.wide * 0.42f, deep = m->postDeep / (half * 2);
        Stand(m, column, (Ring[]){ { -0.3f, half * 1.25f }, { 1.6f, half }, { top - 1.6f, half } }, 3, deep, 0);
    }
    Rail(m, top - 2.4f, top, m->railDeep, 0.7f, POST);
}

// The nails that hold the planks before a post, two in each, on the side away from it
static void Nails(Model *m, float column) {
    PcBwFence plain = { .depth = m->fence->depth };
    Model rails = { .style = m->style, .fence = &plain, .paint = m->paint, .okay = true };
    if (!m->fence->carries || !Read(&rails, m->panel.snapshot, m->panel.paint, m->fence->carries) || !rails.railCount)
        return;
    SDL_memcpy(rails.strips, m->strips, sizeof(rails.strips));
    // Of iron, darker than any wood
    for (int channel = 0; channel < 3; channel++)
        rails.paint.color[channel] *= 0.5f;
    const PcBwPanel *p = &rails.panel;
    float at[3], x = 0, away = 0;
    Place(&m->panel, column, (float)m->foot, at);
    for (int axis = 0; axis < 3; axis += 2) {
        x += (at[axis] - rails.origin[axis]) * rails.level[axis];
        away += (at[axis] - rails.origin[axis]) * rails.across[axis];
    }
    x /= fmaxf(hypotf(rails.along[0], rails.along[2]), 1e-3f);
    if (x < p->left * p->wide || x > p->right * p->wide)
        return;
    const float size = 0.4f, way = away > 0 ? -1 : 1;
    for (u32 i = 0; i < rails.railCount * 2; i++) {
        const float low = High(&rails, (float)rails.rails[i / 2][0]), high = High(&rails, (float)rails.rails[i / 2][1]), y = low + (high - low) * (i % 2 ? 0.7f : 0.3f);
        const float face = (i / 2 + 1 == rails.railCount ? m->railDeep : m->restDeep) / 2;
        float rings[2][8][3];
        for (int end = 0; end < 2; end++)
            for (int corner = 0; corner < 4; corner++) {
                // Its head stands out in a point
                const bool tip = (end == 1) == (way > 0);
                const float half = tip ? 0 : size;
                SDL_memcpy(rings[end][corner], ((float[3]){ x + (corner == 1 || corner == 2 ? half : -half), y + (corner > 1 ? half : -half), way * (tip ? face + 0.3f : face - 0.05f) }),
                           sizeof(rings[end][corner]));
            }
        const Look look = { .side = FILL, .top = FILL, .grain = { 1, 0 }, .middle = { x, y, way * face } };
        Loft(&rails, &look, rings, 2, 4);
    }
    m->okay = m->okay && rails.okay;
}

// The end of a railing, a post by itself
static void EndPost(Model *m) {
    // One of rods has its own at each end
    if (m->fence->yields[0] && (m->style->build == BARS || m->style->build == SCROLLS))
        return;
    const Upright *post = &m->posts[0];
    const float half = (post->to - post->from) * m->panel.wide / 2, top = High(m, (float)m->top), middle = (post->from + post->to) / 2;
    if (m->style->build == PLANKS) {
        Stand(m, middle, (Ring[]){ { -0.3f, half * 0.9f }, { top, half * 0.8f } }, 2, 1, 0.5f);
        Nails(m, middle);
        return;
    }
    // One that carries rails stays square, so that it reaches them
    const float deep = m->style->thick > 0 && !m->fence->yields[0] ? m->postDeep / (half * 2) : 1;
    Stand(m, middle,
          (Ring[]){ { -0.3f, half },
                    { top, half },
                    { top, half * 1.2f },
                    { top + 0.7f, half * 1.2f },
                    { top + 1.3f, half * 0.7f } },
          5, deep, 0.25f);
}

// A ring of eight sides between the rails, one body all the way round. It is flat outside and has an edge inside
static void Hoop(Model *m, float x, float y, float radius, float thick, float depth) {
    float rings[8][3][3];
    for (int i = 0; i < 24; i++) {
        const float angle = (i / 3 + 0.5f) * SDL_PI_F / 4, out = i % 3 < 2 ? radius : radius - thick;
        SDL_memcpy(rings[i / 3][i % 3], ((float[3]){ x + cosf(angle) * out, y + sinf(angle) * out, (float[3]){ depth / 2, -depth / 2, 0 }[i % 3] }), sizeof(rings[0][0]));
    }
    for (int i = 0; i < 24; i++) {
        const int side = i / 3, corner = i % 3, on = (side + 1) % 8, next = (corner + 1) % 3;
        const float way = (side + 1) * SDL_PI_F / 4, middle = radius - thick / 2;
        const Look look = { .side = FILL, .top = FILL, .grain = { -sinf(way), cosf(way) }, .middle = { x + cosf(way) * middle, y + sinf(way) * middle, 0 } };
        float face[4][3];
        SDL_memcpy(face[0], rings[side][corner], sizeof(face[0]));
        SDL_memcpy(face[1], rings[side][next], sizeof(face[1]));
        SDL_memcpy(face[2], rings[on][next], sizeof(face[2]));
        SDL_memcpy(face[3], rings[on][corner], sizeof(face[3]));
        Face(m, &look, face, 4);
    }
}

// Every panel between two posts that the length has whole: its ends in map units along
static bool NextPanel(const Model *m, int *index, float half, float ends[2]) {
    const PcBwPanel *p = &m->panel;
    const Upright *post = &m->posts[0];
    const float middle = (post->from + post->to) / 2;
    for (int k = (int)floorf((float)p->left / m->period) - 1 + (*index)++;; k = (int)floorf((float)p->left / m->period) - 1 + (*index)++) {
        const float from = (middle + (float)(k * m->period)) * p->wide, to = from + m->period * p->wide;
        if (from > p->right * p->wide)
            return false;
        if (from < (p->left - 2) * p->wide || to > (p->right + 2) * p->wide)
            continue;
        ends[0] = from + half;
        ends[1] = to - half;
        return true;
    }
}

static void Bars(Model *m) {
    const Upright *post;
    const u32 last = m->railCount - 1;
    const float top = RailHigh(m, last) + m->above, low = fminf(RailLow(m, last), top - 2.2f), half = m->postDeep / 2;
    const Ring shape[] = { { -0.3f, half * 1.35f }, { 0.9f, half * 1.35f }, { 1.3f, half }, { low + 0.4f, half } };
    float column;
    for (u32 i = 0; NextPost(m, half, &i, &column, &post);)
        Stand(m, column, shape, SDL_arraysize(shape), 1, 0.3f);
    EndPosts(m, shape, SDL_arraysize(shape), 0.3f, true);
    Rail(m, low, top, m->railDeep, (top - low) * 0.29f, RAIL + (int)last);
    m->tuck = half * 0.5f;
    for (u32 i = 0; i < last; i++) {
        const float middle = (RailLow(m, i) + RailHigh(m, i)) / 2, size = fminf(RailHigh(m, i) - RailLow(m, i), 2.6f);
        Rail(m, middle - size / 2, middle + size / 2, m->restDeep, fminf(size * 0.2f, m->restDeep * 0.3f),
             RAIL + (int)i);
    }
    if (m->style->build != SCROLLS || last < 2)
        return;
    // Two thin balusters under the middle rail, and a ring between two curls over it
    float ends[2];
    for (int panel = 0; NextPanel(m, &panel, half, ends);) {
        const float middle = (ends[0] + ends[1]) / 2, side = (ends[1] - ends[0]) / 2, floor = RailHigh(m, 1) - 0.2f, radius = (low - RailHigh(m, 1)) / 2;
        const float thin = m->restDeep * 0.47f, curl = m->restDeep * 0.4f;
        for (int way = -1; way <= 1; way += 2) {
            const float x = middle + way * side * 0.34f;
            Lath(m, (float[2]){ x, RailLow(m, 1) + 0.3f }, (float[2]){ x, RailHigh(m, 0) - 0.3f }, 1.1f, -thin, thin, 0,
                 true);
            Lath(m, (float[2]){ middle + way * (radius * 0.8f), floor },
                 (float[2]){ middle + way * (side + 0.2f), low - radius * 0.5f }, 0.9f, -curl, curl, 0, false);
        }
        Hoop(m, middle, RailHigh(m, 1) + radius, radius + 0.25f, 0.95f, m->restDeep * 0.95f);
    }
}

static void Ornate(Model *m) {
    const Upright *post;
    const u32 last = m->railCount - 1;
    const float top = RailHigh(m, last), low = RailLow(m, last), half = m->postDeep / 2;
    const Ring shape[] = { { -0.3f, half }, { top + 0.3f, half }, { top + 0.3f, half * 1.25f }, { top + 1.9f, 0 } };
    float column, ends[2];
    for (u32 i = 0; NextPost(m, half, &i, &column, &post);)
        Stand(m, column, shape, SDL_arraysize(shape), 1, 0);
    EndPosts(m, shape, SDL_arraysize(shape), 0, true);
    m->tuck = half * 0.5f;
    Rail(m, low, top, m->railDeep, 0.6f, RAIL + (int)last);
    for (u32 i = 0; i < last; i++)
        Rail(m, RailLow(m, i), RailHigh(m, i), m->restDeep, 0, RAIL + (int)i);
    for (int panel = 0; last > 0 && NextPanel(m, &panel, half, ends);) {
        const float middle = (ends[0] + ends[1]) / 2, side = (ends[1] - ends[0]) / 2, floor = RailHigh(m, last - 1), high = low - floor;
        for (int way = -1; way <= 1; way += 2)
            for (int i = 0; i < 2; i++)
                Lath(m, (float[2]){ middle + way * (side * 0.52f * i + 0.2f), floor - 0.3f },
                     (float[2]){ middle + way * (side * (0.52f * i + 0.46f)), low + 0.3f }, 1.1f, -m->restDeep * 0.47f,
                     m->restDeep * 0.47f, 1, false);
        Hoop(m, middle, low - high * 0.36f, high * 0.4f, 0.75f, m->restDeep * 0.95f);
    }
}

static void Lattice(Model *m) {
    const PcBwPanel *p = &m->panel;
    const Upright *post;
    const u32 last = m->railCount - 1;
    const float top = RailHigh(m, last), half = m->postDeep / 2;
    const Ring shape[] = { { -0.3f, half }, { top + 0.3f, half }, { top + 0.3f, half * 1.25f }, { top + 1.8f, 0 } };
    float column;
    for (u32 i = 0; NextPost(m, half, &i, &column, &post);)
        Stand(m, column, shape, SDL_arraysize(shape), 1, 0);
    EndPosts(m, shape, SDL_arraysize(shape), 0, true);
    m->tuck = half * 0.5f;
    for (u32 i = 0; i <= last; i++)
        Rail(m, RailLow(m, i), RailHigh(m, i), Deep(m, i), i == last ? 0.35f : 0, RAIL + (int)i);
    if (!last)
        return;
    // Laths one way before laths the other way, from rail to rail behind the posts. The holes stand over one another
    const float floor = RailHigh(m, 0) - 0.4f, high = RailLow(m, last) + 0.4f, from = End(m, 0), to = End(m, 1);
    const float apart = m->period * p->wide / LATHS, run = (high - floor) / 1.15f;
    for (int way = -1; way <= 1; way += 2)
        for (int i = (int)floorf((from - run) / apart); i * apart < to + run; i++) {
            // Where it is at the foot, and at the top
            float ends[2][2] = { { (i + 0.5f) * apart, floor }, { (i + 0.5f) * apart + way * run, high } };
            for (int end = 0; end < 2; end++) {
                const float x = SDL_clamp(ends[end][0], from, to);
                ends[end][1] += (x - ends[end][0]) * way * 1.15f;
                ends[end][0] = x;
            }
            if (ends[1][1] - ends[0][1] > 1)
                Lath(m, ends[0], ends[1], 1.4f, way < 0 ? -m->restDeep * 0.47f : 0, way < 0 ? 0 : m->restDeep * 0.47f,
                     -way, way > 0);
        }
}

static void Frame(Model *m) {
    const Upright *post;
    const u32 last = m->railCount - 1;
    const float top = RailHigh(m, last), low = RailLow(m, last), half = m->postDeep / 2;
    const Ring shape[] = { { -0.3f, half * 1.35f }, { 2.6f, half }, { top + 0.2f, half }, { top + 0.2f, half * 1.3f }, { top + 1.6f, 0 } };
    float column;
    for (u32 i = 0; NextPost(m, half, &i, &column, &post);)
        Stand(m, column, shape, SDL_arraysize(shape), 1, 0);
    EndPosts(m, shape, SDL_arraysize(shape), 0, true);
    m->tuck = half * 0.5f;
    Rail(m, low, top - 1.4f, m->restDeep, 0, RAIL + (int)last);
    Rail(m, top - 1.8f, top, m->railDeep, 0.4f, RAIL + (int)last);
    if (!last)
        return;
    // A low wall with a sill
    const float sill = RailHigh(m, 0);
    Rail(m, -0.3f, sill - 1, m->restDeep * 0.9f, 0, RAIL);
    Rail(m, sill - 1.4f, sill, m->restDeep, 0, RAIL);
}

static void Tubes(Model *m) {
    // Through the posts of the frame they are in, and into the last
    m->tuck = 1;
    for (u32 i = 0; i < m->railCount; i++) {
        // They have no posts: the top one as drawn, the others half of it
        const float size = (RailHigh(m, i) - RailLow(m, i)) * (i + 1 == m->railCount ? 1 : 0.5f),
                    middle = (RailHigh(m, i) + RailLow(m, i)) / 2;
        Rail(m, middle - size / 2, middle + size / 2, size, size * 0.29f, RAIL + (int)i);
    }
}

bool PcBwFence_Model(PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwCard *card, PcBwFence *fence, const char *style) {
    Model m = { .fence = fence, .paint = *paint, .okay = true };
    for (u32 i = 0; i < SDL_arraysize(styles) && !m.style; i++)
        if (!SDL_strcmp(style, styles[i].name))
            m.style = &styles[i];
    fence->capped = false;
    if (!m.style || !Read(&m, snapshot, paint, card) || !(m.paint.texture = Sheet(&m)))
        return PcBwShape_Fence(snapshot, paint, card, fence);
    const float thick = m.style->thick * fence->depth;
    m.postDeep = thick * (m.style->heavyTop ? 0.6f : 1);
    m.railDeep = thick * (m.style->heavyTop ? 1 : 0.6f);
    m.restDeep = thick * 0.3f;
    fence->capped = true;
    fence->topCount = 0;
    fence->tops[fence->topCount++] = m.origin[1] + High(&m, (float)m.top);
    static void (*const builds[])(Model *) = { Pickets, Planks, Logs, Balusters, Stubs, Bars, Bars, Ornate, Lattice, Frame, Tubes };
    if (!m.railCount && m.postCount == 1 && PcBwShape_IsPost(snapshot, paint, card))
        EndPost(&m);
    else
        builds[m.style->build](&m);
    return m.okay;
}
