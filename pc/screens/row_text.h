#ifndef POKEBW2_PC_SCREENS_ROW_TEXT_H
#define POKEBW2_PC_SCREENS_ROW_TEXT_H
#include "../ui_draw.h"
#include "../ui_widgets.h"

// A line of text on the middle of a row, from its left edge or to its right one (mission.c, monolith.c, pass_power.c)
static inline void RowText(Font *font, const u16 *text, PcUiRect rect, u32 color, PcUiTextRole role, float alignment) {
    const PcUiTextStyle *style = PcUi_Style(role);
    const float y = PcUi_RoleLineTop(font, role, style->scale, rect.y + rect.height / 2);
    PcUi_AlignedText(font, text, rect.x, y, rect.x + rect.width, y + 16 * style->scale + 1, color, style->scale,
                     style->font, alignment);
}
#endif
