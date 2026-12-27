#include "bag_view.h"
#include "gfl/heap.h"
#include "gfl/str.h"
#include "pml/item.h"
#include "ui_assets.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_widgets.h"

static void ItemName(const PcBagView *view, u32 item, float x, float y, float right, u32 color, PcUiTextRole role) {
    u16 text[128];
    GFL_MsgDataLoadRawStr(view->itemNames, item, text, SDL_arraysize(text));
    PcUi_LineText(view->font, text, x, y, right, color, role);
}

// The Bag to section 13: the pockets' tabs across the content, six rows in the left column of 624, and in the right
// column of 512 a panel for the item and one under it for what is being done with it (drawn by the caller)
void PcBagView_Draw(const PcBagView *view, PcBagViewCache *cache) {
    Font *font = view->font;
    char counter[32];
    SDL_snprintf(counter, sizeof(counter), "%s", view->heading ? view->heading : "");
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "BAG", view->section, counter, PC_UI_CATEGORY_BAG, view->hint);
    // Tabs: compact, 36 high and 8 apart, sharing the content's width in whole pixels
    for (u32 i = 0; i < view->pocketCount; i++)
        PcUi_Tab(font, view->pockets[i], PcUi_TabRect(frame.content, view->pocketCount, i), i == view->selectedPocket,
                 (PcUiAction){ view->tabsEnabled ? PC_UI_ACTION_TAB : PC_UI_ACTION_NONE, i });
    const float top = frame.content.y + PC_BAG_TAB_HEIGHT + PC_UI_SPACE_MD;
    const PcUiRect left = { frame.left.x, top, frame.left.width, frame.content.y + frame.content.height - top };
    const PcUiRect detail = { frame.right.x, top, frame.right.width, PC_BAG_DETAIL_HEIGHT };
    const PcUiRect action = { frame.right.x, top + PC_BAG_DETAIL_HEIGHT + PC_UI_SPACE_SM, frame.right.width,
                              left.height - PC_BAG_DETAIL_HEIGHT - PC_UI_SPACE_SM };
    PcUiFrame_Page(view->selectedPocket, left);
    PcUiFrame_SubPanel(detail);
    PcUiFrame_SubPanel(action);
    // Rows of one height with gutters of 8: six that fill the column, or compact ones in a panel
    const bool compact = view->rowHeight > 0;
    const float rowHeight = compact ? view->rowHeight : SDL_floorf((left.height - 5 * PC_UI_SPACE_SM) / 6);
    const float inset = compact ? PC_UI_SPACE_MD : 0;
    if (compact)
        PcUiFrame_SubPanel(left);
    // The rows come up in order with the list, again for another pocket, never as it scrolls. The compact list has
    // pages too, which its heading names.
    static char rowsKey, detailKey;
    const u32 page = compact && view->heading ? SDL_crc32(0, view->heading, SDL_strlen(view->heading)) : 0;
    for (u32 i = 0; i < view->rowCount; i++) {
        const float shown = PcUi_Shown(&rowsKey, page * 64 + view->selectedPocket * 8 + i, i * PC_UI_MOTION_STAGGER,
                                       PC_UI_MOTION_PANEL);
        const PcUiMotion motion = PcUi_MotionBegin();
        const PcBagViewRow *row = &view->rows[i];
        PcUiRect rect = { left.x + inset, left.y + inset + i * (rowHeight + PC_UI_SPACE_SM), left.width - 2 * inset, rowHeight };
        PcUi_SkinControl(PC_MENU_ROW, rect, row->selected,
                         (PcUiAction){ row->enabled ? view->rowAction : PC_UI_ACTION_NONE, row->value });
        u32 color = row->selected ? PC_UI_INK : PC_UI_WHITE;
        float middle = rect.y + rect.height / 2, nameScale = PcUi_Style(PC_UI_TEXT_VALUE)->scale;
        float nameTop = PcUi_RoleLineTop(font, PC_UI_TEXT_VALUE, nameScale, middle);
        // Fixed columns: the picture 16 in, the name 12 after it, the count ending 16 from the right
        if (row->item) {
            PcUi_ItemIcon(row->item, i, rect.x + PC_UI_SPACE_LG, middle - 24, 48);
            u16 text[128];
            GFL_MsgDataLoadRawStr(view->itemNames, row->item, text, SDL_arraysize(text));
            PcUi_RoleText(font, text, rect.x + PC_UI_SPACE_LG + 48 + PC_UI_SPACE_MD, nameTop, rect.x + rect.width - 110,
                          nameTop + 16 * nameScale + 1, color, PC_UI_TEXT_VALUE);
            char quantity[32];
            SDL_snprintf(quantity, sizeof(quantity), "×%u", row->count);
            PcUi_RightLabel(font, quantity, rect.x + rect.width - 104, nameTop, rect.x + rect.width - PC_UI_SPACE_LG,
                            nameTop + 16 * nameScale + 1, row->selected ? PC_UI_INK : PC_UI_MUTED, PC_UI_TEXT_VALUE);
        }
        PcUi_MotionEnd(motion, (shown - 1) * PC_UI_MOTION_TRAVEL, 0, shown);
    }
    const float inner = detail.x + PC_UI_SPACE_LG, innerRight = detail.x + detail.width - PC_UI_SPACE_LG;
    if (!view->selectedItem) {
        PcUi_BoxLabel(font, "This pocket is empty.", left, PC_UI_SPACE_LG, PC_UI_MUTED, PC_UI_TEXT_VALUE);
        PcUi_LineLabel(font, "NO ITEMS", inner, detail.y + PC_UI_SPACE_LG, innerRight, PC_UI_INK, PC_UI_TEXT_CARD_TITLE);
        return;
    }
    // Another item's details fade over
    const float faded = PcUi_Shown(&detailKey, view->selectedItem, 0, PC_UI_MOTION_MODAL);
    const PcUiMotion details = PcUi_MotionBegin();
    PcUi_ItemIcon(view->selectedItem, 6, inner, detail.y + PC_UI_SPACE_LG, 88);
    ItemName(view, view->selectedItem, inner + 88 + PC_UI_SPACE_MD, detail.y + PC_UI_SPACE_LG + 10, innerRight, PC_UI_INK,
             PC_UI_TEXT_CARD_TITLE);
    if (view->showQuantity) {
        char quantity[48];
        SDL_snprintf(quantity, sizeof(quantity), "%u in Bag", view->selectedCount);
        PcUi_LineLabel(font, quantity, inner + 88 + PC_UI_SPACE_MD, detail.y + PC_UI_SPACE_LG + 50, innerRight, PC_UI_INK_MUTED,
                       PC_UI_TEXT_BODY);
    }
    if (!cache->valid || cache->item != view->selectedItem) {
        StrBuf *description = GFL_StrBufCreate(SDL_arraysize(cache->description), HEAPID_USER);
        if (!description)
            return;
        setItemDescriptionTextToStrbuf(description, view->selectedItem, HEAPID_USER);
        const u16 *text = GFL_StrBufGetStringPtr(description);
        u32 i = 0;
        while (i + 1 < SDL_arraysize(cache->description) && text[i] != 0xffff) {
            cache->description[i] = text[i];
            i++;
        }
        cache->description[i] = 0xffff;
        GFL_StrBufFree(description);
        cache->item = view->selectedItem;
        cache->valid = true;
    }
    PcUi_RoleParagraph(font, cache->description, inner, detail.y + PC_UI_SPACE_LG + 88 + PC_UI_SPACE_MD, innerRight,
                       detail.y + detail.height - PC_UI_SPACE_MD, PC_UI_INK, PC_UI_TEXT_BODY);
    PcUi_MotionEnd(details, 0, 0, faded);
}
