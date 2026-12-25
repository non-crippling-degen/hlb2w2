#ifndef POKEBW2_PC_UI_THEME_H
#define POKEBW2_PC_UI_THEME_H

#include "ui_draw.h"
#include "ui_layout.h"

enum {
    // Every panel is dark, so the ink colours that the light cards used are the light text colours too.
    PC_UI_INK = 0xe6edf1,
    PC_UI_WHITE = 0xe6edf1,
    PC_UI_MUTED = 0x9cabb5,
    PC_UI_INK_MUTED = 0x9cabb5,
    PC_UI_DISABLED = 0x586670,
    PC_UI_CYAN = 0x02d5e8,
    PC_UI_LINK = 0x02d5e8,
    PC_UI_WARNING = 0xffca55,
    PC_UI_DANGER = 0xff5266,
    PC_UI_SUCCESS = 0x77e4a1,
    // Spacing, on a grid of four (pc/UI_DESIGN.md, section 2)
    PC_UI_SPACE_XXS = 2,
    PC_UI_SPACE_XS = 4,
    PC_UI_SPACE_SM = 8,
    PC_UI_SPACE_MD = 12,
    PC_UI_SPACE_LG = 16,
    PC_UI_SPACE_XL = 24,
    PC_UI_SPACE_XXL = 32,
    PC_UI_SPACE_SECTION = 40,
    PC_UI_EDGE_MARGIN = 12,
    PC_UI_HEADER_HEIGHT = 81,
    PC_UI_FOOTER_TOP = 646,
    PC_UI_FOOTER_HEIGHT = PC_UI_HEIGHT - PC_UI_FOOTER_TOP,
    PC_UI_BODY_HEIGHT = PC_UI_FOOTER_TOP - PC_UI_HEADER_HEIGHT,
    PC_UI_FONT_CELL = 16,
    PC_UI_FONT_BASELINE = 12,
    // The footer's strip of key hints (section 7): keys of 24 from 12 in, on the strip's middle line
    PC_UI_FOOTER_BAR_TOP = 688,
    PC_UI_FOOTER_BAR_HEIGHT = 32,
    PC_UI_KEY_HEIGHT = 24,
    PC_UI_KEY_WIDTH = 24,
    PC_UI_KEY_STEP = PC_UI_KEY_WIDTH + 3,
    PC_UI_KEY_GROUP_GAP = 20,
    PC_UI_FOOTER_KEY_CENTER = 685,
    PC_UI_FOOTER_HINT_LEFT = PC_UI_EDGE_MARGIN,
    PC_UI_FOOTER_HINT_CENTER = PC_UI_FOOTER_BAR_TOP + PC_UI_FOOTER_BAR_HEIGHT / 2,
    PC_UI_KEY_GAP = PC_UI_SPACE_SM
};
#define PC_UI_DEFAULT_COLOR 0xffffffffu
// Each version has its accent: electric blue and cyan for Black 2, warm orange and red for White 2. The port's own
// panels are near-black for both.
#ifdef WHITE2
enum { PC_UI_ACCENT = 0xff8a2a, PC_UI_ACCENT_DEEP = 0xa3301c, PC_UI_ACCENT_PALE = 0xffd9a8 };
#else
enum { PC_UI_ACCENT = 0x21c8f0, PC_UI_ACCENT_DEEP = 0x0b5d86, PC_UI_ACCENT_PALE = 0xb6f2ff };
#endif
enum { PC_UI_PANEL = 0x0b0d12, PC_UI_PANEL_RAISED = 0x171a21, PC_UI_PANEL_LINE = 0x3a3f4a };
// The corner cut of the port's panels, shared by their drawing and their hit tests, and how long its short
// transitions take, in milliseconds
enum { PC_UI_CUT = 12, PC_UI_TRANSITION_MS = 160 };

typedef enum {
    PC_UI_TEXT_SCREEN_TITLE,
    PC_UI_TEXT_SECTION,
    PC_UI_TEXT_PANEL_TITLE,
    PC_UI_TEXT_BUTTON,
    PC_UI_TEXT_FOOTER,
    PC_UI_TEXT_CARD_TITLE,
    PC_UI_TEXT_TAB,
    PC_UI_TEXT_BODY,
    PC_UI_TEXT_LABEL,
    PC_UI_TEXT_CAPTION,
    PC_UI_TEXT_VALUE,
    PC_UI_TEXT_HERO_VALUE,
    PC_UI_TEXT_KEY_HINT,
    PC_UI_TEXT_STAT_LABEL,
    PC_UI_TEXT_STAT_VALUE,
    PC_UI_TEXT_ROLE_COUNT
} PcUiTextRole;

typedef struct {
    PcUiFont font;
    float scale;
    float lineHeight;
    u32 color;
} PcUiTextStyle;

const PcUiTextStyle *PcUi_Style(PcUiTextRole role);
extern const PcUiRect PcUi_HeaderTitleBounds;
extern const PcUiRect PcUi_HeaderSectionBounds;

#endif
