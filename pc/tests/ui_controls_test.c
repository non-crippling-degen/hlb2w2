#include "check.h"
#include "ui_layout.h"
#include <stdio.h>

int main(void) {
    // Rectangles placed by one rule (pc/UI_DESIGN.md, section 3)
    PcUiRect parent = { 100, 80, 1080, 528 }, child = PcUi_CenterRect(parent, 560, 180);
    CHECK(child.x - parent.x == parent.x + parent.width - child.x - child.width);
    CHECK(child.y - parent.y == parent.y + parent.height - child.y - child.height);
    PcUiRect inner = PcUi_InsetRect(parent, 16);
    CHECK(inner.x == 116 && inner.width == 1048 && inner.y == 96 && inner.height == 496);
    // The naming keyboard's grid of the standard: eleven keys of 88 with gaps of 8 fill 1048 exactly
    PcUiRect key = { 116, 224, 88, 68 }, last = PcUi_GridRect(key, 8, 10, 3);
    CHECK(last.x + last.width == 1164 && last.y + last.height == 224 + 296);
    for (unsigned column = 1; column < 11; column++) {
        PcUiRect a = PcUi_GridRect(key, 8, column - 1, 0), b = PcUi_GridRect(key, 8, column, 0);
        CHECK(b.x - (a.x + a.width) == 8 && a.width == b.width && a.y == b.y);
    }
    // A panel cut at two corners takes a click on its face and none in the corners cut away
    PcUiShape cut = PcUi_CutShape((PcUiRect){ 100, 100, 200, 60 }, 12);
    CHECK(PcUi_Contains(cut, 200, 130) && PcUi_Contains(cut, 113, 101) && PcUi_Contains(cut, 101, 113));
    CHECK(!PcUi_Contains(cut, 101, 101) && !PcUi_Contains(cut, 299, 159) && PcUi_Contains(cut, 299, 101));
    CHECK(PcUi_Contains(cut, 101, 159) && !PcUi_Contains(cut, 99, 130) && !PcUi_Contains(cut, 200, 160));
    PcUiControls controls = { 0 };
    int owner = 0, nextOwner = 0;
    PcUiControls_Begin(&controls, &owner, 1);
    PcUiShape tab = { .rect = { 26, 101, 305, 43 }, .topRight = 40 };
    CHECK(PcUiControls_Add(&controls, tab, (PcUiAction){ PC_UI_ACTION_TAB, 2 }));
    CHECK(PcUiControls_Hit(&controls, &owner, 1, 180, 120).value == 2);
    CHECK(PcUiControls_Hit(&controls, &owner, 1, 329, 102).kind == PC_UI_ACTION_NONE);
    CHECK(PcUiControls_Hit(&controls, &owner, 1, 329, 142).kind == PC_UI_ACTION_TAB);
    CHECK(PcUiControls_Hit(&controls, &owner, 2, 180, 120).kind == PC_UI_ACTION_NONE);
    CHECK(PcUiControls_Hit(&controls, &nextOwner, 1, 180, 120).kind == PC_UI_ACTION_NONE);
    CHECK(!PcUiControls_Add(&controls, tab, (PcUiAction){ PC_UI_ACTION_NONE, 0 }));
    PcUiRect first = { 42, 213, 608, 58 };
    for (unsigned row = 0; row < 6; row++) {
        PcUiShape shape = { .rect = PcUi_RowRect(first, 65, row), .topRight = 16 };
        CHECK(PcUiControls_Add(&controls, shape, (PcUiAction){ PC_UI_ACTION_ROW, (int)row }));
        CHECK(PcUiControls_Hit(&controls, &owner, 1, 100, shape.rect.y + 57.5f).value == (int)row);
        CHECK(PcUiControls_Hit(&controls, &owner, 1, 100, shape.rect.y + 60).kind == PC_UI_ACTION_NONE);
    }
    PcUiShape sloped = { .rect = { 958, 102, 306, 40 }, .topRight = 40, .bottomLeft = 40 };
    CHECK(!PcUi_Contains(sloped, 960, 140));
    CHECK(PcUi_Contains(sloped, 960, 103));
    CHECK(!PcUi_Contains(sloped, 1262, 103));
    CHECK(PcUi_Contains(sloped, 1262, 140));
    CHECK(!PcUi_Contains(sloped, 1000, 142));
    PcUiControls_Begin(&controls, &nextOwner, 0);
    CHECK(PcUiControls_Hit(&controls, &owner, 1, 180, 120).kind == PC_UI_ACTION_NONE);
    CHECK(PcUiControls_Add(&controls, tab, (PcUiAction){ PC_UI_ACTION_TAB, 1 }));
    CHECK(PcUiControls_Add(&controls, tab, (PcUiAction){ PC_UI_ACTION_MENU, 3 }));
    CHECK(PcUiControls_Hit(&controls, &nextOwner, 0, 180, 120).kind == PC_UI_ACTION_MENU);
    // The audit of a screen's controls: a clean row, then two that overlap, one off the screen, one too small, and
    // an answer lying inside a larger control, which is a layer and no fault
    {
        PcUiControls row = { 0 };
        int screen = 0;
        PcUiRect visible = { 0, 0, 1280, 720 };
        PcUiControls_Begin(&row, &screen, 0);
        for (unsigned column = 0; column < 4; column++)
            PcUiControls_Add(&row, (PcUiShape){ .rect = PcUi_GridRect((PcUiRect){ 908, 488, 176, 52 }, 8, column % 2, column / 2) },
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
    puts("UI controls: bevels, gaps, scope transitions and overlay precedence pass");
    return 0;
}
