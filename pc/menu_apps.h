#ifndef POKEBW2_PC_MENU_APPS_H
#define POKEBW2_PC_MENU_APPS_H
#include "gfl/msg.h"
#include "ui_components.h"

void PcMenu_Name(Font *font, MsgData *bank, u32 id, float x, float y, float right, u32 color, PcUiTextRole role);
void PcMenu_Paragraph(Font *font, MsgData *bank, u32 id, float x, float y, float right, float bottom, u32 color,
                      PcUiTextRole role);
void PcMenu_Actions(Font *font, AppTaskMenu *menu, u32 *start, PcUiRect rect, u32 rows);
#define PC_MENU_APP(name)                                                                                              \
    void PcMenu##name##_Reset(void);                                                                                   \
    bool PcMenu##name##_Draw(void);                                                                                    \
    Uint16 PcMenu##name##_FilterKeys(Uint16 keys);                                                                     \
    bool PcMenu##name##_HandleEvent(PcVideo *video, const SDL_Event *event)
PC_MENU_APP(Bag);
PC_MENU_APP(Summary);
PC_MENU_APP(Mail);
PC_MENU_APP(Phrase);
PC_MENU_APP(Map);
#undef PC_MENU_APP
// Draws both of the console's screens, for a screen of the game's that needs both and has no panel of the port's
bool PcMenu_DrawTwoScreens(void);
// Where on the canvas the picture is that takes the touches of the console's lower screen
PcViewport PcMenu_TouchScreen(void);
// Whether the field has something on its lower screen that the player has to see, and where on the canvas it goes
bool PcMenu_FieldLowerScreen(PcViewport *view);
// Whether that is a question the game waits on
bool PcMenu_LowerScreenAsks(void);
// One of the console's screens, its sprites cut at its edges
void PcMenu_DrawScreen(unsigned engine, PcViewport view);
#endif
