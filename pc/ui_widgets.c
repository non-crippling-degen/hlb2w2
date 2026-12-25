#include "ui_widgets.h"
#include <SDL3/SDL.h>

static u32 TextColor(const PcUiTextStyle *style, u32 color) {
    return color == PC_UI_DEFAULT_COLOR ? style->color : color;
}

static PcUiTextFit Fit(float measured, PcUiTextRole role, float width) {
    float scale = PcUi_Style(role)->scale;
    if (measured > width && measured > 0)
        scale *= SDL_max(width, 0) / measured;
    return (PcUiTextFit){ scale, SDL_min(measured, SDL_max(width, 0)) };
}
PcUiTextFit PcUi_FitText(Font *font, const u16 *text, PcUiTextRole role, float width) {
    return Fit(PcUi_RoleTextWidth(font, text, role), role, width);
}
PcUiTextFit PcUi_FitLabel(Font *font, const char *text, PcUiTextRole role, float width) {
    return Fit(PcUi_RoleLabelWidth(font, text, role), role, width);
}

void PcUi_RoleLabel(Font *font, const char *text, float x, float y, float right, float bottom, u32 color,
                    PcUiTextRole role) {
    const PcUiTextStyle *style = PcUi_Style(role);
    PcUi_FittedLabel(font, text, x, y, right, bottom, TextColor(style, color), style->scale, style->font);
}
void PcUi_RoleText(Font *font, const u16 *text, float x, float y, float right, float bottom, u32 color,
                   PcUiTextRole role) {
    const PcUiTextStyle *style = PcUi_Style(role);
    PcUi_FittedText(font, text, x, y, right, bottom, TextColor(style, color), style->scale, style->font);
}
// Centred text, by the one rule (pc/UI_DESIGN.md, section 3): across on its measured ink, and down on the middle of
// its capitals in the box from y to bottom. Every centred label of every screen comes through here or through
// PcUi_BoxText and PcUi_BoxLabel, which also keep the text inside a control's padding.
void PcUi_RoleCenteredLabel(Font *font, const char *text, float left, float y, float right, float bottom, u32 color,
                            PcUiTextRole role) {
    PcUi_BoxLabel(font, text, (PcUiRect){ left, y, right - left, bottom - y }, 0, color, role);
}
void PcUi_RoleCenteredText(Font *font, const u16 *text, float left, float y, float right, float bottom, u32 color,
                           PcUiTextRole role) {
    PcUi_BoxText(font, text, (PcUiRect){ left, y, right - left, bottom - y }, 0, color, role);
}
float PcUi_RoleLineTop(Font *font, PcUiTextRole role, float scale, float centerY) {
    return SDL_roundf(centerY - PcUi_CapitalMiddle(font, PcUi_Style(role)->font) * scale);
}
void PcUi_BoxText(Font *font, const u16 *text, PcUiRect rect, float padding, u32 color, PcUiTextRole role) {
    // The layout view: the box the text is centred in, and its middle line
    if (PcUi_DebugLayout())
        PcUi_DebugRect(rect.x, rect.y, rect.width, rect.height, PC_UI_DEBUG_TEXT, true);
    const PcUiTextStyle *style = PcUi_Style(role);
    float scale = SDL_min(PcUi_FitText(font, text, role, rect.width - 2 * padding).scale, rect.height / 16);
    // The layout view's check that text keeps its size in its control: a label that had to be made much smaller
    // to fit is logged, once for each box
    if (PcUi_DebugLayout() && scale < style->scale * 0.75f) {
        static float last[4];
        if (last[0] != rect.x || last[1] != rect.y || last[2] != rect.width || last[3] != scale) {
            SDL_Log("Layout check: text made %.0f%% of its size to fit a box of %.0f by %.0f at (%.0f, %.0f)",
                    scale / style->scale * 100, rect.width, rect.height, rect.x, rect.y);
            last[0] = rect.x, last[1] = rect.y, last[2] = rect.width, last[3] = scale;
        }
    }
    float top = PcUi_RoleLineTop(font, role, scale, rect.y + rect.height / 2);
    PcUi_AlignedText(font, text, rect.x + padding, top, rect.x + rect.width - padding, top + 16 * scale + 1,
                     TextColor(style, color), scale, style->font, 0.5f);
}
void PcUi_BoxLabel(Font *font, const char *text, PcUiRect rect, float padding, u32 color, PcUiTextRole role) {
    // The layout view says once how tall each role's capitals are with the font in use, for the type table
    static bool measured;
    if (PcUi_DebugLayout() && !measured) {
        measured = true;
        for (int each = 0; each < PC_UI_TEXT_ROLE_COUNT; each++) {
            const PcUiTextStyle *measure = PcUi_Style((PcUiTextRole)each);
            SDL_Log("Layout check: text role %d: scale %.2f, capitals %.1f logical pixels high, line %.1f", each,
                    measure->scale, PcUi_CapitalHeight(font, measure->font) * measure->scale,
                    measure->lineHeight * measure->scale);
        }
    }
    // The layout view: the box the text is centred in, and its middle line
    if (PcUi_DebugLayout())
        PcUi_DebugRect(rect.x, rect.y, rect.width, rect.height, PC_UI_DEBUG_TEXT, true);
    const PcUiTextStyle *style = PcUi_Style(role);
    float scale = SDL_min(PcUi_FitLabel(font, text, role, rect.width - 2 * padding).scale, rect.height / 16);
    // The layout view's check that text keeps its size in its control: a label that had to be made much smaller
    // to fit is logged, once for each box
    if (PcUi_DebugLayout() && scale < style->scale * 0.75f) {
        static float last[4];
        if (last[0] != rect.x || last[1] != rect.y || last[2] != rect.width || last[3] != scale) {
            SDL_Log("Layout check: text made %.0f%% of its size to fit a box of %.0f by %.0f at (%.0f, %.0f)",
                    scale / style->scale * 100, rect.width, rect.height, rect.x, rect.y);
            last[0] = rect.x, last[1] = rect.y, last[2] = rect.width, last[3] = scale;
        }
    }
    float top = PcUi_RoleLineTop(font, role, scale, rect.y + rect.height / 2);
    PcUi_AlignedLabel(font, text, rect.x + padding, top, rect.x + rect.width - padding, top + 16 * scale + 1,
                      TextColor(style, color), scale, style->font, 0.5f);
}
void PcUi_RightLabel(Font *font, const char *text, float left, float y, float right, float bottom, u32 color,
                     PcUiTextRole role) {
    const PcUiTextStyle *style = PcUi_Style(role);
    PcUi_AlignedLabel(font, text, left, y, right, bottom, TextColor(style, color), style->scale, style->font, 1);
}
void PcUi_RoleParagraph(Font *font, const u16 *text, float x, float y, float right, float bottom, u32 color,
                        PcUiTextRole role) {
    const PcUiTextStyle *style = PcUi_Style(role);
    PcUi_FittedParagraph(font, text, x, y, right, bottom, TextColor(style, color), style->scale, style->lineHeight,
                         style->font);
}
float PcUi_RoleLabelWidth(Font *font, const char *text, PcUiTextRole role) {
    const PcUiTextStyle *style = PcUi_Style(role);
    return PcUi_SingleLineLabelWidth(font, text, style->font, style->scale);
}
float PcUi_RoleTextWidth(Font *font, const u16 *text, PcUiTextRole role) {
    const PcUiTextStyle *style = PcUi_Style(role);
    return PcUi_SingleLineTextWidth(font, text, style->font, style->scale);
}
void PcUi_LineLabel(Font *font, const char *text, float x, float y, float right, u32 color, PcUiTextRole role) {
    PcUi_RoleLabel(font, text, x, y, right, y + PcUi_Style(role)->scale * 18, color, role);
}
void PcUi_LineText(Font *font, const u16 *text, float x, float y, float right, u32 color, PcUiTextRole role) {
    PcUi_RoleText(font, text, x, y, right, y + PcUi_Style(role)->scale * 18, color, role);
}
// A centred line: its box is the font's cell (16) at the role's scale, from y
void PcUi_LineCenteredLabel(Font *font, const char *text, float x, float y, float right, u32 color, PcUiTextRole role) {
    PcUi_RoleCenteredLabel(font, text, x, y, right, y + PcUi_Style(role)->scale * PC_UI_FONT_CELL, color, role);
}
void PcUi_StatRow(Font *font, const char *label, const char *value, PcUiRect rect, bool lightPanel) {
    float split = rect.x + rect.width * 0.65f;
    PcUi_RoleLabel(font, label, rect.x, rect.y, split - PC_UI_SPACE_SM, rect.y + rect.height,
                   lightPanel ? PC_UI_INK_MUTED : PC_UI_MUTED, PC_UI_TEXT_STAT_LABEL);
    PcUi_RightLabel(font, value, split, rect.y, rect.x + rect.width, rect.y + rect.height,
                    lightPanel ? PC_UI_INK : PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
}

void PcUi_StatCard(Font *font, const char *label, const char *value, PcUiRect rect) {
    float valueTop = rect.y + PC_UI_SPACE_XL + PC_UI_SPACE_XS / 2;
    PcUi_RoleLabel(font, label, rect.x, rect.y, rect.x + rect.width, valueTop, PC_UI_INK_MUTED, PC_UI_TEXT_LABEL);
    PcUi_RoleLabel(font, value, rect.x, valueTop, rect.x + rect.width, rect.y + rect.height, PC_UI_INK,
                   PC_UI_TEXT_CARD_TITLE);
}

u32 PcUi_HpColor(u32 hp, u32 maximum) {
    return hp * 5 <= maximum ? PC_UI_HP_CRITICAL : hp * 2 <= maximum ? PC_UI_HP_MEDIUM : PC_UI_HP_HEALTHY;
}

void PcUi_HpBar(float x, float y, float width, float height, u32 hp, u32 maximum, float border) {
    if (border > 0)
        PcUi_Solid(x - border, y - border, width + 2 * border, height + 2 * border, PC_UI_BORDER, 1);
    PcUi_Solid(x, y, width, height, PC_UI_DIVIDER, 1);
    if (hp && maximum)
        PcUi_Solid(x, y, SDL_max(2.0f, width * SDL_min(hp, maximum) / (float)maximum), height, PcUi_HpColor(hp, maximum), 1);
}
