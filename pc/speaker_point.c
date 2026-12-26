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

static float Away(float a, float b) {
    return a < b ? b - a : a - b;
}

// The tail with its base's middle at baseX: as long as length, or shorter, before the nearest of the others who stand in
// it. blocker is the last of them, or -1
static bool TailAt(float line, int way, float speakerX, float baseX, float length, const PcSpeakerBox *others, int count,
                   int *blocker, PcSpeakerTail *tail) {
    for (int again = 0; again <= count && length >= PC_SPEAKER_TAIL_MIN; again++) {
        *tail = (PcSpeakerTail){ baseX, Clamp(length * 0.6f, PC_SPEAKER_TAIL_NARROW, PC_SPEAKER_TAIL_WIDE), 0, length };
        tail->tipX = Clamp(speakerX, baseX - PC_SPEAKER_LEAN * length, baseX + PC_SPEAKER_LEAN * length);
        const float baseLeft = baseX - tail->width / 2, baseRight = baseX + tail->width / 2;
        const float left = tail->tipX < baseLeft ? tail->tipX : baseLeft, right = tail->tipX > baseRight ? tail->tipX : baseRight;
        float clear = length;
        for (int i = 0; i < count; i++) {
            const PcSpeakerBox *box = &others[i];
            const float near = way < 0 ? line - box->bottom : box->top - line, far = way < 0 ? line - box->top : box->bottom - line;
            if (box->right > left && box->left < right && far > 0 && near - PC_SPEAKER_TAIL_CLEAR < clear) {
                clear = near - PC_SPEAKER_TAIL_CLEAR;
                *blocker = i;
            }
        }
        if (clear >= length)
            return true;
        length = clear;
    }
    return false;
}

bool PcSpeakerPoint_Tail(float line, int way, float from, float to, PcSpeakerBox speaker, const PcSpeakerBox *others, int count,
                         int *side, PcSpeakerTail *tail) {
    // It aims no farther than its room goes: past its ends stand the window's corner and the panels beside it
    const float speakerX = Clamp((speaker.left + speaker.right) / 2, from, to);
    // The base stands a little towards the window's middle, so that the tail leans to the speaker; which side of them that
    // is stays the same while it shows
    if (!*side)
        *side = speakerX < (from + to) / 2 ? -1 : 1;
    const float room = (way < 0 ? line - speaker.bottom : speaker.top - line) - PC_SPEAKER_TAIL_CLEAR;
    float length = Clamp(room / 2, PC_SPEAKER_TAIL_MIN, PC_SPEAKER_TAIL_MAX);
    // A speaker whose head is at the window, the rest of them clear of it: as long as it may be, and beside them below
    const bool close = room < PC_SPEAKER_TAIL_MIN;
    if (close) {
        const float shown = way < 0 ? line - speaker.top : speaker.bottom - line;
        if (shown < PC_SPEAKER_TAIL_MIN + PC_SPEAKER_TAIL_CLEAR)
            return false;
        length = Clamp(shown / 2, PC_SPEAKER_TAIL_MIN, PC_SPEAKER_TAIL_MAX / 2);
    } else if (length > room) {
        length = room;
    }
    const float half = Clamp(length * 0.6f, PC_SPEAKER_TAIL_NARROW, PC_SPEAKER_TAIL_WIDE) / 2;
    int blocker = -1;
    if (from + half > to - half)
        return false;
    if (!close && TailAt(line, way, speakerX, Clamp(speakerX - *side * length * 0.4f, from + half, to - half), length, others, count, &blocker, tail))
        return true;
    // Somebody stands right at the window there: beside them, on the side nearer to the speaker first
    if (!close && blocker < 0)
        return false;
    const PcSpeakerBox *who = close ? &speaker : &others[blocker];
    const int first = close ? -*side : speakerX < (who->left + who->right) / 2 ? -1 : 1;
    for (int turn = first; turn == first || turn == -first; turn -= 2 * first) {
        const float edge = turn < 0 ? who->left - PC_SPEAKER_TAIL_CLEAR : who->right + PC_SPEAKER_TAIL_CLEAR, baseX = edge + turn * half;
        // Its point goes no farther than that side of them, so it stands straight up beside them
        const float aimed = turn < 0 ? (speakerX < edge ? speakerX : edge) : (speakerX > edge ? speakerX : edge);
        if (baseX - half >= from && baseX + half <= to && Away(baseX, speakerX) <= PC_SPEAKER_TAIL_ASIDE &&
            TailAt(line, way, aimed, baseX, length, others, count, &blocker, tail))
            return true;
    }
    return false;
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
