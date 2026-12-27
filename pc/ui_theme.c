#include <stdbool.h>
#include "ui_theme.h"
#include "constants/types.h"

// Roles are shared across screens; fitting to a component's bounds never increases these nominal sizes.
// Calibrated to the game's own font as read at run time, whose capitals are 10 of its pixels high (the layout view
// logs it): a role's visible height is 10 times its scale, set against pc/UI_DESIGN.md section 4. Screen title 24,
// section 20, button and body 18, name 22, stat numbers 17, labels 16, captions and key hints 14, dialogue 23, a keyboard's character 34.
// Lines: body 26, dialogue 32, labels and captions 20.
static const PcUiTextStyle textStyles[PC_UI_TEXT_ROLE_COUNT] = {
    [PC_UI_TEXT_SCREEN_TITLE] = { PC_UI_FONT_HEADING, 2.4f, 17, PC_UI_WHITE },
    [PC_UI_TEXT_SECTION] = { PC_UI_FONT_BOLD, 2.0f, 17, PC_UI_INK },
    [PC_UI_TEXT_PANEL_TITLE] = { PC_UI_FONT_HEADING, 2.3f, 17, PC_UI_INK },
    [PC_UI_TEXT_BUTTON] = { PC_UI_FONT_BOLD, 1.8f, 17, PC_UI_WHITE },
    [PC_UI_TEXT_FOOTER] = { PC_UI_FONT_BOLD, 1.7f, 17, PC_UI_WHITE },
    [PC_UI_TEXT_CARD_TITLE] = { PC_UI_FONT_BOLD, 2.2f, 17, PC_UI_WHITE },
    [PC_UI_TEXT_TAB] = { PC_UI_FONT_BOLD, 1.9f, 17, PC_UI_MUTED },
    [PC_UI_TEXT_BODY] = { PC_UI_FONT_BOLD, 1.8f, 14.5f, PC_UI_WHITE },
    [PC_UI_TEXT_LABEL] = { PC_UI_FONT_BOLD, 1.6f, 12.5f, PC_UI_MUTED },
    [PC_UI_TEXT_CAPTION] = { PC_UI_FONT_BOLD, 1.4f, 14.3f, PC_UI_MUTED },
    [PC_UI_TEXT_VALUE] = { PC_UI_FONT_BOLD, 2.0f, 17, PC_UI_WHITE },
    [PC_UI_TEXT_HERO_VALUE] = { PC_UI_FONT_BOLD, 2.8f, 17, PC_UI_WHITE },
    [PC_UI_TEXT_KEY_HINT] = { PC_UI_FONT_BOLD, 1.4f, 17, PC_UI_WHITE },
    [PC_UI_TEXT_STAT_LABEL] = { PC_UI_FONT_BOLD, 1.5f, 17, PC_UI_INK_MUTED },
    [PC_UI_TEXT_STAT_VALUE] = { PC_UI_FONT_BOLD, 1.7f, 17, PC_UI_INK },
    [PC_UI_TEXT_DIALOGUE] = { PC_UI_FONT_BOLD, 2.3f, 13.9f, PC_UI_WHITE },
    [PC_UI_TEXT_KEY] = { PC_UI_FONT_BOLD, 3.4f, 17, PC_UI_WHITE },
};


const PcUiTextStyle *PcUi_Style(PcUiTextRole role) {
    if ((unsigned)role >= PC_UI_TEXT_ROLE_COUNT)
        role = PC_UI_TEXT_BODY;
    return &textStyles[role];
}

const PcUiCategoryColors *PcUi_CategoryColors(PcUiCategory category) {
    // The accent and the second colour of each; the rest follow from the accent
    static const u32 accents[PC_UI_CATEGORY_COUNT][2] = {
        [PC_UI_CATEGORY_VERSION] = { PC_UI_ACCENT, PC_UI_ACCENT_SECONDARY },
        [PC_UI_CATEGORY_DEX] = { PC_UI_POKEDEX, PC_UI_POKEDEX_SECOND },
        [PC_UI_CATEGORY_PARTY] = { PC_UI_PARTY, PC_UI_PARTY_SECOND },
        [PC_UI_CATEGORY_SUMMARY] = { PC_UI_SUMMARY, PC_UI_SUMMARY_SECOND },
        [PC_UI_CATEGORY_BAG] = { PC_UI_BAG, PC_UI_BAG_SECOND },
        [PC_UI_CATEGORY_TRAINER] = { PC_UI_TRAINER_CARD, PC_UI_TRAINER_CARD_SECOND },
        [PC_UI_CATEGORY_MAIL] = { PC_UI_MAIL, PC_UI_MAIL_SECOND },
        [PC_UI_CATEGORY_BOX] = { PC_UI_BOX, PC_UI_BOX_SECOND },
        [PC_UI_CATEGORY_HALL_OF_FAME] = { PC_UI_HALL_OF_FAME, PC_UI_HALL_OF_FAME_SECOND },
    };
    static PcUiCategoryColors colors[PC_UI_CATEGORY_COUNT];
    static bool made;
    if (!made) {
        made = true;
        for (int i = 0; i < PC_UI_CATEGORY_COUNT; i++)
            colors[i] = (PcUiCategoryColors){ accents[i][0], accents[i][1], PcUi_Mix(accents[i][0], PC_UI_PANEL, 0.62f),
                                              PcUi_Mix(accents[i][0], PC_UI_PANEL, 0.84f),
                                              PcUi_Mix(accents[i][0], PC_UI_PURE_WHITE, 0.55f) };
    }
    return &colors[category < PC_UI_CATEGORY_COUNT ? category : PC_UI_CATEGORY_VERSION];
}

static PcUiCategory currentCategory = PC_UI_CATEGORY_VERSION;
void PcUi_SetCategory(PcUiCategory category) {
    currentCategory = category < PC_UI_CATEGORY_COUNT ? category : PC_UI_CATEGORY_VERSION;
}
const PcUiCategoryColors *PcUi_Category(void) {
    return PcUi_CategoryColors(currentCategory);
}

u32 PcUi_TypeColor(u32 type) {
    static const u32 colors[] = {
        [TYPE_NORMAL] = 0xa8a38c, [TYPE_FIGHTING] = 0xc8503c, [TYPE_FLYING] = 0x8aa4ec,   [TYPE_POISON] = 0xa85cb4,
        [TYPE_GROUND] = 0xd0aa5a, [TYPE_ROCK] = 0xb09c58,     [TYPE_BUG] = 0xa0b830,      [TYPE_GHOST] = 0x7466ac,
        [TYPE_STEEL] = 0xa4a8c0,  [TYPE_FIRE] = 0xee6c34,     [TYPE_WATER] = 0x4a90e8,    [TYPE_GRASS] = 0x68b84c,
        [TYPE_ELECTRIC] = 0xf2c030, [TYPE_PSYCHIC] = 0xf0628c, [TYPE_ICE] = 0x7cd0dc,     [TYPE_DRAGON] = 0x6c58e4,
        [TYPE_DARK] = 0x6c5a4c,
    };
    return type < sizeof(colors) / sizeof(colors[0]) ? colors[type] : colors[TYPE_NORMAL];
}
