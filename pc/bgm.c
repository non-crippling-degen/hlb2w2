#include "bgm.h"
#include "sequence.h"

enum { VOLUME_MAX = 127, CHANNEL_MASK_ALL = 0xffff };

static unsigned player, depth;
static unsigned stack[PC_BGM_STACK_LEVELS - 1];
static uint32_t ids[PC_BGM_PLAYERS];
static bool paused[PC_BGM_PLAYERS];
// A player's volume is its own, times its fader (what a fade in or out moves), times the gain of a change of BGM.
static unsigned volumes[PC_BGM_PLAYERS], faders[PC_BGM_PLAYERS];
static unsigned changeGain = VOLUME_MAX;
static struct {
    unsigned player, from, to, frames, total;
} fade;
// As the game's own counter: it runs out whether or not the level it was started on is still the current one.
static unsigned fadeFrames;
static struct {
    bool active;
    uint32_t sequence;
    unsigned mask, counter;
    int fadeIn, fadeOut;
} change;

static void Apply(unsigned index) {
    unsigned volume = volumes[index] * faders[index] / VOLUME_MAX;
    if (index == player)
        volume = volume * changeGain / VOLUME_MAX;
    PcSequence_Volume(index, volume);
}

static void SetFader(unsigned index, unsigned value) {
    faders[index] = value;
    Apply(index);
}

static void MoveFader(unsigned target, unsigned frames) {
    // On the console each player's volume moves by itself in the sound driver, so a fade begun on the level below
    // still ends where it was going. Here one record moves one fader, so the earlier fade is finished now: its
    // level is held and not heard, and must not come back from Pop part of the way through.
    if (fade.frames && fade.player != player)
        SetFader(fade.player, fade.to);
    fade.player = player;
    fade.from = faders[player];
    fade.to = target;
    fade.frames = fade.total = frames;
    if (!frames)
        SetFader(player, target);
}

static void Stop(void) {
    // A fade belongs to the sequence it was started on, and ends with it
    if (fade.player == player)
        fade.frames = 0;
    PcSequence_Stop(player);
    paused[player] = false;
    ids[player] = 0;
}

// The game asks for BGM 0 to have none: its own loader finds no such sequence and leaves the BGM stopped.
static void Start(uint32_t sequence, unsigned index) {
    player = index;
    if (fade.player == player)
        fade.frames = 0;
    paused[player] = false;
    faders[player] = VOLUME_MAX;
    ids[player] = sequence;
    if (sequence)
        PcBgm_StartSequence(sequence, player);
}

static void ResetChange(void) {
    change.active = false;
    change.mask = CHANNEL_MASK_ALL;
    change.sequence = 0;
    change.counter = 0;
    changeGain = VOLUME_MAX;
    Apply(player);
}

static void SetChangeGain(unsigned gain) {
    changeGain = gain;
    Apply(player);
}

// A change still fading when the game does something else to the BGM happens at once.
static void FinishChange(void) {
    if (!change.active)
        return;
    if (ids[player] != change.sequence)
        PcBgm_Play(change.sequence, change.mask);
    ResetChange();
}

static void UpdateChange(void) {
    if (!change.active)
        return;
    if (ids[player]) {
        if (ids[player] != change.sequence) {
            if (change.counter) {
                change.counter--;
                SetChangeGain(VOLUME_MAX * change.counter / (unsigned)change.fadeOut);
                return;
            }
        } else {
            if ((int)change.counter < change.fadeIn) {
                change.counter++;
                SetChangeGain(VOLUME_MAX * change.counter / (unsigned)change.fadeIn);
                return;
            }
            ResetChange();
            return;
        }
    }
    Stop();
    if (!change.sequence) {
        ResetChange();
        return;
    }
    changeGain = 0;
    change.counter = 0;
    Start(change.sequence, depth ? PC_BGM_STACK_PLAYER + depth - 1 : 0);
    // The channels asked for with the change, as when it is finished at once (FinishChange)
    if (change.mask != CHANNEL_MASK_ALL)
        PcSequence_ChannelMask(player, change.mask);
}

void PcBgm_Reset(void) {
    player = depth = 0;
    fadeFrames = 0;
    fade.frames = 0;
    for (unsigned i = 0; i < PC_BGM_PLAYERS; i++) {
        ids[i] = 0;
        paused[i] = false;
        volumes[i] = faders[i] = VOLUME_MAX;
    }
    change.fadeIn = change.fadeOut = 60;
    ResetChange();
}

void PcBgm_Update(void) {
    if (fade.frames) {
        fade.frames--;
        int span = (int)fade.to - (int)fade.from;
        SetFader(fade.player, (unsigned)((int)fade.from + span * (int)(fade.total - fade.frames) / (int)fade.total));
    }
    if (fadeFrames)
        fadeFrames--;
    UpdateChange();
}

unsigned PcBgm_Player(void) {
    return player;
}
unsigned PcBgm_Depth(void) {
    return depth;
}
uint32_t PcBgm_Id(void) {
    return ids[player];
}
void PcBgm_SetId(uint32_t sequence) {
    ids[player] = sequence;
}
void PcBgm_SetVolume(unsigned index, unsigned volume) {
    if (index >= PC_BGM_PLAYERS)
        return;
    volumes[index] = volume > VOLUME_MAX ? VOLUME_MAX : volume;
    Apply(index);
}
unsigned PcBgm_Volume(unsigned index) {
    return index < PC_BGM_PLAYERS ? volumes[index] : 0;
}
bool PcBgm_Paused(unsigned index) {
    return index < PC_BGM_PLAYERS && paused[index];
}

void PcBgm_Play(uint32_t sequence, unsigned channelMask) {
    ResetChange();
    Stop();
    Start(sequence, depth ? PC_BGM_STACK_PLAYER + depth - 1 : 0);
    if (channelMask != CHANNEL_MASK_ALL)
        PcSequence_ChannelMask(player, channelMask);
}

// GFL_SndBGMStop: despite its name it starts a sequence, on the player of the second BGM.
void PcBgm_PlaySecond(uint32_t sequence) {
    ResetChange();
    Stop();
    Start(sequence, depth ? PC_BGM_STACK_PLAYER + depth - 1 : PC_BGM_SECOND_PLAYER);
}

// A sequence started on the current level without the rest of a change of BGM, as the musical does: it is heard
// whatever fade or pause the sequence before it was left in.
void PcBgm_StartCurrent(uint32_t sequence) {
    Start(sequence, player);
}

void PcBgm_StopImmediate(void) {
    ResetChange();
    Stop();
}

void PcBgm_RequestChange(uint32_t sequence, unsigned channelMask, int fadeOutFrames, int fadeInFrames) {
    change.mask = channelMask;
    change.sequence = sequence;
    change.fadeIn = fadeInFrames;
    change.fadeOut = fadeOutFrames;
    change.counter = fadeOutFrames > 0 ? (unsigned)fadeOutFrames : 0;
    change.active = true;
}

void PcBgm_SetPaused(bool pause) {
    FinishChange();
    paused[player] = pause;
    PcSequence_Pause(player, pause);
}

void PcBgm_FadeIn(unsigned frames) {
    FinishChange();
    SetFader(player, 0);
    MoveFader(VOLUME_MAX, frames);
    fadeFrames = frames;
}

void PcBgm_FadeOut(unsigned frames) {
    FinishChange();
    MoveFader(0, frames);
    fadeFrames = frames;
}

bool PcBgm_IsFading(void) {
    return fadeFrames != 0;
}

bool PcBgm_IsPlaying(void) {
    return ids[player] && PcSequence_Active(player);
}

void PcBgm_Push(void) {
    FinishChange();
    if (depth == PC_BGM_STACK_LEVELS - 1)
        return;
    // The console frees the waves of the BGM below, so it cannot sound until it is popped. Here it is held in place.
    PcSequence_Pause(player, true);
    stack[depth++] = player;
    player = PC_BGM_STACK_PLAYER + depth - 1;
    ids[player] = 0;
    paused[player] = false;
    faders[player] = VOLUME_MAX;
}

void PcBgm_Pop(void) {
    FinishChange();
    if (!depth)
        return;
    Stop();
    player = stack[--depth];
    // Held by the push alone: the game's own pause, if it asked for one, stays until it lifts it.
    PcSequence_Pause(player, paused[player]);
    Apply(player);
}
