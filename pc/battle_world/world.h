#ifndef POKEBW2_PC_BATTLE_WORLD_H
#define POKEBW2_PC_BATTLE_WORLD_H

// Battles staged in the place where they began. pc/BATTLE_WORLD.md follows the data through these files:
//   capture.c    the field's loaded map, drawn once more by the game's own renderer into map-space triangles that
//                keep the object each belongs to, with the game's walk grid and the textures of that moment
//   placement.c  where the battle stands on that map and which way it faces (a worker thread)
//   overrides.c  places fixed by hand, from a table
//   visibility.c objects that go, whole, for the whole battle
//   repair.c     what the field's camera never showed; rebuild.c, shapes.c and texels.c make bodies of its pictures
//   sea.c        the sea past the map's edge, and the height of the water a battle stands on
//   extend.c     the land past the map's loaded blocks
//   lighting.c   the sky, the fog and the light of the hour
//   validate.c   whether the place found can be shown at all, judged apart from the search; the next best if not
//   layout.c     the battle view's own places and cameras for each rule
//   clearing.c   for a ball on the ground: the grass that goes from round it, and whether the cameras see it
//   scene.c      runs them, hands the renderer each frame's view, and lays the shadow under each Pokémon
//   debug.c      what a developer can ask to see
// Map space is the field's: x east, y up, z south, 16 units to a grid square. Battle space is the battle view's: the
// player's side toward +z, the foe's toward -z.

#include "../gx_backend.h"
#include "host_battle_backdrop.h"
#include <stdbool.h>

enum { PC_BW_TILE = 16 };

// What the game's walk grid says of a square
enum { PC_BW_OUTSIDE, PC_BW_FLOOR, PC_BW_WALL, PC_BW_WATER };
enum { PC_BW_TILE_KIND = 3, PC_BW_TILE_ENCOUNTER = 4 };

typedef struct {
    int width, depth;
    // The map-space corner of square (0, 0)
    float originX, originZ;
    // Per square: its kind and flags, and the height people walk at in its middle
    u8 *tiles;
    float *heights;
} PcBwGrid;

// The name a model or a texture has in the game's files
typedef char PcBwName[17];
typedef struct {
    // The texture's word in a vertex, without the bits that say how it repeats
    u32 texture;
    PcBwName name;
    // Set for a picture that has a clear colour but nothing clear in it (rebuild.c)
    bool whole;
} PcBwTextureName;
enum { PC_BW_TEXTURE_BITS = 0x3ff0ffff, PC_BW_TEXTURE_NAMES = 512 };

enum { PC_BW_TERRAIN, PC_BW_BUILDING, PC_BW_ACTOR };
// Buildings numbered from here on are pieces of a block's mesh
enum { PC_BW_PIECE = 0x20000 };
enum {
    PC_BW_OBJECT_HIDDEN = 1,    // left out of the battle, whole
    PC_BW_OBJECT_BILLBOARD = 2, // a flat picture the field turned to its camera
    PC_BW_OBJECT_ADDED = 4,     // made by a repair, not drawn by the field
    PC_BW_OBJECT_TREE = 8,      // of those, a tree with a body
};
typedef struct {
    float min[3], max[3];
    u32 firstVertex, vertexCount;
    // The model it is, as the game numbers its buildings, or the block's index for terrain
    u32 model;
    u8 kind, flags;
    // A building's model; for a piece of a block's mesh, the texture that covers the most of it
    PcBwName name;
} PcBwObject;

enum { PC_BW_LAND, PC_BW_SURF, PC_BW_CAVE, PC_BW_INDOOR };
enum { PC_BW_SINGLE, PC_BW_DOUBLE, PC_BW_TRIPLE, PC_BW_ROTATION };
typedef struct {
    u32 zone;
    float player[3];
    // 0 north, a quarter turn west for each pi / 2
    float facing;
    u8 season, timeZone, weather, environment, rule;
    bool trainer;
} PcBwEncounter;

typedef struct {
    float sky[3];
    bool fog;
    // Where the fog begins and is thickest: map units past what the field's camera looks at
    float fogColor[3], fogNear, fogFar;
} PcBwLight;

// One tuft of tall grass or one plant made for the battle: its run of vertices, and where it is rooted. The shadow under
// a tuft is in runs of its own with the same root. Kept so that whole ones can be left out round a ball; more than this
// many are not told apart from the ground
enum { PC_BW_TUFTS = 4096, PC_BW_COVERS = 256 };
typedef struct {
    u32 first, count;
    float root[3];
} PcBwTuft;

// Everything a battle takes from the field, read on the game's thread and not changed afterwards.
typedef struct {
    // clip[] holds a map-space position (w = 1); the rest of a vertex is as the field drew it
    PcGxVertex *vertices;
    u32 vertexCount, vertexCapacity;
    PcBwObject *objects;
    u32 objectCount, objectCapacity;
    PcBwGrid grid;
    u8 *textures, *palettes;
    PcBwTextureName textureNames[PC_BW_TEXTURE_NAMES];
    u32 textureNameCount;
    PcBwEncounter encounter;
    PcBwLight light;
    double captureMs;
    // Its things have been made whole (rebuild.c): that is done once
    bool rebuilt;
    // The trees among them, which are plain bodies until the battle has its place
    struct PcBwStandingTree *trees;
    u32 treeCount, treeCapacity;
    // In map space, in the order of their vertices (grass.c, plants.c)
    PcBwTuft tufts[PC_BW_TUFTS];
    u32 tuftCount;
    // What stairs lie over, as x and z from and to: nothing grows there (stairs.c)
    float covers[PC_BW_COVERS][4];
    u32 coverCount;
} PcBwSnapshot;

// What was added from first to the end of the list is one tuft, rooted there
static inline void PcBwSnapshot_AddTuft(PcBwSnapshot *snapshot, u32 first, const float root[3]) {
    if (snapshot->vertexCount > first && snapshot->tuftCount < PC_BW_TUFTS)
        snapshot->tufts[snapshot->tuftCount++] =
            (PcBwTuft){ first, snapshot->vertexCount - first, { root[0], root[1], root[2] } };
}

// The battle view's own measures, in battle units, for the rule being played
enum { PC_BW_MAX_SLOTS = 6, PC_BW_EYES = 20 };
// The seventh camera of a rotation battle: the view its turns are played in
enum { PC_BW_EYE_TURNS = 6 };
// The scales a battle may stand at, battle units to a map unit. The first is the battle's own; the others, where a
// battle takes less of the map, are for where nothing can be shown at the ones before
enum { PC_BW_SCALES = 3 };
extern const float PcBwScales[PC_BW_SCALES];
typedef struct {
    // Battle units to a map unit, one of PcBwScales unless a developer fixed it (scaleFixed)
    float scale;
    // Where each Pokémon stands; the first ownCount are the player's
    float slots[PC_BW_MAX_SLOTS][3];
    u32 slotCount, ownCount;
    // The battle camera's way, as its eye and what it looks at: the command menu's view first, then the view the
    // opening pulls back to, then the rest of its path (where the opening starts, the close-up of the foe, the views
    // between them). The first two are held longest and have every line to every Pokémon tested; the others are
    // tested for what stands at the lens and in the camera's own place. eyeWeights says how much each counts.
    float eyes[PC_BW_EYES][2][3];
    float eyeWeights[PC_BW_EYES];
    u32 eyeCount;
    // Then, not counted there, how far the command view wanders while a command is waited for: a place is better for
    // showing each side's lead from these too, and what can go from before them goes
    u32 driftCount;
    // How tall and how wide a Pokémon is taken to be
    float bodyHeight, bodyHalfWidth;
    // No other scale is tried
    bool scaleFixed;
    // A larger scale too may have ground before a passing view, for want of better
    bool bearsGround;
} PcBwLayout;

enum {
    PC_BW_COST_TILE,     // a Pokémon on a wall, outside the map, or on the wrong kind of ground
    PC_BW_COST_LEVEL,    // the two sides' grounds apart
    PC_BW_COST_BETWEEN,  // walls and objects on the line between them
    PC_BW_COST_SIGHT,    // a camera's line to a Pokémon crossed
    PC_BW_COST_LENS,     // something at a camera's lens, or the camera under the ground
    PC_BW_COST_ROOM,     // little open ground round the player's side
    PC_BW_COST_DISTANCE, // away from where the encounter was
    PC_BW_COST_TURN,     // turned from the way the player faced
    PC_BW_COST_COUNT
};
// What makes a place one that cannot be shown
enum {
    PC_BW_FAULT_SLOT_WALL,    // a Pokémon in a wall
    PC_BW_FAULT_SLOT_OFF_MAP, // a Pokémon where the walk grid has nothing
    PC_BW_FAULT_SLOT_GROUND,  // a Pokémon on water in a land battle, or on land in one on water
    PC_BW_FAULT_SLOT_LEVEL,   // a Pokémon on another level than its side
    PC_BW_FAULT_SLOT_FLOOR,   // no drawn ground under a Pokémon: the map's geometry is not loaded there
    PC_BW_FAULT_SLOT_UNSEEN,  // the ground between the command camera and a Pokémon
    PC_BW_FAULT_EYE_BURIED,   // a camera under the ground
    PC_BW_FAULT_EYE_BLOCKED,  // something that stays right before the lens
    PC_BW_FAULT_VOID,         // too much of a view shows nothing: past the map's edge, or a room's missing sides
    PC_BW_FAULT_VIEW_HIDDEN,  // the ground between another camera and what it is there to show: borne for want of better
    PC_BW_FAULT_INDEX,        // the map could not be indexed
    PC_BW_FAULT_COUNT
};
typedef struct {
    float x, z, angle, cost;
} PcBwCandidate;
typedef struct {
    // The map point under the first of the player's Pokémon, the turn, and the height that becomes the battle's ground
    float x, z, angle, ground;
    // How far above that ground the foe's ground is, in battle units
    float foeLift;
    float cost, parts[PC_BW_COST_COUNT];
    // A fault no battle can stand with: any Pokémon in a wall, off the map, on the wrong kind of ground or on another
    // level, or a camera under the ground anywhere on its way
    bool hard;
    // Which: one bit for each PC_BW_FAULT_ (validate.c names them)
    u32 faults;
    // Nothing near the encounter holds a battle: the game's own background is used
    bool unfit;
    bool overridden;
    // The best of what was tried, for the diagnostics
    PcBwCandidate tried[64];
    u32 triedCount, searched;
    // Of a search that found nothing: how many of the places it tried had each hard fault. Of one whose places were
    // judged and none could be shown: how many had each fault, and how many were judged.
    u32 refused[PC_BW_FAULT_COUNT], judged;
    double solveMs;
    // The layout's scale that this place was found at: it holds at no other
    float scale;
} PcBwPlacement;

// A place fixed by hand: assets/battle_world/placements.tsv
typedef struct {
    bool found, original;
    bool hasSpot, hasAngle;
    // Nothing is fixed (found is false), but see PcBwLayout.bearsGround
    bool bearsGround;
    float x, z, angle;
    float scale;
} PcBwOverride;

// grid and ground
u8 PcBwGrid_Tile(const PcBwGrid *grid, float x, float z);
float PcBwGrid_Height(const PcBwGrid *grid, float x, float z, float fallback);

// placement.c
void PcBwPlace_ToMap(const PcBwLayout *layout, const PcBwPlacement *place, const float battle[3], float map[3]);
void PcBwPlace_ToBattle(const PcBwLayout *layout, const PcBwPlacement *place, const float map[3], float battle[3]);
typedef struct {
    float ownZ, foeZ;
} PcBwGroundSpan;
PcBwGroundSpan PcBwLayout_GroundSpan(const PcBwLayout *layout);

enum { PC_BW_BODY_POINTS = 5, PC_BW_LENS_RAYS = 5, PC_BW_CORNERS = 2 };
typedef struct {
    float from[3], target[3], nearPoint[PC_BW_LENS_RAYS][3];
    // Toward the picture's lower corners, over half the way to what the camera looks at
    float corners[PC_BW_CORNERS][3];
} PcBwView;
void PcBwPlace_View(const PcBwLayout *layout, const PcBwPlacement *place, u32 eye, PcBwView *view);
void PcBwPlace_BodyPoint(const PcBwLayout *layout, const PcBwPlacement *place, u32 slot, u32 point, float to[3]);

typedef struct PcBwIndex PcBwIndex;
PcBwIndex *PcBwIndex_Create(const PcBwSnapshot *snapshot);
void PcBwIndex_Destroy(PcBwIndex *index);
// Whether the line a..b, in map space, crosses a triangle of an object that is not hidden; which object, if asked
bool PcBwIndex_Crossed(PcBwIndex *index, const float a[3], const float b[3], u32 *object);
// Whether Crossed passes through faces drawn plain black (the skirt round a room), as the eye does
void PcBwIndex_SkipBlank(PcBwIndex *index, bool skip);
// The same, and through black faces with a picture on them too
void PcBwIndex_SkipBlack(PcBwIndex *index, bool skip);
// Has the ground count as nothing, to find what else stands on a line
void PcBwIndex_SkipTerrain(PcBwIndex *index, bool skip);
// Has all but the ground count as nothing
void PcBwIndex_OnlyTerrain(PcBwIndex *index, bool only);
// The cheapest place within PC_BW_NEAR_TILES squares of the encounter, or in the rings from .. to round it
enum { PC_BW_NEAR_TILES = 6, PC_BW_FAR_TILES = 12 };
void PcBwPlace_Solve(const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwOverride *fixed,
                     PcBwPlacement *out);
void PcBwPlace_SolveWithin(const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwOverride *fixed, int from,
                           int to, PcBwPlacement *out);

// The cost of one place (x, z and angle set by the caller), as the search would find it
void PcBwPlace_Evaluate(const PcBwSnapshot *snapshot, const PcBwLayout *layout, PcBwPlacement *place);
// The same with an index the caller has, since making one costs more than most places do
void PcBwPlace_EvaluateWith(const PcBwSnapshot *snapshot, const PcBwLayout *layout, PcBwPlacement *place, PcBwIndex *index);

// layout.c: the battle view's own places (btlv_mcss.c's default positions) and cameras (btlv_camera.c) for a rule
void PcBwLayout_For(PcBwLayout *layout, u32 rule, bool trainer);
// The margin, in map units, for one that is map units at the battle's own scale but is there for a lens
float PcBwLayout_Margin(const PcBwLayout *layout, float units);
// Puts the battle at another scale. A larger one than its own is held to all of the waiting camera's way
void PcBwLayout_SetScale(PcBwLayout *layout, float scale);
bool PcBwLayout_Larger(const PcBwLayout *layout);
// What each camera of a layout is for, for reports
const char *PcBwLayout_EyeName(const PcBwLayout *layout, u32 eye, bool trainer);

// validate.c: what is wrong with a place as it would be shown, found without the search's own costs
typedef struct {
    // One bit for each PC_BW_FAULT_ that was found, then by Pokémon and by camera
    u32 faults, slots[PC_BW_MAX_SLOTS], eyes[PC_BW_EYES];
    // How much of each camera's view shows nothing, 0 to 1
    float empty[PC_BW_EYES];
    // How much of the command view is black in a room or a cave, whatever it is that is black there
    float dark;
} PcBwVerdict;
u32 PcBwValidate_Run(const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place,
                     PcBwVerdict *verdict);
const char *PcBwValidate_Name(u32 fault);
// Why a place that is unfit is: the faults of the places judged, or of those searched, the commonest first
void PcBwValidate_Reason(const PcBwPlacement *place, char *text, size_t size);
// Finds a place, decides what goes from the map there, and judges it; a place that cannot be shown gives way to the
// next best, down to the last that the search kept, then to those further off (PC_BW_FAR_TILES), then to the best
// whose one fault is PC_BW_FAULT_VIEW_HIDDEN, and then to the game's own background (place->unfit). first, if asked, gets the
// verdict on the search's own choice, and tries how many places were judged.
bool PcBwValidate_Settle(PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwOverride *fixed,
                         PcBwPlacement *place, u32 *hidden, PcBwVerdict *first, u32 *tries);
// Settles at the layout's scale and, where nothing can be shown, at each larger one of PcBwScales in turn, everything
// anew; at those PC_BW_FAULT_VIEW_HIDDEN is not borne. Leaves the layout at the scale taken, or as it was when there is
// none. why, "" if the first scale did, says for each scale that did not why not.
bool PcBwValidate_SettleScales(PcBwSnapshot *snapshot, PcBwLayout *layout, const PcBwOverride *fixed,
                               PcBwPlacement *place, u32 *hidden, PcBwVerdict *first, u32 *tries, char *why, size_t size);

// chunk.c: makes objects of the things built into a chunk's mesh. Returns how many.
u32 PcBwChunk_Split(PcBwSnapshot *snapshot, u32 objectIndex);

// lighting.c: the field's clear colour and fog, read while its frame's state is set.
// toTarget is how far in front of the field's camera the player stands.
void PcBwLight_Read(PcBwLight *light, float toTarget);
// Where the fog begins and is thickest in a battle at this scale, in battle units from the battle's camera
void PcBwLight_FogRange(const PcBwLight *light, float scale, float range[2]);

// overrides.c
// Gives stairs their steps, for the place found, before anything grows round them; and whether they lie over a point (stairs.c)
void PcBwStairs_Stand(PcBwSnapshot *snapshot);
bool PcBwStairs_Cover(const PcBwSnapshot *snapshot, float x, float z);
// Stands the tall grass up for the place found (grass.c)
void PcBwGrass_Stand(PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place);
// And lavender and dry bushes, which until then are the field's pictures (plants.c)
void PcBwPlants_Stand(PcBwSnapshot *snapshot, const PcBwPlacement *place);
// Makes the dead trees of the Giant Chasm anew (deadwood.c)
void PcBwDeadwood_Stand(PcBwSnapshot *snapshot, const PcBwPlacement *place);

// sea.c, on the worker, before a place is looked for. PcBwSea_Level is for a battle on the water. PcBwSea_Extend
// carries the sea on past the loaded map, as far as PC_BW_SEA_ENDS map units from the player, and tells for
// each bearing (from south, toward east) whether the sea is what lies there, and its height.
enum { PC_BW_BEARINGS = 64, PC_BW_SEA_ENDS = 2600 };
void PcBwSea_Level(PcBwSnapshot *snapshot);
void PcBwSea_Extend(PcBwSnapshot *snapshot, bool seaward[PC_BW_BEARINGS], float *level);

// extend.c, on the worker: land past the map's loaded blocks, so that a battle does not end in haze a short way off.
// PcBwExtend_Keep copies the blocks as the field drew them, before they are mended; PcBwExtend_Land lays the copies
// round them once the place is found, past the sea, so that no place is chosen by them.
void PcBwExtend_Keep(const PcBwSnapshot *snapshot);
void PcBwExtend_Land(PcBwSnapshot *snapshot);

PcBwOverride PcBwOverride_Find(const PcBwEncounter *encounter);
void PcBwOverride_Free(void);

// visibility.c: marks the objects that go. Returns how many.
u32 PcBwVisibility_Clear(PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place, PcBwIndex *index);
bool PcBwValidate_Reuse(PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place,
                        u32 *hidden, PcBwVerdict *verdict);
u32 PcBwVisibility_Decide(PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place);

// repair.c: mends the snapshot in place, before it is placed
void PcBwRepair_Run(PcBwSnapshot *snapshot);
// rebuild.c: lets each side down to the floor that is drawn, by the least any of its Pokémon stands over it: a room's can lie a
// little under the height the field walks at
void PcBwRebuild_Settle(const PcBwSnapshot *snapshot, const PcBwLayout *layout, PcBwPlacement *place);
// Once it is placed, gives each tree that stays its leaves
void PcBwRebuild_Dress(PcBwSnapshot *snapshot);

// capture.c, on the game's thread, while the field is up. NULL when the field cannot be read, and why. at, if given,
// stands in for the player's place (the audit's).
PcBwSnapshot *PcBwCapture_Take(u32 rule, bool trainer, const float *at, const char **why);
void PcBwSnapshot_Free(PcBwSnapshot *snapshot);
// Gives back the vertices that Free keeps for the next snapshot
void PcBwSnapshot_FreeKept(void);
bool PcBwSnapshot_AddVertices(PcBwSnapshot *snapshot, const PcGxVertex *vertices, u32 count);
PcBwObject *PcBwSnapshot_AddObject(PcBwSnapshot *snapshot, u8 kind, u32 model);
// The name of a vertex's texture, "" for one without a name
const char *PcBwSnapshot_TextureName(const PcBwSnapshot *snapshot, u32 texture);

// scene.c
typedef struct {
    u32 first, count;
    u8 pipeline;
} PcBwDraw;
typedef struct {
    // The placed map, in battle space; generation changes whenever the vertices or the textures do
    const PcGxVertex *vertices;
    u32 vertexCount, generation;
    const u8 *textures, *palettes;
    const PcBwDraw *draws;
    u32 drawCount;
    // Battle space to clip space, row vectors, with the wide view's scale and shift in it
    float view[4][4];
    float sky[3];
    // Out of doors: how far down the scene the horizon lies (0 its top, 1 its bottom; it may be outside), below which
    // the far ground lies in haze. 0 for none: a room's or a cave's nothing is one colour.
    float horizon;
    // How far round the clouds of the sky have gone, in heights of the scene, and how much of them shows (0 for none)
    float clouds[2];
    // The rest of the sky, out of doors: how far right of the scene's middle the sun or the moon stands, in heights of
    // the scene; the hour (0 morning to 4 the dead of night); how much of the far hills shows (none over the sea);
    // and 1 where there is such a sky at all
    float heavens[4];
    // Up to eight shadows: where each falls (x, ground height, z) and its radius; then how soft and how dark
    float shadows[8][4];
    u32 shadowCount;
    float shadowSoftness, shadowStrength;
    float fog[4], fogRange[2];
    // A move's effect darkening or colouring the background: the colour, and how far toward it (0 to 1)
    float tint[4];
} PcBwFrame;
// clearing.c: the placed map as the frame draws it, with its tufts in battle space in the order of their vertices
typedef struct {
    const PcGxVertex *vertices;
    const PcBwDraw *draws;
    u32 drawCount;
    const PcBwTuft *tufts;
    u32 tuftCount;
} PcBwPlaced;
// The second list of draws, without the tufts that are in a ball's way. draws is NULL while there is none
typedef struct {
    PcBwDraw *draws;
    u32 count;
} PcBwClearing;
// The placed vertices first .. first + count were made from the snapshot's vertex: notes them if that is of a tuft.
// placed has room for PC_BW_TUFTS
void PcBwClearing_Note(const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place, u32 vertex,
                       u32 first, u32 count, PcBwTuft *placed, u32 *placedCount);
// Makes the second list for a spot and the eyes that look at it, and returns whether every eye then sees it
bool PcBwClearing_Open(PcBwClearing *clearing, const PcBwPlaced *map, const float spot[3], const float (*eyes)[3],
                       u32 eyeCount);
void PcBwClearing_Close(PcBwClearing *clearing);
// The list to draw: the second while there is one, else the map's own
const PcBwDraw *PcBwClearing_Draws(const PcBwClearing *clearing, const PcBwPlaced *map, u32 *count);

// NULL unless a battle is standing on its map this frame
const PcBwFrame *PcBattleWorld_Frame(void);
// From the field, once a battle is certain; then every battle frame, and when the battle is over
void PcBattleWorld_NewFrame(void);
void PcBattleWorld_Compose(void);
// Room for what lies at a spot of the battle's ground: until PcBattleWorld_Unclear the grass round it, and between it and
// each of the eyes, is left out. Returns whether every eye then sees the spot; always so on the game's own background.
bool PcBattleWorld_Clear(const float spot[3], const float (*eyes)[3], u32 eyeCount);
void PcBattleWorld_Unclear(void);
void PcBattleWorld_Shutdown(void);

// audit.c. Test aid: places and judges battles from the encounter squares of the whole zone, and logs how many could not
// be staged or shown and why.
void PcBattleWorld_Audit(void);

// debug.c
void PcBwDebug_Report(const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place);
void PcBwDebug_Draw(const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place);

#endif
