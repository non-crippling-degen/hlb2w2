#include <stdbool.h>
#include "ui_theme.h"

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

const PcUiRect PcUi_HeaderTitleBounds = { 118, 24, 251, 49 };
const PcUiRect PcUi_HeaderSectionBounds = { 443, 32, 180, 41 };

const PcUiTextStyle *PcUi_Style(PcUiTextRole role) {
    if ((unsigned)role >= PC_UI_TEXT_ROLE_COUNT)
        role = PC_UI_TEXT_BODY;
    return &textStyles[role];
}

static u32 Toward(u32 from, u32 to, float amount) {
    u32 color = 0;
    for (unsigned shift = 0; shift < 24; shift += 8) {
        float a = (from >> shift) & 255, b = (to >> shift) & 255;
        color |= (u32)(a + (b - a) * amount) << shift;
    }
    return color;
}

const PcUiCategoryColors *PcUi_CategoryColors(PcUiCategory category) {
    // The accent and the second colour of each; the rest follow from the accent
    static const u32 accents[PC_UI_CATEGORY_COUNT][2] = {
        [PC_UI_CATEGORY_VERSION] = { PC_UI_ACCENT, PC_UI_ACCENT_SECONDARY }, [PC_UI_CATEGORY_DEX] = { 0xe52c50, 0xff6b84 },
        [PC_UI_CATEGORY_PARTY] = { 0x2f6bff, 0x6f9dff },                     [PC_UI_CATEGORY_SUMMARY] = { 0x2f8bff, 0x00d8f0 },
        [PC_UI_CATEGORY_BAG] = { 0xffbd32, 0xffdc7a },                       [PC_UI_CATEGORY_TRAINER] = { 0x35e3ad, 0x8cf5d2 },
        [PC_UI_CATEGORY_MAIL] = { 0xff8a3d, 0xffb37a },                      [PC_UI_CATEGORY_BOX] = { 0x1fc7b6, 0x00d8f0 },
    };
    static PcUiCategoryColors colors[PC_UI_CATEGORY_COUNT];
    static bool made;
    if (!made) {
        made = true;
        for (int i = 0; i < PC_UI_CATEGORY_COUNT; i++)
            colors[i] = (PcUiCategoryColors){ accents[i][0], accents[i][1], Toward(accents[i][0], PC_UI_PANEL, 0.62f),
                                              Toward(accents[i][0], PC_UI_PANEL, 0.84f),
                                              Toward(accents[i][0], PC_UI_PURE_WHITE, 0.55f) };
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
