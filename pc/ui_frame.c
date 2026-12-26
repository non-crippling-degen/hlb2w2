#include <string.h>
#include "gx_backend.h"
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

// One keycap, or the pad's mark for the button while a controller is in use, with its text or shape
static void KeyCap(Font *font, const char *key, float left, float centerY, float width, u16 button) {
    const char *mark = PcSettings_UsingController() ? PcSettings_ControllerMark(button) : NULL;
    const float top = centerY - PC_UI_KEY_HEIGHT / 2;
    PcMenuSkin_Add(PC_BATTLE_KEY, left, top, width, PC_UI_KEY_HEIGHT, mark ? 5 : 0);
    if (mark && mark[0] >= 1 && mark[0] <= 4)
        PadShape(mark[0], left, top);
    else
        PcUi_BoxLabel(font, mark ? mark : key, (PcUiRect){ left, top, width, PC_UI_KEY_HEIGHT }, PC_UI_SPACE_XS, PC_UI_DEFAULT_COLOR,
                      PC_UI_TEXT_KEY_HINT);
}

float PcUiFrame_KeyHintAt(Font *font, const char *key, const char *label, float left, float centerY, float keyWidth,
                          u16 button) {
    // With the controller in use the key gives way to the pad's own button, in a round mark
    if (PcSettings_UsingController() && PcSettings_ControllerMark(button))
        keyWidth = PC_UI_KEY_HEIGHT;
    float right = left + HintWidth(font, label, keyWidth, button);
    float top = centerY - PC_UI_KEY_HEIGHT / 2;
    KeyCap(font, key, left, centerY, keyWidth, button);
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

float PcUiFrame_ButtonCap(Font *font, u16 button, const char *label, float left, float centerY) {
    // Shapes, not the footer's picture of a key: a panel would cover that
    const char *mark = PcSettings_UsingController() ? PcSettings_ControllerMark(button) : NULL;
    const char *key = mark ? mark : PcUi_MenuKeyLabel(button);
    const float width = mark ? (float)PC_UI_KEY_HEIGHT : ButtonKeyWidth(font, key), top = centerY - PC_UI_KEY_HEIGHT / 2;
    PcUi_CutPanel(left, top, width, PC_UI_KEY_HEIGHT, 3, PC_UI_BUTTON, 1, PC_UI_MUTED, 1, -0.48f);
    if (mark && mark[0] >= 1 && mark[0] <= 4)
        PadShape(mark[0], left, top);
    else
        PcUi_BoxLabel(font, key, (PcUiRect){ left, top, width, PC_UI_KEY_HEIGHT }, PC_UI_SPACE_XS, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_KEY_HINT);
    if (!label)
        return left + width;
    HintLabel(font, label, left + width + PC_UI_KEY_GAP, centerY);
    return left + width + PC_UI_KEY_GAP + PcUi_RoleLabelWidth(font, label, PC_UI_TEXT_KEY_HINT);
}

float PcUiFrame_ReadOnKey(Font *font, u16 button, float right, float centerY, bool light) {
    enum { HEIGHT = 32, TRAVEL = 4 };
    const char *mark = PcSettings_UsingController() ? PcSettings_ControllerMark(button) : NULL;
    const char *key = mark ? mark : PcSettings_KeyLabel(button);
    const bool shape = mark && mark[0] >= 1 && mark[0] <= 4;
    const float width = shape ? (float)HEIGHT : SDL_max(PcUi_RoleLabelWidth(font, key, PC_UI_TEXT_KEY_HINT) + 2 * PC_UI_SPACE_MD, (float)HEIGHT);
    const float left = right - width, top = centerY - (HEIGHT + TRAVEL) / 2.0f, down = PcUi_Blink(500) ? 0 : TRAVEL;
    PcUi_CutPanel(left, top + TRAVEL, width, HEIGHT, 6, light ? PC_UI_SYSTEM_SHADOW : PC_UI_DIALOGUE_SHADOW, 1, light ? PC_UI_SYSTEM_SHADOW : PC_UI_DIALOGUE_SHADOW, 1, -0.47f);
    PcUi_CutPanel(left, top + down, width, HEIGHT, 6, PC_UI_DIALOGUE_INK, 1, light ? PC_UI_SYSTEM_INK : PC_UI_SPEECH_BORDER, 2, -0.48f);
    if (shape)
        PadShape(mark[0], left + (HEIGHT - PC_UI_KEY_HEIGHT) / 2.0f, top + down + (HEIGHT - PC_UI_KEY_HEIGHT) / 2.0f);
    else
        PcUi_BoxLabel(font, key, (PcUiRect){ left, top + down, width, HEIGHT }, PC_UI_SPACE_XS, PC_UI_WHITE, PC_UI_TEXT_KEY_HINT);
    return left;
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
// The pad button a name in braces stands for, or 0. A hint names the game's buttons ("{A}", "{L}/{R}", "{START}");
// what is shown is the key bound to each now, or the controller's own mark for it while a controller is in use.
// A key written bare ("Tab", "V", "T") is one of the host's own, which no binding changes.
static u16 HintButton(const char *key, size_t length) {
    static const struct {
        const char *name;
        u16 button;
    } keys[] = { { "A", PAD_BUTTON_A }, { "B", PAD_BUTTON_B }, { "X", PAD_BUTTON_X }, { "Y", PAD_BUTTON_Y },
                 { "L", PAD_BUTTON_L }, { "R", PAD_BUTTON_R }, { "START", PAD_BUTTON_START }, { "SELECT", PAD_BUTTON_SELECT } };
    for (u32 i = 0; i < SDL_arraysize(keys); i++)
        if (SDL_strlen(keys[i].name) == length && !SDL_strncmp(keys[i].name, key, length))
            return keys[i].button;
    return 0;
}
static const char *HintName(u16 button) {
    if (PcSettings_UsingController()) {
        // The pad's own mark where it is a letter; a pad of shapes is named by the game's button
        static const char *const names[] = { "A", "B", "Select", "Start", "", "", "", "", "R", "L", "X", "Y" };
        const char *mark = PcSettings_ControllerMark(button);
        if (mark && (unsigned char)mark[0] >= 0x20)
            return mark;
        for (u32 bit = 0; bit < SDL_arraysize(names); bit++)
            if (button == (1u << bit))
                return names[bit];
    }
    // Footers and panel hints belong to menus: the key that gives the button there
    return PcUi_MenuKeyLabel(button);
}

// Words with buttons in braces, as "{A}: Choose" or "{L}/{R}: Page", with what is bound now in their place. The result
// is good until four more have been asked for.
const char *PcUi_Hint(const char *words) {
    static char buffers[4][160];
    static unsigned next;
    char *out = buffers[next++ % 4];
    size_t length = 0;
    for (const char *p = words; *p && length + 1 < sizeof(buffers[0]);) {
        const char *close = *p == '{' ? SDL_strchr(p, '}') : NULL;
        u16 button = close ? HintButton(p + 1, (size_t)(close - p - 1)) : 0;
        if (button) {
            length += SDL_strlcpy(out + length, HintName(button), sizeof(buffers[0]) - length);
            length = SDL_min(length, sizeof(buffers[0]) - 1);
            p = close + 1;
        } else
            out[length++] = *p++;
    }
    out[length] = 0;
    return out;
}

// The footer stands on the foot of the window, whatever its shape, and its hints start at the window's left edge: how
// far below its place in the 16:9 frame that is, and where the hints go. A group held to an edge is there already.
float PcUiFrame_FooterDrop(void) {
    float bounds[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PcUiSpace_Current(), bounds);
    return SDL_max(bounds[3] - PC_UI_HEIGHT, 0.0f);
}
float PcUiFrame_FooterCenter(void) {
    return PC_UI_FOOTER_HINT_CENTER + PcUiFrame_FooterDrop();
}
float PcUiFrame_FooterLeft(void) {
    float bounds[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PcUiSpace_Current(), bounds);
    return bounds[0] + PC_UI_FOOTER_HINT_LEFT;
}

// A footer too narrow for all its groups says so: a mark where the next would stand, and one line in the log for
// each such footer (a layout check), so that none is dropped unnoticed
static void FooterOverflow(Font *font, const char *hint, float x, float center) {
    static const char *reported[16];
    static unsigned count;
    float scale = PcUi_Style(PC_UI_TEXT_KEY_HINT)->scale, top = PcUi_RoleLineTop(font, PC_UI_TEXT_KEY_HINT, scale, center);
    PcUi_RoleLabel(font, "...", x, top, x + 40, top + 16 * scale + 1, PC_UI_MUTED, PC_UI_TEXT_KEY_HINT);
    for (unsigned i = 0; i < count; i++)
        if (reported[i] == hint)
            return;
    if (count < SDL_arraysize(reported))
        reported[count++] = hint;
    SDL_Log("Layout check: the footer has no room for all of \"%s\"", hint);
}

// One entry of a footer's words: its keys, each of which has a cap, and what they do
enum { ENTRY_KEYS = 6 };
typedef struct {
    struct {
        char name[24];
        u16 button;
        // 1 to 4: a picture of an arrow (up, down, left, right); 5: the pad's cross
        u32 picture;
        float width;
    } keys[ENTRY_KEYS];
    u32 count;
    float width;
} FooterKeys;

static void AddKey(Font *font, FooterKeys *entry, const char *name, u16 button, u32 picture) {
    if (entry->count == ENTRY_KEYS)
        return;
    const bool marked = !picture && button && PcSettings_UsingController() && PcSettings_ControllerMark(button);
    const float width = picture || marked ? (float)PC_UI_KEY_HEIGHT : ButtonKeyWidth(font, name);
    SDL_strlcpy(entry->keys[entry->count].name, name, sizeof(entry->keys[0].name));
    entry->keys[entry->count].button = button;
    entry->keys[entry->count].picture = picture;
    entry->keys[entry->count++].width = width;
    entry->width += width + (entry->count > 1 ? PC_UI_KEY_STEP - PC_UI_KEY_WIDTH : 0);
}

// Up, down, left and right as pictures; one cross for any of them while a controller is in use
static bool AddArrows(Font *font, FooterKeys *entry, const char *name) {
    static const char *const names[] = { "Up", "Down", "Left", "Right" };
    static const u16 buttons[] = { PAD_KEY_UP, PAD_KEY_DOWN, PAD_KEY_LEFT, PAD_KEY_RIGHT };
    const bool all = !SDL_strcmp(name, "Arrows");
    bool found = false;
    for (u32 i = 0; i < SDL_arraysize(names); i++) {
        if (!all && SDL_strcmp(name, names[i]))
            continue;
        found = true;
        if (!PcSettings_UsingController())
            AddKey(font, entry, "", buttons[i], i + 1);
        else if (!entry->count || entry->keys[entry->count - 1].picture != 5)
            AddKey(font, entry, "", 0, 5);
    }
    return found;
}

static float DrawKeys(Font *font, const FooterKeys *entry, const char *label, float left, float center) {
    const float top = center - PC_UI_KEY_HEIGHT / 2;
    for (u32 i = 0; i < entry->count; i++) {
        const PcUiRect rect = { left, top, entry->keys[i].width, PC_UI_KEY_HEIGHT };
        if (entry->keys[i].picture)
            PcMenuSkin_Add(PC_BATTLE_KEY, left, top, rect.width, rect.height, entry->keys[i].picture == 5 ? 6 : entry->keys[i].picture);
        else
            KeyCap(font, entry->keys[i].name, left, center, rect.width, entry->keys[i].button);
        if (entry->keys[i].button)
            PcUi_Control((PcUiShape){ .rect = rect }, (PcUiAction){ PC_UI_ACTION_KEY, entry->keys[i].button });
        left += rect.width + PC_UI_KEY_STEP - PC_UI_KEY_WIDTH;
    }
    left += PC_UI_KEY_GAP - (PC_UI_KEY_STEP - PC_UI_KEY_WIDTH);
    HintLabel(font, label, left, center);
    const float width = PcUi_RoleLabelWidth(font, label, PC_UI_TEXT_KEY_HINT);
    // One key: its words take the click too
    if (entry->count == 1 && entry->keys[0].button)
        PcUi_Control((PcUiShape){ .rect = { left, top, width, PC_UI_KEY_HEIGHT } }, (PcUiAction){ PC_UI_ACTION_KEY, entry->keys[0].button });
    return left + width;
}

void PcUiFrame_Footer(Font *font, const char *hint, const char *action, bool browse, bool enabled) {
    // Every group stands at the left, one after another: the arrows, the confirming key and the one that goes back,
    // then what else the screen takes. The screen's own words name the default keys ("Q/W: Page   T: Sort"); each
    // is shown with the key or button bound now. What only repeats the first groups is left out, and so is a key
    // the controller in use has no button for.
    float x = PcUiFrame_FooterLeft();
    float bounds[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PcUiSpace_Current(), bounds);
    const float center = PcUiFrame_FooterCenter(), limit = bounds[2] - PC_UI_FOOTER_HINT_LEFT;
    if (browse)
        x = PcUiFrame_DirectionHintAt(font, "Browse", x, center) + PC_UI_KEY_GROUP_GAP;
    if (enabled) {
        x = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_A, action, x, center) + PC_UI_KEY_GROUP_GAP;
        x = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_B, "Back", x, center) + PC_UI_KEY_GROUP_GAP;
    }
    bool pad = PcSettings_UsingController();
    for (const char *p = hint; p && *p;) {
        // One entry: up to two spaces in a row, or the end
        const char *end = SDL_strstr(p, "  ");
        size_t size = end ? (size_t)(end - p) : SDL_strlen(p);
        char entry[96];
        FooterKeys keys = { 0 };
        SDL_strlcpy(entry, p, SDL_min(size + 1, sizeof(entry)));
        p = end ? end + strspn(end, " ") : NULL;
        char *colon = SDL_strstr(entry, ": ");
        const char *label = colon ? colon + 2 : entry;
        bool shown = true, bound = false;
        if (colon) {
            *colon = 0;
            // The keys, each replaced by what is bound; "or" and "/" stand between them
            for (char *key = entry; *key;) {
                // A "/" where a key should begin is that key itself (the Pokédex's search)
                size_t run = *key == '/' ? 1 : strcspn(key, "/ ");
                bool braced = key[0] == '{' && run > 2 && key[run - 1] == '}';
                u16 button = braced ? HintButton(key + 1, run - 2) : 0;
                if (button) {
                    AddKey(font, &keys, HintName(button), button, 0);
                    bound = true;
                    // The confirming key and the one that goes back are the first groups already
                    if (enabled && (button == PAD_BUTTON_A || button == PAD_BUTTON_B))
                        shown = false;
                } else if (run != 2 || SDL_strncmp(key, "or", 2)) {
                    char name[24];
                    SDL_strlcpy(name, key, SDL_min(run + 1, sizeof(name)));
                    if (AddArrows(font, &keys, name))
                        bound = true;
                    else
                        AddKey(font, &keys, name, 0, 0);
                    if (browse && (!SDL_strcmp(name, "Arrows")))
                        shown = false;
                }
                key += run;
                key += strspn(key, "/ ");
            }
            // A key of the keyboard alone means nothing to a controller
            if (pad && !bound)
                shown = false;
        }
        if (!shown)
            continue;
        if (colon) {
            if (x + keys.width + PC_UI_KEY_GAP + PcUi_RoleLabelWidth(font, label, PC_UI_TEXT_KEY_HINT) > limit) {
                FooterOverflow(font, hint, x, center);
                break;
            }
            x = DrawKeys(font, &keys, label, x, center) + PC_UI_KEY_GROUP_GAP;
        } else {
            float scale = PcUi_Style(PC_UI_TEXT_KEY_HINT)->scale, top = PcUi_RoleLineTop(font, PC_UI_TEXT_KEY_HINT, scale, center);
            float width = PcUi_RoleLabelWidth(font, label, PC_UI_TEXT_KEY_HINT);
            if (x + width > limit) {
                FooterOverflow(font, hint, x, center);
                break;
            }
            PcUi_RoleLabel(font, label, x, top, limit, top + 16 * scale + 1, PC_UI_MUTED, PC_UI_TEXT_KEY_HINT);
            x += width + PC_UI_KEY_GROUP_GAP;
        }
    }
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

// A surface in two tones with a thin light along its upper inside edge: the depth the port's panels have, made
// here and not painted
static void Shade(PcUiRect rect, float inset, float depth) {
    PcUi_Fill(rect.x + inset, rect.y + inset, rect.width - 2 * inset, (rect.height - 2 * inset) * 0.46f, depth, PC_UI_PURE_WHITE, 0.028f);
    PcUi_Fill(rect.x + inset + 8, rect.y + inset, rect.width - 2 * inset - 8, 1, depth - 0.001f, PC_UI_PURE_WHITE, 0.11f);
    PcUi_Fill(rect.x + inset, rect.y + inset + 8, 1, rect.height - 2 * inset - 16, depth - 0.001f, PC_UI_PURE_WHITE, 0.05f);
    PcUi_Fill(rect.x + inset, rect.y + rect.height - inset - 2, rect.width - 2 * inset - 8, 2, depth - 0.001f, PC_UI_PURE_BLACK, 0.22f);
}

void PcUiFrame_FooterStrip(void) {
    float bounds[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, bounds);
    PcMenuSkin_Add(PC_MENU_FOOTER, bounds[0], PC_UI_FOOTER_BAR_TOP + PcUiFrame_FooterDrop(), bounds[2] - bounds[0],
                   PC_UI_FOOTER_BAR_HEIGHT, 0);
}

// Section 17's motion of a full-screen menu. The screens draw as if nothing moved, and what they drew is moved and
// veiled when the tick's drawing is done: hit shapes and input are never touched by it.
enum { KEPT_VERTICES = 16384 };
static struct {
    const char *title;
    // When the menu came up, when its page last turned, and when it went; 0 for never
    Uint64 opened, turned, closed;
    bool drawn, wasDrawn, paged;
    unsigned page;
    PcUiRect pageArea;
    // The menu's last picture, which goes on while it closes: its screen is no longer there to draw it
    PcGxVertex vertices[KEPT_VERTICES];
    PcMenuSkinLayer layers[SDL_arraysize(PcGx.menu_layers)];
    u32 vertexCount, layerCount, firstVertex;
} motion;

void PcUiFrame_Opens(const char *title) {
    if (!motion.wasDrawn || !motion.title || SDL_strcmp(motion.title, title)) {
        motion.opened = SDL_GetTicks();
        motion.turned = 0;
        motion.paged = false;
    }
    motion.title = title;
    motion.drawn = true;
    motion.firstVertex = PcGx.vertex_count;
}

void PcUiFrame_Page(unsigned page, PcUiRect area) {
    // A page turned while the last one is still coming in does not start over: held keys never keep a page dark
    if (motion.paged && page != motion.page && PcUi_Ease(motion.turned, PC_UI_MOTION_SCREEN) >= 1)
        motion.turned = SDL_GetTicks();
    motion.paged = true;
    motion.page = page;
    motion.pageArea = area;
}

// Everything drawn for the menu but its footer, down by this many logical pixels
static void Sink(u32 firstVertex, float distance) {
    const PcUiSpace *space = PcUiSpace_Get();
    const float footer = PC_UI_FOOTER_BAR_TOP + PcUiFrame_FooterDrop();
    float x, top, sunk, limit;
    PcUiSpace_ToClip(space, PC_UI_ANCHOR_FRAME, 0, 0, &x, &top);
    PcUiSpace_ToClip(space, PC_UI_ANCHOR_FRAME, 0, distance, &x, &sunk);
    PcUiSpace_ToClip(space, PC_UI_ANCHOR_FRAME, 0, footer, &x, &limit);
    for (u32 i = firstVertex; i + 2 < PcGx.vertex_count; i += 3) {
        PcGxVertex *v = &PcGx.vertices[i];
        if (!(v->polygon & PC_GX_POLYGON_UI) || SDL_max(v[0].clip[1], SDL_max(v[1].clip[1], v[2].clip[1])) <= limit + 0.0001f)
            continue;
        for (u32 corner = 0; corner < 3; corner++)
            v[corner].clip[1] += sunk - top;
    }
    for (u32 i = 0; i < PcGx.menu_layer_count; i++)
        if (PcGx.menu_layers[i].y < footer)
            PcGx.menu_layers[i].y += distance;
}

static void Veil(PcUiRect area, u32 color, float alpha) {
    if (alpha > 0)
        PcUi_Fill(area.x, area.y, area.width, area.height, -0.69f, color, alpha);
}

void PcUiFrame_EndFrame(void) {
    float bounds[4];
    PcUiSpace_Anchor(PC_UI_ANCHOR_FRAME);
    PcUi_Origin(0, 0);
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, bounds);
    const PcUiRect scene = { bounds[0], bounds[1], bounds[2] - bounds[0], bounds[3] - bounds[1] };
    if (motion.drawn) {
        motion.closed = 0;
        // Only what is drawn from the port's own pictures is kept: the game's are its own to put away
        motion.vertexCount = 0;
        u32 first = 0, run = 0;
        for (u32 i = 0; i + 2 < PcGx.vertex_count && motion.vertexCount + run + 3 <= KEPT_VERTICES; i += 3) {
            if (i == motion.firstVertex)
                first = motion.vertexCount + run;
            if ((PcGx.vertices[i].polygon & PC_GX_POLYGON_UI_TEXTURE) && (PcGx.vertices[i].polygon & PC_GX_POLYGON_UI)) {
                run += 3;
                if (i + 5 < PcGx.vertex_count && motion.vertexCount + run + 3 <= KEPT_VERTICES)
                    continue;
                i += 3;
            }
            // Those in a row go in one piece
            SDL_memcpy(&motion.vertices[motion.vertexCount], &PcGx.vertices[i - run], run * sizeof(PcGxVertex));
            motion.vertexCount += run;
            run = 0;
        }
        motion.layerCount = PcGx.menu_layer_count;
        SDL_memcpy(motion.layers, PcGx.menu_layers, motion.layerCount * sizeof(motion.layers[0]));
        const float opening = PcUi_Ease(motion.opened, PC_UI_MOTION_MENU_OPEN);
        if (opening < 1)
            Sink(motion.firstVertex, (1 - opening) * PC_UI_MOTION_TRAVEL);
        motion.firstVertex = first;
        if (motion.paged)
            Veil(motion.pageArea, PC_UI_PANEL, 1 - PcUi_Ease(motion.turned, PC_UI_MOTION_SCREEN));
        Veil(scene, PC_UI_CANVAS, 1 - opening);
    } else {
        if (motion.wasDrawn)
            motion.closed = SDL_GetTicks();
        // The game puts its menu away at once and is dark for longer than this takes; whatever the port draws next
        // ends it
        const float closing = PcUi_Ease(motion.closed, PC_UI_MOTION_MENU_CLOSE);
        if (PcUi_Started() || closing >= 1)
            motion.closed = 0;
        if (motion.closed) {
            PcGx.composite_scene = false;
            PcGx.battle_ui = false;
            PcGx.vertex_count = motion.vertexCount;
            SDL_memcpy(PcGx.vertices, motion.vertices, motion.vertexCount * sizeof(PcGxVertex));
            PcGx.menu_layer_count = motion.layerCount;
            SDL_memcpy(PcGx.menu_layers, motion.layers, motion.layerCount * sizeof(motion.layers[0]));
            Sink(motion.firstVertex, closing * PC_UI_MOTION_TRAVEL);
            Veil(scene, PC_UI_CANVAS, closing);
        }
    }
    motion.wasDrawn = motion.drawn;
    motion.drawn = false;
}

PcUiMenuFrame PcUiFrame_Panel(Font *font, const char *title, const char *section, const char *counter,
                              PcUiCategory category, const char *hint) {
    PcUiMenuFrame frame = PcUiFrame_MenuLayout();
    PcUi_SetCategory(category);
    const PcUiCategoryColors *colors = PcUi_Category();
    // The footer's strip is the one picture: being the frame's first, it also clears the whole scene to the canvas,
    // whatever the window's shape, so nothing of the game shows round a menu
    float bounds[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, bounds);
    const float footer = PC_UI_FOOTER_BAR_TOP + PcUiFrame_FooterDrop();
    PcUiFrame_FooterStrip();
    // Behind the panel, two restrained diagonals in the category's colour across the canvas
    PcUi_Slant(bounds[2] - 520, bounds[1], 150, footer - bounds[1], 230, -0.30f, colors->accent, 0.045f);
    PcUi_Slant(bounds[2] - 330, bounds[1], 60, footer - bounds[1], 230, -0.30f, colors->accent, 0.035f);
    PcUiFrame_Opens(title);
    // The panel: a stroke of 2, a highlight of 1 inside it, corners cut by 10, shaded in two tones
    const PcUiRect p = frame.panel;
    PcUi_CutPanel(p.x, p.y, p.width, p.height, 10, PC_UI_PANEL, 1, PC_UI_BORDER, 2, -0.32f);
    PcUi_CutPanel(p.x + 2, p.y + 2, p.width - 4, p.height - 4, 9, PC_UI_PANEL, 1, PC_UI_PANEL_LINE, 1, -0.33f);
    Shade((PcUiRect){ p.x, p.y + PC_UI_MENU_HEADER, p.width, p.height - PC_UI_MENU_HEADER }, 3, -0.345f);
    // The corner cut away at the bottom right is answered by a small diagonal in the category's colour
    for (int i = 0; i < 5; i++)
        PcUi_Fill(p.x + p.width - 14 - i * 4.0f, p.y + p.height - 7 - i * 0.0f, 4.0f * (i + 1), 2, -0.346f, colors->accent,
                  0.30f - i * 0.04f);
    // The header, 48 high: the category's dark ground with a lighter upper half, diagonals at its right end, and a
    // divider of 2 in the category's colour
    const PcUiRect h = { p.x + 3, p.y + 3, p.width - 6, PC_UI_MENU_HEADER - 3 };
    PcUi_CutPanel(h.x, h.y, h.width, h.height, 8, colors->dark, 1, colors->dark, 0, -0.34f);
    PcUi_Fill(h.x + 8, h.y, h.width - 8, h.height * 0.5f, -0.352f, PC_UI_PURE_WHITE, 0.035f);
    PcUi_Fill(h.x + 8, h.y, h.width - 8, 1, -0.353f, PC_UI_PURE_WHITE, 0.14f);
    PcUi_Slant(h.x + h.width - 250, h.y, 46, h.height, 30, -0.354f, colors->accent, 0.38f);
    PcUi_Slant(h.x + h.width - 190, h.y, 18, h.height, 30, -0.354f, colors->second, 0.30f);
    PcUi_Slant(h.x + h.width - 160, h.y, 8, h.height, 30, -0.354f, colors->second, 0.20f);
    PcUi_Fill(p.x + 3, p.y + PC_UI_MENU_HEADER, p.width - 6, 2, -0.356f, colors->accent, 1);
    // The heading's mark: the category's colour, cut on the slant
    PcUi_Slant(p.x + PC_UI_MENU_PADDING, p.y + 12, 5, PC_UI_MENU_HEADER - 24, 5, -0.36f, colors->accent, 1);
    float middle = p.y + PC_UI_MENU_HEADER / 2.0f;
    float titleScale = PcUi_Style(PC_UI_TEXT_SCREEN_TITLE)->scale;
    float titleTop = PcUi_RoleLineTop(font, PC_UI_TEXT_SCREEN_TITLE, titleScale, middle);
    float titleLeft = p.x + PC_UI_MENU_PADDING + 10 + PC_UI_SPACE_MD;
    PcUi_RoleLabel(font, title, titleLeft, titleTop, p.x + 520, titleTop + 16 * titleScale + 1, PC_UI_WHITE,
                   PC_UI_TEXT_SCREEN_TITLE);
    // The counter has what the heading leaves of the header
    float headingRight = titleLeft + PcUi_RoleLabelWidth(font, title, PC_UI_TEXT_SCREEN_TITLE);
    if (section) {
        float scale = PcUi_Style(PC_UI_TEXT_LABEL)->scale, top = PcUi_RoleLineTop(font, PC_UI_TEXT_LABEL, scale, middle);
        float left = headingRight + PC_UI_SPACE_LG;
        headingRight = SDL_min(left + PcUi_RoleLabelWidth(font, section, PC_UI_TEXT_LABEL), p.x + 760);
        PcUi_RoleLabel(font, section, left, top, p.x + 760, top + 16 * scale + 1, colors->pale, PC_UI_TEXT_LABEL);
    }
    if (counter) {
        float scale = PcUi_Style(PC_UI_TEXT_VALUE)->scale, top = PcUi_RoleLineTop(font, PC_UI_TEXT_VALUE, scale, middle);
        PcUi_RightLabel(font, counter, headingRight + PC_UI_SPACE_XL, top, p.x + p.width - PC_UI_MENU_PADDING, top + 16 * scale + 1, PC_UI_WHITE,
                        PC_UI_TEXT_VALUE);
    }
    if (hint)
        PcUiFrame_Footer(font, hint, "Select", false, true);
    return frame;
}

void PcUiFrame_SubPanel(PcUiRect rect) {
    // Raised, corners cut by 6, two tones and a light inside its upper edge; a short stroke of the category's colour
    // at its top left
    PcUi_CutPanel(rect.x, rect.y, rect.width, rect.height, 6, PC_UI_PANEL_RAISED, 1, PC_UI_PANEL_LINE, 1, -0.36f);
    Shade(rect, 1, -0.372f);
    PcUi_Fill(rect.x + 6, rect.y, 44, 2, -0.374f, PcUi_Category()->accent, 0.85f);
}
