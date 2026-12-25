#ifndef POKEBW2_PC_UI_COMPONENTS_H
#define POKEBW2_PC_UI_COMPONENTS_H

#include "menu_skin.h"
#include "ui_input.h"
#include "ui_widgets.h"
#include "video.h"

// Motion by the clock (pc/UI_DESIGN.md, section 17). Ease is how far along something is that began at since
// (SDL_GetTicks) and takes the given milliseconds: 0 to 1, eased, and 1 at once with Reduced Motion on. Blink is
// on for the first half of each period, and steadily on with Reduced Motion.
bool PcUi_ReducedMotion(void);
float PcUi_Ease(Uint64 since, unsigned milliseconds);
bool PcUi_Blink(unsigned period);
// With the layout view on: logs a control's picture that was drawn this frame with no hit area over it
void PcUi_EndFrame(void);
void PcUi_BeginControls(const void *owner, unsigned phase);
void PcUi_Control(PcUiShape shape, PcUiAction action);
PcUiAction PcUi_PointerAction(PcVideo *video, const SDL_Event *event, const void *owner, unsigned phase);
PcUiShape PcUi_SkinShape(PcMenuSkinAsset asset, PcUiRect rect);
void PcUi_SkinControl(PcMenuSkinAsset asset, PcUiRect rect, unsigned state, PcUiAction action);
void PcUi_Plate(PcMenuSkinAsset asset, float x, float y, float width, float height, unsigned state);
void PcUi_TabLabel(Font *font, const char *label, PcUiShape shape, bool selected);
void PcUi_Tab(Font *font, const char *label, PcUiRect rect, bool selected, PcUiAction action);
void PcUi_Button(Font *font, const u16 *label, PcUiRect rect, bool selected, PcUiAction action);
void PcUi_ButtonLabel(Font *font, const char *label, PcUiRect rect, bool selected, PcUiAction action);

void PcUi_CenteredButtonLabel(Font *font, const char *label, PcUiRect rect, bool selected, bool enabled,
                              PcUiAction action);

#endif
