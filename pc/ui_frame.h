#ifndef POKEBW2_PC_UI_FRAME_H
#define POKEBW2_PC_UI_FRAME_H

#include "ui_theme.h"
#include "ui_layout.h"
#include "menu_skin.h"
#include "ui_draw.h"

void PcUiFrame_Header(Font *font, const char *title, const char *section);
void PcUiFrame_Footer(Font *font, const char *hint, const char *action, bool browse, bool enabled);
void PcUiFrame_Draw(Font *font, PcMenuSkinAsset body, const char *title, const char *section, const char *hint);
float PcUiFrame_KeyHint(Font *font, const char *key, const char *label, float right, float centerY, float keyWidth,
                        u16 button);

// A hint for one of the game's buttons where the game itself reads the keys: it names the key the player bound to it.
float PcUiFrame_ButtonHint(Font *font, u16 button, const char *label, float right, float centerY);
float PcUiFrame_DirectionHint(Font *font, const char *label, float right, float centerY);
// The same hints from a left edge, as a footer's stand: each gives back where it ends, and the next starts
// PC_UI_KEY_GROUP_GAP after it
float PcUiFrame_KeyHintAt(Font *font, const char *key, const char *label, float left, float centerY, float keyWidth,
                          u16 button);
float PcUiFrame_ButtonHintAt(Font *font, u16 button, const char *label, float left, float centerY);
float PcUiFrame_DirectionHintAt(Font *font, const char *label, float left, float centerY);
// Left and right alone, where a screen has one line of things to choose from
float PcUiFrame_SidewaysHintAt(Font *font, const char *label, float left, float centerY);

// A full-screen menu's frame (pc/UI_DESIGN.md, section 13), drawn here and not from a picture: the canvas over the
// whole scene, the panel (48, 40, 1184, 608) with a header of 48 under which a divider of 2 in the category's
// colour, the heading at the left and a counter at the right, and the footer's strip with its hints. What it
// returns is where the screen lays itself out: the content from 12 under the divider to the panel's padding of
// 16, and its two columns of 624 and 512 with 16 between.
typedef struct {
    PcUiRect panel, header, content, left, right;
} PcUiMenuFrame;
enum {
    PC_UI_MENU_PANEL_LEFT = 48,
    PC_UI_MENU_PANEL_TOP = 40,
    PC_UI_MENU_PANEL_WIDTH = 1184,
    PC_UI_MENU_PANEL_HEIGHT = 608,
    PC_UI_MENU_PADDING = 16,
    PC_UI_MENU_HEADER = 48,
    PC_UI_MENU_LEFT_WIDTH = 624,
    PC_UI_MENU_RIGHT_WIDTH = 512
};
PcUiMenuFrame PcUiFrame_MenuLayout(void);
PcUiMenuFrame PcUiFrame_Panel(Font *font, const char *title, const char *section, const char *counter,
                              PcUiCategory category, const char *hint);
// A panel inside a column: raised, corners cut by 6
void PcUiFrame_SubPanel(PcUiRect rect);
#endif
