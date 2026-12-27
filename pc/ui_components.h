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
// How far a chosen control has taken its colours, 0 to 1, for a control drawn by its own screen. Asked once a frame, and
// only while the control is the chosen one.
float PcUi_Lit(PcUiRect rect);
// With the layout view on: logs a control's picture that was drawn this frame with no hit area over it
void PcUi_EndFrame(void);
void PcUi_BeginControls(const void *owner, unsigned phase);
void PcUi_Control(PcUiShape shape, PcUiAction action);
// Told of every event: the control under the pointer is outlined while the pointer is in use
void PcUi_PointerMoved(PcVideo *video, const SDL_Event *event);
PcUiAction PcUi_PointerAction(PcVideo *video, const SDL_Event *event, const void *owner, unsigned phase);
PcUiShape PcUi_SkinShape(PcMenuSkinAsset asset, PcUiRect rect);
void PcUi_SkinControl(PcMenuSkinAsset asset, PcUiRect rect, unsigned state, PcUiAction action);
// A plate that can be clicked: PcUi_Plate's face, and a hit shape of the very outline drawn (the asset's own corner
// cut). With no action it is the plate alone. A screen never pairs a plate with a control of its own.
void PcUi_PlateControl(PcMenuSkinAsset asset, PcUiRect rect, unsigned state, PcUiAction action);
void PcUi_Plate(PcMenuSkinAsset asset, float x, float y, float width, float height, unsigned state);
void PcUi_TabLabel(Font *font, const char *label, PcUiShape shape, bool selected);
void PcUi_Tab(Font *font, const char *label, PcUiRect rect, bool selected, PcUiAction action);
void PcUi_Button(Font *font, const u16 *label, PcUiRect rect, bool selected, PcUiAction action);
void PcUi_ButtonLabel(Font *font, const char *label, PcUiRect rect, bool selected, PcUiAction action);

void PcUi_CenteredButtonLabel(Font *font, const char *label, PcUiRect rect, bool selected, bool enabled,
                              PcUiAction action);

// A question over a screen (section 16): the window of PcUi_ModalLayout drawn whole, with its title, up to three
// lines and up to three answers, each answer's picture and its click one rectangle. The one way a modal is drawn.
typedef struct {
    const char *title;
    const char *lines[3];
    const char *answers[3];
    PcUiAction actions[3];
    unsigned lineCount, answerCount;
    // The answer in hand, or -1
    int chosen;
    // 0 for PC_UI_MODAL_WIDTH
    float width;
    // A question about something that cannot be undone: the warning's colours
    bool warning;
    // The last answer deletes something: it is red
    bool danger;
    // The panel's depth; its answers stand 0.02 nearer
    float depth;
} PcUiModalSpec;
void PcUi_Modal(Font *font, const PcUiModalSpec *spec);

#endif
