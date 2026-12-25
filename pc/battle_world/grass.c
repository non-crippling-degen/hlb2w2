// Tall grass. The field draws it as a flat sheet of leaves a little over the ground, which its high camera takes for
// grass; a battle's low camera sees a mat. Over every square of it that the battle can see, strips of the same sheet
// are stood up in rows across the view, each folded up along its near edge, so that the leaves and their ragged ends
// are the map's own. The sheet stays under them. This comes after the place is found, and has no part in finding it.
#include "world.h"
#include <SDL3/SDL.h>
#include <math.h>

// In map units: the rows to a square, how tall a row stands, how much of the sheet it takes, how far over the ground
// the sheet may lie, and how far from the battle grass is still stood up
enum { ROWS = 3 };
static const float tall = 7.5f, taken = 9, over = 12, reach = 22 * PC_BW_TILE;
// How near a camera's eye, in battle units, no grass is stood up
static const float lens = 5;

// The sheet over a point: the highest level triangle there whose picture has holes in it
static const PcGxVertex *Sheet(const PcBwSnapshot *snapshot, float x, float z, float ground) {
    const PcGxVertex *found = NULL;
    float height = ground - 4;
    for (u32 i = 0; i < snapshot->objectCount; i++) {
        const PcBwObject *object = &snapshot->objects[i];
        if (object->kind == PC_BW_BUILDING || x < object->min[0] || x > object->max[0] || z < object->min[2] || z > object->max[2])
            continue;
        for (u32 v = object->firstVertex; v + 2 < object->firstVertex + object->vertexCount; v += 3) {
            const PcGxVertex *t = &snapshot->vertices[v];
            unsigned format = (t->texture >> 26) & 7;
            if (!format || (!(t->texture & (1u << 29)) && format != 1 && format != 6 && format != 5))
                continue;
            if (fmaxf(fmaxf(t[0].clip[1], t[1].clip[1]), t[2].clip[1]) - fminf(fminf(t[0].clip[1], t[1].clip[1]), t[2].clip[1]) > 3)
                continue;
            float side[3];
            for (int corner = 0; corner < 3; corner++) {
                const float *a = t[corner].clip, *b = t[(corner + 1) % 3].clip;
                side[corner] = (b[0] - a[0]) * (z - a[2]) - (b[2] - a[2]) * (x - a[0]);
            }
            if ((side[0] < 0 || side[1] < 0 || side[2] < 0) && (side[0] > 0 || side[1] > 0 || side[2] > 0))
                continue;
            if (t[0].clip[1] > height && t[0].clip[1] < ground + over) {
                height = t[0].clip[1];
                found = t;
            }
        }
    }
    return found;
}

// Whether a point of the map is over a square of tall grass
static bool Grassy(const PcBwGrid *grid, float x, float z) {
    int column = (int)floorf((x - grid->originX) / PC_BW_TILE), row = (int)floorf((z - grid->originZ) / PC_BW_TILE);
    if (column < 0 || row < 0 || column >= grid->width || row >= grid->depth)
        return false;
    u8 tile = grid->tiles[row * grid->width + column];
    return (tile & PC_BW_TILE_KIND) == PC_BW_FLOOR && (tile & PC_BW_TILE_ENCOUNTER);
}

// The sheet's picture at a point of its plane
static void At(const PcGxVertex *t, float x, float z, PcGxVertex *out) {
    float ax = t[1].clip[0] - t[0].clip[0], az = t[1].clip[2] - t[0].clip[2];
    float bx = t[2].clip[0] - t[0].clip[0], bz = t[2].clip[2] - t[0].clip[2];
    float whole = ax * bz - az * bx, px = x - t[0].clip[0], pz = z - t[0].clip[2];
    float b = (px * bz - pz * bx) / whole, c = (ax * pz - az * px) / whole;
    for (int i = 0; i < 2; i++)
        out->uv[i] = t[0].uv[i] + b * (t[1].uv[i] - t[0].uv[i]) + c * (t[2].uv[i] - t[0].uv[i]);
}

void PcBwGrass_Stand(PcBwSnapshot *snapshot, const PcBwLayout *layout, const PcBwPlacement *place) {
    const PcBwGrid *grid = &snapshot->grid;
    if (snapshot->encounter.environment != PC_BW_LAND)
        return;
    u32 added = 0, squares = 0;
    // Across the battle's view and away from its camera, on the map (PcBwPlace_ToBattle's turn, undone)
    float c = cosf(place->angle), s = sinf(place->angle);
    const float right[2] = { c, -s }, away[2] = { -s, -c };
    for (int row = 0; row < grid->depth; row++) {
        for (int column = 0; column < grid->width; column++) {
            float x = grid->originX + (column + 0.5f) * PC_BW_TILE, z = grid->originZ + (row + 0.5f) * PC_BW_TILE;
            if (!Grassy(grid, x, z))
                continue;
            float ground = grid->heights[row * grid->width + column];
            if (hypotf(x - place->x, z - place->z) > reach)
                continue;
            float battle[3], map[3] = { x, ground, z };
            PcBwPlace_ToBattle(layout, place, map, battle);
            bool near = false;
            for (u32 eye = 0; eye < layout->eyeCount && !near; eye++)
                near = hypotf(battle[0] - layout->eyes[eye][0][0], battle[2] - layout->eyes[eye][0][2]) < lens;
            const PcGxVertex *sheet = near ? NULL : Sheet(snapshot, x, z, ground);
            if (!sheet)
                continue;
            // By value: the list moves as it grows
            const PcGxVertex flat[3] = { sheet[0], sheet[1], sheet[2] };
            squares++;
            for (int strip = 0; strip < ROWS; strip++) {
                // Farthest first. A row runs a little into the next squares, and starts now here now there, but never
                // past the bed's edge, where the sheet's picture ends and would begin again.
                float back = ((ROWS - 1) / 2.0f - strip) * PC_BW_TILE / ROWS, shift = ((row + column + strip) & 1) * 2.0f;
                float rx = x + away[0] * back, rz = z + away[1] * back, ends[2];
                for (int side = 0; side < 2; side++) {
                    float sign = side ? 1 : -1;
                    ends[side] = sign * (PC_BW_TILE / 2 + 1) + shift;
                    while (ends[side] * sign > 0.5f && !Grassy(grid, rx + right[0] * ends[side], rz + right[1] * ends[side]))
                        ends[side] -= sign * 0.5f;
                }
                // What is folded up lies behind the row, or before it where the bed leaves more room there
                float fold = 0;
                for (int side = 1; side >= -1; side -= 2) {
                    float room = taken;
                    while (room > 0 && !(Grassy(grid, rx + away[0] * room * side + right[0] * ends[0], rz + away[1] * room * side + right[1] * ends[0]) &&
                                         Grassy(grid, rx + away[0] * room * side + right[0] * ends[1], rz + away[1] * room * side + right[1] * ends[1])))
                        room -= 0.5f;
                    if (room > fabsf(fold))
                        fold = room * side;
                }
                if (fabsf(fold) < 1 || ends[1] - ends[0] < 1)
                    continue;
                PcGxVertex corner[4];
                for (int i = 0; i < 4; i++) {
                    bool top = i < 2;
                    float px = rx + right[0] * ends[i == 1 || i == 2], pz = rz + right[1] * ends[i == 1 || i == 2];
                    // Behind, the row's own line is its root; before it, its top
                    float from = top == (fold > 0) ? fold : 0;
                    corner[i] = flat[0];
                    At(flat, px + away[0] * from, pz + away[1] * from, &corner[i]);
                    corner[i].clip[0] = px;
                    corner[i].clip[1] = ground + (top ? tall : 0);
                    corner[i].clip[2] = pz;
                    corner[i].clip[3] = 1;
                    // Darker at the root, where the leaves shade each other
                    for (int channel = 0; channel < 3; channel++)
                        corner[i].color[channel] = SDL_min(flat[0].color[channel] * (top ? 1.05f : 0.55f), 1.0f);
                    corner[i].polygon |= 0xc0;
                }
                static const u8 order[6] = { 0, 1, 2, 0, 2, 3 };
                PcGxVertex quad[6];
                for (int i = 0; i < 6; i++)
                    quad[i] = corner[order[i]];
                if (PcBwSnapshot_AddVertices(snapshot, quad, 6))
                    added += 6;
            }
        }
    }
    // Nothing else adds to the list meanwhile, so what was added is its end
    PcBwObject *object = added ? PcBwSnapshot_AddObject(snapshot, PC_BW_TERRAIN, 0) : NULL;
    if (!object)
        return;
    object->firstVertex = snapshot->vertexCount - added;
    object->vertexCount = added;
    object->flags = PC_BW_OBJECT_ADDED;
    SDL_Log("Battle world: tall grass stood up over %u squares", (unsigned)squares);
}
