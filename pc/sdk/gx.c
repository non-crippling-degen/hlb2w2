#include "../gx_backend.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

PcGxFrame PcGx;
u16 PcGxPower;
u32 PcGxStatus;
u16 PcGxDisplay3D;
u16 PcGx1DotDepth;
PcGxRasterState PcGxRaster;
u32 PcGxMainDisplay, PcGxSubDisplay;
PcGx2DMemory PcGx2D[2];
PcGx2DRegisters PcGxRegisters[2];
u8 PcGxBackground[2][524288];
u8 PcGxLcdc[0xa4000];
u32 PcGxCapturedBanks;
u32 PcGxWideCapture[PC_GX_CAPTURE_WIDEST * PC_GX_CAPTURE_TALLEST];
u32 PcGxWideCaptureWidth = PC_CANVAS_WIDTH, PcGxWideCaptureHeight = PC_CANVAS_HEIGHT;
BOOL PcGxWideCaptureValid;
u32 PcGxTextureVersion = 1, PcGxPaletteVersion = 1, PcGxWideCaptureVersion = 1, PcGxClearImageVersion = 1;
static PcGxCaptureCallback captureCallback;
static GXVRamClearImage clearImageBanks;

static void Fail(const char *reason, u32 value) {
    if (!PcGx.failed)
        snprintf(PcGx.error, sizeof(PcGx.error), "%s: 0x%x", reason, value);
    PcGx.failed = true;
}

// ---- the matrices, the vertex being built and the command being read ----

typedef struct {
    float m[4][4];
} Matrix;
// The projection and texture matrices have one place each to keep a copy
typedef struct {
    Matrix now, saved;
} SingleMatrix;
// The position matrix and the one that turns normals go through the stack together
typedef struct {
    Matrix position, vector;
} Modelview;
// Unpacked when set, so that a normal costs no unpacking
typedef struct {
    float diffuse[3], ambient[3], specular[3], emission[3];
    bool shine_table;
} Material;
typedef struct {
    float direction[3], color[3];
} Light;

static const Matrix identity = { { { 1, 0, 0, 0 }, { 0, 1, 0, 0 }, { 0, 0, 1, 0 }, { 0, 0, 0, 1 } } };

static struct {
    SingleMatrix projection, texture;
    Modelview modelview, stack[32];
    u32 mode, depth;
    // The commands of a packed word not yet run, lowest byte next; the parameters read so far; and the command they
    // belong to when its own register is written
    u32 packed, words[32], word_count, port;
    // The next vertex as the commands have it so far, all but its place, and the last four of the primitive with how
    // many it has had
    PcGxVertex next, ring[4];
    unsigned primitive, corners;
    float position[3], texcoord[2];
    Material material;
    Light lights[4];
    float shininess[128];
} gx;

// A row vector times a matrix
static void Transform(const float in[4], const Matrix *m, float out[restrict 4]) {
    for (int column = 0; column < 4; column++)
        out[column] = 0;
    for (int row = 0; row < 4; row++)
        for (int column = 0; column < 4; column++)
            out[column] += in[row] * m->m[row][column];
}

static Matrix Multiply(const Matrix *a, const Matrix *b) {
    Matrix out;
    for (int row = 0; row < 4; row++)
        Transform(a->m[row], b, out.m[row]);
    return out;
}

// From eye space to the screen's clip space, squeezed and raised as a wide scene wants it
static void Project(const float eye[4], float clip[4]) {
    Transform(eye, &gx.projection.now, clip);
    if (PcGx.wide_scene || PcGx.edge_extend) {
        clip[0] *= PcGx.projection_scale_x;
        clip[1] = clip[1] * PcGx.projection_scale_y + clip[3] * PcGx.projection_shift_y;
    }
}

// ---- matrix commands ----

// NULL in the two modes that work on the modelview pair
static SingleMatrix *Single(void) {
    return gx.mode == GX_MTXMODE_PROJECTION ? &gx.projection
           : gx.mode == GX_MTXMODE_TEXTURE  ? &gx.texture
                                            : NULL;
}

static Matrix *Current(void) {
    SingleMatrix *single = Single();
    return single ? &single->now : &gx.modelview.position;
}

static void SetStackDepth(u32 depth) {
    gx.depth = depth & 31;
    PcGxStatus = (PcGxStatus & ~REG_G3X_GXSTAT_PV_MASK) | (gx.depth << REG_G3X_GXSTAT_PV_SHIFT);
}

static void Save(u32 slot) {
    SingleMatrix *single = Single();
    if (single)
        single->saved = single->now;
    else
        gx.stack[slot & 31] = gx.modelview;
}

static void Load(u32 slot) {
    SingleMatrix *single = Single();
    if (single)
        single->now = single->saved;
    else
        gx.modelview = gx.stack[slot & 31];
}

static void Ignore(u32 op, const u32 *words) {
    (void)op;
    (void)words;
}

static void Unimplemented(u32 op, const u32 *words) {
    (void)words;
    Fail("Unimplemented geometry operation", op);
}

static void MatrixMode(u32 op, const u32 *words) {
    (void)op;
    gx.mode = words[0] & 3;
}

static void Push(u32 op, const u32 *words) {
    (void)op;
    (void)words;
    Save(gx.depth);
    if (gx.mode == GX_MTXMODE_PROJECTION)
        PcGxStatus |= REG_G3X_GXSTAT_PJ_MASK;
    else if (!Single())
        SetStackDepth(gx.depth + 1);
}

static void Pop(u32 op, const u32 *words) {
    (void)op;
    if (gx.mode == GX_MTXMODE_PROJECTION)
        PcGxStatus &= ~REG_G3X_GXSTAT_PJ_MASK;
    else if (!Single()) // six bits, signed
        SetStackDepth(gx.depth - (u32)((s32)(words[0] << 26) >> 26));
    Load(gx.depth);
}

static void Store(u32 op, const u32 *words) {
    (void)op;
    Save(words[0]);
}

static void Restore(u32 op, const u32 *words) {
    (void)op;
    Load(words[0]);
}

static void LoadIdentity(u32 op, const u32 *words) {
    (void)op;
    (void)words;
    *Current() = identity;
    if (gx.mode == GX_MTXMODE_POSITION_VECTOR)
        gx.modelview.vector = identity;
}

// 0x16 to 0x1a: a 4x4, 4x3 or 3x3 matrix, loaded or multiplied in front
static void WholeMatrix(u32 op, const u32 *words) {
    const unsigned rows = op == 0x1a ? 3 : 4, columns = op == 0x16 || op == 0x18 ? 4 : 3;
    const bool load = op == 0x16 || op == 0x17;
    Matrix m = identity;
    for (unsigned row = 0; row < rows; row++)
        for (unsigned column = 0; column < columns; column++)
            m.m[row][column] = (s32)words[row * columns + column] / 4096.0f;
    Matrix *current = Current();
    *current = load ? m : Multiply(&m, current);
    if (gx.mode != GX_MTXMODE_POSITION_VECTOR)
        return;
    // Normals do not move
    m.m[3][0] = m.m[3][1] = m.m[3][2] = 0;
    gx.modelview.vector = load ? m : Multiply(&m, &gx.modelview.vector);
}

// 0x1b scales and 0x1c translates; neither reaches the normals' matrix
static void ScaleOrTranslate(u32 op, const u32 *words) {
    Matrix m = identity;
    for (int i = 0; i < 3; i++)
        m.m[op == 0x1b ? i : 3][i] = (s32)words[i] / 4096.0f;
    Matrix *current = Current();
    *current = Multiply(&m, current);
}

// ---- colour, texture and lighting commands ----

static void Unpack(u32 packed, float out[3]) {
    for (int i = 0; i < 3; i++)
        out[i] = ((packed >> (i * 5)) & 31) / 31.0f;
}

// One of the three signed 10-bit fields of a word
static float Field10(u32 word, int index) {
    return (float)((s32)(word << (22 - index * 10)) >> 22);
}

// Normals and light directions are 10-bit fractions, turned by the vector matrix
static void Direction(u32 word, float local[4], float out[4]) {
    for (int i = 0; i < 3; i++)
        local[i] = Field10(word, i) / 512;
    local[3] = 0;
    Transform(local, &gx.modelview.vector, out);
}

static void SetColor(u32 op, const u32 *words) {
    (void)op;
    Unpack(words[0], gx.next.color);
}

static void Shade(const float normal[4]) {
    const Material *material = &gx.material;
    memcpy(gx.next.color, material->emission, sizeof(float[3]));
    for (int light = 0; light < 4; light++) {
        if (!(gx.next.polygon & (1u << light)))
            continue;
        const Light *source = &gx.lights[light];
        float dot = 0, halfdot = 0;
        for (int i = 0; i < 3; i++) {
            dot -= normal[i] * source->direction[i];
            halfdot -= normal[i] * (source->direction[i] + (i == 2 ? -1 : 0)) * 0.5f;
        }
        float shine = fmaxf(0, halfdot);
        shine *= shine;
        if (material->shine_table)
            shine = gx.shininess[(unsigned)fminf(127, shine * 128)];
        for (int i = 0; i < 3; i++)
            gx.next.color[i] += source->color[i] * (material->ambient[i] + material->diffuse[i] * fmaxf(0, dot) +
                                                    material->specular[i] * shine);
    }
    for (int i = 0; i < 3; i++)
        gx.next.color[i] = fminf(1, gx.next.color[i]);
}

static void Normal(u32 op, const u32 *words) {
    (void)op;
    float local[4], turned[4];
    Direction(words[0], local, turned);
    Shade(turned);
    if ((gx.next.texture >> 30) == GX_TEXGEN_NORMAL) {
        float generated[4];
        Transform(local, &gx.texture.now, generated);
        gx.next.uv[0] = gx.texcoord[0] + generated[0];
        gx.next.uv[1] = gx.texcoord[1] + generated[1];
    }
}

static void TexCoord(u32 op, const u32 *words) {
    (void)op;
    const float raw[4] = { (s16)words[0] / 16.0f, (s16)(words[0] >> 16) / 16.0f, 1.0f / 16, 1.0f / 16 };
    memcpy(gx.texcoord, raw, sizeof(gx.texcoord));
    if ((gx.next.texture >> 30) == GX_TEXGEN_TEXCOORD) {
        float turned[4];
        Transform(raw, &gx.texture.now, turned);
        memcpy(gx.next.uv, turned, sizeof(gx.next.uv));
    } else {
        memcpy(gx.next.uv, raw, sizeof(gx.next.uv));
    }
}

static void PolygonAttr(u32 op, const u32 *words) {
    (void)op;
    gx.next.polygon = words[0];
    gx.next.color[3] = ((words[0] >> 16) & 31) / 31.0f;
}

static void TexImageParam(u32 op, const u32 *words) {
    (void)op;
    gx.next.texture = words[0];
}

static void PaletteBase(u32 op, const u32 *words) {
    (void)op;
    gx.next.palette = words[0];
}

static void DiffuseAmbient(u32 op, const u32 *words) {
    (void)op;
    Unpack(words[0], gx.material.diffuse);
    Unpack(words[0] >> 16, gx.material.ambient);
    if (words[0] & 0x8000)
        memcpy(gx.next.color, gx.material.diffuse, sizeof(float[3]));
}

static void SpecularEmission(u32 op, const u32 *words) {
    (void)op;
    Unpack(words[0], gx.material.specular);
    Unpack(words[0] >> 16, gx.material.emission);
    gx.material.shine_table = (words[0] & 0x8000) != 0;
}

static void LightVector(u32 op, const u32 *words) {
    (void)op;
    float local[4], turned[4];
    Direction(words[0], local, turned);
    memcpy(gx.lights[words[0] >> 30].direction, turned, sizeof(gx.lights[0].direction));
}

static void LightColor(u32 op, const u32 *words) {
    (void)op;
    Unpack(words[0], gx.lights[words[0] >> 30].color);
}

static void Shininess(u32 op, const u32 *words) {
    (void)op;
    for (unsigned i = 0; i < 128; i++)
        gx.shininess[i] = ((words[i / 4] >> ((i % 4) * 8)) & 255) / 256.0f;
}

// ---- vertices ----

static void SayFull(void) {
    static bool said;
    if (!said)
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Geometry capacity exceeded: the rest of this frame's is not drawn");
    said = true;
}
bool PcGx_HasRoom(u32 count) {
    if (PcGx.vertex_count + count <= PC_GX_MAX_VERTICES)
        return true;
    SayFull();
    return false;
}
// The corners are numbered from the primitive's first vertex; the ring holds the last four
static void Triangle(unsigned a, unsigned b, unsigned c) {
    if (PcGx.vertex_count + 3 > (PcGx.eye_capture ? PC_GX_MAX_VERTICES : PC_GX_SCENE_VERTICES)) {
        // More than a frame can hold is left out and said once; the game goes on
        if (PcGx.eye_capture)
            PcGx.eye_capture_full = true;
        else
            SayFull();
        return;
    }
    PcGxVertex *out = &PcGx.vertices[PcGx.vertex_count];
    out[0] = gx.ring[a & 3];
    out[1] = gx.ring[b & 3];
    out[2] = gx.ring[c & 3];
    PcGx.vertex_count += 3;
}

static void Quad(unsigned a, unsigned b, unsigned c, unsigned d) {
    Triangle(a, b, c);
    Triangle(a, c, d);
}

// Emits what vertex n of the primitive completes
static void Assemble(unsigned n) {
    switch (gx.primitive) {
    case GX_BEGIN_TRIANGLES:
        if (n % 3 == 2)
            Triangle(n - 2, n - 1, n);
        break;
    case GX_BEGIN_QUADS:
        if (n % 4 == 3)
            Quad(n - 3, n - 2, n - 1, n);
        break;
    case GX_BEGIN_TRIANGLE_STRIP: // every other one is turned back to face the same way
        if (n >= 2)
            Triangle(n - 2 + (n & 1), n - 1 - (n & 1), n);
        break;
    case GX_BEGIN_QUAD_STRIP:
        if (n >= 3 && (n & 1))
            Quad(n - 3, n - 2, n, n - 1);
        break;
    }
}

// The bands behind the boy and the girl of the introduction reach a little past the sides of its 4:3 picture. In a
// wider scene each end moves on outwards, so that it leaves the scene when it left the picture, and the checks keep
// their size. An end's corner is 1.012 from the middle where the band comes to its point and 3.495 where it does not.
static void ReachSceneEdge(const float local[4], PcGxVertex *v) {
    const float scale = gx.modelview.position.m[0][0], zoom = gx.projection.now.m[0][0];
    const float sceneHalf = 1 / (zoom * PcGx.projection_scale_x), pictureHalf = 1 / zoom, side = local[0] < 0 ? -1 : 1;
    if (sceneHalf <= pictureHalf || scale <= 0)
        return;
    const bool point = fabsf(local[0]) < 2;
    const float corner = gx.modelview.position.m[3][0] + side * scale * (point ? 1.012f : 3.495f);
    float shift;
    if (point) {
        // Where the two bands stand side by side their points keep their places; from there they gain on the picture
        const float still = pictureHalf / 2;
        shift = fmaxf(fabsf(corner) - still, 0) / (pictureHalf - still) * (sceneHalf - pictureHalf);
        shift = corner < 0 ? -shift : shift;
    } else {
        shift = side * fmaxf(sceneHalf - side * corner, 0);
    }
    v->clip[0] += shift / sceneHalf;
    if (fabsf(v->uv[0]) > 128) // the checks, 75 texels to a unit; the outlines' texture runs across their line
        v->uv[0] += shift / scale * 75.05f;
}
static void EmitVertex(void) {
    PcGxVertex *v = &gx.ring[gx.corners & 3];
    const float local[4] = { gx.position[0], gx.position[1], gx.position[2], 1 };
    float eye[4];
    Transform(local, &gx.modelview.position, eye);
    if (!PcGx.vertex_count)
        memcpy(PcGx.first_projection, gx.projection.now.m, sizeof(PcGx.first_projection));
    *v = gx.next;
    v->palette |= PcGx.scenery_mark;
    if (PcGx.eye_capture)
        memcpy(v->clip, eye, sizeof(v->clip));
    else
        Project(eye, v->clip);
    if ((v->texture >> 30) == GX_TEXGEN_VERTEX) {
        float generated[4];
        Transform(local, &gx.texture.now, generated);
        v->uv[0] += generated[0];
        v->uv[1] += generated[1];
    }
    // The introduction's bands are three units from the camera (near 1, far 1024, no perspective). The boy and the girl
    // stand in front of them, one unit from it, and the pieces of the professor and her Pokémon some seventy behind.
    if (PcGx.edge_extend && v->clip[2] > v->clip[3] * (2.0f / 1023 - 1) && v->clip[2] < v->clip[3] * (18.0f / 1023 - 1))
        ReachSceneEdge(local, v);
    Assemble(gx.corners++);
}

static void Vertex16(u32 op, const u32 *words) {
    (void)op;
    gx.position[0] = (s16)words[0] / 4096.0f;
    gx.position[1] = (s16)(words[0] >> 16) / 4096.0f;
    gx.position[2] = (s16)words[1] / 4096.0f;
    EmitVertex();
}

static void Vertex10(u32 op, const u32 *words) {
    (void)op;
    for (int i = 0; i < 3; i++)
        gx.position[i] = Field10(words[0], i) / 64;
    EmitVertex();
}

// 0x25 XY, 0x26 XZ, 0x27 YZ: the third coordinate stays
static void VertexPair(u32 op, const u32 *words) {
    gx.position[op == 0x27 ? 1 : 0] = (s16)words[0] / 4096.0f;
    gx.position[op == 0x25 ? 1 : 2] = (s16)(words[0] >> 16) / 4096.0f;
    EmitVertex();
}

static void VertexDelta(u32 op, const u32 *words) {
    (void)op;
    for (int i = 0; i < 3; i++)
        gx.position[i] += Field10(words[0], i) / 4096;
    EmitVertex();
}

static void Begin(u32 op, const u32 *words) {
    (void)op;
    gx.primitive = words[0] & 3;
    gx.corners = 0;
}

static void SwapBuffers(u32 op, const u32 *words) {
    (void)op;
    PcGx.w_buffer = (words[0] & 2) != 0;
}

// The box passes unless all eight corners are outside one same side of the view
static void BoxTest(u32 op, const u32 *words) {
    (void)op;
    s16 box[6]; // x, y, z, width, height, depth
    for (int i = 0; i < 6; i++)
        box[i] = (s16)(words[i / 2] >> (i % 2 * 16));
    unsigned outside_all = PcGx.eye_capture ? 0 : 63;
    for (unsigned corner = 0; corner < 8 && outside_all; corner++) {
        float local[4] = { 0, 0, 0, 1 }, eye[4], clip[4];
        for (int axis = 0; axis < 3; axis++)
            local[axis] = (box[axis] + ((corner >> axis) & 1 ? box[axis + 3] : 0)) / 4096.0f;
        Transform(local, &gx.modelview.position, eye);
        Project(eye, clip);
        unsigned outside = 0;
        for (int axis = 0; axis < 3; axis++)
            outside |= (clip[axis] < -clip[3] ? 1u : 0u) << (axis * 2) |
                       (clip[axis] > clip[3] ? 2u : 0u) << (axis * 2);
        outside_all &= outside;
    }
    PcGxStatus = (PcGxStatus & ~REG_G3X_GXSTAT_TR_MASK) | (outside_all ? 0 : REG_G3X_GXSTAT_TR_MASK);
}

// ---- reading commands ----

typedef struct {
    void (*run)(u32 op, const u32 *words);
    u8 words;
} Command;

// One for each byte a packed word can hold; those that the console does not know have nothing to run
static const Command commands[256] = {
    [0x00] = { Ignore, 0 }, // no operation
    [0x10] = { MatrixMode, 1 },
    [0x11] = { Push, 0 },
    [0x12] = { Pop, 1 },
    [0x13] = { Store, 1 },
    [0x14] = { Restore, 1 },
    [0x15] = { LoadIdentity, 0 },
    [0x16] = { WholeMatrix, 16 },
    [0x17] = { WholeMatrix, 12 },
    [0x18] = { WholeMatrix, 16 },
    [0x19] = { WholeMatrix, 12 },
    [0x1a] = { WholeMatrix, 9 },
    [0x1b] = { ScaleOrTranslate, 3 },
    [0x1c] = { ScaleOrTranslate, 3 },
    [0x20] = { SetColor, 1 },
    [0x21] = { Normal, 1 },
    [0x22] = { TexCoord, 1 },
    [0x23] = { Vertex16, 2 },
    [0x24] = { Vertex10, 1 },
    [0x25] = { VertexPair, 1 },
    [0x26] = { VertexPair, 1 },
    [0x27] = { VertexPair, 1 },
    [0x28] = { VertexDelta, 1 },
    [0x29] = { PolygonAttr, 1 },
    [0x2a] = { TexImageParam, 1 },
    [0x2b] = { PaletteBase, 1 },
    [0x30] = { DiffuseAmbient, 1 },
    [0x31] = { SpecularEmission, 1 },
    [0x32] = { LightVector, 1 },
    [0x33] = { LightColor, 1 },
    [0x34] = { Shininess, 32 },
    [0x40] = { Begin, 1 },
    [0x41] = { Ignore, 0 }, // end of the primitive
    [0x50] = { SwapBuffers, 1 },
    [0x60] = { Ignore, 1 },     // viewport
    [0x70] = { BoxTest, 3 },
    [0x71] = { Unimplemented, 2 }, // position test
    [0x72] = { Unimplemented, 1 }, // vector test
};

// Most words written are the parameter of a command in the middle of a packed word. PcGx_Write does those with no stack
// frame of its own, as long as what the others need is not inlined into it.
#ifdef __GNUC__
#define APART static __attribute__((noinline))
#else
#define APART static
#endif

// A command of no words, or one that the console does not know
static void RunAlone(u32 op) {
    if (op < 256 && commands[op].run)
        commands[op].run(op, NULL);
    else
        Fail("Unknown geometry command", op);
}

// Runs the packed commands that need no words and leaves the rest, from the first that does
APART void Unpacked(u32 packed) {
    for (; packed && !commands[packed & 255].words && !PcGx.failed; packed >>= 8)
        RunAlone(packed & 255);
    gx.packed = packed;
}

// Runs a packed command that has its words, and those after it that need none
APART void RunThrough(u32 packed) {
    commands[packed & 255].run(packed & 255, gx.words);
    Unpacked(packed >> 8);
}

// A command's own register
APART void WriteRegister(u32 op, u32 value) {
    if (gx.word_count && gx.port != op) {
        Fail("Interrupted geometry command", op);
        return;
    }
    const u32 needed = op < 256 ? commands[op].words : 0;
    gx.port = op;
    gx.words[gx.word_count++] = value;
    if (gx.word_count < needed)
        return;
    gx.word_count = 0;
    if (needed)
        commands[op].run(op, gx.words);
    else
        RunAlone(op);
}

void PcGx_Write(uptr address, u32 value) {
    if (PcGx.failed)
        return;
    if (address != 0x04000400) {
        WriteRegister((u32)(address - 0x04000400) / 4, value);
        return;
    }
    // The FIFO: a word of commands, then their parameters
    const u32 packed = gx.packed, rest = packed >> 8, count = gx.word_count;
    if (!packed) {
        gx.word_count = 0;
        Unpacked(value);
        return;
    }
    const Command *command = &commands[packed & 255];
    gx.words[count] = value;
    if (count + 1 < command->words) {
        gx.word_count = count + 1;
        return;
    }
    gx.word_count = 0;
    if (rest && !commands[rest & 255].words) {
        RunThrough(packed);
        return;
    }
    gx.packed = rest;
    command->run(packed & 255, gx.words);
}

// ---- the frame and the registers read back ----

void PcGx_SetCaptureCallback(PcGxCaptureCallback callback) {
    captureCallback = callback;
}

void PcGx_Capture(void) {
    const u32 control = reg_GX_DISPCAPCNT;
    if ((control & 0x80000000u) && captureCallback)
        captureCallback(control);
    reg_GX_DISPCAPCNT &= ~0x80000000u;
}

u32 PcGx_GetPolygonCount(void) {
    return PcGx.vertex_count / 3;
}

u32 PcGx_GetVertexCount(void) {
    return PcGx.vertex_count;
}

void PcGx_BeginFrame(void) {
    PcGx.vertex_count = 0;
    PcGx.menu_layer_count = 0;
    PcGx.composite_scene = PcGx.battle_ui = false;
}

void PcGx_ClearFifo(void) {
    gx.packed = gx.word_count = gx.port = 0;
}

void PcGx_ResetHardware(void) {
    memset(&gx, 0, sizeof(gx));
    gx.projection.now = gx.projection.saved = gx.texture.now = gx.texture.saved = identity;
    gx.modelview.position = gx.modelview.vector = identity;
    for (int i = 0; i < 32; i++)
        gx.stack[i] = gx.modelview;
    gx.next.polygon = 0x001f00c0;
    gx.next.color[0] = gx.next.color[1] = gx.next.color[2] = gx.next.color[3] = 1;
    PcGx.vertex_count = 0;
    PcGx.failed = false;
    PcGx.error[0] = 0;
    PcGx.wide_scene = false;
    PcGx.projection_scale_x = 0.75f;
    PcGx.projection_scale_y = 1;
    PcGx.projection_shift_y = 0;
    PcGxStatus = 0;
    PcGx1DotDepth = 0;
}

void PcGx_ReadClipMatrix(void *output) {
    MtxFx44 *dest = output;
    const Matrix clip = Multiply(&gx.modelview.position, &gx.projection.now);
    for (int row = 0; row < 4; row++)
        for (int column = 0; column < 4; column++)
            dest->m[row][column] = (fx32)lrintf(clip.m[row][column] * 4096);
}

void PcGx_ReadVectorMatrix(void *output) {
    MtxFx33 *dest = output;
    for (int row = 0; row < 3; row++)
        for (int column = 0; column < 3; column++)
            dest->m[row][column] = (fx32)lrintf(gx.modelview.vector.m[row][column] * 4096);
}

// ---- uploads ----

static bool Upload(void *memory, size_t capacity, const void *src, u32 offset, u32 size, const char *error,
                   u32 value) {
    if (offset > capacity || size > capacity - offset) {
        Fail(error, value);
        return false;
    }
    memcpy((u8 *)memory + offset, src, size);
    return true;
}

#define UPLOAD_2D(memory, src, offset, size)                                                                           \
    Upload(memory, sizeof(memory), src, offset, size, "2D VRAM upload out of bounds", offset)

void *G2_GetOBJCharPtr(void) {
    return PcGx2D[0].object;
}

void *G2S_GetOBJCharPtr(void) {
    return PcGx2D[1].object;
}

void GX_LoadOBJ(const void *src, u32 offset, u32 size) {
    UPLOAD_2D(PcGx2D[0].object, src, offset, size);
}

void GXS_LoadOBJ(const void *src, u32 offset, u32 size) {
    UPLOAD_2D(PcGx2D[1].object, src, offset, size);
}

void GX_LoadOBJPltt(const void *src, u32 offset, u32 size) {
    UPLOAD_2D(PcGx2D[0].object_palette, src, offset, size);
}

void GXS_LoadOBJPltt(const void *src, u32 offset, u32 size) {
    UPLOAD_2D(PcGx2D[1].object_palette, src, offset, size);
}

// An empty load is let through wherever it points
void GX_LoadOBJExtPltt(const void *src, u32 offset, u32 size) {
    if (size)
        UPLOAD_2D(PcGx2D[0].object_extended_palette, src, offset, size);
}

void GXS_LoadOBJExtPltt(const void *src, u32 offset, u32 size) {
    if (size)
        UPLOAD_2D(PcGx2D[1].object_extended_palette, src, offset, size);
}

void GX_LoadOAM(const void *src, u32 offset, u32 size) {
    UPLOAD_2D(PcGx2D[0].oam, src, offset, size);
}

void GXS_LoadOAM(const void *src, u32 offset, u32 size) {
    UPLOAD_2D(PcGx2D[1].oam, src, offset, size);
}

void GX_LoadTex(const void *src, u32 offset, u32 size) {
    if (Upload(PcGx.textures, sizeof(PcGx.textures), src, offset, size, "Texture upload out of bounds", offset))
        PcGxTextureVersion++;
}

void GX_LoadTexPltt(const void *src, u32 offset, u32 size) {
    if (Upload(PcGx.palettes, sizeof(PcGx.palettes), src, offset, size, "Palette upload out of bounds", offset))
        PcGxPaletteVersion++;
}

void GX_LoadClearImageColor(const void *src, u32 size) {
    if (Upload(PcGx.clear_color, sizeof(PcGx.clear_color), src, 0, size, "Clear color image upload out of bounds",
               size))
        PcGxClearImageVersion++;
}

void GX_LoadClearImageDepth(const void *src, u32 size) {
    if (Upload(PcGx.clear_depth, sizeof(PcGx.clear_depth), src, 0, size, "Clear depth image upload out of bounds",
               size))
        PcGxClearImageVersion++;
}

// The host's memory needs no bank remapped around a load, and every load is done when it returns
void GX_BeginLoadTex(void) {
}
void GX_EndLoadTex(void) {
}
void GX_BeginLoadTexPltt(void) {
}
void GX_EndLoadTexPltt(void) {
}
void GX_BeginLoadOBJExtPltt(void) {
}
void GX_EndLoadOBJExtPltt(void) {
}
void GXS_BeginLoadOBJExtPltt(void) {
}
void GXS_EndLoadOBJExtPltt(void) {
}
void GX_BeginLoadClearImage(void) {
}
void GX_EndLoadClearImage(void) {
}

// ---- the rear plane ----

void GX_SetBankForClearImage(GXVRamClearImage banks) {
    clearImageBanks = banks;
    PcGxDisplay3D &= ~REG_G3X_DISP3DCNT_PRI_MASK;
    if (banks != GX_VRAM_CLEARIMAGE_NONE)
        PcGxDisplay3D |= REG_G3X_DISP3DCNT_PRI_MASK;
}

GXVRamClearImage GX_ResetBankForClearImage(void) {
    const GXVRamClearImage previous = clearImageBanks;
    clearImageBanks = GX_VRAM_CLEARIMAGE_NONE;
    return previous;
}

GXVRamClearImage GX_DisableBankForClearImage(void) {
    return GX_ResetBankForClearImage();
}

// The hardware widens 15 bits of depth to 24; only the far end fills the low nine
static float RearDepth(u32 depth) {
    depth &= 0x7fff;
    return (float)((depth << 9) + (depth == 0x7fff ? 511 : 0)) / 16777215.0f;
}

void PcGx_ReadRearPlane(PcGxRearPixel pixels[256 * 192]) {
    if (!(PcGxDisplay3D & REG_G3X_DISP3DCNT_PRI_MASK)) {
        const PcGxRearPixel flat = { reg_G3X_CLEAR_COLOR, RearDepth(reg_G3X_CLEAR_DEPTH) };
        for (unsigned i = 0; i < 256 * 192; i++)
            pixels[i] = flat;
        return;
    }
    const u32 offset = reg_G3X_CLRIMAGE_OFFSET;
    for (unsigned y = 0; y < 192; y++) {
        const unsigned row = ((y + (offset >> 8)) & 255) * 256;
        for (unsigned x = 0; x < 256; x++) {
            const unsigned source = row + ((x + offset) & 255);
            const u16 color = PcGx.clear_color[source];
            pixels[y * 256 + x].color = (color & 0x7fff) | ((color & 0x8000) ? 31u << 16 : 0);
            pixels[y * 256 + x].depth = RearDepth(PcGx.clear_depth[source]);
        }
    }
}
