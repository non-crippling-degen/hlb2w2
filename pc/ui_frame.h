#ifndef POKEBW2_PC_UI_FRAME_H
#define POKEBW2_PC_UI_FRAME_H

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

#endif
