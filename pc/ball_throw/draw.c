// A throw's triangles, handed to the renderer (see ball_throw.h). They join the scene's own vertices, finished as
// pc/sdk/gx.c finishes one, so that the depth test, the wide view and brightness fades treat them as the game's 3D.
#include "ball_throw.h"

#include "../gx_backend.h"
#include "nnsys/g3d.h"

#include <math.h>

// Untextured, both faces drawn, and the bit that makes what is see-through write depth all the same
enum { FACES = (31u << 16) | 0xc0u, WRITES_DEPTH = 0x800u };
// The renderer blends what is not quite opaque, in the order it was added, after everything opaque
#define ALMOST_OPAQUE 0.998f

static void Triangle(const PcGxVertex v[3]) {
    if (PcGx.vertex_count + 3 > PC_GX_SCENE_VERTICES)
        return;
    for (int i = 0; i < 3; i++)
        PcGx.vertices[PcGx.vertex_count++] = v[i];
}

// From battle space through the camera and projection that the scene is being drawn with. False in front of the near
// plane.
static bool Project(const float at[3], PcGxVertex *v) {
    float eye[3];
    for (int j = 0; j < 3; j++) {
        eye[j] = NNS_G3dGlb.cameraMtx.m[3][j] / 4096.0f;
        for (int i = 0; i < 3; i++)
            eye[j] += at[i] * (NNS_G3dGlb.cameraMtx.m[i][j] / 4096.0f);
    }
    for (int j = 0; j < 4; j++) {
        v->clip[j] = NNS_G3dGlb.projMtx.m[3][j] / 4096.0f;
        for (int i = 0; i < 3; i++)
            v->clip[j] += eye[i] * (NNS_G3dGlb.projMtx.m[i][j] / 4096.0f);
    }
    if (v->clip[3] <= 0 || v->clip[2] < -v->clip[3])
        return false;
    if (PcGx.wide_scene || PcGx.edge_extend) {
        v->clip[0] *= PcGx.projection_scale_x;
        v->clip[1] = v->clip[1] * PcGx.projection_scale_y + v->clip[3] * PcGx.projection_shift_y;
    }
    return true;
}

static void Mesh(const PcThrowMesh *mesh, const PcThrowPlace *place, u32 polygon, float most) {
    NNS_G3dGeFlushBuffer();
    for (u32 first = 0; first + 3 <= mesh->count; first += 3) {
        PcGxVertex v[3] = { 0 };
        int corner = 0;
        for (; corner < 3; corner++) {
            const PcThrowVertex *from = &mesh->vertices[first + corner];
            float at[3];
            for (int i = 0; i < 3; i++)
                at[i] = place->foot[i] + from->at[i] * PC_THROW_UNIT;
            if (!Project(at, &v[corner]))
                break;
            for (int i = 0; i < 4; i++)
                v[corner].color[i] = from->color[i];
            v[corner].color[3] = fminf(v[corner].color[3], most);
            v[corner].polygon = polygon;
        }
        if (corner == 3)
            Triangle(v);
    }
}

// Solid things are blended too, by next to nothing: they are then drawn after the shade, which would otherwise be laid
// over them
void PcThrowDraw_Solid(const PcThrowMesh *mesh, const PcThrowPlace *place) {
    Mesh(mesh, place, FACES | WRITES_DEPTH, ALMOST_OPAQUE);
}

void PcThrowDraw_Light(const PcThrowMesh *mesh, const PcThrowPlace *place) {
    Mesh(mesh, place, FACES, ALMOST_OPAQUE);
}

// A corner of the shade's sheet, just inside the near plane so that all there is lies behind it
static PcGxVertex Sheet(float x, float y, float strength) {
    const float w = 1.0f / 16;
    const float outward = fminf(x * x + y * y, 1);
    return (PcGxVertex){ .clip = { x * w, y * w, -w, w },
                         .color = { 4 / 255.0f, 10 / 255.0f, 18 / 255.0f,
                                    fminf(strength * (1 + outward), ALMOST_OPAQUE) },
                         .polygon = FACES };
}

void PcThrowDraw_Shade(float strength) {
    enum { CELLS = 8 };
    if (strength <= 0)
        return;
    NNS_G3dGeFlushBuffer();
    for (int row = 0; row < CELLS; row++)
        for (int column = 0; column < CELLS; column++) {
            const float left = column * 2.0f / CELLS - 1, right = (column + 1) * 2.0f / CELLS - 1;
            const float low = row * 2.0f / CELLS - 1, high = (row + 1) * 2.0f / CELLS - 1;
            const PcGxVertex a = Sheet(left, low, strength), b = Sheet(right, low, strength);
            const PcGxVertex c = Sheet(right, high, strength), d = Sheet(left, high, strength);
            Triangle((PcGxVertex[3]){ a, b, c });
            Triangle((PcGxVertex[3]){ a, c, d });
        }
}
