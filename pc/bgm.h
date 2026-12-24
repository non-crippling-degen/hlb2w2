#ifndef POKEBW2_PC_BGM_H
#define POKEBW2_PC_BGM_H
#include <stdbool.h>
#include <stdint.h>

// The game's BGM control (src/system/snd_sys.c and snd_bgm_stack.c) over the port's sequence players. Each level of
// the BGM stack has a player of its own, so a pushed BGM keeps its place: level 0 is player 0, and the levels above
// it are PC_BGM_STACK_PLAYER and up. A fade moves a level's volume and never stops its sequence, which is what lets a
// pushed BGM come back.
enum { PC_BGM_PLAYERS = 16, PC_BGM_SECOND_PLAYER = 6, PC_BGM_STACK_PLAYER = 7, PC_BGM_STACK_LEVELS = 6 };

// Supplied by the audio backend: starts sequence on player and reports its volume through PcBgm_SetVolume.
void PcBgm_StartSequence(uint32_t sequence, unsigned player);

void PcBgm_Reset(void);
// Once a game tick: moves the fade and the change of BGM along.
void PcBgm_Update(void);
unsigned PcBgm_Player(void);
unsigned PcBgm_Depth(void);
uint32_t PcBgm_Id(void);
void PcBgm_SetId(uint32_t sequence);
// A player's own volume, 0 to 127, before any fade. Any player, not only the BGM's.
void PcBgm_SetVolume(unsigned player, unsigned volume);
unsigned PcBgm_Volume(unsigned player);
bool PcBgm_Paused(unsigned player);
void PcBgm_Play(uint32_t sequence, unsigned channelMask);
void PcBgm_PlaySecond(uint32_t sequence);
void PcBgm_StartCurrent(uint32_t sequence);
void PcBgm_StopImmediate(void);
void PcBgm_RequestChange(uint32_t sequence, unsigned channelMask, int fadeOutFrames, int fadeInFrames);
void PcBgm_SetPaused(bool paused);
void PcBgm_FadeIn(unsigned frames);
void PcBgm_FadeOut(unsigned frames);
bool PcBgm_IsFading(void);
bool PcBgm_IsPlaying(void);
void PcBgm_Push(void);
void PcBgm_Pop(void);
#endif
