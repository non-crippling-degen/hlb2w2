#include "ui_motion.h"
#include "gx_backend.h"
#include "ui_components.h"
#include "ui_space.h"
#include "constants/sound.h"
#include "gfl/sound.h"
#include <math.h>

// A thing not drawn for this many ticks has gone. Ticks and not time, so that a slow one starts nothing over
enum { FORGOTTEN_TICKS = 6 };
static u32 tick;

typedef enum { TRACK_NONE, TRACK_SHOWN, TRACK_GLIDE, TRACK_CHANGED } TrackKind;
typedef struct {
    const void *key;
    Uint64 since, seen;
    u32 drawn;
    TrackKind kind;
    unsigned part;
    u32 word;
    float value;
} Track;

// What is known of a thing, or a place for it: new says that it has only now come up. With every place taken by things
// still in view there is none, and the thing stands still.
static Track *Find(TrackKind kind, const void *key, unsigned part, Uint64 now, bool *new) {
    static Track tracks[256];
    Track *open = NULL;
    for (u32 i = 0; i < SDL_arraysize(tracks); i++) {
        Track *track = &tracks[i];
        const bool forgotten = track->kind == TRACK_NONE || tick - track->drawn > FORGOTTEN_TICKS;
        if (!forgotten && track->kind == kind && track->key == key && track->part == part) {
            *new = false;
            return track;
        }
        if (forgotten && !open)
            open = track;
    }
    *new = true;
    if (open)
        *open = (Track){ .key = key, .since = now, .seen = now, .drawn = tick, .kind = kind, .part = part };
    return open;
}

float PcUi_Shown(const void *key, unsigned part, unsigned delay, unsigned milliseconds) {
    const Uint64 now = SDL_GetTicks();
    bool new;
    Track *track = Find(TRACK_SHOWN, key, part, now, &new);
    if (!track)
        return 1;
    track->seen = now;
    track->drawn = tick;
    return PcUi_Ease(track->since + delay, milliseconds);
}

float PcUi_Glide(const void *key, unsigned part, float target, unsigned milliseconds) {
    const Uint64 now = SDL_GetTicks();
    bool new;
    Track *track = Find(TRACK_GLIDE, key, part, now, &new);
    if (!track)
        return target;
    if (new || PcUi_ReducedMotion() || !milliseconds)
        track->value = target;
    else
        // The same share of what is left in each millisecond, so that a target that itself moves is followed
        track->value += (target - track->value) * (1 - SDL_expf(-5.0f * (now - track->seen) / milliseconds));
    if (fabsf(target - track->value) < 0.002f)
        track->value = target;
    track->seen = now;
    track->drawn = tick;
    return track->value;
}

float PcUi_Changed(const void *key, unsigned part, u32 value, unsigned milliseconds) {
    const Uint64 now = SDL_GetTicks();
    bool new;
    Track *track = Find(TRACK_CHANGED, key, part, now, &new);
    if (!track)
        return 0;
    track->seen = now;
    track->drawn = tick;
    if (new) {
        track->word = value;
        track->since = 0;
    } else if (track->word != value) {
        track->word = value;
        track->since = now;
    }
    return track->since ? 1 - PcUi_Ease(track->since, milliseconds) : 0;
}

PcUiMotion PcUi_MotionBegin(void) {
    return (PcUiMotion){ PcGx.vertex_count, PcGx.menu_layer_count };
}

void PcUi_MotionEnd(PcUiMotion from, float x, float y) {
    if (x == 0 && y == 0)
        return;
    const PcUiSpace *space = PcUiSpace_Get();
    float left, top, right, bottom;
    PcUiSpace_ToClip(space, PC_UI_ANCHOR_FRAME, 0, 0, &left, &top);
    PcUiSpace_ToClip(space, PC_UI_ANCHOR_FRAME, x, y, &right, &bottom);
    for (u32 i = from.vertex; i < PcGx.vertex_count; i++) {
        PcGxVertex *v = &PcGx.vertices[i];
        if (!(v->polygon & PC_GX_POLYGON_UI))
            continue;
        v->clip[0] += right - left;
        v->clip[1] += bottom - top;
    }
    for (u32 i = from.layer; i < PcGx.menu_layer_count; i++) {
        PcGx.menu_layers[i].x += x;
        PcGx.menu_layers[i].y += y;
    }
}

static struct {
    bool waiting, late, heard;
    PcUiSound sound;
} wanted;

void PcUi_Sound(PcUiSound sound) {
    if (!wanted.heard) {
        wanted.waiting = true;
        wanted.late = false;
        wanted.sound = sound;
    }
}

void PcUi_SoundHeard(void) {
    wanted.heard = true;
    wanted.waiting = false;
}

void PcUi_SoundEndFrame(void) {
    static const u16 sounds[PC_UI_SOUND_COUNT] = {
        [PC_UI_SOUND_MOVE] = SEQ_SE_SELECT1,  [PC_UI_SOUND_CHOOSE] = SEQ_SE_DECIDE1, [PC_UI_SOUND_BACK] = SEQ_SE_CANCEL1,
        [PC_UI_SOUND_OPEN] = SEQ_SE_OPEN1,    [PC_UI_SOUND_CLOSE] = SEQ_SE_CLOSE1,   [PC_UI_SOUND_PAGE] = SEQ_SE_SYS_07,
        [PC_UI_SOUND_REFUSE] = SEQ_SE_BEEP,
    };
    if (wanted.waiting && wanted.late) {
        wanted.waiting = false;
        GFL_SndSEPlay(sounds[wanted.sound]);
    }
    wanted.late = wanted.waiting;
    wanted.heard = false;
    tick++;
}
