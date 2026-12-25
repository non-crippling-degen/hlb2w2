#ifndef POKEBW2_PC_UI_WIDGETS_H
#define POKEBW2_PC_UI_WIDGETS_H
#include "ui_theme.h"

typedef struct {
    float scale, width;
} PcUiTextFit;
PcUiTextFit PcUi_FitText(Font *font, const u16 *text, PcUiTextRole role, float width);
PcUiTextFit PcUi_FitLabel(Font *font, const char *text, PcUiTextRole role, float width);
void PcUi_RoleLabel(Font *font, const char *text, float x, float y, float right, float bottom, u32 color,
                    PcUiTextRole role);
void PcUi_RoleText(Font *font, const u16 *text, float x, float y, float right, float bottom, u32 color,
                   PcUiTextRole role);
void PcUi_RoleCenteredLabel(Font *font, const char *text, float left, float y, float right, float bottom, u32 color,
                            PcUiTextRole role);
void PcUi_RoleCenteredText(Font *font, const u16 *text, float left, float y, float right, float bottom, u32 color,
                           PcUiTextRole role);
// Where a line of a role's text starts for its capitals to be centred on a height, and a line centred both ways in
// a box, made smaller if the box is too narrow for it
float PcUi_RoleLineTop(Font *font, PcUiTextRole role, float scale, float centerY);
void PcUi_BoxText(Font *font, const u16 *text, PcUiRect rect, float padding, u32 color, PcUiTextRole role);
void PcUi_BoxLabel(Font *font, const char *text, PcUiRect rect, float padding, u32 color, PcUiTextRole role);
void PcUi_RightLabel(Font *font, const char *text, float left, float y, float right, float bottom, u32 color,
                     PcUiTextRole role);
void PcUi_RoleParagraph(Font *font, const u16 *text, float x, float y, float right, float bottom, u32 color,
                        PcUiTextRole role);
float PcUi_RoleLabelWidth(Font *font, const char *text, PcUiTextRole role);
float PcUi_RoleTextWidth(Font *font, const u16 *text, PcUiTextRole role);
void PcUi_LineLabel(Font *font, const char *text, float x, float y, float right, u32 color, PcUiTextRole role);
void PcUi_LineText(Font *font, const u16 *text, float x, float y, float right, u32 color, PcUiTextRole role);
void PcUi_LineCenteredLabel(Font *font, const char *text, float x, float y, float right, u32 color, PcUiTextRole role);
void PcUi_StatCard(Font *font, const char *label, const char *value, PcUiRect rect);
void PcUi_StatRow(Font *font, const char *label, const char *value, PcUiRect rect, bool lightPanel);
// The HP bar (section 5's colours: healthy over a half, medium over a fifth, critical below): its colour for an
// amount, and the bar itself: a track with a border of the given width around it (0 for none), filled for hp of
// maximum, never less than 2 wide while any HP is left. Every HP bar of the port.
u32 PcUi_HpColor(u32 hp, u32 maximum);
void PcUi_HpBar(float x, float y, float width, float height, u32 hp, u32 maximum, float border);

#endif
