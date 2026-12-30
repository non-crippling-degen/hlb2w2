#include "audio.h"
#include "bgm.h"
#include "boot_internal.h"
#include "../lib/nnsys/src/snd/snd_internal.h"
#include "constants/sound.h"
#include "file_map.h"
#include "gfl/random.h"
#include "gfl/sound.h"
#include "gfl/std.h"
#include "microphone.h"
#include "nitro/math.h"
#include "nitro/os.h"
#include "sequence.h"
#include "settings.h"
#include "ui_input.h"
#include "ui_motion.h"
#include <SDL3/SDL.h>
#include <limits.h>

// The host side of the game's sound: the archive it is played from, the SDL streams it goes out on, and the GFL and
// NNS calls the game makes. Notes are sequence.c's; the background music's fades and stack are bgm.c's.
enum { SEQUENCE_PLAYERS = 16, EFFECT_PLAYERS = 5, CRY_CHANNELS = 16 };

static NNSSndArc archive;
static u8 *archive_data;
static size_t archive_size;
static void *sound_heap_memory;
static NNSSndHeapHandle sound_heap;
static MATHRandContext32 random_context;

// Every stream has a device of its own, whose gain holds the game's master volume and the host's
static SDL_AudioStream *sequence_output;
// The title's recorded music, decoded from the archive a chunk at a time as it is played. Positions and lengths are in
// samples of one channel.
enum { TITLE_CHUNK = 4096 };
static struct NNSSndStrmPlayer {
    SDL_AudioStream *output;
    const u8 *blocks;
    // The blocks before the last, and what each of them has for one channel
    u32 full_blocks, block_bytes, block_samples, last_bytes;
    u32 count, loop_start, rate, position;
    u32 fade_left, fade_length; // In ticks
    int format;
    unsigned channels;
    float volume;
    bool loop, playing;
} title;
// A cry is handed to SDL whole; what is kept is how long it will sound
struct NNSSndWaveOut {
    SDL_AudioStream *output;
    double ticks_left;
    bool allocated;
};
static struct NNSSndWaveOut cries[CRY_CHANNELS];

// The sequence on each player, and the handles the game is given for the players
static unsigned sequence_ids[SEQUENCE_PLAYERS];
static NNSSndSeqPlayer handle_players[SEQUENCE_PLAYERS];
static NNSSndHandle effect_handles[EFFECT_PLAYERS], bgm_handle;

static float sequence_peak, bgm_peak, effect_peak;
static bool trace_audio;
static unsigned trace_ticks;
static float master_volume = 1.0f;
static bool mono_output;

// The window out of focus with the setting to fall silent then
static bool muted;
// The game's master volume and the host's, and the host's own for the music (the sequences of the BGM's players and
// the streamed title music), for the sound effects and for the cries
static float HostGain(Uint8 part) {
    return muted ? 0 : master_volume * PcSettings_Get()->volume / 10.0f * part / 10.0f;
}
static void SetOutputGain(SDL_AudioStream *output, Uint8 part) {
    if (output)
        SDL_SetAudioDeviceGain(SDL_GetAudioStreamDevice(output), HostGain(part));
}
// The players of the BGM are 0, the second BGM's and the levels of the BGM stack; the rest play effects
static bool IsBgmPlayer(unsigned player) {
    return player == 0 || (player >= PC_BGM_SECOND_PLAYER && player < PC_BGM_PLAYERS);
}
static void ApplyGains(void) {
    const PcSettings *settings = PcSettings_Get();
    SetOutputGain(sequence_output, 10);
    for (unsigned i = 0; i <= PC_BGM_PLAYERS; i++)
        PcSequence_SetGain(i, (IsBgmPlayer(i) ? settings->musicVolume : settings->effectVolume) / 10.0f);
    SetOutputGain(title.output, settings->musicVolume);
    for (unsigned i = 0; i < CRY_CHANNELS; i++)
        SetOutputGain(cries[i].output, settings->cryVolume);
}
void PcAudio_SetMuted(bool mute) {
    if (muted != mute) {
        muted = mute;
        ApplyGains();
    }
}
void NNS_SndSetMasterVolume(int volume) {
    master_volume = SDL_clamp(volume, 0, 127) / 127.0f;
    ApplyGains();
}

// With no sound device to open (none fitted, or a driver named that is not there) the game is played without sound:
// SDL's own silent device takes the streams and consumes them in real time, so everything that waits for a sound to
// end still sees it end. A device that goes away while playing is SDL's to follow: its streams move to the new
// default, or go on being consumed with nothing heard.
static bool Silent(void) {
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "No sound device (%s): playing without sound", SDL_GetError());
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER, "dummy", SDL_HINT_OVERRIDE);
    return SDL_InitSubSystem(SDL_INIT_AUDIO);
}
static SDL_AudioStream *OpenOutput(SDL_AudioFormat format, int channels, int rate) {
    SDL_AudioSpec spec = { format, channels, rate };
    return SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, NULL, NULL);
}

// A file's row in the archive's allocation table: where it lies and how long it is, then eight bytes unused
static const u8 *FileRow(u32 id) {
    return archive_data + PcSound_Read32(archive_data + 32) + 12 + id * 16;
}
// Maps the archive and makes it the SDK's current one, with every file resident
static bool LoadArchive(const char *root) {
    char *path = NULL;
    if (SDL_asprintf(&path, "%s/swan_sound_data.sdat", root) < 0)
        return false;
    // Most of its 85 MB is never played in one sitting
    archive_data = PcFileMap_Open(path, &archive_size);
    SDL_free(path);
    if (!archive_data || archive_size < sizeof(archive.header) || SDL_memcmp(archive_data, "SDAT", 4) != 0)
        return SDL_SetError("Invalid sound archive");
    SDL_memcpy(&archive.header, archive_data, sizeof(archive.header));
    PcSoundResource file = { archive_data, archive_size };
    u32 info = PcSound_Read32(archive_data + 24), fat = PcSound_Read32(archive_data + 32);
    if (!PcSound_Contains(file, info, archive.header.infoSize) || archive.header.infoSize < sizeof(NNSSndArcInfo) ||
        !PcSound_Contains(file, fat, 12))
        return SDL_SetError("Invalid SDAT tables");
    u32 count = PcSound_Read32(archive_data + fat + 8);
    if (count > (archive_size - fat - 12) / 16)
        return SDL_SetError("Invalid SDAT file count");
    archive.fat = SDL_calloc(1, sizeof(*archive.fat) + count * sizeof(NNSSndArcFileInfo));
    if (!archive.fat)
        return false;
    archive.fat->count = count;
    for (u32 i = 0; i < count; i++) {
        NNSSndArcFileInfo *entry = &archive.fat->files[i];
        entry->offset = PcSound_Read32(FileRow(i));
        entry->size = PcSound_Read32(FileRow(i) + 4);
        if (!PcSound_Contains(file, entry->offset, entry->size))
            return SDL_SetError("Invalid SDAT file extent");
        entry->mem = archive_data + entry->offset;
    }
    archive.info = (NNSSndArcInfo *)(archive_data + info);
    FS_InitFile(&archive.file);
    if (!FS_OpenFile(&archive.file, "swan_sound_data.sdat"))
        return false;
    archive.file_open = TRUE;
    NNS_SndArcSetCurrent(&archive);
    return true;
}
static bool OpenSequenceOutput(void) {
    sequence_output = OpenOutput(SDL_AUDIO_F32, 2, 48000);
    if (!sequence_output && Silent())
        sequence_output = OpenOutput(SDL_AUDIO_F32, 2, 48000);
    ApplyGains();
    return sequence_output && SDL_ResumeAudioStreamDevice(sequence_output);
}

bool PcAudio_Init(const char *root) {
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO) && !Silent())
        return false;
    if (!LoadArchive(root) || !OpenSequenceOutput()) {
        PcAudio_Shutdown();
        return false;
    }
    PcSequence_Init();
    PcBgm_Reset();
    sequence_peak = bgm_peak = effect_peak = 0;
    trace_audio = SDL_getenv("POKEBW2_TRACE_AUDIO") != NULL;
    trace_ticks = 0;
    MATH_InitRand32(&random_context, 0);
    PokeVoice_Init(0, getResIDFunc, getWaveInfoFunc);
    return true;
}

static void FreeTitle(void) {
    if (title.output)
        SDL_DestroyAudioStream(title.output);
    SDL_zero(title);
}
static void StopTitle(void) {
    title.playing = false;
    if (title.output)
        SDL_ClearAudioStream(title.output);
}

void PcAudio_Shutdown(void) {
    PcMic_Shutdown();
    if (sequence_peak > 0)
        SDL_Log("Rendered sequence audio; peak %.6f (music %.6f, effects %.6f)", sequence_peak, bgm_peak, effect_peak);
    PcSequence_Shutdown();
    if (sequence_output)
        SDL_DestroyAudioStream(sequence_output);
    sequence_output = NULL;
    FreeTitle();
    for (unsigned i = 0; i < CRY_CHANNELS; i++)
        NNS_SndWaveOutFreeChannel(&cries[i]);
    if (sound_heap)
        NNS_SndHeapDestroy(sound_heap);
    sound_heap = NULL;
    SDL_free(sound_heap_memory);
    sound_heap_memory = NULL;
    NNS_SndArcSetCurrent(NULL);
    if (archive.file_open)
        FS_CloseFile(&archive.file);
    SDL_free(archive.fat);
    PcFileMap_Close(archive_data, archive_size);
    archive_data = NULL;
    archive_size = 0;
    SDL_zero(archive);
}

PcAdpcm PcAudio_AdpcmStart(const uint8_t *data) {
    return (PcAdpcm){ (s16)PcSound_Read16(data), SDL_min(data[2] & 127, 88) };
}
static void DecodeAdpcm(const uint8_t *nibbles, size_t from, size_t end, int16_t *out, PcAdpcm *state) {
    static const s16 steps[] = { 7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,
                                 23,    25,    28,    31,    34,    37,    41,    45,    50,    55,    60,    66,
                                 73,    80,    88,    97,    107,   118,   130,   143,   157,   173,   190,   209,
                                 230,   253,   279,   307,   337,   371,   408,   449,   494,   544,   598,   658,
                                 724,   796,   876,   963,   1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,
                                 2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,  5894,  6484,
                                 7132,  7845,  8630,  9493,  10442, 11487, 12635, 13899, 15289, 16818, 18500, 20350,
                                 22385, 24623, 27086, 29794, 32767 };
    static const s8 changes[] = { -1, -1, -1, -1, 2, 4, 6, 8 };
    int sample = state->sample, index = state->index;
    for (size_t i = from; i < end; i++) {
        const int nibble = nibbles[i / 2] >> ((i & 1) * 4), step = steps[index];
        // The low three bits are quarters of the step on top of an eighth, each rounded down by itself; the fourth is
        // the sign. Sound has no pattern a processor could guess these bits by, so none of them is a branch.
        const int delta = (step >> 3) + (step & -(nibble >> 2 & 1)) + (step >> 1 & -(nibble >> 1 & 1)) +
                          (step >> 2 & -(nibble & 1));
        sample = SDL_clamp(sample + (nibble & 8 ? -delta : delta), -32768, 32767);
        index = SDL_clamp(index + changes[nibble & 7], 0, 88);
        out[i - from] = (s16)sample;
    }
    *state = (PcAdpcm){ sample, index };
}
void PcAudio_DecodeWave(const uint8_t *data, int format, size_t from, size_t end, int16_t *out, PcAdpcm *state) {
    if (format == 2)
        DecodeAdpcm(data + 4, from, end, out, state);
    else if (format == 1)
        for (size_t i = from; i < end; i++)
            out[i - from] = (s16)PcSound_Read16(data + i * 2);
    else
        for (size_t i = from; i < end; i++)
            out[i - from] = (s16)((s8)data[i] * 256);
}

// Whether a block of so many bytes for each channel holds its samples
static bool HoldsSamples(int format, u32 bytes, u32 samples) {
    return (format == 0 ? samples : format == 1 ? (u64)samples * 2 : 4 + ((u64)samples + 1) / 2) <= bytes;
}
// Opens a STRM file at offset, in milliseconds. In its blocks each channel has a run of its own of the same length; the
// last block is shorter.
static bool LoadTitle(int number, u32 offset) {
    const NNSSndArcStrmInfo *info = NNS_SndArcGetStrmInfo(number);
    if (!info)
        return SDL_SetError("Missing sound stream %d", number);
    const u8 *data = NNS_SndArcGetFileAddress(info->fileId);
    const PcSoundResource file = { data, NNS_SndArcGetFileSize(info->fileId) };
    if (!PcSound_Contains(file, 0, 64) || SDL_memcmp(data, "STRM", 4) != 0)
        return SDL_SetError("Invalid STRM header");
    title.format = data[24];
    title.loop = data[25] != 0;
    title.channels = data[26];
    title.rate = PcSound_Read16(data + 28);
    title.loop_start = PcSound_Read32(data + 32);
    title.count = PcSound_Read32(data + 36);
    title.blocks = data + PcSound_Read32(data + 40);
    title.full_blocks = PcSound_Read32(data + 44) - 1;
    title.block_bytes = PcSound_Read32(data + 48);
    title.block_samples = PcSound_Read32(data + 52);
    title.last_bytes = PcSound_Read32(data + 56);
    const u32 last_samples = PcSound_Read32(data + 60);
    if (title.format > 2 || title.channels == 0 || title.channels > 2 || !title.rate || !title.count ||
        title.full_blocks == UINT32_MAX)
        return SDL_SetError("Unsupported STRM dimensions");
    if ((u64)title.full_blocks * title.block_samples + last_samples != title.count)
        return SDL_SetError("STRM sample count mismatch");
    if ((title.full_blocks && !HoldsSamples(title.format, title.block_bytes, title.block_samples)) ||
        !HoldsSamples(title.format, title.last_bytes, last_samples) ||
        !PcSound_Contains(file, PcSound_Read32(data + 40),
                          ((u64)title.full_blocks * title.block_bytes + title.last_bytes) * title.channels))
        return SDL_SetError("Invalid STRM block");
    title.position = (u64)offset * title.rate / 1000;
    if (title.position >= title.count || (title.loop && title.loop_start >= title.count))
        return SDL_SetError("Invalid STRM loop or start position");
    title.volume = info->volume / 127.0f;
    title.output = OpenOutput(SDL_AUDIO_S16, (int)title.channels, (int)title.rate);
    ApplyGains();
    return title.output && SDL_SetAudioStreamGain(title.output, title.volume);
}
// The next samples of each channel, at most TITLE_CHUNK and as many as the block still has; how many they are
static u32 ReadTitle(s16 parts[2][TITLE_CHUNK], u32 most) {
    const u32 before_last = title.full_blocks * title.block_samples;
    const u32 block = title.position < before_last ? title.position / title.block_samples : title.full_blocks;
    const bool last = block == title.full_blocks;
    const u32 first = block * title.block_samples, from = title.position - first;
    const u32 count = SDL_min(most, (last ? title.count : first + title.block_samples) - title.position);
    const u32 bytes = last ? title.last_bytes : title.block_bytes;
    const u8 *start = title.blocks + (size_t)block * title.block_bytes * title.channels;
    for (unsigned channel = 0; channel < title.channels; channel++) {
        const u8 *source = start + (size_t)channel * bytes;
        PcAdpcm state = { 0 };
        if (title.format == 2) {
            // A block is decoded from its beginning, again if the last chunk ended inside it
            state = PcAudio_AdpcmStart(source);
            for (u32 at = 0; at < from; at += TITLE_CHUNK)
                PcAudio_DecodeWave(source, 2, at, SDL_min(from, at + TITLE_CHUNK), parts[channel], &state);
        }
        PcAudio_DecodeWave(source, title.format, from, from + count, parts[channel], &state);
    }
    return count;
}

// Music and sound effects are measured apart, so that working effects cannot hide silent music.
// POKEBW2_TRACE_AUDIO=1 logs both once a second with the state of the BGM's player; player 16 there stands for
// channels no player owns.
static void TracePeaks(void) {
    // One more than the players: the last is for channels no player owns.
    static float seconds[PC_BGM_PLAYERS + 1];
    for (unsigned i = 0; i <= PC_BGM_PLAYERS; i++) {
        float peak = PcSequence_TakePeak(i);
        seconds[i] = SDL_max(seconds[i], peak);
        if (IsBgmPlayer(i))
            bgm_peak = SDL_max(bgm_peak, peak);
        else if (i < PC_BGM_PLAYERS)
            effect_peak = SDL_max(effect_peak, peak);
    }
    if (!trace_audio || ++trace_ticks < 60)
        return;
    char heard[160] = "";
    size_t length = 0;
    for (unsigned i = 0; i <= PC_BGM_PLAYERS && length < sizeof(heard) - 16; i++)
        if (seconds[i] > 0)
            length += (size_t)SDL_snprintf(heard + length, sizeof(heard) - length, " %u:%.3f", i, seconds[i]);
    unsigned player = PcBgm_Player();
    SDL_Log("Audio: BGM %u on player %u (level %u)%s%s%s; peaks by player:%s", (unsigned)PcBgm_Id(), player,
            PcBgm_Depth(), PcSequence_Active(player) ? "" : ", stopped", PcBgm_Paused(player) ? ", paused" : "",
            PcBgm_IsFading() ? ", fading" : "", *heard ? heard : " none");
    if (PcBgm_Id() && PcSequence_Active(player) && !PcBgm_Paused(player) && !PcBgm_IsFading() && seconds[player] == 0)
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Audio: BGM %u is playing but silent", (unsigned)PcBgm_Id());
    trace_ticks = 0;
    SDL_zero(seconds);
}

static unsigned game_speed = 1;
// The sequence queue is refilled to the target when it falls under the low mark, in frames at 48 kHz: 50 and 100 ms
enum { SEQUENCE_QUEUE_LOW = 2400, SEQUENCE_QUEUE_TARGET = 4800, SEQUENCE_BLOCK = 800 };

void PcAudio_SetSpeed(unsigned speed) {
    game_speed = speed;
}

// At most SEQUENCE_BLOCK frames
static void QueueBlock(unsigned frames) {
    // Without its sign a number's bits are in the order of its size, and the largest of whole numbers is found several
    // at a time
    Sint32 loudest = 0, bits;
    float samples[SEQUENCE_BLOCK * 2];
    PcSequence_Render(samples, frames);
    if (mono_output)
        for (unsigned i = 0; i < frames; i++)
            samples[i * 2] = samples[i * 2 + 1] = (samples[i * 2] + samples[i * 2 + 1]) * 0.5f;
    for (unsigned i = 0; i < frames * 2; i++) {
        SDL_memcpy(&bits, &samples[i], sizeof(bits));
        loudest = SDL_max(loudest, bits & SDL_MAX_SINT32);
    }
    float peak;
    SDL_memcpy(&peak, &loudest, sizeof(peak));
    sequence_peak = SDL_max(sequence_peak, peak);
    // Bounded fast-forward tests still advance the sequence clock without building an unlimited audio queue.
    if (SDL_GetAudioStreamQueued(sequence_output) < 48000 * 2 * (int)sizeof(float) / 4 &&
        !SDL_PutAudioStreamData(sequence_output, samples, (int)(frames * 2 * sizeof(float))))
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Sequence output: %s", SDL_GetError());
}
static void FeedSequences(void) {
    PcBgm_Update();
    // A fast-forwarded tick is a shorter stretch of real time, so the music keeps its tempo.
    unsigned pending = SEQUENCE_BLOCK / game_speed;
    // Each tick queues what the device plays in a tick, so the queue only ever holds what it happened to start
    // with. A slow frame, ticks the clock gave up on or a device that runs a little fast uses that up, and from
    // then on every read of the device comes up short, which crackles until something refills it. Refill it.
    int queued = SDL_GetAudioStreamQueued(sequence_output) / (int)(2 * sizeof(float));
    if (queued < SEQUENCE_QUEUE_LOW)
        pending += (unsigned)(SEQUENCE_QUEUE_TARGET - queued);
    while (pending) {
        unsigned frames = SDL_min(pending, (unsigned)SEQUENCE_BLOCK);
        pending -= frames;
        QueueBlock(frames);
    }
    TracePeaks();
}
// One tick of the title music: its fade, and more of it for the stream
static void FeedTitle(void) {
    if (!title.playing)
        return;
    if (title.fade_left) {
        title.fade_left--;
        SDL_SetAudioStreamGain(title.output, title.volume * title.fade_left / title.fade_length);
        if (!title.fade_left) {
            StopTitle();
            return;
        }
    }
    // Topped up while under a chunk is left: a frame that runs long must not find it empty.
    if (SDL_GetAudioStreamQueued(title.output) >= TITLE_CHUNK * (int)(title.channels * sizeof(s16)))
        return;
    if (title.position == title.count) {
        if (!title.loop) {
            if (SDL_GetAudioStreamQueued(title.output) == 0 && SDL_GetAudioStreamAvailable(title.output) == 0)
                title.playing = false;
            return;
        }
        title.position = title.loop_start;
    }
    for (u32 left = SDL_min((u32)TITLE_CHUNK, title.count - title.position), samples; left; left -= samples) {
        s16 parts[2][TITLE_CHUNK], both[TITLE_CHUNK * 2];
        samples = ReadTitle(parts, left);
        const s16 *source = parts[0];
        if (title.channels == 2) {
            for (u32 i = 0; i < samples; i++) {
                const s16 one = parts[0][i], other = parts[1][i];
                both[i * 2] = mono_output ? (one + other) / 2 : one;
                both[i * 2 + 1] = mono_output ? (one + other) / 2 : other;
            }
            source = both;
        }
        if (!SDL_PutAudioStreamData(title.output, source, samples * title.channels * sizeof(s16))) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Stream playback: %s", SDL_GetError());
            title.playing = false;
            return;
        }
        title.position += samples;
    }
    if (title.position == title.count)
        SDL_FlushAudioStream(title.output);
}

void PcAudio_Update(void) {
    static int appliedVolume = -1;
    const PcSettings *settings = PcSettings_Get();
    int volumes = settings->volume | settings->musicVolume << 4 | settings->effectVolume << 8 |
                  settings->cryVolume << 12;
    if (appliedVolume != volumes) {
        appliedVolume = volumes;
        ApplyGains();
    }
    if (settings->gameValid)
        mono_output = settings->sound != 0;
    PcMic_Update();
    if (sequence_output)
        FeedSequences();
    for (unsigned i = 0; i < CRY_CHANNELS; i++)
        if (cries[i].ticks_left > 0)
            cries[i].ticks_left--;
    PokeVoice_Update();
    FeedTitle();
}
void GFL_SndUpdate(void) {
    PcAudio_Update();
}

// The game's sound heap and the archive. PcAudio_Init makes every file resident, so loading is only checking.
NNSSndHeapHandle GFL_SndGetHeap(void) {
    enum { HEAP_SIZE = 0x140000 };
    if (!sound_heap) {
        sound_heap_memory = SDL_malloc(HEAP_SIZE);
        if (sound_heap_memory)
            sound_heap = NNS_SndHeapCreate(sound_heap_memory, HEAP_SIZE);
        if (!sound_heap)
            GFL_DebugAssertFailEx(__FILE__, __LINE__, "Creating native sound heap");
    }
    return sound_heap;
}
// The file a group's item stands for, by the item's type, or -1
static s64 GroupFile(const NNSSndArcGroupItem *item) {
    switch (item->type) {
    case 0: {
        const NNSSndArcSeqInfo *info = NNS_SndArcGetSeqInfo(item->index);
        return info ? (s64)info->fileId : -1;
    }
    case 1: {
        const NNSSndArcBankInfo *info = NNS_SndArcGetBankInfo(item->index);
        return info ? (s64)info->fileId : -1;
    }
    case 2: {
        const NNSSndArcWaveArcInfo *info = NNS_SndArcGetWaveArcInfo(item->index);
        return info ? (s64)info->fileId : -1;
    }
    case 3: {
        const NNSSndArcSeqArcInfo *info = NNS_SndArcGetSeqArcInfo(item->index);
        return info ? (s64)info->fileId : -1;
    }
    default:
        return -1;
    }
}
BOOL NNS_SndArcLoadGroup(int groupNo, NNSSndHeapHandle heap) {
    (void)heap;
    const NNSSndArcGroupInfo *group = NNS_SndArcGetGroupInfo(groupNo);
    if (!group)
        return FALSE;
    for (u32 i = 0; i < group->count; i++) {
        s64 file = GroupFile(&group->item[i]);
        if (file < 0 || !NNS_SndArcGetFileAddress((u32)file))
            return FALSE;
    }
    return TRUE;
}
BOOL GFL_SndIsLoadThreadRunning(void) {
    return FALSE;
}
BOOL GFL_IRQCartDataTransferIsEnabled(void) {
    // Native archive reads complete synchronously, without cartridge DMA interrupts.
    return FALSE;
}
void GFL_SndSetSeqVerifyCallback(BOOL (*callback)(u32 seq)) {
    // Nor is there a load thread for playback to be gated on
    (void)callback;
}

// The musical plays a sequence and a bank of its own in the place of the archive's, and puts them back
static void SetFile(u32 id, void *data, u32 size) {
    NNS_SndArcSetFileAddress(id, data);
    archive.fat->files[id].size = size;
}
static void RestoreFile(u32 id) {
    SetFile(id, archive_data + NNS_SndArcGetFileOffset(id), PcSound_Read32(FileRow(id) + 4));
}
BOOL GFL_SndBGMSetLoadedData(void *seqData, void *bankData, u32 seq) {
    const NNSSndArcSeqInfo *info = NNS_SndArcGetSeqInfo(seq);
    const NNSSndArcBankInfo *bank = info ? NNS_SndArcGetBankInfo(info->param.bankNo) : NULL;
    if (!bank || !seqData || !bankData)
        return FALSE;
    SetFile(info->fileId, seqData, PcSound_Read32((u8 *)seqData + 8));
    SetFile(bank->fileId, bankData, PcSound_Read32((u8 *)bankData + 8));
    PcBgm_SetId(seq);
    return TRUE;
}
void GFL_SndBGMClearLoadedData(void) {
    RestoreFile(NNS_SndArcGetBankInfo(0x3f2)->fileId);
    RestoreFile(NNS_SndArcGetSeqInfo(SEQ_BGM_SHINKA)->fileId);
    PcSequence_ClearWaveReplacements();
}
static PcSoundResource SoundFile(u32 id) {
    return (PcSoundResource){ NNS_SndArcGetFileAddress(id), NNS_SndArcGetFileSize(id) };
}
BOOL GFL_SndReplaceWave(u16 waveArc, u16 index, const SNDWaveArc *source, u16 sourceIndex) {
    const NNSSndArcWaveArcInfo *info = NNS_SndArcGetWaveArcInfo(waveArc);
    if (!info || !source)
        return FALSE;
    PcSoundResource resource = { (const u8 *)source, PcSound_Read32((const u8 *)source + 8) };
    return PcSequence_ReplaceWave(SoundFile(info->fileId), index, resource, sourceIndex);
}

// A sequence on the player given, or on its own if that is -1
static void StartSequence(u32 number, int player) {
    const NNSSndArcSeqInfo *seq = NNS_SndArcGetSeqInfo(number);
    const NNSSndArcBankInfo *bank = seq ? NNS_SndArcGetBankInfo(seq->param.bankNo) : NULL;
    // The console's player refuses a sequence the archive does not have and the game goes on; sequence 0, which
    // is none, is asked for in passing by some of the game's effects.
    if (!seq || !bank) {
        if (number)
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Sequence %u is not in the sound archive", number);
        return;
    }
    if (player < 0)
        player = seq->param.playerNo;
    PcSoundResource waves[4] = { { 0 } };
    for (unsigned i = 0; i < 4; i++) {
        if (bank->waveArcNo[i] == NNS_SND_ARC_INVALID_WAVEARC_NO)
            continue;
        const NNSSndArcWaveArcInfo *wave = NNS_SndArcGetWaveArcInfo(bank->waveArcNo[i]);
        if (wave)
            waves[i] = SoundFile(wave->fileId);
    }
    // As NNS_SndArcPlayerStartSeq does: the channels the player it runs on may take, and the priority its notes take
    // them with, which is what lets a sound effect take a channel from the music.
    // Every level of the BGM stack is the console's player 0.
    const NNSSndArcPlayerInfo *owner = NNS_SndArcGetPlayerInfo(player >= PC_BGM_STACK_PLAYER ? 0 : player);
    if (!PcSequence_Start(player, SoundFile(seq->fileId), SoundFile(bank->fileId), waves, seq->param.volume,
                          seq->param.channelPrio, owner ? owner->allocChBitFlag : 0))
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Starting sequence %u on player %d", number, player);
    PcBgm_SetVolume(player, seq->param.volume);
    sequence_ids[player] = number;
    SDL_Log("Playing original SSEQ %u on player %d at tick %llu", number, player, (unsigned long long)PcBoot_Ticks());
}

// Sound effects. The game's effect player p is sequence player p + 1.
static bool IsEffectPlayer(s32 player) {
    return player >= 0 && player < EFFECT_PLAYERS;
}
static void CheckEffectPlayer(s32 player) {
    if (!IsEffectPlayer(player))
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Invalid sound-effect player %d", player);
}
void GFL_SndSEPlay(u32 se) {
    if (se == SEQ_SE_SELECT1 && PcUiWalk_UnderWay())
        return;
    PcUi_SoundHeard();
    StartSequence(se, -1);
}
void GFL_SndSEPlayEx(u32 se, u32 volume) {
    GFL_SndSEPlay(se);
    const NNSSndArcSeqInfo *info = NNS_SndArcGetSeqInfo(se);
    PcBgm_SetVolume(info->param.playerNo, volume);
}
void GFL_SEPlayKeepVol(u32 se, s32 player) {
    CheckEffectPlayer(player);
    unsigned volume = PcBgm_Volume(player + 1);
    PcUi_SoundHeard();
    StartSequence(se, player + 1);
    PcBgm_SetVolume(player + 1, volume);
}
BOOL GFL_SndIsPlaying(u32 seq) {
    for (unsigned i = 0; i < SEQUENCE_PLAYERS; i++)
        if (sequence_ids[i] == seq && PcSequence_Active(i))
            return TRUE;
    return FALSE;
}
s32 GFL_SndSeqGetPlayerIndex(u32 sequence) {
    if (sequence < SEQ_SE_DUMMY || sequence >= SEQ_SE_END)
        return 1;
    const NNSSndArcSeqInfo *info = NNS_SndArcGetSeqInfo(sequence);
    return info ? (s32)info->param.playerNo - 1 : -1;
}
void GFL_SndPlayerSetVolume(s32 player, u32 volume) {
    if (IsEffectPlayer(player))
        PcBgm_SetVolume(player + 1, volume);
}
void GFL_SndPlayerSetParams(s32 player, s32 tempo, s32 pitch, s32 pan) {
    if (IsEffectPlayer(player))
        PcSequence_Params(player + 1, tempo, pitch, pan);
}
void GFL_SndPlayerStop(s32 player) {
    if (IsEffectPlayer(player))
        PcSequence_Stop(player + 1);
}
void GFL_SndStop(void) {
    for (s32 player = 0; player < EFFECT_PLAYERS; player++)
        GFL_SndPlayerStop(player);
}
BOOL GFL_SndPlayerIsActive(s32 player) {
    return IsEffectPlayer(player) && PcSequence_Active(player + 1);
}
BOOL GFL_SndPlayerIsActiveAny(void) {
    for (s32 player = 0; player < EFFECT_PLAYERS; player++)
        if (GFL_SndPlayerIsActive(player))
            return TRUE;
    return FALSE;
}

// Players by handle, as the SDK has them
static NNSSndHandle *Handle(NNSSndHandle *handle, unsigned player) {
    handle_players[player].playerNo = player;
    handle->player = &handle_players[player];
    return handle;
}
NNSSndHandle *GFL_SndPlayerGetHandle(s32 player) {
    CheckEffectPlayer(player);
    return Handle(&effect_handles[player], player + 1);
}
NNSSndHandle *GFL_SndBGMGetHandle(void) {
    return Handle(&bgm_handle, PcBgm_Player());
}
void NNS_SndPlayerSetPlayerVolume(int playerNo, int volume) {
    if (playerNo >= 0 && playerNo < SEQUENCE_PLAYERS)
        PcBgm_SetVolume(playerNo, SDL_clamp(volume, 0, 127));
}
void NNS_SndPlayerSetVolume(NNSSndHandle *handle, int volume) {
    if (handle && handle->player)
        NNS_SndPlayerSetPlayerVolume(handle->player->playerNo, volume);
}
void NNS_SndPlayerSetTrackPitch(NNSSndHandle *handle, u16 trackBitMask, int pitch) {
    if (handle && handle->player)
        PcSequence_TrackParams(handle->player->playerNo, trackBitMask, -1, pitch, -1, -1);
}
void NNS_SndPlayerSetTrackModDepth(NNSSndHandle *handle, u16 trackBitMask, int value) {
    if (handle && handle->player)
        PcSequence_Modulation(handle->player->playerNo, trackBitMask, value, -1);
}
void NNS_SndPlayerSetTrackModSpeed(NNSSndHandle *handle, u16 trackBitMask, int value) {
    if (handle && handle->player)
        PcSequence_Modulation(handle->player->playerNo, trackBitMask, -1, value);
}
void GFL_SndPlayerSetVolumeEx(u32 volume, u32 playerMask) {
    for (unsigned i = 0; i < SEQUENCE_PLAYERS; i++)
        if (playerMask & (1u << i))
            NNS_SndPlayerSetPlayerVolume(i, volume);
}
// As the game's own (src/system/snd_sys.c): "on" is the sound on, at full volume; off is volume 0
void GFL_SndPlayerSetMuteStateEx(BOOL on, u32 playerMask) {
    GFL_SndPlayerSetVolumeEx(on ? 127 : 0, playerMask);
}

// The background music, whose control is bgm.c's
void PcBgm_StartSequence(uint32_t sequence, unsigned player) {
    StartSequence(sequence, (int)player);
}
void GFL_SndBGMPlay(u32 bgm, u32 channelMask) {
    PcBgm_Play(bgm, channelMask);
}
void GFL_SndBGMStop(u32 bgm) {
    PcBgm_PlaySecond(bgm);
}
void GFL_SndBGMStartSeq(u16 seq) {
    PcBgm_StartCurrent(seq);
}
void GFL_SndBGMStopImmediate(void) {
    PcBgm_StopImmediate();
}
void GFL_SndBGMStopSeq(void) {
    PcBgm_StopImmediate();
}
void GFL_SndBGMRequestChange(u32 bgm, u16 channelMask, s32 fadeOutFrames, s32 fadeInFrames) {
    PcBgm_RequestChange(bgm, channelMask, fadeOutFrames, fadeInFrames);
}
void GFL_SndBGMFadeOut(u16 frames) {
    PcBgm_FadeOut(frames);
}
void GFL_SndBGMFadeIn(u16 frames) {
    PcBgm_FadeIn(frames);
}
void GFL_SndBGMSetPaused(BOOL paused) {
    PcBgm_SetPaused(paused);
}
void GFL_SndBGMPush(void) {
    // A full stack refuses the push, as the console's does
    PcBgm_Push();
}
void GFL_SndBGMPop(void) {
    PcBgm_Pop();
}
BOOL GFL_SndBGMIsPlaying(void) {
    return PcBgm_IsPlaying();
}
BOOL GFL_SndBGMIsFading(void) {
    return PcBgm_IsFading();
}
u32 GFL_SndBGMGetID(void) {
    return PcBgm_Id();
}
u32 GFL_SndBGMGetTick(void) {
    return PcSequence_Tick(PcBgm_Player());
}
void GFL_SndBGMSetVolume(u16 trackMask, s32 volume) {
    PcSequence_TrackParams(PcBgm_Player(), trackMask, -1, -1, -1, volume);
}
void GFL_SndBGMSetParams(u16 trackMask, s32 tempoRatio, s32 pitch, s32 pan) {
    PcSequence_TrackParams(PcBgm_Player(), trackMask, tempoRatio, pitch, pan, -1);
}
BOOL GFL_SndBGMLoadStep(u32 seq, u32 *step, BOOL start) {
    // Files are resident; retain the original start/poll protocol for field transitions.
    if (start) {
        PcBgm_StopImmediate();
        *step = 0;
        return FALSE;
    }
    PcBgm_Play(seq, 0xffff);
    *step = 3;
    return TRUE;
}
u32 GFL_SndBGMStack_Preload(const u32 *seqs, u32 count) {
    for (u32 i = 0; i < count; i++)
        if (!NNS_SndArcGetSeqInfo(seqs[i]))
            GFL_DebugAssertFailEx(__FILE__, __LINE__, "Missing sequence %u", seqs[i]);
    return 0;
}
void GFL_SndBGMStack_Unload(u32 handle) {
    (void)handle;
}

void GFL_SndSetStereo(BOOL stereo) {
    mono_output = stereo != TRUE;
}
void GFL_SndDestroyHeap(void) {
    // The archive remains resident, but no voices may keep references across the game's sound reset.
    for (unsigned i = 0; i < SEQUENCE_PLAYERS; i++)
        PcSequence_Stop(i);
    for (unsigned i = 0; i < CRY_CHANNELS; i++)
        NNS_SndWaveOutStop(&cries[i]);
    StopTitle();
    PcBgm_Reset();
    if (sound_heap)
        NNS_SndHeapClear(sound_heap);
}
void GFL_SndInit(void) {
    GFL_SndDestroyHeap();
    PcSequence_Init();
    SDL_zero(sequence_ids);
    SDL_zero(effect_handles);
    SDL_zero(bgm_handle);
    PcBgm_Reset();
    NNS_SndSetMasterVolume(127);
}

u32 GFL_RandomLC(u32 max) {
    return MATH_Rand32(&random_context, max);
}
// Scales the next number even when max is 0, where GFL_RandomLC gives it whole
u32 GFL_RandomLCAlt(u32 max) {
    return (u32)(((u64)MATH_Rand32(&random_context, 0) * max) >> 32);
}
void OS_Sleep(u32 milliseconds) {
    SDL_Delay(milliseconds);
}

// The stream player: the title's music only, on the SDK's player 0
void NNS_SndArcStrmInit(u32 priority, NNSSndHeapHandle heap) {
    (void)priority;
    (void)heap;
}
BOOL NNS_SndArcStrmAllocChannel(int player) {
    return player == 0;
}
void NNS_SndArcStrmFreeChannel(int player) {
    if (player == 0)
        FreeTitle();
}
void NNS_SndStrmHandleInit(NNSSndStrmHandle *handle) {
    handle->player = NULL;
}
void NNS_SndStrmHandleRelease(NNSSndStrmHandle *handle) {
    handle->player = NULL;
}
BOOL NNS_SndArcStrmStart(NNSSndStrmHandle *handle, int number, u32 offset) {
    FreeTitle();
    handle->player = NULL;
    if (!LoadTitle(number, offset)) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Starting title audio: %s", SDL_GetError());
        FreeTitle();
        return FALSE;
    }
    handle->player = &title;
    NNS_SndArcStrmStartPrepared(handle);
    SDL_Log("Playing original STRM %d: %u Hz, %u channels", number, title.rate, title.channels);
    return TRUE;
}
void NNS_SndArcStrmStartPrepared(NNSSndStrmHandle *handle) {
    if (handle->player && title.output) {
        title.playing = true;
        SDL_ResumeAudioStreamDevice(title.output);
        PcAudio_Update();
    }
}
void NNS_SndArcStrmStop(NNSSndStrmHandle *handle, int frames) {
    if (!handle->player)
        return;
    title.fade_length = title.fade_left = frames > 0 ? (u32)frames : 0;
    if (frames <= 0)
        StopTitle();
}
u32 NNS_SndArcStrmGetCurrentPlayingPos(NNSSndStrmHandle *handle) {
    return handle->player && title.playing ? 1 + (u64)title.position * 1000 / title.rate : 0;
}

// Cries
NNSSndWaveOutHandle NNS_SndWaveOutAllocChannel(int channel) {
    if (channel < 0 || channel >= CRY_CHANNELS || cries[channel].allocated)
        return NULL;
    cries[channel].allocated = true;
    return &cries[channel];
}
void NNS_SndWaveOutFreeChannel(NNSSndWaveOutHandle handle) {
    if (!handle)
        return;
    if (handle->output)
        SDL_DestroyAudioStream(handle->output);
    SDL_zero(*handle);
}
// A mono wave panned into stereo, the caller's to free
static float *PanWave(const void *data, NNSSndWaveFormat format, int samples, int pan) {
    float *stereo = SDL_malloc((size_t)samples * 2 * sizeof(float));
    if (!stereo)
        return NULL;
    float right = mono_output ? 0.5f : SDL_clamp(pan, 0, 127) / 127.0f;
    for (int i = 0; i < samples; i++) {
        float sample =
            format == NNS_SND_WAVE_FORMAT_PCM8 ? ((const s8 *)data)[i] / 128.0f : ((const s16 *)data)[i] / 32768.0f;
        stereo[i * 2] = sample * (1 - right);
        stereo[i * 2 + 1] = sample * right;
    }
    return stereo;
}
// speed is a ratio in 32768ths. A loop is refused: no cry has one.
BOOL NNS_SndWaveOutStart(NNSSndWaveOutHandle handle, NNSSndWaveFormat format, const void *data, BOOL loop,
                         int loop_start, int samples, int rate, int volume, int speed, int pan) {
    (void)loop_start;
    if (!handle || !data || samples <= 0 || samples > INT_MAX / 8 || rate <= 0 || speed <= 0 || loop)
        return FALSE;
    if (format != NNS_SND_WAVE_FORMAT_PCM8 && format != NNS_SND_WAVE_FORMAT_PCM16)
        return FALSE;
    float *stereo = PanWave(data, format, samples, pan);
    if (!stereo)
        return FALSE;
    if (handle->output)
        SDL_DestroyAudioStream(handle->output);
    handle->output = OpenOutput(SDL_AUDIO_F32, 2, rate);
    SetOutputGain(handle->output, PcSettings_Get()->cryVolume);
    bool result = handle->output && SDL_SetAudioStreamGain(handle->output, volume / 127.0f) &&
                  SDL_SetAudioStreamFrequencyRatio(handle->output, speed / 32768.0f) &&
                  SDL_PutAudioStreamData(handle->output, stereo, samples * 2 * sizeof(float)) &&
                  SDL_FlushAudioStream(handle->output) && SDL_ResumeAudioStreamDevice(handle->output);
    SDL_free(stereo);
    handle->ticks_left = result ? (double)samples * 60 * 32768 / rate / speed : 0;
    return result;
}
BOOL NNS_SndWaveOutIsPlaying(NNSSndWaveOutHandle handle) {
    return handle && handle->ticks_left > 0;
}
void NNS_SndWaveOutStop(NNSSndWaveOutHandle handle) {
    if (handle && handle->output) {
        SDL_ClearAudioStream(handle->output);
        handle->ticks_left = 0;
    }
}
void NNS_SndWaveOutWaitForChannelStop(NNSSndWaveOutHandle handle) {
    NNS_SndWaveOutStop(handle);
}
void NNS_SndWaveOutSetVolume(NNSSndWaveOutHandle handle, int volume) {
    if (handle && handle->output)
        SDL_SetAudioStreamGain(handle->output, SDL_clamp(volume, 0, 127) / 127.0f);
}
void NNS_SndWaveOutSetSpeed(NNSSndWaveOutHandle handle, int speed) {
    if (handle && handle->output)
        SDL_SetAudioStreamFrequencyRatio(handle->output, speed / 32768.0f);
}
