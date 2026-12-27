// A tree made whole from its picture: a plain body, and over it skirts of leaves, each hanging over the next. The picture
// says how wide the tree is in each of its rows; assets/battle_world/repairs.tsv says in which of them its tiers end.
#include "shapes.h"
#include <SDL3/SDL.h>
#include <math.h>

// The leaves' picture is a stack of strips, one for each skirt: the rows of the tree's picture down to the tier's end, with
// their lower edge cut into leaves
enum { SIDES = 24, STRIP = 32, STRIPS = 8 };
SDL_COMPILE_TIME_ASSERT(strips, PC_BW_TIERS <= STRIPS);

typedef struct {
    // Over the foot, and its size
    float y, radius;
    // The row and how far from the axis it is painted from, and how much light there is
    float v, reach, light;
    // How much nearer to the axis every other corner is, as a share: between two roots
    float gap;
} Ring;

typedef struct {
    PcBwSnapshot *snapshot;
    PcGxVertex paint;
    const PcBwTree *tree;
    u32 sides, sweeps;
    float turn;
    PcBwCorner last[SIDES + 1];
    Ring over;
    bool okay;
} Solid;

// One more ring round the axis, joined to the one before it unless something new begins there
static void Add(Solid *s, bool begins, const Ring *ring) {
    const PcBwTree *tree = s->tree;
    PcBwCorner row[SIDES + 1];
    const float slope[2] = { begins ? 1 : s->over.y - ring->y, begins ? 1 : ring->radius - s->over.radius };
    for (u32 side = 0; side <= s->sides; side++) {
        const float angle = s->turn + 2 * SDL_PI_F * (side % s->sides) / s->sides, radius = ring->radius * (side % 2 ? 1 - ring->gap : 1);
        const float normal[3] = { cosf(angle) * slope[0], slope[1], sinf(angle) * slope[0] };
        // The picture's middle there and back, so many times that its texels are as wide as they are high. Where only half a
        // tree is drawn, its trunk goes up through the leaves next to the axis: that part is passed over.
        const float along = fabsf(remainderf((float)(side * s->sweeps) / s->sides, 2));
        const float across = tree->half ? 0.45f + 0.5f * along : 1.6f * along - 0.8f;
        row[side] = (PcBwCorner){ { tree->foot[0] + cosf(angle) * radius, tree->foot[1] + ring->y, tree->foot[2] + sinf(angle) * radius },
                                  { tree->axis + across * ring->reach, ring->v },
                                  PcBwShape_Light(normal) * ring->light };
    }
    for (u32 side = 0; !begins && side < s->sides; side++) {
        const PcBwCorner face[4] = { s->last[side], s->last[side + 1], row[side + 1], row[side] };
        s->okay = s->okay && PcBwShape_Face(s->snapshot, &s->paint, face, 4);
    }
    SDL_memcpy(s->last, row, sizeof(row));
    s->over = *ring;
}

// How much higher, in rows, a tier ends at the picture's sides than in its middle: it is drawn as seen from above. The
// top of a tree and a round one's underside are not.
static float Arc(const PcBwTiers *tiers, u32 tier) {
    return !tier || (!tiers->pointed && tier + 1 == tiers->count) ? 0 : tiers->pointed ? 3 : 6;
}

u32 PcBwShape_Leaves(PcBwSnapshot *snapshot, u32 texture, float axis, const PcBwTiers *tiers) {
    // How many texels are cut from each column
    static const u8 blunt[8] = { 2, 1, 0, 0, 1, 2, 1, 0 }, spiky[8] = { 3, 2, 1, 0, 0, 1, 2, 3 };
    const u32 bits = PcBwTexels_Bits(texture), format = (texture >> 26) & 7, width = (u32)PcBwTexels_Width(texture), wide = width * bits / 8;
    u32 address;
    // One of the plain palette formats, whose first colour is clear
    if (format < 2 || format > 4 || !PcBwTexels_Room(snapshot, 0, wide * STRIP * STRIPS, &address))
        return 0;
    SDL_memset(snapshot->textures + address, 0, wide * STRIP * STRIPS);
    const u8 *picture = snapshot->textures + (texture & 0xffff) * 8;
    for (u32 tier = 0; tier < tiers->count; tier++)
        for (u32 y = 0; y < STRIP; y++)
            for (u32 x = 0; x < width; x++) {
                const float side = (x + 0.5f - axis) / fmaxf(axis, width - axis);
                const int row = (int)(tiers->lip[tier] - Arc(tiers, tier) * side * side) - STRIP + (int)y;
                const u32 at = x * bits / 8, shift = x * bits % 8, mask = (1u << bits) - 1;
                if (row >= (int)tiers->top && STRIP - y > (tiers->pointed ? spiky : blunt)[(x + tier * 3) % 8])
                    snapshot->textures[address + (tier * STRIP + y) * wide + at] |= (u8)((picture[(u32)row * wide + at] >> shift & mask) << shift);
            }
    // 256 rows, that end where they end
    return (texture & ~(0xffffu | 7u << 23 | 1u << 17 | 1u << 19)) | address / 8 | 5u << 23 | 1u << 29;
}

bool PcBwShape_Tree(PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwTree *tree) {
    const PcBwTiers *tiers = tree->tiers;
    const float *reach = tree->reach, *solid = tree->solid, wide = tree->across, tall = tree->down;
    const float bottom = (float)tree->bottom, last = tiers->lip[tiers->count - 1];
    Solid s = { .snapshot = snapshot, .paint = *paint, .tree = tree, .sides = 8, .sweeps = 4, .okay = true,
                .turn = PcBwShape_Chance(tree->foot[0], tree->foot[2], 0) * 2 * SDL_PI_F };
#define HIGH(row) ((bottom - (row)) * tall)
    // What the leaves hang on is dark, and shows only between them
    const float within = tree->leaves ? 0.72f : 1, dark = tree->leaves ? 0.7f : 1;
    for (u32 i = 0; i < tiers->count; i++) {
        const float from = i ? tiers->lip[i - 1] : tiers->top, to = tiers->lip[i];
        float most = 0;
        for (int row = (int)from; row <= (int)to; row++)
            most = fmaxf(most, reach[row]);
        if (!i)
            Add(&s, true, &(Ring){ HIGH(from), 0, from + 0.5f, 0.3f, dark, 0 });
        // The crown's underside, and every pointed tier, are widest at one end
        const bool under = i + 1 == tiers->count && !tiers->pointed;
        const float middle = (from + to) / 2, out = tiers->pointed ? most * 0.6f : under || tree->leaves ? reach[(int)middle] : most;
        Add(&s, false, &(Ring){ HIGH(middle), within * wide * out, middle, solid[(int)middle] * 0.7f, dark, 0 });
        Add(&s, false, &(Ring){ HIGH(to), within * wide * (under ? reach[(int)to] : most), to, solid[(int)to - 1] * 0.7f, dark, 0 });
        // Back under it, where the next one begins
        if (tiers->pointed)
            Add(&s, false, &(Ring){ HIGH(to) + tall, within * wide * most * 0.42f, to, solid[(int)to - 1] * 0.7f, dark * 0.75f, 0 });
    }
    // The trunk, from the crown to under the ground. Stubs of boughs and roots stand out of it in some pictures
    float stem = reach[tree->bottom - 2];
    for (int row = (int)last + 2; row < tree->bottom - 1; row++)
        stem = fminf(stem, fmaxf(reach[row], 1));
    Add(&s, false, &(Ring){ HIGH(last + 1), stem * wide * 0.92f, last + 2, stem * 0.75f, 0.80f, 0 });
    Add(&s, false, &(Ring){ 3 * tall, stem * wide, bottom - 4, stem * 0.75f, 1, 0 });
    Add(&s, false, &(Ring){ 0, stem * wide * 1.5f, bottom - 0.5f, stem * 0.75f, 0.95f, 0.32f });
    Add(&s, false, &(Ring){ -2, stem * wide * 1.5f, bottom - 0.5f, stem * 0.75f, 0.95f, 0.32f });
    s.okay = s.okay && PcBwShape_Face(snapshot, &s.paint, s.last, s.sides);

    s.paint.texture = tree->leaves;
    s.sides = SIDES;
    for (u32 tier = 0; tree->leaves && tier < tiers->count; tier++) {
        const float from = tier ? tiers->lip[tier - 1] : tiers->top, to = tiers->lip[tier], length = to - from, arc = Arc(tiers, tier);
        // Of the rows its lower half is painted with
        float most = 0, least = STRIP;
        for (int row = (int)fmaxf((from + to) / 2 - arc, tiers->top); row < (int)(to - arc); row++) {
            most = fmaxf(most, reach[row]);
            least = fminf(least, solid[row]);
        }
        // How many times its picture goes round, as near as the sides allow
        const float times = 2 * SDL_PI_F * most / (least * (tree->half ? 0.5f : 1.6f));
        s.sweeps = !tier ? tree->half ? 12 : 4 : times < 5 ? 4 : times < 8 ? 6 : 12;
        // From inside the skirt over it, out, and down: how many rows down, and how far out, as a share of the picture's
        // row there, or, for a pointed tree's cone, of the tier's widest
        const struct {
            float down, out, cone, light;
        } parts[3] = { { tier ? -2 : 0, 0.70f, 0.40f, tiers->pointed ? 0.5f : 0.66f },
                       { length * 0.45f, 0.97f, tier ? 0.75f : 0.5f, 0.95f },
                       { length + 1, 1.06f, 1.08f, 1.12f } };
        for (int part = 0; part < 3; part++) {
            const float row = from + parts[part].down;
            const int line = SDL_clamp((int)(row - arc * fmaxf(parts[part].down, 0) / length), (int)tiers->top, (int)(to - arc) - 1);
            const float radius = (tiers->pointed ? most * parts[part].cone : reach[line] * parts[part].out) * wide;
            // Short of the strip's end, or the next one would show as a line
            Add(&s, !part, &(Ring){ HIGH(row), tier || part ? radius : 0, (tier + 1) * STRIP - length + fminf(parts[part].down, length - 0.1f),
                                    fmaxf((tier ? least : solid[line]) - 0.5f, 0.3f), parts[part].light, 0 });
        }
    }
#undef HIGH
    return s.okay;
}
