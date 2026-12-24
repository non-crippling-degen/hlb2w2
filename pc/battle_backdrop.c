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

// Turns the map a quarter turn at a time about the player.
static void Turn(const float in[4], unsigned quarter, float out[4]) {
    static const float cosine[4] = { 1, 0, -1, 0 }, sine[4] = { 0, 1, 0, -1 };
    out[0] = (in[0] * cosine[quarter] - in[2] * sine[quarter]) * mapScale;
    out[1] = in[1] * mapScale;
    out[2] = (in[0] * sine[quarter] + in[2] * cosine[quarter]) * mapScale;
    out[3] = in[3];
}

static void Place(void) {
    placedStale = false;
    placedCount = 0;
    PcGxVertex *grown = SDL_realloc(placed, mapCount * sizeof(*placed));
    if (!grown)
        return;
    placed = grown;
    // Face the way that leaves the least scenery standing between the two stages, north unless another is clearer.
    unsigned best = 0;
    u32 bestBlocked = 0;
    for (unsigned quarter = 0; quarter < 4; quarter++) {
        u32 blocked = 0;
        for (u32 i = 0; i < mapCount; i++) {
            float at[4];
            Turn(map[i].clip, quarter, at);
            blocked += at[1] > 1.5f && SDL_fabsf(at[0]) < 8 && at[2] > -18 && at[2] < 12;
        }
        if (!quarter || blocked < bestBlocked) {
            best = quarter;
            bestBlocked = blocked;
        }
    }
    for (u32 i = 0; i + 2 < mapCount; i += 3) {
        // Cut away whatever stands tall between the camera and the player's stage, and the player's own sprite,
        // which faces the field camera and would lie tilted between the stages.
        bool hides = false, raised = false;
        unsigned close = 0;
        for (unsigned corner = 0; corner < 3; corner++) {
            placed[placedCount + corner] = map[i + corner];
            Turn(map[i + corner].clip, best, placed[placedCount + corner].clip);
            const float *at = placed[placedCount + corner].clip;
            hides |= at[1] > 1 && at[2] > 6;
            raised |= at[1] > 2 * mapScale;
            close += at[0] * at[0] + at[2] * at[2] < 24 * mapScale * 24 * mapScale;
        }
        if (!hides && !(raised && close == 3))
            placedCount += 3;
    }
}

BOOL PcBattleBackdrop_Active(void) {
    return mapCount != 0;
}

void PcBattleBackdrop_ArenaBegin(void) {
    if (!mapCount)
        return;
    NNS_G3dGeFlushBuffer();
    arenaStart = PcGx.vertex_count;
}

void PcBattleBackdrop_ArenaEnd(void) {
    if (!mapCount)
        return;
    NNS_G3dGeFlushBuffer();
    arenaEnd = PcGx.vertex_count;
}

void PcBattleBackdrop_Compose(void) {
    u32 start = arenaStart, count = arenaEnd > arenaStart && arenaEnd <= PcGx.vertex_count ? arenaEnd - arenaStart : 0;
    arenaStart = arenaEnd = 0;
    if (!mapCount)
        return;
    if (placedStale)
        Place();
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
