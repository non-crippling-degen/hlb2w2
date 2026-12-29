// A battle's map: its triangles, sent once for each battle with the textures and palettes of its encounter, and the sky
// behind them.
#include "gx_video_internal.h"
#include "texture_detail.h"
#include <math.h>

static struct {
    SDL_GPUBuffer *vertices, *textures, *palettes;
    // Kept from battle to battle: the memory of one that is released is not given back
    SDL_GPUTransferBuffer *upload;
    Uint32 capacity, generation;
    // Triangles that follow one another in the placed map and are drawn alike, a piece of it small enough to be left
    // out while the camera looks elsewhere. The map's order stays: of two surfaces in one place it decides which is
    // seen.
    struct Run {
        Uint32 first, count;
        PcGxLook look;
        float low[3], high[3];
    } *runs;
    Uint32 runCount, runCapacity;
} map;

void PcGxWorld_Destroy(SDL_GPUDevice *device) {
    SDL_ReleaseGPUBuffer(device, map.vertices);
    SDL_ReleaseGPUBuffer(device, map.textures);
    SDL_ReleaseGPUBuffer(device, map.palettes);
    SDL_ReleaseGPUTransferBuffer(device, map.upload);
    SDL_free(map.runs);
    SDL_zero(map);
}

static bool Reserve(SDL_GPUDevice *device, Uint32 bytes) {
    if (!map.textures)
        map.textures = PcGxVideo_Buffer(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, PC_GX_TEX_BYTES);
    if (!map.palettes)
        map.palettes = PcGxVideo_Buffer(device, SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, PC_GX_PLTT_BYTES);
    if (bytes > map.capacity) {
        SDL_ReleaseGPUBuffer(device, map.vertices);
        SDL_ReleaseGPUTransferBuffer(device, map.upload);
        map.vertices = PcGxVideo_Buffer(device, SDL_GPU_BUFFERUSAGE_VERTEX, bytes);
        map.upload = PcGxVideo_Transfer(device, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD,
                                        bytes + PC_GX_TEX_BYTES + PC_GX_PLTT_BYTES);
        map.capacity = map.vertices && map.upload ? bytes : 0;
    }
    return map.textures && map.palettes && map.capacity;
}

// Parts the map into runs, each with the box round it
static bool FindRuns(const PcBwFrame *world) {
    enum { RUN_MOST = 256 * 3 };
    map.runCount = 0;
    for (Uint32 i = 0; i + 2 < world->vertexCount; i += 3) {
        const PcGxLook look = PcGxLook_Of(&world->vertices[i], false, false);
        struct Run *run = map.runCount ? &map.runs[map.runCount - 1] : NULL;
        if (!run || run->count == RUN_MOST || run->look.pipe != look.pipe || run->look.again != look.again ||
            run->look.late != look.late) {
            if (map.runCount == map.runCapacity) {
                const Uint32 room = SDL_max(map.runCapacity * 2, 1024);
                struct Run *grown = SDL_realloc(map.runs, room * sizeof(*grown));
                if (!grown)
                    return false;
                map.runs = grown;
                map.runCapacity = room;
            }
            run = &map.runs[map.runCount++];
            *run = (struct Run){ i, 0, look, { INFINITY, INFINITY, INFINITY }, { -INFINITY, -INFINITY, -INFINITY } };
        }
        run->count += 3;
        for (int corner = 0; corner < 3; corner++)
            for (int axis = 0; axis < 3; axis++) {
                run->low[axis] = SDL_min(run->low[axis], world->vertices[i + corner].clip[axis]);
                run->high[axis] = SDL_max(run->high[axis], world->vertices[i + corner].clip[axis]);
            }
    }
    return true;
}

// Surfaces of the field that lie in one place, a floor on the ground or a mark on a road, are not quite in one place
// once they are placed: a ten-thousandth of a unit is enough for the battle's low camera to see one through the other
// in patches. The later of two is meant to be seen, so it is lifted toward the eye by a step for each surface it lies
// on (gx_polygon.vert).
enum { LIFT_MOST = 63 };
// How far apart two may be, in battle units
static const float together = 0.001f;
typedef struct {
    float low[3], high[3], normal[3];
    // The axis it faces along most; -1 for one too small to be a surface something lies on, such as a leaf
    int axis;
} Face;

static Face FaceOf(const PcGxVertex corners[3]) {
    Face face = { 0 };
    float one[3], two[3];
    for (int i = 0; i < 3; i++) {
        const float a = corners[0].clip[i], b = corners[1].clip[i], c = corners[2].clip[i];
        face.low[i] = SDL_min(SDL_min(a, b), c);
        face.high[i] = SDL_max(SDL_max(a, b), c);
        one[i] = b - a;
        two[i] = c - a;
    }
    for (int i = 0; i < 3; i++) {
        face.normal[i] = one[(i + 1) % 3] * two[(i + 2) % 3] - one[(i + 2) % 3] * two[(i + 1) % 3];
        if (fabsf(face.normal[i]) > fabsf(face.normal[face.axis]))
            face.axis = i;
    }
    const float *n = face.normal, length = sqrtf(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (length < 0.02f)
        face.axis = -1;
    for (int i = 0; i < 3; i++)
        face.normal[i] /= SDL_max(length, 1e-12f);
    return face;
}

// Whether a line along one of a's sides has all of b, seen along the axis, on its other side. Triangles that only share
// a side are apart.
static bool Apart(const PcGxVertex a[3], const PcGxVertex b[3], int axis) {
    const int u = (axis + 1) % 3, v = (axis + 2) % 3;
    for (int side = 0; side < 3; side++) {
        const float *from = a[side].clip, *to = a[(side + 1) % 3].clip, *own = a[(side + 2) % 3].clip;
        const float x = from[v] - to[v], y = to[u] - from[u], length = sqrtf(x * x + y * y);
        const float inside = (own[u] - from[u]) * x + (own[v] - from[v]) * y;
        float most = -1e30f;
        for (int i = 0; i < 3; i++)
            most = SDL_max(most, ((b[i].clip[u] - from[u]) * x + (b[i].clip[v] - from[v]) * y) * (inside < 0 ? -1 : 1));
        if (most <= 0.01f * length)
            return true;
    }
    return false;
}

// Whether every corner of a triangle is in the plane of a face, a corner of which is given
static bool Within(const PcGxVertex corners[3], const Face *face, const float *origin) {
    for (int corner = 0; corner < 3; corner++) {
        float off = 0;
        for (int i = 0; i < 3; i++)
            off += (corners[corner].clip[i] - origin[i]) * face->normal[i];
        if (fabsf(off) > together)
            return false;
    }
    return true;
}

static bool InOnePlace(const PcGxVertex *a, const Face *one, const PcGxVertex *b, const Face *two) {
    for (int i = 0; i < 3; i++)
        if (one->low[i] > two->high[i] + together || one->high[i] < two->low[i] - together)
            return false;
    // The larger has the truer plane: a narrow one's leans too far to be followed to the other's corners
    return one->axis == two->axis && (Within(a, two, b[0].clip) || Within(b, one, a[0].clip)) &&
           !Apart(a, b, one->axis) &&
           !Apart(b, a, one->axis);
}

// The triangles by the cells of the plane they lie nearest to, seen along their axis, and by how far along it they pass
// through the cell's middle: only what can lie in one place meets in a cell
typedef struct {
    Uint32 heads[1 << 16];
    struct Entry {
        Uint32 triangle, next;
    } *entries;
    Uint32 used, room;
} Grid;

static Uint32 *Cell(Grid *grid, int axis, int x, int y, int level) {
    const Uint32 key = (Uint32)x * 73856093u ^ (Uint32)y * 19349663u ^ (Uint32)level * 83492791u ^
                       (Uint32)axis * 2654435761u;
    return &grid->heads[(key ^ key >> 16) & (SDL_arraysize(grid->heads) - 1)];
}

static bool Enter(Grid *grid, Uint32 *head, Uint32 triangle) {
    if (grid->used == grid->room) {
        const Uint32 room = SDL_max(grid->room * 2, 1 << 16);
        struct Entry *grown = SDL_realloc(grid->entries, room * sizeof(*grown));
        if (!grown)
            return false;
        grid->entries = grown;
        grid->room = room;
    }
    // The first entry is nobody's: 0 ends a list
    grid->used = SDL_max(grid->used, 1);
    grid->entries[grid->used] = (struct Entry){ triangle, *head };
    *head = grid->used++;
    return true;
}

// How many surfaces each triangle lies on. Without the memory to find out, what was found so far.
static void FindLifts(const PcGxVertex *vertices, Uint32 count, Uint8 *lifts) {
    const float cell = 8, level = 0.05f;
    // The cells asked about on each side of the battle, which stands in the middle: past those nothing is told apart
    const int edge = 20;
    Face *faces = SDL_malloc(count * sizeof(*faces));
    Grid *grid = SDL_calloc(1, sizeof(*grid));
    bool room = faces && grid;
    for (Uint32 i = 0; room && i < count; i++) {
        const PcGxVertex *corners = &vertices[i * 3];
        Face *face = &faces[i];
        *face = FaceOf(corners);
        if (face->axis < 0)
            continue;
        const int axis = face->axis, u = (axis + 1) % 3, v = (axis + 2) % 3;
        const int left = SDL_max((int)floorf(face->low[u] / cell), -edge),
                  right = SDL_min((int)floorf(face->high[u] / cell), edge);
        const int top = SDL_max((int)floorf(face->low[v] / cell), -edge),
                  bottom = SDL_min((int)floorf(face->high[v] / cell), edge);
        for (int y = top; y <= bottom; y++)
            for (int x = left; room && x <= right; x++) {
                const float across = (x + 0.5f) * cell - corners[0].clip[u],
                            down = (y + 0.5f) * cell - corners[0].clip[v];
                const float along = corners[0].clip[axis] - (across * face->normal[u] + down * face->normal[v]) /
                                    face->normal[axis];
                const int own = (int)floorf(along / level), first = (int)floorf(along / level - 0.1f),
                          last = (int)floorf(along / level + 0.1f);
                for (int at = first; at <= last; at++)
                    for (Uint32 entry = *Cell(grid, axis, x, y, at); entry; entry = grid->entries[entry].next) {
                        const Uint32 under = grid->entries[entry].triangle;
                        if (under != i && lifts[under] >= lifts[i] && lifts[under] < LIFT_MOST &&
                            InOnePlace(corners, face, &vertices[under * 3], &faces[under]))
                            lifts[i] = lifts[under] + 1;
                    }
                room = Enter(grid, Cell(grid, axis, x, y, own), i);
            }
    }
    if (grid)
        SDL_free(grid->entries);
    SDL_free(grid);
    SDL_free(faces);
}

// The vertices with the number of lifts where the console has a polygon's number, bits 24 to 29, which nothing here
// reads
static void Place(PcGxVertex *to, const PcBwFrame *world) {
    Uint8 *lifts = SDL_calloc(world->vertexCount / 3, 1);
    if (lifts)
        FindLifts(world->vertices, world->vertexCount / 3, lifts);
    for (u32 i = 0; i < world->vertexCount; i++) {
        PcGxVertex vertex = world->vertices[i];
        vertex.polygon = (vertex.polygon & ~(63u << 24)) | (lifts ? (u32)lifts[i / 3] << 24 : 0);
        to[i] = vertex;
    }
    SDL_free(lifts);
}

const PcBwFrame *PcGxWorld_Send(SDL_GPUDevice *device, SDL_GPUCopyPass *copy) {
    const PcBwFrame *world = PcBattleWorld_Frame();
    if (!world || world->generation == map.generation)
        return world;
    const Uint32 bytes = world->vertexCount * sizeof(PcGxVertex);
    Uint8 *mapped =
        Reserve(device, bytes) && FindRuns(world) ? SDL_MapGPUTransferBuffer(device, map.upload, true) : NULL;
    if (!mapped)
        return NULL;
    // The scene's own list, which stays as it is until its generation changes
    PcTextureDetail_Resolve(PC_TEXTURE_DETAIL_WORLD, (PcGxVertex *)world->vertices, world->vertexCount, world->textures,
                            world->palettes, world->generation);
    Place((PcGxVertex *)mapped, world);
    SDL_memcpy(mapped + bytes, world->textures, PC_GX_TEX_BYTES);
    SDL_memcpy(mapped + bytes + PC_GX_TEX_BYTES, world->palettes, PC_GX_PLTT_BYTES);
    SDL_UnmapGPUTransferBuffer(device, map.upload);
    const struct {
        SDL_GPUBuffer *to;
        Uint32 size;
    } parts[] = { { map.vertices, bytes }, { map.textures, PC_GX_TEX_BYTES }, { map.palettes, PC_GX_PLTT_BYTES } };
    Uint32 at = 0;
    for (size_t i = 0; i < SDL_arraysize(parts); at += parts[i++].size)
        SDL_UploadToGPUBuffer(copy, &(SDL_GPUTransferBufferLocation){ map.upload, at },
                              &(SDL_GPUBufferRegion){ parts[i].to, 0, parts[i].size }, false);
    PcTextureDetail_Upload(device, copy, PC_TEXTURE_DETAIL_WORLD);
    PcGxVideoCounters.uploadBytes += at;
    map.generation = world->generation;
    return world;
}

// World in gx_world.glsl
static void PushWorld(SDL_GPUCommandBuffer *commands, const PcBwFrame *world) {
    struct {
        float sky[4], fog[4], fogRange[4], tint[4], clouds[4], heavens[4], shadowStyle[4], shadowMiddle[4],
            shadowReach[4];
        float shadows[8][4];
    } state = {
        .sky = { world->sky[0], world->sky[1], world->sky[2], world->horizon },
        .fogRange = { world->fogRange[0], world->fogRange[1] },
        .clouds = { world->clouds[0], world->clouds[1] },
        .shadowStyle = { world->shadowSoftness, world->shadowStrength, (float)world->shadowCount },
    };
    SDL_memcpy(state.fog, world->fog, sizeof(state.fog));
    SDL_memcpy(state.tint, world->tint, sizeof(state.tint));
    SDL_memcpy(state.heavens, world->heavens, sizeof(state.heavens));
    SDL_memcpy(state.shadows, world->shadows, sizeof(state.shadows));
    // The box round them all: each lies within its radius, and on ground up to 1.2 over or under its own
    for (int axis = 0; world->shadowCount && axis < 3; axis++) {
        float low = 1e30f, high = -1e30f;
        for (u32 i = 0; i < world->shadowCount; i++) {
            const float *shadow = world->shadows[i], reach = axis == 1 ? 1.2f : shadow[3];
            low = SDL_min(low, shadow[axis] - reach);
            high = SDL_max(high, shadow[axis] + reach);
        }
        state.shadowMiddle[axis] = (low + high) / 2;
        state.shadowReach[axis] = (high - low) / 2;
    }
    SDL_PushGPUFragmentUniformData(commands, 1, &state, sizeof(state));
}

// Whether the box round a run reaches into the view: not when all its corners are past one of the view's six sides
static bool InView(const struct Run *run, const float view[4][4]) {
    unsigned past = 63;
    for (int corner = 0; corner < 8 && past; corner++) {
        float at[4];
        for (int i = 0; i < 4; i++)
            at[i] = (corner & 1 ? run->high : run->low)[0] * view[0][i] +
                    (corner & 2 ? run->high : run->low)[1] * view[1][i] +
                    (corner & 4 ? run->high : run->low)[2] * view[2][i] + view[3][i];
        for (int side = 0; side < 6; side++)
            if ((side & 1 ? at[side / 2] : -at[side / 2]) <= at[3])
                past &= ~(1u << side);
    }
    return !past;
}

// The runs of a phase that are in view, as far as the frame's ranges have them: grass in a ball's way is not in those
// (clearing.c). Both are in the order of the vertices. What follows on from the last is drawn with it.
static void DrawRuns(PcGxPass *to, const PcBwFrame *world, bool late, PcGxPart part) {
    PcGxPipe pipe = PIPE_COUNT;
    Uint32 start = 0, end = 0;
    u32 range = 0;
    for (const struct Run *run = map.runs; run < map.runs + map.runCount; run++) {
        if (run->look.late != late || (part && run->look.again != part) || !InView(run, world->view))
            continue;
        while (range < world->drawCount && world->draws[range].first + world->draws[range].count <= run->first)
            range++;
        for (u32 i = range; i < world->drawCount && world->draws[i].first < run->first + run->count; i++) {
            const Uint32 first = SDL_max(run->first, world->draws[i].first);
            if (first != end || run->look.pipe != pipe) {
                if (end > start)
                    PcGxPass_Draw(to, pipe + (part != PART_ALL), start, end - start);
                pipe = run->look.pipe;
                start = first;
            }
            end = SDL_min(run->first + run->count, world->draws[i].first + world->draws[i].count);
        }
    }
    if (end > start)
        PcGxPass_Draw(to, pipe + (part != PART_ALL), start, end - start);
}

void PcGxWorld_Draw(SDL_GPUDevice *device, PcGxPass *to, const PcBwFrame *world, SDL_GPUViewport place,
                    Uint32 filling) {
    PushWorld(to->commands, world);
    // The sky takes the place of whatever lies there and is as far back as can be. So the map has all the depth from
    // the scene to the back, about four million steps, and needs no measure of its own for what is far off.
    PcGxView view = { .viewport = place, .scene = false };
    view.viewport.min_depth = view.viewport.max_depth = 1;
    PcGxPass_SetView(to, &view);
    PcGxPass_Draw(to, PIPE_SKY, filling, 6);
    view.viewport.min_depth = place.max_depth + 0.0002f;
    view.world = world;
    const SDL_GPUBufferBinding vertices = { .buffer = map.vertices };
    SDL_BindGPUVertexBuffers(to->pass, 0, &vertices, 1);
    PcGxFrame_BindMemory(to, map.textures, map.palettes);
    PcTextureDetail_Bind(device, to->pass, PC_TEXTURE_DETAIL_WORLD);
    // What is opaque, the edges of cut-outs over it, the solid pixels of all that blends, and then what blends
    static const struct {
        bool late;
        PcGxPart part;
    } phases[] = { { false, PART_ALL }, { false, PART_EDGES }, { true, PART_SOLID }, { true, PART_ALL } };
    for (size_t i = 0; i < SDL_arraysize(phases); i++) {
        view.part = phases[i].part;
        PcGxPass_SetView(to, &view);
        DrawRuns(to, world, phases[i].late, phases[i].part);
    }
}
