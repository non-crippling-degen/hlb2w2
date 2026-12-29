// The Pokémon's picture among the scene's triangles (see ball_throw.h). The game draws each sprite as many small quads
// of one texture, its own palette for the picture and the shadows' for the shadow's quad after each, so a sprite is a
// run of triangles with one texture, and its picture those of the run that have the palette of the first.
#include "ball_throw.h"
#include "deploy.h"

#include "../gx_backend.h"

#include <float.h>
#include <math.h>
#include <nnsys/g3d.h>

// How far above its foot a floating Pokémon may still begin, in battle units
enum { REACH = 4 };
// The cells along the longer side of the grid the picture is read into
enum { GRID = 128 };

typedef struct {
    float m[4][4];
} Matrix;

typedef struct {
    float depth;
    float color[3];
} Cell;

typedef struct {
    float x, y, depth, u, v;
} Corner;

// Battle space to the clip space the game's vertices have before the port fits them into its scene
static Matrix Projection(void) {
    Matrix out = { 0 };
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            for (int k = 0; k < 4; k++) {
                float camera = k < 3 ? NNS_G3dGlb.cameraMtx.m[i][k] / 4096.0f : i == 3;
                out.m[i][j] += camera * NNS_G3dGlb.projMtx.m[k][j] / 4096.0f;
            }
    return out;
}

// A vertex on the picture, without what the port does to fit it into its scene
static bool OnPicture(const PcGxVertex *vertex, float out[2]) {
    const float w = vertex->clip[3];
    if (w <= 0)
        return false;
    out[0] = vertex->clip[0] / w;
    out[1] = vertex->clip[1] / w;
    if (PcGx.wide_scene || PcGx.edge_extend) {
        out[0] /= PcGx.projection_scale_x;
        out[1] = (out[1] - PcGx.projection_shift_y) / PcGx.projection_scale_y;
    }
    return true;
}

static u32 Limit(u32 end) {
    return end < PcGx.vertex_count ? end : PcGx.vertex_count;
}

bool PcThrowSprite_Find(u32 first, u32 end, const float foot[3], u32 range[2]) {
    const Matrix m = Projection();
    float probes[REACH + 1][2];
    int count = 0;
    for (int up = 0; up <= REACH; up++) {
        float clip[4];
        for (int j = 0; j < 4; j++)
            clip[j] = foot[0] * m.m[0][j] + (foot[1] + up) * m.m[1][j] + foot[2] * m.m[2][j] + m.m[3][j];
        if (clip[3] > 0) {
            probes[count][0] = clip[0] / clip[3];
            probes[count][1] = clip[1] / clip[3];
            count++;
        }
    }

    end = Limit(end);
    float best = FLT_MAX;
    for (u32 start = first, next; start + 3 <= end; start = next) {
        const PcGxVertex *head = &PcGx.vertices[start];
        float low[2] = { FLT_MAX, FLT_MAX }, high[2] = { -FLT_MAX, -FLT_MAX };
        for (next = start; next + 3 <= end && PcGx.vertices[next].texture == head->texture; next += 3)
            if (PcGx.vertices[next].palette == head->palette)
                for (int i = 0; i < 3; i++) {
                    float at[2];
                    if (OnPicture(&PcGx.vertices[next + i], at))
                        for (int k = 0; k < 2; k++) {
                            low[k] = fminf(low[k], at[k]);
                            high[k] = fmaxf(high[k], at[k]);
                        }
                }
        if (!count || !((head->texture >> 26) & 7))
            continue;
        bool stands = false;
        for (int i = 0; i < count; i++)
            stands |= probes[i][0] >= low[0] && probes[i][0] <= high[0] && probes[i][1] >= low[1] &&
                      probes[i][1] <= high[1];
        // Sprites overlap, the player's own in front most of all: the one that stands nearest is meant
        float off = fabsf((low[0] + high[0]) / 2 - probes[0][0]) + fabsf(low[1] - probes[0][1]);
        if (stands && off < best) {
            best = off;
            range[0] = start;
            range[1] = next;
        }
    }
    return best < FLT_MAX;
}

static int Coordinate(int at, int size, bool repeats, bool turns) {
    if (!repeats)
        return at < 0 ? 0 : at >= size ? size - 1 : at;
    int within = at & (size - 1);
    return turns && (at & size) ? size - 1 - within : within;
}

// A texel as shaders/gx_texture.glsl finds it; false where nothing of it shows. A compressed picture is never a sprite's.
static bool Texel(u32 texture, u32 palette, float u, float v, float color[3]) {
    const u32 format = (texture >> 26) & 7;
    if (!format || format == 5)
        return false;
    const int width = 8 << ((texture >> 20) & 7), height = 8 << ((texture >> 23) & 7);
    const u32 x = (u32)Coordinate((int)floorf(u), width, texture & 1u << 16, texture & 1u << 18);
    const u32 y = (u32)Coordinate((int)floorf(v), height, texture & 1u << 17, texture & 1u << 19);
    const u32 bits = format == 2 ? 2 : format == 3 ? 4 : format == 7 ? 16 : 8;
    const u32 bit = (y * (u32)width + x) * bits, at = (texture & 0xffff) * 8 + bit / 8;
    u32 value = PcGx.textures[at % PC_GX_TEX_BYTES];
    u32 packed;
    if (format == 7) {
        packed = value | PcGx.textures[(at + 1) % PC_GX_TEX_BYTES] << 8;
        if (!(packed & 0x8000))
            return false;
    } else {
        if (bits < 8)
            value = value >> (bit & 7) & ((1u << bits) - 1);
        u32 index = value;
        if (format == 1 || format == 6) {
            index = value & (format == 1 ? 31 : 7);
            if (!(value >> (format == 1 ? 5 : 3)))
                return false;
        } else if (!value && (texture & 1u << 29)) {
            return false;
        }
        const u32 entry = (palette & 0xffff) * (format == 2 ? 8 : 16) + index * 2;
        packed = PcGx.palettes[entry % PC_GX_PLTT_BYTES] | PcGx.palettes[(entry + 1) % PC_GX_PLTT_BYTES] << 8;
    }
    for (int i = 0; i < 3; i++)
        color[i] = (packed >> (i * 5) & 31) / 31.0f;
    return true;
}

// A vertex where it stands in the plane z = foot z, as the camera sees it
static bool Stand(const PcGxVertex *vertex, const Matrix *m, const float foot[3], Corner *out) {
    float at[2];
    if (!OnPicture(vertex, at))
        return false;
    float row[2][3];
    for (int k = 0; k < 2; k++) {
        row[k][0] = m->m[0][k] - at[k] * m->m[0][3];
        row[k][1] = m->m[1][k] - at[k] * m->m[1][3];
        row[k][2] = -(foot[2] * (m->m[2][k] - at[k] * m->m[2][3]) + m->m[3][k] - at[k] * m->m[3][3]);
    }
    const float det = row[0][0] * row[1][1] - row[0][1] * row[1][0];
    if (det == 0)
        return false;
    *out = (Corner){ (row[0][2] * row[1][1] - row[0][1] * row[1][2]) / det,
                     (row[0][0] * row[1][2] - row[0][2] * row[1][0]) / det, vertex->clip[2] / vertex->clip[3],
                     vertex->uv[0], vertex->uv[1] };
    return true;
}

// Puts a triangle's texels into the cells whose middles it covers, where it is the nearest so far
static void Raster(const Corner c[3], u32 texture, u32 palette, const float low[2], float side, Cell *cells) {
    const float area = (c[1].x - c[0].x) * (c[2].y - c[0].y) - (c[2].x - c[0].x) * (c[1].y - c[0].y);
    if (area == 0)
        return;
    const float left = fminf(c[0].x, fminf(c[1].x, c[2].x)), right = fmaxf(c[0].x, fmaxf(c[1].x, c[2].x));
    const float bottom = fminf(c[0].y, fminf(c[1].y, c[2].y)), top = fmaxf(c[0].y, fmaxf(c[1].y, c[2].y));
    for (int j = (int)((bottom - low[1]) / side); j < GRID && low[1] + j * side <= top; j++)
        for (int i = (int)((left - low[0]) / side); i < GRID && low[0] + i * side <= right; i++) {
            const float x = low[0] + (i + 0.5f) * side, y = low[1] + (j + 0.5f) * side;
            const float b = ((x - c[0].x) * (c[2].y - c[0].y) - (c[2].x - c[0].x) * (y - c[0].y)) / area;
            const float g = ((c[1].x - c[0].x) * (y - c[0].y) - (x - c[0].x) * (c[1].y - c[0].y)) / area;
            const float a = 1 - b - g;
            if (a < 0 || b < 0 || g < 0)
                continue;
            Cell *cell = &cells[j * GRID + i];
            const float depth = a * c[0].depth + b * c[1].depth + g * c[2].depth;
            float color[3];
            if (depth < cell->depth && Texel(texture, palette, a * c[0].u + b * c[1].u + g * c[2].u,
                                             a * c[0].v + b * c[1].v + g * c[2].v, color))
                *cell = (Cell){ depth, { color[0], color[1], color[2] } };
        }
}

void PcThrowSprite_Sample(const u32 range[2], const float foot[3], PcThrowPixels *pixels) {
    pixels->count = 0;
    pixels->size = 0;
    const u32 end = Limit(range[1]);
    if (range[0] + 3 > end)
        return;
    const Matrix m = Projection();
    const u32 palette = PcGx.vertices[range[0]].palette;

    float low[2] = { FLT_MAX, FLT_MAX }, high[2] = { -FLT_MAX, -FLT_MAX };
    for (u32 v = range[0]; v + 3 <= end; v += 3)
        for (int i = 0; i < 3; i++) {
            Corner c;
            if (PcGx.vertices[v + i].palette == palette && Stand(&PcGx.vertices[v + i], &m, foot, &c)) {
                low[0] = fminf(low[0], c.x);
                low[1] = fminf(low[1], c.y);
                high[0] = fmaxf(high[0], c.x);
                high[1] = fmaxf(high[1], c.y);
            }
        }
    const float width = high[0] - low[0], height = high[1] - low[1];
    if (!(width > 0 && height > 0))
        return;

    // First as if the picture filled its bounds, then finer by what it left empty, then coarser until it fits
    static Cell cells[GRID * GRID];
    const float finest = fmaxf(width, height) / GRID;
    float side = fmaxf(sqrtf(width * height / PC_THROW_PIXELS), finest);
    u32 count = 0;
    for (int pass = 0; pass < 2 || count > PC_THROW_PIXELS; pass++) {
        if (pass == 1)
            side = fmaxf(side * sqrtf((float)count / PC_THROW_PIXELS), finest);
        else if (pass)
            side *= 1.03f;
        for (int i = 0; i < GRID * GRID; i++)
            cells[i].depth = FLT_MAX;
        for (u32 v = range[0]; v + 3 <= end; v += 3) {
            const PcGxVertex *p = &PcGx.vertices[v];
            Corner c[3];
            if (p->palette == palette && Stand(&p[0], &m, foot, &c[0]) && Stand(&p[1], &m, foot, &c[1]) &&
                Stand(&p[2], &m, foot, &c[2]))
                Raster(c, p->texture, p->palette, low, side, cells);
        }
        count = 0;
        for (int i = 0; i < GRID * GRID; i++)
            count += cells[i].depth < FLT_MAX;
        if (!count)
            return;
    }

    for (int i = 0; i < GRID * GRID; i++)
        if (cells[i].depth < FLT_MAX) {
            PcThrowPixel *pixel = &pixels->pixels[pixels->count++];
            pixel->at[0] = (low[0] + (i % GRID + 0.5f) * side - foot[0]) / PC_THROW_UNIT;
            pixel->at[1] = (low[1] + (i / GRID + 0.5f) * side - foot[1]) / PC_THROW_UNIT;
            for (int k = 0; k < 3; k++)
                pixel->color[k] = cells[i].color[k];
        }
    pixels->size = side / PC_THROW_UNIT;
}

void PcThrowSprite_Grow(const u32 range[2], const float foot[3], float times) {
    const Matrix m = Projection();
    const u32 end = Limit(range[1]);
    float clip[4];
    for (int j = 0; j < 4; j++)
        clip[j] = foot[0] * m.m[0][j] + foot[1] * m.m[1][j] + foot[2] * m.m[2][j] + m.m[3][j];
    if (clip[3] <= 0)
        return;
    float at[2] = { clip[0] / clip[3], clip[1] / clip[3] };
    if (PcGx.wide_scene || PcGx.edge_extend) {
        at[0] *= PcGx.projection_scale_x;
        at[1] = at[1] * PcGx.projection_scale_y + PcGx.projection_shift_y;
    }
    for (u32 v = range[0]; v < end; v++)
        for (int k = 0; k < 2; k++) {
            float *corner = &PcGx.vertices[v].clip[k], middle = at[k] * PcGx.vertices[v].clip[3];
            *corner = middle + (*corner - middle) * times;
        }
}

void PcThrowSprite_Fade(const u32 range[2], float light, float body) {
    const u32 end = Limit(range[1]);
    if (range[0] + 3 > end)
        return;
    const u32 palette = PcGx.vertices[range[0]].palette;
    // The colour only multiplies the texel's, so far past one is what turns it to light: the target clamps it, red and
    // green before blue, which makes it warm. Black stays, for the game's own palette fade to whiten.
    const float gain[3] = { 1 + 15 * light, 1 + 13 * light, 1 + 9 * light };
    for (u32 v = range[0]; v + 3 <= end; v += 3) {
        PcGxVertex *p = &PcGx.vertices[v];
        for (int i = 0; i < 3; i++) {
            if (p[i].palette == palette)
                for (int k = 0; k < 3; k++)
                    p[i].color[k] *= gain[k];
            p[i].color[3] *= body;
            if (body <= 0)
                for (int k = 0; k < 4; k++)
                    p[i].clip[k] = p[0].clip[k];
        }
    }
}
