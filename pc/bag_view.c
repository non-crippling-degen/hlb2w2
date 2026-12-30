#include "bag_view.h"
#include "gfl/heap.h"
#include "gfl/str.h"
#include "pml/item.h"
#include "ui_assets.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_widgets.h"
#include <math.h>

// One row of a pocket. Fixed columns: the picture 16 in, the name 12 after it, the count ending 16 from the right
static void Row(const PcBagView *view, u32 slot, PcUiRect rect) {
    const PcBagViewRow *row = &view->rows[slot];
    Font *font = view->font;
    PcUi_SkinControl(PC_MENU_ROW, rect, row->selected,
                     (PcUiAction){ row->enabled ? view->rowAction : PC_UI_ACTION_NONE, row->value });
    if (!row->item)
        return;
    const float middle = rect.y + rect.height / 2, scale = PcUi_Style(PC_UI_TEXT_VALUE)->scale;
    const float top = PcUi_RoleLineTop(font, PC_UI_TEXT_VALUE, scale, middle), bottom = top + 16 * scale + 1;
    PcUi_ItemIcon(row->item, slot, rect.x + PC_UI_SPACE_LG, middle - 24, 48);
    u16 name[128];
    GFL_MsgDataLoadRawStr(view->itemNames, row->item, name, SDL_arraysize(name));
    PcUi_RoleText(font, name, rect.x + PC_UI_SPACE_LG + 48 + PC_UI_SPACE_MD, top, rect.x + rect.width - 110, bottom,
                  row->selected ? PC_UI_INK : PC_UI_WHITE, PC_UI_TEXT_VALUE);
    char count[32];
    SDL_snprintf(count, sizeof(count), "×%u", row->count);
    PcUi_RightLabel(font, count, rect.x + rect.width - 104, top, rect.x + rect.width - PC_UI_SPACE_LG, bottom,
                    row->selected ? PC_UI_INK : PC_UI_MUTED, PC_UI_TEXT_VALUE);
}

// Rows of one height with gutters of 8: six that fill the column, or compact ones in a panel. They slide in as the Bag
// opens, and at no other time: every place is asked for, so that a longer pocket than the last brings none up again.
static void List(const PcBagView *view, PcUiRect column) {
    static char rows;
    const bool compact = view->rowHeight > 0;
    const float height = compact ? view->rowHeight : floorf((column.height - 5 * PC_UI_SPACE_SM) / 6);
    const float inset = compact ? PC_UI_SPACE_MD : 0;
    if (compact)
        PcUiFrame_SubPanel(column);
    for (u32 i = 0; i < SDL_arraysize(view->rows); i++) {
        const float shown = PcUi_Shown(&rows, i, i * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
        if (i >= view->rowCount)
            continue;
        const PcUiMotion motion = PcUi_MotionBegin();
        Row(view, i,
            (PcUiRect){ column.x + inset, column.y + inset + i * (height + PC_UI_SPACE_SM), column.width - 2 * inset,
                        height });
        PcUi_MotionEnd(motion, (shown - 1) * PC_UI_MOTION_TRAVEL, 0);
    }
}

// The chosen item's words, read once for as long as it stays chosen
static bool Describe(PcBagViewCache *cache, u32 item) {
    if (cache->valid && cache->item == item)
        return true;
    StrBuf *text = GFL_StrBufCreate(SDL_arraysize(cache->description), HEAPID_USER);
    if (!text)
        return false;
    setItemDescriptionTextToStrbuf(text, item, HEAPID_USER);
    GFL_StrBufStoreString(text, cache->description, SDL_arraysize(cache->description));
    GFL_StrBufFree(text);
    cache->item = item;
    cache->valid = true;
    return true;
}

// The chosen item's panel: its picture, its name and how many there are beside it, and its words under them
static void Detail(const PcBagView *view, PcBagViewCache *cache, PcUiRect panel) {
    Font *font = view->font;
    const float x = panel.x + PC_UI_SPACE_LG, right = panel.x + panel.width - PC_UI_SPACE_LG;
    const float y = panel.y + PC_UI_SPACE_LG, beside = x + 88 + PC_UI_SPACE_MD;
    u16 name[128];
    PcUi_ItemIcon(view->selectedItem, 6, x, y, 88);
    GFL_MsgDataLoadRawStr(view->itemNames, view->selectedItem, name, SDL_arraysize(name));
    PcUi_LineText(font, name, beside, y + 10, right, PC_UI_INK, PC_UI_TEXT_CARD_TITLE);
    if (view->showQuantity) {
        char count[48];
        SDL_snprintf(count, sizeof(count), "%u in Bag", view->selectedCount);
        PcUi_LineLabel(font, count, beside, y + 50, right, PC_UI_INK_MUTED, PC_UI_TEXT_BODY);
    }
    if (Describe(cache, view->selectedItem))
        PcUi_RoleParagraph(font, cache->description, x, y + 88 + PC_UI_SPACE_MD, right,
                           panel.y + panel.height - PC_UI_SPACE_MD, PC_UI_INK, PC_UI_TEXT_BODY);
}

// The Bag to section 13: the pockets' tabs across the content, six rows in the left column of 624, and in the right
// column of 512 a panel for the item and one under it for what is being done with it (drawn by the caller)
void PcBagView_Draw(const PcBagView *view, PcBagViewCache *cache) {
    Font *font = view->font;
    const PcUiMenuFrame frame =
        PcUiFrame_Panel(font, "BAG", view->section, view->heading ? view->heading : "", PC_UI_CATEGORY_BAG, view->hint);
    // Tabs: compact, 36 high and 8 apart, sharing the content's width in whole pixels
    for (u32 i = 0; i < view->pocketCount; i++)
        PcUi_Tab(font, view->pockets[i], PcUi_TabRect(frame.content, view->pocketCount, i), i == view->selectedPocket,
                 (PcUiAction){ view->tabsEnabled ? PC_UI_ACTION_TAB : PC_UI_ACTION_NONE, i });
    const float top = frame.content.y + PC_BAG_TAB_HEIGHT + PC_UI_SPACE_MD;
    const PcUiRect left = { frame.left.x, top, frame.left.width, frame.content.y + frame.content.height - top };
    const PcUiRect detail = { frame.right.x, top, frame.right.width, PC_BAG_DETAIL_HEIGHT };
    PcUiFrame_SubPanel(detail);
    PcUiFrame_SubPanel((PcUiRect){ detail.x, top + detail.height + PC_UI_SPACE_SM, detail.width,
                                   left.height - detail.height - PC_UI_SPACE_SM });
    List(view, left);
    if (view->selectedItem) {
        Detail(view, cache, detail);
        return;
    }
    PcUi_BoxLabel(font, "This pocket is empty.", left, PC_UI_SPACE_LG, PC_UI_MUTED, PC_UI_TEXT_VALUE);
    PcUi_LineLabel(font, "NO ITEMS", detail.x + PC_UI_SPACE_LG, detail.y + PC_UI_SPACE_LG,
                   detail.x + detail.width - PC_UI_SPACE_LG, PC_UI_INK, PC_UI_TEXT_CARD_TITLE);
}
