#ifndef POKEBW2_PC_OVERLAY_UI_H
#define POKEBW2_PC_OVERLAY_UI_H
#include "struct_decls.h"
#include "ui_layout.h"
#include "video.h"
// What the DS drew on its lower screen beside a scene that stays in view: the field's menu, the question of the naming
// screen and the text and answers of the first Pokémon's choice, drawn over that scene instead.
bool PcOverlayUi_CGearRunning(void);
bool PcOverlayUi_IsActive(void);
bool PcOverlayUi_HasStarterPrompt(void);
bool PcOverlayUi_ShopOpen(void);
// The console's yes and no beside what asks, the one at answer lit; a click gives a kind action with its place
void PcOverlayUi_YesNo(Font *font, u32 answer, PcUiActionKind kind);
// Before the console's layers are drawn: takes the windows the port draws itself off them
void PcOverlayUi_Prepare(void);
bool PcOverlayUi_Draw(void);
// The console's own fade of its upper screen, laid over what the port has drawn on it
void PcOverlayUi_DrawFade(void);
// The field's bar is hidden and brought back by a key of the host's, on top of the setting that shows it at all
void PcOverlayUi_ToggleBar(void);
// The frame-rate display: what the host measured, and the key that turns it on and off for this session
void PcOverlayUi_SetFrameStats(float framesPerSecond, float milliseconds);
void PcOverlayUi_ToggleFrameStats(void);
// Drawn last, over whatever else is up: the frame rate, and the question asked before the game is left
void PcOverlayUi_DrawHost(void);
// The question before leaving a game in progress. It is asked when the window is closed or the host's key for it is
// pressed; what the player answered is read once.
typedef enum { PC_HOST_STAY, PC_HOST_QUIT, PC_HOST_TITLE } PcHostAnswer;
void PcOverlayUi_AskLeave(void);
bool PcOverlayUi_Leaving(void);
PcHostAnswer PcOverlayUi_TakeAnswer(void);
bool PcOverlayUi_HandleEvent(PcVideo *video, const SDL_Event *event);
Uint16 PcOverlayUi_FilterKeys(Uint16 keys);
#endif
