#include "../ball_throw/ball_throw.h"
#include "../ball_throw/deploy.h"
#include "../gx_backend.h"
#include "check.h"

#include <math.h>
#include <nnsys/g3d.h>
#include <string.h>

// The camera stands 2 up and 20 back and looks along -z; the lens is a plain perspective
static const float LENS_X = 1.3f, LENS_Y = 1.7f, EYE_Y = 2, EYE_Z = 20;
// Format 4 (256 colours), 8 by 8, colour 0 clear
#define TEXTURE(address) (4u << 26 | 1u << 29 | (address) / 8)
enum { SHADOW_PALETTE = 30 };

static void Camera(void) {
    memset(&NNS_G3dGlb.cameraMtx, 0, sizeof(NNS_G3dGlb.cameraMtx));
    memset(&NNS_G3dGlb.projMtx, 0, sizeof(NNS_G3dGlb.projMtx));
    for (int i = 0; i < 3; i++)
        NNS_G3dGlb.cameraMtx.m[i][i] = 4096;
    NNS_G3dGlb.cameraMtx.m[3][1] = (fx32)(-EYE_Y * 4096);
    NNS_G3dGlb.cameraMtx.m[3][2] = (fx32)(-EYE_Z * 4096);
    NNS_G3dGlb.projMtx.m[0][0] = (fx32)(LENS_X * 4096);
    NNS_G3dGlb.projMtx.m[1][1] = (fx32)(LENS_Y * 4096);
    NNS_G3dGlb.projMtx.m[2][2] = -4096;
    NNS_G3dGlb.projMtx.m[2][3] = -4096;
    NNS_G3dGlb.projMtx.m[3][2] = -8192;
}

static PcGxVertex Vertex(float x, float y, float z, float u, float v, u32 texture, u32 palette) {
    const float w = EYE_Z - z;
    PcGxVertex out = { .uv = { u, v }, .color = { 1, 1, 1, 1 }, .texture = texture, .palette = palette };
    out.clip[0] = x * LENS_X * PcGx.projection_scale_x;
    out.clip[1] = (y - EYE_Y) * LENS_Y * PcGx.projection_scale_y + w * PcGx.projection_shift_y;
    out.clip[2] = w - 2;
    out.clip[3] = w;
    return out;
}

static void Quad(float left, float bottom, float width, float height, float z, u32 texture, u32 palette) {
    const PcGxVertex a = Vertex(left, bottom + height, z, 0, 0, texture, palette),
                     b = Vertex(left, bottom, z, 0, 8, texture, palette),
                     c = Vertex(left + width, bottom, z, 8, 8, texture, palette),
                     d = Vertex(left + width, bottom + height, z, 8, 0, texture, palette);
    const PcGxVertex corners[6] = { a, b, c, a, c, d };
    memcpy(&PcGx.vertices[PcGx.vertex_count], corners, sizeof(corners));
    PcGx.vertex_count += 6;
}

// A sprite of two quads side by side, each with its shadow's quad after it
static void Sprite(float x, float y, float z, u32 texture, u32 palette) {
    for (int i = 0; i < 2; i++) {
        Quad(x - 2 + 2 * i, y, 2, 4, z, texture, palette);
        Quad(x - 3 + 2 * i, y - 0.5f, 3, 1, z, texture, SHADOW_PALETTE);
    }
}

static void Colour(u32 palette, u32 index, u32 colour) {
    PcGx.palettes[palette * 16 + index * 2] = (u8)colour;
    PcGx.palettes[palette * 16 + index * 2 + 1] = (u8)(colour >> 8);
}

// The left half of each row is clear, the right half colour 1
static void Picture(u32 address) {
    for (u32 i = 0; i < 64; i++)
        PcGx.textures[(address + i) % PC_GX_TEX_BYTES] = i % 8 >= 4;
}

static const float NEAR_FOOT[3] = { -5, -3, 4 }, FAR_FOOT[3] = { 3, 0, -6 };

static void Scene(void) {
    PcGx.vertex_count = 0;
    Sprite(FAR_FOOT[0], FAR_FOOT[1], FAR_FOOT[2], TEXTURE(64), 1);
    Sprite(NEAR_FOOT[0], NEAR_FOOT[1], NEAR_FOOT[2], TEXTURE(128), 2);
}

int main(void) {
    static PcThrowPixels pixels;
    u32 range[2];

    Camera();
    PcGx.wide_scene = true;
    PcGx.projection_scale_x = 0.75f;
    PcGx.projection_scale_y = 0.9f;
    PcGx.projection_shift_y = 0.1f;
    Picture(64);
    Picture(128);
    Colour(1, 1, 31);
    Colour(2, 1, 31 << 5);
    Scene();
    const u32 count = PcGx.vertex_count;

    // Each foot finds its own sprite, shadows and all
    CHECK(PcThrowSprite_Find(0, count, FAR_FOOT, range));
    CHECK(range[0] == 0 && range[1] == 24);
    CHECK(PcThrowSprite_Find(0, count, NEAR_FOOT, range));
    CHECK(range[0] == 24 && range[1] == 48);
    // One that floats is found from the ground under it
    CHECK(PcThrowSprite_Find(0, count, (float[3]){ 3, -3, -6 }, range) && range[0] == 0);
    CHECK(!PcThrowSprite_Find(0, count, (float[3]){ 12, 0, -6 }, range));

    // Of two sprites over the same ground, the one that stands on it, though another is drawn first and in front
    PcGx.vertex_count = 0;
    Sprite(0.5f, -1, 4, TEXTURE(128), 2);
    Sprite(FAR_FOOT[0], FAR_FOOT[1], FAR_FOOT[2], TEXTURE(64), 1);
    CHECK(PcThrowSprite_Find(0, PcGx.vertex_count, FAR_FOOT, range) && range[0] == 24);
    // One that has only begun to grow is made larger from its foot and read at that size
    PcGx.vertex_count = 0;
    Quad(FAR_FOOT[0] - 0.2f, FAR_FOOT[1] + 0.1f, 0.4f, 0.3f, FAR_FOOT[2], TEXTURE(64), 1);
    range[0] = 0;
    range[1] = PcGx.vertex_count;
    PcThrowSprite_Grow(range, FAR_FOOT, 10);
    PcThrowSprite_Sample(range, FAR_FOOT, &pixels);
    CHECK(pixels.count > PC_THROW_PIXELS / 2);
    for (u32 i = 0; i < pixels.count; i++) {
        const float x = pixels.pixels[i].at[0] * PC_THROW_UNIT, y = pixels.pixels[i].at[1] * PC_THROW_UNIT;
        CHECK(x > -0.02f && x < 2.02f && y > 0.98f && y < 4.02f);
    }
    Scene();

    // The right half of each quad shows, red: x in 0..2 and 2..4 from the left edge, which is at -2
    CHECK(PcThrowSprite_Find(0, count, FAR_FOOT, range));
    PcThrowSprite_Sample(range, FAR_FOOT, &pixels);
    CHECK(pixels.count > PC_THROW_PIXELS * 8 / 10 && pixels.count <= PC_THROW_PIXELS);
    bool left = false, right = false;
    for (u32 i = 0; i < pixels.count; i++) {
        const float x = pixels.pixels[i].at[0] * PC_THROW_UNIT, y = pixels.pixels[i].at[1] * PC_THROW_UNIT;
        CHECK(y > -0.02f && y < 4.02f);
        CHECK((x > -1.02f && x < 0.02f) || (x > 0.98f && x < 2.02f));
        CHECK(pixels.pixels[i].color[0] == 1 && pixels.pixels[i].color[1] == 0 && pixels.pixels[i].color[2] == 0);
        left |= x < 0;
        right |= x > 0;
    }
    CHECK(left && right);
    // The squares together are about as large as what shows, 2 by 4 battle units
    const float side = pixels.size * PC_THROW_UNIT;
    CHECK(fabsf(side * side * pixels.count - 8) < 0.8f);

    // Light brightens the sprite and not its shadow, body thins both, and the other sprite is left alone
    PcThrowSprite_Fade(range, 1, 0.5f);
    CHECK(PcGx.vertices[0].color[0] > PcGx.vertices[0].color[2] && PcGx.vertices[0].color[2] > 1);
    CHECK(PcGx.vertices[6].color[0] == 1 && PcGx.vertices[6].color[3] == 0.5f);
    CHECK(PcGx.vertices[0].color[3] == 0.5f);
    CHECK(PcGx.vertices[24].color[0] == 1 && PcGx.vertices[24].color[3] == 1);
    Scene();
    static PcGxVertex before[48];
    memcpy(before, PcGx.vertices, sizeof(before));
    PcThrowSprite_Fade(range, 0, 0);
    for (u32 v = 0; v < 24; v += 3)
        CHECK(!memcmp(PcGx.vertices[v].clip, PcGx.vertices[v + 1].clip, sizeof(before[0].clip)) &&
              !memcmp(PcGx.vertices[v].clip, PcGx.vertices[v + 2].clip, sizeof(before[0].clip)));
    CHECK(PcGx.vertex_count == count && !memcmp(&PcGx.vertices[24], &before[24], 24 * sizeof(before[0])));

    // A texture and a palette at the end of memory go on at its beginning, not into what lies after
    PcGx.vertex_count = 0;
    Sprite(FAR_FOOT[0], FAR_FOOT[1], FAR_FOOT[2], TEXTURE(PC_GX_TEX_BYTES - 8), PC_GX_PLTT_BYTES / 16);
    memset(PcGx.textures, 0, sizeof(PcGx.textures));
    Picture(PC_GX_TEX_BYTES - 8);
    memset(PcGx.palettes, 0, 64);
    Colour(0, 1, 31 << 10);
    CHECK(PcThrowSprite_Find(0, PcGx.vertex_count, FAR_FOOT, range));
    PcThrowSprite_Sample(range, FAR_FOOT, &pixels);
    CHECK(pixels.count > PC_THROW_PIXELS * 8 / 10);
    for (u32 i = 0; i < pixels.count; i++)
        CHECK(pixels.pixels[i].color[2] == 1 && pixels.pixels[i].color[0] == 0);

    // Empty, backward, cut short and past the list's end
    const u32 odd[4][2] = { { 0, 0 }, { 12, 6 }, { 0, 2 }, { 1000, 2000 } };
    memcpy(before, PcGx.vertices, sizeof(before));
    for (int i = 0; i < 4; i++) {
        CHECK(!PcThrowSprite_Find(odd[i][0], odd[i][1], FAR_FOOT, range));
        PcThrowSprite_Sample(odd[i], FAR_FOOT, &pixels);
        CHECK(pixels.count == 0);
        PcThrowSprite_Fade(odd[i], 1, 0);
    }
    CHECK(!memcmp(PcGx.vertices, before, sizeof(before)));
    const u32 beyond[2] = { 0, 1000000 };
    PcThrowSprite_Sample(beyond, FAR_FOOT, &pixels);
    CHECK(pixels.count > 0);
    return 0;
}
