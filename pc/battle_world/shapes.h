#ifndef POKEBW2_PC_BATTLE_WORLD_SHAPES_H
#define POKEBW2_PC_BATTLE_WORLD_SHAPES_H

// What the battle's map is mended with: solid bodies, made here and painted with the pictures that lie in the battle's
// own copy of the texture memory.
//   texels.c   reads those pictures, and finds room for one more
//   shapes.c   the bodies
//   trees.c    a tree
//   rebuild.c  which thing of the map becomes which body (repair.c reads the table)

#include "world.h"

// texels.c. A picture is named by the texture word of a vertex drawn with it.
u32 PcBwTexels_Bits(u32 texture);
u32 PcBwTexels_Bytes(u32 texture);
static inline int PcBwTexels_Width(u32 texture) {
    return 8 << ((texture >> 20) & 7);
}
static inline int PcBwTexels_Height(u32 texture) {
    return 8 << ((texture >> 23) & 7);
}
// How opaque a texel is, 0 to 255. Outside the picture it repeats, turns over or ends as the word says.
u32 PcBwTexels_Alpha(const PcBwSnapshot *snapshot, u32 texture, int x, int y);
// Which colour of its palette a texel has, for a picture that has one
u32 PcBwTexels_Colour(const PcBwSnapshot *snapshot, u32 texture, int x, int y);
// Room for so many bytes in the battle's own copy of the texture memory, where no picture of the map lies,
// at an address or after it
bool PcBwTexels_Room(const PcBwSnapshot *snapshot, u32 from, u32 bytes, u32 *address);
// The same picture as a cut-out, whose solid texels cover what lies behind them: for one with shades of opacity that
// uses none of them. 0 where there is no room for it.
u32 PcBwTexels_CutOut(PcBwSnapshot *snapshot, u32 texture, u32 palette);

// A number from 0 to 1 that is always the same for a place and a purpose
float PcBwShape_Chance(float x, float z, u32 purpose);

// How much light a side that looks this way has, about 1
float PcBwShape_Light(const float normal[3]);

// shapes.c. Each adds triangles to the end of the snapshot's list. paint gives a body its texture, palette and colour.
typedef struct {
    float at[3], uv[2], light;
} PcBwCorner;
bool PcBwShape_Face(PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwCorner *corners, u32 count);

// A solid turned about an upright axis, from its top ring to its foot, closed at both ends
typedef struct {
    // Over the foot; its size; the picture's row there and how far from the axis the picture goes, in texels
    float y, radius, v, reach;
    // How far the ring's corners stray from the circle, as a share of the radius
    float ragged;
} PcBwRing;
typedef struct {
    float foot[3];
    const PcBwRing *rings;
    u32 ringCount, sides;
    // The picture's column on the axis
    float axis;
} PcBwTurned;
bool PcBwShape_Turned(PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwTurned *shape);

// A flat picture in map space: the place of its texel (0, 0), and what one texel more along each way adds
typedef struct {
    float origin[3], across[3], down[3];
    // The part of it that is drawn
    float from[2], to[2];
} PcBwCard;
bool PcBwCard_Read(const PcGxVertex triangle[3], PcBwCard *card);
// The part of a flat polygon on one side of a plane across an axis: over it, or under it. Returns how many corners it
// has, one more than before at most
u32 PcBwShape_Cut(const PcGxVertex *from, u32 count, int axis, float at, bool over, PcGxVertex *to);
void PcBwCard_At(const PcBwCard *card, float u, float v, float at[3]);
bool PcBwShape_Flat(PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwCard *card);
// The card's drawing with a thickness: both faces, and a side along every edge of what is drawn
bool PcBwShape_Thick(PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwCard *card, float thickness);

// A length of fence made from its picture: a beam for each rail, a post or picket for each upright, and what is between them
typedef struct {
    // How deep its rails are, in map units
    float depth;
    // What becomes of each end where another length meets it: how far it goes on, in halves of a part's depth. Below 0 the
    // other length has the corner
    float ends[2];
    // How high the parts end that something may lie on: set by PcBwShape_Fence
    float tops[8];
    u32 topCount;
    // For a model of its kind (fences.c). Where another length meets an end: how much further along this one the two meet,
    // and how much more for each unit across it, so that both are cut along one line
    float on[2], mitre[2];
    // Whether one does, whether it goes round a corner, and whether what stands there is the other's
    bool joined[2], corner[2], yields[2];
    // The top of such a fence as the field draws it from above, or NULL, and how far that is over the standing picture's top
    const PcBwCard *over;
    float above;
    // Of a post by itself: the picture of the rails it carries, or NULL
    const PcBwCard *carries;
    // Where the pictures its parts are painted with are kept for the next length. NULL makes them anew
    struct PcBwFencePaints *paints;
    // Set where the model has a top of its own: what is drawn from above is not needed
    bool capped;
} PcBwFence;
// A fence's picture, read along the fence (columns) and upward (rows), whichever way it lies in the texture
typedef struct {
    PcBwSnapshot *snapshot;
    const PcGxVertex *paint;
    PcBwCard card;
    // The texture's axis that goes up, and whether its rows are counted downward
    int up;
    bool turned;
    int left, right, low, high;
    // Map units to a texel, along and up; and the way across the fence, one unit long
    float wide, tall, across[3];
    bool okay;
} PcBwPanel;
bool PcBwPanel_Read(PcBwPanel *panel, PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwCard *card);
bool PcBwPanel_Solid(const PcBwPanel *panel, int column, int row);
u32 PcBwPanel_Colour(const PcBwPanel *panel, int column, int row);
// Whether it is of one post and nothing else, and the columns and rows that fills
bool PcBwPanel_OnePost(const PcBwPanel *panel, int *from, int *to, int *low, int *top);
// Whether a picture is of one post and nothing else
bool PcBwShape_IsPost(PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwCard *card);
// False, with nothing made, where the picture shows neither rails nor a post
bool PcBwShape_Fence(PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwCard *card, PcBwFence *fence);

// fences.c. The same length as a model of its kind: a board fence of boards, a lattice of laths. style is the kind's name, the
// word after the amount in repairs.tsv's row. Without a style it is PcBwShape_Fence's. It keeps what that promises: ends
// and tops, a closed body, and false with nothing made where the picture shows no fence
enum { PC_BW_FENCE_STRIPS = 8 };
typedef struct {
    int first, rows;
} PcBwFenceStrip;
typedef struct PcBwFencePaints {
    // For which picture and rows of it each was made, and where on it each part's strip is
    struct {
        u32 texture, palette, sheet;
        int low, high;
        PcBwFenceStrip strips[PC_BW_FENCE_STRIPS];
    } made[16];
    u32 count;
} PcBwFencePaints;
bool PcBwFence_Model(PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwCard *card, PcBwFence *fence, const char *style);

// trees.c. A crown's tiers, by rows of the picture: where the crown begins, and where each tier ends. A pointed tree's
// tiers stand out, a round one's hang, and its last is the crown's underside.
enum { PC_BW_TIERS = 6 };
typedef struct {
    bool pointed;
    u32 count;
    float top, lip[PC_BW_TIERS];
} PcBwTiers;
typedef struct {
    float foot[3];
    // Map units to a texel, sideways and downward
    float across, down;
    // How far the picture's drawing reaches from the axis in each row, and how far it does without a gap; its last row
    // and the axis' column
    const float *reach, *solid;
    int bottom;
    float axis;
    const PcBwTiers *tiers;
    // Whether the picture is half a tree
    bool half;
    // The picture of its leaves. 0 leaves it plain: that is what a place for the battle is looked for among
    u32 leaves;
} PcBwTree;
// Makes the picture of a tree's leaves from the tree's own, in a free part of the battle's copy of the texture memory. 0
// where there is no room for it.
u32 PcBwShape_Leaves(PcBwSnapshot *snapshot, u32 texture, float axis, const PcBwTiers *tiers);
bool PcBwShape_Tree(PcBwSnapshot *snapshot, const PcGxVertex *paint, const PcBwTree *tree);

// rebuild.c
enum { PC_BW_RULE_NAMES = 4 };
typedef enum {
    PC_BW_BUILD_TREE,
    PC_BW_BUILD_FENCE,
    PC_BW_BUILD_BOULDER,
    PC_BW_BUILD_CLOSE,
    // From here on nothing is made: these are done once everything is (PcBwRebuild_Ground)
    PC_BW_BUILD_STAND,
    PC_BW_BUILD_STRETCH,
} PcBwBuilder;
typedef struct {
    // The texture of a piece of a block's mesh, or else a building's model
    bool texture;
    PcBwName name;
    PcBwBuilder builder;
    float amount;
    // Textures that are parts of the same thing and go with it
    PcBwName with[PC_BW_RULE_NAMES];
    // Of a tree
    PcBwTiers tiers;
} PcBwRule;
// Brings down what the field draws a little over the ground: shadows, flowers and paths, the buildings that stand, and
// the pieces of a block's mesh that a rule says stand
void PcBwRebuild_Ground(PcBwSnapshot *snapshot, const PcBwRule *rules, u32 ruleCount);
void PcBwRebuild_Run(PcBwSnapshot *snapshot, const PcBwRule *rules, u32 ruleCount);

// backs.c: gives the map's things the sides that the field's camera never saw, once the builders have run
void PcBwBacks_Run(PcBwSnapshot *snapshot);

#endif
