// The field's loaded map as map-space triangles. Project Eidos builds its battle maps from the game's files with
// readers of its own; this port runs the game's own map loader and model renderer, so the map that is already loaded
// is drawn once more, chunk by chunk and prop by prop, with the geometry layer keeping eye-space positions. The
// field camera's matrix is then taken off them. Nothing depends on what the last frame showed: every loaded chunk and
// every prop on it is drawn whether or not the field's camera saw it.
#include "world.h"
#include "../texture_detail.h"
#include "constants/directions.h"
#include "field/field.h"
#include "field/field_environment.h"
#include "field/field_g3d_mapper.h"
#include "field/field_internal.h"
#include "field/field_map.h"
#include "field/field_map_chunk.h"
#include "field/field_player.h"
#include "field/field_prop.h"
#include "field/player_state.h"
#include "gfl/g3d.h"
#include "nnsys/g3d.h"
#include "system/area_data.h"
#include "system/game_data.h"
#include "system/game_system.h"
#include <SDL3/SDL.h>
#include <math.h>

static const float pi = 3.14159265358979f;

// The camera's matrix, taken back off an eye-space point (row vectors: eye = map * rotation + translation)
static struct {
    float rotation[3][3], translation[3];
} camera;

static void ReadCamera(void) {
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++)
            camera.rotation[i][j] = NNS_G3dGlb.cameraMtx.m[i][j] / 4096.0f;
        camera.translation[i] = NNS_G3dGlb.cameraMtx.m[3][i] / 4096.0f;
    }
}

static void ToMap(float point[4]) {
    float eye[3] = { point[0] - camera.translation[0], point[1] - camera.translation[1],
                     point[2] - camera.translation[2] };
    // The rotation's inverse is its transpose
    for (int i = 0; i < 3; i++)
        point[i] = eye[0] * camera.rotation[i][0] + eye[1] * camera.rotation[i][1] + eye[2] * camera.rotation[i][2];
    point[3] = 1;
}

// Takes what was drawn since `first` out of the frame's list as one object
static void Take(PcBwSnapshot *snapshot, u32 first, u8 kind, u32 model) {
    NNS_G3dGeFlushBuffer();
    u32 count = PcGx.vertex_count - first;
    PcGx.vertex_count = first;
    if (!count)
        return;
    PcBwObject *object = PcBwSnapshot_AddObject(snapshot, kind, model);
    if (!object || !PcBwSnapshot_AddVertices(snapshot, PcGx.vertices + first, count)) {
        if (object)
            snapshot->objectCount--;
        return;
    }
    object->vertexCount = count;
    for (int i = 0; i < 3; i++) {
        object->min[i] = 1e30f;
        object->max[i] = -1e30f;
    }
    for (u32 i = 0; i < count; i++) {
        float *at = snapshot->vertices[object->firstVertex + i].clip;
        ToMap(at);
        for (int axis = 0; axis < 3; axis++) {
            object->min[axis] = fminf(object->min[axis], at[axis]);
            object->max[axis] = fmaxf(object->max[axis], at[axis]);
        }
    }
}

static void CopyName(PcBwName out, const NNSG3dResName *name) {
    SDL_memcpy(out, name->name, sizeof(name->name));
    out[sizeof(name->name)] = 0;
}

// The names of a model's textures, with the place in the texture memory each is bound to. A block of another area can
// be there before its textures are, which the field's camera does not get to see: the faces without them are left out.
static void NameTextures(PcBwSnapshot *snapshot, const NNSG3dResMdl *model, PcBwObject *object) {
    bool missing = false;
    const NNSG3dResMat *materials = NNS_G3dGetMat(model);
    const NNSG3dResDict *names = (const NNSG3dResDict *)((const u8 *)materials + materials->ofsDictTexToMatList);
    for (u32 i = 0; i < names->numEntry; i++) {
        const NNSG3dResDictTexToMatIdxData *users = NNS_G3dGetResDataByIdx(names, i);
        if (!users->numIdx || snapshot->textureNameCount == PC_BW_TEXTURE_NAMES)
            continue;
        const NNSG3dResMatData *material = NNS_G3dGetMatDataByIdx(materials, ((const u8 *)materials + users->offset)[0]);
        if (!(material->texImageParam >> 26 & 7)) {
            missing = true;
            continue;
        }
        if (*PcBwSnapshot_TextureName(snapshot, material->texImageParam))
            continue;
        PcBwTextureName *entry = &snapshot->textureNames[snapshot->textureNameCount++];
        entry->texture = material->texImageParam & PC_BW_TEXTURE_BITS;
        CopyName(entry->name, NNS_G3dGetResNameByIdx(names, i));
    }
    u32 kept = 0;
    for (u32 v = 0; missing && v < object->vertexCount; v += 3) {
        const PcGxVertex *triangle = &snapshot->vertices[object->firstVertex + v];
        if (!(triangle->texture >> 26 & 7))
            continue;
        SDL_memmove(&snapshot->vertices[object->firstVertex + kept], triangle, 3 * sizeof(*triangle));
        kept += 3;
    }
    if (missing)
        object->vertexCount = kept;
    if (!object->vertexCount)
        snapshot->objectCount--;
}

static void DrawChunk(PcBwSnapshot *snapshot, FieldG3DMapper *mapper, FieldPropSystem *props, u32 index) {
    FieldChunk *chunk = mapper->chunkHandles[index].chunk;
    if (!chunk || !FieldChunk_IsActive(chunk) || !FieldChunk_GetModel(chunk) || !FieldChunk_GetModel(chunk)->resMdl)
        return;
    VecFx32 saved, moved;
    FieldChunk_GetWorldPos(chunk, &saved);
    VEC_Add(&saved, &mapper->chunkBasePos, &moved);
    FieldChunk_SetWorldPos(chunk, &moved);
    u32 first = PcGx.vertex_count;
    FieldChunk_RenderMap(chunk);
    u32 taken = snapshot->objectCount;
    Take(snapshot, first, PC_BW_TERRAIN, index);
    if (snapshot->objectCount != taken)
        NameTextures(snapshot, FieldChunk_GetModel(chunk)->resMdl, &snapshot->objects[taken]);
    // Each prop on the chunk is an object of its own, as FieldChunk_RenderProps draws them
    FieldPropResInstanceHandle *handles = chunk->propResBank ? chunk->propResBank->handles : NULL;
    u32 count = chunk->propResBank ? chunk->propResBank->count : 0;
    for (u32 i = 0; handles && i < chunk->propCapacity1; i++) {
        u32 resource = chunk->propInstances[i].resIndex;
        if (resource == 0xffffffff || resource >= count)
            continue;
        NNSG3dRenderObj *object = GFL_G3DMdlGetEngineModel(GFL_G3DActorGetMdl(handles[resource].actor));
        if (!object->resMdl)
            continue;
        MtxFx43 matrix;
        NNS_G3dGeLoadMtx43(&NNS_G3dGlb.cameraMtx);
        VEC_Add(&moved, &chunk->propInstances[i].pos.position, &matrix.rt.trans);
        MTX_RotY33_(&matrix.rt.rot, FX_SinIdx(chunk->propInstances[i].pos.rotationY),
                    FX_CosIdx(chunk->propInstances[i].pos.rotationY));
        NNS_G3dGeMultMtx43(&matrix);
        first = PcGx.vertex_count;
        PcTextureDetail_DispatchDraw(object);
        FieldPropResInfo *info = FieldPropSystem_GetResInfo(props, resource);
        taken = snapshot->objectCount;
        Take(snapshot, first, PC_BW_BUILDING, info ? info->resId : resource);
        if (snapshot->objectCount == taken)
            continue;
        const NNSG3dResMdlSet *models = NNS_G3dGetMdlSet(GFL_G3DResGetResData(GFL_G3DMdlGetMdlResource(GFL_G3DActorGetMdl(handles[resource].actor))));
        CopyName(snapshot->objects[taken].name, NNS_G3dGetResNameByIdx(&models->dict, 0));
        NameTextures(snapshot, object->resMdl, &snapshot->objects[taken]);
    }
    FieldChunk_SetWorldPos(chunk, &saved);
}

static void ReadGrid(PcBwSnapshot *snapshot, FieldG3DMapper *mapper) {
    enum { REACH = 28 };
    PcBwGrid *grid = &snapshot->grid;
    grid->width = grid->depth = 2 * REACH + 1;
    grid->originX = (floorf(snapshot->encounter.player[0] / PC_BW_TILE) - REACH) * PC_BW_TILE;
    grid->originZ = (floorf(snapshot->encounter.player[2] / PC_BW_TILE) - REACH) * PC_BW_TILE;
    grid->tiles = SDL_calloc((size_t)(grid->width * grid->depth), 1);
    grid->heights = SDL_calloc((size_t)(grid->width * grid->depth), sizeof(float));
    if (!grid->tiles || !grid->heights) {
        grid->width = grid->depth = 0;
        return;
    }
    for (int row = 0; row < grid->depth; row++) {
        for (int column = 0; column < grid->width; column++) {
            // The layer nearest the player's own height, as the player's own steps are checked
            VecFx32 at = { (fx32)((grid->originX + (column + 0.5f) * PC_BW_TILE) * 4096),
                           (fx32)(snapshot->encounter.player[1] * 4096),
                           (fx32)((grid->originZ + (row + 0.5f) * PC_BW_TILE) * 4096) };
            MapTerrainBuf terrain;
            u8 tile = PC_BW_OUTSIDE;
            if (FieldG3DMapper_GetTerrain(mapper, &at, &terrain) && terrain.tileType != TILE_TYPE_NONE) {
                u32 flags = GetTileFlags(terrain.tileType);
                tile = MapTile_BlocksCollision(terrain.tileType) ? PC_BW_WALL
                       : (flags & TILE_FLAG_WATER)                ? PC_BW_WATER
                                                                  : PC_BW_FLOOR;
                if (flags & TILE_FLAG_ENCOUNT)
                    tile |= PC_BW_TILE_ENCOUNTER;
                grid->heights[row * grid->width + column] = terrain.height / 4096.0f;
            }
            grid->tiles[row * grid->width + column] = tile;
        }
    }
}

PcBwSnapshot *PcBwCapture_Take(u32 rule, bool trainer, const float *at, const char **why) {
    Field *field = g_GameSystem ? GSYS_GetField(g_GameSystem) : NULL;
    *why = "the field was not up";
    if (!field || !Field_CheckMapLoadFinished(field) || !Field_GetPlayer(field))
        return NULL;
    FieldG3DMapper *mapper = Field_GetG3DMapper(field);
    if (!mapper || !mapper->chunkDatIds || !mapper->chunkHandles)
        return NULL;
    *why = "no memory for the map";
    Uint64 start = SDL_GetPerformanceCounter();
    PcBwSnapshot *snapshot = SDL_calloc(1, sizeof(*snapshot));
    if (!snapshot)
        return NULL;
    snapshot->textures = SDL_malloc(PC_GX_TEX_BYTES);
    snapshot->palettes = SDL_malloc(PC_GX_PLTT_BYTES);
    if (!snapshot->textures || !snapshot->palettes) {
        PcBwSnapshot_Free(snapshot);
        return NULL;
    }
    PcBwEncounter *encounter = &snapshot->encounter;
    FieldPlayer *player = Field_GetPlayer(field);
    VecFx32 position;
    FieldPlayer_GetWPos(player, &position);
    encounter->player[0] = position.x / 4096.0f;
    encounter->player[1] = position.y / 4096.0f;
    encounter->player[2] = position.z / 4096.0f;
    if (at)
        SDL_memcpy(encounter->player, at, sizeof(encounter->player));
    u16 direction = FieldPlayer_GetFaceDir(player);
    encounter->facing = direction == DIR_LEFT ? pi / 2 : direction == DIR_DOWN ? pi : direction == DIR_RIGHT ? -pi / 2 : 0;
    encounter->zone = Field_GetPlayerStateZoneID(field);
    encounter->season = GameData_GetSeason(GSYS_GetGameData(g_GameSystem));
    encounter->timeZone = (u8)Field_GetDayPeriod(field);
    encounter->weather = (u8)FieldWeather_GetWeatherId(Field_GetWeatherSystem(field));
    encounter->rule = (u8)rule;
    encounter->trainer = trainer;
    encounter->environment = FieldPlayer_GetExState(player) == FLD_PLAYER_EXSTATE_SURF ? PC_BW_SURF
                             : AreaData_IsExterior(Field_GetAreaData(field))           ? PC_BW_LAND
                                                                                       : PC_BW_INDOOR;

    // The field's own camera and lights, as its frame sets them; then every chunk, seen or not
    bool wide = PcGx.wide_scene;
    u32 kept = PcGx.vertex_count;
    PcGx.wide_scene = false;
    PcGx.eye_capture = true;
    PcGx.eye_capture_full = false;
    GFL_G3DSysReset();
    FieldLight_Flush(field->lightSystem, TRUE);
    GFL_G3DCameraFlush(field->g3dCamera);
    GFL_G3DLightFlush(field->g3dLights);
    ReadCamera();
    float ahead = -(encounter->player[0] * camera.rotation[0][2] + encounter->player[1] * camera.rotation[1][2] +
                    encounter->player[2] * camera.rotation[2][2] + camera.translation[2]);
    PcBwLight_Read(&snapshot->light, 0.18f, ahead);
    FieldPropSystem *props = FieldG3DMapper_GetBMSystem(mapper);
    // The field reads the map a little each frame as the player walks: a battle begun just past the middle of a chunk
    // has up to half of its map still to come. It is read to its end now, as the field does when it opens.
    u32 unread = 0;
    for (u32 i = 0; i < mapper->chunkCapacity; i++) {
        unread += mapper->chunkHandles[i].chunk->loader.state != FIELD_CHUNK_LOAD_NONE;
        FieldChunk_LoadFullSync(mapper->chunkHandles[i].chunk);
    }
    if (unread)
        SDL_Log("Battle world: %u of the map's chunks were still being read", (unsigned)unread);
    for (u32 i = 0; i < mapper->chunkCapacity; i++)
        DrawChunk(snapshot, mapper, props, i);
    // Doors and the other props that move are drawn apart from their chunks
    for (u32 i = 0; props && i < 7; i++) {
        if (!props->handles[i])
            continue;
        u32 first = PcGx.vertex_count;
        FieldPropHandle_Draw(props->handles[i]);
        Take(snapshot, first, PC_BW_BUILDING, 0x10000 + i);
    }
    NNS_G3dGeFlushBuffer();
    PcGx.vertex_count = kept;
    PcGx.eye_capture = false;
    PcGx.wide_scene = wide;
    if (PcGx.eye_capture_full)
        SDL_Log("Battle world: the map has more triangles than the list holds; some were left out");

    SDL_memcpy(snapshot->textures, PcGx.textures, PC_GX_TEX_BYTES);
    SDL_memcpy(snapshot->palettes, PcGx.palettes, PC_GX_PLTT_BYTES);
    ReadGrid(snapshot, mapper);
    u32 drawn = snapshot->objectCount;
    for (u32 i = 0; i < drawn; i++)
        if (snapshot->objects[i].kind == PC_BW_TERRAIN)
            PcBwChunk_Split(snapshot, i);
    snapshot->captureMs =
        (double)(SDL_GetPerformanceCounter() - start) * 1000.0 / (double)SDL_GetPerformanceFrequency();
    if (!snapshot->vertexCount || !snapshot->grid.width) {
        *why = "nothing of the map was loaded";
        PcBwSnapshot_Free(snapshot);
        return NULL;
    }
    return snapshot;
}
