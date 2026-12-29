#ifndef POKEBW2_PC_AUDIO_H
#define POKEBW2_PC_AUDIO_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
// Sample i of a wave's data: format 0 is 8-bit, 1 is 16-bit and 2 is IMA ADPCM, whose data opens with four bytes of
// header. ADPCM is decoded in order, from the sample and step index the header gives, kept by the caller.
int16_t PcAudio_WaveSample(const uint8_t *data, int format, size_t i, int *sample, int *index);
bool PcAudio_Init(const char *root);
void PcAudio_Update(void);
// How many game ticks run for each sixtieth of a second: 1, or more while fast-forwarding.
void PcAudio_SetSpeed(unsigned speed);
// Silence while the window is out of focus, for the setting that asks for it.
void PcAudio_SetMuted(bool muted);
void PcAudio_Shutdown(void);
#endif
