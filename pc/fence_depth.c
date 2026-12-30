#include "fence_depth.h"
#include "gx_backend.h"
#include "nnsys/g3d.h"
#include "texture_detail.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <stdlib.h>

enum { TEXTURE_BITS = 0x3ff0ffff, NOTES = 16, MOST_TEXELS = 64 * 32, MOST_EDGES = 512, MOST_FACES = 128, MOST_CARDS = 1024 };

// Half the thickness of a fence's posts, its top rail and the rest, in the map's units: the thickest of them, six tenths of it
// and three tenths of it, so that each part is seen to be its own. Most pictures lie on their side,
// foot to the left: card is how many texels from there stand upright. The others stand, and have 0.
static const struct {
    const char *name;
    int card;
    float post, top, rest;
} kinds[] = {
    { "saku01a", 16, 1.26f, 0.76f, 0.38f }, { "54saku", 16, 1.26f, 0.76f, 0.38f },
    { "t2_saku01", 16, 0.69f, 1.15f, 0.34f }, { "c13_saku01", 16, 0.69f, 1.15f, 0.34f },
    { "out07saku", 16, 0.97f, 1.61f, 0.48f }, { "c7_tesuri", 16, 0.83f, 1.38f, 0.41f },
    { "out34_saku01", 16, 1.49f, 0.9f, 0.45f }, { "54saku2", 16, 0.92f, 0.55f, 0.28f },
    { "17saku", 17, 1.38f, 0.83f, 0.41f }, { "out09_tesuri", 22, 0.62f, 1.03f, 0.31f },
    { "c12_tesuri02", 22, 0.62f, 1.03f, 0.31f }, { "c12_tesuri", 22, 0.62f, 1.03f, 0.31f },
    { "c8_fence_b", 0, 0.48f, 0.8f, 0.24f }, { "c8k_fence_b", 0, 0.48f, 0.8f, 0.24f },
    { "c01saku", 0, 0.8f, 0.48f, 0.24f },
};

// Where the picture gets thicker or thinner, in one repeat of it: a line along u or v, from the thicker side's half
// thickness to the thinner's
typedef struct {
    float from[2], to[2], thick, thin;
    // Which way the thinner side lies
    s8 out[2];
    // Whether it is the top of the top rail, and whether it is one step of a slope
    bool cap, step;
} Edge;
// A part of the picture of one thickness
typedef struct {
    float from[2], to[2], half;
} Face;
// What a picture was found to be made of, kept until another needs the room
typedef struct {
    // All that it was found from: its texels (PcTextureDetail_Hash) and its kind
    u64 hash;
    u32 kind;
    // The last model that had it, by modelCount
    u32 user;
    int width, height;
    // How far the solid texels reach to either side; 0 where the game's card is left as it is
    float half[MOST_TEXELS];
    bool top[MOST_TEXELS];
    // Whether the picture stands, and has a top rail
    bool standing, capped;
    // The texels along u of the strip that shows the fence from above, for one on its side
    float strip[2];
    Edge edges[MOST_EDGES];
    Face faces[MOST_FACES];
    u32 edgeCount, faceCount;
} Picture;
static Picture pictures[NOTES];
static u32 modelCount;

// A texture of the model being drawn
typedef struct {
    u32 texture, kind;
    // Once a triangle has it
    const Picture *picture;
    // The light on the strip from above, once one is seen
    float light[3];
    bool lit;
} Note;
static Note notes[NOTES];
static u32 noteCount;

// A triangle of an upright card, in the camera's space
typedef struct {
    float at[3][3], uv[3][2], side[3];
    // Its picture's second and third corners from the first, and twice the area between them
    float second[2], third[2], area;
    const Note *note;
    const Picture *picture;
    u32 vertex;
} Card;
static Card cards[MOST_CARDS];
static u32 cardCount;

static struct {
    float projection[4][4], up[3], scale[2], shift;
} view;

void PcFenceDepth_NoteTexture(const char name[16], u32 texture) {
    static int enabled = -1;
    if (enabled < 0) {
        const char *value = SDL_getenv("POKEBW2_FIELD_FENCES");
        enabled = !value || SDL_atoi(value) != 0;
    }
    if (!enabled || PcGx.eye_capture || noteCount == NOTES || !(texture >> 26 & 7))
        return;
    for (u32 i = 0; i < SDL_arraysize(kinds); i++)
        if (!SDL_strncmp(name, kinds[i].name, 16) && (64 << (texture >> 20 & 7) << (texture >> 23 & 7)) <= MOST_TEXELS) {
            notes[noteCount++] = (Note){ .texture = texture & TEXTURE_BITS, .kind = i };
        }
}

static float Dot(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static bool Normalize(float v[3]) {
    const float length = sqrtf(Dot(v, v));
    for (int i = 0; i < 3 && length > 0; i++)
        v[i] /= length;
    return length > 1e-6f;
}

// Which texels are posts, which the top rail and which neither, and how thick that makes them
static void FindParts(Picture *p, const u32 *texels) {
    const int card = kinds[p->kind].card, across = card ? 1 : p->width, along = card ? p->width : 1;
    const int length = card ? p->height : p->width;
    // Heights count from the foot of a picture on its side, and from the top of one that stands, whose last row is clear
    const int tall = card ? card : p->height - 1;
#define SOLID(h, i) (texels[(h) * across + (i) * along] >> 24 > 240)
    int from = -1, to = -1;
    for (int n = 0; n < tall; n++) {
        const int h = card ? tall - 1 - n : n;
        bool whole = true;
        for (int i = 0; i < length; i++)
            whole &= SOLID(h, i);
        if (whole && from < 0)
            from = h;
        if (whole && (to < 0 || abs(h - to) == 1))
            to = h;
    }
    const int low = SDL_min(from, to), high = SDL_max(from, to);
    p->standing = !card;
    p->capped = from >= 0;
    SDL_zeroa(p->half);
    SDL_zeroa(p->top);
    for (int i = 0; i < length; i++) {
        // A post is solid all the way from the ground to the rail
        bool post = true;
        for (int h = card || from < 0 ? 0 : high; h < (card && from >= 0 ? low : tall) && post; h++)
            post = SOLID(h, i) || (from < 0 && h > 0);
        for (int h = 0; h < tall; h++) {
            const int at = h * across + i * along;
            if (!SOLID(h, i))
                continue;
            const bool top = from >= 0 && h >= low && h <= high;
            p->top[at] = top;
            p->half[at] = SDL_max(post ? kinds[p->kind].post : 0, top ? kinds[p->kind].top : post ? 0 : kinds[p->kind].rest);
        }
    }
    if (card) {
        int end = SDL_min(p->width, 32);
        while (end > tall && !SOLID(end - 1, 0))
            end--;
        int start = end;
        while (start > tall && SOLID(start - 1, 0))
            start--;
        p->strip[0] = (float)start + 0.1f;
        p->strip[1] = (float)end - 0.1f;
    }
#undef SOLID
}

// The lines between parts, each as long as it goes on. The picture repeats, so its last texels meet its first.
static void FindEdges(Picture *p) {
    p->edgeCount = 0;
    for (int axis = 0; axis < 2; axis++) {
        const int lines = axis ? p->height : p->width, length = axis ? p->width : p->height;
        const int across = axis ? p->width : 1, along = axis ? 1 : p->width;
        for (int line = 0; line < lines; line++) {
            Edge *run = NULL;
            for (int i = 0; i < length; i++) {
                const int here = line * across + i * along, before = (line + lines - 1) % lines * across + i * along;
                const float a = p->half[before], b = p->half[here];
                // A standing picture's top and bottom are the card's own (CardEdges)
                if (a == b || (axis && p->standing && !line)) {
                    run = NULL;
                    continue;
                }
                const s8 out = a > b ? 1 : -1;
                const bool cap = !axis && !p->standing && p->top[a > b ? before : here] && out == 1;
                if (run && run->thick == SDL_max(a, b) && run->thin == SDL_min(a, b) && run->out[axis] == out && run->cap == cap) {
                    run->to[!axis] = (float)(i + 1);
                    continue;
                }
                if (p->edgeCount == MOST_EDGES)
                    return;
                run = &p->edges[p->edgeCount++];
                *run = (Edge){ .thick = SDL_max(a, b), .thin = SDL_min(a, b), .cap = cap };
                run->from[axis] = run->to[axis] = (float)line;
                run->from[!axis] = (float)i;
                run->to[!axis] = (float)(i + 1);
                run->out[axis] = out;
            }
        }
    }
}

static void FindSteps(Picture *p) {
    for (u32 i = 0; i < p->edgeCount; i++)
        p->edges[i].step = fabsf(p->edges[i].from[0] - p->edges[i].to[0]) + fabsf(p->edges[i].from[1] - p->edges[i].to[1]) < 1.5f;
}

static void FindFaces(Picture *p) {
    static bool done[MOST_TEXELS];
    SDL_zeroa(done);
    p->faceCount = 0;
    for (int y = 0; y < p->height; y++)
        for (int x = 0; x < p->width; x++) {
            const float half = p->half[y * p->width + x];
            if (half <= 0 || done[y * p->width + x])
                continue;
            int right = x, bottom = y + 1;
            while (right < p->width && p->half[y * p->width + right] == half && !done[y * p->width + right])
                right++;
            for (bool same = true; same && bottom < p->height; bottom += same)
                for (int i = x; i < right && same; i++)
                    same = p->half[bottom * p->width + i] == half && !done[bottom * p->width + i];
            for (int j = y; j < bottom; j++)
                for (int i = x; i < right; i++)
                    done[j * p->width + i] = true;
            if (p->faceCount == MOST_FACES)
                return;
            p->faces[p->faceCount++] = (Face){ { (float)x, (float)y }, { (float)right, (float)bottom }, half };
        }
}

static const Picture *Study(u32 kind, u32 texture, u32 palette) {
    static u32 texels[MOST_TEXELS];
    const u64 hash = PcTextureDetail_Hash(texture, palette, PcGx.textures, PcGx.palettes);
    // The one longest out of use makes room: a model has no more than there is room for, so never one of its own
    Picture *p = &pictures[0];
    for (u32 i = 0; i < NOTES; i++) {
        if (hash && pictures[i].hash == hash && pictures[i].kind == kind) {
            pictures[i].user = modelCount;
            return &pictures[i];
        }
        if (pictures[i].user < p->user)
            p = &pictures[i];
    }
    p->hash = hash;
    p->kind = kind;
    p->user = modelCount;
    p->width = 8 << (texture >> 20 & 7);
    p->height = 8 << (texture >> 23 & 7);
    PcTextureDetail_Read(texture, palette, PcGx.textures, PcGx.palettes, texels);
    FindParts(p, texels);
    FindEdges(p);
    FindSteps(p);
    FindFaces(p);
    return p;
}

static void Project(const float at[3], float clip[restrict 4]) {
    for (int j = 0; j < 4; j++)
        clip[j] = at[0] * view.projection[0][j] + at[1] * view.projection[1][j] + at[2] * view.projection[2][j] + view.projection[3][j];
    clip[0] *= view.scale[0];
    clip[1] = clip[1] * view.scale[1] + clip[3] * view.shift;
}

static void Unproject(const float clip[4], float at[3]) {
    const float (*p)[4] = view.projection;
    at[2] = (clip[3] - p[3][3]) / p[2][3];
    at[0] = (clip[0] / view.scale[0] - at[2] * p[2][0] - p[3][0]) / p[0][0];
    at[1] = ((clip[1] - clip[3] * view.shift) / view.scale[1] - at[2] * p[2][1] - p[3][1]) / p[1][1];
}

// Weights of a card's corners at a place of its picture
static void Weights(const Card *c, const float uv[2], float w[3]) {
    const float x = uv[0] - c->uv[0][0], y = uv[1] - c->uv[0][1];
    w[1] = (x * c->third[1] - y * c->third[0]) / c->area;
    w[2] = (c->second[0] * y - c->second[1] * x) / c->area;
    w[0] = 1 - w[1] - w[2];
}

// Two corners at a place of the card, each so far to the side of it
static void Corners(const Card *c, const float w[3], const float uv[2], const float sides[2], float light,
                    PcGxVertex *restrict one, PcGxVertex *restrict other) {
    const PcGxVertex *from = &PcGx.vertices[c->vertex];
    float middle[3], at[3];
    *one = from[0];
    for (int i = 0; i < 3; i++) {
        middle[i] = w[0] * c->at[0][i] + w[1] * c->at[1][i] + w[2] * c->at[2][i];
        one->color[i] = (w[0] * from[0].color[i] + w[1] * from[1].color[i] + w[2] * from[2].color[i]) * light;
    }
    one->uv[0] = uv[0];
    one->uv[1] = uv[1];
    // Seen from either side
    one->polygon |= 192;
    *other = *one;
    for (int i = 0; i < 3; i++)
        at[i] = middle[i] + sides[0] * c->side[i];
    Project(at, one->clip);
    for (int i = 0; i < 3; i++)
        at[i] = middle[i] + sides[1] * c->side[i];
    Project(at, other->clip);
}

// A polygon is a fan of triangles, each with the first corner and the one before. A corner is written where it is the
// newest, and Fan puts the others beside it
static PcGxVertex *Newest(PcGxVertex *fan, int corner) {
    return &fan[corner < 2 ? corner : corner * 3 - 4];
}

static void Fan(PcGxVertex *fan, int corners) {
    for (int i = 3; i < corners; i++) {
        PcGxVertex *triangle = &fan[(i - 2) * 3];
        triangle[0] = fan[0];
        triangle[1] = triangle[-1];
    }
}

// Takes in as many of the triangles written after the frame's last vertex as it has room for
static void Keep(int triangles) {
    for (int i = 0; i < triangles && PcGx.vertex_count + 3 <= PC_GX_SCENE_VERTICES; i++)
        PcGx.vertex_count += 3;
}

// A side along a line of the picture, between two distances from the card's middle. in leads to the texel that colours
// it. With strip it is coloured by the picture's view from above, whose texels along u those are.
static void Side(const Card *c, const float a[2], const float b[2], const float in[2], float near, float far, const float *strip, bool step) {
    float wa[3], wb[3], wi[3], out[3];
    const float ta[2] = { a[0] + in[0], a[1] + in[1] }, tb[2] = { b[0] + in[0], b[1] + in[1] };
    Weights(c, a, wa);
    Weights(c, b, wb);
    Weights(c, ta, wi);
    for (int i = 0; i < 3; i++)
        out[i] = (wa[0] - wi[0]) * c->at[0][i] + (wa[1] - wi[1]) * c->at[1][i] + (wa[2] - wi[2]) * c->at[2][i];
    // Light comes from above
    float height = Normalize(out) ? Dot(out, view.up) : 0;
    // The steps of a slope are lit as the slope is
    if (step && height > -0.5f)
        height = 0.6f;
    const float light = strip ? 1 : height > 0 ? 0.78f + 0.22f * height : 0.78f + 0.2f * height;
    PcGxVertex *fan = &PcGx.vertices[PcGx.vertex_count];
    Corners(c, wa, ta, (float[2]){ near, far }, light, Newest(fan, 0), Newest(fan, 3));
    Corners(c, wb, tb, (float[2]){ near, far }, light, Newest(fan, 1), Newest(fan, 2));
    for (int i = 0; i < 4 && strip; i++) {
        PcGxVertex *v = Newest(fan, i);
        v->uv[0] = strip[i > 1];
        // A pipe is the same all along: the game draws one repeat out over its whole length
        if (kinds[c->picture->kind].card == 22)
            v->uv[1] = (float)c->picture->height / 2 + 0.5f;
        if (c->note->lit)
            SDL_memcpy(v->color, c->note->light, sizeof(c->note->light));
    }
    Fan(fan, 4);
    Keep(2);
}

static void Sides(const Card *c, const float a[2], const float b[2], const float in[2], float thick, float thin, const float *strip, bool step) {
    if (thin <= 0) {
        Side(c, a, b, in, thick, -thick, strip, step);
        return;
    }
    Side(c, a, b, in, thick, thin, NULL, step);
    Side(c, a, b, in, -thin, -thick, NULL, step);
}

// The part of a face that lies on the card, in front and behind
static void DrawFace(const Card *c, const float from[2], const float to[2], float half) {
    float shape[8][2];
    int count = 3;
    SDL_memcpy(shape, c->uv, sizeof(c->uv));
    for (int edge = 0; edge < 4; edge++) {
        const int axis = edge & 1;
        const float at = edge < 2 ? from[axis] : to[axis], sign = edge < 2 ? 1.0f : -1.0f;
        float next[8][2];
        int kept = 0;
        for (int i = 0; i < count; i++) {
            const float *a = shape[i], *b = shape[(i + 1) % count];
            const float da = (a[axis] - at) * sign, db = (b[axis] - at) * sign;
            if (da >= 0 && kept < 8) {
                next[kept][0] = a[0];
                next[kept++][1] = a[1];
            }
            if ((da > 0 && db < 0) || (da < 0 && db > 0)) {
                const float t = da / (da - db);
                if (kept < 8) {
                    next[kept][!axis] = a[!axis] + (b[!axis] - a[!axis]) * t;
                    next[kept++][axis] = at;
                }
            }
        }
        count = kept;
        SDL_memcpy(shape, next, sizeof(shape));
        if (count < 3)
            return;
    }
    const int triangles = count - 2;
    PcGxVertex *fans[2] = { &PcGx.vertices[PcGx.vertex_count], &PcGx.vertices[PcGx.vertex_count + triangles * 3] };
    for (int i = 0; i < count; i++) {
        float w[3];
        Weights(c, shape[i], w);
        Corners(c, w, shape[i], (float[2]){ -half, half }, 1, Newest(fans[0], i), Newest(fans[1], i));
    }
    Fan(fans[0], count);
    Fan(fans[1], count);
    Keep(triangles * 2);
}

// The part of a line that lies on the card, as shares of its length
static bool Clip(const Card *c, const float a[2], const float b[2], float *from, float *to) {
    float wa[3], wb[3];
    Weights(c, a, wa);
    Weights(c, b, wb);
    *from = 0;
    *to = 1;
    for (int i = 0; i < 3; i++) {
        if (wa[i] < 0 && wb[i] < 0)
            return false;
        if (wa[i] < 0)
            *from = SDL_max(*from, wa[i] / (wa[i] - wb[i]));
        else if (wb[i] < 0)
            *to = SDL_min(*to, wa[i] / (wa[i] - wb[i]));
    }
    return *to - *from > 1e-4f;
}

// A place in one repeat of the picture, on the card's own scale
static float Place(const Card *c, int axis, int tile, float at) {
    const float size = (float)(axis ? c->picture->height : c->picture->width);
    const bool turned = PcGx.vertices[c->vertex].texture >> (18 + axis) & 1 && tile & 1;
    return (float)tile * size + (turned ? size - at : at);
}

static void DrawParts(const Card *c) {
    const Picture *p = c->picture;
    int first[2], last[2];
    for (int i = 0; i < 2; i++) {
        const float size = (float)(i ? p->height : p->width);
        first[i] = (int)floorf(SDL_min(SDL_min(c->uv[0][i], c->uv[1][i]), c->uv[2][i]) / size);
        last[i] = (int)ceilf(SDL_max(SDL_max(c->uv[0][i], c->uv[1][i]), c->uv[2][i]) / size);
    }
    for (int y = first[1]; y < last[1]; y++)
        for (int x = first[0]; x < last[0]; x++) {
            const int tile[2] = { x, y };
            const float strip[2] = { Place(c, 0, x, p->strip[0]), Place(c, 0, x, p->strip[1]) };
            for (u32 n = 0; n < p->edgeCount; n++) {
                const Edge *e = &p->edges[n];
                float a[2], b[2], in[2], from, to;
                for (int i = 0; i < 2; i++) {
                    a[i] = Place(c, i, tile[i], e->from[i]);
                    b[i] = Place(c, i, tile[i], e->to[i]);
                    in[i] = Place(c, i, tile[i], e->from[i] - 0.5f * (float)e->out[i]) - a[i];
                }
                if (!Clip(c, a, b, &from, &to))
                    continue;
                const float cutA[2] = { a[0] + (b[0] - a[0]) * from, a[1] + (b[1] - a[1]) * from };
                const float cutB[2] = { a[0] + (b[0] - a[0]) * to, a[1] + (b[1] - a[1]) * to };
                Sides(c, cutA, cutB, in, e->thick, e->thin, e->cap ? strip : NULL, e->step);
            }
            for (u32 n = 0; n < p->faceCount; n++) {
                float from[2], to[2];
                for (int i = 0; i < 2; i++) {
                    const float a = Place(c, i, tile[i], p->faces[n].from[i]), b = Place(c, i, tile[i], p->faces[n].to[i]);
                    from[i] = SDL_min(a, b);
                    to[i] = SDL_max(a, b);
                }
                DrawFace(c, from, to, p->faces[n].half);
            }
        }
}

static int TexelAt(const Card *c, float u, float v) {
    const Picture *p = c->picture;
    const u32 word = PcGx.vertices[c->vertex].texture;
    int at[2] = { (int)floorf(u), (int)floorf(v) };
    const int size[2] = { p->width, p->height };
    for (int i = 0; i < 2; i++) {
        const bool turned = word >> (18 + i) & 1 && at[i] & size[i];
        at[i] = word >> (16 + i) & 1 ? at[i] & (size[i] - 1) : SDL_clamp(at[i], 0, size[i] - 1);
        if (turned)
            at[i] = size[i] - 1 - at[i];
    }
    return at[1] * p->width + at[0];
}

static bool Same(const float a[3], const float b[3]) {
    return fabsf(a[0] - b[0]) + fabsf(a[1] - b[1]) + fabsf(a[2] - b[2]) < 0.05f;
}

// Where the card itself ends on something thick
static void CardEdges(const Card *c) {
    for (int i = 0; i < 3; i++) {
        const int j = (i + 1) % 3, k = (i + 2) % 3;
        bool shared = false;
        for (u32 n = 0; n < cardCount && !shared; n++)
            for (int m = 0; m < 3 && &cards[n] != c && !shared; m++) {
                const float *a = cards[n].at[m], *b = cards[n].at[(m + 1) % 3];
                shared = (Same(a, c->at[i]) && Same(b, c->at[j])) || (Same(a, c->at[j]) && Same(b, c->at[i]));
            }
        if (shared)
            continue;
        const float along[2] = { c->uv[j][0] - c->uv[i][0], c->uv[j][1] - c->uv[i][1] };
        const float length = sqrtf(along[0] * along[0] + along[1] * along[1]);
        if (length < 0.01f)
            continue;
        // Across the edge, toward the third corner
        float in[2] = { -along[1] / length, along[0] / length };
        const float turn = in[0] * (c->uv[k][0] - c->uv[i][0]) + in[1] * (c->uv[k][1] - c->uv[i][1]) < 0 ? -0.4f : 0.4f;
        in[0] *= turn;
        in[1] *= turn;
        const int steps = SDL_min((int)ceilf(length), 1024);
        // Some cards end where their top rail does
        const Picture *p = c->picture;
        const bool rail = p->capped && !p->standing && fabsf(along[0]) < 0.01f && in[0] < 0 &&
                          p->top[TexelAt(c, c->uv[i][0] + in[0], c->uv[i][1] + along[1] / 2)];
        const int tile = (int)floorf((c->uv[i][0] + in[0]) / (float)p->width);
        const float strip[2] = { Place(c, 0, tile, p->strip[0]), Place(c, 0, tile, p->strip[1]) };
        int start = 0;
        float half = 0;
        for (int s = 0; s <= steps; s++) {
            const float middle = ((float)s + 0.5f) / (float)steps;
            const float here = s < steps ? c->picture->half[TexelAt(c, c->uv[i][0] + along[0] * middle + in[0],
                                                                    c->uv[i][1] + along[1] * middle + in[1])]
                                         : 0;
            if (here == half)
                continue;
            if (half > 0) {
                const float from = (float)start / (float)steps, to = (float)s / (float)steps;
                const float a[2] = { c->uv[i][0] + along[0] * from, c->uv[i][1] + along[1] * from };
                const float b[2] = { c->uv[i][0] + along[0] * to, c->uv[i][1] + along[1] * to };
                Sides(c, a, b, in, half, 0, rail ? strip : NULL, false);
            }
            half = here;
            start = s;
        }
    }
}

// Whether all of a triangle lies past one side of the scene, with room for its thickness
static bool OutOfSight(const PcGxVertex *v) {
    for (int axis = 0; axis < 2; axis++)
        for (int side = -1; side < 2; side += 2) {
            int out = 0;
            for (int i = 0; i < 3; i++)
                out += v[i].clip[axis] * (float)side > v[i].clip[3] * 1.05f;
            if (out == 3)
                return true;
        }
    return v[0].clip[3] <= 0 || v[1].clip[3] <= 0 || v[2].clip[3] <= 0;
}

// The game's strip shows the fence from above. A standing picture's is laid on the rail; the others' rails show it
// themselves, and it is left out.
static void MoveStrip(const Card *c, Note *note) {
    const Picture *p = c->picture;
    PcGxVertex *v = &PcGx.vertices[c->vertex];
    // Not the shadow on the ground nor the ends of round posts, which lie flat too
    const float middle = (c->uv[0][0] + c->uv[1][0] + c->uv[2][0]) / 3;
    if (!p->capped || (!p->standing && (middle < p->strip[0] - 3 || middle > p->strip[1] + 3)))
        return;
    SDL_memcpy(note->light, v->color, sizeof(note->light));
    note->lit = true;
    for (int k = 0; k < 3; k++) {
        float at[3];
        for (int i = 0; i < 3; i++)
            at[i] = p->standing ? c->at[k][i] + 0.5f * view.up[i] : c->at[0][i];
        Project(at, v[k].clip);
    }
}

static void AddCard(u32 vertex, Note *note) {
    const PcGxVertex *v = &PcGx.vertices[vertex];
    if (cardCount == MOST_CARDS || OutOfSight(v))
        return;
    Card *c = &cards[cardCount];
    float a[3], b[3];
    for (int i = 0; i < 3; i++) {
        Unproject(v[i].clip, c->at[i]);
        c->uv[i][0] = v[i].uv[0];
        c->uv[i][1] = v[i].uv[1];
    }
    for (int i = 0; i < 3; i++) {
        a[i] = c->at[1][i] - c->at[0][i];
        b[i] = c->at[2][i] - c->at[0][i];
    }
    float *side = c->side;
    side[0] = a[1] * b[2] - a[2] * b[1];
    side[1] = a[2] * b[0] - a[0] * b[2];
    side[2] = a[0] * b[1] - a[1] * b[0];
    if (!note->picture)
        note->picture = Study(note->kind, v->texture, v->palette & 0xffff);
    c->note = note;
    c->picture = note->picture;
    c->vertex = vertex;
    for (int i = 0; i < 2; i++) {
        c->second[i] = c->uv[1][i] - c->uv[0][i];
        c->third[i] = c->uv[2][i] - c->uv[0][i];
    }
    c->area = c->second[0] * c->third[1] - c->second[1] * c->third[0];
    if (!Normalize(side))
        return;
    if (fabsf(Dot(side, view.up)) > 0.3f) {
        MoveStrip(c, note);
        return;
    }
    cardCount++;
}

void PcFenceDepth_Give(u32 first, const float projection[4][4], const float up[3]) {
    const bool wide = PcGx.wide_scene || PcGx.edge_extend;
    SDL_memcpy(view.projection, projection, sizeof(view.projection));
    SDL_memcpy(view.up, up, sizeof(view.up));
    view.scale[0] = wide ? PcGx.projection_scale_x : 1;
    view.scale[1] = wide ? PcGx.projection_scale_y : 1;
    view.shift = wide ? PcGx.projection_shift_y : 0;
    cardCount = 0;
    modelCount++;
    for (u32 i = first, end = PcGx.vertex_count; i + 2 < end; i += 3)
        for (u32 n = 0; n < noteCount; n++)
            if (notes[n].texture == (PcGx.vertices[i].texture & TEXTURE_BITS))
                AddCard(i, &notes[n]);
    noteCount = 0;
    for (u32 i = 0; i < cardCount; i++) {
        // One that shows a mere line of its picture gets nothing
        if (fabsf(cards[i].area) < 1e-4f)
            continue;
        DrawParts(&cards[i]);
        CardEdges(&cards[i]);
    }
}

u32 PcFenceDepth_Begin(void) {
    if (noteCount)
        NNS_G3dGeFlushBuffer();
    return PcGx.vertex_count;
}

void PcFenceDepth_End(u32 first) {
    if (!noteCount)
        return;
    NNS_G3dGeFlushBuffer();
    float projection[4][4], up[3];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            projection[i][j] = (float)NNS_G3dGlb.projMtx.m[i][j] / FX32_ONE;
    for (int i = 0; i < 3; i++)
        up[i] = (float)NNS_G3dGlb.cameraMtx.m[1][i] / FX32_ONE;
    PcFenceDepth_Give(first, projection, up);
}
