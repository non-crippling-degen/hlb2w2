#include "scenery.h"
#include "field/field_environment.h"
#include "field/field_internal.h"
#include "field/player_state.h"
#include "gfl/g3d.h"
#include "nnsys/g3d.h"
#include "system/area_data.h"
#include "system/game_system.h"

static bool ReadView(PcSceneryView *view) {
    const MtxFx44 *projection = &NNS_G3dGlb.projMtx;
    if (projection->m[2][3] != -FX32_ONE)
        return false;
    for (int i = 0; i < 3; i++) {
        for (int j = 0; j < 3; j++)
            view->rotation[i][j] = NNS_G3dGlb.cameraMtx.m[i][j] / 4096.0f;
        view->translation[i] = NNS_G3dGlb.cameraMtx.m[3][i] / 4096.0f;
    }
    view->across = projection->m[0][0] / 4096.0f * PcGx.projection_scale_x;
    view->up = projection->m[1][1] / 4096.0f * PcGx.projection_scale_y;
    view->shiftY = PcGx.projection_shift_y;
    view->depth = projection->m[2][2] / 4096.0f;
    view->depthOffset = projection->m[3][2] / 4096.0f;
    return view->across > 0 && view->up > 0;
}

void PcScenery_Draw(void) {
    Field *field = GSYS_GetField(g_GameSystem);
    const u32 zone = PlayerState_GetZoneID(GSYS_GetPlayerState(g_GameSystem)), count = PcGx.vertex_count;
    PcSceneryView view;
    // Another render mode draws no map
    if (field->renderMode)
        return;
    GFL_G3DSysReset();
    FieldLight_Flush(field->lightSystem, TRUE);
    GFL_G3DCameraFlush(field->g3dCamera);
    GFL_G3DLightFlush(field->g3dLights);
    if (!ReadView(&view))
        return;
    if (AreaData_IsExterior(Field_GetAreaData(field))) {
        PcSceneryEdges_Draw(field, &view, zone);
        PcSceneryPictures_CarryOn(&view, zone, count);
    }
}
void PcScenery_Stop(void) {
    PcSceneryEdges_Stop();
}
