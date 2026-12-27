#ifndef POKEBW2_PC_DEPLOY_H
#define POKEBW2_PC_DEPLOY_H

// What the files of a send-out share among themselves and with throw.c, whose wrappers of the game's calls hand over to
// deploy.c while no capture is shown (see ball_throw.h)

#include "ball_throw.h"
#include "struct_decls.h"

// Ticks from the opening until the Pokémon's outline is whole and the game's own picture takes over
enum { PC_SEND_FORMED = 28 };

// sendout.c, pure as the rest of it. How large the ball is drawn: it shrinks by steps on its way back
float PcSendOut_Size(const PcSendCues *cues);
// The squares the ball leaves behind it in the air
void PcSendOut_Trail(const PcSendCues *cues, const float from[3], const float to[3], unsigned ball,
                     const PcThrowView *view, PcThrowMesh *mesh);

// sprite.c: makes a sprite that is being drawn so many times larger, from its foot
void PcThrowSprite_Grow(const u32 range[2], const float foot[3], float times);

// throw.c: a view of the battle, in the throw space round a foot
void PcThrow_ViewFrom(const float eye[3], const float target[3], const float foot[3], PcThrowView *view);

// deploy.c, in place of the game's own calls or beside them
void PcDeploy_Reset(void);
void PcDeploy_CameraMain(BtlvCamera *camera);
void PcDeploy_DrawSprites(BtlvMcss *work);
void PcDeploy_DrawParticles(void);
void PcDeploy_Sound(u32 se);

#endif
