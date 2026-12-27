#include "battle_menu.h"
#include "bag_view.h"
#include "battle/b_bag_item.h"
#include "battle/b_bag_main.h"
#include "battle/b_plist_main.h"
#include "constants/arc.h"
#include "constants/pokemon.h"
#include "constants/sound.h"
#include "constants/text_banks.h"
#include "dex_media.h"
#include "gfl/heap.h"
#include "gfl/key.h"
#include "gfl/msg.h"
#include "gfl/sound.h"
#include "gfl/str.h"
#include "gx_backend.h"
#include "menu_skin.h"
#include "party_view.h"
#include "pml/item.h"
#include "pml/poke_party.h"
#include "pml/species_names.h"
#include "pml/move.h"
#include "ui_assets.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_widgets.h"

static BBagWork *bagOwner;
static BPlistWork *partyOwner;
static Font *font;
static MsgData *itemNames, *moveNames, *moveDescriptions;
static Uint16 pendingKeys, previousKeys;
static int pendingChoice = -1, pendingPocket = -1, pendingTab = -1;
static u32 heldFrames, shownParty;
static bool backView, placed;
static unsigned inputPhase;
static u32 phaseTicks, leftPage;
// The row a page was left from, until the cursor is on the next one
static int leftRow = -1;
static PcBagViewCache bagCache;
// The Bag as the player sees it: always one pocket's items, under the tabs. The game has a page of pockets before them,
// which this passes through by itself (BagKeys).
static u32 shownPocket;
static bool wantsLast, leaving, fromEnd, pulse, silenced;
static BOOL playSound;
static Uint16 swallowed;
// The directions already held when the question about an item came up, which do not answer to it until let go
static Uint16 heldOver;
static BBagNativePhase bagPhase;
// How long a question or a message has to have been up before a click answers it (a quarter of a second)
enum { BAG_SETTLE = 15, BAG_POCKET_SLOTS = SDL_arraysize(((BBagWork *)NULL)->items[0]) };
static const char *const pockets[] = { "HP / PP", "STATUS", "POKÉ BALLS", "BATTLE ITEMS" };

bool PcBattleMenu_IsActive(void) {
    return BBagMain_GetNativeWork() || BPlistMain_GetNativeWork();
}

// The item in a slot of a pocket, or NULL past its last. The Wonder Launcher's list, longer than a pocket, runs on into
// the room of the pockets after its own.
static const BagItem *BagSlot(const BBagWork *bag, u32 pocket, u32 slot) {
    return slot < bag->itemCount[pocket] ? &bag->items[pocket + slot / BAG_POCKET_SLOTS][slot % BAG_POCKET_SLOTS] : NULL;
}

// Whether the item used last can be taken again: it is still in the pocket it came from
static bool BagHasLast(const BBagWork *bag) {
    const BagItem *item;
    for (u32 i = 0; bag->lastItem && bag->lastPocket < SDL_arraysize(bag->items) && (item = BagSlot(bag, bag->lastPocket, i)); i++)
        if (item->item == bag->lastItem)
            return true;
    return false;
}

// The one rule for what the Bag listens to. While it is on its way anywhere it takes nothing, but for another pocket
// while it turns to one. A click also waits for a question or a message to have been up a moment: the second of two
// quick ones, meant for what stood there before, would answer it.
static bool BagTakes(const BBagWork *bag, PcUiActionKind kind) {
    const BBagNativePhase phase = BBagMain_GetNativePhase(bag);
    if (leaving || wantsLast)
        return false;
    if (kind == PC_UI_ACTION_TAB)
        return !bag->param->mode && (phase == BBAG_NATIVE_ITEMS || pendingPocket >= 0);
    return phase == BBAG_NATIVE_ITEMS ? pendingPocket < 0 : (phase == BBAG_NATIVE_USE || phase == BBAG_NATIVE_MESSAGE) && phaseTicks >= BAG_SETTLE;
}

static void Reset(BBagWork *bag, BPlistWork *party) {
    unsigned phase = bag     ? (unsigned)BBagMain_GetNativePhase(bag)
                     : party ? (unsigned)BPlistMain_GetNativePhase(party)
                             : 0;
    if (bagOwner == bag && partyOwner == party) {
        if (inputPhase != phase) {
            pendingKeys = 0;
            pendingChoice = -1;
            inputPhase = phase;
            phaseTicks = 0;
        }
        return;
    }
    inputPhase = phase;
    phaseTicks = 0;
    bagCache = (PcBagViewCache){ 0 };
    if (partyOwner)
        PcDexMedia_Free();
    bagOwner = bag;
    partyOwner = party;
    pendingKeys = 0;
    previousKeys = PC_UI_KEYS_CARRIED;
    pendingChoice = pendingPocket = pendingTab = -1;
    heldFrames = shownParty = 0;
    leftRow = -1;
    wantsLast = leaving = fromEnd = pulse = silenced = false;
    swallowed = heldOver = 0;
    bagPhase = BBAG_NATIVE_WAIT;
    if (bag) {
        // It opens on the pocket of the last item used, or on the first that holds anything; the catching lesson goes
        // to the Poké Balls by itself
        shownPocket = bag->param->mode == 2 ? 2 : bag->pocket;
        for (u32 i = 0; !bag->param->mode && i < 4 && !bag->itemCount[shownPocket]; i++)
            shownPocket = i;
        // (asked of the cursor itself: the Bag forgets the pocket with an item that has run out)
        BagCursor *cursor = bag->param->bagCursor;
        const u32 last = BagCursor_GetBattleLastPocket(cursor);
        if (!bag->param->mode && BagCursor_GetBattleLastItem(cursor) && last < SDL_arraysize(bag->items) && bag->itemCount[last])
            shownPocket = last;
    }
    backView = placed = false;
}

static u32 PartyButtons(BPlistNativePhase phase) {
    switch (phase) {
    case BPLIST_NATIVE_PARTY:
    case BPLIST_NATIVE_POSITION:
        return 7;
    case BPLIST_NATIVE_ACTIONS:
    case BPLIST_NATIVE_SUMMARY:
        return 4;
    case BPLIST_NATIVE_MOVES:
        return 8;
    case BPLIST_NATIVE_MOVE_INFO:
    case BPLIST_NATIVE_PP:
        return 5;
    case BPLIST_NATIVE_FORGET:
        return 6;
    case BPLIST_NATIVE_CONFIRM:
        return 2;
    default:
        return 0;
    }
}

// Whether the cursor may stand on a place of the party's screens: on what is drawn and there, so not on an empty place
// or move, nor on the game's Back where the port draws no cursor for it (B goes back)
static bool PartyStop(BPlistWork *party, BPlistNativePhase phase, u32 pos) {
    switch (phase) {
    case BPLIST_NATIVE_PARTY:
    case BPLIST_NATIVE_POSITION:
        return pos < 6 && BPlistMain_CheckPos(party, pos);
    case BPLIST_NATIVE_MOVE_INFO:
    case BPLIST_NATIVE_PP:
    case BPLIST_NATIVE_FORGET:
        // The move to be learned is the fifth of the moves to forget
        if (pos >= 4)
            return phase == BPLIST_NATIVE_FORGET && pos == 4;
        break;
    case BPLIST_NATIVE_MOVES:
        if (pos >= 4)
            return true;
        break;
    default:
        return true;
    }
    return party->pokemon[BPlistMain_GetPartySlot(party, party->param->partyIndex)].moves[pos].move;
}

static void BagSound(const BBagWork *bag, u32 sound) {
    if (bag->param->playSound)
        GFL_SndSEPlay(sound);
}

// The first or last item on the page in view
static u32 BagRow(const BBagWork *bag, bool last) {
    for (u32 i = 6; last && i-- > 0;)
        if (BBagItem_GetSlotItem((BBagWork *)bag, i))
            return i;
    return 0;
}

// The Bag's keys. direction is -1 or 1 while an arrow steps, else 0. In a normal battle Left, Right, L and R turn to
// another pocket, SELECT takes the last item used and B leaves, all from the items: the game's page of pockets on the
// way is walked by presses of its own, made without its sounds, and the player's A and B do not reach it.
static Uint16 BagKeys(BBagWork *bag, Uint16 keys, Uint16 pressed, Uint16 directions, int direction) {
    const BBagNativePhase phase = BBagMain_GetNativePhase(bag);
    const bool arrived = phase != bagPhase, whole = !bag->param->mode;
    const u32 pages = bag->lastPage[bag->pocket];
    bagPhase = phase;
    if (silenced)
        bag->param->playSound = playSound;
    silenced = false;
    swallowed &= keys;
    keys &= ~(swallowed | PAD_BUTTON_SELECT);
    if (arrived)
        pulse = false;
    if (phase != BBAG_NATIVE_WAIT && phase != BBAG_NATIVE_MESSAGE && !CursorMove_IsCursorVisible(bag->cursorMove))
        CursorMove_SetCursorVisible(bag->cursorMove, TRUE);
    if (phase == BBAG_NATIVE_USE) {
        wantsLast = false;
        // A direction still held from the list does not step here
        heldOver = arrived ? directions : heldOver & directions;
        if (direction && (directions & ~heldOver & (PAD_KEY_UP | PAD_KEY_DOWN))) {
            BBagMain_SetNativeCursor(bag, !CursorMove_GetPos(bag->cursorMove));
            BagSound(bag, SEQ_SE_SELECT1);
        }
    }
    if (phase == BBAG_NATIVE_ITEMS) {
        if (pendingPocket == bag->pocket)
            pendingPocket = -1;
        if (arrived) {
            // Where the game remembers it, or on the last item if that one is used up
            const u32 row = bag->param->rows[bag->pocket];
            BBagMain_SetNativeCursor(bag, fromEnd || row > 5 || !BBagItem_GetSlotItem(bag, row) ? BagRow(bag, true) : row);
            fromEnd = false;
            leftRow = -1;
        }
        if (whole && (keys & pressed & PAD_BUTTON_B) && BagTakes(bag, PC_UI_ACTION_KEY)) {
            leaving = true;
            BagSound(bag, SEQ_SE_CANCEL2);
        } else if (whole && (pressed & PAD_BUTTON_SELECT) && BagTakes(bag, PC_UI_ACTION_KEY) && BagHasLast(bag)) {
            wantsLast = true;
            BagSound(bag, SEQ_SE_DECIDE2);
        } else if (whole && (pressed & PAD_BUTTON_SELECT) && BagTakes(bag, PC_UI_ACTION_KEY) && bag->param->playSound)
            PcUi_Sound(PC_UI_SOUND_REFUSE);
    }
    // Another pocket, also while the last one asked for is still on its way
    const int turn = pressed & (PAD_BUTTON_L | PAD_KEY_LEFT) ? -1 : pressed & (PAD_BUTTON_R | PAD_KEY_RIGHT) ? 1 : 0;
    if (turn && BagTakes(bag, PC_UI_ACTION_TAB)) {
        pendingPocket = ((pendingPocket >= 0 ? pendingPocket : bag->pocket) + turn + 4) % 4;
        BagSound(bag, SEQ_SE_SELECT1);
    }
    if (pendingPocket >= 0)
        shownPocket = pendingPocket;
    else if (bag->page)
        shownPocket = bag->pocket;
    const bool walks = whole && (phase == BBAG_NATIVE_POCKETS || (phase == BBAG_NATIVE_ITEMS && (leaving || wantsLast || pendingPocket >= 0)));
    // What is pressed on the way is let go, and so is what comes with a message, before it can be read
    if (walks || phase == BBAG_NATIVE_WAIT || (phase == BBAG_NATIVE_MESSAGE && phaseTicks < BAG_SETTLE)) {
        swallowed |= keys & (PAD_BUTTON_A | PAD_BUTTON_B);
        keys &= ~(PAD_BUTTON_A | PAD_BUTTON_B);
        pendingChoice = -1;
        // A press every other tick, so that each is a new one to the game
        if (walks && (pulse = !pulse)) {
            if (phase == BBAG_NATIVE_ITEMS && BBagItem_GetSlotItem(bag, CursorMove_GetPos(bag->cursorMove)))
                bag->param->rows[bag->pocket] = CursorMove_GetPos(bag->cursorMove);
            if (phase == BBAG_NATIVE_ITEMS || leaving)
                keys |= PAD_BUTTON_B;
            else if (BBagMain_SetNativeCursor(bag, wantsLast ? 4 : shownPocket))
                keys |= PAD_BUTTON_A;
            playSound = bag->param->playSound;
            bag->param->playSound = FALSE;
            silenced = true;
        }
        return keys;
    }
    if (phase == BBAG_NATIVE_ITEMS && direction && !(directions & (PAD_KEY_LEFT | PAD_KEY_RIGHT))) {
        // Up and down run on into the pages before and after
        const u32 row = CursorMove_GetPos(bag->cursorMove), first = 0, last = BagRow(bag, true);
        if (row == (direction < 0 ? first : last) && pages) {
            fromEnd = direction < 0;
            pendingChoice = direction < 0 ? 7 : 8;
        } else if (last) {
            BBagMain_SetNativeCursor(bag, (row + last + 1 + direction) % (last + 1));
            BagSound(bag, SEQ_SE_SELECT1);
        }
    }
    // Going back wins over a choice made in the same tick
    if (keys & pressed & PAD_BUTTON_B) {
        keys &= ~PAD_BUTTON_A;
        pendingChoice = -1;
    }
    if (pendingChoice >= 0) {
        const int row = CursorMove_GetPos(bag->cursorMove);
        if (BBagMain_SetNativeCursor(bag, pendingChoice)) {
            keys |= PAD_BUTTON_A;
            if (phase == BBAG_NATIVE_ITEMS && pendingChoice > 6) {
                leftPage = bag->param->pages[bag->pocket];
                leftRow = row;
            }
        }
        pendingChoice = -1;
    }
    return keys;
}

Uint16 PcBattleMenu_FilterKeys(Uint16 keys) {
    BBagWork *bag = BBagMain_GetNativeWork();
    BPlistWork *party = BPlistMain_GetNativeWork();
    Reset(bag, party);
    if (!bag && !party)
        return keys;
    keys |= pendingKeys;
    pendingKeys = 0;
    if (keys & PAD_BUTTON_START)
        keys = (keys & ~PAD_BUTTON_START) | PAD_BUTTON_A;
    Uint16 directions = keys & (PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT);
    if (previousKeys == PC_UI_KEYS_CARRIED)
        heldFrames = PC_UI_HELD_CARRIED;
    else if (directions != (previousKeys & (PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT)))
        heldFrames = 0;
    bool step = directions && PcUi_RepeatDue(heldFrames);
    u16 pressed = keys & ~previousKeys;
    previousKeys = keys;
    heldFrames++;
    keys &= ~(PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT | PAD_BUTTON_L | PAD_BUTTON_R);
    int direction = directions & (PAD_KEY_UP | PAD_KEY_LEFT) ? -1 : 1;
    if (bag) {
        keys = BagKeys(bag, keys, pressed, directions, step ? direction : 0);
        phaseTicks++;
    } else {
        BPlistNativePhase phase = BPlistMain_GetNativePhase(party);
        u32 count = PartyButtons(phase);
        // A list opened to switch starts on the first Pokémon that can come in, not on the one leaving
        if (!placed && phase == BPLIST_NATIVE_PARTY) {
            placed = true;
            for (u32 i = 0; i < 6 && party->param->unk1F < 3; i++) {
                if (BPlistMain_CheckPos(party, i) == 2 && party->pokemon[BPlistMain_GetPartySlot(party, i)].hp) {
                    BPlistMain_SetNativeCursor(party, i);
                    break;
                }
            }
        }
        if (party->param->unk1F != 3 && (pressed & (PAD_BUTTON_L | PAD_BUTTON_R)))
            pendingTab = (pressed & PAD_BUTTON_R) ? 1 : 0;
        if (count && !CursorMove_IsCursorVisible(party->cursorMove))
            CursorMove_SetCursorVisible(party->cursorMove, TRUE);
        if (pendingTab >= 0 && count) {
            if (pendingTab == 0) {
                if (phase == BPLIST_NATIVE_PARTY)
                    pendingTab = -1;
                else
                    keys |= PAD_BUTTON_B;
            } else if (phase == BPLIST_NATIVE_PARTY) {
                pendingChoice = shownParty;
            } else if (phase == BPLIST_NATIVE_ACTIONS) {
                pendingChoice = 1;
                pendingTab = -1;
            } else if (phase == BPLIST_NATIVE_SUMMARY)
                pendingTab = -1;
            else
                keys |= PAD_BUTTON_B;
        }
        if (phase == BPLIST_NATIVE_SUMMARY) {
            if (step)
                pendingChoice = direction < 0 ? 0 : 1;
            else if (pressed & PAD_BUTTON_A)
                pendingChoice = 2;
            step = false;
        }
        // Each of these screens is one column, so Left and Right do nothing
        if (step && count && (directions & (PAD_KEY_UP | PAD_KEY_DOWN))) {
            const u32 from = CursorMove_GetPos(party->cursorMove), by = directions & PAD_KEY_UP ? count - 1 : 1;
            u32 pos = from;
            do {
                pos = (pos + by) % count;
            } while (pos != from && !PartyStop(party, phase, pos));
            if (pos != from && BPlistMain_SetNativeCursor(party, pos) && party->param->unk40)
                GFL_SndSEPlay(SEQ_SE_SELECT1);
        }
        if (pendingChoice >= 0) {
            if (BPlistMain_SetNativeCursor(party, pendingChoice))
                keys |= PAD_BUTTON_A;
            pendingChoice = -1;
        }
        if (phase == BPLIST_NATIVE_WAIT)
            keys &= ~(PAD_BUTTON_A | PAD_BUTTON_B);
    }
    return keys;
}

bool PcBattleMenu_HandleEvent(PcVideo *video, const SDL_Event *event) {
    BBagWork *bag = BBagMain_GetNativeWork();
    BPlistWork *party = BPlistMain_GetNativeWork();
    Reset(bag, party);
    if (!bag && !party)
        return false;
    Uint16 key = PcUi_MenuEventKey(event);
    if (key & PAD_BUTTON_B)
        pendingTab = -1;
    pendingKeys |= key;
    if (event->type == SDL_EVENT_KEY_DOWN) {
        if (PcUi_HostShortcut(event, SDL_SCANCODE_TAB) && party && party->param->unk1F != 3)
            pendingTab = party->page == 2 ? 0 : 1;
        if (PcUi_HostShortcut(event, SDL_SCANCODE_V) && party) {
            backView = !backView;
            if (party->param->unk40)
                PcUi_Sound(PC_UI_SOUND_PAGE);
        }
        return true;
    }
    if (event->type == SDL_EVENT_MOUSE_WHEEL)
        return true;
    if (event->type != SDL_EVENT_MOUSE_BUTTON_DOWN || event->button.button != SDL_BUTTON_LEFT)
        return false;
    PcUiAction action = PcUi_PointerAction(video, event, bag ? (void *)bag : (void *)party, inputPhase);
    if (bag && !BagTakes(bag, action.kind))
        return true;
    if (action.kind == PC_UI_ACTION_KEY) {
        pendingKeys |= action.value;
        if (action.value & PAD_BUTTON_B)
            pendingTab = -1;
    } else if (action.kind == PC_UI_ACTION_TAB) {
        if (bag)
            pendingPocket = action.value;
        else
            pendingTab = action.value;
    } else if (action.kind == PC_UI_ACTION_MENU)
        pendingChoice = action.value;
    else if (action.kind == PC_UI_ACTION_CUSTOM && party) {
        backView = !backView;
        if (party->param->unk40)
            PcUi_Sound(PC_UI_SOUND_PAGE);
    }
    return true;
}

static void Name(MsgData *data, u32 id, float x, float y, float right, u32 color, PcUiTextRole role) {
    u16 text[128];
    GFL_MsgDataLoadRawStr(data, id, text, SDL_arraysize(text));
    PcUi_LineText(font, text, x, y, right, color, role);
}

// Under the item: what was asked about it, what the game says, or the item used last and the way out
static void DrawBagActions(BBagWork *work, BBagNativePhase phase) {
    const float left = PC_BAG_ACTION_LEFT, right = PC_BAG_ACTION_RIGHT, top = PC_BAG_ACTION_TOP;
    if (phase == BBAG_NATIVE_MESSAGE) {
        if (BagTakes(work, PC_UI_ACTION_KEY))
            PcUi_Control((PcUiShape){ .rect = PcUiFrame_MenuLayout().content }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
        PcUi_RoleParagraph(font, GFL_StrBufGetStringPtr(work->strBuf), left, top, right, PC_BAG_ACTION_BOTTOM, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        return;
    }
    if (work->page == 2) {
        const u32 cursor = CursorMove_GetPos(work->cursorMove);
        PcUi_LineLabel(font, "USE THIS ITEM?", left, top, right, PcUi_Category()->accent, PC_UI_TEXT_VALUE);
        for (u32 i = 0; i < 2; i++)
            PcUi_ButtonLabel(font, i ? "Back" : "Use", (PcUiRect){ left, top + 46 + i * 52, right - left, 44 }, cursor == i,
                             (PcUiAction){ work->param->mode == 2 ? PC_UI_ACTION_NONE : PC_UI_ACTION_MENU, i });
        return;
    }
    if (!work->param->mode) {
        PcUi_LineLabel(font, "LAST USED", left, top, right, PC_UI_MUTED, PC_UI_TEXT_LABEL);
        const PcUiRect rect = { left, top + 28, right - left, 60 };
        const float middle = rect.y + rect.height / 2;
        if (BagHasLast(work)) {
            PcUi_SkinControl(PC_MENU_ROW, rect, false, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_SELECT });
            PcUi_ItemIcon(work->lastItem, 7, rect.x + PC_UI_SPACE_MD, middle - 22, 44);
            Name(itemNames, work->lastItem, rect.x + 68, PcUi_RoleLineTop(font, PC_UI_TEXT_VALUE, PcUi_Style(PC_UI_TEXT_VALUE)->scale, middle), right - 80,
                 PC_UI_WHITE, PC_UI_TEXT_VALUE);
            PcUiFrame_ButtonCap(font, PAD_BUTTON_SELECT, NULL, right - 56, middle);
        } else
            PcUi_BoxLabel(font, BagCursor_GetBattleLastItem(work->param->bagCursor) ? "None left" : "No item used yet", rect, 0, PC_UI_DISABLED, PC_UI_TEXT_BODY);
    }
    PcUi_ButtonLabel(font, "Back to battle", (PcUiRect){ left, PC_BAG_ACTION_BOTTOM - 44, right - left, 44 }, false,
                     (PcUiAction){ work->param->mode == 2 ? PC_UI_ACTION_NONE : PC_UI_ACTION_KEY, PAD_BUTTON_B });
}

static void DrawBag(BBagWork *work) {
    const BBagNativePhase phase = BBagMain_GetNativePhase(work);
    const u32 mode = work->param->mode, pocket = shownPocket, page = work->param->pages[pocket], pages = work->lastPage[pocket] + 1;
    font = work->param->font;
    // A pocket's tab says how many kinds of item it holds. The Wonder Launcher's list has no pockets, and a Bag opened
    // for a ball has the balls' alone.
    char heading[48], labels[4][32];
    const char *tabs[4];
    const u32 first = mode == 3 ? 2 : 0, count = mode == 1 || mode == 3 ? 1 : 4;
    for (u32 i = 0; i < count; i++) {
        SDL_snprintf(labels[i], sizeof(labels[i]), "%s  %u", mode == 1 ? "WONDER LAUNCHER" : pockets[first + i], work->itemCount[first + i]);
        tabs[i] = labels[i];
    }
    heading[0] = 0;
    if (pages > 1)
        SDL_snprintf(heading, sizeof(heading), "PAGE %u / %u", page + 1, pages);
    // The controls of a page keep their look while the Bag is on its way from one to the next, a fraction of a second in
    // which BagTakes refuses them. The catching lesson works by itself.
    const bool offered = work->page != 2 && mode != 2;
    PcBagView view = { .font = font,
                       .itemNames = itemNames,
                       .section = "BATTLE",
                       .heading = heading,
                       .pockets = tabs,
                       .pocketCount = count,
                       .selectedPocket = pocket - first,
                       .tabsEnabled = !mode && work->page != 2,
                       .rowAction = PC_UI_ACTION_MENU,
                       .rowHeight = 56,
                       .showQuantity = mode != 1 };
    // While the pocket or the page is still being turned to, its items show already, with the row the cursor will be on
    u32 row = phase == BBAG_NATIVE_ITEMS && bagPhase == phase && pocket == work->pocket ? (u32)CursorMove_GetPos(work->cursorMove)
              : leftRow >= 0 && page == leftPage                                        ? (u32)leftRow
              : fromEnd                                                                 ? 5
                                                                                        : (u32)work->param->rows[pocket];
    const BagItem *item;
    for (u32 i = 0; i < 6 && (item = BagSlot(work, pocket, page * 6 + i)); i++)
        view.rows[view.rowCount++] = (PcBagViewRow){ .item = item->item, .count = item->count, .value = i, .enabled = offered };
    if (view.rowCount) {
        row = SDL_min(row, view.rowCount - 1);
        view.rows[row].selected = true;
        view.selectedItem = view.rows[row].item;
        view.selectedCount = view.rows[row].count;
    }
    PcBagView_Draw(&view, &bagCache);
    // Pages only where there are several, and not while the item is asked about
    if (pages > 1 && work->page != 2)
        for (u32 i = 0; i < 2; i++)
            PcUi_CenteredButtonLabel(font, i ? "Next page" : "Previous page", (PcUiRect){ PC_BAG_LIST_LEFT + i * 304, PC_BAG_LIST_BOTTOM - 40, 296, 40 },
                                     false, true, (PcUiAction){ offered ? PC_UI_ACTION_MENU : PC_UI_ACTION_NONE, 7 + i });
    // What is asked or said about an item comes up
    static char actionsKey;
    const u32 asked = phase == BBAG_NATIVE_MESSAGE ? 1 : work->page == 2 ? 2 : 0;
    const float shown = asked ? PcUi_Shown(&actionsKey, asked, 0, PC_UI_MOTION_PANEL) : 1;
    const PcUiMotion motion = PcUi_MotionBegin();
    DrawBagActions(work, phase);
    PcUi_MotionEnd(motion, (1 - shown) * PC_UI_MOTION_TRAVEL, 0, shown);
    // The hints of the moment
    if (phase == BBAG_NATIVE_MESSAGE)
        PcUiFrame_Footer(font, "{A}: Continue", NULL, false, false);
    else if (mode == 2)
        PcUiFrame_Footer(font, NULL, NULL, false, false);
    else if (work->page == 2)
        PcUiFrame_Footer(font, "Up/Down: Choose", "Confirm", false, true);
    else if (!view.rowCount)
        PcUiFrame_Footer(font, mode ? "{B}: Back" : BagHasLast(work) ? "{B}: Back   Left/Right: Pocket   {SELECT}: Last used" : "{B}: Back   Left/Right: Pocket",
                         NULL, false, false);
    else
        PcUiFrame_Footer(font, mode ? "Up/Down: Item" : BagHasLast(work) ? "Up/Down: Item   Left/Right: Pocket   {SELECT}: Last used" : "Up/Down: Item   Left/Right: Pocket",
                         "Select", false, true);
}

static void DrawPartyActions(BPlistWork *work, BPlistNativePhase phase, u32 cursor) {
    static const char *const actions[] = { "Switch in", "Summary", "Moves", "Back" };
    static const char *const summary[] = { "Previous Pokémon", "Next Pokémon", "Moves", "Back" };
    static const char *const moves[] = { "Previous Pokémon", "Next Pokémon", "Summary", "Back" };
    const char *const *labels = phase == BPLIST_NATIVE_ACTIONS   ? actions
                                : phase == BPLIST_NATIVE_SUMMARY ? summary
                                                                 : moves;
    if (phase == BPLIST_NATIVE_MESSAGE) {
        PcUi_RoleParagraph(font, GFL_StrBufGetStringPtr(work->strBuf), PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y, PC_PARTY_DETAIL_R, PC_PARTY_DETAIL_Y + 159, PC_UI_DEFAULT_COLOR,
                           PC_UI_TEXT_BODY);
    } else if (phase == BPLIST_NATIVE_ACTIONS || phase == BPLIST_NATIVE_SUMMARY || phase == BPLIST_NATIVE_MOVES) {
        u32 start = phase == BPLIST_NATIVE_MOVES ? 4 : 0;
        for (u32 i = 0; i < 4; i++)
            PcPartyView_Choice(font, labels[i], NULL, i, cursor == start + i, (PcUiAction){ PC_UI_ACTION_MENU, start + i });
    } else if (phase == BPLIST_NATIVE_CONFIRM) {
        PcPartyView_Choice(font, "Learn this move", NULL, 0, cursor == 0, (PcUiAction){ PC_UI_ACTION_MENU, 0 });
        PcPartyView_Choice(font, "Cancel", NULL, 1, cursor == 1, (PcUiAction){ PC_UI_ACTION_MENU, 1 });
    } else if (work->page >= 3 && work->page <= 7) {
        u32 slot = work->page == 4 || work->page == 7 ? work->param->slot : cursor;
        BPlistPokemon *mon = &work->pokemon[BPlistMain_GetPartySlot(work, shownParty)];
        u32 move = slot < 4 ? mon->moves[slot].move : slot == 4 && work->page == 6 ? work->param->move : 0;
        if (move) {
            char value[96];
            SDL_snprintf(value, sizeof(value), "Power %u     Accuracy %u", PML_MoveGetParam(move, MOVE_PARAM_POWER),
                         PML_MoveGetParam(move, MOVE_PARAM_ACCURACY));
            PcUi_LineLabel(font, value, PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y, PC_PARTY_DETAIL_R, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_LABEL);
            u16 description[256];
            GFL_MsgDataLoadRawStr(moveDescriptions, move, description, SDL_arraysize(description));
            PcUi_RoleParagraph(font, description, PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 34, PC_PARTY_DETAIL_R, PC_PARTY_DETAIL_Y + 132, PC_UI_WHITE, PC_UI_TEXT_LABEL);
        }
        PcUi_Control((PcUiShape){ .rect = { PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 140, PC_PARTY_DETAIL_R - PC_PARTY_DETAIL_X, 28 } }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_B });
        PcUiFrame_ButtonCap(font, PAD_BUTTON_B, "Back", PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 150);
    } else {
        PcUi_LineLabel(font, work->param->unk1F == 3 ? "CHOOSE A TARGET" : "CHOOSE A POKÉMON", PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y, PC_PARTY_DETAIL_R,
                       PC_UI_CYAN, PC_UI_TEXT_BODY);
        if (work->param->unk1F == 3) {
            Name(itemNames, work->param->item, PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 44, PC_PARTY_DETAIL_R, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
            PcUi_LineLabel(font, "Select the Pokémon to use it on.", PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 92, PC_PARTY_DETAIL_R, PC_UI_MUTED,
                           PC_UI_TEXT_STAT_LABEL);
        } else
            PcUiFrame_ButtonCap(font, PAD_BUTTON_A, "Switch, summary or moves", PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 62);
    }
}

static void DrawParty(BPlistWork *work) {
    font = work->param->font;
    BPlistNativePhase phase = BPlistMain_GetNativePhase(work);
    u32 cursor = CursorMove_GetPos(work->cursorMove);
    u32 selected = work->page == 0 || work->page == 8 ? cursor : work->param->partyIndex;
    if (selected < 6 && BPlistMain_CheckPos(work, selected))
        shownParty = selected;
    PcPartyView view = { .font = font,
                         .selected = shownParty,
                         .marked = 0xff,
                         .overview = work->page == 2,
                         .backView = backView,
                         .section = "BATTLE",
                         .interactiveRows = phase == BPLIST_NATIVE_PARTY || phase == BPLIST_NATIVE_POSITION,
                         .interactiveTabs =
                             work->param->unk1F != 3 && phase != BPLIST_NATIVE_WAIT && phase != BPLIST_NATIVE_MESSAGE,
                         .rowAction = PC_UI_ACTION_MENU };
    for (u32 i = 0; i < 6; i++) {
        BPlistPokemon *mon = &work->pokemon[BPlistMain_GetPartySlot(work, i)];
        if (!mon->pkm)
            continue;
        view.count++;
        PcPartyMember *member = &view.members[i];
        PcPartyView_ReadMember(member, mon->pkm);
        member->hp = mon->hp;
        member->maxHp = mon->maxHp;
        member->level = mon->level;
        member->type1 = mon->type1;
        member->type2 = mon->type2;
        member->ability = mon->ability;
        member->item = mon->item;
        member->attack = mon->attack;
        member->defense = mon->defense;
        member->speed = mon->speed;
        member->spAttack = mon->spAttack;
        member->spDefense = mon->spDefense;
        member->inBattle = BPlistMain_CheckPos(work, i) == 1;
        for (u32 j = 0; j < 4; j++) {
            member->moves[j] = mon->moves[j].move;
            member->pp[j] = mon->moves[j].pp;
            member->maxPp[j] = mon->moves[j].maxPp;
        }
    }
    if (shownParty >= 6 || !view.members[shownParty].pkm) {
        for (u32 i = 0; i < 6; i++)
            if (view.members[i].pkm) {
                shownParty = i;
                break;
            }
        view.selected = shownParty;
    }
    if (!PcPartyView_Draw(&view) || !view.count)
        return;
    BPlistPokemon *mon = &work->pokemon[BPlistMain_GetPartySlot(work, shownParty)];
    if (work->page >= 3 && work->page <= 7) {
        char text[96];
        // Each Pokémon's moves come up
        static char movesKey;
        const float shown = PcUi_Shown(&movesKey, shownParty, 0, PC_UI_MOTION_PANEL);
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUi_LineLabel(font,
                       work->page == 5   ? "RESTORE PP"
                       : work->page >= 6 ? "LEARN A MOVE"
                                         : "MOVES",
                       PC_PARTY_INFO_X, PC_PARTY_INFO_Y, PC_PARTY_INFO_R, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_SECTION);
        u32 rows = work->page == 6 ? 5 : 4;
        for (u32 i = 0; i < rows; i++) {
            u32 move = i == 4 ? work->param->move : mon->moves[i].move;
            float y = PC_PARTY_INFO_Y + 36 + i * (200 / rows);
            if (phase == BPLIST_NATIVE_MOVES || phase == BPLIST_NATIVE_MOVE_INFO || phase == BPLIST_NATIVE_PP ||
                phase == BPLIST_NATIVE_FORGET)
                PcUi_Control((PcUiShape){ .rect = { PC_PARTY_INFO_X, y, PC_PARTY_INFO_R - PC_PARTY_INFO_X, 200 / rows } }, (PcUiAction){ PC_UI_ACTION_MENU, i });
            // While the move to forget is asked about, the cursor is on the answers and the mark stays on the move
            PcUi_LineLabel(font, (phase == BPLIST_NATIVE_CONFIRM ? work->param->slot : cursor) == i ? ">" : "", PC_PARTY_INFO_X, y + 3, PC_PARTY_INFO_X + 20, PC_UI_LINK, PC_UI_TEXT_BODY);
            if (move) {
                Name(moveNames, move, PC_PARTY_INFO_X + 22, y, PC_PARTY_INFO_R - 100, PC_UI_INK, PC_UI_TEXT_LABEL);
                PcUi_TypeBadge(PML_MoveGetType(move), i, 6, PC_PARTY_INFO_R - 94, y + 2, 94, 24);
                SDL_snprintf(text, sizeof(text), i == 4 ? "New move" : "PP %u / %u", i == 4 ? 0 : mon->moves[i].pp,
                             i == 4 ? 0 : mon->moves[i].maxPp);
                PcUi_LineLabel(font, text, PC_PARTY_INFO_X + 22, y + 21, PC_PARTY_INFO_R - 100, PC_UI_INK_MUTED, PC_UI_TEXT_CAPTION);
            } else
                PcUi_LineLabel(font, "—", PC_PARTY_INFO_X + 22, y, PC_PARTY_INFO_R - 100, PC_UI_INK_MUTED, PC_UI_TEXT_LABEL);
        }
        PcUi_MotionEnd(motion, (1 - shown) * PC_UI_MOTION_TRAVEL, 0, shown);
    } else {
        PcPartyView_DrawDetails(&view);
    }
    if (phase == BPLIST_NATIVE_SUMMARY) {
        PcPartyView_DrawMoves(&view);
        PcUi_Control((PcUiShape){ .rect = { PC_PARTY_RIGHT_X, PC_PARTY_DETAIL_TOP, PC_PARTY_RIGHT_WIDTH, PC_PARTY_DETAIL_HEIGHT } }, (PcUiAction){ PC_UI_ACTION_MENU, 2 });
    } else if (phase == BPLIST_NATIVE_PARTY && work->param->unk1F != 3) {
        PcPartyView_DrawHeldItem(&view);
        PcUi_Control((PcUiShape){ .rect = { PC_PARTY_RIGHT_X, PC_PARTY_DETAIL_TOP, PC_PARTY_RIGHT_WIDTH, PC_PARTY_DETAIL_HEIGHT } }, (PcUiAction){ PC_UI_ACTION_MENU, shownParty });
        PcUiFrame_ButtonCap(font, PAD_BUTTON_A, "Switch, summary or moves", PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 164);
    } else {
        // The choices and the game's message come up
        static char actionsKey;
        const bool asked = phase == BPLIST_NATIVE_ACTIONS || phase == BPLIST_NATIVE_MOVES ||
                           phase == BPLIST_NATIVE_CONFIRM || phase == BPLIST_NATIVE_MESSAGE;
        const float shown = asked ? PcUi_Shown(&actionsKey, phase, 0, PC_UI_MOTION_PANEL) : 1;
        const PcUiMotion motion = PcUi_MotionBegin();
        DrawPartyActions(work, phase, cursor);
        PcUi_MotionEnd(motion, (1 - shown) * PC_UI_MOTION_TRAVEL, 0, shown);
    }
    PcUiFrame_Footer(font,
                     phase == BPLIST_NATIVE_SUMMARY ? "Left/Right: Pokémon   {A}: Moves   {B}: Back"
                     : work->param->unk1F == 3      ? "Up/Down: Target   V: Front / Back"
                                                    : "Tab: Page   V: Front / Back",
                     "Select", true, true);
}

bool PcBattleMenu_Draw(void) {
    BBagWork *bag = BBagMain_GetNativeWork();
    BPlistWork *party = BPlistMain_GetNativeWork();
    Reset(bag, party);
    if (!bag && !party)
        return false;
    if (!itemNames) {
        itemNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ITEM_NAMES, HEAPID_SYSTEM);
        moveNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_MOVE_NAMES, HEAPID_SYSTEM);
        moveDescriptions = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_BTL_MAIN_13, HEAPID_SYSTEM);
    }
    PcGx.vertex_count = 0;
    PcGx.menu_layer_count = 0;
    PcGx.composite_scene = false;
    PcGx.battle_ui = false;
    PcUi_BeginControls(bag ? (void *)bag : (void *)party, inputPhase);
    if (party && BPlistMain_GetNativePhase(party) == BPLIST_NATIVE_MESSAGE)
        PcUi_Control((PcUiShape){ .rect = PcUiFrame_MenuLayout().content }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
    if (bag) {
        if (!PcUi_Begin())
            return false;
        DrawBag(bag);
    } else
        DrawParty(party);
    return true;
}
