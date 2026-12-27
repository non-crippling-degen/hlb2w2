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
    // The other categories' accents, and each category's second colour
    PC_UI_PARTY = 0x2f6bff,
    PC_UI_SUMMARY = 0x2f8bff,
    PC_UI_MAIL = 0xff8a3d,
    PC_UI_BOX = 0x1fc7b6,
    PC_UI_HALL_OF_FAME = 0xd8402c,
    PC_UI_POKEDEX_SECOND = 0xff6b84,
    PC_UI_PARTY_SECOND = 0x6f9dff,
    PC_UI_BAG_SECOND = 0xffdc7a,
    PC_UI_TRAINER_CARD_SECOND = 0x8cf5d2,
    PC_UI_MAIL_SECOND = 0xffb37a,
    PC_UI_HALL_OF_FAME_SECOND = 0xe0a83a,
    // The Hall of Fame's own hall, after the game's: its red wall, the gold round it, the floor, and the floor in the light
    PC_UI_HALL_WALL = 0x6e1414,
    PC_UI_HALL_GOLD = 0xc48424,
    PC_UI_HALL_FLOOR = 0x9a8a6c,
    PC_UI_HALL_SPOT = 0xdcae48,
    PC_UI_HP_HEALTHY = 0x58e86d,
    PC_UI_HP_MEDIUM = 0xf4d934,
    PC_UI_HP_CRITICAL = 0xf0443e,
    PC_UI_EXPERIENCE = 0x25bef5,
    // The first partners' types, on the choice screen
    PC_UI_TYPE_GRASS = 0x58d04a,
    PC_UI_TYPE_FIRE = 0xf0603a,
    PC_UI_TYPE_WATER = 0x3aa0f0,
    // The series of Pokéstar Studios' movies, as its own lists have them
    PC_UI_FILM_ORANGE = 0xf8a030,
    PC_UI_FILM_GREEN = 0x48c060,
    PC_UI_FILM_PINK = 0xf07898,
    PC_UI_FILM_PURPLE = 0x9070d0,
    // The layout view's own marks: hit areas, text boxes, margins, the footer's strip
    PC_UI_DEBUG_HIT = 0xff40ff,
    PC_UI_DEBUG_TEXT = 0x40e0ff,
    PC_UI_DEBUG_MARGIN = 0x60ff60,
    PC_UI_DEBUG_FOOTER = 0xffd040,
    PC_UI_DEBUG_INK = 0xff9040,
    PC_UI_PURE_WHITE = 0xffffff,
    PC_UI_PURE_BLACK = 0x000000,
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
    // A full-screen menu's body ends at 646; the footer's strip is apart from it, at 688 (section 7)
    PC_UI_BODY_BOTTOM = 646,
    PC_UI_BODY_HEIGHT = PC_UI_BODY_BOTTOM - PC_UI_HEADER_HEIGHT,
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
    PC_UI_KEY_GAP = PC_UI_SPACE_SM,
    // The naming keyboard (section 11). naming_ui.c draws from these, assets/menu/naming.svg is drawn to them, and
    // ui_controls_test.c checks them.
    PC_UI_KEYBOARD_PANEL_LEFT = 100,
    PC_UI_KEYBOARD_PANEL_TOP = 80,
    PC_UI_KEYBOARD_PANEL_WIDTH = 1080,
    PC_UI_KEYBOARD_PANEL_HEIGHT = 528,
    PC_UI_KEYBOARD_HEADER = 40,
    PC_UI_KEYBOARD_LEFT = 116,
    PC_UI_KEYBOARD_RIGHT = 1164,
    PC_UI_KEYBOARD_TAB_TOP = 128,
    PC_UI_KEYBOARD_TAB_WIDTH = 96,
    PC_UI_KEYBOARD_TAB_HEIGHT = 32,
    PC_UI_KEYBOARD_FIELD_TOP = 168,
    PC_UI_KEYBOARD_FIELD_HEIGHT = 40,
    PC_UI_KEYBOARD_GRID_TOP = 224,
    PC_UI_KEYBOARD_COLUMNS = 11,
    PC_UI_KEYBOARD_ROWS = 4,
    PC_UI_KEYBOARD_KEY_WIDTH = 88,
    PC_UI_KEYBOARD_KEY_HEIGHT = 68,
    PC_UI_KEYBOARD_GAP = 8,
    PC_UI_KEYBOARD_GRID_HEIGHT = PC_UI_KEYBOARD_ROWS * PC_UI_KEYBOARD_KEY_HEIGHT + (PC_UI_KEYBOARD_ROWS - 1) * PC_UI_KEYBOARD_GAP,
    // A page of more than 44 characters has five rows of 52 in the same 296, 2 clear above and below
    PC_UI_KEYBOARD_TALL_ROWS = 5,
    PC_UI_KEYBOARD_TALL_KEY_HEIGHT = 52,
    PC_UI_KEYBOARD_TALL_INSET = (PC_UI_KEYBOARD_GRID_HEIGHT - PC_UI_KEYBOARD_TALL_ROWS * PC_UI_KEYBOARD_TALL_KEY_HEIGHT -
                                 (PC_UI_KEYBOARD_TALL_ROWS - 1) * PC_UI_KEYBOARD_GAP) / 2,
    // Naming a Pokémon: its picture in a square of 80 at (116, 128), 12 to the question and the field, which start
    // at 208
    PC_UI_KEYBOARD_PORTRAIT = 80,
    PC_UI_KEYBOARD_PORTRAIT_GAP = 12,
    PC_UI_KEYBOARD_PORTRAIT_FIELD_LEFT = PC_UI_KEYBOARD_LEFT + PC_UI_KEYBOARD_PORTRAIT + PC_UI_KEYBOARD_PORTRAIT_GAP,
    PC_UI_KEYBOARD_ACTION_TOP = 536,
    PC_UI_KEYBOARD_ACTION_HEIGHT = 56,
    PC_UI_KEYBOARD_DELETE_WIDTH = 312,
    PC_UI_KEYBOARD_SPACE_WIDTH = 408,
    PC_UI_KEYBOARD_OK_WIDTH = 312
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
    PC_UI_ACCENT_PALE = 0xffc296,
    // Beside the Summary's blue and the Box's teal: Black 2 puts its cyan there, White 2 a lighter tone of each
    PC_UI_SUMMARY_SECOND = 0x82b9ff,
    PC_UI_BOX_SECOND = 0x79ddd3
};
#else
enum {
    PC_UI_ACCENT = 0x00d8f0,
    PC_UI_ACCENT_SECONDARY = 0x249bff,
    PC_UI_ACCENT_DEEP = 0x006c91,
    PC_UI_ACCENT_DARK = 0x083b53,
    PC_UI_ACCENT_PALE = 0x74eaff,
    PC_UI_SUMMARY_SECOND = PC_UI_ACCENT,
    PC_UI_BOX_SECOND = PC_UI_ACCENT
};
#endif
// The colour of links and lit edges is the version's own accent: cyan for Black 2, orange for White 2
enum { PC_UI_CYAN = PC_UI_ACCENT, PC_UI_LINK = PC_UI_ACCENT };
// Overworld speech (pc/UI_DESIGN.md, section 14): a light window
enum {
    PC_UI_SPEECH_PAPER = 0xfafafa,
    // Dialogue's letter and its shadow, as the game's own windows show them (measured on the bedroom PC's window),
    // and the pairs for words a message colours; on the dark system panel the letters are light and one dark shadow
    // serves them all
    PC_UI_DIALOGUE_INK = 0x5a5252,
    PC_UI_DIALOGUE_SHADOW = 0xa5a5ad,
    PC_UI_DIALOGUE_MUTED = 0x9699a2,
    PC_UI_DIALOGUE_MUTED_SHADOW = 0xd6d6de,
    PC_UI_SPEECH_RED = 0xd63129,
    PC_UI_SPEECH_RED_SHADOW = 0xf7b5ad,
    PC_UI_SPEECH_BLUE = 0x2952d6,
    PC_UI_SPEECH_BLUE_SHADOW = 0xadbdf7,
    PC_UI_SPEECH_GREEN = 0x218439,
    PC_UI_SPEECH_GREEN_SHADOW = 0xa5d6ad,
    PC_UI_SYSTEM_INK = 0xf7f7f7,
    PC_UI_SYSTEM_SHADOW = 0x4a4a5a,
    PC_UI_SYSTEM_RED = 0xff7b73,
    PC_UI_SYSTEM_BLUE = 0x7bb5ff,
    PC_UI_SYSTEM_GREEN = 0x7bde8c,
    PC_UI_SPEECH_INK = 0x454650,
    PC_UI_SPEECH_SHADOW = 0xb4b5be,
    PC_UI_SPEECH_BORDER = 0x101116,
    PC_UI_SPEECH_EDGE = 0x9699a2
};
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
    // A panel, window or list that comes up in the scene; each row of a list after the one above it; a bar or a
    // switch on its way; the light on what has just changed
    PC_UI_MOTION_PANEL = 160,
    PC_UI_MOTION_STAGGER = 18,
    PC_UI_MOTION_VALUE = 240,
    PC_UI_MOTION_FLASH = 360,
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
    // Speech and battle messages (22 to 24 high, lines of 32), and a character on the naming keyboard (32 to 36)
    PC_UI_TEXT_DIALOGUE,
    PC_UI_TEXT_KEY,
    PC_UI_TEXT_ROLE_COUNT
} PcUiTextRole;

typedef struct {
    PcUiFont font;
    float scale;
    float lineHeight;
    u32 color;
} PcUiTextStyle;

const PcUiTextStyle *PcUi_Style(PcUiTextRole role);

// Each kind of screen has a colour of its own (section 13): the Pokédex crimson, the party deep blue, a summary
// blue with cyan, the Bag amber, the Trainer Card emerald, mail a warm orange, the PC Box teal with cyan, the Hall of Fame red with gold; Save,
// Settings and everything else take the version's accent. From the accent come the dark fill of what is chosen,
// the darker ground of a header, and the pale edge of a selection.
typedef enum {
    PC_UI_CATEGORY_VERSION,
    PC_UI_CATEGORY_DEX,
    PC_UI_CATEGORY_PARTY,
    PC_UI_CATEGORY_SUMMARY,
    PC_UI_CATEGORY_BAG,
    PC_UI_CATEGORY_TRAINER,
    PC_UI_CATEGORY_MAIL,
    PC_UI_CATEGORY_BOX,
    PC_UI_CATEGORY_HALL_OF_FAME,
    PC_UI_CATEGORY_COUNT
} PcUiCategory;
typedef struct {
    u32 accent, second, deep, dark, pale;
} PcUiCategoryColors;
const PcUiCategoryColors *PcUi_CategoryColors(PcUiCategory category);
// The category of the screen being drawn, which its controls take their selection's colours from
void PcUi_SetCategory(PcUiCategory category);
const PcUiCategoryColors *PcUi_Category(void);
// The colour of a Pokémon type, TYPE_
u32 PcUi_TypeColor(u32 type);

#endif
