#include "battle_camera.h"

// The view comes down in 12 game ticks as the sprite slides in, and eases back in 40 once it has gone
enum { WIDE = 120, STEP_IN = WIDE / 12, STEP_OUT = WIDE / 40 };

void PcBattleCamera_Reset(PcBattleCamera *camera) {
    *camera = (PcBattleCamera){ .opening = true, .wide = WIDE };
}

float PcBattleCamera_Step(PcBattleCamera *camera, bool trainerOut, bool choosing) {
    camera->seen |= trainerOut;
    if ((camera->seen && !trainerOut) || choosing)
        camera->opening = false;
    camera->wide += camera->opening || trainerOut ? STEP_IN : -STEP_OUT;
    camera->wide = camera->wide < 0 ? 0 : camera->wide > WIDE ? WIDE : camera->wide;
    float wide = (float)camera->wide / WIDE;
    return wide * wide * (3 - 2 * wide);
}
