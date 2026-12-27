#include "gx_backend.h"
#include "settings.h"
#include "ui_space.h"
#include "ui_components.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "gfl/key.h"
#include "ui_widgets.h"

static PcUiControls controls;

bool PcUi_ReducedMotion(void) {
    return PcSettings_Get()->reducedMotion != 0;
}

float PcUi_Ease(Uint64 since, unsigned milliseconds) {
    Uint64 now = SDL_GetTicks();
    if (PcUi_ReducedMotion() || !milliseconds || now >= since + milliseconds)
        return 1;
    float along = now > since ? (float)(now - since) / milliseconds : 0;
    return along * along * (3 - 2 * along);
}

bool PcUi_Blink(unsigned period) {
    return PcUi_ReducedMotion() || !period || SDL_GetTicks() % period < period / 2;
}

// The layout view's checks run on the list a screen has finished: when the next list begins. A screen's faults
// are logged once, until what is wrong changes.
// How many skin pictures the frame held when the list of controls in force was begun: pictures before it belong to
// a screen underneath (a menu under a question), which takes no clicks
static u32 layersAtBegin;

static void AuditFinished(void) {
    static unsigned lastSignature;
    static const void *lastOwner;
    if (!controls.owner || !controls.count)
        return;
    float bounds[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, bounds);
    PcUiAudit audit = PcUiControls_Audit(&controls, (PcUiRect){ bounds[0], bounds[1], bounds[2] - bounds[0], bounds[3] - bounds[1] });
    unsigned signature = audit.overlaps * 10000 + audit.outside * 100 + audit.tiny + controls.phase * 1000000 + (unsigned)controls.count * 31;
    if ((signature == lastSignature && controls.owner == lastOwner) || !(audit.overlaps + audit.outside + audit.tiny)) {
        if (!(audit.overlaps + audit.outside + audit.tiny))
            lastSignature = 0;
        return;
    }
    lastSignature = signature;
    lastOwner = controls.owner;
    const PcUiRect *a = audit.firstA >= 0 ? &controls.controls[audit.firstA].shape.rect : NULL;
    const PcUiRect *b = audit.firstB >= 0 ? &controls.controls[audit.firstB].shape.rect : NULL;
    SDL_Log("Layout check: screen phase %u, %u controls: %u overlapping, %u outside the screen, %u too small; first "
            "(%.0f, %.0f, %.0f, %.0f)%s(%.0f, %.0f, %.0f, %.0f)",
            controls.phase, (unsigned)controls.count, audit.overlaps, audit.outside, audit.tiny, a ? a->x : 0,
            a ? a->y : 0, a ? a->width : 0, a ? a->height : 0, b ? " with " : " ", b ? b->x : 0, b ? b->y : 0,
            b ? b->width : 0, b ? b->height : 0);
}

void PcUi_EndFrame(void) {
    static unsigned lastFaults;
    PcUiFrame_EndFrame();
    PcUi_SoundEndFrame();
    if (!PcUi_DebugLayout() || !controls.owner)
        return;
    const PcUiSpace *space = PcUiSpace_Get();
    unsigned faults = 0;
    PcUiRect first = { 0 };
    for (u32 i = SDL_min(layersAtBegin, PcGx.menu_layer_count); i < PcGx.menu_layer_count; i++) {
        const PcMenuSkinLayer *layer = &PcGx.menu_layers[i];
        // The pictures that are controls wherever they are drawn; a state past a control's own marks a picture
        // used as a frame (the name's field, a prompt), which takes no click
        bool control = layer->asset == PC_BATTLE_COMMAND || layer->asset == PC_BATTLE_MOVE || layer->asset == PC_BATTLE_ACTION ||
                       layer->asset == PC_MENU_FIELD_COMMAND;
        if (!control || (layer->state & PC_MENU_SKIN_FRAME))
            continue;
        float x, y, pixelX, pixelY;
        PcUiSpace_ToPixels(space, (PcUiAnchor)layer->anchor, layer->x + layer->width / 2, layer->y + layer->height / 2,
                           &pixelX, &pixelY);
        PcUiSpace_ToLogical(space, PC_UI_ANCHOR_FRAME, pixelX, pixelY, &x, &y);
        bool hit = false;
        for (size_t c = 0; c < controls.count && !hit; c++) {
            const PcUiRect *rect = &controls.controls[c].shape.rect;
            hit = x >= rect->x && x < rect->x + rect->width && y >= rect->y && y < rect->y + rect->height;
        }
        if (!hit && !faults++)
            first = (PcUiRect){ layer->x, layer->y, layer->width, layer->height };
    }
    if (faults && faults != lastFaults)
        SDL_Log("Layout check: %u control pictures drawn with no hit area; first (%.0f, %.0f, %.0f, %.0f)", faults,
                first.x, first.y, first.width, first.height);
    lastFaults = faults;
    PcUi_AuditText();
    // Choosing a control moves none
    static PcUiControls before;
    unsigned moved = PcUiControls_Moved(&before, &controls);
    if (moved)
        SDL_Log("Layout check: screen phase %u: %u of %u controls moved while the screen stayed the same", controls.phase, moved,
                (unsigned)controls.count);
    before = controls;
}

void PcUi_BeginControls(const void *owner, unsigned phase) {
    if (PcUi_DebugLayout()) {
        AuditFinished();
        if (PcUi_DebugLayout() >= 2) {
            // What is on the screen, its edge margin, the footer's strip, and a grid of 16
            float bounds[4];
            PcUiAnchor before = PcUiSpace_Anchor(PC_UI_ANCHOR_FRAME);
            PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, bounds);
            for (float x = 0; x <= PC_UI_WIDTH; x += 16)
                PcUi_Fill(x, 0, 1, PC_UI_HEIGHT, -0.694f, PC_UI_PURE_WHITE, x == 640 ? 0.35f : 0.07f);
            for (float y = 0; y <= PC_UI_HEIGHT; y += 16)
                PcUi_Fill(0, y, PC_UI_WIDTH, 1, -0.694f, PC_UI_PURE_WHITE, y == 352 ? 0.2f : 0.07f);
            PcUi_DebugRect(PC_UI_EDGE_MARGIN, PC_UI_EDGE_MARGIN, PC_UI_WIDTH - 2 * PC_UI_EDGE_MARGIN,
                           PC_UI_HEIGHT - 2 * PC_UI_EDGE_MARGIN, PC_UI_DEBUG_MARGIN, false);
            PcUi_DebugRect(bounds[0], bounds[3] - PC_UI_FOOTER_BAR_HEIGHT, bounds[2] - bounds[0], PC_UI_FOOTER_BAR_HEIGHT, PC_UI_DEBUG_FOOTER, true);
            PcUiSpace_Anchor(before);
        }
    }
    layersAtBegin = PcGx.menu_layer_count;
    PcUiControls_Begin(&controls, owner, phase);
}

// Where the pointer is, in the frame's coordinates, while the pointer is what the player is using: a key press puts
// it out of mind until it moves again
static float hoverX, hoverY;
static bool hovering;
// Where and when it was last pressed: what was under it is darker for 60 ms
static float pressX, pressY;
static Uint64 pressed;

void PcUi_PointerMoved(PcVideo *video, const SDL_Event *event) {
    if (event->type == SDL_EVENT_MOUSE_MOTION)
        hovering = PcVideo_PointerLogical(video, event->motion.x, event->motion.y, PC_UI_ANCHOR_FRAME, &hoverX, &hoverY);
    else if (event->type == SDL_EVENT_KEY_DOWN || event->type == SDL_EVENT_WINDOW_MOUSE_LEAVE ||
             event->type == SDL_EVENT_GAMEPAD_BUTTON_DOWN)
        hovering = false;
    else if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN && event->button.button == SDL_BUTTON_LEFT &&
             PcVideo_PointerLogical(video, event->button.x, event->button.y, PC_UI_ANCHOR_FRAME, &pressX, &pressY))
        pressed = SDL_GetTicks();
}

void PcUi_Control(PcUiShape shape, PcUiAction action) {
    // Hit shapes are kept in the frame's coordinates, whatever group they were drawn in: the same space puts them
    // where their pictures went, and the pointer is asked for once
    PcUiAnchor anchor = PcUiSpace_Current();
    // The layout view: the hit area, where it is drawn
    if (PcUi_DebugLayout())
        PcUi_DebugRect(shape.rect.x, shape.rect.y, shape.rect.width, shape.rect.height, PC_UI_DEBUG_HIT, false);
    const PcUiRect drawn = shape.rect;
    // The hit shape goes where the drawing origin put its picture
    shape.rect.x += PcUi_OriginX();
    shape.rect.y += PcUi_OriginY();
    if (anchor != PC_UI_ANCHOR_FRAME) {
        const PcUiSpace *space = PcUiSpace_Get();
        float pixelX, pixelY, grow = PcUiSpace_PixelsPerUnit(space, anchor) / PcUiSpace_PixelsPerUnit(space, PC_UI_ANCHOR_FRAME);
        PcUiSpace_ToPixels(space, anchor, shape.rect.x, shape.rect.y, &pixelX, &pixelY);
        PcUiSpace_ToLogical(space, PC_UI_ANCHOR_FRAME, pixelX, pixelY, &shape.rect.x, &shape.rect.y);
        shape.rect.width *= grow;
        shape.rect.height *= grow;
        shape.topLeft *= grow;
        shape.topRight *= grow;
        shape.bottomRight *= grow;
        shape.bottomLeft *= grow;
    }
    // The control under the pointer says so: a line round it, drawn where it was drawn
    if (hovering && action.kind != PC_UI_ACTION_NONE && PcUi_Contains(shape, hoverX, hoverY)) {
        const float line = 2, depth = -0.62f, alpha = 0.6f;
        PcUi_Fill(drawn.x, drawn.y, drawn.width, line, depth, PC_UI_WHITE, alpha);
        PcUi_Fill(drawn.x, drawn.y + drawn.height - line, drawn.width, line, depth, PC_UI_WHITE, alpha);
        PcUi_Fill(drawn.x, drawn.y + line, line, drawn.height - 2 * line, depth, PC_UI_WHITE, alpha);
        PcUi_Fill(drawn.x + drawn.width - line, drawn.y + line, line, drawn.height - 2 * line, depth, PC_UI_WHITE, alpha);
    }
    if (pressed && !PcUi_ReducedMotion() && SDL_GetTicks() - pressed < PC_UI_MOTION_PRESS && action.kind != PC_UI_ACTION_NONE &&
        PcUi_Contains(shape, pressX, pressY))
        PcUi_Fill(drawn.x + 2, drawn.y + 2, drawn.width - 4, drawn.height - 4, -0.615f, 0, 0.35f);
    PcUiControls_Add(&controls, shape, action);
}

PcUiAction PcUi_PointerAction(PcVideo *video, const SDL_Event *event, const void *owner, unsigned phase) {
    float x, y;
    if (event->type != SDL_EVENT_MOUSE_BUTTON_DOWN || event->button.button != SDL_BUTTON_LEFT ||
        !PcVideo_PointerLogical(video, event->button.x, event->button.y, PC_UI_ANCHOR_FRAME, &x, &y))
        return (PcUiAction){ PC_UI_ACTION_NONE, 0 };
    return PcUiControls_Hit(&controls, owner, phase, x, y);
}

PcUiShape PcUi_SkinShape(PcMenuSkinAsset asset, PcUiRect rect) {
    if (asset == PC_MENU_BUTTON || asset == PC_MENU_TAB || asset == PC_MENU_ROW || asset == PC_MENU_LIGHT_ROW)
        return PcUi_CutShape(rect, asset == PC_MENU_TAB || asset == PC_MENU_LIGHT_ROW ? 4 : 6);
    PcUiShape shape = { .rect = rect };
    PcMenuSkinGeometry geometry = PcMenuSkin_GetGeometry(asset);
    if (geometry.height > 0) {
        float scale = rect.height / geometry.height;
        shape.topLeft = geometry.topLeft * scale;
        shape.topRight = geometry.topRight * scale;
        shape.bottomRight = geometry.bottomRight * scale;
        shape.bottomLeft = geometry.bottomLeft * scale;
    }
    return shape;
}

// The shared buttons, tabs and rows are drawn here and not from pictures (section 6): a panel cut at two corners,
// the button's fill with the inner border's line, or for the chosen one the accent's dark fill, its pale edge of 2
// and a leading stripe. Being drawn in the same pass as a menu's panel, they lie over it. Their hit shape is the
// same outline.
static float NativeCut(PcMenuSkinAsset asset) {
    return asset == PC_MENU_TAB || asset == PC_MENU_LIGHT_ROW ? 4 : 6;
}
static bool NativeControl(PcMenuSkinAsset asset) {
    return asset == PC_MENU_BUTTON || asset == PC_MENU_TAB || asset == PC_MENU_ROW || asset == PC_MENU_LIGHT_ROW;
}

static void DrawNative(PcMenuSkinAsset asset, PcUiRect rect, bool selected, bool disabled);

// A button's, tab's or row's face with nothing to press: the box a value stands in, a row that only holds others
void PcUi_Plate(PcMenuSkinAsset asset, float x, float y, float width, float height, unsigned state) {
    if (NativeControl(asset))
        DrawNative(asset, (PcUiRect){ x, y, width, height }, (state & 1) != 0, false);
    else
        PcMenuSkin_Add(asset, x, y, width, height, state | PC_MENU_SKIN_FRAME);
}

void PcUi_PlateControl(PcMenuSkinAsset asset, PcUiRect rect, unsigned state, PcUiAction action) {
    PcUi_Plate(asset, rect.x, rect.y, rect.width, rect.height, state);
    if (action.kind != PC_UI_ACTION_NONE)
        PcUi_Control(NativeControl(asset) ? PcUi_CutShape(rect, NativeCut(asset)) : PcUi_SkinShape(asset, rect), action);
}

void PcUi_SkinControl(PcMenuSkinAsset asset, PcUiRect rect, unsigned state, PcUiAction action) {
    if (NativeControl(asset)) {
        DrawNative(asset, rect, (state & 1) != 0, action.kind == PC_UI_ACTION_NONE && !(state & 1));
        PcUi_Control(PcUi_CutShape(rect, NativeCut(asset)), action);
        return;
    }
    // A control with nothing to do (a heading, or one that cannot be used now) is drawn as a frame: no hit area
    // What could not be drawn takes no click
    if (PcMenuSkin_Add(asset, rect.x, rect.y, rect.width, rect.height,
                       action.kind == PC_UI_ACTION_NONE ? state | PC_MENU_SKIN_FRAME : state))
        PcUi_Control(PcUi_SkinShape(asset, rect), action);
}

// Section 17: a control that comes to be the chosen one takes its colours over 80 ms. Which ones are lit is kept from
// frame to frame by where they are; one that was not lit for a tenth of a second is newly chosen.
float PcUi_Lit(PcUiRect rect) {
    static struct {
        PcUiRect rect;
        Uint64 since, seen;
    } lit[8];
    const Uint64 now = SDL_GetTicks();
    rect.x += PcUi_OriginX();
    rect.y += PcUi_OriginY();
    u32 oldest = 0;
    for (u32 i = 0; i < SDL_arraysize(lit); i++) {
        if (SDL_memcmp(&lit[i].rect, &rect, sizeof(rect)) == 0 && now - lit[i].seen <= 100) {
            lit[i].seen = now;
            return PcUi_Ease(lit[i].since, PC_UI_MOTION_SELECT);
        }
        if (lit[i].seen < lit[oldest].seen)
            oldest = i;
    }
    lit[oldest].rect = rect;
    lit[oldest].since = lit[oldest].seen = now;
    return PcUi_Ease(now, PC_UI_MOTION_SELECT);
}

static void DrawNative(PcMenuSkinAsset asset, PcUiRect rect, bool selected, bool disabled) {
    {
        const PcUiCategoryColors *colors = PcUi_Category();
        const float lit = selected ? PcUi_Lit(rect) : 0;
        float cut = NativeCut(asset);
        // Chosen: the category's colour darkened for the ground, its pale tone for an edge of 2, a slanted lighter
        // band and a leading stripe. Plain: the button's fill in two tones with a light inside its upper edge and a
        // small notch at the corner cut away. Neither changes the control's size or place.
        PcUi_CutPanel(rect.x, rect.y, rect.width, rect.height, cut,
                      selected ? PcUi_Mix(PC_UI_BUTTON, colors->deep, lit) : disabled ? PC_UI_PANEL : PC_UI_BUTTON, 1,
                      selected ? PcUi_Mix(PC_UI_PANEL_LINE, colors->pale, lit) : disabled ? PC_UI_DIVIDER : PC_UI_PANEL_LINE, selected ? 2 : 1, -0.40f);
        float edge = selected ? 2 : 1;
        if (!disabled) {
            PcUi_Fill(rect.x + edge + cut, rect.y + edge, rect.width - 2 * edge - cut, (rect.height - 2 * edge) * 0.48f, -0.412f,
                      PC_UI_PURE_WHITE, selected ? 0.07f : 0.035f);
            PcUi_Fill(rect.x + edge + cut, rect.y + edge, rect.width - 2 * edge - cut, 1, -0.413f, PC_UI_PURE_WHITE,
                      selected ? 0.22f : 0.10f);
        }
        if (selected) {
            PcUi_Slant(rect.x + rect.width * 0.18f, rect.y + 2, rect.width * 0.10f, rect.height - 4, rect.height * 0.45f, -0.414f,
                       colors->second, 0.30f * lit);
            PcUi_Fill(rect.x + 2, rect.y + cut + 2, 4, rect.height - cut - 4, -0.42f, colors->accent, lit);
        } else if (!disabled && rect.height >= 28) {
            for (int i = 0; i < 3; i++)
                PcUi_Fill(rect.x + rect.width - cut - 5 - i * 2.0f, rect.y + rect.height - 4 - i * 0.0f - 1, 2.0f * (i + 1), 1 + (i == 2),
                          -0.414f, PC_UI_DISABLED, 0.55f);
        }
    }
}

void PcUi_TabLabel(Font *font, const char *label, PcUiShape shape, bool selected) {
    // At half height, the two sloping edges define the tab's visible center.
    float left = shape.rect.x + (shape.topLeft + shape.bottomLeft) / 2;
    float right = shape.rect.x + shape.rect.width - (shape.topRight + shape.bottomRight) / 2;
    PcUi_BoxLabel(font, label, (PcUiRect){ left, shape.rect.y, right - left, shape.rect.height }, PC_UI_SPACE_XS,
                  selected ? PC_UI_INK : PC_UI_MUTED, PC_UI_TEXT_TAB);
}

void PcUi_Tab(Font *font, const char *label, PcUiRect rect, bool selected, PcUiAction action) {
    PcUi_SkinControl(PC_MENU_TAB, rect, selected, action);
    PcUiShape shape = PcUi_SkinShape(PC_MENU_TAB, rect);
    // A tab that cannot be chosen now, and is not the one in view, is drawn disabled
    if (action.kind == PC_UI_ACTION_NONE && !selected) {
        float left = shape.rect.x + (shape.topLeft + shape.bottomLeft) / 2;
        float right = shape.rect.x + shape.rect.width - (shape.topRight + shape.bottomRight) / 2;
        PcUi_BoxLabel(font, label, (PcUiRect){ left, shape.rect.y, right - left, shape.rect.height }, PC_UI_SPACE_XS,
                      PC_UI_DISABLED, PC_UI_TEXT_TAB);
        return;
    }
    PcUi_TabLabel(font, label, shape, selected);
}

void PcUi_Button(Font *font, const u16 *label, PcUiRect rect, bool selected, PcUiAction action) {
    PcUi_SkinControl(PC_MENU_BUTTON, rect, selected, action);
    PcUi_RoleText(font, label, rect.x + PC_UI_SPACE_LG, PcUi_RoleLineTop(font, PC_UI_TEXT_BUTTON, PcUi_Style(PC_UI_TEXT_BUTTON)->scale, rect.y + rect.height / 2),
                  rect.x + rect.width - PC_UI_SPACE_LG - PC_UI_SPACE_XS / 2, rect.y + rect.height,
                  selected ? PC_UI_INK : PC_UI_WHITE, PC_UI_TEXT_BUTTON);
}

void PcUi_ButtonLabel(Font *font, const char *label, PcUiRect rect, bool selected, PcUiAction action) {
    PcUi_SkinControl(PC_MENU_BUTTON, rect, selected, action);
    PcUi_RoleLabel(font, label, rect.x + PC_UI_SPACE_LG, PcUi_RoleLineTop(font, PC_UI_TEXT_BUTTON, PcUi_Style(PC_UI_TEXT_BUTTON)->scale, rect.y + rect.height / 2),
                   rect.x + rect.width - PC_UI_SPACE_LG - PC_UI_SPACE_XS / 2, rect.y + rect.height,
                   selected ? PC_UI_INK : PC_UI_WHITE, PC_UI_TEXT_BUTTON);
}

void PcUi_CenteredButtonLabel(Font *font, const char *label, PcUiRect rect, bool selected, bool enabled,
                              PcUiAction action) {
    PcUi_SkinControl(PC_MENU_BUTTON, rect, selected && enabled,
                     enabled ? action : (PcUiAction){ PC_UI_ACTION_NONE, 0 });
    // Disabled: the disabled text colour, the boundary still drawn, no click (section 6)
    PcUi_BoxLabel(font, label, rect, PC_UI_SPACE_MD, !enabled ? PC_UI_DISABLED : selected ? PC_UI_INK : PC_UI_WHITE,
                  PC_UI_TEXT_BUTTON);
}

void PcUi_Modal(Font *font, const PcUiModalSpec *spec) {
    const PcUiModal modal = PcUi_ModalLayout(spec->width > 0 ? spec->width : PC_UI_MODAL_WIDTH, spec->lineCount, spec->answerCount);
    // Section 17: a modal comes up over 120 ms, rising the standard's travel into its place. One that was not drawn
    // for a tenth of a second is a new one.
    static Uint64 opened, drawn;
    Uint64 now = SDL_GetTicks();
    if (now - drawn > 100) {
        opened = now;
        PcUi_Sound(PC_UI_SOUND_OPEN);
    }
    drawn = now;
    const float originX = PcUi_OriginX(), originY = PcUi_OriginY();
    PcUi_Origin(originX, originY + (1 - PcUi_Ease(opened, PC_UI_MOTION_MODAL)) * PC_UI_MOTION_TRAVEL);
    PcUi_CutPanel(modal.panel.x, modal.panel.y, modal.panel.width, modal.panel.height, 10, spec->warning ? PC_UI_PANEL_RAISED : PC_UI_PANEL, 1,
                  spec->warning ? PC_UI_WARNING : PC_UI_ACCENT, 2, spec->depth);
    PcUi_BoxLabel(font, spec->title, modal.title, 0, spec->warning ? PC_UI_WARNING : PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
    for (unsigned i = 0; i < spec->lineCount && i < 3; i++)
        PcUi_BoxLabel(font, spec->lines[i], modal.lines[i], 0, spec->warning ? PC_UI_WHITE : PC_UI_MUTED, PC_UI_TEXT_LABEL);
    for (unsigned i = 0; i < spec->answerCount && i < 3; i++) {
        const PcUiRect rect = modal.buttons[i];
        const float lit = spec->chosen == (int)i ? PcUi_Lit(rect) : 0;
        const bool danger = spec->danger && i + 1 == spec->answerCount;
        PcUi_CutPanel(rect.x, rect.y, rect.width, rect.height, 6,
                      PcUi_Mix(PC_UI_BUTTON, danger ? PcUi_Mix(PC_UI_DANGER, PC_UI_BUTTON, 0.35f) : PC_UI_ACCENT_DEEP, lit), 1,
                      danger ? PcUi_Mix(PC_UI_DANGER, PC_UI_PURE_WHITE, lit) : PcUi_Mix(PC_UI_PANEL_LINE, PC_UI_ACCENT_PALE, lit), 2,
                      spec->depth - 0.02f);
        PcUi_Control(PcUi_CutShape(rect, 6), spec->actions[i]);
        PcUi_BoxLabel(font, spec->answers[i], rect, 16, PC_UI_WHITE, PC_UI_TEXT_BUTTON);
    }
    PcUi_Origin(originX, originY);
}
