#include "battle/b_bag_item.h"
#include "battle/b_bag_main.h"
#include "constants/items.h"
#include "gfl/arc.h"
#include "system/shooter_item.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(expression)                                                       \
    do {                                                                        \
        if (!(expression)) {                                                    \
            fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #expression);    \
            return 1;                                                           \
        }                                                                       \
    } while (0)

// What the battle Bag's lists ask of the rest of the game, over a bag of our own
static BagSave bag;
static u8 *table;

void *GFL_ArcSysReadHeapNew(u32 arcId, u32 fileId, HeapID heapId) {
    (void)arcId, (void)fileId, (void)heapId;
    // As long as the game's: a byte for each item. All go to the pocket of HP and PP and to that of the balls.
    table = malloc(ITEM_LAST + 1);
    memset(table, 1 << 2 | 1 << 0, ITEM_LAST + 1);
    return table;
}
void GFL_HeapFree(void *memory) {
    free(memory);
}
BagItem *BagSave_GetItemIndexHandle(BagSave *save, u32 pocket, u16 index) {
    BagItem *items = pocket == BAG_POCKET_ITEMS ? save->items : pocket == BAG_POCKET_MEDICINE ? save->medicine : save->berries;
    const u32 max = pocket == BAG_POCKET_ITEMS ? BAG_ITEMS_MAX : pocket == BAG_POCKET_MEDICINE ? BAG_MEDICINE_MAX : BAG_BERRIES_MAX;
    return index < max ? &items[index] : NULL;
}
BOOL BagSave_CheckAmount(BagSave *save, u16 item, u16 count, HeapID heapId) {
    (void)save, (void)item, (void)count, (void)heapId;
    return TRUE;
}
BOOL ShooterItem_IsEnabled(const u8 *disabled, u32 index) {
    (void)disabled, (void)index;
    return TRUE;
}
u32 ShooterItem_GetItem(u32 index) {
    return index + 1;
}
u32 ShooterItem_GetCost(u16 item) {
    return item;
}

int main(void) {
    BBagParam param = { .bag = &bag };
    BBagWork *work = calloc(1, sizeof(*work));

    // An ordinary bag: in order, with its pages, and nothing past the last item
    for (u32 i = 0; i < 13; i++)
        bag.items[i] = (BagItem){ (u16)(i + 1), (u16)(i + 1) };
    work->param = &param;
    param.pages[0] = 5;
    BBagItem_MakePocketLists(work);
    CHECK(work->itemCount[0] == 13 && work->itemCount[2] == 13 && work->itemCount[1] == 0 && work->itemCount[3] == 0);
    CHECK(work->lastPage[0] == 2 && work->lastPage[1] == 0 && param.pages[0] == 2);
    CHECK(BBagItem_GetSlotItem(work, 0) == 13 && BBagItem_GetSlotItem(work, 1) == 0);
    CHECK(BBagItem_GetSlotItem(work, -1) == 12 && BBagItem_GetSlotItem(work, 1000) == 0);
    param.pages[0] = -1;
    CHECK(BBagItem_GetSlotItem(work, 0) == 0);
    work->pocket = 1;
    CHECK(BBagItem_GetSlotItem(work, 0) == 0);

    // A changed save: every slot of every pocket full, some with what is no item
    for (u32 i = 0; i < BAG_ITEMS_MAX; i++)
        bag.items[i] = (BagItem){ i % 2 ? ITEM_POTION : 0xffff, 1 };
    for (u32 i = 0; i < BAG_MEDICINE_MAX; i++)
        bag.medicine[i] = (BagItem){ ITEM_ANTIDOTE, 1 };
    for (u32 i = 0; i < BAG_BERRIES_MAX; i++)
        bag.berries[i] = (BagItem){ ITEM_ORAN_BERRY, 1 };
    memset(work, 0, sizeof(*work));
    work->param = &param;
    BBagItem_MakePocketLists(work);
    CHECK(work->itemCount[0] == 36 && work->itemCount[2] == 36 && work->itemCount[1] == 0 && work->itemCount[3] == 0);
    CHECK(work->lastPage[0] == 5 && work->items[1][0].item == 0 && work->items[3][0].item == 0 && work->unk390[0] == 0);
    for (u32 i = 0; i < 36; i++)
        CHECK(work->items[0][i].item == ITEM_POTION);

    // The item used last, with a pocket there is none of
    work->lastItem = ITEM_POTION;
    work->lastPocket = 3;
    CHECK(BBagItem_CheckLastItem(work) == TRUE && work->lastItem == ITEM_POTION);
    work->lastPocket = 4;
    CHECK(BBagItem_CheckLastItem(work) == FALSE && work->lastItem == 0 && work->lastPocket == 0);

    // The Wonder Launcher's whole list, longer than a pocket
    memset(work, 0, sizeof(*work));
    work->param = &param;
    BBagItem_MakeShooterList(work);
    CHECK(work->itemCount[0] == SHOOTER_ITEM_COUNT && work->lastPage[0] == (SHOOTER_ITEM_COUNT - 1) / 6);
    for (u32 i = 0; i < SHOOTER_ITEM_COUNT; i++) {
        param.pages[0] = (s16)(i / 6);
        CHECK(BBagItem_GetSlotItem(work, (int)(i % 6)) == i + 1);
    }
    CHECK(BBagItem_GetSlotItem(work, SHOOTER_ITEM_COUNT % 6) == 0);

    // The catching lesson's, after a Bag left on another page
    memset(work, 0, sizeof(*work));
    work->param = &param;
    work->pocket = 2;
    param.pages[2] = 2;
    BBagItem_MakeDemoList(work);
    CHECK(BBagItem_GetSlotItem(work, 0) == ITEM_POKE_BALL && BBagItem_GetSlotItem(work, 1) == 0);
    free(work);
    return 0;
}
