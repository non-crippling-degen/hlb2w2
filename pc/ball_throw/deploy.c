// Pokémon sent out in a battle, by either side and up to four at once: what the game's effect scripts do is taken as cues
// for sendout.c (see ball_throw.h). The scripts go on underneath: they keep the time, play the sounds and move the
// Pokémon. Whatever is not found here is left as the game shows it, so that no Pokémon can go missing.
#include "deploy.h"

#include "../gx_backend.h"
#include "battle/btlv_camera.h"
#include "battle/btlv_effect.h"
#include "battle/btlv_effvm.h"
#include "battle/btlv_mcss.h"
#include "constants/sound.h"
#include "gfl/particle.h"
#include "gfl/sound.h"
#include "nnsys/g3d.h"

#include <SDL3/SDL.h>
#include <math.h>

// The effects that send Pokémon out: the player's and the other side's at the start, and one later on
enum { PLAYER_SIDE = 0x234, OTHER_SIDE = 0x239, ATTACKER = 0x26d };
// The scripts let a Pokémon grow evenly to its largest in this many ticks. It is read as soon as it is large enough to
// be read well, and the pixels leave the ball from then on.
enum { READ = 7 };
// The last of the game's own light from the ball is gone so long after the opening. What it shows from then on, the dust
// of the landing and a shiny Pokémon's stars, is to be seen.
enum { PARTICLES_BACK = 63 };
// How long after the opening nothing of the port's is left
enum { OVER = 60 };
// The game's flat sprites have a depth of their own (MCSS_DrawQuad): from 1 to 512, evenly
#define FLAT_NEAR 1.0f
#define FLAT_FAR 512.0f

typedef struct {
    bool shown;
    bool thrown, hidden; // the ball is in the air; the script has hidden the Pokémon, which it shows again at the opening
    bool read, plain;    // its pixels were taken; or they could not be, and the game's own picture is shown
    int pos;
    unsigned ball;
    PcSendCues cues;
    PcSendPose pose;
    PcThrowPlace place;
    PcThrowView view;
    float from[3];       // in throw space
    PcThrowPixels pixels;
} Sent;

static struct {
    bool shown, heard;   // the throw's sound was played since the last tick
    Sent sent[BTLV_MCSS_POS_TRAINER / 2];
} deploy;

static PcThrowMesh mesh;

// Where it opens, in throw space: as high as the scripts hold the Pokémon, and a little before it
static const float TO[3] = { 0, 1.25f, 0.15f };

void PcDeploy_Reset(void) {
    deploy.shown = deploy.heard = false;
    for (unsigned i = 0; i < SDL_arraysize(deploy.sent); i++)
        deploy.sent[i].shown = false;
}

static void Place(const VecFx32 *at, float out[3]) {
    out[0] = at->x / 4096.0f;
    out[1] = at->y / 4096.0f;
    out[2] = at->z / 4096.0f;
}

static void Add(int pos) {
    BtlvMcss *mcss = BtlvEffect_GetMcss();
    if (pos < 0 || pos >= BTLV_MCSS_POS_TRAINER || !BtlvMcss_Exists(mcss, pos))
        return;
    Sent *sent = &deploy.sent[pos / 2];
    VecFx32 at;
    SDL_zerop(sent);
    sent->shown = deploy.shown = true;
    sent->pos = pos;
    sent->ball = BtlvMcss_GetBall(mcss, pos);
    sent->cues = (PcSendCues){ .open = -1, .foe = pos & 1 };
    BtlvMcss_GetDefaultPos(mcss, &at, pos);
    Place(&at, sent->place.foot);
}

// What btlv_effect.c calls in place of the game's own (CMakeLists.txt)
void PcDeploy_EffectStart(VM *vm, u32 attacker, u32 defender, u16 effect, BtlvEffvmParam *param) {
    BtlvEffvm_Start(vm, attacker, defender, effect, param);
    PcDeploy_Reset();
    if (PcThrow_Active())
        return;
    if (effect == PLAYER_SIDE || effect == OTHER_SIDE)
        for (int pos = effect == OTHER_SIDE; pos < BTLV_MCSS_POS_TRAINER; pos += 2)
            Add(pos);
    else if (effect == ATTACKER)
        Add((int)attacker);
}

// The other side's ball comes out of its trainer's hand: the nearest one's, or where one would stand further back
static void FromTrainer(Sent *sent) {
    BtlvMcss *mcss = BtlvEffect_GetMcss();
    const float *foot = sent->place.foot;
    float hand[3] = { foot[0] + 2.4f, foot[1] + 2.4f, foot[2] - 7 };
    float nearest = INFINITY;
    for (int pos = BTLV_MCSS_POS_TRAINER + 1; pos < BTLV_MCSS_POS_MAX; pos += 2) {
        VecFx32 at;
        float stands[3];
        if (!BtlvMcss_Exists(mcss, pos))
            continue;
        BtlvMcss_GetDefaultPos(mcss, &at, pos);
        Place(&at, stands);
        if (fabsf(stands[0] - foot[0]) >= nearest)
            continue;
        nearest = fabsf(stands[0] - foot[0]);
        hand[0] = stands[0] + 1.3f;
        hand[1] = stands[1] + 2.8f;
        hand[2] = stands[2] + 0.3f;
    }
    for (int i = 0; i < 3; i++)
        sent->from[i] = (hand[i] - foot[i]) / PC_THROW_UNIT;
}

// The player's comes in from under the picture's lower edge, left of the middle and nearer than the Pokémon
static void FromBehind(Sent *sent) {
    const PcThrowView *view = &sent->view;
    const bool wide = PcGx.wide_scene || PcGx.edge_extend;
    const float scaleX = wide ? PcGx.projection_scale_x : 1, scaleY = wide ? PcGx.projection_scale_y : 1;
    const float shiftY = wide ? PcGx.projection_shift_y : 0;
    float away = 0;
    for (int i = 0; i < 3; i++)
        away -= 0.45f * view->eye[i] * view->forward[i];
    // Several leave side by side
    const float x = (-0.5f + 0.08f * (sent->pos / 2)) / scaleX * away / (NNS_G3dGlb.projMtx.m[0][0] / 4096.0f);
    const float y = (-1.25f - shiftY) / scaleY * away / (NNS_G3dGlb.projMtx.m[1][1] / 4096.0f);
    for (int i = 0; i < 3; i++)
        sent->from[i] = view->eye[i] + view->forward[i] * away + view->right[i] * x + view->up[i] * y;
}

static void Tick(Sent *sent, const float eye[3], const float target[3]) {
    BtlvMcss *mcss = BtlvEffect_GetMcss();
    PcSendCues *cues = &sent->cues;
    if (!BtlvMcss_Exists(mcss, sent->pos)) {
        sent->shown = false;
        return;
    }
    PcThrow_ViewFrom(eye, target, sent->place.foot, &sent->view);
    if (sent->thrown)
        cues->now++;
    const bool vanished = BtlvMcss_GetVanish(mcss, sent->pos);
    sent->hidden |= vanished;
    // It grows from the tick in which the script shows it again. With the sounds off, as while a battle video's chapters are
    // skipped, that is all there is to go by: the ball then opens where it would have flown to.
    const bool opens = cues->open < 0 && sent->hidden && !vanished;
    if (!sent->thrown && (deploy.heard || opens)) {
        sent->thrown = true;
        if (cues->foe)
            FromTrainer(sent);
        else
            FromBehind(sent);
    }
    if (opens)
        cues->open = cues->now;
    if (sent->thrown)
        PcSendOut_At(cues, sent->from, TO, &sent->pose);
}

void PcDeploy_CameraMain(BtlvCamera *camera) {
    if (!deploy.shown)
        return;
    if (BtlvEffvm_GetScriptKind(BtlvEffect_GetEffvm()) == -1) {
        PcDeploy_Reset();
        return;
    }
    // One of the scripts plays the throw's sound on a player of its own, which does not come by PcDeploy_Sound
    deploy.heard |= GFL_SndIsPlaying(SEQ_SE_NAGERU);
    VecFx32 at;
    VecFx32 lookedAt;
    float eye[3], target[3];
    BtlvCamera_GetPosTarget(camera, &at, &lookedAt);
    Place(&at, eye);
    Place(&lookedAt, target);
    for (unsigned i = 0; i < SDL_arraysize(deploy.sent); i++)
        if (deploy.sent[i].shown)
            Tick(&deploy.sent[i], eye, target);
    deploy.heard = false;
}

void PcDeploy_Sound(u32 se) {
    deploy.heard |= se == SEQ_SE_NAGERU;
}

// Draws the game's sprites but for those of some positions, a bit for each. Which sprite is whose cannot be told for
// certain from the triangles, least of all while one is tiny in front of another: the game itself leaves them out.
static void DrawWithout(BtlvMcss *work, u32 positions) {
    u32 hidden = 0;
    for (int pos = 0; pos < BTLV_MCSS_POS_MAX; pos++)
        if (positions & 1u << pos && BtlvMcss_Exists(work, pos) && !BtlvMcss_GetVanish(work, pos)) {
            BtlvMcss_SetVanish(work, pos, 1);
            hidden |= 1u << pos;
        }
    NNS_G3dGeFlushBuffer();
    BtlvMcss_Draw(work);
    NNS_G3dGeFlushBuffer();
    for (int pos = 0; pos < BTLV_MCSS_POS_MAX; pos++)
        if (hidden & 1u << pos)
            BtlvMcss_SetVanish(work, pos, 0);
}

// Takes the Pokémon's pixels at the size it will have when they are all in place: it is drawn by itself for this, and
// nothing of that is left to be seen. False if there are none.
static bool Read(BtlvMcss *work, Sent *sent, int since) {
    VecFx32 at;
    float stands[3];
    if (!BtlvMcss_GetNativePos(work, sent->pos, &at))
        return false;
    Place(&at, stands);
    NNS_G3dGeFlushBuffer();
    u32 range[2] = { PcGx.vertex_count };
    DrawWithout(work, ~(1u << sent->pos));
    range[1] = PcGx.vertex_count;
    PcThrowSprite_Grow(range, stands, (PC_SEND_FORMED + 1.0f) / (since + 1.0f));
    PcThrowSprite_Sample(range, stands, &sent->pixels);
    PcThrowSprite_Fade(range, 0, 0);
    for (u32 i = 0; i < sent->pixels.count; i++)
        for (int k = 0; k < 2; k++)
            sent->pixels.pixels[i].at[k] += (stands[k] - sent->place.foot[k]) / PC_THROW_UNIT;
    return sent->pixels.count > 0;
}

void PcDeploy_DrawSprites(BtlvMcss *work) {
    u32 without = 0;
    for (unsigned i = 0; i < SDL_arraysize(deploy.sent); i++) {
        Sent *sent = &deploy.sent[i];
        const int since = sent->cues.now - sent->cues.open;
        if (!sent->shown || sent->plain || sent->cues.open < 0 || sent->pose.body >= 1)
            continue;
        if (!sent->read && since >= READ) {
            sent->read = Read(work, sent, since);
            sent->plain = !sent->read;
        }
        if (!sent->plain)
            without |= 1u << sent->pos;
    }
    if (without)
        DrawWithout(work, without);
    else
        BtlvMcss_Draw(work);
}

// The game's flat sprites lie before all that stands in the scene, whatever its distance. What was just drawn is given
// the depth it would have as one of them.
static void Flatten(u32 first) {
    for (u32 v = first; v < PcGx.vertex_count; v++) {
        float *clip = PcGx.vertices[v].clip;
        const float depth = (2 * clip[2] - (FLAT_FAR + FLAT_NEAR)) / (FLAT_FAR - FLAT_NEAR);
        clip[2] = fmaxf(depth, -0.9999f) * clip[3];
    }
}

static void Draw(const Sent *sent) {
    const PcThrowBall *ball = &sent->pose.ball;
    NNS_G3dGeFlushBuffer();
    const u32 first = PcGx.vertex_count;
    mesh.count = 0;
    PcSendOut_Trail(&sent->cues, sent->from, TO, sent->ball, &sent->view, &mesh);
    PcThrowDraw_Light(&mesh, &sent->place);
    if (ball->shown) {
        const float size = PcSendOut_Size(&sent->cues);
        mesh.count = 0;
        PcThrowBall_Build(ball, sent->ball, &sent->view, &mesh);
        for (u32 v = 0; v < mesh.count; v++)
            for (int k = 0; k < 3; k++)
                mesh.vertices[v].at[k] = ball->at[k] + (mesh.vertices[v].at[k] - ball->at[k]) * size;
        PcThrowDraw_Solid(&mesh, &sent->place);
    }
    mesh.count = 0;
    PcSendOut_Light(&sent->cues, &sent->pose, sent->ball, &sent->view, sent->read ? &sent->pixels : NULL, &mesh);
    PcThrowDraw_Light(&mesh, &sent->place);
    Flatten(first);
}

void PcDeploy_DrawParticles(void) {
    bool own = false;
    for (unsigned i = 0; i < SDL_arraysize(deploy.sent); i++) {
        const Sent *sent = &deploy.sent[i];
        own |= sent->shown && (sent->cues.open < 0 || sent->cues.now - sent->cues.open < PARTICLES_BACK);
    }
    if (own)
        Particle_UpdateAll();
    else
        Particle_DrawAndUpdateAll();
    for (unsigned i = 0; i < SDL_arraysize(deploy.sent); i++) {
        const Sent *sent = &deploy.sent[i];
        if (sent->shown && sent->thrown && (sent->cues.open < 0 || sent->cues.now - sent->cues.open < OVER))
            Draw(sent);
    }
}
