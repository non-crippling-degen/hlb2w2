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

// A modal window (pc/UI_DESIGN.md, section 16): in the middle of the screen above the footer's strip, padding 24, a
// title, 16 to the body's lines, 24 to a row of equal buttons 48 high and 12 apart. Width 560 unless more is asked
// for, never over 960; at least 180 high.
enum { PC_UI_MODAL_WIDTH = 560, PC_UI_MODAL_MAX = 960, PC_UI_MODAL_PADDING = 24, PC_UI_MODAL_TITLE = 36,
       PC_UI_MODAL_LINE = 30, PC_UI_MODAL_BUTTON = 48, PC_UI_MODAL_BUTTON_GAP = 12, PC_UI_MODAL_MIN_HEIGHT = 180 };
typedef struct {
    PcUiRect panel, title, lines[3], buttons[3];
} PcUiModal;
PcUiModal PcUi_ModalLayout(float width, unsigned lines, unsigned buttons);
// The two answers that stand at the right of the message bar along the bottom (battle, shop, start menu): the
// first, and the second under it. What is drawn there and what is clicked there both come from this.
PcUiRect PcUi_AnswerRect(unsigned index);
// A strip of tabs (section 13): count tabs PC_UI_TAB_HEIGHT high and PC_UI_TAB_GAP apart share the strip's width in
// whole pixels, the pixels left over going to the first tabs one each. strip is where the strip starts and how
// wide it is; its height is not read. Every tab strip of the port.
enum { PC_UI_TAB_HEIGHT = 36, PC_UI_TAB_GAP = 8 };
PcUiRect PcUi_TabRect(PcUiRect strip, unsigned count, unsigned index);
// The first row a list shows so that its cursor is among the shown rows: first is where it showed from before, and
// moves only as far as it must; a list is never shown past its end. Every list that scrolls with its cursor.
unsigned PcUi_ListStart(unsigned first, unsigned cursor, unsigned shown, unsigned count);
// The first row of a list that keeps its cursor in the middle row while there are rows to either side (the
// Pokédex): never before the first row, never past the end.
unsigned PcUi_ListCentered(unsigned cursor, unsigned shown, unsigned count);

// What is wrong with a screen's controls as they were laid out (pc/UI_DESIGN.md, section 19): two that overlap by
// more than a pixel each way without one lying inside the other, one that reaches outside what is on the screen,
// and one too small to hit. first names the first pair or control found, for a message.
typedef struct {
    unsigned overlaps, outside, tiny;
    int firstA, firstB;
} PcUiAudit;
PcUiAudit PcUiControls_Audit(const PcUiControls *controls, PcUiRect visible);
// How many controls of the same screen changed place or size from one tick to the next: what a selection must never do.
// None where the controls stand for other things now, or where several went the same way together (a menu coming in).
unsigned PcUiControls_Moved(const PcUiControls *before, const PcUiControls *after);

// Rectangles from rectangles (pc/UI_DESIGN.md, sections 3 and 18): one drawn inside another by a margin, one of a
// size in the middle of another, and a cell of a grid of equal cells with one gap between them
// A measure that changes from piece to piece: between two knots a value goes evenly from one's place to the other's,
// and past the ends as in the end's piece. back asks the other way, for the value that stands at a place.
typedef struct {
    float value, place;
} PcUiKnot;
float PcUi_Along(const PcUiKnot *knots, unsigned count, float at, bool back);
PcUiRect PcUi_InsetRect(PcUiRect rect, float inset);
PcUiRect PcUi_CenterRect(PcUiRect parent, float width, float height);
PcUiRect PcUi_GridRect(PcUiRect first, float gap, unsigned column, unsigned row);

#endif
