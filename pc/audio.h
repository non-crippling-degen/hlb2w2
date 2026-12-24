#ifndef POKEBW2_PC_AUDIO_H
#define POKEBW2_PC_AUDIO_H
#include <stdbool.h>
#include <stdint.h>
int16_t PcAudio_DecodeSample(int nibble, int *sample, int *index);
bool PcAudio_Init(const char *root);
void PcAudio_Update(void);
// How many game ticks run for each sixtieth of a second: 1, or more while fast-forwarding.
void PcAudio_SetSpeed(unsigned speed);
void PcAudio_Shutdown(void);
#endif
