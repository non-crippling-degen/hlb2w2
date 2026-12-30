#include "scenery.h"
#include "../field_fences.h"
#include "constants/zones.h"
#include "field/field_g3d_mapper.h"
#include "field/field_map_chunk.h"
#include "nnsys/g3d.h"
#include <SDL3/SDL.h>
#include <math.h>

// The game has the blocks round the player loaded, and where the map ends there are none: its camera never showed
// that. Wherever a block's place is empty, the block beside it is drawn there turned over about the line its ground
// ends on, so that ground, cliffs and woods run on without a seam. A place that is only not loaded yet is filled as
// well, until the game has it. Only the block's own model is drawn, not the buildings that stand on it.
// Where two blocks meet at different heights, as woods and the sea do past the console's picture, there is nothing
// between them either: the higher ground is folded down over its edge.
enum { WEST = 1, EAST = 2, NORTH = 4, SOUTH = 8, ALL = 15 };
// Places that do not go on to every side, and the sides they go on to
static const struct {
    u16 zone;
    u8 sides;
} rules[] = {
    { ZONE_ASPERTIA_CITY, WEST | EAST | SOUTH }, // to the north the lookout has its far country
    { ZONE_CELESTIAL_TOWER, 0 }, // a tower's top, over clouds
    { ZONE_VICTORY_ROAD_2, 0 },  // one model over all its blocks
    { ZONE_MARINE_TUBE, 0 },     // a tunnel under the sea
};

// Triangles that are looked at together; a net's squares along each side, and how wide each is
enum { GROUP = 8, NET = 24, NET_SQUARE = 32 };
// A level triangle's first vertex and its bounds along x and z, a little widened
typedef struct {
    float low[2], high[2];
    u32 first;
} Level;
typedef struct {
    float low[3], high[3];
} Bounds;
// All that the game's renderer makes a block's vertices from, apart from its model and where it and the camera stand
typedef struct {
    u32 zone, file;
    NNSG3dRenderObj object;
    MtxFx33 turn;
    u32 lights[4], lightColors[4], materials[2], polygon, texture;
} Look;
// A loaded block's model. The game draws it with both it and the camera at the origin, and it is moved from there: so
// it need not be drawn again as the camera moves along.
typedef struct {
    // clip[] is where the vertex is seen from the origin
    PcGxVertex *vertices;
    // Where each stands on the map
    float (*map)[3];
    u32 count, capacity;
    // What it was drawn from, with the model up to its shapes: its nodes, commands and materials, into which the game
    // writes textures and colours. The shapes are as they are in the file. It is drawn again when any of it changes.
    Look look;
    u8 *model;
    u32 modelSize;
    bool held;
    // How far the animation of its textures was. That moves pictures over the shapes and nothing else, every tick on
    // the sea: such a block is drawn again only once one of its triangles is shown. late is what to draw, NULL if it
    // is not due.
    fx32 frame, ratio;
    FieldChunk *late;
    // Whether moving it from the origin gives the very vertices the game draws in its place
    bool moves;
    // Where it and the camera stood when map was made
    VecFx32 at;
    MtxFx43 camera;
    // The level triangles among them, by their first vertices
    u32 *level;
    u32 levelCount;
    // Where its ground ends: its least and greatest x, then z
    float ends[2][2];
    // Those of the level triangles that reach so far along x, then z, that this may depend on them
    u32 *outer[2], outerCount[2];
    // The level triangles again, by the squares of a net over them that each may touch: those of square i are
    // net[netStarts[i]] up to net[netStarts[i + 1]], in their order in level
    Level *net;
    u32 netStarts[NET * NET + 1], netCapacity;
    float netLow[2], netHigh[2];
    // The bounds of each GROUP triangles, and the lowest and highest of all
    Bounds *groups;
    float low, high;
} Block;
enum { BLOCKS = 8 };
static Block blocks[BLOCKS];

// Something drawn in a block's place: the block itself or one turned over, each axis by itself, map' = map * turn + move
typedef struct {
    Block *block;
    float turn[2], move[2], ends[2][2];
} Place;
// One more all round stays empty
enum { BESIDE = 1, PLACES = 6 + 2 * BESIDE + 2, LINES = 32 };

void PcSceneryEdges_Stop(void) {
    for (int i = 0; i < BLOCKS; i++) {
        SDL_free(blocks[i].vertices);
        SDL_free(blocks[i].map);
        SDL_free(blocks[i].model);
        SDL_free(blocks[i].level);
        SDL_free(blocks[i].outer[0]);
        SDL_free(blocks[i].outer[1]);
        SDL_free(blocks[i].groups);
        SDL_free(blocks[i].net);
    }
    SDL_memset(blocks, 0, sizeof(blocks));
}

// Whether they are others than before
static bool FindLevel(Block *block) {
    u32 count = 0;
    bool changed = false;
    for (u32 i = 0; i + 2 < block->count; i += 3) {
        const float *a = block->map[i], *b = block->map[i + 1], *c = block->map[i + 2];
        const float nx = (b[1] - a[1]) * (c[2] - a[2]) - (b[2] - a[2]) * (c[1] - a[1]),
                    ny = (b[2] - a[2]) * (c[0] - a[0]) - (b[0] - a[0]) * (c[2] - a[2]),
                    nz = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
        const float size = sqrtf(nx * nx + ny * ny + nz * nz);
        if (size >= PC_SCENERY_SQUARE * PC_SCENERY_SQUARE && fabsf(ny) >= 0.9f * size) { // half a square
            changed |= count >= block->levelCount || block->level[count] != i;
            block->level[count++] = i;
        }
    }
    changed |= count != block->levelCount;
    block->levelCount = count;
    return changed;
}

static int NetSquare(const Block *block, int axis, float at) {
    return (int)SDL_clamp((at - block->netLow[axis]) / NET_SQUARE, 0.0f, NET - 1.0f);
}
static bool FillNet(Block *block) {
    enum { MARGIN = 1 }; // far more than rounding moves a point across a triangle's side
    for (int axis = 0; axis < 2; axis++) {
        block->netLow[axis] = 1e30f;
        block->netHigh[axis] = -1e30f;
        for (u32 i = 0; i < block->levelCount; i++)
            for (int corner = 0; corner < 3; corner++) {
                const float at = block->map[block->level[i] + corner][axis * 2];
                block->netLow[axis] = SDL_min(block->netLow[axis], at - MARGIN);
                block->netHigh[axis] = SDL_max(block->netHigh[axis], at + MARGIN);
            }
    }
    // Counted first, then put in their places
    u32 *starts = block->netStarts;
    SDL_memset(starts, 0, sizeof(block->netStarts));
    for (int pass = 0; pass < 2; pass++) {
        for (u32 i = 0; i < block->levelCount; i++) {
            float(*const v)[3] = &block->map[block->level[i]];
            Level level = { .first = block->level[i] };
            int from[2], to[2];
            for (int axis = 0; axis < 2; axis++) {
                const float a = v[0][axis * 2], b = v[1][axis * 2], c = v[2][axis * 2];
                level.low[axis] = SDL_min(SDL_min(a, b), c) - MARGIN;
                level.high[axis] = SDL_max(SDL_max(a, b), c) + MARGIN;
                from[axis] = NetSquare(block, axis, level.low[axis]);
                to[axis] = NetSquare(block, axis, level.high[axis]);
            }
            for (int row = from[1]; row <= to[1]; row++)
                for (int column = from[0]; column <= to[0]; column++) {
                    u32 *start = &starts[row * NET + column];
                    if (pass)
                        block->net[(*start)++] = level;
                    else
                        start[1]++;
                }
        }
        if (pass)
            break;
        for (int i = 0; i < NET * NET; i++)
            starts[i + 1] += starts[i];
        if (starts[NET * NET] > block->netCapacity) {
            Level *net = SDL_realloc(block->net, starts[NET * NET] * sizeof(*net));
            if (!net)
                return false;
            block->net = net;
            block->netCapacity = starts[NET * NET];
        }
    }
    // Each start has moved on to the next square's
    SDL_memmove(starts + 1, starts, NET * NET * sizeof(*starts));
    starts[0] = 0;
    return true;
}
static void FindBounds(Block *block) {
    for (u32 i = 0; i < block->count; i++) {
        const float *at = block->map[i];
        Bounds *group = &block->groups[i / (GROUP * 3)];
        if (i % (GROUP * 3) == 0)
            *group = (Bounds){ { at[0], at[1], at[2] }, { at[0], at[1], at[2] } };
        for (int axis = 0; axis < 3; axis++) {
            group->low[axis] = SDL_min(group->low[axis], at[axis]);
            group->high[axis] = SDL_max(group->high[axis], at[axis]);
        }
    }
    block->low = block->groups[0].low[1];
    block->high = block->groups[0].high[1];
    for (u32 i = 1; i * GROUP * 3 < block->count; i++) {
        block->low = SDL_min(block->low, block->groups[i].low[1]);
        block->high = SDL_max(block->high, block->groups[i].high[1]);
    }
}

// A level triangle's bounds along one axis
static void Extent(float (*v)[3], int axis, float *least, float *most) {
    *least = SDL_min(SDL_min(v[0][axis], v[1][axis]), v[2][axis]);
    *most = SDL_max(SDL_max(v[0][axis], v[1][axis]), v[2][axis]);
}
// Where most of the ground ends towards one side. axis 0 is x, 1 is z; low and high are the block's own sides. A
// block at the map's edge has ground past its sides; trees reach over the end, a path or a stream stops short of it.
// anew: the level triangles are others than the last time, so that those far inside must be told apart again
static void FindEnds(Block *block, int axis, float low, float high, float acrossLow, float acrossHigh, bool anew) {
    const int along = axis * 2, over = 2 - along;
    const u32 *level = anew ? block->level : block->outer[axis];
    const u32 count = anew ? block->levelCount : block->outerCount[axis];
    const float width = (acrossHigh - acrossLow) / LINES;
    float ends[2][LINES], across[LINES];
    for (int line = 0; line < LINES; line++) {
        ends[0][line] = high;
        ends[1][line] = low;
        across[line] = acrossLow + (line + 0.52f) * (acrossHigh - acrossLow) / LINES;
    }
    // The second time round, once the ends are known, only for what is outer
    for (int pass = 0; pass < (anew ? 2 : 1); pass++) {
        u32 outer = 0;
        for (u32 i = 0; i < count; i++) {
            float(*const v)[3] = &block->map[level[i]];
            const float *corners[] = { v[0], v[1], v[2], v[0] };
            // Only the lines that may cross it, and one more on either hand
            float least, most, from, to;
            Extent(v, over, &least, &most);
            Extent(v, along, &from, &to);
            const int first = (int)SDL_clamp((least - acrossLow) / width - 2, 0.0f, (float)LINES);
            const int end = (int)SDL_clamp((most - acrossLow) / width + 2, 0.0f, (float)LINES);
            bool reaches = false;
            for (int line = first; line < end; line++) {
                // One more than rounding moves anything
                if (from > ends[0][line] + 1 && to < ends[1][line] - 1)
                    continue;
                reaches = true;
                const float at = across[line];
                for (int side = 0; !pass && side < 3; side++) {
                    const float *p = corners[side], *q = corners[side + 1];
                    if ((p[over] < at) == (q[over] < at))
                        continue;
                    const float met = p[along] + (at - p[over]) / (q[over] - p[over]) * (q[along] - p[along]);
                    ends[0][line] = SDL_min(ends[0][line], met);
                    ends[1][line] = SDL_max(ends[1][line], met);
                }
            }
            if (pass && reaches)
                block->outer[axis][outer++] = level[i];
        }
        if (pass)
            block->outerCount[axis] = outer;
    }
    for (int side = 0; side < 2; side++) {
        int most = 0;
        block->ends[axis][side] = side ? high : low;
        for (int line = 0; line < LINES; line++) {
            int same = 0;
            for (int other = 0; other < LINES; other++)
                same += fabsf(ends[side][other] - ends[side][line]) < 1;
            if (same > most) {
                most = same;
                block->ends[axis][side] = ends[side][line];
            }
        }
        // Never within the block: what is turned over would stand on it
        block->ends[axis][side] = side ? SDL_max(block->ends[axis][side], high) : SDL_min(block->ends[axis][side], low);
    }
}

static void ReadLook(Look *look, const FieldChunk *chunk, u32 zone) {
    SDL_memset(look, 0, sizeof(*look));
    look->zone = zone;
    look->file = chunk->reqLoadDatID;
    SDL_memcpy(&look->object, chunk->model, sizeof(look->object));
    look->turn = NNS_G3dGlb.cameraRot;
    SDL_memcpy(look->lights, NNS_G3dGlb.lightVec, sizeof(look->lights));
    SDL_memcpy(look->lightColors, NNS_G3dGlb.lightColor, sizeof(look->lightColors));
    look->materials[0] = NNS_G3dGlb.prmMatColor0;
    look->materials[1] = NNS_G3dGlb.prmMatColor1;
    look->polygon = NNS_G3dGlb.prmPolygonAttr;
    look->texture = NNS_G3dGlb.prmTexImageParam;
}
// Models of the map are one stiff piece with at most one animation, of its textures. Any other is drawn every time.
static bool SameLook(const Block *block, const Look *look) {
    const NNSG3dRenderObj *object = &look->object;
    const NNSG3dAnmObj *animation = object->anmMat;
    const NNSG3dResAnmHeader *header = animation ? animation->resAnm : NULL;
    if (animation && (animation->next || header->category1 != NNS_G3D_ANM_CATEGORY1_TA))
        return false;
    return block->held && !object->anmJnt && !object->anmVis && !object->cbFunc && !object->cbInitFunc &&
           !object->ptrUserSbc &&
           !SDL_memcmp(&block->look, look, sizeof(*look)) &&
           block->modelSize == object->resMdl->ofsShp && !SDL_memcmp(block->model, object->resMdl, block->modelSize);
}
static bool KeepLook(Block *block, const Look *look) {
    const u32 size = look->object.resMdl->ofsShp;
    if (block->modelSize != size) {
        u8 *model = SDL_realloc(block->model, size);
        if (!model)
            return false;
        block->model = model;
        block->modelSize = size;
    }
    SDL_memcpy(block->model, look->object.resMdl, size);
    SDL_memcpy(&block->look, look, sizeof(*look));
    return true;
}

static bool MakeRoom(Block *block, u32 count) {
    PcGxVertex *vertices = SDL_realloc(block->vertices, count * sizeof(*vertices));
    void *map = vertices ? SDL_realloc(block->map, count * sizeof(*block->map)) : NULL;
    u32 *level = map ? SDL_realloc(block->level, count / 3 * sizeof(*level)) : NULL;
    u32 *outer[2] = { level ? SDL_realloc(block->outer[0], count / 3 * sizeof(*level)) : NULL };
    outer[1] = outer[0] ? SDL_realloc(block->outer[1], count / 3 * sizeof(*level)) : NULL;
    void *groups = outer[1] ? SDL_realloc(block->groups, (count / (GROUP * 3) + 1) * sizeof(*block->groups)) : NULL;
    block->vertices = vertices ? vertices : block->vertices;
    block->map = map ? map : block->map;
    block->level = level ? level : block->level;
    for (int axis = 0; axis < 2; axis++)
        block->outer[axis] = outer[axis] ? outer[axis] : block->outer[axis];
    block->groups = groups ? groups : block->groups;
    if (!groups)
        return false;
    block->capacity = count;
    return true;
}
static bool KeepVertices(Block *block, const PcGxVertex *drawn, u32 count) {
    if (count > block->capacity && !MakeRoom(block, count))
        return false;
    block->count = count;
    SDL_memcpy(block->vertices, drawn, count * sizeof(*drawn));
    return true;
}

// Has the game's own renderer draw a block, and takes it out of the picture again: its vertices are left past the
// picture's, and are good until the next is drawn. At the origin the camera is there as well.
static u32 Render(FieldChunk *chunk, const VecFx32 *at, bool origin) {
    const u32 first = PcGx.vertex_count;
    const VecFx32 kept = chunk->worldPos, camera = NNS_G3dGlb.cameraTrans;
    if (origin)
        NNS_G3dGlb.cameraTrans = (VecFx32){ 0, 0, 0 };
    chunk->worldPos = origin ? (VecFx32){ 0, 0, 0 } : *at;
    PcGx.eye_capture = true;
    FieldChunk_RenderMap(chunk);
    NNS_G3dGeFlushBuffer();
    PcGx.eye_capture = false;
    chunk->worldPos = kept;
    if (origin) {
        // What was made from the camera meanwhile is made again
        NNS_G3dGlb.cameraTrans = camera;
        NNS_G3dGlb.flag &= ~(NNS_G3D_GLB_FLAG_INVCAMERA_UPTODATE | NNS_G3D_GLB_FLAG_BASECAMERA_UPTODATE |
                             NNS_G3D_GLB_FLAG_INVBASECAMERA_UPTODATE | NNS_G3D_GLB_FLAG_INVCAMERAPROJ_UPTODATE);
    }
    const u32 count = PcGx.vertex_count - first;
    PcGx.vertex_count = first;
    return count;
}
// How far the block stands from the camera, in eye space and added up as the geometry engine does
static void FindMove(const VecFx32 *at, float move[3]) {
    const float in[3] = { at->x / 4096.0f, at->y / 4096.0f, at->z / 4096.0f };
    for (int i = 0; i < 3; i++) {
        move[i] = 0;
        for (int row = 0; row < 3; row++)
            move[i] += in[row] * (NNS_G3dGlb.cameraMtx.m[row][i] / 4096.0f);
        move[i] += NNS_G3dGlb.cameraMtx.m[3][i] / 4096.0f;
    }
}
static bool Moves(const Block *block, const VecFx32 *at, const PcGxVertex *drawn, u32 count) {
    float move[3];
    FindMove(at, move);
    bool same = count == block->count;
    for (u32 i = 0; same && i < count; i++)
        for (int axis = 0; axis < 3; axis++)
            same = same && block->vertices[i].clip[axis] + move[axis] == drawn[i].clip[axis];
    return same;
}
static bool Animated(const NNSG3dRenderObj *object) {
    return object->anmMat && (object->hintMatAnmExist[0] || object->hintMatAnmExist[1]);
}
static void KeepFrame(Block *block, const NNSG3dRenderObj *object) {
    block->late = NULL;
    if (Animated(object)) {
        block->frame = object->anmMat->frame;
        block->ratio = object->anmMat->ratio;
    }
}
// The block's vertices, to be shown
static const PcGxVertex *Vertices(Block *block) {
    if (block->late) {
        const u32 count = SDL_min(Render(block->late, &block->at, block->moves), block->count);
        SDL_memcpy(block->vertices, PcGx.vertices + PcGx.vertex_count, count * sizeof(*block->vertices));
        KeepFrame(block, block->late->model);
    }
    return block->vertices;
}
// Draws the block anew. shaped: it has other corners than before, and not only other colours or textures
static bool DrawBlock(Block *block, FieldChunk *chunk, const VecFx32 *at, const Look *look, bool *shaped) {
    const PcGxVertex *drawn = PcGx.vertices + PcGx.vertex_count;
    const bool known = block->held && block->look.zone == look->zone && block->look.file == look->file;
    u32 count = Render(chunk, at, !known || block->moves);
    *shaped = !known || count != block->count;
    for (u32 i = 0; !*shaped && i < count; i++)
        *shaped = SDL_memcmp(block->vertices[i].clip, drawn[i].clip, sizeof(drawn[i].clip)) != 0;
    block->held = false;
    if (!KeepLook(block, look) || !KeepVertices(block, drawn, count))
        return false;
    if (!known) {
        count = Render(chunk, at, false);
        block->moves = Moves(block, at, drawn, count);
        if (!block->moves && !KeepVertices(block, drawn, count))
            return false;
    }
    KeepFrame(block, &look->object);
    return block->held = true;
}
// Brings a block up to what the game has loaded and where the camera stands
static bool Take(Block *block, FieldChunk *chunk, const VecFx32 *base, const PcSceneryView *view, u32 zone,
                 float span) {
    VecFx32 at;
    VEC_Add(&chunk->worldPos, base, &at);
    const bool stayed = block->held && !SDL_memcmp(&block->at, &at, sizeof(at));
    const bool still = stayed && !SDL_memcmp(&block->camera, &NNS_G3dGlb.cameraMtx, sizeof(block->camera));
    Look look;
    bool shaped = false;
    ReadLook(&look, chunk, zone);
    if (!SameLook(block, &look) || !(block->moves || still)) {
        if (!DrawBlock(block, chunk, &at, &look, &shaped))
            return false;
    } else {
        // The fences are asked for by every drawing of a block, and forgotten with the frame
        PcGx.eye_capture = true;
        PcFieldFences_Note(chunk->model->resMdl);
        PcGx.eye_capture = false;
        const NNSG3dAnmObj *animation = Animated(&look.object) ? look.object.anmMat : NULL;
        const bool due = animation && (block->frame != animation->frame || block->ratio != animation->ratio);
        block->late = due ? chunk : NULL;
    }
    if (!block->count)
        return false;
    if (still && !shaped)
        return true;
    float move[3] = { 0, 0, 0 };
    if (block->moves)
        FindMove(&at, move);
    for (u32 i = 0; i < block->count; i++) {
        const float *from = block->vertices[i].clip;
        const float eye[3] = { from[0] + move[0], from[1] + move[1], from[2] + move[2] };
        PcSceneryView_EyeToMap(view, eye, block->map[i]);
    }
    // As the camera moves a corner's place on the map changes by its rounding alone, for which the bounds and the net
    // have room. What is level and where the ground ends are found from the very numbers.
    shaped |= !stayed;
    if (shaped)
        FindBounds(block);
    const bool anew = FindLevel(block) || shaped;
    if (anew && !FillNet(block))
        return block->held = false;
    const float x = at.x / 4096.0f, z = at.z / 4096.0f;
    FindEnds(block, 0, x - span / 2, x + span / 2, z - span / 2, z + span / 2, anew);
    FindEnds(block, 1, z - span / 2, z + span / 2, x - span / 2, x + span / 2, anew);
    block->at = at;
    block->camera = NNS_G3dGlb.cameraMtx;
    return true;
}

static bool OffScreen(float v[3][4]) {
    for (int axis = 0; axis < 2; axis++)
        if ((v[0][axis] > v[0][3] && v[1][axis] > v[1][3] && v[2][axis] > v[2][3]) ||
            (v[0][axis] < -v[0][3] && v[1][axis] < -v[1][3] && v[2][axis] < -v[2][3]))
            return true;
    return false;
}

// The picture's four sides as weights of a map point's x, y and z and what is added: over 0 is past the side
static void FindSides(const PcSceneryView *view, float sides[4][4]) {
    const float eye[4][3] = { { view->across, 0, 1 },
                              { -view->across, 0, 1 },
                              { 0, view->up, 1 - view->shiftY },
                              { 0, -view->up, 1 + view->shiftY } };
    for (int side = 0; side < 4; side++) {
        sides[side][3] = 0;
        for (int i = 0; i < 3; i++) {
            sides[side][i] = 0;
            for (int j = 0; j < 3; j++)
                sides[side][i] += view->rotation[i][j] * eye[side][j];
            sides[side][3] += view->translation[i] * eye[side][i];
        }
    }
}
// Whether all between two points is well past one side, by more than OffScreen's own rounding
static bool FarOff(float sides[4][4], const float from[3], const float to[3]) {
    for (int side = 0; side < 4; side++) {
        float least = sides[side][3];
        for (int axis = 0; axis < 3; axis++)
            least += SDL_min(sides[side][axis] * from[axis], sides[side][axis] * to[axis]);
        if (least > 1)
            return true;
    }
    return false;
}

// How much of a triangle's second and third corners a point of a place is made of, seen from above
static void Weigh(const Place *place, u32 first, float x, float z, float *second, float *third) {
    const float *a = place->block->map[first], *b = place->block->map[first + 1], *c = place->block->map[first + 2];
    const float px = (x - place->move[0]) * place->turn[0] - a[0], pz = (z - place->move[1]) * place->turn[1] - a[2];
    const float whole = (b[0] - a[0]) * (c[2] - a[2]) - (c[0] - a[0]) * (b[2] - a[2]);
    *second = (px * (c[2] - a[2]) - (c[0] - a[0]) * pz) / whole;
    *third = ((b[0] - a[0]) * pz - px * (b[2] - a[2])) / whole;
}
// The lowest ground at a point of a place: its height there and the triangle's first vertex, or NONE
enum { NONE = -1 };
static int Ground(const Place *place, float x, float z, float *height) {
    int found = NONE;
    const Block *block = place->block;
    const float at[2] = { (x - place->move[0]) * place->turn[0], (z - place->move[1]) * place->turn[1] };
    if (at[0] < block->netLow[0] || at[0] > block->netHigh[0] || at[1] < block->netLow[1] || at[1] > block->netHigh[1])
        return NONE;
    const int square = NetSquare(block, 1, at[1]) * NET + NetSquare(block, 0, at[0]);
    for (u32 i = block->netStarts[square]; i < block->netStarts[square + 1]; i++) {
        const Level *near = &block->net[i];
        if (at[0] < near->low[0] || at[0] > near->high[0] || at[1] < near->low[1] || at[1] > near->high[1])
            continue;
        float(*const v)[3] = &block->map[near->first];
        float second, third;
        Weigh(place, near->first, x, z, &second, &third);
        const float level = v[0][1] + second * (v[1][1] - v[0][1]) + third * (v[2][1] - v[0][1]);
        if (second < 0 || third < 0 || second + third > 1 || (found != NONE && level >= *height))
            continue;
        found = (int)near->first;
        *height = level;
    }
    return found;
}

// The lowest and highest that any of the blocks reaches
static float heightLow, heightHigh;
// Closes the step between a place and the next, which meet at a line across axis; low is the line's beginning along the other
static void DrawBank(const PcSceneryView *view, float sides[4][4], const Place *place, int axis, float line,
                     float low) {
    enum { STEP = PC_SCENERY_SQUARE, HIGHEST = 64 };
    float from[3] = { line, heightLow, line }, to[3] = { line, heightHigh, line };
    from[axis ? 0 : 2] = low;
    to[axis ? 0 : 2] = low + LINES * STEP;
    if (FarOff(sides, from, to))
        return;
    for (int i = 0; i < LINES && PcGx.vertex_count + 6 <= PC_GX_SCENE_VERTICES; i++) {
        float point[2], heights[2];
        int grounds[2] = { NONE, NONE };
        const Place *owners[2];
        for (int side = 0; side < 2; side++) {
            // A block's ground may reach a little into the places on either hand
            static const int hands[] = { 0, -1, 1 };
            point[axis] = line + (side ? 1 : -1);
            point[!axis] = low + (i + 0.52f) * STEP;
            for (u32 hand = 0; grounds[side] == NONE && hand < SDL_arraysize(hands); hand++) {
                owners[side] = place + side * (axis ? PLACES : 1) + hands[hand] * (axis ? 1 : PLACES);
                if (owners[side]->block)
                    grounds[side] = Ground(owners[side], point[0], point[1], &heights[side]);
            }
            if (grounds[side] == NONE)
                break;
        }
        if (grounds[0] == NONE || grounds[1] == NONE || fabsf(heights[0] - heights[1]) < 2 ||
            fabsf(heights[0] - heights[1]) > HIGHEST)
            continue;
        const int high = heights[1] > heights[0];
        from[1] = heights[!high];
        to[1] = heights[high];
        from[axis ? 0 : 2] = low + i * STEP;
        to[axis ? 0 : 2] = low + (i + 1) * STEP;
        if (FarOff(sides, from, to))
            continue;
        // Ground that goes on past the line covers the step itself
        float past;
        point[axis] = line + (high ? -STEP / 2 : STEP / 2);
        if (Ground(owners[high], point[0], point[1], &past) != NONE)
            continue;
        const Place *owner = owners[high];
        PcGxVertex corners[4];
        for (int corner = 0; corner < 4; corner++) {
            const bool down = corner == 1 || corner == 2;
            const float drop = heights[high] - heights[!high];
            float at[2], map[3];
            at[axis] = line;
            at[!axis] = low + (i + (corner > 1)) * STEP;
            map[0] = at[0];
            map[1] = down ? heights[!high] : heights[high];
            map[2] = at[1];
            // The picture on the ground runs on down the bank
            at[axis] += down ? (high ? -drop : drop) : 0;
            const PcGxVertex *v = Vertices(owner->block) + grounds[high];
            float second, third;
            Weigh(owner, (u32)grounds[high], at[0], at[1], &second, &third);
            corners[corner] = v[0];
            for (int part = 0; part < 2; part++)
                corners[corner].uv[part] = v[0].uv[part] + second * (v[1].uv[part] - v[0].uv[part]) + third * (v[2].uv[part] - v[0].uv[part]);
            for (int part = 0; part < 3; part++)
                corners[corner].color[part] *= 0.8f;
            corners[corner].polygon |= 0xc0; // both its sides
            PcSceneryView_ToClip(view, map, corners[corner].clip);
        }
        static const u8 order[] = { 0, 1, 2, 0, 2, 3 };
        for (u32 corner = 0; corner < SDL_arraysize(order); corner++)
            PcGx.vertices[PcGx.vertex_count++] = corners[order[corner]];
    }
}

// The places round the player: the blocks that are there, then those that are filled
static Place places[PLACES][PLACES];
static bool loaded[PLACES][PLACES];
// The first place's column and row on the map, a block's width, and where the map begins
static int west, north;
static float span, origin[2];

static bool Shown(const FieldChunk *chunk) {
    return chunk->active && chunk->model->resMdl;
}
static bool Gather(FieldG3DMapper *mapper, const PcSceneryView *view, u32 zone) {
    SDL_memset(places, 0, sizeof(places));
    SDL_memset(loaded, 0, sizeof(loaded));
    span = mapper->chunkSpan / 4096.0f;
    origin[0] = mapper->chunkBasePos.x / 4096.0f;
    origin[1] = mapper->chunkBasePos.z / 4096.0f;
    west = north = SDL_MAX_SINT32;
    for (u32 i = 0; i < mapper->chunkCapacity; i++) {
        const FieldChunk *chunk = mapper->chunkHandles[i].chunk;
        if (!Shown(chunk))
            continue;
        west = SDL_min(west, chunk->worldPos.x / mapper->chunkSpan - BESIDE - 1);
        north = SDL_min(north, chunk->worldPos.z / mapper->chunkSpan - BESIDE - 1);
    }
    bool any = false;
    heightLow = 1e30f;
    heightHigh = -1e30f;
    for (u32 i = 0; i < mapper->chunkCapacity; i++) {
        FieldChunk *chunk = mapper->chunkHandles[i].chunk;
        if (!Shown(chunk))
            continue;
        const int column = chunk->worldPos.x / mapper->chunkSpan - west, row = chunk->worldPos.z / mapper->chunkSpan - north;
        if (column >= PLACES - BESIDE - 1 || row >= PLACES - BESIDE - 1 ||
            !Take(&blocks[i], chunk, &mapper->chunkBasePos, view, zone, span))
            continue;
        Place *place = &places[row][column];
        *place = (Place){ .block = &blocks[i], .turn = { 1, 1 } };
        SDL_memcpy(place->ends, blocks[i].ends, sizeof(place->ends));
        any = loaded[row][column] = true;
        heightLow = SDL_min(heightLow, blocks[i].low);
        heightHigh = SDL_max(heightHigh, blocks[i].high);
    }
    return any;
}

static void Fill(u32 sides) {
    // Along the rows first, then from row to row
    static const struct {
        int column, row;
        u32 side;
    } ways[] = { { -1, 0, EAST }, { 1, 0, WEST }, { 0, -1, SOUTH }, { 0, 1, NORTH } };
    for (int way = 0; way < 4; way++) {
        static Place before[PLACES][PLACES];
        SDL_memcpy(before, places, sizeof(before));
        const int axis = way / 2, end = !(way & 1);
        for (int row = 1; row < PLACES - 1; row++)
            for (int column = 1; column < PLACES - 1; column++) {
                const Place *from = &before[row + ways[way].row][column + ways[way].column];
                Place *place = &places[row][column];
                if (place->block || !(sides & ways[way].side) || !from->block)
                    continue;
                *place = *from;
                const float line = from->ends[axis][end];
                place->turn[axis] = -from->turn[axis];
                place->move[axis] = 2 * line - from->move[axis];
                place->ends[axis][end] = 2 * line - from->ends[axis][!end];
                place->ends[axis][!end] = line;
            }
    }
}

// Whether a point is well within a block that is there: the ground past one's side may turn over into another's place
static bool Taken(float x, float z) {
    const float across = (x - origin[0]) / span - west, down = (z - origin[1]) / span - north;
    const int column = (int)floorf(across), row = (int)floorf(down);
    const float within = SDL_min(SDL_min(across - column, column + 1 - across), SDL_min(down - row, row + 1 - down));
    return within * span > PC_SCENERY_SQUARE && column >= 0 && row >= 0 && column < PLACES && row < PLACES && loaded[row][column];
}
static void DrawPlace(const PcSceneryView *view, float sides[4][4], u32 zone, const Place *place) {
    Block *block = place->block;
    const bool other = place->turn[0] != place->turn[1]; // wound the other way
    for (u32 i = 0; i + 2 < block->count && PcGx.vertex_count + 3 <= PC_GX_SCENE_VERTICES; i += 3) {
        if (i % (GROUP * 3) == 0) {
            const float *low = block->groups[i / (GROUP * 3)].low, *high = block->groups[i / (GROUP * 3)].high;
            const float from[3] = { low[0] * place->turn[0] + place->move[0], low[1],
                                    low[2] * place->turn[1] + place->move[1] };
            const float to[3] = { high[0] * place->turn[0] + place->move[0], high[1],
                                  high[2] * place->turn[1] + place->move[1] };
            if (FarOff(sides, from, to)) {
                i += (GROUP - 1) * 3;
                continue;
            }
        }
        float home[3][3], map[3][3], clip[3][4];
        for (int corner = 0; corner < 3; corner++) {
            const float *from = block->map[i + (other ? 2 - corner : corner)];
            SDL_memcpy(home[corner], from, sizeof(home[corner]));
            map[corner][0] = from[0] * place->turn[0] + place->move[0];
            map[corner][1] = from[1];
            map[corner][2] = from[2] * place->turn[1] + place->move[1];
            PcSceneryView_ToClip(view, map[corner], clip[corner]);
        }
        if (OffScreen(clip) || Taken(map[0][0], map[0][2]) || Taken(map[1][0], map[1][2]) ||
            Taken(map[2][0], map[2][2]) || PcSceneryPictures_Has(zone, home))
            continue;
        const PcGxVertex *from = Vertices(block) + i;
        for (int corner = 0; corner < 3; corner++) {
            PcGxVertex *to = &PcGx.vertices[PcGx.vertex_count++];
            *to = from[other ? 2 - corner : corner];
            SDL_memcpy(to->clip, clip[corner], sizeof(to->clip));
        }
    }
}

void PcSceneryEdges_Draw(Field *field, const PcSceneryView *view, u32 zone) {
    FieldG3DMapper *mapper = Field_GetG3DMapper(field);
    u32 sides = ALL;
    for (u32 i = 0; i < SDL_arraysize(rules); i++)
        if (rules[i].zone == zone)
            sides = rules[i].sides;
    // Not a map of several floors
    if (!sides || !mapper || !mapper->chunkDatIds || !mapper->chunkHandles || mapper->chunkCapacity > BLOCKS ||
        mapper->chunkIdCount > (u32)mapper->matrixWidth * mapper->matrixHeight || !Gather(mapper, view, zone))
        return;
    Fill(sides);
    float pictureSides[4][4];
    FindSides(view, pictureSides);
    for (int row = 1; row < PLACES - 1; row++)
        for (int column = 1; column < PLACES - 1; column++) {
            const Place *place = &places[row][column];
            if (!place->block)
                continue;
            const bool own = loaded[row][column];
            if (!own)
                DrawPlace(view, pictureSides, zone, place);
            for (int axis = 0; axis < 2; axis++) {
                const int nextRow = row + axis, nextColumn = column + !axis;
                const Place *next = &places[nextRow][nextColumn];
                if (!next->block)
                    continue;
                // Two of the game's own blocks meet at their sides, one turned over at the line it was turned about
                const float side[2] = { (west + nextColumn) * span + origin[0], (north + nextRow) * span + origin[1] };
                const float line = own && loaded[nextRow][nextColumn] ? side[axis]
                                   : own                              ? place->ends[axis][1]
                                                                      : next->ends[axis][0];
                DrawBank(view, pictureSides, place, axis, line, side[!axis]);
            }
        }
}
