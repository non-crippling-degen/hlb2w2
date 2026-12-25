#include "battle_backdrop.h"
#include "field/field.h"
#include "field/field_camera.h"
#include "nnsys/g3d.h"
#include "system/game_system.h"
#include <SDL3/SDL.h>

typedef struct {
    float m[4][4];
} Matrix;

u8 PcGxBackdropTextures[PC_GX_TEX_BYTES], PcGxBackdropPalettes[PC_GX_PLTT_BYTES];

// Field vertices keep their materials; clip[] holds field world coordinates with the player at the origin.
static PcGxVertex *map;
static u32 mapCount, mapCapacity;
// The map as the battle sees it: clip[] holds battle world coordinates.
static PcGxVertex *placed;
static u32 placedCount;
static bool placedStale;
// The way the field's camera looked back along when the map was taken: the field's people are flat pictures that
// face it, and would lie tilted on the battle's ground
static float mapBack[3];
static PcGxVertex *arena;
static u32 arenaCapacity, arenaStart, arenaEnd;

static bool Enabled(void) {
    static int enabled = -1;
    if (enabled < 0) {
        // On unless POKEBW2_REAL_MAP_BATTLES=0 asks for the stock arenas
        const char *value = SDL_getenv("POKEBW2_REAL_MAP_BATTLES");
        enabled = !value || SDL_strcmp(value, "0") != 0;
    }
    return enabled;
}

static Matrix Multiply(Matrix a, Matrix b) {
    Matrix out = { 0 };
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            for (int k = 0; k < 4; k++)
                out.m[i][j] += a.m[i][k] * b.m[k][j];
    return out;
}

// Row vectors, as the geometry engine multiplies them.
static void Transform(const float in[4], const Matrix *m, float out[4]) {
    for (int j = 0; j < 4; j++)
        out[j] = in[0] * m->m[0][j] + in[1] * m->m[1][j] + in[2] * m->m[2][j] + in[3] * m->m[3][j];
}

static bool Invert(const Matrix *in, Matrix *out) {
    float a[4][8];
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++) {
            a[i][j] = in->m[i][j];
            a[i][j + 4] = i == j;
        }
    for (int column = 0; column < 4; column++) {
        int pivot = column;
        for (int row = column + 1; row < 4; row++)
            if (SDL_fabsf(a[row][column]) > SDL_fabsf(a[pivot][column]))
                pivot = row;
        if (SDL_fabsf(a[pivot][column]) < 1e-12f)
            return false;
        for (int j = 0; j < 8; j++) {
            float swap = a[column][j];
            a[column][j] = a[pivot][j];
            a[pivot][j] = swap;
        }
        float scale = 1.0f / a[column][column];
        for (int j = 0; j < 8; j++)
            a[column][j] *= scale;
        for (int row = 0; row < 4; row++) {
            float factor = a[row][column];
            if (row == column || factor == 0)
                continue;
            for (int j = 0; j < 8; j++)
                a[row][j] -= factor * a[column][j];
        }
    }
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            out->m[i][j] = a[i][j + 4];
    return true;
}

static Matrix Camera(void) {
    Matrix out = { 0 };
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 3; j++)
            out.m[i][j] = NNS_G3dGlb.cameraMtx.m[i][j] / 4096.0f;
    out.m[3][3] = 1;
    return out;
}

static Matrix Projection(void) {
    Matrix out;
    for (int i = 0; i < 4; i++)
        for (int j = 0; j < 4; j++)
            out.m[i][j] = NNS_G3dGlb.projMtx.m[i][j] / 4096.0f;
    return out;
}

void PcBattleBackdrop_CaptureField(const PcGxVertex *vertices, u32 count) {
    if (!Enabled())
        return;
    mapCount = 0;
    placedStale = true;
    // By the end of a field frame the global camera belongs to a later 2D pass, so ask the field for its own.
    Field *field = GSYS_GetField(g_GameSystem);
    VecFx32 eyeFx, targetFx;
    FieldCamera_GetEye(Field_GetCameraSystem(field), &eyeFx);
    FieldCamera_GetTarget(Field_GetCameraSystem(field), &targetFx);
    float eye[3] = { eyeFx.x / 4096.0f, eyeFx.y / 4096.0f, eyeFx.z / 4096.0f };
    float back[3] = { eye[0] - targetFx.x / 4096.0f, eye[1] - targetFx.y / 4096.0f, eye[2] - targetFx.z / 4096.0f };
    float length = SDL_sqrtf(back[0] * back[0] + back[1] * back[1] + back[2] * back[2]);
    float flat = SDL_sqrtf(back[0] * back[0] + back[2] * back[2]);
    if (!count || length == 0 || flat == 0)
        return;
    for (int i = 0; i < 3; i++)
        back[i] /= length;
    SDL_memcpy(mapBack, back, sizeof(mapBack));
    // The field camera never rolls: its right vector is level.
    float right[3] = { back[2] * length / flat, 0, -back[0] * length / flat };
    float up[3] = { back[1] * right[2] - back[2] * right[1], back[2] * right[0] - back[0] * right[2],
                    back[0] * right[1] - back[1] * right[0] };
    // The inverse of a look-at matrix: its rotation transposed, then the eye's position.
    Matrix toWorld = { { { right[0], right[1], right[2], 0 },
                         { up[0], up[1], up[2], 0 },
                         { back[0], back[1], back[2], 0 },
                         { eye[0], eye[1], eye[2], 1 } } };
    Matrix toEye, projection;
    SDL_memcpy(projection.m, PcGx.first_projection, sizeof(projection.m));
    if (!Invert(&projection, &toEye))
        return;
    if (count > mapCapacity) {
        PcGxVertex *grown = SDL_realloc(map, count * sizeof(*map));
        if (!grown)
            return;
        map = grown;
        mapCapacity = count;
    }
    // Put the player at the origin, so the battle can place the map without knowing the zone.
    VecFx32 player;
    FieldPlayer_GetWPos(Field_GetPlayer(field), &player);
    Matrix unproject = Multiply(toEye, toWorld);
    for (u32 i = 0; i < count; i++) {
        float clip[4] = { vertices[i].clip[0] / PcGx.projection_scale_x,
                          (vertices[i].clip[1] - vertices[i].clip[3] * PcGx.projection_shift_y) /
                              PcGx.projection_scale_y,
                          vertices[i].clip[2], vertices[i].clip[3] };
        map[i] = vertices[i];
        Transform(clip, &unproject, map[i].clip);
        map[i].clip[0] -= map[i].clip[3] * (player.x / 4096.0f);
        map[i].clip[1] -= map[i].clip[3] * (player.y / 4096.0f);
        map[i].clip[2] -= map[i].clip[3] * (player.z / 4096.0f);
    }
    mapCount = count;
    SDL_memcpy(PcGxBackdropTextures, PcGx.textures, sizeof(PcGxBackdropTextures));
    SDL_memcpy(PcGxBackdropPalettes, PcGx.palettes, sizeof(PcGxBackdropPalettes));
}

// One field grid square is 16 units. The battle's stages stand at z = 10 and z = -15 and its camera at z = 17.3.
static const float mapScale = 0.12f;

// Where the battle stands on the map: which way it faces, a quarter turn at a time, and the place on the map, from
// the player, that lies under the middle of the battle at the height of its ground.
static unsigned placeQuarter;
static float placeAt[3];
// No place near the player holds a battle: the game's own arena is drawn instead
static bool unfit;

// A place on the map, from where the battle stands, as the battle sees it
static void Turn(const float in[4], float out[4]) {
    static const float cosine[4] = { 1, 0, -1, 0 }, sine[4] = { 0, 1, 0, -1 };
    float w = in[3] != 0 ? in[3] : 1;
    float x = in[0] / w - placeAt[0], y = in[1] / w - placeAt[1], z = in[2] / w - placeAt[2];
    out[0] = (x * cosine[placeQuarter] - z * sine[placeQuarter]) * mapScale;
    out[1] = y * mapScale;
    out[2] = (x * sine[placeQuarter] + z * cosine[placeQuarter]) * mapScale;
    out[3] = 1;
}

// The map from above, in squares of half a grid square around the player: the level ground in each and the
// highest thing that stands in it. This is the map's own drawing, the only account of its ground the port has.
enum { GRID = 128, CELL = 8 };
static float groundLow[GRID * GRID], groundHigh[GRID * GRID];

static void GridPoint(float x, float y, float z, bool level) {
    int column = (int)SDL_floorf(x / CELL) + GRID / 2, row = (int)SDL_floorf(z / CELL) + GRID / 2;
    if (column < 0 || column >= GRID || row < 0 || row >= GRID)
        return;
    float *low = &groundLow[row * GRID + column], *high = &groundHigh[row * GRID + column];
    *high = SDL_max(*high, y);
    // The level ground nearest the player's own height: maps lay other planes far under theirs
    if (level && SDL_fabsf(y) < SDL_fabsf(*low))
        *low = y;
}

static void BuildGrid(void) {
    for (u32 i = 0; i < GRID * GRID; i++) {
        groundLow[i] = 1e9f;
        groundHigh[i] = -1e9f;
    }
    for (u32 i = 0; i + 2 < mapCount; i += 3) {
        float p[3][3];
        for (unsigned corner = 0; corner < 3; corner++) {
            const float *in = map[i + corner].clip;
            float w = in[3] != 0 ? in[3] : 1;
            for (unsigned axis = 0; axis < 3; axis++)
                p[corner][axis] = in[axis] / w;
        }
        // Level ground faces up; walls, trunks and the sprites that face the camera do not
        float u[3] = { p[1][0] - p[0][0], p[1][1] - p[0][1], p[1][2] - p[0][2] };
        float v[3] = { p[2][0] - p[0][0], p[2][1] - p[0][1], p[2][2] - p[0][2] };
        float normal[3] = { u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0] };
        float length = SDL_sqrtf(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
        bool level = length > 0 && SDL_fabsf(normal[1]) > 0.9f * length;
        for (unsigned corner = 0; corner < 3; corner++)
            GridPoint(p[corner][0], p[corner][1], p[corner][2], level);
        // Every square whose middle the triangle covers
        float area = normal[1];
        if (SDL_fabsf(area) < 1e-3f)
            continue;
        float minX = SDL_min(p[0][0], SDL_min(p[1][0], p[2][0])), maxX = SDL_max(p[0][0], SDL_max(p[1][0], p[2][0]));
        float minZ = SDL_min(p[0][2], SDL_min(p[1][2], p[2][2])), maxZ = SDL_max(p[0][2], SDL_max(p[1][2], p[2][2]));
        if (maxX - minX > GRID * CELL || maxZ - minZ > GRID * CELL)
            continue;
        for (float z = SDL_floorf(minZ / CELL) * CELL + CELL / 2; z <= maxZ; z += CELL) {
            for (float x = SDL_floorf(minX / CELL) * CELL + CELL / 2; x <= maxX; x += CELL) {
                float a = ((p[1][2] - p[2][2]) * (x - p[2][0]) + (p[2][0] - p[1][0]) * (z - p[2][2])) / -area;
                float b = ((p[2][2] - p[0][2]) * (x - p[2][0]) + (p[0][0] - p[2][0]) * (z - p[2][2])) / -area;
                float c = 1 - a - b;
                if (a < 0 || b < 0 || c < 0)
                    continue;
                GridPoint(x, a * p[0][1] + b * p[1][1] + c * p[2][1], z, level);
            }
        }
    }
}

// How bad a round patch of the map is to stand on at a height: squares with nothing drawn, with ground at another
// height, or with something standing in them. Its ground's height comes back in *height.
static float Patch(float centerX, float centerZ, float radius, float *height) {
    float cost = 0, sum = 0;
    unsigned found = 0;
    for (float z = centerZ - radius; z <= centerZ + radius; z += CELL) {
        for (float x = centerX - radius; x <= centerX + radius; x += CELL) {
            if ((x - centerX) * (x - centerX) + (z - centerZ) * (z - centerZ) > radius * radius)
                continue;
            int column = (int)SDL_floorf(x / CELL) + GRID / 2, row = (int)SDL_floorf(z / CELL) + GRID / 2;
            if (column < 0 || column >= GRID || row < 0 || row >= GRID) {
                cost += 8;
                continue;
            }
            float low = groundLow[row * GRID + column], high = groundHigh[row * GRID + column];
            if (low > 1e8f) {
                // Nothing level here: empty space, or the inside of something
                cost += high > -1e8f ? 10 : 8;
                continue;
            }
            sum += low;
            found++;
            // The player stands at height 0: ground much above or below it is a roof, a ledge or water
            if (SDL_fabsf(low) > 6)
                cost += 10;
            else if (high - low > 5)
                cost += 10;
        }
    }
    *height = found ? sum / found : 0;
    return cost;
}

// Finds where on the map the battle stands: the nearest place and facing where both sides have clear, level ground
// at one height, with little standing between them or before the camera.
static void Place(void) {
    static const float cosine[4] = { 1, 0, -1, 0 }, sine[4] = { 0, 1, 0, -1 };
    placedStale = false;
    placedCount = 0;
    unfit = false;
    PcGxVertex *grown = SDL_realloc(placed, mapCount * sizeof(*placed));
    if (!grown)
        return;
    placed = grown;
    BuildGrid();
    float best = 1e9f, bestSides = 0;
    for (unsigned quarter = 0; quarter < 4; quarter++) {
        for (float offsetZ = -192; offsetZ <= 192; offsetZ += CELL) {
            for (float offsetX = -192; offsetX <= 192; offsetX += CELL) {
                // The battle's places on the map: its own side at z = 10, the other at z = -15, the camera behind
                float own[2], other[2], height[2], unused;
                float ownZ = 10 / mapScale, otherZ = -15 / mapScale;
                own[0] = offsetX + ownZ * sine[quarter];
                own[1] = offsetZ + ownZ * cosine[quarter];
                other[0] = offsetX + otherZ * sine[quarter];
                other[1] = offsetZ + otherZ * cosine[quarter];
                float sides = Patch(own[0], own[1], 44, &height[0]) + Patch(other[0], other[1], 44, &height[1]);
                float cost = 3 * sides, between = 0;
                // Between the two
                for (float along = -11; along <= 6; along += 3) {
                    float z = along / mapScale;
                    between += Patch(offsetX + z * sine[quarter], offsetZ + z * cosine[quarter], 20, &unused);
                }
                cost += 2 * between;
                cost += 6 * SDL_fabsf(height[0] - height[1]);
                // Staying where the battle began, facing north, is best when all else is equal
                cost += 0.05f * (SDL_fabsf(offsetX) + SDL_fabsf(offsetZ)) + (quarter ? 2 : 0);
                if (cost < best) {
                    best = cost;
                    bestSides = sides + between / 4;
                    placeQuarter = quarter;
                    placeAt[0] = offsetX;
                    placeAt[1] = (height[0] + height[1]) / 2;
                    placeAt[2] = offsetZ;
                }
            }
        }
    }
    SDL_Log("Battle staged on the map at (%.0f, %.0f, %.0f) facing %u: cost %.0f, %.0f under the two sides",
            placeAt[0], placeAt[1], placeAt[2], placeQuarter, best, bestSides);
    // Even the best place leaves a good part of a side in something or over nothing: the game's own arena serves
    if (bestSides > 120) {
        unfit = true;
        return;
    }
    for (u32 i = 0; i + 2 < mapCount; i += 3) {
        // Cut away whatever stands tall between the camera and the player's stage, and the player's own sprite,
        // which faces the field camera and would lie tilted between the stages.
        bool hides = false;
        unsigned player = 0;
        float q[3][3];
        for (unsigned corner = 0; corner < 3; corner++) {
            const float *in = map[i + corner].clip;
            float w = in[3] != 0 ? in[3] : 1;
            for (unsigned axis = 0; axis < 3; axis++)
                q[corner][axis] = in[axis] / w;
        }
        float u[3] = { q[1][0] - q[0][0], q[1][1] - q[0][1], q[1][2] - q[0][2] };
        float v[3] = { q[2][0] - q[0][0], q[2][1] - q[0][1], q[2][2] - q[0][2] };
        float normal[3] = { u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0] };
        float length = SDL_sqrtf(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
        float facing = normal[0] * mapBack[0] + normal[1] * mapBack[1] + normal[2] * mapBack[2];
        // A small flat picture that faced the field's camera: a person, not a part of the place
        bool picture = length > 0 && SDL_fabsf(facing) > 0.985f * length && SDL_fabsf(u[0]) + SDL_fabsf(u[2]) < 64 &&
                       SDL_fabsf(v[0]) + SDL_fabsf(v[2]) < 64 && SDL_fabsf(mapBack[1]) < 0.95f;
        for (unsigned corner = 0; corner < 3; corner++) {
            placed[placedCount + corner] = map[i + corner];
            Turn(map[i + corner].clip, placed[placedCount + corner].clip);
            const float *at = placed[placedCount + corner].clip;
            const float *in = map[i + corner].clip;
            float w = in[3] != 0 ? in[3] : 1;
            hides |= at[1] > 1 && at[2] > 6;
            player += in[1] / w > 2 && (in[0] / w) * (in[0] / w) + (in[2] / w) * (in[2] / w) < 24 * 24;
        }
        if (!hides && player != 3 && !picture)
            placedCount += 3;
    }
}

BOOL PcBattleBackdrop_Active(void) {
    if (mapCount && placedStale)
        Place();
    return mapCount != 0 && !unfit;
}

void PcBattleBackdrop_ArenaBegin(void) {
    if (!PcBattleBackdrop_Active())
        return;
    NNS_G3dGeFlushBuffer();
    arenaStart = PcGx.vertex_count;
}

void PcBattleBackdrop_ArenaEnd(void) {
    if (!PcBattleBackdrop_Active())
        return;
    NNS_G3dGeFlushBuffer();
    arenaEnd = PcGx.vertex_count;
}

void PcBattleBackdrop_Compose(void) {
    u32 start = arenaStart, count = arenaEnd > arenaStart && arenaEnd <= PcGx.vertex_count ? arenaEnd - arenaStart : 0;
    arenaStart = arenaEnd = 0;
    if (!PcBattleBackdrop_Active())
        return;
    if (!placedCount || PcGx.vertex_count + placedCount > PC_GX_MAX_VERTICES)
        return;
    if (count > arenaCapacity) {
        PcGxVertex *grown = SDL_realloc(arena, count * sizeof(*arena));
        if (!grown)
            return;
        arena = grown;
        arenaCapacity = count;
    }
    // Order the list as the arena model, then the map, then the rest of the battle.
    SDL_memcpy(arena, PcGx.vertices + start, count * sizeof(*arena));
    SDL_memmove(PcGx.vertices + count + placedCount, PcGx.vertices, start * sizeof(*PcGx.vertices));
    SDL_memmove(PcGx.vertices + count + placedCount + start, PcGx.vertices + start + count,
                (PcGx.vertex_count - start - count) * sizeof(*PcGx.vertices));
    SDL_memcpy(PcGx.vertices, arena, count * sizeof(*arena));
    Matrix view = Multiply(Camera(), Projection());
    PcGxVertex *out = PcGx.vertices + count;
    for (u32 i = 0; i < placedCount; i++) {
        out[i] = placed[i];
        Transform(placed[i].clip, &view, out[i].clip);
        out[i].clip[0] *= PcGx.projection_scale_x;
        out[i].clip[1] = out[i].clip[1] * PcGx.projection_scale_y + out[i].clip[3] * PcGx.projection_shift_y;
    }
    PcGx.vertex_count += placedCount;
    PcGx.backdrop_far_count = count;
    PcGx.backdrop_count = count + placedCount;
}
