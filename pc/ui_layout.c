#include "ui_layout.h"

PcUiRect PcUi_RowRect(PcUiRect first, float stride, unsigned row) {
    return (PcUiRect){ first.x, first.y + stride * row, first.width, first.height };
}

PcUiShape PcUi_CutShape(PcUiRect rect, float cut) {
    return (PcUiShape){ .rect = rect, .topLeft = cut, .bottomRight = cut };
}

bool PcUi_Contains(PcUiShape shape, float x, float y) {
    // The distances to the four sides: the left and top sides are inside, the right and bottom ones are not
    const float left = x - shape.rect.x, top = y - shape.rect.y;
    const float right = shape.rect.width - left, bottom = shape.rect.height - top;
    if (!(left >= 0 && top >= 0 && right > 0 && bottom > 0))
        return false;
    // Each corner's cut takes the points whose two distances to it add up to less
    const float corners[4][2] = {
        { left + top, shape.topLeft },
        { right + top, shape.topRight },
        { right + bottom, shape.bottomRight },
        { left + bottom, shape.bottomLeft },
    };
    for (unsigned i = 0; i < 4; i++)
        if (corners[i][0] < corners[i][1])
            return false;
    return true;
}

void PcUiControls_Begin(PcUiControls *controls, const void *owner, unsigned phase) {
    controls->owner = owner;
    controls->phase = phase;
    controls->count = 0;
}

bool PcUiControls_Add(PcUiControls *controls, PcUiShape shape, PcUiAction action) {
    const size_t room = sizeof(controls->controls) / sizeof(controls->controls[0]);
    const bool clickable = action.kind != PC_UI_ACTION_NONE && shape.rect.width > 0 && shape.rect.height > 0;
    if (!controls->owner || !clickable || controls->count == room)
        return false;
    controls->controls[controls->count++] = (PcUiControl){ shape, action };
    return true;
}

PcUiAction PcUiControls_Hit(const PcUiControls *controls, const void *owner, unsigned phase, float x, float y) {
    const PcUiAction none = { PC_UI_ACTION_NONE, 0 };
    if (!owner || controls->owner != owner || controls->phase != phase)
        return none;
    // Later controls overlay earlier ones, just as their drawing does
    size_t i = controls->count;
    while (i--)
        if (PcUi_Contains(controls->controls[i].shape, x, y))
            return controls->controls[i].action;
    return none;
}

PcUiModal PcUi_ModalLayout(float width, unsigned lines, unsigned buttons) {
    PcUiModal modal = { 0 };
    lines = lines > 3 ? 3 : lines;
    buttons = buttons > 3 ? 3 : buttons < 1 ? 1 : buttons;
    width = width < PC_UI_MODAL_WIDTH ? PC_UI_MODAL_WIDTH : width > PC_UI_MODAL_MAX ? PC_UI_MODAL_MAX : width;
    float body = lines * (float)PC_UI_MODAL_LINE;
    float height = PC_UI_MODAL_PADDING + PC_UI_MODAL_TITLE + (lines ? 16 + body : 0) + 24 + PC_UI_MODAL_BUTTON + PC_UI_MODAL_PADDING;
    // A short question keeps the least height, with the spare shared out above the buttons
    float spare = height < PC_UI_MODAL_MIN_HEIGHT ? PC_UI_MODAL_MIN_HEIGHT - height : 0;
    height += spare;
    // 1280 by 688 is what stands above the footer's strip
    modal.panel = (PcUiRect){ (1280 - width) / 2, (688 - height) / 2, width, height };
    float inner = width - 2 * PC_UI_MODAL_PADDING, x = modal.panel.x + PC_UI_MODAL_PADDING, y = modal.panel.y + PC_UI_MODAL_PADDING;
    modal.title = (PcUiRect){ x, y, inner, PC_UI_MODAL_TITLE };
    y += PC_UI_MODAL_TITLE + (lines ? 16 : 0);
    for (unsigned i = 0; i < lines; i++)
        modal.lines[i] = (PcUiRect){ x, y + i * (float)PC_UI_MODAL_LINE, inner, PC_UI_MODAL_LINE };
    float each = (inner - (buttons - 1) * (float)PC_UI_MODAL_BUTTON_GAP) / buttons;
    for (unsigned i = 0; i < buttons; i++)
        modal.buttons[i] = (PcUiRect){ x + i * (each + PC_UI_MODAL_BUTTON_GAP),
                                       modal.panel.y + height - PC_UI_MODAL_PADDING - PC_UI_MODAL_BUTTON, each, PC_UI_MODAL_BUTTON };
    return modal;
}

static bool Inside(PcUiRect inner, PcUiRect outer, float slack) {
    return inner.x >= outer.x - slack && inner.y >= outer.y - slack &&
           inner.x + inner.width <= outer.x + outer.width + slack &&
           inner.y + inner.height <= outer.y + outer.height + slack;
}

PcUiAudit PcUiControls_Audit(const PcUiControls *controls, PcUiRect visible) {
    PcUiAudit audit = { 0, 0, 0, -1, -1 };
    for (size_t i = 0; i < controls->count; i++) {
        PcUiRect a = controls->controls[i].shape.rect;
        bool fault = false;
        if (a.width < 8 || a.height < 8) {
            audit.tiny++;
            fault = true;
        }
        if (!Inside(a, visible, 1)) {
            audit.outside++;
            fault = true;
        }
        if (fault && audit.firstA < 0)
            audit.firstA = (int)i;
        for (size_t j = i + 1; j < controls->count; j++) {
            PcUiRect b = controls->controls[j].shape.rect;
            float across = (a.x + a.width < b.x + b.width ? a.x + a.width : b.x + b.width) - (a.x > b.x ? a.x : b.x);
            float down = (a.y + a.height < b.y + b.height ? a.y + a.height : b.y + b.height) - (a.y > b.y ? a.y : b.y);
            // A control inside another is a layer (an answer over the box that reads on), not a fault
            if (across > 1 && down > 1 && !Inside(a, b, 1) && !Inside(b, a, 1)) {
                audit.overlaps++;
                if (audit.firstA < 0 || audit.firstB < 0) {
                    audit.firstA = (int)i;
                    audit.firstB = (int)j;
                }
            }
        }
    }
    return audit;
}

unsigned PcUiControls_Moved(const PcUiControls *before, const PcUiControls *after) {
    unsigned moved = 0;
    PcUiRect first = { 0 };
    bool together = true;
    if (before->owner != after->owner || before->phase != after->phase || before->count != after->count)
        return 0;
    for (size_t i = 0; i < after->count; i++) {
        const PcUiControl *a = &before->controls[i], *b = &after->controls[i];
        if (a->action.kind != b->action.kind || a->action.value != b->action.value)
            return 0;
        const PcUiRect by = { b->shape.rect.x - a->shape.rect.x, b->shape.rect.y - a->shape.rect.y,
                              b->shape.rect.width - a->shape.rect.width, b->shape.rect.height - a->shape.rect.height };
        if (by.x == 0 && by.y == 0 && by.width == 0 && by.height == 0)
            continue;
        if (!moved++)
            first = by;
        together = together && by.width == 0 && by.height == 0 && by.x - first.x < 0.01f && first.x - by.x < 0.01f &&
                   by.y - first.y < 0.01f && first.y - by.y < 0.01f;
    }
    return moved > 1 && together ? 0 : moved;
}

PcUiRect PcUi_InsetRect(PcUiRect rect, float inset) {
    return (PcUiRect){ rect.x + inset, rect.y + inset, rect.width - 2 * inset, rect.height - 2 * inset };
}
PcUiRect PcUi_CenterRect(PcUiRect parent, float width, float height) {
    return (PcUiRect){ parent.x + (parent.width - width) / 2, parent.y + (parent.height - height) / 2, width, height };
}
PcUiRect PcUi_GridRect(PcUiRect first, float gap, unsigned column, unsigned row) {
    return (PcUiRect){ first.x + column * (first.width + gap), first.y + row * (first.height + gap), first.width,
                       first.height };
}

PcUiRect PcUi_AnswerRect(unsigned index) {
    return (PcUiRect){ 848, 582 + index * 46.0f, 400, 42 };
}

unsigned PcUi_ListStart(unsigned first, unsigned cursor, unsigned shown, unsigned count) {
    if (!shown || count <= shown)
        return 0;
    if (cursor < first)
        first = cursor;
    if (cursor >= first + shown)
        first = cursor - shown + 1;
    return first + shown > count ? count - shown : first;
}

PcUiRect PcUi_TabRect(PcUiRect strip, unsigned count, unsigned index) {
    if (!count || index >= count)
        return (PcUiRect){ strip.x, strip.y, 0, PC_UI_TAB_HEIGHT };
    const unsigned space = (unsigned)strip.width - (count - 1) * PC_UI_TAB_GAP, width = space / count, extra = space % count;
    // The tabs before this one: each its width, the first extra of them one more, and a gap after each
    const float x = strip.x + index * (float)(width + PC_UI_TAB_GAP) + (index < extra ? index : extra);
    return (PcUiRect){ x, strip.y, (float)(width + (index < extra ? 1 : 0)), PC_UI_TAB_HEIGHT };
}

unsigned PcUi_ListCentered(unsigned cursor, unsigned shown, unsigned count) {
    if (!shown || count <= shown)
        return 0;
    const unsigned first = cursor > shown / 2 ? cursor - shown / 2 : 0;
    return first + shown > count ? count - shown : first;
}

float PcUi_Along(const PcUiKnot *knots, unsigned count, float at, bool back) {
    unsigned i = 1;
    while (i + 1 < count && at > (back ? knots[i].place : knots[i].value))
        i++;
    const PcUiKnot *a = &knots[i - 1], *b = &knots[i];
    return back ? a->value + (at - a->place) * (b->value - a->value) / (b->place - a->place)
                : a->place + (at - a->value) * (b->place - a->place) / (b->value - a->value);
}
