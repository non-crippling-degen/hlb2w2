#include "check.h"
#include "ui_layout.h"
#include "ui_theme.h"
#include <stdio.h>

// Rectangles by the design standard's numbers, so that a screen and its clicks agree
static void Rules(void) {
    // Rectangles placed by one rule (pc/UI_DESIGN.md, section 3)
    PcUiRect parent = { 100, 80, 1080, 528 }, child = PcUi_CenterRect(parent, 560, 180);
    CHECK(child.x - parent.x == parent.x + parent.width - child.x - child.width);
    CHECK(child.y - parent.y == parent.y + parent.height - child.y - child.height);
    PcUiRect inner = PcUi_InsetRect(parent, 16);
    CHECK(inner.x == 116 && inner.width == 1048 && inner.y == 96 && inner.height == 496);
    // The naming keyboard, from the constants its screen draws with (section 11): eleven keys of 88 with gaps of 8
    // fill 116 to 1164 exactly, four rows of 68 fill 224 to 520, the tabs end at the right edge, the three wide keys
    // fill the width, and everything is inside the panel
    PcUiRect key = { PC_UI_KEYBOARD_LEFT, PC_UI_KEYBOARD_GRID_TOP, PC_UI_KEYBOARD_KEY_WIDTH, PC_UI_KEYBOARD_KEY_HEIGHT };
    PcUiRect last = PcUi_GridRect(key, PC_UI_KEYBOARD_GAP, PC_UI_KEYBOARD_COLUMNS - 1, PC_UI_KEYBOARD_ROWS - 1);
    CHECK(key.x == 116 && key.y == 224 && key.width == 88 && key.height == 68 && PC_UI_KEYBOARD_GAP == 8);
    CHECK(last.x + last.width == PC_UI_KEYBOARD_RIGHT && PC_UI_KEYBOARD_RIGHT == 1164);
    CHECK(last.y + last.height == PC_UI_KEYBOARD_GRID_TOP + PC_UI_KEYBOARD_GRID_HEIGHT && last.y + last.height == 520);
    for (unsigned column = 1; column < PC_UI_KEYBOARD_COLUMNS; column++) {
        PcUiRect a = PcUi_GridRect(key, PC_UI_KEYBOARD_GAP, column - 1, 0), b = PcUi_GridRect(key, PC_UI_KEYBOARD_GAP, column, 0);
        CHECK(b.x - (a.x + a.width) == 8 && a.width == b.width && a.y == b.y);
    }
    CHECK(PC_UI_KEYBOARD_PANEL_LEFT == 100 && PC_UI_KEYBOARD_PANEL_TOP == 80 && PC_UI_KEYBOARD_PANEL_WIDTH == 1080 &&
          PC_UI_KEYBOARD_PANEL_HEIGHT == 528 && PC_UI_KEYBOARD_HEADER == 40);
    CHECK(PC_UI_KEYBOARD_LEFT - PC_UI_KEYBOARD_PANEL_LEFT == 16 &&
          PC_UI_KEYBOARD_PANEL_LEFT + PC_UI_KEYBOARD_PANEL_WIDTH - PC_UI_KEYBOARD_RIGHT == 16);
    CHECK(PC_UI_KEYBOARD_TAB_TOP == 128 && PC_UI_KEYBOARD_TAB_WIDTH == 96 && PC_UI_KEYBOARD_TAB_HEIGHT == 32);
    // UPPER, lower, Others, qwerty at 756, 860, 964, 1068
    for (int tab = 0; tab < 4; tab++)
        CHECK(PC_UI_KEYBOARD_RIGHT - (4 - tab) * (PC_UI_KEYBOARD_TAB_WIDTH + 8) + 8 == 756 + tab * 104);
    CHECK(PC_UI_KEYBOARD_FIELD_TOP == 168 && PC_UI_KEYBOARD_FIELD_HEIGHT == 40);
    CHECK(PC_UI_KEYBOARD_ACTION_TOP == 536 && PC_UI_KEYBOARD_ACTION_HEIGHT == 56);
    CHECK(PC_UI_KEYBOARD_LEFT + PC_UI_KEYBOARD_DELETE_WIDTH + 8 == 436 && 436 + PC_UI_KEYBOARD_SPACE_WIDTH + 8 == 852 &&
          852 + PC_UI_KEYBOARD_OK_WIDTH == PC_UI_KEYBOARD_RIGHT);
    CHECK(PC_UI_KEYBOARD_ACTION_TOP + PC_UI_KEYBOARD_ACTION_HEIGHT + 16 == PC_UI_KEYBOARD_PANEL_TOP + PC_UI_KEYBOARD_PANEL_HEIGHT);
    // Five rows of 52 with gaps of 8 in the same 296: 4 left over, 2 above and 2 below
    CHECK(PC_UI_KEYBOARD_TALL_ROWS * PC_UI_KEYBOARD_TALL_KEY_HEIGHT + (PC_UI_KEYBOARD_TALL_ROWS - 1) * PC_UI_KEYBOARD_GAP +
              2 * PC_UI_KEYBOARD_TALL_INSET == PC_UI_KEYBOARD_GRID_HEIGHT && PC_UI_KEYBOARD_TALL_INSET == 2);
    // Naming a Pokémon: a square of 80 at (116, 128), its middle at (156, 168), the field (208, 168, 956, 40)
    CHECK(PC_UI_KEYBOARD_LEFT + PC_UI_KEYBOARD_PORTRAIT / 2 == 156 && PC_UI_KEYBOARD_TAB_TOP + PC_UI_KEYBOARD_PORTRAIT / 2 == 168);
    CHECK(PC_UI_KEYBOARD_PORTRAIT_FIELD_LEFT == 208 && PC_UI_KEYBOARD_RIGHT - PC_UI_KEYBOARD_PORTRAIT_FIELD_LEFT == 956);
    CHECK(PC_UI_KEYBOARD_TAB_TOP + PC_UI_KEYBOARD_PORTRAIT == PC_UI_KEYBOARD_FIELD_TOP + PC_UI_KEYBOARD_FIELD_HEIGHT);
}

// Which points a shape takes: its sides, and the corners cut away
static void Shapes(void) {
    const PcUiShape cut = PcUi_CutShape((PcUiRect){ 100, 100, 200, 60 }, 12);
    const PcUiShape tab = { .rect = { 26, 101, 305, 43 }, .topRight = 40 };
    const PcUiShape sloped = { .rect = { 958, 102, 306, 40 }, .topRight = 40, .bottomLeft = 40 };
    const struct {
        PcUiShape shape;
        float x, y;
        bool taken;
    } points[] = {
        { cut, 200, 130, true },     { cut, 113, 101, true },      { cut, 101, 113, true },
        { cut, 101, 101, false },    { cut, 299, 159, false },     { cut, 299, 101, true },
        { cut, 101, 159, true },     { cut, 99, 130, false },      { cut, 200, 160, false },
        { tab, 180, 120, true },     { tab, 329, 102, false },     { tab, 329, 142, true },
        { sloped, 960, 140, false }, { sloped, 960, 103, true },   { sloped, 1262, 103, false },
        { sloped, 1262, 140, true }, { sloped, 1000, 142, false },
    };
    for (unsigned i = 0; i < sizeof(points) / sizeof(points[0]); i++)
        CHECK(PcUi_Contains(points[i].shape, points[i].x, points[i].y) == points[i].taken);
}

// A screen's list of controls answers only its owner and phase, and the later of two that overlap
static void Scopes(void) {
    PcUiControls controls = { 0 };
    int owner = 0, nextOwner = 0;
    const PcUiShape tab = { .rect = { 26, 101, 305, 43 }, .topRight = 40 };
    CHECK(!PcUiControls_Add(&controls, tab, (PcUiAction){ PC_UI_ACTION_TAB, 2 }));
    PcUiControls_Begin(&controls, &owner, 1);
    CHECK(PcUiControls_Add(&controls, tab, (PcUiAction){ PC_UI_ACTION_TAB, 2 }));
    CHECK(PcUiControls_Hit(&controls, &owner, 1, 180, 120).value == 2);
    CHECK(PcUiControls_Hit(&controls, &owner, 1, 329, 102).kind == PC_UI_ACTION_NONE);
    CHECK(PcUiControls_Hit(&controls, &owner, 2, 180, 120).kind == PC_UI_ACTION_NONE);
    CHECK(PcUiControls_Hit(&controls, &nextOwner, 1, 180, 120).kind == PC_UI_ACTION_NONE);
    CHECK(!PcUiControls_Add(&controls, tab, (PcUiAction){ PC_UI_ACTION_NONE, 0 }));
    CHECK(!PcUiControls_Add(&controls, (PcUiShape){ .rect = { 0, 0, 0, 10 } }, (PcUiAction){ PC_UI_ACTION_TAB, 0 }));
    const PcUiRect first = { 42, 213, 608, 58 };
    for (unsigned row = 0; row < 6; row++) {
        const PcUiShape shape = { .rect = PcUi_RowRect(first, 65, row), .topRight = 16 };
        CHECK(PcUiControls_Add(&controls, shape, (PcUiAction){ PC_UI_ACTION_ROW, (int)row }));
        CHECK(PcUiControls_Hit(&controls, &owner, 1, 100, shape.rect.y + 57.5f).value == (int)row);
        CHECK(PcUiControls_Hit(&controls, &owner, 1, 100, shape.rect.y + 60).kind == PC_UI_ACTION_NONE);
    }
    PcUiControls_Begin(&controls, &nextOwner, 0);
    CHECK(PcUiControls_Hit(&controls, &owner, 1, 180, 120).kind == PC_UI_ACTION_NONE);
    CHECK(PcUiControls_Add(&controls, tab, (PcUiAction){ PC_UI_ACTION_TAB, 1 }));
    CHECK(PcUiControls_Add(&controls, tab, (PcUiAction){ PC_UI_ACTION_MENU, 3 }));
    CHECK(PcUiControls_Hit(&controls, &nextOwner, 0, 180, 120).kind == PC_UI_ACTION_MENU);
    // A full list takes no more
    while (controls.count < sizeof(controls.controls) / sizeof(controls.controls[0]))
        CHECK(PcUiControls_Add(&controls, tab, (PcUiAction){ PC_UI_ACTION_ROW, 0 }));
    CHECK(!PcUiControls_Add(&controls, tab, (PcUiAction){ PC_UI_ACTION_ROW, 0 }));
}

// The audit of a screen's controls: a clean row, then two that overlap, one off the screen, one too small, and
// an answer lying inside a larger control, which is a layer and no fault
static void Audit(void) {
    PcUiControls row = { 0 };
    int screen = 0;
    PcUiRect visible = { 0, 0, 1280, 720 };
    PcUiControls_Begin(&row, &screen, 0);
    for (unsigned column = 0; column < 4; column++)
        PcUiControls_Add(
            &row, (PcUiShape){ .rect = PcUi_GridRect((PcUiRect){ 908, 488, 176, 52 }, 8, column % 2, column / 2) },
            (PcUiAction){ PC_UI_ACTION_MENU, (int)column });
    PcUiAudit audit = PcUiControls_Audit(&row, visible);
    CHECK(!audit.overlaps && !audit.outside && !audit.tiny && audit.firstA < 0);
    PcUiControls_Add(&row, (PcUiShape){ .rect = { 1000, 500, 176, 52 } }, (PcUiAction){ PC_UI_ACTION_MENU, 9 });
    audit = PcUiControls_Audit(&row, visible);
    CHECK(audit.overlaps == 4 && audit.firstA == 0 && audit.firstB == 4);
    PcUiControls_Begin(&row, &screen, 0);
    PcUiControls_Add(&row, (PcUiShape){ .rect = { 1200, 700, 100, 40 } }, (PcUiAction){ PC_UI_ACTION_KEY, 1 });
    PcUiControls_Add(&row, (PcUiShape){ .rect = { 20, 20, 4, 30 } }, (PcUiAction){ PC_UI_ACTION_KEY, 2 });
    audit = PcUiControls_Audit(&row, visible);
    CHECK(audit.outside == 1 && audit.tiny == 1 && audit.firstA == 0 && !audit.overlaps);
    PcUiControls_Begin(&row, &screen, 0);
    PcUiControls_Add(&row, (PcUiShape){ .rect = { 12, 592, 884, 84 } }, (PcUiAction){ PC_UI_ACTION_KEY, 1 });
    PcUiControls_Add(&row, (PcUiShape){ .rect = { 600, 600, 200, 40 } }, (PcUiAction){ PC_UI_ACTION_ROW, 0 });
    audit = PcUiControls_Audit(&row, visible);
    CHECK(!audit.overlaps && !audit.outside && !audit.tiny);
    // On a wider scene what is visible is wider, and a control held to its edge is inside it
    PcUiControls_Add(&row, (PcUiShape){ .rect = { 1300, 600, 100, 40 } }, (PcUiAction){ PC_UI_ACTION_ROW, 1 });
    CHECK(PcUiControls_Audit(&row, visible).outside == 1);
    CHECK(PcUiControls_Audit(&row, (PcUiRect){ -213, 0, 1706, 720 }).outside == 0);
}

// A selection moves nothing: one control of a list in another place is a fault, several going together (a
// menu coming in) or a list of other things is not
static void Moved(void) {
    PcUiControls before = { 0 }, after;
    int screen = 0;
    PcUiControls_Begin(&before, &screen, 0);
    for (int i = 0; i < 3; i++)
        PcUiControls_Add(&before, (PcUiShape){ .rect = { 100, 100 + i * 60.0f, 200, 52 } },
                         (PcUiAction){ PC_UI_ACTION_ROW, i });
    after = before;
    CHECK(PcUiControls_Moved(&before, &after) == 0);
    after.controls[1].shape.rect.x += 4;
    CHECK(PcUiControls_Moved(&before, &after) == 1);
    after.controls[1].action.value = 9;
    CHECK(PcUiControls_Moved(&before, &after) == 0);
    after = before;
    after.controls[0].shape.rect.width -= 8;
    after.controls[1].shape.rect.width += 8;
    CHECK(PcUiControls_Moved(&before, &after) == 2);
    after = before;
    for (int i = 0; i < 2; i++)
        after.controls[i].shape.rect.x += 4;
    CHECK(PcUiControls_Moved(&before, &after) == 0);
}

// Section 16's window: in the middle above the footer's strip, padding 24, equal buttons 48 high and 12 apart
static void ModalWindow(void) {
    PcUiModal two = PcUi_ModalLayout(0, 1, 2), three = PcUi_ModalLayout(780, 1, 3), wide = PcUi_ModalLayout(5000, 3, 1);
    CHECK(two.panel.width == 560 && two.panel.x == 360 && two.panel.height >= 180);
    CHECK(two.panel.y == (688 - two.panel.height) / 2 && two.title.x - two.panel.x == 24 &&
          two.title.y - two.panel.y == 24);
    CHECK(two.buttons[0].width == two.buttons[1].width && two.buttons[0].width == (560 - 48 - 12) / 2.0f);
    CHECK(two.buttons[1].x - (two.buttons[0].x + two.buttons[0].width) == 12 && two.buttons[0].height == 48);
    CHECK(two.buttons[0].y == two.buttons[1].y && two.panel.y + two.panel.height - (two.buttons[0].y + 48) == 24);
    CHECK(two.lines[0].y - (two.title.y + two.title.height) == 16);
    CHECK(two.buttons[0].y - (two.lines[0].y + two.lines[0].height) >= 24);
    CHECK(three.panel.width == 780 && three.panel.x == 250 &&
          three.buttons[2].x + three.buttons[2].width == 250 + 780 - 24);
    CHECK(wide.panel.width == 960 && wide.buttons[0].width == 960 - 48);
}

static void Lists(void) {
    // A list that scrolls with its cursor: still while the cursor is among the rows shown, only as far as it must
    // otherwise, never past the end, never for a list that fits
    CHECK(PcUi_ListStart(0, 0, 6, 20) == 0 && PcUi_ListStart(0, 5, 6, 20) == 0 && PcUi_ListStart(0, 6, 6, 20) == 1);
    CHECK(PcUi_ListStart(7, 3, 6, 20) == 3 && PcUi_ListStart(7, 9, 6, 20) == 7 && PcUi_ListStart(7, 19, 6, 20) == 14);
    CHECK(PcUi_ListStart(18, 19, 6, 20) == 14 && PcUi_ListStart(4, 2, 6, 5) == 0 && PcUi_ListStart(3, 0, 0, 9) == 0);
    // A strip of tabs: whole pixels, the gap between every pair, the last tab ending where the strip ends
    for (unsigned count = 1; count <= 7; count++)
        for (unsigned width = 300; width <= 1152; width += 71) {
            const PcUiRect strip = { 64, 102, (float)width, 0 };
            float end = strip.x;
            for (unsigned i = 0; i < count; i++) {
                PcUiRect tab = PcUi_TabRect(strip, count, i);
                CHECK(tab.x == end && tab.y == 102 && tab.height == PC_UI_TAB_HEIGHT && tab.width == (float)(unsigned)tab.width);
                CHECK(i == 0 || tab.width <= PcUi_TabRect(strip, count, i - 1).width);
                end = tab.x + tab.width + PC_UI_TAB_GAP;
            }
            CHECK(end - PC_UI_TAB_GAP == strip.x + width);
        }
    CHECK(PcUi_TabRect((PcUiRect){ 0, 0, 100, 0 }, 0, 0).width == 0 && PcUi_TabRect((PcUiRect){ 0, 0, 100, 0 }, 2, 5).width == 0);
    // The centred list: the cursor in the middle row (the fifth of nine) wherever rows remain on both sides
    CHECK(PcUi_ListCentered(0, 9, 100) == 0 && PcUi_ListCentered(4, 9, 100) == 0 && PcUi_ListCentered(5, 9, 100) == 1);
    CHECK(PcUi_ListCentered(50, 9, 100) == 46 && PcUi_ListCentered(99, 9, 100) == 91 && PcUi_ListCentered(3, 9, 5) == 0);
    {
        // A measure in pieces: each knot at its place, even between, on past the ends, and the same both ways
        const PcUiKnot knots[] = { { 0, 0 }, { 6, 6 }, { 162, 474 }, { 168, 482 }, { 256, 624 } };
        CHECK(PcUi_Along(knots, 5, 6, false) == 6 && PcUi_Along(knots, 5, 162, false) == 474 && PcUi_Along(knots, 5, 256, false) == 624);
        CHECK(PcUi_Along(knots, 5, 84, false) == 240 && PcUi_Along(knots, 5, -4, false) == -4);
        float last = -100;
        for (float at = -20; at <= 280; at += 0.5f) {
            float place = PcUi_Along(knots, 5, at, false), again = PcUi_Along(knots, 5, place, true);
            CHECK(place > last && again - at < 0.01f && at - again < 0.01f);
            last = place;
        }
    }
}

int main(void) {
    Rules();
    Shapes();
    Scopes();
    Audit();
    Moved();
    ModalWindow();
    Lists();
    puts("UI controls: bevels, gaps, scope transitions and overlay precedence pass");
    return 0;
}
