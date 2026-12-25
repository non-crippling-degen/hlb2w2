#ifndef POKEBW2_PC_UI_LAYOUT_H
#define POKEBW2_PC_UI_LAYOUT_H

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    float x, y, width, height;
} PcUiRect;
/* Corner cuts are measured along both axes, so bevels retain a 45 degree slope. */
typedef struct {
    PcUiRect rect;
    float topLeft, topRight, bottomRight, bottomLeft;
} PcUiShape;
typedef enum {
    PC_UI_ACTION_NONE,
    PC_UI_ACTION_KEY,
    PC_UI_ACTION_TAB,
    PC_UI_ACTION_ROW,
    PC_UI_ACTION_MENU,
    PC_UI_ACTION_MARK,
    PC_UI_ACTION_CUSTOM
} PcUiActionKind;
typedef struct {
    PcUiActionKind kind;
    int value;
} PcUiAction;
typedef struct {
    PcUiShape shape;
    PcUiAction action;
} PcUiControl;
typedef struct {
    const void *owner;
    unsigned phase;
    size_t count;
    PcUiControl controls[128];
} PcUiControls;

PcUiRect PcUi_RowRect(PcUiRect first, float stride, unsigned row);
// The outline of a panel cut at its top left and bottom right, as PcUi_CutPanel draws it
PcUiShape PcUi_CutShape(PcUiRect rect, float cut);
bool PcUi_Contains(PcUiShape shape, float x, float y);
void PcUiControls_Begin(PcUiControls *controls, const void *owner, unsigned phase);
bool PcUiControls_Add(PcUiControls *controls, PcUiShape shape, PcUiAction action);
PcUiAction PcUiControls_Hit(const PcUiControls *controls, const void *owner, unsigned phase, float x, float y);

// What is wrong with a screen's controls as they were laid out (pc/UI_DESIGN.md, section 19): two that overlap by
// more than a pixel each way without one lying inside the other, one that reaches outside what is on the screen,
// and one too small to hit. first names the first pair or control found, for a message.
typedef struct {
    unsigned overlaps, outside, tiny;
    int firstA, firstB;
} PcUiAudit;
PcUiAudit PcUiControls_Audit(const PcUiControls *controls, PcUiRect visible);

// Rectangles from rectangles (pc/UI_DESIGN.md, sections 3 and 18): one drawn inside another by a margin, one of a
// size in the middle of another, and a cell of a grid of equal cells with one gap between them
PcUiRect PcUi_InsetRect(PcUiRect rect, float inset);
PcUiRect PcUi_CenterRect(PcUiRect parent, float width, float height);
PcUiRect PcUi_GridRect(PcUiRect first, float gap, unsigned column, unsigned row);

#endif
