// A tree made whole from its picture: tiers of boughs, each hanging over the next, on a trunk that widens at the roots.
// The picture says how far each tier reaches; assets/battle_world/repairs.tsv says in which of its rows they end.
#include "shapes.h"
#include <SDL3/SDL.h>
#include <math.h>

enum { SIDES = 48 };

typedef struct {
    // Over the foot, and its size where a bough is at its fullest
    float y, radius;
    // Between two boughs: how much nearer to the trunk, as a share of the radius, and how much higher
    float gap, rise;
    // The picture's row, how far from the axis the picture goes, and how much light there is
    float v, reach, light;
} Ring;

typedef struct {
    PcBwSnapshot *snapshot;
    const PcGxVertex *paint;
    const PcBwTree *tree;
    u32 sides, boughs, tier;
    float turn, sag;
    // How much of the picture next to the axis is passed over, as a share: where only half a tree is drawn, its trunk
    // goes up through the leaves there
    float inner;
    PcBwCorner last[SIDES + 1];
    Ring over;
    bool begun, okay;
} Solid;

// One more ring round the axis, joined to the one before it
static void Add(Solid *s, const Ring *shape) {
    const PcBwTree *tree = s->tree;
    Ring plain = *shape;
    if (tree->detail == PC_BW_TREE_PLAIN)
        plain.gap = plain.rise = 0;
    const Ring *ring = &plain;
    PcBwCorner row[SIDES + 1];
    const float slope[2] = { s->begun ? s->over.y - ring->y : 1, s->begun ? ring->radius - s->over.radius : 1 };
    for (u32 side = 0; side <= s->sides; side++) {
        const u32 k = side % s->sides;
        const u32 step = k * s->boughs, bough = step / s->sides;
        // Each tier's boughs hang between those of the one over it
        const float angle = s->turn + 2 * SDL_PI_F * k / s->sides + (ring->gap > 0 ? s->tier % 2 * SDL_PI_F / s->boughs : 0);
        // 0 in the middle of a bough, 1 between two
        const float along = (float)(step % s->sides) / s->sides;
        const float across = 2 * along - 1, off = fabsf(across);
        const float between = tree->tiers->pointed ? off : 1 - SDL_sqrtf(1 - off * off);
        // Each bough is a little longer or shorter than the next, and hangs a little lower or higher
        const float own = ring->gap > 0 ? (PcBwShape_Chance(tree->foot[0] + bough, tree->foot[2], 3 + s->tier) - 0.5f) * (1 - between) : 0;
        const float radius = ring->radius * (1 - ring->gap * between + 0.16f * own);
        // A round bough turns away from the light to either side by itself
        const float faces = angle + (ring->gap > 0 && !tree->tiers->pointed ? across * 0.9f : 0);
        const float normal[3] = { cosf(faces) * slope[0], slope[1], sinf(faces) * slope[0] };
        // The picture once over each half: from its left edge to its right one, and back. Its tiers are drawn as they
        // look from above, lower in the middle than at the sides.
        const float wave = 1 - fabsf(remainderf(4.0f * side / s->sides, 4));
        row[side] = (PcBwCorner){ { tree->foot[0] + cosf(angle) * radius, tree->foot[1] + ring->y + ring->rise * (between + 0.7f * own),
                                    tree->foot[2] + sinf(angle) * radius },
                                  { tree->axis + (s->inner > 0 ? s->inner + (1 - s->inner) * (0.5f + 0.5f * wave) : wave) * ring->reach, ring->v - s->sag * wave * wave },
                                  PcBwShape_Light(normal) * ring->light * (1 - (ring->gap > 0 ? (tree->tiers->pointed ? 0.16f : 0.30f) * between : 0)) };
    }
    for (u32 side = 0; s->begun && side < s->sides; side++) {
        const PcBwCorner face[4] = { s->last[side], s->last[side + 1], row[side + 1], row[side] };
        s->okay = s->okay && PcBwShape_Face(s->snapshot, s->paint, face, 4);
    }
    if (!s->begun)
        s->okay = PcBwShape_Face(s->snapshot, s->paint, row, s->sides);
    SDL_memcpy(s->last, row, sizeof(row));
    s->over = *ring;
    s->begun = true;
}

bool PcBwShape_Tree(PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwTree *tree) {
    const PcBwTiers *tiers = tree->tiers;
    const u32 last = tiers->count - 1;
    const bool near = tree->detail == PC_BW_TREE_NEAR;
    Solid s = { .snapshot = snapshot, .paint = paint, .tree = tree, .boughs = tiers->pointed ? 9 : 8,
                .turn = PcBwShape_Chance(tree->foot[0], tree->foot[2], 0) * 2 * SDL_PI_F };
    s.sides = tree->detail == PC_BW_TREE_PLAIN ? 8 : s.boughs * (near ? 2 : 1) * (tiers->pointed ? 2 : 3);
    const float *reach = tree->reach, *solid = tree->solid, wide = tree->across, tall = tree->down;
    const float bottom = (float)tree->bottom, dark = tiers->lip[last] - 2;
    float under = 0;
    s.inner = tree->half ? 0.5f : 0;
#define HIGH(row) ((bottom - (row)) * tall)
    for (u32 i = 0; i <= last; i++) {
        const float from = i ? tiers->lip[i - 1] : tiers->top, to = tiers->lip[i], height = HIGH(from) - HIGH(to);
        float most = 0;
        for (int row = (int)from; row <= (int)to; row++)
            most = fmaxf(most, reach[row]);
        const float full = most * wide;
        s.sag = tree->tiers->pointed ? 1 : i ? 4 : 1;
        s.tier = i;
        // A round tree's last tier is the crown's underside, as the picture has it
        if (i == last && !tree->tiers->pointed) {
            for (int step = 0; step < 4; step++) {
                if (!near && step % 2)
                    continue;
                static const float along[4] = { 0.25f, 0.55f, 0.8f, 1 };
                const float row = from + (to - from) * along[step];
                Add(&s, &(Ring){ HIGH(row), reach[(int)row] * wide * 0.96f, step < 2 ? tiers->gap * 0.5f : 0, 0, row,
                                 solid[(int)row] * 0.8f, 0.86f - 0.05f * step });
            }
            continue;
        }
        // How far down the tier, how far out, and how deep it is between the boughs, each as a share
        static const float round[4][3] = { { 0, 0, 0 }, { 0.20f, 0.70f, 0.5f }, { 0.58f, 1.04f, 0.9f }, { 0.92f, 0.98f, 1 } };
        static const float dome[4][3] = { { 0, 0.15f, 0 }, { 0.14f, 0.55f, 0 }, { 0.48f, 0.92f, 0.5f }, { 0.92f, 1, 1 } };
        static const float spiky[4][3] = { { 0, 0, 0 }, { 0.40f, 0.38f, 0.4f }, { 0.75f, 0.76f, 0.8f }, { 1, 1, 1 } };
        for (int step = i ? 1 : 0; step < 4; step++) {
            // Further off the fullest part and the ends are enough
            if (!near && step == (tree->tiers->pointed ? 2 : 1))
                continue;
            const float *p = tree->tiers->pointed ? spiky[step] : i ? round[step] : dome[step];
            // Only what is drawn: the picture is clear beside the crown
            const float row = from + (to - from) * p[0] + 0.5f;
            const int line = (int)row;
            const float drawn = fminf(solid[line], solid[(int)fmaxf(row - s.sag, tiers->top)]);
            // A round tree ends in a dome, as wide in each row as the picture has it
            const float radius = !i && !tree->tiers->pointed && step < 3 ? fmaxf(reach[line] * wide, full * p[1]) : under + (full - under) * p[1];
            Add(&s, &(Ring){ HIGH(from) - height * p[0], radius + (i || step ? 0 : 0.05f * full), tiers->gap * p[2],
                             height * p[2] * p[2] * (tree->tiers->pointed ? 0.15f : 0.26f), row,
                             fmaxf(drawn * 0.8f - 0.5f, 0.3f), i && step == 1 ? 0.84f : 1 });
        }
        // A round bough curls under
        if (!tree->tiers->pointed && near)
            Add(&s, &(Ring){ HIGH(to) - height * 0.02f, full * 0.86f, tiers->gap, height * 0.26f, to, fmaxf(solid[(int)to - 2] * 0.72f - 0.5f, 0.3f), 0.84f });
        // Back under the boughs, where the next tier begins
        under = full * (tree->tiers->pointed ? 0.42f : 0.74f);
        s.sag = 0;
        Add(&s, &(Ring){ HIGH(to) + height * 0.22f, under, 0, 0, dark, solid[(int)dark] * 0.5f, 0.72f });
    }
    // The trunk, from inside the crown to under the ground
    s.sag = 0;
    s.inner = 0;
    const float begins = tiers->lip[last] + 1;
    // Stubs of boughs and roots stand out of it in some pictures
    float stem = reach[tree->bottom - 2];
    for (int row = (int)begins + 1; row < tree->bottom - 1; row++)
        stem = fminf(stem, fmaxf(reach[row], 1));
    Add(&s, &(Ring){ HIGH(begins) + (tree->tiers->pointed ? tall : 0), stem * wide * 0.92f, 0, 0, begins + 1, stem * 0.75f, 0.80f });
    Add(&s, &(Ring){ HIGH(bottom) + 3 * tall, stem * wide, 0, 0, bottom - 4, stem * 0.75f, 1 });
    Add(&s, &(Ring){ 0, stem * wide * 1.5f, 0.32f, 0, bottom - 0.5f, stem * 0.75f, 0.95f });
    Add(&s, &(Ring){ -2, stem * wide * 1.5f, 0.32f, 0, bottom - 0.5f, stem * 0.75f, 0.95f });
#undef HIGH
    return s.okay && PcBwShape_Face(snapshot, paint, s.last, s.sides);
}
