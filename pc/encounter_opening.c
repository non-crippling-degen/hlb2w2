// What closes over the field before a battle: a picture of the screen that bends, breaks up or spins, or a curtain that
// comes down. The game makes each exactly as wide as the console's screen. Here it is as wide as the scene, and the
// picture it plays with is taken of all of the scene, so that nothing in it is stretched. The game's calls come here by
// the names that pc/CMakeLists.txt gives them.
#include "field/encounter_effect.h"
#include "field/event_encounter_cutin.h"
#include "field/field_3dci.h"
#include "gfl/tcb.h"
#include "system/screentex.h"
#include "gx_backend.h"

// The cut-ins with something in them as wide as the screen; the others are bands and faces, which keep their shape
enum { CUTIN_GLASS = 24, CUTIN_CURTAIN = 25 };
static struct {
    bool wide, shown;
} cutin;

GameEvent *PcEncounter_StartCutin(GameSystem *system, Fld3DCi *scene, u32 selection, u32 param) {
    cutin.wide = selection == CUTIN_GLASS || selection == CUTIN_CURTAIN;
    return EventFieldEffect_CreateBattleCutin(system, scene, selection, param);
}

void PcEncounter_DrawCutin(Fld3DCi *scene) {
    const float across = PcGx.projection_scale_x;
    const bool shown = Fld3DCi_IsNativeSceneActive();
    if (cutin.shown && !shown)
        cutin.wide = false;
    cutin.shown = shown;
    if (cutin.wide)
        PcGx.projection_scale_x = 1;
    Fld3DCi_Draw(scene);
    PcGx.projection_scale_x = across;
}

void PcEncounter_Draw(EncEff *effect) {
    const float across = PcGx.projection_scale_x;
    PcGx.projection_scale_x = 1;
    EncEff_CallRenderFunc(effect);
    PcGx.projection_scale_x = across;
}

void PcEncounter_Capture(u32 bank, u32 to) {
    PcGx.capture_whole = true;
    GFL_G3DScreenTexCapture(bank, to);
}

TCB *PcEncounter_CaptureNext(TCBFunc capture, void *work, u32 priority) {
    PcGx.capture_whole = true;
    return GFL_VBlankTCBAdd(capture, work, priority);
}
