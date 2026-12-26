#include "speaker_point.h"

bool PcSpeakerPoint_Clip(const float camera[12], const float projection[16], const float world[3], float *clipX, float *clipY) {
    float view[3];
    for (int i = 0; i < 3; i++)
        view[i] = world[0] * camera[i] + world[1] * camera[3 + i] + world[2] * camera[6 + i] + camera[9 + i];
    float x = view[0] * projection[0] + view[1] * projection[4] + view[2] * projection[8] + projection[12];
    float y = view[0] * projection[1] + view[1] * projection[5] + view[2] * projection[9] + projection[13];
    float w = view[0] * projection[3] + view[1] * projection[7] + view[2] * projection[11] + projection[15];
    if (w <= 0)
        return false;
    *clipX = x / w;
    *clipY = y / w;
    return true;
}

float PcSpeakerPoint_Pixel(float clipX, PcViewport scene, float projectionScaleX) {
    return scene.x + scene.width * 0.5f * (1 + clipX * projectionScaleX);
}

float PcSpeakerPoint_PixelY(float clipY, PcViewport scene, float projectionScaleY) {
    return scene.y + scene.height * 0.5f * (1 - clipY * projectionScaleY);
}

bool PcSpeakerPoint_Shows(float footX, float footY, float headY, PcViewport scene) {
    const float side = (footY - headY) / 3;
    return footX + side > scene.x && footX - side < (float)scene.x + scene.width && footY > scene.y && headY < (float)scene.y + scene.height;
}

static float Clamp(float value, float low, float high) {
    return value < low ? low : value > high ? high : value;
}

void PcSpeakerPoint_Tail(float speakerX, float left, float width, float inset, float baseWidth, float rise, float visibleLeft,
                         float visibleRight, int *side, float *tipX, float *baseX) {
    if (!*side)
        *side = speakerX < left + width / 2 ? -1 : 1;
    const float end = *side < 0 ? left + inset + baseWidth / 2 : left + width - inset - baseWidth / 2;
    *tipX = Clamp(speakerX, visibleLeft + 4, visibleRight - 4);
    *baseX = Clamp(end, *tipX - PC_SPEAKER_LEAN * rise, *tipX + PC_SPEAKER_LEAN * rise);
}

static float Far(const float a[3], const float b[3]) {
    float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return (dx < 0 ? -dx : dx) + (dz < 0 ? -dz : dz) + (dy < 0 ? -dy : dy) / 4;
}

int PcSpeakerPoint_Choose(const float target[3], const PcSpeakerCandidate *actors, int count, int held, const float heldOffset[3]) {
    if (held >= 0 && held < count && heldOffset) {
        const float expected[3] = { actors[held].position[0] + heldOffset[0], actors[held].position[1] + heldOffset[1],
                                    actors[held].position[2] + heldOffset[2] };
        if (Far(expected, target) <= PC_SPEAKER_HOLD)
            return held;
    }
    int best = -1, player = -1;
    float nearest = PC_SPEAKER_REACH, playerFar = PC_SPEAKER_REACH;
    for (int i = 0; i < count; i++) {
        const float far = Far(actors[i].position, target);
        if (actors[i].player) {
            if (far < playerFar) {
                playerFar = far;
                player = i;
            }
        } else if (far < nearest) {
            nearest = far;
            best = i;
        }
    }
    return best >= 0 ? best : player;
}

bool PcSpeakerPoint_TailRow(float baseX, float baseWidth, float baseY, float tipX, float tipY, float y, float *from, float *to) {
    if (baseY <= tipY || y < tipY || y > baseY)
        return false;
    const float along = (baseY - y) / (baseY - tipY);
    *from = baseX - baseWidth / 2 + (tipX - (baseX - baseWidth / 2)) * along;
    *to = baseX + baseWidth / 2 + (tipX - (baseX + baseWidth / 2)) * along;
    return true;
}
