#ifndef POKEBW2_PC_SEQUENCE_H
#define POKEBW2_PC_SEQUENCE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
typedef struct {
    const uint8_t *data;
    size_t size;
} PcSoundResource;
// The sound archive's files are little-endian and unaligned: read by the byte, inside what was given
static inline uint16_t PcSound_Read16(const uint8_t *bytes) {
    return (uint16_t)(bytes[0] | bytes[1] << 8);
}
static inline uint32_t PcSound_Read32(const uint8_t *bytes) {
    return PcSound_Read16(bytes) | (uint32_t)PcSound_Read16(bytes + 2) << 16;
}
static inline bool PcSound_Contains(PcSoundResource resource, size_t offset, size_t size) {
    return resource.data && offset <= resource.size && size <= resource.size - offset;
}
void PcSequence_Init(void);
void PcSequence_Shutdown(void);
// priority is the priority of the sequence's channels; channels the ones it may take, or 0 for any.
bool PcSequence_Start(unsigned player, PcSoundResource sequence, PcSoundResource bank, const PcSoundResource waves[4],
                      unsigned volume, unsigned priority, unsigned channels);
void PcSequence_Stop(unsigned player);
void PcSequence_Pause(unsigned player, bool paused);
bool PcSequence_Active(unsigned player);
uint32_t PcSequence_Tick(unsigned player);
void PcSequence_Volume(unsigned player, unsigned volume);
void PcSequence_Params(unsigned player, int tempo, int pitch, int pan);
void PcSequence_TrackParams(unsigned player, unsigned mask, int tempo, int pitch, int pan, int volume);
void PcSequence_ChannelMask(unsigned player, unsigned mask);
void PcSequence_Modulation(unsigned player, unsigned mask, int depth, int speed);
bool PcSequence_ReplaceWave(PcSoundResource archive, unsigned index, PcSoundResource source, unsigned source_index);
void PcSequence_ClearWaveReplacements(void);
void PcSequence_Render(float *stereo, size_t frames);
// The loudest sample the player has put out since this was last called for it. One past the last player stands for
// the channels no player owns.
float PcSequence_TakePeak(unsigned player);
// The host's volume for a player, 0 to 1, on top of the game's own.
void PcSequence_SetGain(unsigned player, float gain);
#endif
