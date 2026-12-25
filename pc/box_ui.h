#ifndef POKEBW2_PC_BOX_UI_H
#define POKEBW2_PC_BOX_UI_H

#include "gx_backend.h"
#include "video.h"

bool PcBoxUi_IsActive(void);
// While the Box's search (FIND) is up, which the port draws as a panel of its own
bool PcBoxUi_SearchActive(void);
bool PcBoxUi_DrawSearch(void);
// Where the game's own box screen goes on the canvas
extern const PcViewport PcBoxUi_Scene;
// The point of the lower screen that a point of the frame shows, false outside the Box's column
bool PcBoxUi_Touch(float x, float y, u32 *nativeX, u32 *nativeY);
void PcBoxUi_PlaceWallpaper(PcGxVertex *vertex);
bool PcBoxUi_Draw(void);
Uint16 PcBoxUi_FilterKeys(Uint16 keys);
// A click on the port's arrows, or the wheel, goes to the box beside this one
bool PcBoxUi_HandleEvent(PcVideo *video, const SDL_Event *event);

#endif
