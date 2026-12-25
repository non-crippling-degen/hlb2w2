#ifndef POKEBW2_PC_UI_THEME_H
#define POKEBW2_PC_UI_THEME_H

#include "ui_draw.h"
#include "ui_layout.h"

enum {
    // Text (pc/UI_DESIGN.md, section 5). Every panel is dark, so the ink colours that the light cards used are the
    // light text colours too.
    PC_UI_INK = 0xf4f6f8,
    PC_UI_WHITE = 0xf4f6f8,
    PC_UI_SECONDARY = 0xc0c5cc,
    PC_UI_MUTED = 0x9299a3,
    PC_UI_INK_MUTED = 0x9299a3,
    PC_UI_DISABLED = 0x686e78,
    PC_UI_WARNING = 0xffbc42,
    PC_UI_DANGER = 0xff4055,
    PC_UI_SUCCESS = 0x58e86d,
    // What things mean, the same for both versions
    PC_UI_FIGHT = 0xe82950,
    PC_UI_BAG = 0xffbd32,
    PC_UI_POKEMON = 0x76d930,
    PC_UI_RUN = 0x35b9ff,
    PC_UI_POKEDEX = 0xe52c50,
    PC_UI_TRAINER_CARD = 0x35e3ad,
    PC_UI_HP_HEALTHY = 0x58e86d,
    PC_UI_HP_MEDIUM = 0xf4d934,
    PC_UI_HP_CRITICAL = 0xf0443e,
    PC_UI_EXPERIENCE = 0x25bef5,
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
    PC_UI_FOOTER_HINT_LEFT = PC_UI_EDGE_MARGIN,
    PC_UI_FOOTER_HINT_CENTER = PC_UI_FOOTER_BAR_TOP + PC_UI_FOOTER_BAR_HEIGHT / 2,
    PC_UI_KEY_GAP = PC_UI_SPACE_SM
};
#define PC_UI_DEFAULT_COLOR 0xffffffffu
// Each version has its accent: electric blue and cyan for Black 2, warm orange and red for White 2. The port's own
// panels are near-black for both.
#ifdef WHITE2
enum {
    PC_UI_ACCENT = 0xff783e,
    PC_UI_ACCENT_SECONDARY = 0xf44a35,
    PC_UI_ACCENT_DEEP = 0xa84320,
    PC_UI_ACCENT_DARK = 0x532516,
    PC_UI_ACCENT_PALE = 0xffc296
};
#else
enum {
    PC_UI_ACCENT = 0x00d8f0,
    PC_UI_ACCENT_SECONDARY = 0x249bff,
    PC_UI_ACCENT_DEEP = 0x006c91,
    PC_UI_ACCENT_DARK = 0x083b53,
    PC_UI_ACCENT_PALE = 0x74eaff
};
#endif
// The colour of links and lit edges is the version's own accent: cyan for Black 2, orange for White 2
enum { PC_UI_CYAN = PC_UI_ACCENT, PC_UI_LINK = PC_UI_ACCENT };
enum {
    PC_UI_CANVAS = 0x080a0e,
    PC_UI_PANEL = 0x101216,
    PC_UI_PANEL_RAISED = 0x191c22,
    PC_UI_BUTTON = 0x17191d,
    PC_UI_SURFACE = 0x24272d,
    PC_UI_BORDER = 0x050608,
    PC_UI_PANEL_LINE = 0x424750,
    PC_UI_DIVIDER = 0x343943
};
// How long things take (section 17), in milliseconds, by the clock: PcUi_Ease gives how far along one is
enum {
    PC_UI_MOTION_SELECT = 80,
    PC_UI_MOTION_PRESS = 60,
    PC_UI_MOTION_MENU_OPEN = 140,
    PC_UI_MOTION_MENU_CLOSE = 110,
    PC_UI_MOTION_MODAL = 120,
    PC_UI_MOTION_SCREEN = 180,
    // The furthest a menu moves as it opens
    PC_UI_MOTION_TRAVEL = 12
};
// The corner cut of the port's panels, shared by their drawing and their hit tests, and how long its short
// transitions take, in milliseconds
enum { PC_UI_CUT = 12, PC_UI_TRANSITION_MS = PC_UI_MOTION_SCREEN / 2 };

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
