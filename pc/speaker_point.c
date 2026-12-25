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

static float Clamp(float value, float low, float high) {
    return value < low ? low : value > high ? high : value;
}

void PcSpeakerPoint_Tail(float speakerX, float left, float width, float inset, float baseWidth, float visibleLeft,
                         float visibleRight, float *tipX, float *baseX) {
    *tipX = Clamp(speakerX, visibleLeft + 4, visibleRight - 4);
    *baseX = speakerX < left + width / 2 ? left + inset + baseWidth / 2 : left + width - inset - baseWidth / 2;
}

bool PcSpeakerPoint_TailRow(float baseX, float baseWidth, float baseY, float tipX, float tipY, float y, float *from, float *to) {
    if (baseY <= tipY || y < tipY || y > baseY)
        return false;
    const float along = (baseY - y) / (baseY - tipY);
    *from = baseX - baseWidth / 2 + (tipX - (baseX - baseWidth / 2)) * along;
    *to = baseX + baseWidth / 2 + (tipX - (baseX + baseWidth / 2)) * along;
    return true;
}
