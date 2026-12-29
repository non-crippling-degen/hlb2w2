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
#include "pml/move.h"
#include "pml/poke_party.h"
#include "pml/species_names.h"
#include "ui_assets.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_widgets.h"

// The work of the screen that is up, the Bag's or the party's, both NULL with neither: another starts all afresh
static struct {
    BBagWork *bag;
    BPlistWork *party;
    unsigned phase;
} open;
// What came in between two ticks, for the next: keys from events, and a place of the game's cursor, a pocket of the Bag
// or a tab of the party that a click or a key asked for, -1 for none
typedef struct {
    Uint16 keys;
    int place, pocket, tab;
} Asked;
static const Asked nothing = { 0, -1, -1, -1 };
static Asked asked;
static PcUiRepeat repeat;
// The party as the player sees it: the Pokémon shown, which way its picture faces, and whether a list opened to switch
// has had its cursor put on one that can come in
static struct {
    u32 member;
    bool backView, placed;
} list;
// The game's font and words
static struct {
    Font *font;
    MsgData *items, *moves, *descriptions;
} words;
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
static const char *const pocketNames[] = { "HP / PP", "STATUS", "POKÉ BALLS", "BATTLE ITEMS" };

bool PcBattleMenu_IsActive(void) {
    return BBagMain_GetNativeWork() || BPlistMain_GetNativeWork();
}

// The item in a slot of a pocket, or NULL past its last. The Wonder Launcher's list, longer than a pocket, runs on into
// the room of the pockets after its own.
static const BagItem *BagSlot(const BBagWork *bag, u32 pocket, u32 slot) {
    return slot < bag->itemCount[pocket] ? &bag->items[pocket + slot / BAG_POCKET_SLOTS][slot % BAG_POCKET_SLOTS]
                                         : NULL;
}

// Whether the item used last can be taken again: it is still in the pocket it came from
static bool BagHasLast(const BBagWork *bag) {
    const BagItem *item;
    for (u32 i = 0;
         bag->lastItem && bag->lastPocket < SDL_arraysize(bag->items) && (item = BagSlot(bag, bag->lastPocket, i)); i++)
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
        return !bag->param->mode && (phase == BBAG_NATIVE_ITEMS || asked.pocket >= 0);
    return phase == BBAG_NATIVE_ITEMS
               ? asked.pocket < 0
               : (phase == BBAG_NATIVE_USE || phase == BBAG_NATIVE_MESSAGE) && phaseTicks >= BAG_SETTLE;
}

// What a place of the game's party screens is, by phase: its cursor walks `places` of them in one column. Where they
// are a list of moves, moveEnd is where the stops past the four moves end. The detail panel's choices stand for the
// places from `first` on.
typedef struct {
    u8 places, moveEnd, first;
    bool members;
    const char *choices[4];
} PartyScreen;
static const PartyScreen partyScreens[BPLIST_NATIVE_MESSAGE + 1] = {
    [BPLIST_NATIVE_PARTY] = { .places = 7, .members = true },
    [BPLIST_NATIVE_POSITION] = { .places = 7, .members = true },
    [BPLIST_NATIVE_ACTIONS] = { .places = 4, .choices = { "Switch in", "Summary", "Moves", "Back" } },
    [BPLIST_NATIVE_SUMMARY] = { .places = 4 },
    [BPLIST_NATIVE_MOVES] = { .places = 8,
                              .moveEnd = 8,
                              .first = 4,
                              .choices = { "Previous Pokémon", "Next Pokémon", "Summary", "Back" } },
    [BPLIST_NATIVE_MOVE_INFO] = { .places = 5, .moveEnd = 4 },
    [BPLIST_NATIVE_PP] = { .places = 5, .moveEnd = 4 },
    // The move to be learned is the fifth of the moves to forget
    [BPLIST_NATIVE_FORGET] = { .places = 6, .moveEnd = 5 },
    [BPLIST_NATIVE_CONFIRM] = { .places = 2, .choices = { "Learn this move", "Cancel" } },
};

// The pocket the Bag opens on: that of the last item used, or the first that holds anything; the catching lesson goes
// to the Poké Balls by itself
static u32 OpeningPocket(const BBagWork *bag) {
    if (bag->param->mode)
        return bag->param->mode == 2 ? 2 : bag->pocket;
    // (asked of the cursor itself: the Bag forgets the pocket with an item that has run out)
    BagCursor *cursor = bag->param->bagCursor;
    const u32 last = BagCursor_GetBattleLastPocket(cursor);
    if (BagCursor_GetBattleLastItem(cursor) && last < SDL_arraysize(bag->items) && bag->itemCount[last])
        return last;
    u32 pocket = bag->pocket;
    for (u32 i = 0; i < 4 && !bag->itemCount[pocket]; i++)
        pocket = i;
    return pocket;
}

static void Open(BBagWork *bag, BPlistWork *party) {
    if (open.party)
        PcDexMedia_Free();
    open.bag = bag;
    open.party = party;
    asked = nothing;
    repeat = (PcUiRepeat){ .previous = PC_UI_KEYS_CARRIED };
    SDL_zero(list);
    bagCache = (PcBagViewCache){ 0 };
    leftRow = -1;
    wantsLast = leaving = fromEnd = pulse = silenced = false;
    swallowed = heldOver = 0;
    bagPhase = BBAG_NATIVE_WAIT;
    if (bag)
        shownPocket = OpeningPocket(bag);
}

// Takes note of the screen that is up and of its phase. False with neither.
static bool Follow(void) {
    BBagWork *bag = BBagMain_GetNativeWork();
    BPlistWork *party = BPlistMain_GetNativeWork();
    const unsigned phase = bag     ? (unsigned)BBagMain_GetNativePhase(bag)
                           : party ? (unsigned)BPlistMain_GetNativePhase(party)
                                   : 0;
    const bool other = bag != open.bag || party != open.party;
    if (other)
        Open(bag, party);
    if (other || phase != open.phase) {
        // What was asked of one phase is not for the next
        asked.keys = 0;
        asked.place = -1;
        phaseTicks = 0;
        open.phase = phase;
    }
    return bag || party;
}

static const void *Owner(void) {
    return open.bag ? (const void *)open.bag : (const void *)open.party;
}

static BPlistPokemon *Member(BPlistWork *party, u32 place) {
    return &party->pokemon[BPlistMain_GetPartySlot(party, place)];
}

// The move in a place of the list on the screen: a Pokémon's four, and after them the one it is to learn
static u32 MoveAt(const BPlistWork *party, const BPlistPokemon *mon, u32 place) {
    if (place < 4)
        return mon->moves[place].move;
    return place == 4 && party->page == 6 ? party->param->move : 0;
}

// Whether the cursor may stand on a place of the party's screens: on what is drawn and there, so not on an empty place
// or move, nor on the game's Back where the port draws no cursor for it (B goes back)
static bool PartyStop(BPlistWork *party, const PartyScreen *screen, u32 place) {
    if (screen->members)
        return place < 6 && BPlistMain_CheckPos(party, place);
    if (!screen->moveEnd)
        return true;
    if (place >= 4)
        return place < screen->moveEnd;
    return MoveAt(party, Member(party, party->param->partyIndex), place) != 0;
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
        if (asked.pocket == bag->pocket)
            asked.pocket = -1;
        if (arrived) {
            // Where the game remembers it, or on the last item if that one is used up
            const u32 row = bag->param->rows[bag->pocket];
            BBagMain_SetNativeCursor(bag,
                                     fromEnd || row > 5 || !BBagItem_GetSlotItem(bag, row) ? BagRow(bag, true) : row);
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
        asked.pocket = ((asked.pocket >= 0 ? asked.pocket : bag->pocket) + turn + 4) % 4;
        BagSound(bag, SEQ_SE_SELECT1);
    }
    if (asked.pocket >= 0)
        shownPocket = asked.pocket;
    else if (bag->page)
        shownPocket = bag->pocket;
    const bool walks = whole && (phase == BBAG_NATIVE_POCKETS ||
                                 (phase == BBAG_NATIVE_ITEMS && (leaving || wantsLast || asked.pocket >= 0)));
    // What is pressed on the way is let go, and so is what comes with a message, before it can be read
    if (walks || phase == BBAG_NATIVE_WAIT || (phase == BBAG_NATIVE_MESSAGE && phaseTicks < BAG_SETTLE)) {
        swallowed |= keys & (PAD_BUTTON_A | PAD_BUTTON_B);
        keys &= ~(PAD_BUTTON_A | PAD_BUTTON_B);
        asked.place = -1;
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
            asked.place = direction < 0 ? 7 : 8;
        } else if (last) {
            BBagMain_SetNativeCursor(bag, (row + last + 1 + direction) % (last + 1));
            BagSound(bag, SEQ_SE_SELECT1);
        }
    }
    // Going back wins over a choice made in the same tick
    if (keys & pressed & PAD_BUTTON_B) {
        keys &= ~PAD_BUTTON_A;
        asked.place = -1;
    }
    if (asked.place >= 0) {
        const int row = CursorMove_GetPos(bag->cursorMove);
        if (BBagMain_SetNativeCursor(bag, asked.place)) {
            keys |= PAD_BUTTON_A;
            if (phase == BBAG_NATIVE_ITEMS && asked.place > 6) {
                leftPage = bag->param->pages[bag->pocket];
                leftRow = row;
            }
        }
        asked.place = -1;
    }
    return keys;
}

// A list opened to switch starts on the first Pokémon that can come in, not on the one leaving
static void StartOnReserve(BPlistWork *party) {
    for (u32 i = 0; i < 6 && party->param->unk1F < 3; i++)
        if (BPlistMain_CheckPos(party, i) == 2 && Member(party, i)->hp) {
            BPlistMain_SetNativeCursor(party, i);
            return;
        }
}

// A tab asked for is reached a screen at a time: the first is the party, which B leads back to, the second a Pokémon's
// summary, by way of its actions. Gives back the key that gets on towards it.
static Uint16 TurnTab(BPlistNativePhase phase) {
    if (asked.tab < 0 || !partyScreens[phase].places)
        return 0;
    if (phase == (asked.tab ? BPLIST_NATIVE_SUMMARY : BPLIST_NATIVE_PARTY)) {
        asked.tab = -1;
    } else if (asked.tab && phase == BPLIST_NATIVE_PARTY) {
        asked.place = list.member;
    } else if (asked.tab && phase == BPLIST_NATIVE_ACTIONS) {
        asked.place = 1;
        asked.tab = -1;
    } else {
        return PAD_BUTTON_B;
    }
    return 0;
}

// Up and down go round the screen's one column, past what is no stop
static void StepColumn(BPlistWork *party, const PartyScreen *screen, bool up) {
    const u32 count = screen->places, from = CursorMove_GetPos(party->cursorMove);
    u32 place = from;
    do
        place = (place + (up ? count - 1 : 1)) % count;
    while (place != from && !PartyStop(party, screen, place));
    if (place != from && BPlistMain_SetNativeCursor(party, place) && party->param->unk40)
        GFL_SndSEPlay(SEQ_SE_SELECT1);
}

static Uint16 PartyKeys(BPlistWork *party, Uint16 keys, Uint16 pressed, Uint16 moved) {
    const BPlistNativePhase phase = BPlistMain_GetNativePhase(party);
    const PartyScreen *screen = &partyScreens[phase];
    if (!list.placed && phase == BPLIST_NATIVE_PARTY) {
        list.placed = true;
        StartOnReserve(party);
    }
    if (party->param->unk1F != 3 && (pressed & (PAD_BUTTON_L | PAD_BUTTON_R)))
        asked.tab = (pressed & PAD_BUTTON_R) != 0;
    if (screen->places && !CursorMove_IsCursorVisible(party->cursorMove))
        CursorMove_SetCursorVisible(party->cursorMove, TRUE);
    keys |= TurnTab(phase);
    if (phase == BPLIST_NATIVE_SUMMARY) {
        // Its arrows turn to the Pokémon before and after, and A to the moves
        if (moved)
            asked.place = (moved & (PAD_KEY_UP | PAD_KEY_LEFT)) == 0;
        else if (pressed & PAD_BUTTON_A)
            asked.place = 2;
    } else if (screen->places && (moved & (PAD_KEY_UP | PAD_KEY_DOWN))) {
        // One column, so Left and Right do nothing
        StepColumn(party, screen, (moved & PAD_KEY_UP) != 0);
    }
    if (asked.place >= 0 && BPlistMain_SetNativeCursor(party, asked.place))
        keys |= PAD_BUTTON_A;
    asked.place = -1;
    if (phase == BPLIST_NATIVE_WAIT)
        keys &= ~(PAD_BUTTON_A | PAD_BUTTON_B);
    return keys;
}

Uint16 PcBattleMenu_FilterKeys(Uint16 keys) {
    if (!Follow())
        return keys;
    keys |= asked.keys;
    asked.keys = 0;
    if (keys & PAD_BUTTON_START)
        keys = (keys & ~PAD_BUTTON_START) | PAD_BUTTON_A;
    const Uint16 arrows = PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT;
    const Uint16 directions = keys & arrows, pressed = keys & ~repeat.previous;
    const Uint16 moved = PcUiRepeat_Read(&repeat, keys);
    // The cursors are moved here, so the game hears of no arrow
    keys &= ~(arrows | PAD_BUTTON_L | PAD_BUTTON_R);
    if (open.party)
        return PartyKeys(open.party, keys, pressed, moved);
    const int step = !moved ? 0 : moved & (PAD_KEY_UP | PAD_KEY_LEFT) ? -1 : 1;
    keys = BagKeys(open.bag, keys, pressed, directions, step);
    phaseTicks++;
    return keys;
}

static void TurnPicture(const BPlistWork *party) {
    list.backView = !list.backView;
    if (party->param->unk40)
        PcUi_Sound(PC_UI_SOUND_PAGE);
}

// The host's own keys of the party screen: its next tab, and the Pokémon from behind
static void PartyShortcut(const BPlistWork *party, const SDL_Event *event) {
    if (PcUi_HostShortcut(event, SDL_SCANCODE_TAB) && party->param->unk1F != 3)
        asked.tab = party->page != 2;
    if (PcUi_HostShortcut(event, SDL_SCANCODE_V))
        TurnPicture(party);
}

static void TakeClick(PcUiAction action) {
    switch (action.kind) {
    case PC_UI_ACTION_KEY:
        asked.keys |= action.value;
        if (action.value & PAD_BUTTON_B)
            asked.tab = -1;
        break;
    case PC_UI_ACTION_TAB:
        *(open.bag ? &asked.pocket : &asked.tab) = action.value;
        break;
    case PC_UI_ACTION_MENU:
        asked.place = action.value;
        break;
    case PC_UI_ACTION_CUSTOM:
        if (open.party)
            TurnPicture(open.party);
        break;
    default:
        break;
    }
}

bool PcBattleMenu_HandleEvent(PcVideo *video, const SDL_Event *event) {
    if (!Follow())
        return false;
    const Uint16 key = PcUi_MenuEventKey(event);
    asked.keys |= key;
    if (key & PAD_BUTTON_B)
        asked.tab = -1;
    if (event->type == SDL_EVENT_KEY_DOWN) {
        if (open.party)
            PartyShortcut(open.party, event);
        return true;
    }
    if (event->type == SDL_EVENT_MOUSE_WHEEL)
        return true;
    if (event->type != SDL_EVENT_MOUSE_BUTTON_DOWN || event->button.button != SDL_BUTTON_LEFT)
        return false;
    const PcUiAction action = PcUi_PointerAction(video, event, Owner(), open.phase);
    if (!open.bag || BagTakes(open.bag, action.kind))
        TakeClick(action);
    return true;
}

// An entry of the game's words, until the next one is asked for
static const u16 *Words(MsgData *data, u32 id) {
    static u16 text[256];
    GFL_MsgDataLoadRawStr(data, id, text, SDL_arraysize(text));
    return text;
}

// Under the item: what was asked about it, what the game says, or the item used last and the way out
static void DrawBagActions(BBagWork *work, BBagNativePhase phase) {
    const float left = PC_BAG_ACTION_LEFT, right = PC_BAG_ACTION_RIGHT, top = PC_BAG_ACTION_TOP;
    if (phase == BBAG_NATIVE_MESSAGE) {
        if (BagTakes(work, PC_UI_ACTION_KEY))
            PcUi_Control((PcUiShape){ .rect = PcUiFrame_MenuLayout().content },
                         (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
        PcUi_RoleParagraph(words.font, GFL_StrBufGetStringPtr(work->strBuf), left, top, right, PC_BAG_ACTION_BOTTOM,
                           PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        return;
    }
    if (work->page == 2) {
        const u32 cursor = CursorMove_GetPos(work->cursorMove);
        PcUi_LineLabel(words.font, "USE THIS ITEM?", left, top, right, PcUi_Category()->accent, PC_UI_TEXT_VALUE);
        for (u32 i = 0; i < 2; i++)
            PcUi_ButtonLabel(words.font, i ? "Back" : "Use", (PcUiRect){ left, top + 46 + i * 52, right - left, 44 },
                             cursor == i,
                             (PcUiAction){ work->param->mode == 2 ? PC_UI_ACTION_NONE : PC_UI_ACTION_MENU, i });
        return;
    }
    if (!work->param->mode) {
        PcUi_LineLabel(words.font, "LAST USED", left, top, right, PC_UI_MUTED, PC_UI_TEXT_LABEL);
        const PcUiRect rect = { left, top + 28, right - left, 60 };
        const float middle = rect.y + rect.height / 2;
        if (BagHasLast(work)) {
            PcUi_SkinControl(PC_MENU_ROW, rect, false, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_SELECT });
            PcUi_ItemIcon(work->lastItem, 7, rect.x + PC_UI_SPACE_MD, middle - 22, 44);
            PcUi_LineText(words.font, Words(words.items, work->lastItem), rect.x + 68,
                          PcUi_RoleLineTop(words.font, PC_UI_TEXT_VALUE, PcUi_Style(PC_UI_TEXT_VALUE)->scale, middle),
                          right - 80, PC_UI_WHITE, PC_UI_TEXT_VALUE);
            PcUiFrame_ButtonCap(words.font, PAD_BUTTON_SELECT, NULL, right - 56, middle);
        } else
            PcUi_BoxLabel(words.font,
                          BagCursor_GetBattleLastItem(work->param->bagCursor) ? "None left" : "No item used yet", rect,
                          0, PC_UI_DISABLED, PC_UI_TEXT_BODY);
    }
    PcUi_ButtonLabel(words.font, "Back to battle", (PcUiRect){ left, PC_BAG_ACTION_BOTTOM - 44, right - left, 44 },
                     false,
                     (PcUiAction){ work->param->mode == 2 ? PC_UI_ACTION_NONE : PC_UI_ACTION_KEY, PAD_BUTTON_B });
}

static void DrawBag(BBagWork *work) {
    const BBagNativePhase phase = BBagMain_GetNativePhase(work);
    const u32 mode = work->param->mode, pocket = shownPocket, page = work->param->pages[pocket],
              pages = work->lastPage[pocket] + 1;
    words.font = work->param->font;
    // A pocket's tab says how many kinds of item it holds. The Wonder Launcher's list has no pockets, and a Bag opened
    // for a ball has the balls' alone.
    char heading[48], labels[4][32];
    const char *tabs[4];
    const u32 first = mode == 3 ? 2 : 0, count = mode == 1 || mode == 3 ? 1 : 4;
    for (u32 i = 0; i < count; i++) {
        SDL_snprintf(labels[i], sizeof(labels[i]), "%s  %u", mode == 1 ? "WONDER LAUNCHER" : pocketNames[first + i],
                     work->itemCount[first + i]);
        tabs[i] = labels[i];
    }
    heading[0] = 0;
    if (pages > 1)
        SDL_snprintf(heading, sizeof(heading), "PAGE %u / %u", page + 1, pages);
    // The controls of a page keep their look while the Bag is on its way from one to the next, a fraction of a second
    // in which BagTakes refuses them. The catching lesson works by itself.
    const bool offered = work->page != 2 && mode != 2;
    PcBagView view = { .font = words.font,
                       .itemNames = words.items,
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
    u32 row = phase == BBAG_NATIVE_ITEMS && bagPhase == phase && pocket == work->pocket
                  ? (u32)CursorMove_GetPos(work->cursorMove)
              : leftRow >= 0 && page == leftPage ? (u32)leftRow
              : fromEnd                          ? 5
                                                 : (u32)work->param->rows[pocket];
    const BagItem *item;
    for (u32 i = 0; i < 6 && (item = BagSlot(work, pocket, page * 6 + i)); i++)
        view.rows[view.rowCount++] =
            (PcBagViewRow){ .item = item->item, .count = item->count, .value = i, .enabled = offered };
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
            PcUi_CenteredButtonLabel(words.font, i ? "Next page" : "Previous page",
                                     (PcUiRect){ PC_BAG_LIST_LEFT + i * 304, PC_BAG_LIST_BOTTOM - 40, 296, 40 }, false,
                                     true, (PcUiAction){ offered ? PC_UI_ACTION_MENU : PC_UI_ACTION_NONE, 7 + i });
    DrawBagActions(work, phase);
    // The hints of the moment
    if (phase == BBAG_NATIVE_MESSAGE)
        PcUiFrame_Footer(words.font, "{A}: Continue", NULL, false, false);
    else if (mode == 2)
        PcUiFrame_Footer(words.font, NULL, NULL, false, false);
    else if (work->page == 2)
        PcUiFrame_Footer(words.font, "Up/Down: Choose", "Confirm", false, true);
    else if (!view.rowCount)
        PcUiFrame_Footer(words.font,
                         mode               ? "{B}: Back"
                         : BagHasLast(work) ? "{B}: Back   Left/Right: Pocket   {SELECT}: Last used"
                                            : "{B}: Back   Left/Right: Pocket",
                         NULL, false, false);
    else
        PcUiFrame_Footer(words.font,
                         mode               ? "Up/Down: Item"
                         : BagHasLast(work) ? "Up/Down: Item   Left/Right: Pocket   {SELECT}: Last used"
                                            : "Up/Down: Item   Left/Right: Pocket",
                         "Select", false, true);
}

static bool MovesPage(const BPlistWork *party) {
    return party->page >= 3 && party->page <= 7;
}

// A control over the whole of the detail panel
static void DetailControl(int place) {
    const PcUiRect rect = { PC_PARTY_RIGHT_X, PC_PARTY_DETAIL_TOP, PC_PARTY_RIGHT_WIDTH, PC_PARTY_DETAIL_HEIGHT };
    PcUi_Control((PcUiShape){ .rect = rect }, (PcUiAction){ PC_UI_ACTION_MENU, place });
}

// What the move in hand does, and the way back
static void DrawMoveDetail(const BPlistWork *work, const BPlistPokemon *mon, u32 cursor) {
    const u32 move = MoveAt(work, mon, work->page == 4 || work->page == 7 ? work->param->slot : cursor);
    if (move) {
        char value[96];
        SDL_snprintf(value, sizeof(value), "Power %u     Accuracy %u", PML_MoveGetParam(move, MOVE_PARAM_POWER),
                     PML_MoveGetParam(move, MOVE_PARAM_ACCURACY));
        PcUi_LineLabel(words.font, value, PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y, PC_PARTY_DETAIL_R, PC_UI_DEFAULT_COLOR,
                       PC_UI_TEXT_LABEL);
        PcUi_RoleParagraph(words.font, Words(words.descriptions, move), PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 34,
                           PC_PARTY_DETAIL_R, PC_PARTY_DETAIL_Y + 132, PC_UI_WHITE, PC_UI_TEXT_LABEL);
    }
    const PcUiRect back = { PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 140, PC_PARTY_DETAIL_R - PC_PARTY_DETAIL_X, 28 };
    PcUi_Control((PcUiShape){ .rect = back }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_B });
    PcUiFrame_ButtonCap(words.font, PAD_BUTTON_B, "Back", PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 150);
}

// What a Pokémon is being chosen for
static void DrawPrompt(const BPlistWork *work) {
    const bool target = work->param->unk1F == 3;
    PcUi_LineLabel(words.font, target ? "CHOOSE A TARGET" : "CHOOSE A POKÉMON", PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y,
                   PC_PARTY_DETAIL_R, PC_UI_CYAN, PC_UI_TEXT_BODY);
    if (!target) {
        PcUiFrame_ButtonCap(words.font, PAD_BUTTON_A, "Switch, summary or moves", PC_PARTY_DETAIL_X,
                            PC_PARTY_DETAIL_Y + 62);
        return;
    }
    PcUi_LineText(words.font, Words(words.items, work->param->item), PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 44,
                  PC_PARTY_DETAIL_R, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    PcUi_LineLabel(words.font, "Select the Pokémon to use it on.", PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y + 92,
                   PC_PARTY_DETAIL_R, PC_UI_MUTED, PC_UI_TEXT_STAT_LABEL);
}

// The lower right panel: the summary's moves, the Pokémon under the cursor, or the matter in hand
static void DrawDetail(BPlistWork *work, const PcPartyView *view, BPlistNativePhase phase, u32 cursor) {
    const PartyScreen *screen = &partyScreens[phase];
    if (phase == BPLIST_NATIVE_SUMMARY) {
        PcPartyView_DrawMoves(view);
        DetailControl(2);
    } else if (phase == BPLIST_NATIVE_PARTY && work->param->unk1F != 3) {
        PcPartyView_DrawHeldItem(view);
        DetailControl(list.member);
        PcUiFrame_ButtonCap(words.font, PAD_BUTTON_A, "Switch, summary or moves", PC_PARTY_DETAIL_X,
                            PC_PARTY_DETAIL_Y + 164);
    } else if (phase == BPLIST_NATIVE_MESSAGE) {
        PcUi_RoleParagraph(words.font, GFL_StrBufGetStringPtr(work->strBuf), PC_PARTY_DETAIL_X, PC_PARTY_DETAIL_Y,
                           PC_PARTY_DETAIL_R, PC_PARTY_DETAIL_Y + 159, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    } else if (screen->choices[0]) {
        for (u32 i = 0; i < SDL_arraysize(screen->choices) && screen->choices[i]; i++)
            PcPartyView_Choice(words.font, screen->choices[i], NULL, i, cursor == screen->first + i,
                               (PcUiAction){ PC_UI_ACTION_MENU, screen->first + i });
    } else if (MovesPage(work)) {
        DrawMoveDetail(work, Member(work, list.member), cursor);
    } else {
        DrawPrompt(work);
    }
}

// The upper right panel while moves are looked at, restored or learned
static void DrawMoveList(const BPlistWork *work, const BPlistPokemon *mon, BPlistNativePhase phase, u32 cursor) {
    const char *title = work->page == 5 ? "RESTORE PP" : work->page >= 6 ? "LEARN A MOVE" : "MOVES";
    PcUi_LineLabel(words.font, title, PC_PARTY_INFO_X, PC_PARTY_INFO_Y, PC_PARTY_INFO_R, PC_UI_DEFAULT_COLOR,
                   PC_UI_TEXT_SECTION);
    const u32 rows = work->page == 6 ? 5 : 4, height = 200 / rows;
    // While the move to forget is asked about, the cursor is on the answers and the mark stays on the move
    const u32 marked = phase == BPLIST_NATIVE_CONFIRM ? work->param->slot : cursor;
    const float left = PC_PARTY_INFO_X + 22, right = PC_PARTY_INFO_R - 100;
    for (u32 i = 0; i < rows; i++) {
        const float y = PC_PARTY_INFO_Y + 36 + i * height;
        if (partyScreens[phase].moveEnd) {
            const PcUiRect row = { PC_PARTY_INFO_X, y, PC_PARTY_INFO_R - PC_PARTY_INFO_X, height };
            PcUi_Control((PcUiShape){ .rect = row }, (PcUiAction){ PC_UI_ACTION_MENU, i });
        }
        if (i == marked)
            PcUi_LineLabel(words.font, ">", PC_PARTY_INFO_X, y + 3, PC_PARTY_INFO_X + 20, PC_UI_LINK, PC_UI_TEXT_BODY);
        const u32 move = MoveAt(work, mon, i);
        if (!move) {
            PcUi_LineLabel(words.font, "—", left, y, right, PC_UI_INK_MUTED, PC_UI_TEXT_LABEL);
            continue;
        }
        PcUi_LineText(words.font, Words(words.moves, move), left, y, right, PC_UI_INK, PC_UI_TEXT_LABEL);
        PcUi_TypeBadge(PML_MoveGetType(move), i, 6, PC_PARTY_INFO_R - 94, y + 2, 94, 24);
        char pp[32] = "New move";
        if (i < 4)
            SDL_snprintf(pp, sizeof(pp), "PP %u / %u", mon->moves[i].pp, mon->moves[i].maxPp);
        PcUi_LineLabel(words.font, pp, left, y + 21, right, PC_UI_INK_MUTED, PC_UI_TEXT_CAPTION);
    }
}

// A Pokémon as the party view shows it, with the battle's figures over the party's own
static void ReadMember(PcPartyMember *to, const BPlistPokemon *from) {
    PcPartyView_ReadMember(to, from->pkm);
    to->level = from->level, to->hp = from->hp, to->maxHp = from->maxHp;
    to->type1 = from->type1, to->type2 = from->type2;
    to->ability = from->ability, to->item = from->item;
    to->attack = from->attack, to->defense = from->defense, to->speed = from->speed;
    to->spAttack = from->spAttack, to->spDefense = from->spDefense;
    for (u32 i = 0; i < SDL_arraysize(from->moves); i++) {
        to->moves[i] = from->moves[i].move;
        to->pp[i] = from->moves[i].pp;
        to->maxPp[i] = from->moves[i].maxPp;
    }
}

// The six of the list. The one shown is the one under the cursor, or the one the screen is about; failing both the one
// shown before, or the first there is.
static PcPartyView ReadParty(BPlistWork *work, BPlistNativePhase phase, u32 cursor) {
    const u32 about = work->page == 0 || work->page == 8 ? cursor : work->param->partyIndex;
    if (about < 6 && BPlistMain_CheckPos(work, about))
        list.member = about;
    PcPartyView view = { .font = words.font,
                         .marked = 0xff,
                         .overview = work->page == 2,
                         .backView = list.backView,
                         .section = "BATTLE",
                         .rowAction = PC_UI_ACTION_MENU,
                         .interactiveRows = partyScreens[phase].members,
                         .interactiveTabs =
                             work->param->unk1F != 3 && phase != BPLIST_NATIVE_WAIT && phase != BPLIST_NATIVE_MESSAGE };
    u32 first = 6;
    for (u32 i = 0; i < 6; i++) {
        const BPlistPokemon *mon = Member(work, i);
        if (!mon->pkm)
            continue;
        ReadMember(&view.members[i], mon);
        view.members[i].inBattle = BPlistMain_CheckPos(work, i) == 1;
        view.count++;
        first = SDL_min(first, i);
    }
    if (view.count && (list.member >= 6 || !view.members[list.member].pkm))
        list.member = first;
    view.selected = list.member;
    return view;
}

static void DrawParty(BPlistWork *work) {
    words.font = work->param->font;
    const BPlistNativePhase phase = BPlistMain_GetNativePhase(work);
    const u32 cursor = CursorMove_GetPos(work->cursorMove);
    const PcPartyView view = ReadParty(work, phase, cursor);
    if (!PcPartyView_Draw(&view) || !view.count)
        return;
    if (MovesPage(work))
        DrawMoveList(work, Member(work, list.member), phase, cursor);
    else
        PcPartyView_DrawDetails(&view);
    DrawDetail(work, &view, phase, cursor);
    const char *hint = phase == BPLIST_NATIVE_SUMMARY ? "Left/Right: Pokémon   {A}: Moves   {B}: Back"
                       : work->param->unk1F == 3      ? "Up/Down: Target   V: Front / Back"
                                                      : "Tab: Page   V: Front / Back";
    PcUiFrame_Footer(words.font, hint, "Select", true, true);
}

static void LoadWords(void) {
    const struct {
        MsgData **data;
        u32 bank;
    } banks[] = { { &words.items, TEXT_BANK_ITEM_NAMES },
                  { &words.moves, TEXT_BANK_MOVE_NAMES },
                  { &words.descriptions, TEXT_BANK_BTL_MAIN_13 } };
    for (u32 i = 0; i < SDL_arraysize(banks); i++)
        if (!*banks[i].data)
            *banks[i].data = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, banks[i].bank, HEAPID_SYSTEM);
}

bool PcBattleMenu_Draw(void) {
    if (!Follow())
        return false;
    LoadWords();
    // The screen is the port's whole: nothing of the game's picture is left under it
    PcGx.vertex_count = PcGx.menu_layer_count = 0;
    PcGx.composite_scene = PcGx.battle_ui = false;
    PcUi_BeginControls(Owner(), open.phase);
    // A click anywhere on the panel reads a message of the party's on; the Bag sees to its own
    if (open.party && open.phase == BPLIST_NATIVE_MESSAGE)
        PcUi_Control((PcUiShape){ .rect = PcUiFrame_MenuLayout().content },
                     (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
    if (open.party) {
        DrawParty(open.party);
        return true;
    }
    if (!PcUi_Begin())
        return false;
    DrawBag(open.bag);
    return true;
}
