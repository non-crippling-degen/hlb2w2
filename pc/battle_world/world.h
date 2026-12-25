#ifndef POKEBW2_PC_BATTLE_WORLD_H
#define POKEBW2_PC_BATTLE_WORLD_H

// Battles staged in the place where they began. pc/BATTLE_WORLD.md follows the data through these files:
//   capture.c    the field's loaded map, drawn once more by the game's own renderer into map-space triangles that
//                keep the object each belongs to, with the game's walk grid and the textures of that moment
//   placement.c  where the battle stands on that map and which way it faces (a worker thread)
//   overrides.c  places fixed by hand, from a table
//   visibility.c objects that go, whole, for the whole battle
//   repair.c     what the field's camera never showed
//   lighting.c   the sky, the fog and the light of the hour
//   shadows.c    the shadow under each Pokémon, on the ground it stands on
//   scene.c      runs them, and hands the renderer each frame's view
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

enum { PC_BW_TERRAIN, PC_BW_BUILDING, PC_BW_ACTOR };
enum {
    PC_BW_OBJECT_HIDDEN = 1,    // left out of the battle, whole
    PC_BW_OBJECT_BILLBOARD = 2, // a flat picture the field turned to its camera
    PC_BW_OBJECT_ADDED = 4,     // made by a repair, not drawn by the field
};
typedef struct {
    float min[3], max[3];
    u32 firstVertex, vertexCount;
    // The model it is, as the game numbers its buildings, or the block's index for terrain
    u32 model;
    u8 kind, flags;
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
    float fogColor[3], fogNear, fogFar;
    // The direction the light comes from, in map space, for the shadows
    float sun[3];
} PcBwLight;

// Everything a battle takes from the field, read on the game's thread and not changed afterwards.
typedef struct {
    // clip[] holds a map-space position (w = 1); the rest of a vertex is as the field drew it
    PcGxVertex *vertices;
    u32 vertexCount, vertexCapacity;
    PcBwObject *objects;
    u32 objectCount, objectCapacity;
    PcBwGrid grid;
    u8 *textures, *palettes;
    PcBwEncounter encounter;
    PcBwLight light;
    double captureMs;
} PcBwSnapshot;

// The battle view's own measures, in battle units, for the rule being played
enum { PC_BW_MAX_SLOTS = 6, PC_BW_EYES = 8 };
typedef struct {
    // Battle units to a map unit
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
    // How tall and how wide a Pokémon is taken to be
    float bodyHeight, bodyHalfWidth;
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
typedef struct {
    float x, z, angle, cost;
} PcBwCandidate;
typedef struct {
    // The map point under the first of the player's Pokémon, the turn, and the height that becomes the battle's ground
    float x, z, angle, ground;
    // How far above that ground the foe's ground is, in battle units
    float foeLift;
    float cost, parts[PC_BW_COST_COUNT];
    // A fault no battle can stand with: a side's first Pokémon in a wall or off the map, the two sides on different
    // levels, a camera under the ground
    bool hard;
    // Nothing near the encounter holds a battle: the game's own background is used
    bool unfit;
    bool overridden;
    // The best of what was tried, for the diagnostics
    PcBwCandidate tried[64];
    u32 triedCount, searched;
    double solveMs;
} PcBwPlacement;

// A place fixed by hand: assets/battle_world/placements.tsv
typedef struct {
    bool found, original;
    bool hasSpot, hasAngle;
    float x, z, angle;
    float scale;
} PcBwOverride;

// grid and ground
u8 PcBwGrid_Tile(const PcBwGrid *grid, float x, float z);
float PcBwGrid_Height(const PcBwGrid *grid, float x, float z, float fallback);

// placement.c
void PcBwPlace_ToMap(const PcBwLayout *layout, const PcBwPlacement *place, const float battle[3], float map[3]);
void PcBwPlace_ToBattle(const PcBwLayout *layout, const PcBwPlacement *place, const float map[3], float battle[3]);
// Whether the line a..b, in map space, crosses a triangle of an object that is not hidden; which object, if asked
typedef struct PcBwIndex PcBwIndex;
PcBwIndex *PcBwIndex_Create(const PcBwSnapshot *snapshot);
void PcBwIndex_Destroy(PcBwIndex *index);
bool PcBwIndex_Crossed(PcBwIndex *index, const float a[3], const float b[3], u32 *object);
void PcBwPlace_Solve(const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwOverride *fixed,
                     PcBwPlacement *out);

// chunk.c: makes objects of the things built into a chunk's mesh. Returns how many.
u32 PcBwChunk_Split(PcBwSnapshot *snapshot, u32 objectIndex);

// lighting.c: the field's clear colour and fog, read while its frame's state is set. scale is battle units to a
// map unit.
// toTarget is how far in front of the field's camera the player stands.
void PcBwLight_Read(PcBwLight *light, float scale, float toTarget);

// overrides.c
PcBwOverride PcBwOverride_Find(const PcBwEncounter *encounter);

// visibility.c: marks the objects that go. Returns how many.
u32 PcBwVisibility_Decide(PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place);

// repair.c: mends the snapshot in place, before it is placed
void PcBwRepair_Run(PcBwSnapshot *snapshot);

// capture.c, on the game's thread, while the field is up. NULL when the field cannot be read.
PcBwSnapshot *PcBwCapture_Take(u32 rule, bool trainer);
void PcBwSnapshot_Free(PcBwSnapshot *snapshot);
bool PcBwSnapshot_AddVertices(PcBwSnapshot *snapshot, const PcGxVertex *vertices, u32 count);
PcBwObject *PcBwSnapshot_AddObject(PcBwSnapshot *snapshot, u8 kind, u32 model);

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
    // Up to eight shadows: where each falls (x, ground height, z) and its radius; then how soft and how dark
    float shadows[8][4];
    u32 shadowCount;
    float shadowSoftness, shadowStrength;
    float fog[4], fogRange[2];
    // A move's effect darkening or colouring the background: the colour, and how far toward it (0 to 1)
    float tint[4];
} PcBwFrame;
// NULL unless a battle is standing on its map this frame
const PcBwFrame *PcBattleWorld_Frame(void);
// From the field, once a battle is certain; then every battle frame, and when the battle is over
void PcBattleWorld_NewFrame(void);
// Test aid: places a battle from every encounter square of the loaded map (every few open squares where it has
// none) with each of the four facings, single and double, and logs how many could not be staged.
void PcBattleWorld_Audit(void);
void PcBattleWorld_Compose(void);
void PcBattleWorld_Shutdown(void);

// debug.c
void PcBwDebug_Report(const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place);
void PcBwDebug_Draw(const PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place);

#endif
