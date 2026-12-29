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

enum { LIST_ROWS = 6, ACTION_WIDTH = PC_BAG_ACTION_RIGHT - PC_BAG_ACTION_LEFT };

static struct {
    PcUiInput input;
    PcUiRepeat repeat;
    MsgData *itemNames;
    PcBagViewCache cache;
    u32 listStart, actionStart;
    // Whether the list is what is being used. On its way from one thing to the next, a few ticks of every pocket
    // turned and item chosen, the Bag keeps the look of the last: the game refuses a choice until it is there
    bool listing;
} bag = { .listing = true };

static ItemMenuWork *Work(void) {
    ItemMenuWork *work = ItemMenu_GetNativeWork();
    if (work)
        PcUiInput_Sync(&bag.input, work, ItemMenu_GetNativePhase(work));
    return work;
}

void PcMenuBag_Reset(void) {
    if (bag.itemNames)
        GFL_MsgDataFree(bag.itemNames);
    SDL_zero(bag);
    bag.listing = true;
}

static void DrawList(ItemMenuWork *work) {
    static const char *const pockets[] = { "ITEMS", "MEDICINE", "TMs & HMs", "BERRIES", "KEY ITEMS", "FREE SPACE" };
    const u32 count = ItemMenu_GetItemCount(work);
    const u32 cursor = count ? (u32)ItemMenu_GetCursorIndex(work) : 0;
    bag.listStart = PcUi_ListStart(bag.listStart, cursor, LIST_ROWS, count);
    char heading[96];
    SDL_snprintf(heading, sizeof(heading), "%u %s", count, count == 1 ? "ITEM" : "ITEMS");
    PcBagView view = { .font = work->font,
                       .itemNames = bag.itemNames,
                       .section = work->mode == 2 ? "GIVE ITEM" : "INVENTORY",
                       .hint = "{L}/{R}: Pocket   {START}: Sort/filter   {SELECT}: Move   {Y}: Register",
                       .heading = heading,
                       .pockets = pockets,
                       .pocketCount = SDL_arraysize(pockets),
                       .selectedPocket = work->pocket,
                       .tabsEnabled = bag.listing,
                       .showQuantity = true,
                       .rowAction = PC_UI_ACTION_ROW };
    view.rowCount = SDL_min(count - bag.listStart, (u32)LIST_ROWS);
    for (u32 row = 0; row < view.rowCount; row++) {
        const u32 index = bag.listStart + row;
        const BagItem *slot = ItemMenu_GetSlot(work, index);
        view.rows[row] = (PcBagViewRow){ slot->item, slot->count, index, index == cursor, bag.listing };
    }
    if (count) {
        const BagItem *slot = ItemMenu_GetSlot(work, cursor);
        view.selectedItem = slot->item;
        view.selectedCount = slot->count;
    }
    PcBagView_Draw(&view, &bag.cache);
}

// The panel under the item's, one function for each thing that can be going on with it
static void DrawChoosing(ItemMenuWork *work) {
    Font *font = work->font;
    const char *title = "CHOOSE AN ITEM", *about = "Select an item to see its available actions.";
    if (work->mode == 2) {
        title = "GIVE TO POKÉMON";
        about = "Select an item for the chosen Pokémon.";
    }
    if (work->movingItem) {
        title = "MOVE ITEM";
        about = PcUi_Hint("Move the item, then press {A} to finish.");
    }
    PcUi_LineLabel(font, title, PC_BAG_ACTION_LEFT, PC_BAG_ACTION_TOP, PC_BAG_ACTION_RIGHT, PC_UI_CYAN,
                   PC_UI_TEXT_SECTION);
    PcUi_LineLabel(font, about, PC_BAG_ACTION_LEFT, PC_BAG_ACTION_TOP + 44, PC_BAG_ACTION_RIGHT, PC_UI_WHITE,
                   PC_UI_TEXT_STAT_VALUE);
    PcUi_LineLabel(font, "Mouse wheel or arrows to browse.", PC_BAG_ACTION_LEFT, PC_BAG_ACTION_BOTTOM - 26,
                   PC_BAG_ACTION_RIGHT, PC_UI_MUTED, PC_UI_TEXT_STAT_VALUE);
}

static void DrawActions(ItemMenuWork *work) {
    PcUi_RoleParagraph(work->font, work->nativeMessage, PC_BAG_ACTION_LEFT, PC_BAG_ACTION_TOP, PC_BAG_ACTION_RIGHT,
                       PC_BAG_ACTION_TOP + 42, PC_UI_WHITE, PC_UI_TEXT_STAT_VALUE);
    PcMenu_Actions(work->font, work->taskMenu, &bag.actionStart,
                   (PcUiRect){ PC_BAG_ACTION_LEFT, PC_BAG_ACTION_TOP + 46, ACTION_WIDTH, 36 }, 4);
}

static void DrawQuantity(ItemMenuWork *work) {
    Font *font = work->font;
    // The left half takes one away and the right half adds one
    PcUi_Control((PcUiShape){ .rect = { PC_BAG_ACTION_LEFT, PC_BAG_ACTION_TOP + 44, ACTION_WIDTH / 2, 60 } },
                 (PcUiAction){ PC_UI_ACTION_KEY, PAD_KEY_DOWN });
    PcUi_Control((PcUiShape){ .rect = { PC_BAG_ACTION_LEFT + ACTION_WIDTH / 2, PC_BAG_ACTION_TOP + 44,
                                        ACTION_WIDTH / 2, 60 } },
                 (PcUiAction){ PC_UI_ACTION_KEY, PAD_KEY_UP });
    PcUi_LineLabel(font, "QUANTITY", PC_BAG_ACTION_LEFT, PC_BAG_ACTION_TOP, PC_BAG_ACTION_RIGHT, PC_UI_MUTED,
                   PC_UI_TEXT_BODY);
    char text[96];
    SDL_snprintf(text, sizeof(text), "−        %03d        +", work->quantity);
    PcUi_RoleCenteredLabel(font, text, PC_BAG_ACTION_LEFT, PC_BAG_ACTION_TOP + 44, PC_BAG_ACTION_RIGHT,
                           PC_BAG_ACTION_TOP + 104, PC_UI_CYAN, PC_UI_TEXT_HERO_VALUE);
    PcUi_LineLabel(font, PcUi_Hint("Arrows: Adjust   {A}: Confirm   {B}: Cancel"), PC_BAG_ACTION_LEFT,
                   PC_BAG_ACTION_TOP + 124, PC_BAG_ACTION_RIGHT, PC_UI_WHITE, PC_UI_TEXT_LABEL);
}

static void DrawMessage(ItemMenuWork *work) {
    PcUi_RoleParagraph(work->font, work->nativeMessage, PC_BAG_ACTION_LEFT, PC_BAG_ACTION_TOP, PC_BAG_ACTION_RIGHT,
                       PC_BAG_ACTION_BOTTOM - 30, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    PcUi_LineLabel(work->font, PcUi_Hint("{A}: Continue"), PC_BAG_ACTION_LEFT, PC_BAG_ACTION_BOTTOM - 26,
                   PC_BAG_ACTION_RIGHT, PC_UI_CYAN, PC_UI_TEXT_LABEL);
}

bool PcMenuBag_Draw(void) {
    ItemMenuWork *work = Work();
    if (!work)
        return false;
    if (!bag.itemNames)
        bag.itemNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ITEM_NAMES, HEAPID_USER);
    const u32 phase = ItemMenu_GetNativePhase(work);
    if (phase != ITEMMENU_NATIVE_WAIT)
        bag.listing = phase == ITEMMENU_NATIVE_LIST;
    PcUi_BeginControls(bag.input.owner, bag.input.phase);
    // A message is read on by a click anywhere in the panel
    if (phase == ITEMMENU_NATIVE_MESSAGE)
        PcUi_Control((PcUiShape){ .rect = PcUiFrame_MenuLayout().content },
                     (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
    DrawList(work);
    static void (*const panels[])(ItemMenuWork *) = { [ITEMMENU_NATIVE_MENU] = DrawActions,
                                                      [ITEMMENU_NATIVE_QUANTITY] = DrawQuantity,
                                                      [ITEMMENU_NATIVE_MESSAGE] = DrawMessage };
    if (phase < SDL_arraysize(panels) && panels[phase])
        panels[phase](work);
    else if (bag.listing)
        DrawChoosing(work);
    return true;
}

bool PcMenuBag_HandleEvent(PcVideo *video, const SDL_Event *event) {
    return Work() && PcUiInput_Event(&bag.input, video, event);
}

// The keys as the game's Bag is to get them
static Uint16 SteerKeys(u32 phase, Uint16 keys, Uint16 pressed) {
    const Uint16 steps = PcUiRepeat_Read(&bag.repeat, keys);
    // A list that runs under a held key is heard at its first step only, not at every row
    if (steps & ~pressed)
        PcUiWalk_Mute();
    // The game's lists repeat by its own timing: it is given each of the port's steps as a press instead
    if (phase == ITEMMENU_NATIVE_MENU)
        keys = (keys & ~PAD_PLUS_KEY_MASK) | steps;
    // The pockets are tabs, which a press turns and a held key does not
    Uint16 turns = keys;
    if (phase == ITEMMENU_NATIVE_LIST) {
        keys = (keys & ~PAD_PLUS_KEY_MASK) | (steps & (PAD_KEY_UP | PAD_KEY_DOWN)) |
               (pressed & (PAD_KEY_LEFT | PAD_KEY_RIGHT));
        turns = pressed;
    }
    keys &= ~(PAD_BUTTON_L | PAD_BUTTON_R);
    if (turns & PAD_BUTTON_L)
        keys |= PAD_KEY_LEFT;
    if (turns & PAD_BUTTON_R)
        keys |= PAD_KEY_RIGHT;
    return keys;
}

// Does what was clicked; true when the game is then to be told to confirm it
static bool Click(ItemMenuWork *work, PcUiAction action) {
    AppTaskMenuNativeState menu;
    switch (action.kind) {
    case PC_UI_ACTION_TAB:
        ItemMenu_SetNativePocket(work, action.value);
        return false;
    case PC_UI_ACTION_ROW:
        return ItemMenu_SetNativeIndex(work, action.value);
    case PC_UI_ACTION_MENU:
        if (!AppTaskMenu_GetNativeState(work->taskMenu, &menu) || !menu.ready || (u32)action.value >= menu.count)
            return false;
        AppTaskMenu_SetCursorPos(work->taskMenu, action.value);
        return true;
    default:
        return false;
    }
}

Uint16 PcMenuBag_FilterKeys(Uint16 keys) {
    ItemMenuWork *work = Work();
    if (!work)
        return keys;
    Uint16 pressed;
    PcUiAction action;
    keys = PcUiInput_Read(&bag.input, keys, &pressed, &action);
    keys = SteerKeys(ItemMenu_GetNativePhase(work), keys, pressed);
    if (Click(work, action))
        keys |= PAD_BUTTON_A;
    if (keys)
        GCTX_HIDSetUsingTouch(FALSE);
    return keys;
}
