// The throw as it happens: what the game's effect script does is taken as cues, and the port's picture is put together
// from them each frame (see ball_throw.h). While no capture is shown the same calls go on to deploy.c, for the send-outs.
#include "ball_throw.h"
#include "deploy.h"

#include "battle/btlv_camera.h"
#include "battle/btlv_clact.h"
#include "battle/btlv_effect.h"
#include "battle/btlv_effvm.h"
#include "battle/btlv_mcss.h"
#include "battle_world/world.h"
#include "constants/sound.h"
#include "gfl/g3d.h"
#include "gfl/particle.h"
#include "gfl/sound.h"
#include "nnsys/g3d.h"
#include "pml/item.h"

#include <SDL3/SDL.h>
#include <math.h>

// The script's sprite of the ball begins to fall with this animation
enum { DROP_SEQUENCE = 4 };
// How long after a Pokémon breaks out the game's view is wanted back
enum { OUT_TO_HOME = 60 };
// How long after its last shake begins a throw that does not catch breaks out: after one shake, after three, and after
// the landing when there is none
enum { OUT_AFTER_ONE = 70, OUT_AFTER_LAST = 80, OUT_AFTER_LAND = 82 };
enum { EYES = 12 };

// Where the ball leaves the thrower, in throw space: behind the player's Pokémon and to its left
static const float FROM[3] = { -1.9f, 0.25f, 6.4f };

static struct {
    bool shown;
    bool scriptDone;       // the sounds and animations from here on are not this throw's
    bool cleared, sampled; // the grass is taken away; the Pokémon's pixels were taken
    bool gameView;         // no view of the port's own is clear: the game's is kept
    bool viewHeld;         // the port's view is over the game's
    unsigned ball;
    float raised;          // degrees of pitch added to the camera's, to see over what is in the way
    float spot[3], eyes[EYES][3];
    PcThrowCues cues;
    PcThrowPose pose;
    PcThrowPlace place;
    PcThrowView view;      // of the frame being drawn
    PcThrowPixels pixels;
} throwing;

static PcThrowMesh mesh;

static bool Logging(void) {
    return SDL_getenv("POKEBW2_BALL_THROW_LOG") != NULL;
}

static void Cue(int *cue, const char *name) {
    if (*cue >= 0)
        return;
    *cue = throwing.cues.now;
    if (Logging())
        SDL_Log("Ball throw: %s at %d", name, *cue);
}

static void ToBattle(const float at[3], float out[3]) {
    for (int i = 0; i < 3; i++)
        out[i] = throwing.place.foot[i] + at[i] * PC_THROW_UNIT;
}

static void SetLookAt(const float eye[3], const float target[3]) {
    const FxLookAt lookAt = {
        .position = { (fx32)lrintf(eye[0] * 4096), (fx32)lrintf(eye[1] * 4096), (fx32)lrintf(eye[2] * 4096) },
        .upVector = { 0, FX32_ONE, 0 },
        .target = { (fx32)lrintf(target[0] * 4096), (fx32)lrintf(target[1] * 4096), (fx32)lrintf(target[2] * 4096) },
    };
    GFL_G3DSysMtxSetViewLookAt(&lookAt);
}

void PcThrow_ViewFrom(const float eye[3], const float target[3], const float foot[3], PcThrowView *view) {
    float length = 0;
    for (int i = 0; i < 3; i++) {
        view->eye[i] = (eye[i] - foot[i]) / PC_THROW_UNIT;
        view->forward[i] = target[i] - eye[i];
        length += view->forward[i] * view->forward[i];
    }
    for (int i = 0; i < 3; i++)
        view->forward[i] /= sqrtf(length);
    const float *f = view->forward;
    const float level = sqrtf(f[0] * f[0] + f[2] * f[2]);
    view->right[0] = -f[2] / level;
    view->right[1] = 0;
    view->right[2] = f[0] / level;
    view->up[0] = view->right[1] * f[2] - view->right[2] * f[1];
    view->up[1] = view->right[2] * f[0] - view->right[0] * f[2];
    view->up[2] = view->right[0] * f[1] - view->right[1] * f[0];
}

// Puts the frame's view over the game's, which its camera has just had its say about: the camera itself is not touched,
// so that its moves and the script's waits for them go on. The game sets its view only when it moves, so the port puts
// it back once it has no more use for its own.
static void PlaceView(BtlvCamera *camera) {
    VecFx32 gameEye, gameTarget;
    BtlvCamera_GetPosTarget(camera, &gameEye, &gameTarget);
    float eye[3] = { gameEye.x / 4096.0f, gameEye.y / 4096.0f, gameEye.z / 4096.0f };
    float target[3] = { gameTarget.x / 4096.0f, gameTarget.y / 4096.0f, gameTarget.z / 4096.0f };
    const float follow = throwing.gameView ? 0 : throwing.pose.follow;
    if (follow > 0) {
        PcThrowView own;
        float ownEye[3], ownTarget[3];
        PcThrowTimeline_View(&throwing.pose.camera, &own);
        ToBattle(own.eye, ownEye);
        ToBattle(throwing.pose.camera.look, ownTarget);
        for (int i = 0; i < 3; i++) {
            eye[i] += (ownEye[i] - eye[i]) * follow;
            target[i] += (ownTarget[i] - target[i]) * follow;
        }
    }
    if (follow > 0 || throwing.viewHeld)
        SetLookAt(eye, target);
    throwing.viewHeld = follow > 0;

    // The same view in throw space, for what is drawn to face it
    PcThrow_ViewFrom(eye, target, throwing.place.foot, &throwing.view);
}

static void Pose(const PcThrowCues *cues, PcThrowPose *pose) {
    PcThrowTimeline_At(cues, FROM, pose);
    pose->camera.pitch += throwing.raised;
    // The timeline's distances are for a view 40 degrees high (tan 20). The game's is narrower, so the camera stands
    // further back by as much, to frame the same.
    pose->camera.distance *= NNS_G3dGlb.projMtx.m[1][1] / 4096.0f * 0.36397f;
}

// Ticks from the last shake, or from the landing, to the breaking out
static int BreakOut(const PcThrowCues *cues) {
    if (!cues->shakes)
        return OUT_AFTER_LAND;
    return cues->shakes == 1 && !cues->critical ? OUT_AFTER_ONE : OUT_AFTER_LAST;
}

// The cues as they would stand at a tick, for a throw that goes as this one will
static void ExpectedCues(int now, PcThrowCues *cues) {
    *cues = throwing.cues;
    cues->now = now;
    cues->hit = 66;
    cues->drop = 166;
    cues->land = 178;
    for (int i = 0; i < PC_THROW_SHAKES; i++)
        cues->shake[i] = i < cues->shakes ? 262 + i * 72 : -1;
    const int end = (cues->shakes ? cues->shake[cues->shakes - 1] : cues->land) + BreakOut(cues);
    cues->caught = cues->catches ? end : -1;
    cues->out = cues->catches ? -1 : end;
    cues->home = end + (cues->catches ? 150 : OUT_TO_HOME);
    int *const events[] = { &cues->hit,      &cues->drop,     &cues->land,   &cues->shake[0], &cues->shake[1],
                            &cues->shake[2], &cues->caught,   &cues->out,    &cues->home };
    for (unsigned i = 0; i < SDL_arraysize(events); i++)
        if (*events[i] > now)
            *events[i] = -1;
}

// Asks for room round where the ball will lie, seen from where this throw will be seen from. When the view is not clear
// the camera is raised; when it is not clear from there either, the game's own view is kept.
static void FindView(void) {
    PcThrowCues cues;
    ExpectedCues(100000, &cues);
    const int end = cues.catches ? cues.caught : cues.out;
    const int first = cues.shakes ? cues.shake[0] : cues.land + 30;
    // Close together while the camera comes down after the landing, through where grass is
    const int ticks[EYES] = { 20,           70,        cues.drop, cues.land + 8, cues.land + 18, cues.land + 28, cues.land + 40,
                              cues.land + 54, first + 10, end - 30, end - 4,       end + 40 };
    PcThrowPose pose;
    ExpectedCues(end - 4, &cues);
    Pose(&cues, &pose);
    ToBattle(pose.ball.at, throwing.spot);
    throwing.spot[1] = throwing.place.foot[1];
    for (int raised = 0; raised <= 24; raised += 12) {
        throwing.raised = raised;
        for (int i = 0; i < EYES; i++) {
            PcThrowView view;
            ExpectedCues(ticks[i], &cues);
            Pose(&cues, &pose);
            PcThrowTimeline_View(&pose.camera, &view);
            ToBattle(view.eye, throwing.eyes[i]);
        }
        if (PcBattleWorld_Clear(throwing.spot, (const float (*)[3])throwing.eyes, EYES)) {
            // The grass goes at the hit, under the flash: this was only the question
            PcBattleWorld_Unclear();
            if (Logging())
                SDL_Log("Ball throw: view raised by %d degrees", raised);
            return;
        }
    }
    throwing.raised = 0;
    throwing.gameView = true;
    if (Logging())
        SDL_Log("Ball throw: no clear view, the game's is kept");
}

bool PcThrow_Active(void) {
    return throwing.shown;
}

// Called at a battle's end too, when there is no view left to put back
void PcThrow_Reset(void) {
    if (throwing.cleared)
        PcBattleWorld_Unclear();
    SDL_zero(throwing);
    PcDeploy_Reset();
}

// What the game's files call in place of their own (CMakeLists.txt)
void PcThrow_Start(u8 pos, u16 itemNo, u8 shakes, u32 caught, u32 critical) {
    if (throwing.viewHeld) {
        throwing.pose.follow = 0;
        PlaceView(BtlvEffect_GetCamera());
    }
    PcThrow_Reset();
    BtlvEffect_StartBallThrow(pos, itemNo, shakes, caught, critical);

    VecFx32 at;
    if (!(pos & 1) || !BtlvMcss_GetNativePos(BtlvEffect_GetMcss(), pos, &at))
        return;
    throwing.shown = true;
    throwing.ball = PML_ItemGetMonsBallID(itemNo);
    throwing.place.foot[0] = at.x / 4096.0f;
    throwing.place.foot[1] = at.y / 4096.0f;
    throwing.place.foot[2] = at.z / 4096.0f;
    ToBattle(FROM, throwing.place.from);
    PcThrowCues *cues = &throwing.cues;
    cues->hit = cues->wobble = cues->drop = cues->land = cues->caught = cues->out = cues->home = -1;
    for (int i = 0; i < PC_THROW_SHAKES; i++)
        cues->shake[i] = -1;
    // As the script has it: a critical throw shakes once, and two shakes run on into the third
    cues->shakes = critical ? 1 : shakes < 2 ? shakes : PC_THROW_SHAKES;
    cues->catches = caught != 0;
    cues->critical = critical != 0;
    if (Logging())
        SDL_Log("Ball throw: ball %u, %d shakes, %s%s", throwing.ball, cues->shakes,
                cues->catches ? "caught" : "breaks out", cues->critical ? ", critical" : "");
    FindView();
    Pose(cues, &throwing.pose);
}

void PcThrow_CameraMain(BtlvCamera *camera) {
    BtlvCamera_Main(camera);
    if (!throwing.shown) {
        PcDeploy_CameraMain(camera);
        return;
    }
    PcThrowCues *cues = &throwing.cues;
    // The script plays the hit's sound on a player of its own, which does not come by PcThrow_Sound (that hears player
    // 5's only): it is listened for here, after the script has had this tick's turn
    if (!throwing.scriptDone && cues->hit < 0 && GFL_SndIsPlaying(SEQ_SE_BOWA2))
        Cue(&cues->hit, "hit");
    // The script's breaking out begins well before its sound, with nothing to hear: it goes by the time since what was
    // heard last
    const int last = cues->shakes ? cues->shake[cues->shakes - 1] : cues->land;
    if (!throwing.scriptDone && !cues->catches && last >= 0 && cues->now - last >= BreakOut(cues))
        Cue(&cues->out, "out");
    cues->now++;
    if (BtlvEffvm_GetScriptKind(BtlvEffect_GetEffvm()) == -1)
        throwing.scriptDone = true;
    // After a catch the script waits for the battle, then turns the camera back
    const bool backFromCatch = cues->caught >= 0 && (BtlvCamera_IsMoving(camera) || throwing.scriptDone);
    const bool cutShort = throwing.scriptDone && cues->out < 0 && cues->caught < 0;
    if ((cues->out >= 0 && cues->now >= cues->out + OUT_TO_HOME) || backFromCatch || cutShort)
        Cue(&cues->home, "home");
    Pose(cues, &throwing.pose);
    // In the game's own view too: the ball lies on the ground, which the grass would hide
    if (cues->hit == cues->now - 1) {
        PcBattleWorld_Clear(throwing.spot, (const float (*)[3])throwing.eyes, throwing.gameView ? 0 : EYES);
        throwing.cleared = true;
    }
    const bool back = cues->home >= 0 && throwing.pose.follow <= 0;
    PlaceView(camera);
    // A caught Pokémon stays in its ball, on its cleared ground, until the battle is over; one that is free is the game's
    // again
    if (back && cues->caught < 0)
        PcThrow_Reset();
}

void PcThrow_DrawSprites(BtlvMcss *work) {
    if (!throwing.shown) {
        PcDeploy_DrawSprites(work);
        return;
    }
    NNS_G3dGeFlushBuffer();
    const u32 first = PcGx.vertex_count;
    BtlvMcss_Draw(work);
    NNS_G3dGeFlushBuffer();
    u32 range[2];
    if (!PcThrowSprite_Find(first, PcGx.vertex_count, throwing.place.foot, range))
        return;
    // Taken as the ball arrives, before the script has begun to shrink the Pokémon
    if (!throwing.sampled && throwing.cues.hit >= 0) {
        PcThrowSprite_Sample(range, throwing.place.foot, &throwing.pixels);
        throwing.sampled = true;
    }
    PcThrowSprite_Fade(range, throwing.pose.light, throwing.pose.body);
}

void PcThrow_DrawParticles(void) {
    if (!throwing.shown) {
        PcDeploy_DrawParticles();
        return;
    }
    // The throw's own are not seen. Once its script has ended and the view is back, any there are belong to others.
    if (throwing.scriptDone && throwing.cues.home >= 0)
        Particle_DrawAndUpdateAll();
    else
        Particle_UpdateAll();

    PcThrowDraw_Shade(throwing.pose.shade);
    mesh.count = 0;
    if (throwing.pose.ball.shown)
        PcThrowBall_Build(&throwing.pose.ball, throwing.ball, &throwing.view, &mesh);
    PcThrowDraw_Solid(&mesh, &throwing.place);
    mesh.count = 0;
    PcThrowLight_Build(&throwing.cues, &throwing.pose, &throwing.view, &throwing.pixels, &mesh);
    PcThrowDraw_Light(&mesh, &throwing.place);
}

void PcThrow_Sound(u32 se) {
    GFL_SndSEPlay(se);
    if (!throwing.shown)
        PcDeploy_Sound(se);
    if (!throwing.shown || throwing.scriptDone)
        return;
    PcThrowCues *cues = &throwing.cues;
    switch (se) {
    case SEQ_SE_BOWA2: // it is out, if that has not been seen yet (the hit's is heard in PcThrow_CameraMain)
        Cue(&cues->out, "out");
        break;
    case SEQ_SE_SYS_91:
        Cue(&cues->wobble, "wobble");
        break;
    case SEQ_SE_KON: // each bounce
        Cue(&cues->land, "land");
        break;
    case SEQ_SE_BOWA1:
        for (int i = 0; i < PC_THROW_SHAKES; i++)
            if (cues->shake[i] < 0) {
                Cue(&cues->shake[i], "shake");
                break;
            }
        break;
    case SEQ_SE_GETTING:
        Cue(&cues->caught, "caught");
        break;
    }
}

void PcThrow_ActorAnim(BtlvClact *wk, int index, int sequence) {
    BtlvClact_SetAnimSeq(wk, index, sequence);
    if (throwing.shown && !throwing.scriptDone && sequence == DROP_SEQUENCE)
        Cue(&throwing.cues.drop, "drop");
}
