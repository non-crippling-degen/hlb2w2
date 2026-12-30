#include "sequence.h"
#include "audio.h"
#include <SDL3/SDL.h>
#include <math.h>
#include <nitro/snd/common/bank.h>
#include <nitro/snd/common/util.h>
#include <nitro/snd/common/work.h>

// The console's sound driver runs as it is (libntr: commands, tempo, envelopes, modulation). This file is what it
// drives: the banks its notes are read from, the sixteen channels, and the mix.
SNDWork SNDi_Work;
static SNDSharedWork shared;
SNDSharedWork *SNDi_SharedWork = &shared;

// The driver hands the header back with every note of the player
typedef struct {
    SNDBankData header;
    PcSoundResource file, waves[4];
} PcBank;
static PcBank banks[SND_PLAYER_NUM];

typedef struct {
    // What is played, and the memory of the channel's own it lies in, if any
    const int16_t *samples;
    int16_t *owned;
    // A wave is decoded as far as it has been played: most notes end long before their wave does
    const uint8_t *source;
    size_t decoded;
    int format;
    PcAdpcm adpcm;
    size_t count, loop_start;
    bool loop;
    // What the driver changes while the note sounds
    double step;
    float gain, pan;
    // What a sample is multiplied by to lie between -1 and 1: a power of two, so that nothing is rounded
    float unit;
    // Where it has got to
    double position;
    bool active;
} PcVoice;
static PcVoice voices[SND_CHANNEL_NUM];
// The player each channel's note belongs to, or SND_PLAYER_NUM
static unsigned owners[SND_CHANNEL_NUM];
// Output frames left until the driver's next step, which comes every 64 * 2728 cycles of the console's bus
static double frames_to_step;
#define FRAMES_PER_STEP (48000.0 * 64 * 2728 / 33513982)
// The loudest sample each player has put out since it was last asked: the music's and the effects' are told apart.
static float playerPeaks[SND_PLAYER_NUM + 1];
// The host's volume for each player, and for channels no player owns, on top of the game's own
static float playerGains[SND_PLAYER_NUM + 1] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1 };

// Waves the game has put in the place of an archive's own
typedef struct {
    const uint8_t *archive;
    unsigned index;
    PcSoundResource wave;
} PcReplacement;
static PcReplacement *replacements;
static size_t replacement_count;

static PcReplacement *FindReplacement(const uint8_t *archive, unsigned index) {
    for (size_t i = 0; i < replacement_count; i++)
        if (replacements[i].archive == archive && replacements[i].index == index)
            return &replacements[i];
    return NULL;
}

void PcSequence_ClearWaveReplacements(void) {
    SDL_free(replacements);
    replacements = NULL;
    replacement_count = 0;
}

// A bank (SBNK) and a wave archive (SWAR) both list their entries after a count of them
static bool Entry(PcSoundResource file, size_t index, uint32_t *entry) {
    if (!PcSound_Contains(file, 56, 4) || index >= PcSound_Read32(file.data + 56) ||
        !PcSound_Contains(file, 60 + index * 4, 4))
        return false;
    *entry = PcSound_Read32(file.data + 60 + index * 4);
    return true;
}

bool PcSequence_ReplaceWave(PcSoundResource archive, unsigned index, PcSoundResource source, unsigned source_index) {
    uint32_t replaced, offset;
    if (!Entry(archive, index, &replaced) || !Entry(source, source_index, &offset) ||
        !PcSound_Contains(source, offset, 12))
        return false;
    PcReplacement *replacement = FindReplacement(archive.data, index);
    if (!replacement) {
        PcReplacement *grown = SDL_realloc(replacements, (replacement_count + 1) * sizeof(*grown));
        if (!grown)
            return false;
        replacements = grown;
        replacement = &replacements[replacement_count++];
    }
    *replacement = (PcReplacement){ archive.data, index, { source.data + offset, source.size - offset } };
    return true;
}

// Finds what a program plays at a key: the kind of note and where its ten bytes of parameters lie. A program is one
// instrument, a drum set with one for each key of a range, or up to eight with a range of keys each. The rows of
// both tables are twelve bytes: the kind, a byte unused, and the ten.
static bool FindInstrument(PcSoundResource file, unsigned program, int key, unsigned *type, size_t *param) {
    uint32_t entry;
    if (!Entry(file, program, &entry))
        return false;
    *type = entry & 255;
    size_t at = entry >> 8, row;
    if (*type == SND_INST_DRUM_SET) {
        if (!PcSound_Contains(file, at, 2) || key < file.data[at] || key > file.data[at + 1])
            return false;
        row = at + 2 + (size_t)(key - file.data[at]) * 12;
    } else if (*type == SND_INST_KEY_SPLIT) {
        if (!PcSound_Contains(file, at, 8))
            return false;
        unsigned region = 0;
        while (region < 8 && key > file.data[at + region])
            region++;
        if (region == 8)
            return false;
        row = at + 8 + region * 12;
    } else {
        *param = at;
        return true;
    }
    if (!PcSound_Contains(file, row, 12))
        return false;
    *type = file.data[row];
    *param = row + 2;
    return true;
}

BOOL SND_ReadInstData(const SNDBankData *header, int program, int key, SNDInstData *instrument) {
    PcSoundResource file = ((const PcBank *)header)->file;
    unsigned type;
    size_t at;
    if (program < 0 || key < 0 || key > 127 || !FindInstrument(file, (unsigned)program, key, &type, &at) ||
        type < SND_INST_PCM || type > SND_INST_NOISE || !PcSound_Contains(file, at, 10))
        return FALSE;
    const uint8_t *p = file.data + at;
    instrument->type = (u8)type;
    instrument->param =
        (SNDInstParam){ { PcSound_Read16(p), PcSound_Read16(p + 2) }, p[4], p[5], p[6], p[7], p[8], p[9] };
    return TRUE;
}

static BOOL StartWave(SNDExChannel *channel, const PcBank *bank, const SNDInstParam *param, s32 length) {
    if (param->wave[1] >= 4)
        return FALSE;
    PcSoundResource file = bank->waves[param->wave[1]];
    uint32_t offset;
    if (!Entry(file, param->wave[0], &offset))
        return FALSE;
    const PcReplacement *replacement = FindReplacement(file.data, param->wave[0]);
    if (replacement) {
        file = replacement->wave;
        offset = 0;
    }
    if (!PcSound_Contains(file, offset, 12))
        return FALSE;
    // The file's twelve bytes, read one field at a time: the structure this build has is a wider one, which would
    // take the length for the loop's start and the first samples for the length.
    const uint8_t *record = file.data + offset;
    SNDWaveParam shape = { .format = record[0],
                           .loopflag = record[1],
                           .rate = PcSound_Read16(record + 2),
                           .timer = PcSound_Read16(record + 4),
                           .loopstart = PcSound_Read16(record + 6),
                           .looplen = PcSound_Read32(record + 8) };
    size_t bytes = ((size_t)shape.loopstart + shape.looplen) * 4;
    if (!PcSound_Contains(file, offset + 12, bytes) || shape.format > 2 || (shape.format == 2 && bytes < 4))
        return FALSE;
    return SND_StartExChannelPcm(channel, &shape, record + 12, length);
}

BOOL SND_NoteOn(SNDExChannel *channel, int key, int velocity, s32 length, const SNDBankData *header,
                const SNDInstData *instrument) {
    const SNDInstParam *param = &instrument->param;
    int release = param->release;
    // Such a note has no end of its own
    if (release == 255) {
        length = -1;
        release = 0;
    }
    BOOL started = FALSE;
    if (instrument->type == SND_INST_PCM)
        started = StartWave(channel, (const PcBank *)header, param, length);
    else if (instrument->type == SND_INST_PSG)
        started = SND_StartExChannelPsg(channel, (SNDDuty)param->wave[0], length);
    else if (instrument->type == SND_INST_NOISE)
        started = SND_StartExChannelNoise(channel, length);
    if (!started)
        return FALSE;
    channel->key = (u8)key;
    channel->original_key = param->original_key;
    channel->velocity = (u8)velocity;
    channel->init_pan = (s8)(param->pan - 64);
    SND_SetExChannelAttack(channel, param->attack);
    SND_SetExChannelDecay(channel, param->decay);
    SND_SetExChannelSustain(channel, param->sustain);
    SND_SetExChannelRelease(channel, release);
    return TRUE;
}

void SND_SetChannelVolume7(int channel, int volume, SNDChannelDataShift shift) {
    static const unsigned divisors[] = { 1, 2, 4, 16 };
    voices[channel].gain = (float)SDL_clamp(volume, 0, 127) / (127 * divisors[(unsigned)shift & 3]);
}
void SND_SetChannelPan7(int channel, int pan) {
    voices[channel].pan = (float)SDL_clamp(pan, 0, 127) / 127;
}
void SND_SetChannelTimer7(int channel, int timer) {
    voices[channel].step = 16756991.0 / (SDL_max(timer, 16) * 48000.0);
}
void SND_StartChannel7(int channel) {
    voices[channel].active = voices[channel].samples && voices[channel].count;
}
void SND_StopChannel7(int channel, s32 flags) {
    (void)flags;
    voices[channel].active = false;
}
BOOL SND_IsChannelActive7(int channel) {
    return voices[channel].active;
}

// Frees what the channel's last note left and sets what the driver gives every new one
static PcVoice *NewVoice(int index, int volume, SNDChannelDataShift shift, int timer, int pan) {
    PcVoice *voice = &voices[index];
    SDL_free(voice->owned);
    SDL_zero(*voice);
    SND_SetChannelVolume7(index, volume, shift);
    SND_SetChannelTimer7(index, timer);
    SND_SetChannelPan7(index, pan);
    return voice;
}
// Memory of the voice's own for its samples; without it the voice stays silent
static bool Reserve(PcVoice *voice, size_t count) {
    voice->samples = voice->owned = SDL_malloc(count * sizeof(*voice->owned));
    voice->count = voice->owned ? count : 0;
    return voice->owned != NULL;
}
static void Decode(PcVoice *voice, size_t end) {
    PcAudio_DecodeWave(voice->source, voice->format, voice->decoded, end, voice->owned + voice->decoded, &voice->adpcm);
    voice->decoded = end;
}

void SND_SetupChannelPcm7(int index, const void *data, SNDWaveFormat format, SNDChannelLoop loop, int loopStart,
                          int loopLength, int volume, SNDChannelDataShift shift, int timer, int pan) {
    const uint8_t *bytes = data;
    size_t size = ((size_t)loopStart + loopLength) * 4;
    PcVoice *voice = NewVoice(index, volume, shift, timer, pan);
    if (!Reserve(voice, format == 0 ? size : format == 1 ? size / 2 : (size - 4) * 2))
        return;
    voice->source = bytes;
    voice->format = format;
    voice->loop = loop == SND_CHANNEL_LOOP_REPEAT;
    // The loop's start is in words; ADPCM has eight samples to the word and its header takes the first
    voice->loop_start = format == 0 ? loopStart * 4 : format == 1 ? loopStart * 2 : SDL_max(loopStart * 8 - 8, 0);
    voice->unit = 1.0f / 32768;
    if (format == 2)
        voice->adpcm = PcAudio_AdpcmStart(bytes);
    // The archive stays in memory for the session; a wave put in its place is the game's, which may free it while the
    // note still sounds
    for (size_t i = 0; i < replacement_count; i++)
        if (bytes >= replacements[i].wave.data && bytes < replacements[i].wave.data + replacements[i].wave.size)
            Decode(voice, voice->count);
}
void SND_SetupChannelPsg7(int index, SNDDuty duty, int volume, SNDChannelDataShift shift, int timer, int pan) {
    PcVoice *voice = NewVoice(index, volume, shift, timer, pan);
    if (!Reserve(voice, 8))
        return;
    voice->loop = true;
    for (unsigned i = 0; i < 8; i++)
        voice->owned[i] = i <= (unsigned)duty ? 1 : -1;
    voice->decoded = 8;
    voice->unit = 1;
}
void SND_SetupChannelNoise7(int index, int volume, SNDChannelDataShift shift, int timer, int pan) {
    // The generator always starts from the same state: one table serves every note
    static int16_t samples[32767];
    if (!samples[0]) {
        unsigned noise = 0x7fff;
        for (unsigned i = 0; i < SDL_arraysize(samples); i++) {
            samples[i] = noise & 1 ? -1 : 1;
            noise = (noise >> 1) | (((noise ^ (noise >> 1)) & 1) << 14);
        }
    }
    PcVoice *voice = NewVoice(index, volume, shift, timer, pan);
    voice->samples = samples;
    voice->count = voice->decoded = SDL_arraysize(samples);
    voice->unit = 1;
    voice->loop = true;
}

void PcSequence_Init(void) {
    SDL_zero(SNDi_Work);
    SDL_zero(shared);
    // -1 is what a sequence reads from a variable nothing has set
    for (unsigned p = 0; p < SND_PLAYER_NUM; p++)
        for (unsigned v = 0; v < SND_PLAYER_VARIABLE_NUM; v++)
            shared.player[p].variable[v] = -1;
    for (unsigned v = 0; v < SND_GLOBAL_VARIABLE_NUM; v++)
        shared.globalVariable[v] = -1;
    SND_SeqInit();
    SND_ExChannelInit();
    frames_to_step = 0;
    SDL_zero(playerPeaks);
}
void PcSequence_Shutdown(void) {
    PcSequence_ClearWaveReplacements();
    for (unsigned player = 0; player < SND_PLAYER_NUM; player++)
        PcSequence_Stop(player);
    for (unsigned i = 0; i < SND_CHANNEL_NUM; i++) {
        SDL_free(voices[i].owned);
        SDL_zero(voices[i]);
    }
}

bool PcSequence_Start(unsigned player, PcSoundResource sequence, PcSoundResource bank, const PcSoundResource waves[4],
                      unsigned volume, unsigned priority, unsigned channels) {
    if (player >= SND_PLAYER_NUM || !PcSound_Contains(sequence, 0, 28) || SDL_memcmp(sequence.data, "SSEQ", 4) ||
        !PcSound_Contains(bank, 0, 60) || SDL_memcmp(bank.data, "SBNK", 4))
        return false;
    size_t offset = PcSound_Read32(sequence.data + 24);
    if (offset >= sequence.size)
        return false;
    PcSequence_Stop(player);
    banks[player].file = bank;
    SDL_memcpy(banks[player].waves, waves, sizeof(banks[player].waves));
    SND_StartSeq7(player, sequence.data + offset, 0, &banks[player].header);
    if (channels)
        SND_SetTrackAllocatableChannel7(player, 0xffff, channels);
    SNDi_Work.player[player].volume = (u8)volume;
    SNDi_Work.player[player].prio = (u8)priority;
    return true;
}
void PcSequence_Stop(unsigned player) {
    if (player < SND_PLAYER_NUM)
        SND_StopSeq7(player);
}
void PcSequence_Pause(unsigned player, bool paused) {
    if (player < SND_PLAYER_NUM)
        SND_PauseSeq7(player, paused);
}
bool PcSequence_Active(unsigned player) {
    return player < SND_PLAYER_NUM && SNDi_Work.player[player].active_flag;
}
uint32_t PcSequence_Tick(unsigned player) {
    return player < SND_PLAYER_NUM ? shared.player[player].tickCounter : 0;
}
void PcSequence_Volume(unsigned player, unsigned volume) {
    if (player < SND_PLAYER_NUM)
        SNDi_Work.player[player].volume = (u8)SDL_min(volume, 127);
}
void PcSequence_ChannelMask(unsigned player, unsigned mask) {
    if (player >= SND_PLAYER_NUM)
        return;
    SND_SetTrackMute7(player, 0xffff, SND_SEQ_MUTE_OFF);
    SND_SetTrackMute7(player, mask ^ 0xffff, SND_SEQ_MUTE_NO_STOP);
}

// The player's tracks that the mask picks, and how many there are
static unsigned Tracks(unsigned player, unsigned mask, SNDTrack *tracks[SND_TRACK_NUM_PER_PLAYER]) {
    unsigned count = 0;
    for (unsigned i = 0; player < SND_PLAYER_NUM && i < SND_TRACK_NUM_PER_PLAYER; i++) {
        unsigned number = SNDi_Work.player[player].tracks[i];
        if ((mask & (1u << i)) && number != SND_INVALID_TRACK_INDEX)
            tracks[count++] = &SNDi_Work.track[number];
    }
    return count;
}
// A negative depth or speed leaves that one as it is
void PcSequence_Modulation(unsigned player, unsigned mask, int depth, int speed) {
    SNDTrack *tracks[SND_TRACK_NUM_PER_PLAYER];
    for (unsigned i = 0, count = Tracks(player, mask, tracks); i < count; i++) {
        if (depth >= 0)
            tracks[i]->mod.depth = (u8)SDL_min(depth, 127);
        if (speed >= 0)
            tracks[i]->mod.speed = (u8)SDL_min(speed, 127);
    }
}
void PcSequence_Params(unsigned player, int tempo, int pitch, int pan) {
    PcSequence_TrackParams(player, 0xffff, tempo, pitch, pan, -1);
}
// -1 leaves a value as it is (any negative one, for tempo and volume)
void PcSequence_TrackParams(unsigned player, unsigned mask, int tempo, int pitch, int pan, int volume) {
    if (player < SND_PLAYER_NUM && tempo >= 0)
        SNDi_Work.player[player].tempo_ratio = (u16)tempo;
    SNDTrack *tracks[SND_TRACK_NUM_PER_PLAYER];
    for (unsigned i = 0, count = Tracks(player, mask, tracks); i < count; i++) {
        if (volume >= 0)
            tracks[i]->extFader = SND_CalcDecibel(SDL_min(volume, 127));
        if (pitch != -1)
            tracks[i]->ext_pitch = (s16)pitch;
        if (pan != -1)
            tracks[i]->ext_pan = (s8)SDL_clamp(pan, -64, 63);
    }
}

// The player whose track started each sounding channel, or SND_PLAYER_NUM. A channel's callback data is its track
// until the note is released, and it goes on sounding after that, so the owner is kept until the channel stops.
static void FindOwners(void) {
    // Of a track that two players have, the later one counts
    uint8_t players[SND_TRACK_NUM];
    SDL_memset(players, SND_PLAYER_NUM, sizeof(players));
    for (unsigned player = 0; player < SND_PLAYER_NUM; player++)
        for (unsigned i = 0; SNDi_Work.player[player].active_flag && i < SND_TRACK_NUM_PER_PLAYER; i++)
            if (SNDi_Work.player[player].tracks[i] < SND_TRACK_NUM)
                players[SNDi_Work.player[player].tracks[i]] = (uint8_t)player;
    for (unsigned index = 0; index < SND_CHANNEL_NUM; index++) {
        if (!voices[index].active) {
            owners[index] = SND_PLAYER_NUM;
            continue;
        }
        const SNDTrack *track = SNDi_Work.channel[index].callback_data;
        if (track < SNDi_Work.track || track >= SNDi_Work.track + SND_TRACK_NUM)
            continue;
        const unsigned player = players[track - SNDi_Work.track];
        if (player != SND_PLAYER_NUM)
            owners[index] = player;
    }
}
void PcSequence_SetGain(unsigned player, float gain) {
    if (player <= SND_PLAYER_NUM)
        playerGains[player] = gain;
}
float PcSequence_TakePeak(unsigned player) {
    if (player > SND_PLAYER_NUM)
        return 0;
    float peak = playerPeaks[player];
    playerPeaks[player] = 0;
    return peak;
}
// Adds a channel's next frames to the mix. No sound driver call falls among them, so its volume, pan and pitch hold.
static void Mix(PcVoice *voice, float *stereo, size_t frames, unsigned owner) {
    const int16_t *samples = voice->samples;
    const double step = voice->step;
    const float gain = voice->gain * 0.25f * voice->unit, playerGain = playerGains[owner], pan = voice->pan;
    float peak = playerPeaks[owner];
    double position = voice->position;
    for (size_t frame = 0;;) {
        // The one limit to look at while mixing: the end is never before it
        const double decoded = (double)voice->decoded;
        for (; frame < frames && position < decoded; frame++) {
            const float value = samples[(size_t)position] * gain * playerGain, size = fabsf(value);
            peak = size > peak ? size : peak;
            stereo[frame * 2] += value * (1 - pan);
            stereo[frame * 2 + 1] += value * pan;
            position += step;
        }
        if (frame == frames)
            break;
        if (position < voice->count) {
            Decode(voice, SDL_min((size_t)position + 256, voice->count));
        } else if (voice->loop && voice->loop_start < voice->count) {
            // Taking off a whole number is exact, however often it is done
            do
                position -= (double)(voice->count - voice->loop_start);
            while (position >= voice->count);
        } else {
            voice->active = false;
            break;
        }
    }
    voice->position = position;
    playerPeaks[owner] = peak;
}
static void DriverStep(void) {
    SND_SeqMain(TRUE);
    SND_ExChannelMain(TRUE);
    SND_UpdateExChannel();
    FindOwners();
    frames_to_step += FRAMES_PER_STEP;
}
void PcSequence_Render(float *stereo, size_t frames) {
    SDL_memset(stereo, 0, frames * 2 * sizeof(*stereo));
    for (size_t frame = 0; frame < frames;) {
        if (frames_to_step <= 0)
            DriverStep();
        // As far as the driver's next step
        size_t run = SDL_min((size_t)ceil(frames_to_step), frames - frame);
        for (unsigned index = 0; index < SND_CHANNEL_NUM; index++)
            if (voices[index].active)
                Mix(&voices[index], stereo + frame * 2, run, owners[index]);
        frames_to_step -= (double)run;
        frame += run;
    }
    for (size_t i = 0; i < frames * 2; i++)
        stereo[i] = SDL_clamp(stereo[i], -1, 1);
}
