#ifndef POKEBW2_PC_BAG_VIEW_H
#define POKEBW2_PC_BAG_VIEW_H
#include "gfl/msg.h"
#include "ui_components.h"

typedef struct {
    u32 item;
    bool valid;
    u16 description[512];
} PcBagViewCache;
typedef struct {
    u32 item, count;
    int value;
    bool selected, enabled;
} PcBagViewRow;
typedef struct {
    Font *font;
    MsgData *itemNames;
    const char *section, *hint, *heading;
    const char *const *pockets;
    u32 pocketCount, selectedPocket;
    bool tabsEnabled, showQuantity;
    PcUiActionKind rowAction;
    PcBagViewRow rows[6];
    u32 rowCount, selectedItem, selectedCount;
    // 0: six rows that fill the column; else rows this high in a panel of their own
    float rowHeight;
} PcBagView;
// The Bag's measures inside section 13's frame, for what its callers draw in the right column: the item's panel,
// and under it the panel for what is being done with the item, whose content runs from PC_BAG_ACTION_LEFT to
// PC_BAG_ACTION_RIGHT and from PC_BAG_ACTION_TOP down to PC_BAG_ACTION_BOTTOM
enum {
    PC_BAG_TAB_HEIGHT = 36,
    PC_BAG_DETAIL_HEIGHT = 268,
    PC_BAG_CONTENT_TOP = 102 + PC_BAG_TAB_HEIGHT + 12,
    PC_BAG_ACTION_LEFT = 704 + 16,
    PC_BAG_ACTION_RIGHT = 1216 - 16,
    PC_BAG_DETAIL_TOP = PC_BAG_CONTENT_TOP + 16,
    PC_BAG_ACTION_TOP = PC_BAG_CONTENT_TOP + PC_BAG_DETAIL_HEIGHT + 8 + 12,
    PC_BAG_ACTION_BOTTOM = 632 - 12,
    // The inside of the list's panel, where compact rows stand and the pages' buttons under them
    PC_BAG_LIST_LEFT = 64 + 12,
    PC_BAG_LIST_BOTTOM = 632 - 12
};
void PcBagView_Draw(const PcBagView *view, PcBagViewCache *cache);
#endif
