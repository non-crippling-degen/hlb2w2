#ifndef POKEBW2_PC_AUDIO_H
#define POKEBW2_PC_AUDIO_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
// Where the decoding of an IMA ADPCM wave has got to: its last sample and its place in the table of steps
typedef struct {
    int sample, index;
} PcAdpcm;
// The state that the four bytes of header give, with which such a wave's data opens
PcAdpcm PcAudio_AdpcmStart(const uint8_t *data);
// Samples from up to end of a wave's data into out, whose first is sample from. Format 0 is 8-bit, 1 is 16-bit and 2 is
// ADPCM, which has to be decoded in order: only there is the state read and moved on.
void PcAudio_DecodeWave(const uint8_t *data, int format, size_t from, size_t end, int16_t *out, PcAdpcm *state);
bool PcAudio_Init(const char *root);
void PcAudio_Update(void);
// How many game ticks run for each sixtieth of a second: 1, or more while fast-forwarding.
void PcAudio_SetSpeed(unsigned speed);
// Silence while the window is out of focus, for the setting that asks for it.
void PcAudio_SetMuted(bool muted);
void PcAudio_Shutdown(void);
#endif
