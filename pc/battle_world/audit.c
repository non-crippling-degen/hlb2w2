// Test aid (POKEBW2_TEST_BATTLE_AUDIT): how often a zone's battles would fall back to the game's own background, and why.
// The whole zone is gone through sixteen squares a side at a time, each with the chunks the game would have loaded
// round a player who stands there. In each, a battle is placed from a third of the encounter squares (a seventh of the open
// ones in a zone with none), facing one of the four ways, as a battle begun there would be, and judged by validate.c.
// 1 tries the single battles, wild and against a trainer, and the wild double ones of dark grass, 2 every rule, wild and
// against a trainer, 3 as 1 but from every encounter square, facing all four ways.
#include "shapes.h"
#include "field/field.h"
#include "field/field_g3d_mapper.h"
#include "field/field_internal.h"
#include "field/field_map.h"
#include "system/game_data.h"
#include "system/game_system.h"
#include <SDL3/SDL.h>
#include <math.h>

enum { CELL = 16, EXAMPLES = 4, STRIDE = 5 };

// The rays of one view, across and down, and the faults one can meet
enum { ACROSS = 64, DOWN = 40, RAYS = ACROSS * DOWN };
enum { HOLLOW, BLACK, HANGING, KINDS };
static const char *const kinds[KINDS] = { "hollow", "black", "hanging" };
// Map units a thing may be over what is under it
static const float hangs = 5;

// What one fault is counted against: an object, or for a block's mesh the triangles that share corners
typedef struct {
    u32 object;
    float min[3], max[3];
    // All in one plane: seeing its back is seeing the picture
    bool picture;
    // Whether it hangs: -1 until asked
    int hanging;
    // Its row in named, -1 until it is met
    int name;
} Thing;
typedef struct {
    Thing *things;
    u32 count;
    // The thing of each triangle
    u32 *of;
} Things;

// Over a whole zone, by name
enum { NAMES = 1024, TEXTURES = 1024 };
typedef struct {
    char label[24];
    u32 rays[KINDS], places[KINDS], most[KINDS];
    // The square of the encounter and the facing of the battle that showed the most of it, and where the thing is
    int x[KINDS], z[KINDS], facing[KINDS], at[KINDS][2];
} Named;
static struct {
    Named named[NAMES];
    u32 nameCount, places;
    u64 rays, met[KINDS];
    // Whether a texture's picture is nothing but black, found once
    struct {
        u32 texture, palette;
        bool black;
    } textures[TEXTURES];
    u32 textureCount;
} seen;

static u32 Joined(u32 *parent, u32 at) {
    while (parent[at] != at)
        at = parent[at] = parent[parent[at]];
    return at;
}

static bool Flat(const PcBwSnapshot *snapshot, const u32 *triangles, u32 count) {
    float normal[3] = { 0 }, on[3] = { 0 }, most = 0;
    for (u32 i = 0; i < count; i++) {
        const PcGxVertex *v = &snapshot->vertices[triangles[i] * 3];
        float a[3], b[3];
        for (int axis = 0; axis < 3; axis++) {
            a[axis] = v[1].clip[axis] - v[0].clip[axis];
            b[axis] = v[2].clip[axis] - v[0].clip[axis];
        }
        const float n[3] = { a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
        const float length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
        if (length <= most)
            continue;
        most = length;
        for (int axis = 0; axis < 3; axis++) {
            normal[axis] = n[axis] / length;
            on[axis] = v[0].clip[axis];
        }
    }
    for (u32 i = 0; i < count; i++)
        for (int corner = 0; corner < 3; corner++) {
            const float *p = snapshot->vertices[triangles[i] * 3 + corner].clip;
            if (fabsf((p[0] - on[0]) * normal[0] + (p[1] - on[1]) * normal[1] + (p[2] - on[2]) * normal[2]) > 1.5f)
                return false;
        }
    return true;
}

static void FreeThings(Things *things) {
    SDL_free(things->things);
    SDL_free(things->of);
    SDL_zerop(things);
}

static bool FindThings(const PcBwSnapshot *snapshot, Things *things) {
    const u32 triangles = snapshot->vertexCount / 3;
    u32 size = 1024;
    while (size < snapshot->vertexCount * 2)
        size *= 2;
    u32 *parent = SDL_malloc((triangles + 1) * sizeof(u32)), *corners = SDL_calloc(size, sizeof(u32));
    u32 *number = SDL_calloc(triangles + 1, sizeof(u32)), *order = SDL_malloc((triangles + 1) * sizeof(u32));
    things->of = SDL_calloc(triangles + 1, sizeof(u32));
    things->things = SDL_calloc(triangles + 1, sizeof(Thing));
    things->count = 0;
    bool made = parent && corners && number && order && things->of && things->things;
    for (u32 i = 0; made && i < triangles; i++)
        parent[i] = i;
    for (u32 o = 0; made && o < snapshot->objectCount; o++) {
        const PcBwObject *object = &snapshot->objects[o];
        // A block's mesh holds many things; anything else is one
        const bool block = object->kind == PC_BW_TERRAIN && object->model < PC_BW_PIECE;
        const u32 first = object->firstVertex / 3, end = first + object->vertexCount / 3;
        if (block)
            SDL_memset(corners, 0, size * sizeof(u32));
        for (u32 v = first * 3; block && v < end * 3; v++) {
            const float *p = snapshot->vertices[v].clip;
            u32 at = 0;
            for (int axis = 0; axis < 3; axis++)
                at = (at ^ (u32)(s32)floorf(p[axis] * 4 + 0.5f)) * 0x9e3779b1u;
            for (;; at++) {
                u32 *slot = &corners[at & (size - 1)];
                if (!*slot) {
                    *slot = v + 1;
                    break;
                }
                const float *q = snapshot->vertices[*slot - 1].clip;
                if (fabsf(p[0] - q[0]) < 0.25f && fabsf(p[1] - q[1]) < 0.25f && fabsf(p[2] - q[2]) < 0.25f) {
                    parent[Joined(parent, v / 3)] = Joined(parent, (*slot - 1) / 3);
                    break;
                }
            }
        }
        for (u32 i = first; !block && i < end; i++)
            parent[i] = first;
        for (u32 i = first; i < end; i++) {
            const u32 root = Joined(parent, i);
            if (!number[root]) {
                Thing *thing = &things->things[things->count];
                *thing = (Thing){ .object = o, .min = { 1e30f, 1e30f, 1e30f }, .max = { -1e30f, -1e30f, -1e30f },
                                  .hanging = -1, .name = -1 };
                number[root] = ++things->count;
            }
            things->of[i] = number[root] - 1;
            Thing *thing = &things->things[things->of[i]];
            for (u32 v = i * 3; v < i * 3 + 3; v++)
                for (int axis = 0; axis < 3; axis++) {
                    thing->min[axis] = fminf(thing->min[axis], snapshot->vertices[v].clip[axis]);
                    thing->max[axis] = fmaxf(thing->max[axis], snapshot->vertices[v].clip[axis]);
                }
        }
    }
    // The triangles, thing by thing, to see which are flat: corners counts each thing's
    u32 *starts = made ? SDL_calloc(things->count + 1, sizeof(u32)) : NULL;
    made &= starts != NULL;
    u32 covered = 0;
    for (u32 o = 0; made && o < snapshot->objectCount; o++)
        for (u32 i = snapshot->objects[o].firstVertex / 3, end = i + snapshot->objects[o].vertexCount / 3; i < end; i++, covered++)
            starts[things->of[i] + 1]++;
    for (u32 t = 0; made && t < things->count; t++)
        starts[t + 1] += starts[t];
    for (u32 o = 0; made && o < snapshot->objectCount; o++)
        for (u32 i = snapshot->objects[o].firstVertex / 3, end = i + snapshot->objects[o].vertexCount / 3; i < end; i++)
            order[starts[things->of[i]]++] = i;
    for (u32 t = 0, from = 0; made && t < things->count; from = starts[t], t++)
        things->things[t].picture = Flat(snapshot, order + from, starts[t] - from);
    SDL_free(starts);
    SDL_free(parent);
    SDL_free(corners);
    SDL_free(number);
    SDL_free(order);
    if (!made)
        FreeThings(things);
    return made;
}

// Whether the line from a to a + way crosses a triangle
static bool Crosses(const PcGxVertex *v, const float a[3], const float way[3]) {
    float e1[3], e2[3], t[3];
    for (int i = 0; i < 3; i++) {
        e1[i] = v[1].clip[i] - v[0].clip[i];
        e2[i] = v[2].clip[i] - v[0].clip[i];
        t[i] = a[i] - v[0].clip[i];
    }
    const float p[3] = { way[1] * e2[2] - way[2] * e2[1], way[2] * e2[0] - way[0] * e2[2], way[0] * e2[1] - way[1] * e2[0] };
    const float q[3] = { t[1] * e1[2] - t[2] * e1[1], t[2] * e1[0] - t[0] * e1[2], t[0] * e1[1] - t[1] * e1[0] };
    const float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
    if (fabsf(det) < 1e-6f)
        return false;
    const float u = (t[0] * p[0] + t[1] * p[1] + t[2] * p[2]) / det, w = (way[0] * q[0] + way[1] * q[1] + way[2] * q[2]) / det;
    const float along = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) / det;
    return u >= 0 && w >= 0 && u + w <= 1 && along >= 0 && along <= 1;
}

// Whether nothing is under a thing within reach: not the walk grid's ground, no surface under its lowest points and no
// corner of anything else about its foot. Nor is it fast to a wall, as a window is
static bool Hangs(const PcBwSnapshot *snapshot, const Things *things, u32 index) {
    enum { SAMPLES = 48 };
    const Thing *thing = &things->things[index];
    const float low = thing->min[1];
    float samples[SAMPLES][3];
    u32 count = 0, found = 0, every = 1;
    for (u32 i = 0; i < snapshot->vertexCount / 3; i++) {
        if (things->of[i] != index)
            continue;
        const PcGxVertex *v = &snapshot->vertices[i * 3];
        float point[4][3];
        for (int axis = 0; axis < 3; axis++) {
            for (int corner = 0; corner < 3; corner++)
                point[corner][axis] = v[corner].clip[axis];
            point[3][axis] = (point[0][axis] + point[1][axis] + point[2][axis]) / 3;
        }
        if (fminf(point[0][1], fminf(point[1][1], point[2][1])) > low + 1)
            continue;
        for (int p = 0; p < 4; p++) {
            if (p < 3 && point[p][1] > low + 1)
                continue;
            if (found++ % every)
                continue;
            if (count == SAMPLES) {
                // Keeps them spread over the whole foot
                for (u32 s = 0; s < SAMPLES / 2; s++)
                    SDL_memcpy(samples[s], samples[s * 2], sizeof(samples[s]));
                count /= 2;
                every *= 2;
            }
            SDL_memcpy(samples[count++], point[p], sizeof(point[p]));
        }
    }
    bool known = false;
    for (u32 s = 0; s < count; s++) {
        if ((PcBwGrid_Tile(&snapshot->grid, samples[s][0], samples[s][2]) & PC_BW_TILE_KIND) == PC_BW_OUTSIDE)
            continue;
        known = true;
        if (low - PcBwGrid_Height(&snapshot->grid, samples[s][0], samples[s][2], low) <= hangs)
            return false;
    }
    for (u32 i = 0; i < snapshot->vertexCount / 3; i++) {
        if (things->of[i] == index)
            continue;
        const PcGxVertex *v = &snapshot->vertices[i * 3];
        bool apart = false;
        for (int axis = 0; axis < 3; axis += 2)
            apart |= fminf(v[0].clip[axis], fminf(v[1].clip[axis], v[2].clip[axis])) > thing->max[axis] + 1 ||
                     fmaxf(v[0].clip[axis], fmaxf(v[1].clip[axis], v[2].clip[axis])) < thing->min[axis] - 1;
        if (apart)
            continue;
        for (u32 s = 0; s < count; s++)
            for (int axis = 0; axis < 3; axis += 2) {
                float from[3] = { samples[s][0], samples[s][1] + 0.5f, samples[s][2] }, way[3] = { 0 };
                from[axis] -= 2;
                way[axis] = 4;
                if (Crosses(v, from, way))
                    return false;
            }
        for (int corner = 0; corner < 3; corner++) {
            const float *p = v[corner].clip;
            if (fabsf(p[1] - low) <= hangs && p[0] >= thing->min[0] - 1 && p[0] <= thing->max[0] + 1 &&
                p[2] >= thing->min[2] - 1 && p[2] <= thing->max[2] + 1)
                return false;
        }
        const float ax = v[1].clip[0] - v[0].clip[0], az = v[1].clip[2] - v[0].clip[2];
        const float bx = v[2].clip[0] - v[0].clip[0], bz = v[2].clip[2] - v[0].clip[2];
        const float area = ax * bz - az * bx;
        if (fabsf(area) < 1e-3f)
            continue;
        known = true;
        for (u32 s = 0; s < count; s++) {
            const float x = samples[s][0] - v[0].clip[0], z = samples[s][2] - v[0].clip[2];
            const float u = (x * bz - z * bx) / area, w = (ax * z - az * x) / area;
            if (u < 0 || w < 0 || u + w > 1)
                continue;
            const float height = v[0].clip[1] + u * (v[1].clip[1] - v[0].clip[1]) + w * (v[2].clip[1] - v[0].clip[1]);
            if (fabsf(height - low) <= hangs)
                return false;
        }
    }
    // Over nothing at all there is no telling
    return known;
}

static bool DarkCorners(const PcGxVertex *v) {
    for (int corner = 0; corner < 3; corner++)
        if (v[corner].color[0] + v[corner].color[1] + v[corner].color[2] > 0.12f)
            return false;
    return true;
}

static bool BlackPicture(const PcBwSnapshot *snapshot, u32 texture, u32 palette) {
    const u32 format = (texture >> 26) & 7;
    // Only those with a palette
    if (!format || format == 5 || format == 7)
        return false;
    for (u32 i = 0; i < seen.textureCount; i++)
        if (seen.textures[i].texture == texture && seen.textures[i].palette == palette)
            return seen.textures[i].black;
    const u32 base = (palette & 0xffff) * (format == 2 ? 8 : 16);
    bool black = true;
    for (int y = 0; black && y < PcBwTexels_Height(texture); y++)
        for (int x = 0; black && x < PcBwTexels_Width(texture); x++) {
            if (PcBwTexels_Alpha(snapshot, texture, x, y) < 128)
                continue;
            const u32 at = base + PcBwTexels_Colour(snapshot, texture, x, y) * 2;
            const u32 colour = snapshot->palettes[at % PC_GX_PLTT_BYTES] |
                               (u32)snapshot->palettes[(at + 1) % PC_GX_PLTT_BYTES] << 8;
            black = (colour & 31) <= 2 && ((colour >> 5) & 31) <= 2 && ((colour >> 10) & 31) <= 2;
        }
    if (seen.textureCount < TEXTURES) {
        seen.textures[seen.textureCount].texture = texture;
        seen.textures[seen.textureCount].palette = palette;
        seen.textures[seen.textureCount++].black = black;
    }
    return black;
}

typedef struct {
    // The first vertex of what is met, UINT32_MAX for nothing, and whether it is its back
    u32 vertex;
    float depth;
    bool back;
} Hit;

// What each ray of a view meets first, as the renderer would draw it: hidden objects and culled faces are not there,
// nor are a picture's holes and faces mostly clear (shadows). eye, forward, side and up are in map space, the last
// three of length 1 and square to each other. indoors, the plain black skirt round a room counts as nothing.
static void Cast(const PcBwSnapshot *snapshot, bool indoors, const float eye[3], const float forward[3],
                 const float side[3], const float up[3], Hit hits[RAYS]) {
    static const float left = -0.55f, right = 0.55f, bottom = -0.42f, top = 0.2f, nearest = 2;
    for (int i = 0; i < RAYS; i++)
        hits[i] = (Hit){ UINT32_MAX, 1e30f, false };
    for (u32 o = 0; o < snapshot->objectCount; o++) {
        const PcBwObject *object = &snapshot->objects[o];
        if (object->flags & PC_BW_OBJECT_HIDDEN)
            continue;
        for (u32 first = object->firstVertex; first + 2 < object->firstVertex + object->vertexCount; first += 3) {
            const PcGxVertex *v = &snapshot->vertices[first];
            float from[2] = { 1e30f, 1e30f }, to[2] = { -1e30f, -1e30f };
            int behind = 0;
            for (int corner = 0; corner < 3; corner++) {
                const float d[3] = { v[corner].clip[0] - eye[0], v[corner].clip[1] - eye[1], v[corner].clip[2] - eye[2] };
                const float depth = d[0] * forward[0] + d[1] * forward[1] + d[2] * forward[2];
                if (depth < nearest) {
                    behind++;
                    continue;
                }
                const float at[2] = { (d[0] * side[0] + d[1] * side[1] + d[2] * side[2]) / depth,
                                      (d[0] * up[0] + d[1] * up[1] + d[2] * up[2]) / depth };
                for (int i = 0; i < 2; i++) {
                    from[i] = fminf(from[i], at[i]);
                    to[i] = fmaxf(to[i], at[i]);
                }
            }
            if (behind == 3)
                continue;
            // One that passes behind the eye may lie anywhere in the view
            int columns[2] = { 0, ACROSS - 1 }, rows[2] = { 0, DOWN - 1 };
            if (!behind) {
                columns[0] = SDL_max((int)ceilf((from[0] - left) / (right - left) * ACROSS - 0.5f), 0);
                columns[1] = SDL_min((int)floorf((to[0] - left) / (right - left) * ACROSS - 0.5f), ACROSS - 1);
                rows[0] = SDL_max((int)ceilf((from[1] - bottom) / (top - bottom) * DOWN - 0.5f), 0);
                rows[1] = SDL_min((int)floorf((to[1] - bottom) / (top - bottom) * DOWN - 0.5f), DOWN - 1);
            }
            if (columns[0] > columns[1] || rows[0] > rows[1])
                continue;
            const u32 format = (v->texture >> 26) & 7;
            if (v->color[3] < 0.5f || (indoors && !format && DarkCorners(v)))
                continue;
            float e1[3], e2[3], t[3], q[3];
            for (int i = 0; i < 3; i++) {
                e1[i] = v[1].clip[i] - v[0].clip[i];
                e2[i] = v[2].clip[i] - v[0].clip[i];
                t[i] = eye[i] - v[0].clip[i];
            }
            q[0] = t[1] * e1[2] - t[2] * e1[1];
            q[1] = t[2] * e1[0] - t[0] * e1[2];
            q[2] = t[0] * e1[1] - t[1] * e1[0];
            for (int row = rows[0]; row <= rows[1]; row++)
                for (int column = columns[0]; column <= columns[1]; column++) {
                    const float x = left + (column + 0.5f) * (right - left) / ACROSS;
                    const float y = bottom + (row + 0.5f) * (top - bottom) / DOWN;
                    // Its part along forward is 1, so how far along the ray is the depth
                    const float d[3] = { forward[0] + x * side[0] + y * up[0], forward[1] + x * side[1] + y * up[1],
                                         forward[2] + x * side[2] + y * up[2] };
                    const float p[3] = { d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2],
                                         d[0] * e2[1] - d[1] * e2[0] };
                    // Positive when the face is met from the side its corners go round against the clock
                    const float det = e1[0] * p[0] + e1[1] * p[1] + e1[2] * p[2];
                    if (fabsf(det) < 1e-6f || !(v->polygon & (det > 0 ? 0x80u : 0x40u)))
                        continue;
                    const float u = (t[0] * p[0] + t[1] * p[1] + t[2] * p[2]) / det;
                    const float w = (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]) / det;
                    const float depth = (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]) / det;
                    Hit *hit = &hits[row * ACROSS + column];
                    if (u < 0 || w < 0 || u + w > 1 || depth < nearest || depth >= hit->depth)
                        continue;
                    if (format) {
                        float uv[2];
                        for (int i = 0; i < 2; i++)
                            uv[i] = v[0].uv[i] + u * (v[1].uv[i] - v[0].uv[i]) + w * (v[2].uv[i] - v[0].uv[i]);
                        if (PcBwTexels_Alpha(snapshot, v->texture, (int)floorf(uv[0]), (int)floorf(uv[1])) < 128)
                            continue;
                    }
                    *hit = (Hit){ first, depth, det < 0 };
                }
        }
    }
}

// Which faults a ray's hit is, one bit each
static u32 Faults(const PcBwSnapshot *snapshot, Things *things, bool indoors, const Hit *hit) {
    if (hit->vertex == UINT32_MAX)
        return 0;
    const u32 index = things->of[hit->vertex / 3];
    Thing *thing = &things->things[index];
    const PcGxVertex *v = &snapshot->vertices[hit->vertex];
    if (thing->hanging < 0)
        thing->hanging = Hangs(snapshot, things, index);
    // What a builder made is drawn from both sides and its corners go round either way: its winding tells nothing
    const bool made = snapshot->objects[thing->object].flags & PC_BW_OBJECT_ADDED;
    return (hit->back && !thing->picture && !made ? 1u << HOLLOW : 0) |
           (!indoors && (DarkCorners(v) || BlackPicture(snapshot, v->texture, v->palette)) ? 1u << BLACK : 0) |
           (thing->hanging ? 1u << HANGING : 0);
}

// The row of a thing's name: its model's or its texture's
static int NameOf(const PcBwSnapshot *snapshot, Thing *thing, u32 vertex) {
    if (thing->name >= 0)
        return thing->name;
    const PcBwObject *object = &snapshot->objects[thing->object];
    const bool model = object->kind != PC_BW_TERRAIN && object->model < PC_BW_PIECE;
    const char *name = *object->name ? object->name : PcBwSnapshot_TextureName(snapshot, snapshot->vertices[vertex].texture);
    char label[24];
    SDL_snprintf(label, sizeof(label), "%s %s", object->flags & PC_BW_OBJECT_ADDED ? "made" : model ? "model" : "texture",
                 *name ? name : "-");
    u32 row = 0;
    while (row < seen.nameCount && SDL_strcmp(seen.named[row].label, label))
        row++;
    if (row == seen.nameCount && row < NAMES)
        SDL_strlcpy(seen.named[seen.nameCount++].label, label, sizeof(label));
    return thing->name = (int)SDL_min(row, NAMES - 1);
}

// Looks at a place from the command view, the view the opening pulls back to and the one it starts from, and in a
// rotation battle the view its turns are played in
static void Look(const PcBwSnapshot *snapshot, Things *things, const PcBwLayout *layout, const PcBwPlacement *place, int x,
                 int z, int facing) {
    static const u32 eyes[] = { 0, 1, 2, PC_BW_EYE_TURNS };
    static Hit hits[RAYS];
    static u32 here[NAMES][KINDS];
    static int where[NAMES][2];
    const bool indoors = snapshot->encounter.environment == PC_BW_INDOOR || snapshot->encounter.environment == PC_BW_CAVE;
    SDL_memset(here, 0, sizeof(here[0]) * NAMES);
    seen.places++;
    for (u32 n = 0; n < SDL_arraysize(eyes); n++) {
        const u32 eye = eyes[n];
        if (eye >= layout->eyeCount || (eye == PC_BW_EYE_TURNS && snapshot->encounter.rule != PC_BW_ROTATION))
            continue;
        float from[3], look[3];
        SDL_memcpy(from, layout->eyes[eye][0], sizeof(from));
        SDL_memcpy(look, layout->eyes[eye][1], sizeof(look));
        // A view of the foe's side stands on the foe's ground
        if (look[2] < -4) {
            from[1] += place->foeLift;
            look[1] += place->foeLift;
        }
        float way[3] = { look[0] - from[0], look[1] - from[1], look[2] - from[2] };
        const float length = sqrtf(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
        const float flat = sqrtf(way[0] * way[0] + way[2] * way[2]);
        if (flat < 1e-3f)
            continue;
        for (int i = 0; i < 3; i++)
            way[i] /= length;
        const float across[3] = { -way[2] * length / flat, 0, way[0] * length / flat };
        const float rise[3] = { across[1] * way[2] - across[2] * way[1], across[2] * way[0] - across[0] * way[2],
                                across[0] * way[1] - across[1] * way[0] };
        float basis[3][3], at[3];
        const float *battle[3] = { way, across, rise };
        PcBwPlace_ToMap(layout, place, from, at);
        for (int b = 0; b < 3; b++) {
            float end[3] = { from[0] + battle[b][0], from[1] + battle[b][1], from[2] + battle[b][2] };
            PcBwPlace_ToMap(layout, place, end, basis[b]);
            for (int i = 0; i < 3; i++)
                basis[b][i] = (basis[b][i] - at[i]) * layout->scale;
        }
        Cast(snapshot, indoors, at, basis[0], basis[1], basis[2], hits);
        seen.rays += RAYS;
        for (int ray = 0; ray < RAYS; ray++) {
            const u32 faults = Faults(snapshot, things, indoors, &hits[ray]);
            if (!faults)
                continue;
            Thing *thing = &things->things[things->of[hits[ray].vertex / 3]];
            const int name = NameOf(snapshot, thing, hits[ray].vertex);
            where[name][0] = (int)floorf((thing->min[0] + thing->max[0]) / 2 / PC_BW_TILE);
            where[name][1] = (int)floorf((thing->min[2] + thing->max[2]) / 2 / PC_BW_TILE);
            for (int kind = 0; kind < KINDS; kind++)
                if (faults & 1u << kind) {
                    here[name][kind]++;
                    seen.met[kind]++;
                }
        }
    }
    for (u32 row = 0; row < seen.nameCount; row++)
        for (int kind = 0; kind < KINDS; kind++) {
            Named *named = &seen.named[row];
            if (!here[row][kind])
                continue;
            named->rays[kind] += here[row][kind];
            named->places[kind]++;
            if (here[row][kind] <= named->most[kind])
                continue;
            named->most[kind] = here[row][kind];
            named->x[kind] = x;
            named->z[kind] = z;
            named->facing[kind] = facing * 90;
            SDL_memcpy(named->at[kind], where[row], sizeof(where[row]));
        }
}

static void ReportLooks(u32 zone) {
    const double all = (double)SDL_max(seen.rays, (u64)1);
    SDL_Log("Battle world audit: hollow: zone %u: %u places, %llu rays: hollow %.3f%% black %.3f%% hanging %.3f%%",
            (unsigned)zone, (unsigned)seen.places, (unsigned long long)seen.rays, 100 * seen.met[HOLLOW] / all,
            100 * seen.met[BLACK] / all, 100 * seen.met[HANGING] / all);
    for (int kind = 0; kind < KINDS; kind++)
        for (u32 row = 0; row < seen.nameCount; row++) {
            const Named *named = &seen.named[row];
            if (named->rays[kind])
                SDL_Log("Battle world audit: thing:\t%u\t%s\t%s\t%u\t%u\t%u\t%d,%d facing %d, the thing at %d,%d",
                        (unsigned)zone, kinds[kind], named->label, (unsigned)named->rays[kind],
                        (unsigned)named->places[kind], (unsigned)named->most[kind], named->x[kind], named->z[kind],
                        named->facing[kind], named->at[kind][0], named->at[kind][1]);
        }
}
typedef struct {
    // Placed; not shown; of those, by the search alone; another place taken than the search's own first
    u32 places, lost, unfit, moved;
    // Taken at each of PcBwScales
    u32 scales[PC_BW_SCALES];
    u32 faults[PC_BW_FAULT_COUNT];
    double cost, milliseconds, slowest, hidden;
    struct {
        int x, z, facing;
    } examples[EXAMPLES];
} Tally;

static void Place(PcBwSnapshot *snapshot, Things *things, PcBwLayout *layout, int x, int z, int facing, Tally *tally) {
    PcBwPlacement place;
    PcBwVerdict first;
    u32 gone = 0, tries = 0;
    Uint64 start = SDL_GetPerformanceCounter();
    char why[640];
    bool stands = PcBwValidate_SettleScales(snapshot, layout, NULL, &place, &gone, &first, &tries, why, sizeof(why));
    double took = (double)(SDL_GetPerformanceCounter() - start) * 1000.0 / (double)SDL_GetPerformanceFrequency();
    // While what goes for this place is still gone
    if (stands && things->of)
        Look(snapshot, things, layout, &place, x, z, facing);
    for (u32 i = 0; i < snapshot->objectCount; i++)
        snapshot->objects[i].flags &= ~PC_BW_OBJECT_HIDDEN;
    PcBwRepair_Run(snapshot);
    tally->milliseconds += took;
    tally->slowest = SDL_max(tally->slowest, took);
    tally->places++;
    if (stands) {
        tally->cost += place.cost;
        tally->hidden += gone;
        tally->moved += tries > 1;
        for (u32 scale = 0; scale < PC_BW_SCALES; scale++)
            tally->scales[scale] += place.scale == PcBwScales[scale];
        return;
    }
    if (tally->lost < EXAMPLES) {
        tally->examples[tally->lost].x = x;
        tally->examples[tally->lost].z = z;
        tally->examples[tally->lost].facing = facing * 90;
    }
    tally->lost++;
    tally->unfit += !place.judged;
    // The commonest fault of what was refused stands for the place
    u32 most = 0;
    for (u32 fault = 1; fault < PC_BW_FAULT_COUNT; fault++)
        if (place.refused[fault] > place.refused[most])
            most = fault;
    tally->faults[most]++;
}

static void Report(u32 zone, const char *ground, const char *rule, bool trainer, const Tally *tally) {
    if (!tally->places)
        return;
    char why[256] = "", where[128] = "";
    for (u32 fault = 0; fault < PC_BW_FAULT_COUNT; fault++)
        if (tally->faults[fault])
            SDL_snprintf(why + SDL_strlen(why), sizeof(why) - SDL_strlen(why), " %s %u;", PcBwValidate_Name(fault),
                         (unsigned)tally->faults[fault]);
    for (u32 i = 0; i < SDL_min(tally->lost, EXAMPLES); i++)
        SDL_snprintf(where + SDL_strlen(where), sizeof(where) - SDL_strlen(where), " %d,%d,%d", tally->examples[i].x,
                     tally->examples[i].z, tally->examples[i].facing);
    u32 standing = tally->places - tally->lost;
    SDL_Log("Battle world audit: zone %u %s %s %s: %u places, %u on the game's background (%u found no place), %u moved to a "
            "later choice, %u/%u/%u at each scale, mean cost %.0f, %.2f objects left out, %.1f ms a battle (slowest %.1f);%s%s%s",
            (unsigned)zone, ground, rule, trainer ? "trainer" : "wild", (unsigned)tally->places, (unsigned)tally->lost,
            (unsigned)tally->unfit, (unsigned)tally->moved, (unsigned)tally->scales[0],
            (unsigned)tally->scales[1], (unsigned)tally->scales[2], standing ? tally->cost / standing : 0,
            standing ? tally->hidden / standing : 0, tally->milliseconds / tally->places, tally->slowest, why,
            tally->lost ? " at" : "", where);
}

void PcBattleWorld_Audit(void) {
    static const char *const rules[] = { "single", "double", "triple", "rotation" };
    static const char *const grounds[] = { "land", "water", "cave", "indoor" };
    Field *field = GSYS_GetField(g_GameSystem);
    FieldG3DMapper *mapper = Field_GetG3DMapper(field);
    MapMatrix *matrix = GetMapMatrixSystem(GSYS_GetGameData(g_GameSystem));
    const int how = SDL_atoi(SDL_getenv("POKEBW2_TEST_BATTLE_AUDIT"));
    const bool all = how == 2, every = how == 3, sparse = how == 4;
    const u32 zone = Field_GetPlayerStateZoneID(field);
    const VecFx32 home = mapper->playerPos;
    static Tally tallies[2][8];
    SDL_zeroa(tallies);
    SDL_zero(seen);
    u8 environment = PC_BW_LAND;
    const int cells = mapper->chunkSpan / 4096 / (CELL * PC_BW_TILE);
    // A zone with no encounter square at all is gone through a second time for its open ones
    for (int open = 0; open < 2 && !tallies[0][0].places && !tallies[1][0].places; open++)
        for (int cell = 0; cell < matrix->width * cells * matrix->height * cells; cell++) {
            const int column = cell % (matrix->width * cells), row = cell / (matrix->width * cells);
            const int chunk = row / cells * matrix->width + column / cells;
            if (matrix->zoneIds[chunk] != zone || matrix->chunkIds[chunk] == FIELD_CHUNK_DAT_NONE)
                continue;
            const VecFx32 middle = { (column * CELL + CELL / 2) * PC_BW_TILE * FX32_ONE, home.y,
                                     (row * CELL + CELL / 2) * PC_BW_TILE * FX32_ONE };
            FieldG3DMapper_SetPlayerPos(mapper, &middle);
            FieldG3DMapper_UpdateSync(mapper);
            const float at[3] = { middle.x / 4096.0f, middle.y / 4096.0f, middle.z / 4096.0f };
            const char *why;
            PcBwSnapshot *snapshot = PcBwCapture_Take(PC_BW_SINGLE, false, at, &why);
            if (!snapshot)
                continue;
            environment = snapshot->encounter.environment;
            bool seaward[PC_BW_BEARINGS];
            float seaLevel;
            PcBwSea_Level(snapshot);
            PcBwRepair_Run(snapshot);
            PcBwSea_Extend(snapshot, seaward, &seaLevel);
            Things things = { 0 };
            if (!FindThings(snapshot, &things))
                SDL_Log("Battle world audit: no memory to look at the places");
            // Textures are read anew with each snapshot
            seen.textureCount = 0;
            const PcBwGrid *grid = &snapshot->grid;
            for (int z = row * CELL; z < (row + 1) * CELL; z++)
                for (int x = column * CELL; x < (column + 1) * CELL; x++) {
                    PcBwEncounter *encounter = &snapshot->encounter;
                    const float place[3] = { (x + 0.5f) * PC_BW_TILE, 0, (z + 0.5f) * PC_BW_TILE };
                    const u8 tile = PcBwGrid_Tile(grid, place[0], place[2]), kind = tile & PC_BW_TILE_KIND;
                    if (sparse ? kind == PC_BW_WALL || kind == PC_BW_OUTSIDE || x % STRIDE != 2 || z % STRIDE != 2
                             : every ? !(tile & PC_BW_TILE_ENCOUNTER) || kind == PC_BW_WALL : open ? kind != PC_BW_FLOOR || (x + z * 2) % 7
                             : !(tile & PC_BW_TILE_ENCOUNTER) || kind == PC_BW_WALL || (x + z * 2) % 3)
                        continue;
                    const bool water = kind == PC_BW_WATER;
                    SDL_memcpy(encounter->player, place, sizeof(place));
                    encounter->player[1] = PcBwGrid_Height(grid, place[0], place[2], at[1]);
                    encounter->environment = water ? PC_BW_SURF : environment == PC_BW_SURF ? PC_BW_LAND : environment;
                    for (u32 turn = 0; turn < (sparse ? 4 : every ? 32 : 8); turn++) {
                        // Sparse: a wild and a trainer's single in turn, facing each way
                        const u32 variant = sparse ? turn & 1 : turn & 7;
                        // Nothing on the water is met two at a time
                        if (!all && (variant > 2 || (water && variant == 2)))
                            continue;
                        const int facing = sparse ? (int)turn : (x / 3 + z + (int)turn / 8) & 3;
                        encounter->facing = facing * SDL_PI_F / 2;
                        PcBwLayout layout;
                        PcBwLayout_For(&layout, variant / 2, variant & 1);
                        encounter->rule = (u8)(variant / 2);
                        encounter->trainer = variant & 1;
                        layout.bearsGround = PcBwOverride_Find(encounter).bearsGround;
                        Place(snapshot, &things, &layout, x, z, facing, &tallies[water][variant]);
                    }
                }
            FreeThings(&things);
            PcBwSnapshot_Free(snapshot);
        }
    FieldG3DMapper_SetPlayerPos(mapper, &home);
    FieldG3DMapper_UpdateSync(mapper);
    for (u32 water = 0; water < 2; water++)
        for (u32 variant = 0; variant < 8; variant++)
            Report(zone, grounds[water ? PC_BW_SURF : environment & 3], rules[variant / 2], variant & 1, &tallies[water][variant]);
    ReportLooks(zone);
    SDL_Log("Battle world audit: zone %u done", (unsigned)zone);
}
