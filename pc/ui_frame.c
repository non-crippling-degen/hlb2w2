#include "ui_space.h"
#include "ui_frame.h"
#include "settings.h"
#include "gfl/key.h"
#include "ui_components.h"
#include "ui_widgets.h"

// One of the four shapes of a pad that has shapes for letters, in the middle of its round mark: lines three pixels
// thick, the slanted ones in steps.
static void PadShape(char shape, float x, float y) {
    const float size = 14, line = 3;
    const u32 color = PC_UI_WHITE;
    x += (PC_UI_KEY_HEIGHT - size) / 2;
    y += (PC_UI_KEY_HEIGHT - size) / 2;
    if (shape == 3 || shape == 2) {
        // The circle is the square with its corners left open
        float inset = shape == 2 ? line : 0;
        PcUi_Fill(x + inset, y, size - 2 * inset, line, -0.62f, color, 1);
        PcUi_Fill(x + inset, y + size - line, size - 2 * inset, line, -0.62f, color, 1);
        PcUi_Fill(x, y + inset, line, size - 2 * inset, -0.62f, color, 1);
        PcUi_Fill(x + size - line, y + inset, line, size - 2 * inset, -0.62f, color, 1);
        return;
    }
    for (unsigned i = 0; i < 6; i++) {
        float step = i * (size - line) / 5;
        if (shape == 1) {
            PcUi_Fill(x + step, y + step, line, line, -0.62f, color, 1);
            PcUi_Fill(x + size - line - step, y + step, line, line, -0.62f, color, 1);
        } else {
            // The triangle's two sides rise to its point over its base
            PcUi_Fill(x + step / 2, y + size - line - step, line, line, -0.62f, color, 1);
            PcUi_Fill(x + size - line - step / 2, y + size - line - step, line, line, -0.62f, color, 1);
        }
    }
    if (shape == 4)
        PcUi_Fill(x, y + size - line, size, line, -0.62f, color, 1);
}

// How wide a hint is: its key, or the pad's round mark for the button when the controller is in use, and its label
static float HintWidth(Font *font, const char *label, float keyWidth, u16 button) {
    if (PcSettings_UsingController() && PcSettings_ControllerMark(button))
        keyWidth = PC_UI_KEY_HEIGHT;
    return keyWidth + PC_UI_KEY_GAP + PcUi_RoleLabelWidth(font, label, PC_UI_TEXT_KEY_HINT);
}
// The label of a hint, its capitals centred on the middle of its key
static void HintLabel(Font *font, const char *label, float x, float centerY) {
    float scale = PcUi_Style(PC_UI_TEXT_KEY_HINT)->scale;
    float top = PcUi_RoleLineTop(font, PC_UI_TEXT_KEY_HINT, scale, centerY);
    PcUi_RoleLabel(font, label, x, top, x + PcUi_RoleLabelWidth(font, label, PC_UI_TEXT_KEY_HINT) + 2,
                   top + 16 * scale + 1, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_KEY_HINT);
}

float PcUiFrame_KeyHintAt(Font *font, const char *key, const char *label, float left, float centerY, float keyWidth,
                          u16 button) {
    // With the controller in use the key gives way to the pad's own button, in a round mark
    const char *mark = PcSettings_UsingController() ? PcSettings_ControllerMark(button) : NULL;
    if (mark) {
        key = mark;
        keyWidth = PC_UI_KEY_HEIGHT;
    }
    float right = left + HintWidth(font, label, keyWidth, button);
    float top = centerY - PC_UI_KEY_HEIGHT / 2;
    PcMenuSkin_Add(PC_BATTLE_KEY, left, top, keyWidth, PC_UI_KEY_HEIGHT, mark ? 5 : 0);
    if (mark && mark[0] >= 1 && mark[0] <= 4)
        PadShape(mark[0], left, top);
    else
        PcUi_BoxLabel(font, key, (PcUiRect){ left, top, keyWidth, PC_UI_KEY_HEIGHT }, PC_UI_SPACE_XS,
                      PC_UI_DEFAULT_COLOR, PC_UI_TEXT_KEY_HINT);
    HintLabel(font, label, left + keyWidth + PC_UI_KEY_GAP, centerY);
    PcUi_Control((PcUiShape){ .rect = { left, top, right - left, PC_UI_KEY_HEIGHT } },
                 (PcUiAction){ PC_UI_ACTION_KEY, button });
    return right;
}

float PcUiFrame_KeyHint(Font *font, const char *key, const char *label, float right, float centerY, float keyWidth,
                        u16 button) {
    float left = right - HintWidth(font, label, keyWidth, button);
    PcUiFrame_KeyHintAt(font, key, label, left, centerY, keyWidth, button);
    return left;
}

static float ButtonKeyWidth(Font *font, const char *key) {
    float width = PcUi_RoleLabelWidth(font, key, PC_UI_TEXT_KEY_HINT) + 2 * PC_UI_SPACE_SM;
    return SDL_max(width, (float)PC_UI_KEY_HEIGHT);
}
float PcUiFrame_ButtonHintAt(Font *font, u16 button, const char *label, float left, float centerY) {
    const char *key = PcSettings_KeyLabel(button);
    return PcUiFrame_KeyHintAt(font, key, label, left, centerY, ButtonKeyWidth(font, key), button);
}
float PcUiFrame_ButtonHint(Font *font, u16 button, const char *label, float right, float centerY) {
    const char *key = PcSettings_KeyLabel(button);
    return PcUiFrame_KeyHint(font, key, label, right, centerY, ButtonKeyWidth(font, key), button);
}

// The arrows a hint shows: all four, or the two of one line
static float ArrowsHintAt(Font *font, const char *label, float left, float centerY, unsigned first, unsigned count) {
    static const u16 buttons[] = { PAD_KEY_UP, PAD_KEY_DOWN, PAD_KEY_LEFT, PAD_KEY_RIGHT };
    // With the controller in use the arrow keys give way to one picture of its D-pad
    bool pad = PcSettings_UsingController();
    float groupWidth = pad ? PC_UI_KEY_HEIGHT : (count - 1) * PC_UI_KEY_STEP + PC_UI_KEY_WIDTH;
    float top = centerY - PC_UI_KEY_HEIGHT / 2;
    if (pad)
        PcMenuSkin_Add(PC_BATTLE_KEY, left, top, PC_UI_KEY_HEIGHT, PC_UI_KEY_HEIGHT, 6);
    for (u32 i = 0; i < count && !pad; i++) {
        PcUi_SkinControl(PC_BATTLE_KEY, (PcUiRect){ left + i * PC_UI_KEY_STEP, top, PC_UI_KEY_WIDTH, PC_UI_KEY_HEIGHT },
                         first + i + 1, (PcUiAction){ PC_UI_ACTION_KEY, buttons[first + i] });
    }
    HintLabel(font, label, left + groupWidth + PC_UI_KEY_GAP, centerY);
    return left + groupWidth + PC_UI_KEY_GAP + PcUi_RoleLabelWidth(font, label, PC_UI_TEXT_KEY_HINT);
}
float PcUiFrame_DirectionHintAt(Font *font, const char *label, float left, float centerY) {
    return ArrowsHintAt(font, label, left, centerY, 0, 4);
}
float PcUiFrame_SidewaysHintAt(Font *font, const char *label, float left, float centerY) {
    return ArrowsHintAt(font, label, left, centerY, 2, 2);
}
float PcUiFrame_DirectionHint(Font *font, const char *label, float right, float centerY) {
    float groupWidth = PcSettings_UsingController() ? PC_UI_KEY_HEIGHT : 3 * PC_UI_KEY_STEP + PC_UI_KEY_WIDTH;
    float left = right - groupWidth - PC_UI_KEY_GAP - PcUi_RoleLabelWidth(font, label, PC_UI_TEXT_KEY_HINT);
    PcUiFrame_DirectionHintAt(font, label, left, centerY);
    return left;
}

void PcUiFrame_Header(Font *font, const char *title, const char *section) {
    PcUiRect rect = PcUi_HeaderTitleBounds;
    PcUi_RoleLabel(font, title, rect.x, rect.y, rect.x + rect.width, rect.y + rect.height, PC_UI_DEFAULT_COLOR,
                   PC_UI_TEXT_SCREEN_TITLE);
    if (section) {
        rect = PcUi_HeaderSectionBounds;
        PcUi_RoleCenteredLabel(font, section, rect.x, rect.y, rect.x + rect.width, rect.y + rect.height,
                               PC_UI_DEFAULT_COLOR, PC_UI_TEXT_SECTION);
    }
}

void PcUiFrame_Footer(Font *font, const char *hint, const char *action, bool browse, bool enabled) {
    // The keys stand at the left, as on every screen; what the screen says about itself is at the right
    float x = PC_UI_FOOTER_HINT_LEFT;
    const float center = PC_UI_FOOTER_HINT_CENTER;
    if (browse)
        x = PcUiFrame_DirectionHintAt(font, "Browse", x, center) + PC_UI_KEY_GROUP_GAP;
    if (enabled) {
        x = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_A, action, x, center) + PC_UI_KEY_GROUP_GAP;
        x = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_B, "Back", x, center) + PC_UI_KEY_GROUP_GAP;
    }
    float scale = PcUi_Style(PC_UI_TEXT_KEY_HINT)->scale;
    float top = PcUi_RoleLineTop(font, PC_UI_TEXT_KEY_HINT, scale, center);
    PcUi_RightLabel(font, hint, x, top, PC_UI_WIDTH - PC_UI_FOOTER_HINT_LEFT, top + 16 * scale + 1, PC_UI_MUTED,
                    PC_UI_TEXT_KEY_HINT);
}

void PcUiFrame_Draw(Font *font, PcMenuSkinAsset body, const char *title, const char *section, const char *hint) {
    PcMenuSkin_Add(PC_MENU_HEADER, 0, 0, PC_UI_WIDTH, PC_UI_HEADER_HEIGHT, 0);
    PcMenuSkin_Add(body, 0, PC_UI_HEADER_HEIGHT, PC_UI_WIDTH, PC_UI_BODY_HEIGHT, 0);
    PcMenuSkin_Add(PC_MENU_FOOTER, 0, PC_UI_FOOTER_BAR_TOP, PC_UI_WIDTH, PC_UI_FOOTER_BAR_HEIGHT, 0);
    PcUiFrame_Header(font, title, section);
    PcUiFrame_Footer(font, hint, "Select", false, true);
}

PcUiMenuFrame PcUiFrame_MenuLayout(void) {
    PcUiMenuFrame frame;
    frame.panel = (PcUiRect){ PC_UI_MENU_PANEL_LEFT, PC_UI_MENU_PANEL_TOP, PC_UI_MENU_PANEL_WIDTH, PC_UI_MENU_PANEL_HEIGHT };
    frame.header = (PcUiRect){ frame.panel.x, frame.panel.y, frame.panel.width, PC_UI_MENU_HEADER };
    float top = frame.panel.y + PC_UI_MENU_HEADER + 2 + PC_UI_SPACE_MD;
    frame.content = (PcUiRect){ frame.panel.x + PC_UI_MENU_PADDING, top, frame.panel.width - 2 * PC_UI_MENU_PADDING,
                                frame.panel.y + frame.panel.height - PC_UI_MENU_PADDING - top };
    frame.left = (PcUiRect){ frame.content.x, top, PC_UI_MENU_LEFT_WIDTH, frame.content.height };
    frame.right = (PcUiRect){ frame.content.x + PC_UI_MENU_LEFT_WIDTH + PC_UI_SPACE_LG, top, PC_UI_MENU_RIGHT_WIDTH,
                              frame.content.height };
    return frame;
}

PcUiMenuFrame PcUiFrame_Panel(Font *font, const char *title, const char *section, const char *counter, u32 accent,
                              const char *hint) {
    PcUiMenuFrame frame = PcUiFrame_MenuLayout();
    // The footer's strip is the one picture: being the frame's first, it also clears the whole scene to the canvas,
    // whatever the window's shape, so nothing of the game shows round a menu
    float bounds[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, bounds);
    PcMenuSkin_Add(PC_MENU_FOOTER, bounds[0], PC_UI_FOOTER_BAR_TOP, bounds[2] - bounds[0], PC_UI_FOOTER_BAR_HEIGHT, 0);
    // The panel: a stroke of 2, a highlight of 1 inside it, corners cut by 10
    const PcUiRect p = frame.panel;
    PcUi_CutPanel(p.x, p.y, p.width, p.height, 10, PC_UI_PANEL, 1, PC_UI_BORDER, 2, -0.32f);
    PcUi_CutPanel(p.x + 2, p.y + 2, p.width - 4, p.height - 4, 9, PC_UI_PANEL, 1, PC_UI_PANEL_LINE, 1, -0.33f);
    // The header, 48 high, and its divider of 2 in the category's colour
    PcUi_CutPanel(p.x + 3, p.y + 3, p.width - 6, PC_UI_MENU_HEADER - 3, 8, PC_UI_PANEL_RAISED, 1, PC_UI_PANEL_RAISED, 0, -0.34f);
    PcUi_Fill(p.x + 3, p.y + PC_UI_MENU_HEADER, p.width - 6, 2, -0.35f, accent, 1);
    PcUi_Fill(p.x + PC_UI_MENU_PADDING, p.y + 12, 4, PC_UI_MENU_HEADER - 24, -0.36f, accent, 1);
    float middle = p.y + PC_UI_MENU_HEADER / 2.0f;
    float titleScale = PcUi_Style(PC_UI_TEXT_SCREEN_TITLE)->scale;
    float titleTop = PcUi_RoleLineTop(font, PC_UI_TEXT_SCREEN_TITLE, titleScale, middle);
    float titleLeft = p.x + PC_UI_MENU_PADDING + 4 + PC_UI_SPACE_MD;
    PcUi_RoleLabel(font, title, titleLeft, titleTop, p.x + 520, titleTop + 16 * titleScale + 1, PC_UI_WHITE,
                   PC_UI_TEXT_SCREEN_TITLE);
    if (section) {
        float scale = PcUi_Style(PC_UI_TEXT_LABEL)->scale, top = PcUi_RoleLineTop(font, PC_UI_TEXT_LABEL, scale, middle);
        float left = titleLeft + PcUi_RoleLabelWidth(font, title, PC_UI_TEXT_SCREEN_TITLE) + PC_UI_SPACE_LG;
        PcUi_RoleLabel(font, section, left, top, p.x + 760, top + 16 * scale + 1, PC_UI_MUTED, PC_UI_TEXT_LABEL);
    }
    if (counter) {
        float scale = PcUi_Style(PC_UI_TEXT_VALUE)->scale, top = PcUi_RoleLineTop(font, PC_UI_TEXT_VALUE, scale, middle);
        PcUi_RightLabel(font, counter, p.x + 760, top, p.x + p.width - PC_UI_MENU_PADDING, top + 16 * scale + 1, PC_UI_WHITE,
                        PC_UI_TEXT_VALUE);
    }
    if (hint)
        PcUiFrame_Footer(font, hint, "Select", false, true);
    return frame;
}

void PcUiFrame_SubPanel(PcUiRect rect) {
    PcUi_CutPanel(rect.x, rect.y, rect.width, rect.height, 6, PC_UI_PANEL_RAISED, 1, PC_UI_PANEL_LINE, 1, -0.36f);
}
