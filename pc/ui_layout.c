#include "ui_layout.h"

PcUiRect PcUi_RowRect(PcUiRect first, float stride, unsigned row) {
    first.y += stride * row;
    return first;
}

PcUiShape PcUi_CutShape(PcUiRect rect, float cut) {
    return (PcUiShape){ .rect = rect, .topLeft = cut, .bottomRight = cut };
}

bool PcUi_Contains(PcUiShape shape, float x, float y) {
    float left = x - shape.rect.x, top = y - shape.rect.y;
    float right = shape.rect.width - left, bottom = shape.rect.height - top;
    return left >= 0 && top >= 0 && right > 0 && bottom > 0 && left + top >= shape.topLeft &&
           right + top >= shape.topRight && right + bottom >= shape.bottomRight && left + bottom >= shape.bottomLeft;
}

void PcUiControls_Begin(PcUiControls *controls, const void *owner, unsigned phase) {
    controls->owner = owner;
    controls->phase = phase;
    controls->count = 0;
}

bool PcUiControls_Add(PcUiControls *controls, PcUiShape shape, PcUiAction action) {
    if (!controls->owner || action.kind == PC_UI_ACTION_NONE || shape.rect.width <= 0 || shape.rect.height <= 0 ||
        controls->count == sizeof(controls->controls) / sizeof(controls->controls[0]))
        return false;
    controls->controls[controls->count++] = (PcUiControl){ shape, action };
    return true;
}

PcUiAction PcUiControls_Hit(const PcUiControls *controls, const void *owner, unsigned phase, float x, float y) {
    if (owner && controls->owner == owner && controls->phase == phase) {
        /* Later controls overlay earlier ones, just as their drawing does. */
        for (size_t i = controls->count; i > 0; i--)
            if (PcUi_Contains(controls->controls[i - 1].shape, x, y))
                return controls->controls[i - 1].action;
    }
    return (PcUiAction){ PC_UI_ACTION_NONE, 0 };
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
