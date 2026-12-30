// The dead trees of the Giant Chasm. The field gives each a trunk of four sides, and boughs and roots that are flat pictures,
// which a battle's low camera sees as splinters in the air. In a battle each is made anew as one body: a round trunk along the
// same line, brought down to the ground, boughs that grow out of its middle toward where they were painted and fork, and roots
// at the end that was torn out. All of it has the bark of the trunk's own picture, its light column up. This comes after the
// place is found, and has no part in finding it.
#include "shapes.h"
#include <SDL3/SDL.h>
#include <math.h>

// In map units from the battle: past the first the trees stay as they are, and past the second they have fewer parts
static const float reach = 22 * PC_BW_TILE, fine = 8 * PC_BW_TILE;

enum { MOST_RINGS = 10, MOST_CORNERS = 64, SAMPLES = 3, MOST_POINTS = (MOST_RINGS - 1) * SAMPLES + 1, MOST_SIDES = 10 };
typedef struct {
    PcBwSnapshot *snapshot;
    PcGxVertex paint;
    // Where what is by chance follows from
    float seed[2];
    u32 purpose;
    bool near;
} Wood;
// A triangle of a tree, by its place in the list, and which tree it is of
typedef struct {
    u32 vertex, tree;
    PcGxVertex t[3];
    float min[3], max[3];
} Piece;
typedef struct {
    Piece *items;
    u32 count, room;
} Pieces;
typedef struct {
    // From the end by the roots to the top: the middle of the trunk, and how thick it is
    float at[MOST_RINGS][3], thick[MOST_RINGS];
    u32 count;
    // How far its roots go, 0 for one that is still in the ground
    float roots;
    PcGxVertex paint;
} Tree;

static float Chance(Wood *wood, float from, float to) {
    return from + PcBwShape_Chance(wood->seed[0], wood->seed[1], wood->purpose++) * (to - from);
}

static float Distance(const float a[3], const float b[3]) {
    return sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]) + (a[2] - b[2]) * (a[2] - b[2]));
}

static void Unit(float way[3]) {
    const float length = sqrtf(way[0] * way[0] + way[1] * way[1] + way[2] * way[2]);
    for (int i = 0; i < 3 && length > 1e-5f; i++)
        way[i] /= length;
}

static void Cross(const float a[3], const float b[3], float out[3]) {
    for (int i = 0; i < 3; i++)
        out[i] = a[(i + 1) % 3] * b[(i + 2) % 3] - a[(i + 2) % 3] * b[(i + 1) % 3];
}

static float Ground(const Wood *wood, const float at[3]) {
    return PcBwGrid_Height(&wood->snapshot->grid, at[0], at[2], at[1]);
}

// A round length of wood through a row of points, closed at both ends
static void Round(Wood *wood, const float (*at)[3], const float *thick, u32 count, u32 sides) {
    // Texels to a map unit along the trunk in the field's own model, and the bark's columns
    static const float grain = 1.7f, middle = 5.5f, half = 5.2f;
    PcBwCorner before[MOST_SIDES + 1], now[MOST_SIDES + 1];
    float top[3] = { 0, 1, 0 }, along = Chance(wood, 0, 32);
    for (u32 i = 0; i < count; i++) {
        float way[3], side[3];
        for (int k = 0; k < 3; k++)
            way[k] = at[SDL_min(i + 1, count - 1)][k] - at[i ? i - 1 : 0][k];
        Unit(way);
        // Upright, any side does for its top
        if (!i && fabsf(way[1]) > 0.95f) {
            top[0] = 1;
            top[1] = 0;
        }
        const float leans = top[0] * way[0] + top[1] * way[1] + top[2] * way[2];
        for (int k = 0; k < 3; k++)
            top[k] -= way[k] * leans;
        Unit(top);
        Cross(way, top, side);
        along += i ? Distance(at[i], at[i - 1]) * grain : 0;
        for (u32 s = 0; s <= sides; s++) {
            const float part = 2.0f * (float)s / sides - 1, angle = part * SDL_PI_F;
            float normal[3];
            for (int k = 0; k < 3; k++) {
                normal[k] = cosf(angle) * top[k] + sinf(angle) * side[k];
                now[s].at[k] = at[i][k] + normal[k] * thick[i];
            }
            now[s].uv[0] = middle + half * part;
            now[s].uv[1] = along;
            now[s].light = PcBwShape_Light(normal);
        }
        for (u32 s = 0; i && s < sides; s++)
            PcBwShape_Face(wood->snapshot, &wood->paint, (PcBwCorner[4]){ before[s], before[s + 1], now[s + 1], now[s] }, 4);
        if ((!i || i == count - 1) && thick[i] > 0.2f)
            PcBwShape_Face(wood->snapshot, &wood->paint, now, sides);
        SDL_memcpy(before, now, sizeof(before));
    }
}

// A bough or a root: crooked, thinner toward its end, never under the ground, and forked so many times
static void Bough(Wood *wood, const float from[3], const float to[3], float thick, u32 forks) {
    enum { POINTS = 6 };
    // A twig has fewer bends, and fewer sides
    const u32 points = thick > 0.6f && wood->near ? POINTS : 4;
    float at[POINTS][3], wide[POINTS], way[3] = { to[0] - from[0], to[1] - from[1], to[2] - from[2] }, side[3], up[3];
    const float length = Distance(from, to);
    if (length < 0.5f)
        return;
    Unit(way);
    Cross(way, fabsf(way[1]) > 0.9f ? (const float[3]){ 1, 0, 0 } : (const float[3]){ 0, 1, 0 }, side);
    Unit(side);
    Cross(side, way, up);
    // One long bend, and a crook at each point
    const float bend[2] = { Chance(wood, -0.16f, 0.16f), Chance(wood, -0.05f, 0.15f) };
    for (u32 i = 0; i < points; i++) {
        const float part = (float)i / (points - 1), bow = 4 * part * (1 - part);
        const float crook = i && i < points - 1 ? 0.045f : 0, x = bend[0] * bow + Chance(wood, -crook, crook), y = bend[1] * bow + Chance(wood, -crook, crook);
        wide[i] = thick * powf(1 - part, 0.8f) + 0.14f;
        for (int k = 0; k < 3; k++)
            at[i][k] = from[k] + (way[k] * part + side[k] * x + up[k] * y) * length;
        if (i)
            at[i][1] = fmaxf(at[i][1], Ground(wood, at[i]) + wide[i] * 0.6f);
    }
    Round(wood, at, wide, points, thick > 0.6f && wood->near ? 5 : 3);
    for (u32 i = 0; i < 2 && forks && wood->near; i++) {
        const u32 out = points / 2 - 1 + i;
        const float spread = (i ? -1.0f : 1.0f) * (bend[0] > 0 ? -1.0f : 1.0f) * Chance(wood, 0.55f, 0.85f), rise = Chance(wood, -0.15f, 0.45f);
        const float goes = length * Chance(wood, 0.30f, 0.46f);
        float end[3];
        for (int k = 0; k < 3; k++)
            end[k] = at[out][k] + (way[k] * 0.8f + side[k] * spread + up[k] * rise) * goes;
        Bough(wood, at[out], end, wide[out] * 0.72f, forks - 1);
    }
}

// The trunk's line drawn through its rings, so that it bends and does not break
static u32 Smooth(Wood *wood, const Tree *tree, float (*at)[3], float *thick) {
    u32 count = 0;
    for (u32 i = 0; i + 1 < tree->count; i++)
        for (u32 step = 0; step < SAMPLES + (i + 2 == tree->count); step++) {
            const float t = (float)step / SAMPLES;
            const float *p[4] = { tree->at[i ? i - 1 : 0], tree->at[i], tree->at[i + 1], tree->at[SDL_min(i + 2, tree->count - 1)] };
            for (int k = 0; k < 3; k++)
                at[count][k] = 0.5f * (2 * p[1][k] + (p[2][k] - p[0][k]) * t + (2 * p[0][k] - 5 * p[1][k] + 4 * p[2][k] - p[3][k]) * t * t +
                                       (3 * p[1][k] - p[0][k] - 3 * p[2][k] + p[3][k]) * t * t * t);
            thick[count] = (tree->thick[i] + (tree->thick[i + 1] - tree->thick[i]) * t) * Chance(wood, 0.92f, 1.08f);
            count++;
        }
    thick[count - 1] = fmaxf(thick[count - 1], 0.15f);
    return count;
}

// The end that was torn out of the ground, or stands in it
static void Roots(Wood *wood, const Tree *tree) {
    const float *end = tree->at[0], thick = tree->thick[0], ground = Ground(wood, end);
    float out[3] = { end[0] - tree->at[1][0], end[1] - tree->at[1][1], end[2] - tree->at[1][2] }, side[3], up[3];
    Unit(out);
    if (!tree->roots) {
        // In the ground, only the tops of the nearest show
        const u32 count = wood->near ? 6 : 4;
        const float turn = Chance(wood, 0, 2 * SDL_PI_F);
        for (u32 i = 0; i < count; i++) {
            const float angle = turn + 2 * SDL_PI_F * (i + Chance(wood, -0.25f, 0.25f)) / count, far = thick * Chance(wood, 1.7f, 2.9f);
            const float from[3] = { end[0], ground + thick * 0.55f, end[2] }, to[3] = { end[0] + cosf(angle) * far, ground - 0.4f, end[2] + sinf(angle) * far };
            Bough(wood, from, to, thick * 0.42f, 0);
        }
        return;
    }
    Cross(out, fabsf(out[1]) > 0.9f ? (const float[3]){ 1, 0, 0 } : (const float[3]){ 0, 1, 0 }, side);
    Unit(side);
    Cross(side, out, up);
    // The trunk widens into them
    float at[5][3];
    const float wide[5] = { thick * 0.95f, thick * 1.2f, thick * 1.65f, thick * 1.5f, thick * 0.5f }, along[5] = { -4.5f, -1.5f, 1, 2.6f, 3.6f };
    for (int i = 0; i < 5; i++)
        for (int k = 0; k < 3; k++)
            at[i][k] = end[k] + out[k] * along[i];
    Round(wood, at, wide, 5, wood->near ? 9 : 6);
    const u32 count = wood->near ? 11 : 6;
    const float turn = Chance(wood, 0, 2 * SDL_PI_F);
    for (u32 i = 0; i < count; i++) {
        // Of no two lengths alike: a long one, a short one, and some that curl on past the end
        const float angle = turn + 2.39996f * i, x = cosf(angle), y = sinf(angle), far = tree->roots * (i % 3 ? Chance(wood, 0.40f, 0.68f) : Chance(wood, 0.8f, 1.05f));
        const float on = far * Chance(wood, -0.15f, 0.55f), rim = thick * 0.8f;
        float from[3], to[3];
        for (int k = 0; k < 3; k++) {
            from[k] = end[k] + out[k] * 1.2f + (side[k] * x + up[k] * y) * rim;
            to[k] = from[k] + (side[k] * x + up[k] * y) * far + out[k] * on;
        }
        Bough(wood, from, to, thick * (i % 3 ? 0.30f : 0.46f), i % 3 ? 1 : 2);
    }
}

// The ends come down to the ground where they are near it, and the trunk between them with them
static void Settle(const Wood *wood, Tree *tree) {
    float drops[2];
    for (int i = 0; i < 2; i++) {
        const u32 ring = i ? tree->count - 1 : 0;
        const float over = tree->at[ring][1] - tree->thick[ring] * 0.7f - Ground(wood, tree->at[ring]);
        // A torn-out end is held up by its roots
        drops[i] = (!i && tree->roots) || over < 0 || over > 12 ? 0 : over;
    }
    for (u32 i = 0; i < tree->count; i++) {
        const float part = (float)i / (tree->count - 1);
        tree->at[i][1] -= drops[0] + (drops[1] - drops[0]) * part;
        tree->at[i][1] = fmaxf(tree->at[i][1], Ground(wood, tree->at[i]) + tree->thick[i] * 0.6f);
    }
}

static bool SameCorner(const float a[4], const float b[4]) {
    return fabsf(a[0] - b[0]) < 0.3f && fabsf(a[1] - b[1]) < 0.3f && fabsf(a[2] - b[2]) < 0.3f;
}

// Whether two triangles are near enough to share a corner
static bool Beside(const Piece *a, const Piece *b) {
    bool beside = true;
    for (int axis = 0; axis < 3 && beside; axis++)
        beside = a->min[axis] < b->max[axis] + 1 && a->max[axis] > b->min[axis] - 1;
    return beside;
}

// Reads a trunk's middle line from its triangles: the corners along whose edge the bark's row does not change are one ring
// of it. False where they are not a row of rings
static bool ReadTrunk(const Pieces *trunks, u32 which, Tree *tree) {
    float corners[MOST_CORNERS][3];
    u32 ring[MOST_CORNERS], count = 0, rings[MOST_RINGS], ringCount = 0;
    bool joined[MOST_CORNERS][MOST_CORNERS] = { 0 };
    for (int pass = 0; pass < 2; pass++)
        for (u32 i = 0; i < trunks->count; i++) {
            const Piece *piece = &trunks->items[i];
            if (piece->tree != which)
                continue;
            u32 at[3];
            for (int c = 0; c < 3; c++) {
                for (at[c] = 0; at[c] < count && !SameCorner(corners[at[c]], piece->t[c].clip); at[c]++) { }
                if (at[c] < count)
                    continue;
                if (count == MOST_CORNERS)
                    return false;
                SDL_memcpy(corners[count], piece->t[c].clip, sizeof(corners[0]));
                ring[count] = count;
                count++;
            }
            for (int c = 0; c < 3; c++) {
                const u32 a = at[c], b = at[(c + 1) % 3], from = ring[a], to = ring[b];
                const bool same = fabsf(piece->t[c].uv[1] - piece->t[(c + 1) % 3].uv[1]) < 3;
                for (u32 k = 0; !pass && same && k < count; k++)
                    if (ring[k] == from)
                        ring[k] = to;
                if (pass && !same)
                    joined[ring[a]][ring[b]] = joined[ring[b]][ring[a]] = true;
            }
            tree->paint = piece->t[0];
        }
    // Begins at an end: a ring with one neighbour
    u32 at = MOST_CORNERS, before = MOST_CORNERS;
    for (u32 i = 0; i < count && at == MOST_CORNERS; i++) {
        u32 next = 0;
        for (u32 k = 0; k < count; k++)
            next += joined[i][k];
        if (next == 1)
            at = i;
    }
    while (at < MOST_CORNERS && ringCount < MOST_RINGS) {
        rings[ringCount++] = at;
        u32 next = MOST_CORNERS;
        for (u32 k = 0; k < count; k++)
            if (joined[at][k] && k != before && k != at)
                next = k;
        before = at;
        at = next;
    }
    if (ringCount < 3 || at < MOST_CORNERS)
        return false;
    tree->count = ringCount;
    for (u32 i = 0; i < ringCount; i++) {
        float sum[3] = { 0 }, wide = 0;
        u32 have = 0;
        for (u32 k = 0; k < count; k++)
            for (int axis = 0; axis < 3 && ring[k] == rings[i]; axis++) {
                sum[axis] += corners[k][axis];
                have += !axis;
            }
        for (int axis = 0; axis < 3; axis++)
            tree->at[i][axis] = sum[axis] / have;
        for (u32 k = 0; k < count; k++)
            wide += ring[k] == rings[i] ? Distance(corners[k], tree->at[i]) / have : 0;
        tree->thick[i] = wide;
    }
    // From the thick end to the thin one
    for (u32 i = 0; tree->thick[0] < tree->thick[ringCount - 1] && i < ringCount / 2; i++) {
        const u32 other = ringCount - 1 - i;
        float swap[3];
        SDL_memcpy(swap, tree->at[i], sizeof(swap));
        SDL_memcpy(tree->at[i], tree->at[other], sizeof(swap));
        SDL_memcpy(tree->at[other], swap, sizeof(swap));
        swap[0] = tree->thick[i];
        tree->thick[i] = tree->thick[other];
        tree->thick[other] = swap[0];
    }
    return true;
}

// The nearest place on a trunk's line, how far that is, and how thick the trunk is there
static float Nearest(const Tree *tree, const float at[3], float place[3], float *thick) {
    float best = 1e30f;
    for (u32 i = 0; i + 1 < tree->count; i++) {
        const float *a = tree->at[i], *b = tree->at[i + 1];
        const float way[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }, length = way[0] * way[0] + way[1] * way[1] + way[2] * way[2];
        const float t = SDL_clamp(((at[0] - a[0]) * way[0] + (at[1] - a[1]) * way[1] + (at[2] - a[2]) * way[2]) / SDL_max(length, 1e-4f), 0.0f, 1.0f);
        const float here[3] = { a[0] + way[0] * t, a[1] + way[1] * t, a[2] + way[2] * t }, away = Distance(here, at);
        if (away < best) {
            best = away;
            SDL_memcpy(place, here, sizeof(here));
            *thick = tree->thick[i] + (tree->thick[i + 1] - tree->thick[i]) * t;
        }
    }
    return best;
}

static bool Keep(Pieces *pieces, u32 vertex, const PcGxVertex *t) {
    if (pieces->count == pieces->room) {
        const u32 room = pieces->room ? pieces->room * 2 : 256;
        Piece *grown = SDL_realloc(pieces->items, room * sizeof(*grown));
        if (!grown)
            return false;
        pieces->items = grown;
        pieces->room = room;
    }
    Piece *piece = &pieces->items[pieces->count];
    *piece = (Piece){ .vertex = vertex, .tree = pieces->count };
    SDL_memcpy(piece->t, t, sizeof(piece->t));
    for (int axis = 0; axis < 3; axis++) {
        piece->min[axis] = fminf(t[0].clip[axis], fminf(t[1].clip[axis], t[2].clip[axis]));
        piece->max[axis] = fmaxf(t[0].clip[axis], fmaxf(t[1].clip[axis], t[2].clip[axis]));
    }
    pieces->count++;
    return true;
}

// Where the boughs and twigs are painted, in texels: from where, and to where
typedef struct {
    float from[2], to[2];
} Line;
static const Line boughs[] = { { { 12, 18 }, { 25, 5 } }, { { 12, 29 }, { 28, 18 } } }, twigs[] = { { { 2, 29 }, { 8, 2 } }, { { 19, 29 }, { 28, 4 } } };

// Where a painted line lies in the map. False if it is on the other half of its picture
static bool Painted(const PcGxVertex t[3], const Line *line, float from[3], float to[3]) {
    PcBwCard card;
    if (!PcBwCard_Read(t, &card))
        return false;
    float shift[2], side[3];
    for (int i = 0; i < 2; i++)
        shift[i] = floorf((card.from[i] + card.to[i]) / 64) * 32;
    const float u = line->from[0] * 0.6f + line->to[0] * 0.4f + shift[0], v = line->from[1] * 0.6f + line->to[1] * 0.4f + shift[1];
    for (int c = 0; c < 3; c++) {
        const float *a = t[c].uv, *b = t[(c + 1) % 3].uv;
        side[c] = (b[0] - a[0]) * (v - a[1]) - (b[1] - a[1]) * (u - a[0]);
    }
    PcBwCard_At(&card, line->from[0] + shift[0], line->from[1] + shift[1], from);
    PcBwCard_At(&card, line->to[0] + shift[0], line->to[1] + shift[1], to);
    return (side[0] >= 0 && side[1] >= 0 && side[2] >= 0) || (side[0] <= 0 && side[1] <= 0 && side[2] <= 0);
}

static void Start(Wood *wood, const PcBwPlacement *place, const PcGxVertex *paint, const float at[3]) {
    wood->paint = *paint;
    wood->seed[0] = at[0];
    wood->seed[1] = at[2];
    wood->purpose = 300;
    wood->near = hypotf(at[0] - place->x, at[2] - place->z) < fine;
}

// Whether a texture's name is one of the chasm's
static bool IsDead(const char *name) {
    return *name == 'o' && !SDL_strncmp(name, "out52_", 6);
}

void PcBwDeadwood_Stand(PcBwSnapshot *snapshot, const PcBwPlacement *place) {
    Pieces trunks = { 0 }, cards = { 0 }, stars = { 0 }, lying = { 0 };
    const u32 first = snapshot->vertexCount;
    u32 names = 0;
    while (names < snapshot->textureNameCount && !IsDead(snapshot->textureNames[names].name))
        names++;
    if (names == snapshot->textureNameCount)
        return;
    u32 texture = 0;
    const char *name = PcBwSnapshot_TextureName(snapshot, texture);
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount && !(object->flags & PC_BW_OBJECT_HIDDEN); v += 3) {
            const PcGxVertex *t = &snapshot->vertices[v];
            if (t->texture != texture) {
                texture = t->texture;
                name = PcBwSnapshot_TextureName(snapshot, texture);
            }
            if (!IsDead(name) || hypotf(t->clip[0] - place->x, t->clip[2] - place->z) > reach + 48)
                continue;
            const float wide = fmaxf(t[0].uv[0], fmaxf(t[1].uv[0], t[2].uv[0])) - fminf(t[0].uv[0], fminf(t[1].uv[0], t[2].uv[0]));
            if (!SDL_strcmp(name, "out52_touboku") || !SDL_strcmp(name, "out52_toubok2"))
                Keep(wide < 18 ? &trunks : &cards, v, t);
            else if (!SDL_strcmp(name, "out52_ne"))
                Keep(&stars, v, t);
            else if (!SDL_strcmp(name, "out52_eda"))
                Keep(&lying, v, t);
        }
    }
    if (!trunks.count && !lying.count) {
        SDL_free(cards.items);
        SDL_free(stars.items);
        return;
    }
    // Triangles that share a corner are one trunk
    for (u32 i = 0; i < trunks.count; i++)
        for (u32 before = 0; before < i; before++) {
            const u32 from = trunks.items[before].tree, to = trunks.items[i].tree;
            if (from == to || !Beside(&trunks.items[before], &trunks.items[i]))
                continue;
            bool touch = false;
            for (int c = 0; c < 9 && !touch; c++)
                touch = SameCorner(trunks.items[i].t[c / 3].clip, trunks.items[before].t[c % 3].clip);
            for (u32 member = 0; touch && member <= i; member++)
                if (trunks.items[member].tree == from)
                    trunks.items[member].tree = to;
        }
    bool *gone = first ? SDL_calloc(first, sizeof(*gone)) : NULL;
    Wood wood = { .snapshot = snapshot };
    u32 made = 0;
    for (u32 which = 0; gone && which < trunks.count; which++) {
        Tree tree = { 0 };
        if (trunks.items[which].tree != which || !ReadTrunk(&trunks, which, &tree) ||
            hypotf(tree.at[0][0] - place->x, tree.at[0][2] - place->z) > reach)
            continue;
        for (u32 i = 0; i < trunks.count; i++)
            if (trunks.items[i].tree == which)
                gone[trunks.items[i].vertex] = true;
        for (u32 i = 0; i < stars.count; i++)
            for (int c = 0; c < 3; c++)
                if (Distance(stars.items[i].t[c].clip, tree.at[0]) < 26) {
                    gone[stars.items[i].vertex] = true;
                    tree.roots = 14;
                }
        // Before it settles, for its boughs' pictures are where the field has it
        const Tree was = tree;
        Start(&wood, place, &tree.paint, tree.at[0]);
        Settle(&wood, &tree);
        float at[MOST_POINTS][3], thick[MOST_POINTS];
        const u32 count = Smooth(&wood, &tree, at, thick);
        Round(&wood, at, thick, count, wood.near ? MOST_SIDES : 5);
        Roots(&wood, &tree);
        for (u32 i = 0; i < cards.count; i++) {
            // Its side by the trunk
            const PcGxVertex *t = cards.items[i].t;
            const PcGxVertex *by = t[0].uv[0] < t[1].uv[0] ? &t[0] : &t[1];
            by = t[2].uv[0] < by->uv[0] ? &t[2] : by;
            float on[3], here, spare[3];
            if (gone[cards.items[i].vertex] || Nearest(&was, by->clip, on, &here) > 9)
                continue;
            gone[cards.items[i].vertex] = true;
            for (u32 line = 0; line < SDL_arraysize(boughs); line++) {
                float from[3], to[3];
                if (!Painted(t, &boughs[line], from, to))
                    continue;
                Nearest(&was, from, on, &here);
                const float way[3] = { to[0] - on[0], to[1] - on[1], to[2] - on[2] };
                // From the same part of the trunk as it lies now
                Nearest(&tree, on, spare, &here);
                const float lift = Chance(&wood, 0, 0.25f) * sqrtf(way[0] * way[0] + way[2] * way[2]);
                const float end[3] = { spare[0] + way[0], spare[1] + way[1] + lift, spare[2] + way[2] };
                Bough(&wood, spare, end, SDL_clamp(here * 0.48f, 0.35f, 1.5f), here > 2 ? 2 : 1);
            }
        }
        made++;
    }
    for (u32 i = 0; gone && i < lying.count; i++) {
        const Piece *piece = &lying.items[i];
        if (hypotf(piece->t[0].clip[0] - place->x, piece->t[0].clip[2] - place->z) > reach)
            continue;
        gone[piece->vertex] = true;
        for (u32 line = 0; line < SDL_arraysize(twigs) && trunks.count; line++) {
            float from[3], to[3];
            if (!Painted(piece->t, &twigs[line], from, to))
                continue;
            Start(&wood, place, &trunks.items[0].t[0], from);
            from[1] = Ground(&wood, from) + 0.4f;
            Bough(&wood, from, to, 0.6f, 1);
        }
    }
    for (u32 i = 0; gone && i < snapshot->objectCount; i++) {
        PcBwObject *object = &snapshot->objects[i];
        u32 left = 0;
        for (u32 v = 0; v < object->vertexCount; v += 3) {
            const u32 size = SDL_min(object->vertexCount - v, 3u);
            if (gone[object->firstVertex + v])
                continue;
            if (left != v)
                SDL_memmove(&snapshot->vertices[object->firstVertex + left], &snapshot->vertices[object->firstVertex + v], size * sizeof(PcGxVertex));
            left += size;
        }
        object->vertexCount = left;
    }
    SDL_free(gone);
    SDL_free(trunks.items);
    SDL_free(cards.items);
    SDL_free(stars.items);
    SDL_free(lying.items);
    // Nothing else adds to the list meanwhile, so what was added is its end
    const u32 added = snapshot->vertexCount - first;
    PcBwObject *object = added ? PcBwSnapshot_AddObject(snapshot, PC_BW_TERRAIN, 0) : NULL;
    if (!object)
        return;
    object->firstVertex = first;
    object->vertexCount = added;
    object->flags = PC_BW_OBJECT_ADDED;
    SDL_Log("Battle world: %u dead trees were made anew, %u triangles", (unsigned)made, (unsigned)(added / 3));
}
