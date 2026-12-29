// The field's loaded map as map-space triangles. Project Eidos builds its battle maps from the game's files with
// readers of its own; this port runs the game's own map loader and model renderer, so the map that is already loaded
// is drawn once more, chunk by chunk and prop by prop, with the geometry layer keeping eye-space positions. The
// field camera's matrix is then taken off them. Nothing depends on what the last frame showed: every loaded chunk and
// every prop on it is drawn whether or not the field's camera saw it.
#include "shapes.h"
#include "../texture_detail.h"
#include "constants/directions.h"
#include "field/field.h"
#include "field/field_environment.h"
#include "field/field_g3d_mapper.h"
#include "field/field_internal.h"
#include "field/field_map.h"
#include "field/field_map_chunk.h"
#include "field/field_nogrid_mapper.h"
#include "field/field_player.h"
#include "field/field_prop.h"
#include "field/field_rail.h"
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

// A model may reach so far past its block, as Dragonspiral Tower's does, that its middle lies on another. What is there becomes
// ground of its own, or its block would pass for one that is not there and be filled with a neighbour (extend.c).
static void PartOverhang(PcBwSnapshot *snapshot, u32 index, float x, float z) {
    // Woods and banks reach a few squares into the next block, and stay
    const float half = 16 * PC_BW_TILE, reach = 4 * PC_BW_TILE;
    PcBwObject whole = snapshot->objects[index];
    PcGxVertex *vertices = snapshot->vertices + whole.firstVertex;
    if (fabsf((whole.min[0] + whole.max[0]) / 2 - x) < half && fabsf((whole.min[2] + whole.max[2]) / 2 - z) < half)
        return;
    PcGxVertex *sorted = SDL_malloc(whole.vertexCount * sizeof(*sorted));
    PcBwObject *past = sorted ? PcBwSnapshot_AddObject(snapshot, PC_BW_TERRAIN, whole.model) : NULL;
    if (!past) {
        SDL_free(sorted);
        return;
    }
    PcBwObject *parts[2] = { &snapshot->objects[index], past };
    u32 count = 0;
    for (int part = 0; part < 2; part++) {
        parts[part]->firstVertex = whole.firstVertex + count;
        for (int axis = 0; axis < 3; axis++) {
            parts[part]->min[axis] = 1e30f;
            parts[part]->max[axis] = -1e30f;
        }
        for (u32 v = 0; v + 2 < whole.vertexCount; v += 3) {
            const PcGxVertex *t = &vertices[v];
            bool beyond = false;
            for (int corner = 0; corner < 3; corner++)
                beyond |= fabsf(t[corner].clip[0] - x) > half + reach || fabsf(t[corner].clip[2] - z) > half + reach;
            if (beyond != (part == 1))
                continue;
            SDL_memcpy(sorted + count, t, 3 * sizeof(*t));
            count += 3;
            for (int corner = 0; corner < 3; corner++)
                for (int axis = 0; axis < 3; axis++) {
                    parts[part]->min[axis] = fminf(parts[part]->min[axis], t[corner].clip[axis]);
                    parts[part]->max[axis] = fmaxf(parts[part]->max[axis], t[corner].clip[axis]);
                }
        }
        parts[part]->vertexCount = whole.firstVertex + count - parts[part]->firstVertex;
    }
    SDL_memcpy(vertices, sorted, count * sizeof(*sorted));
    SDL_free(sorted);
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
    if (snapshot->objectCount != taken)
        PartOverhang(snapshot, taken, (float)moved.x / FX32_ONE, (float)moved.z / FX32_ONE);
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

// A texel's colour, 0 to 31 each, of a picture with a palette and nothing between clear and solid. False for any other
static bool ReadTexel(const PcBwSnapshot *snapshot, const PcGxVertex *paint, int x, int y, int color[3]) {
    const u32 format = (paint->texture >> 26) & 7;
    if (format < 2 || format > 4 || !PcBwTexels_Alpha(snapshot, paint->texture, x, y))
        return false;
    const u32 at = (paint->palette & 0xffff) * (format == 2 ? 8 : 16) + PcBwTexels_Colour(snapshot, paint->texture, x, y) * 2;
    const u32 value = snapshot->palettes[at % PC_GX_PLTT_BYTES] | snapshot->palettes[(at + 1) % PC_GX_PLTT_BYTES] << 8;
    for (int i = 0; i < 3; i++)
        color[i] = (value >> (5 * i)) & 31;
    return true;
}

static bool Black(const PcBwSnapshot *snapshot, const PcGxVertex t[3]) {
    // The middle first, which most faces are told by
    static const float parts[4][3] = {
        { 1 / 3.0f, 1 / 3.0f, 1 / 3.0f }, { 0.8f, 0.1f, 0.1f }, { 0.1f, 0.8f, 0.1f }, { 0.1f, 0.1f, 0.8f }
    };
    for (int i = 0; i < 4; i++) {
        float uv[2];
        int color[3];
        for (int axis = 0; axis < 2; axis++)
            uv[axis] = t[0].uv[axis] * parts[i][0] + t[1].uv[axis] * parts[i][1] + t[2].uv[axis] * parts[i][2];
        if (!ReadTexel(snapshot, t, (int)floorf(uv[0]), (int)floorf(uv[1]), color) || color[0] + color[1] + color[2] > 3)
            return false;
    }
    return true;
}

// Out of doors a doorway or a wall that the field's camera hardly shows is one black corner of a picture, stretched over the
// whole of it. From a battle's low camera it is a hole in the scene: it takes the colour of the rest of its picture instead,
// in a shade that light reaches at the foot. What lies level is a hole or a shadow, and stays.
static void ShadeBlack(PcBwSnapshot *snapshot) {
    const float least = 100, deep = 0.35f, foot = 0.9f;
    // The last picture's colours, for a thing's faces follow one another
    u32 texture = 0, palette = 0;
    float sum[3] = { 0 }, count = 0;
    for (u32 v = 0; v + 2 < snapshot->vertexCount; v += 3) {
        PcGxVertex *t = &snapshot->vertices[v];
        float a[3], b[3];
        for (int axis = 0; axis < 3; axis++) {
            a[axis] = t[1].clip[axis] - t[0].clip[axis];
            b[axis] = t[2].clip[axis] - t[0].clip[axis];
        }
        const float x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
        const float twice = sqrtf(x * x + y * y + z * z);
        if (twice < 2 * least || fabsf(y) > 0.8f * twice || !Black(snapshot, t))
            continue;
        const bool same = count > 0 && t->texture == texture && t->palette == palette;
        if (!same) {
            texture = t->texture;
            palette = t->palette;
            count = sum[0] = sum[1] = sum[2] = 0;
        }
        for (int row = 0; !same && row < PcBwTexels_Height(t->texture); row++)
            for (int column = 0; column < PcBwTexels_Width(t->texture); column++) {
                int color[3];
                if (!ReadTexel(snapshot, t, column, row, color) || color[0] + color[1] + color[2] <= 3)
                    continue;
                for (int i = 0; i < 3; i++)
                    sum[i] += color[i] / 31.0f;
                count++;
            }
        const float low = fminf(t[0].clip[1], fminf(t[1].clip[1], t[2].clip[1]));
        const float high = fmaxf(t[0].clip[1], fmaxf(t[1].clip[1], t[2].clip[1]));
        for (int corner = 0; corner < 3 && count > 0; corner++) {
            const float shade = foot + (deep - foot) * (t[corner].clip[1] - low) / fmaxf(high - low, 1);
            for (int i = 0; i < 3; i++)
                t[corner].color[i] *= shade * sum[i] / count;
            t[corner].texture = 0;
        }
    }
}

// Whether a picture is a glow: cut out, white in the middle, and nowhere dark
static bool Glows(const PcBwSnapshot *snapshot, const PcGxVertex *paint) {
    int white = 0, drawn = 0;
    const int height = PcBwTexels_Height(paint->texture), width = PcBwTexels_Width(paint->texture);
    for (int row = 0; row < height; row++)
        for (int column = 0; column < width; column++) {
            int color[3];
            if (!ReadTexel(snapshot, paint, column, row, color))
                continue;
            const int sum = color[0] + color[1] + color[2];
            if (sum < 45)
                return false;
            white += sum > 87;
            drawn++;
        }
    return white * 3 > drawn && drawn < width * height;
}

static float Rise(const PcGxVertex t[3]) {
    return fmaxf(t[0].clip[1], fmaxf(t[1].clip[1], t[2].clip[1])) - fminf(t[0].clip[1], fminf(t[1].clip[1], t[2].clip[1]));
}

// The daylight that falls into a cave through its mouth is a plain white picture on the floor, and the mouth itself is filled
// with the same one. At a battle's level view the mouth is mostly out of sight and the white is a hole in the floor, which
// shows through it instead.
static void ThinLight(PcBwSnapshot *snapshot) {
    enum { KNOWN = 32 };
    const float light = 0.35f, stands = 8;
    struct {
        u32 texture, palette;
        bool glows;
    } known[KNOWN];
    u32 count = 0, at = 0;
    for (u32 v = 0; v + 2 < snapshot->vertexCount; v += 3) {
        PcGxVertex *t = &snapshot->vertices[v];
        if (Rise(t) > 0.1f)
            continue;
        if (at >= count || t->texture != known[at].texture || t->palette != known[at].palette)
            for (at = 0; at < count && (t->texture != known[at].texture || t->palette != known[at].palette); at++)
                ;
        if (at == count) {
            bool glows = false;
            // The picture first, which few have: then whether one of it stands
            if (Glows(snapshot, t))
                for (u32 other = 0; other + 2 < snapshot->vertexCount && !glows; other += 3)
                    glows = snapshot->vertices[other].texture == t->texture && Rise(&snapshot->vertices[other]) > stands;
            at = SDL_min(at, KNOWN - 1);
            known[at].texture = t->texture;
            known[at].palette = t->palette;
            known[at].glows = glows;
            count = at + 1;
        }
        for (int corner = 0; corner < 3 && known[at].glows; corner++)
            t[corner].color[3] *= light;
    }
}

// What a square of a tile type is
static u8 TileOf(u32 type) {
    const u32 flags = GetTileFlags(type);
    u8 tile = MapTile_BlocksCollision(type) ? PC_BW_WALL : (flags & TILE_FLAG_WATER) ? PC_BW_WATER : PC_BW_FLOOR;
    if (flags & TILE_FLAG_ENCOUNT)
        tile |= PC_BW_TILE_ENCOUNTER;
    return tile;
}

// The streets of Castelia City, the great bridges and the like have no grid: the player goes along rails there. Each
// step along and across each line is a place to walk on. Where one line goes over another, the one nearer the player's
// height counts
static void ReadRails(PcBwSnapshot *snapshot, NoGridMapper *mapper) {
    PcBwGrid *grid = &snapshot->grid;
    const float player = snapshot->encounter.player[1];
    FieldRailSystem *rail = FieldNoGridMapper_GetRailSystem(mapper);
    // The unit the rails work positions out with is left as it was
    RailUnit *probe = FieldRailSystem_GetProbeWork(rail);
    const RailUnit kept = *probe;
    for (u32 line = 0; line < rail->data.lineCount; line++) {
        // One the game has closed for now
        bool closed = false;
        for (int i = 0; i < RAIL_DISABLED_LINE_MAX; i++)
            closed |= rail->disabledLines.lineIds[i] == line;
        for (u32 front = 0; !closed && front < rail->data.lines[line].length; front++) {
            RailPosition at = { .componentId = (u16)line, .componentIsLine = 1, .posFront = (u16)front };
            const s32 width = FieldRailSystem_GetLocationWidthGrid(rail, &at);
            for (s32 side = -width; side <= width; side++) {
                VecFx32 spot;
                at.posSide = (s16)side;
                FieldRailSystem_GetLocationPos(rail, &at, &spot);
                const u32 type = FieldNoGridMapper_GetTileAtPos(mapper, &at);
                const float height = spot.y / 4096.0f;
                // A line runs at any angle to the squares: half a step each way leaves none of them out
                for (int part = 0; part < 4 && type != TILE_TYPE_NONE; part++) {
                    const int column = (int)floorf((spot.x / 4096.0f + (part & 1 ? 4 : -4) - grid->originX) / PC_BW_TILE);
                    const int row = (int)floorf((spot.z / 4096.0f + (part & 2 ? 4 : -4) - grid->originZ) / PC_BW_TILE);
                    if (column < 0 || column >= grid->width || row < 0 || row >= grid->depth)
                        continue;
                    const int square = row * grid->width + column;
                    if (grid->tiles[square] != PC_BW_OUTSIDE &&
                        fabsf(grid->heights[square] - player) <= fabsf(height - player))
                        continue;
                    grid->tiles[square] = TileOf(type);
                    grid->heights[square] = height;
                }
            }
        }
    }
    *probe = kept;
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
                tile = TileOf(terrain.tileType);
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
    PcBwLight_Read(&snapshot->light, ahead);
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
    if (encounter->environment != PC_BW_INDOOR)
        ShadeBlack(snapshot);
    if (encounter->environment == PC_BW_CAVE || encounter->environment == PC_BW_INDOOR)
        ThinLight(snapshot);
    ReadGrid(snapshot, mapper);
    NoGridMapper *rails = Field_GetNoGridMapper(field);
    if (snapshot->grid.width && rails && FieldNoGridMapper_HasRailData(rails))
        ReadRails(snapshot, rails);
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
