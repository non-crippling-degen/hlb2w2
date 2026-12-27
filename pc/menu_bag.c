#include "ui_frame.h"
#include "app/itemmenu.h"
#include "bag_view.h"
#include "constants/arc.h"
#include "constants/text_banks.h"
#include "gfl/heap.h"
#include "gfl/key.h"
#include "gfl/ui.h"
#include "menu_apps.h"
#include "ui_widgets.h"
static PcUiInput input;
static PcUiRepeat repeat;
static MsgData *itemNames;
static PcBagViewCache cache;
static u32 listStart, actionStart;
// Whether the list is what is being used. On its way from one thing to the next, a few ticks of every pocket turned and
// item chosen, the Bag keeps the look of the last: the game refuses a choice until it is there
static bool listing = true;
static const char *const pockets[] = { "ITEMS", "MEDICINE", "TMs & HMs", "BERRIES", "KEY ITEMS", "FREE SPACE" };
static void Sync(ItemMenuWork *work) {
    PcUiInput_Sync(&input, work, ItemMenu_GetNativePhase(work));
}
void PcMenuBag_Reset(void) {
    if (itemNames)
        GFL_MsgDataFree(itemNames);
    itemNames = NULL;
    cache = (PcBagViewCache){ 0 };
    input = (PcUiInput){ 0 };
    repeat = (PcUiRepeat){ 0 };
    listStart = actionStart = 0;
    listing = true;
}
bool PcMenuBag_Draw(void) {
    ItemMenuWork *wk = ItemMenu_GetNativeWork();
    if (!wk)
        return false;
    Sync(wk);
    Font *font = wk->font;
    if (!itemNames)
        itemNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ITEM_NAMES, HEAPID_USER);
    u32 phase = ItemMenu_GetNativePhase(wk);
    if (phase != ITEMMENU_NATIVE_WAIT)
        listing = phase == ITEMMENU_NATIVE_LIST;
    PcUi_BeginControls(input.owner, input.phase);
    if (phase == ITEMMENU_NATIVE_MESSAGE)
        PcUi_Control((PcUiShape){ .rect = PcUiFrame_MenuLayout().content }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
    u32 count = ItemMenu_GetItemCount(wk);
    u32 cursor = count ? (u32)ItemMenu_GetCursorIndex(wk) : 0;
    listStart = PcUi_ListStart(listStart, cursor, 6, count);
    char text[96];
    SDL_snprintf(text, sizeof(text), "%u %s", count, count == 1 ? "ITEM" : "ITEMS");
    PcBagView view = { .font = font,
                       .itemNames = itemNames,
                       .section = wk->mode == 2 ? "GIVE ITEM" : "INVENTORY",
                       .hint = "{L}/{R}: Pocket   {START}: Sort/filter   {SELECT}: Move   {Y}: Register",
                       .heading = text,
                       .pockets = pockets,
                       .pocketCount = 6,
                       .selectedPocket = wk->pocket,
                       .tabsEnabled = listing,
                       .showQuantity = true,
                       .rowAction = PC_UI_ACTION_ROW };
    for (u32 row = 0; row < 6 && listStart + row < count; row++) {
        u32 index = listStart + row;
        BagItem *slot = ItemMenu_GetSlot(wk, index);
        view.rows[view.rowCount++] = (PcBagViewRow){ .item = slot->item,
                                                     .count = slot->count,
                                                     .value = index,
                                                     .selected = index == cursor,
                                                     .enabled = listing };
    }
    if (count) {
        BagItem *slot = ItemMenu_GetSlot(wk, cursor);
        view.selectedItem = slot->item;
        view.selectedCount = slot->count;
    }
    PcBagView_Draw(&view, &cache);
    if (phase == ITEMMENU_NATIVE_MENU) {
        PcUi_RoleParagraph(font, wk->nativeMessage, PC_BAG_ACTION_LEFT, PC_BAG_ACTION_TOP, PC_BAG_ACTION_RIGHT, PC_BAG_ACTION_TOP + 42, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
        PcMenu_Actions(font, wk->taskMenu, &actionStart, (PcUiRect){ PC_BAG_ACTION_LEFT, PC_BAG_ACTION_TOP + 46, PC_BAG_ACTION_RIGHT - PC_BAG_ACTION_LEFT, 36 }, 4);
    } else if (phase == ITEMMENU_NATIVE_QUANTITY) {
        PcUi_Control((PcUiShape){ .rect = { PC_BAG_ACTION_LEFT, PC_BAG_ACTION_TOP + 44, 240, 60 } }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_KEY_DOWN });
        PcUi_Control((PcUiShape){ .rect = { PC_BAG_ACTION_LEFT + 240, PC_BAG_ACTION_TOP + 44, 240, 60 } }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_KEY_UP });
        PcUi_LineLabel(font, "QUANTITY", PC_BAG_ACTION_LEFT, PC_BAG_ACTION_TOP, PC_BAG_ACTION_RIGHT, PC_UI_MUTED, PC_UI_TEXT_BODY);
        SDL_snprintf(text, sizeof(text), "−        %03d        +", wk->quantity);
        PcUi_RoleCenteredLabel(font, text, PC_BAG_ACTION_LEFT, PC_BAG_ACTION_TOP + 44, PC_BAG_ACTION_RIGHT, PC_BAG_ACTION_TOP + 104, PC_UI_CYAN, PC_UI_TEXT_HERO_VALUE);
        PcUi_LineLabel(font, PcUi_Hint("Arrows: Adjust   {A}: Confirm   {B}: Cancel"), PC_BAG_ACTION_LEFT, PC_BAG_ACTION_TOP + 124, PC_BAG_ACTION_RIGHT, PC_UI_WHITE, PC_UI_TEXT_LABEL);
    } else if (phase == ITEMMENU_NATIVE_MESSAGE) {
        PcUi_RoleParagraph(font, wk->nativeMessage, PC_BAG_ACTION_LEFT, PC_BAG_ACTION_TOP, PC_BAG_ACTION_RIGHT, PC_BAG_ACTION_BOTTOM - 30, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        PcUi_LineLabel(font, PcUi_Hint("{A}: Continue"), PC_BAG_ACTION_LEFT, PC_BAG_ACTION_BOTTOM - 26, PC_BAG_ACTION_RIGHT, PC_UI_CYAN, PC_UI_TEXT_LABEL);
    } else if (listing) {
        PcUi_LineLabel(font,
                       wk->movingItem  ? "MOVE ITEM"
                       : wk->mode == 2 ? "GIVE TO POKÉMON"
                                       : "CHOOSE AN ITEM",
                       PC_BAG_ACTION_LEFT, PC_BAG_ACTION_TOP, PC_BAG_ACTION_RIGHT, PC_UI_CYAN, PC_UI_TEXT_SECTION);
        PcUi_LineLabel(font,
                       wk->movingItem  ? PcUi_Hint("Move the item, then press {A} to finish.")
                       : wk->mode == 2 ? "Select an item for the chosen Pokémon."
                                       : "Select an item to see its available actions.",
                       PC_BAG_ACTION_LEFT, PC_BAG_ACTION_TOP + 44, PC_BAG_ACTION_RIGHT, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
        PcUi_LineLabel(font, "Mouse wheel or arrows to browse.", PC_BAG_ACTION_LEFT, PC_BAG_ACTION_BOTTOM - 26, PC_BAG_ACTION_RIGHT, PC_UI_MUTED, PC_UI_TEXT_STAT_VALUE);
    }
    return true;
}

bool PcMenuBag_HandleEvent(PcVideo *video, const SDL_Event *event) {
    ItemMenuWork *work = ItemMenu_GetNativeWork();
    if (!work)
        return false;
    Sync(work);
    return PcUiInput_Event(&input, video, event);
}
Uint16 PcMenuBag_FilterKeys(Uint16 keys) {
    ItemMenuWork *work = ItemMenu_GetNativeWork();
    if (!work)
        return keys;
    Sync(work);
    Uint16 pressed;
    PcUiAction action;
    keys = PcUiInput_Read(&input, keys, &pressed, &action);
    const Uint16 steps = PcUiRepeat_Read(&repeat, keys);
    // A list that runs under a held key is heard at its first step only, not at every row
    if (steps & ~pressed)
        PcUiWalk_Mute();
    const u32 phase = ItemMenu_GetNativePhase(work);
    // The game's lists repeat by its own timing: it is given each of the port's steps as a press instead
    if (phase == ITEMMENU_NATIVE_MENU)
        keys = (keys & ~PAD_PLUS_KEY_MASK) | steps;
    // The pockets are tabs, which a press turns and a held key does not
    Uint16 turns = keys;
    if (phase == ITEMMENU_NATIVE_LIST) {
        keys = (keys & ~PAD_PLUS_KEY_MASK) | (steps & (PAD_KEY_UP | PAD_KEY_DOWN)) | (pressed & (PAD_KEY_LEFT | PAD_KEY_RIGHT));
        turns = pressed;
    }
    keys &= ~(PAD_BUTTON_L | PAD_BUTTON_R);
    if (turns & PAD_BUTTON_L)
        keys |= PAD_KEY_LEFT;
    if (turns & PAD_BUTTON_R)
        keys |= PAD_KEY_RIGHT;
    if (action.kind == PC_UI_ACTION_TAB)
        ItemMenu_SetNativePocket(work, action.value);
    if (action.kind == PC_UI_ACTION_ROW && ItemMenu_SetNativeIndex(work, action.value))
        keys |= PAD_BUTTON_A;
    if (action.kind == PC_UI_ACTION_MENU) {
        AppTaskMenuNativeState state;
        if (AppTaskMenu_GetNativeState(work->taskMenu, &state) && state.ready && (u32)action.value < state.count) {
            AppTaskMenu_SetCursorPos(work->taskMenu, action.value);
            keys |= PAD_BUTTON_A;
        }
    }
    if (keys)
        GCTX_HIDSetUsingTouch(FALSE);
    return keys;
}
