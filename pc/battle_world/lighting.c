// The light a battle's map is seen in. The triangles already carry the field's light of the hour and season: the
// game's renderer lit them as it drew them for the capture. What is left is what the field sets beside its
// triangles: the colour behind everything, and the fog, which the console lays over the picture by depth.
#include "world.h"
#include "nitro/gx.h"
#include "nnsys/g3d.h"
#include <SDL3/SDL.h>
#include <math.h>

void PcBwLight_Read(PcBwLight *light, float scale, float toTarget) {
    SDL_zerop(light);
    u32 clear = reg_G3X_CLEAR_COLOR;
    for (int i = 0; i < 3; i++)
        light->sky[i] = ((clear >> (i * 5)) & 31) / 31.0f;
    // A light's direction is three signed tenths-of-a-word, the way the geometry engine takes it
    for (int i = 0; i < 3; i++)
        light->sun[i] = -(float)((s32)(NNS_G3dGlb.lightVec[0] << (22 - i * 10)) >> 22) / 512.0f;
    if (!(PcGxDisplay3D & 0x80))
        return;
    // The fog thickens over 32 steps of depth from its offset. A depth is a distance through the field's projection;
    // the battle's camera stands far nearer the ground than the field's, so the distances are counted from where the
    // field's camera looks, and from the middle of the battle.
    float m22 = NNS_G3dGlb.projMtx.m[2][2] / 4096.0f, m32 = NNS_G3dGlb.projMtx.m[3][2] / 4096.0f;
    if (fabsf(m22 - 1) < 1e-4f || fabsf(m22 + 1) < 1e-4f)
        return;
    float nearPlane = m32 / (m22 - 1), farPlane = m32 / (m22 + 1);
    u32 shift = (PcGxDisplay3D & REG_G3X_DISP3DCNT_FOG_SHIFT_MASK) >> REG_G3X_DISP3DCNT_FOG_SHIFT_SHIFT;
    float first = (reg_G3X_FOG_OFFSET & 0x7fff) / 32767.0f;
    float last = SDL_min(first + 32 * (float)(0x400 >> shift) / 32767.0f, 1.0f);
    float distances[2];
    for (int i = 0; i < 2; i++) {
        float depth = i ? last : first;
        distances[i] = nearPlane * farPlane / (farPlane - depth * (farPlane - nearPlane));
    }
    u32 color = reg_G3X_FOG_COLOR;
    u32 densest = 0;
    for (int i = 0; i < 8; i++) {
        u32 word = (&reg_G3X_FOG_TABLE_0)[i];
        for (int j = 0; j < 4; j++)
            densest = SDL_max(densest, (word >> (j * 8)) & 127);
    }
    if (!densest || distances[1] <= distances[0])
        return;
    light->fog = true;
    for (int i = 0; i < 3; i++)
        light->fogColor[i] = ((color >> (i * 5)) & 31) / 31.0f * densest / 127.0f;
    const float battleMiddle = 20;
    // Never nearer than the far side of the battle itself
    light->fogNear = SDL_max((distances[0] - toTarget) * scale + battleMiddle, 34.0f);
    light->fogFar = SDL_max((distances[1] - toTarget) * scale + battleMiddle, light->fogNear + 24);
}
