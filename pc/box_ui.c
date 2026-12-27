#include "box_ui.h"
#include "app/box2.h"
#include "app/box2_main.h"
#include "constants/arc.h"
#include "constants/pokemon.h"
#include "constants/text_banks.h"
#include "gfl/key.h"
#include "gfl/msg.h"
#include "boot.h"
#include "boot_internal.h"
#include "gfl/proc.h"
#include "gfl/str.h"
#include "pml/move.h"
#include "pml/poke_party.h"
#include "save/box.h"
#include "system/app_taskmenu.h"
#include "text/system/btl_pokeparam_box_main_save_init.h"
#include "gx_backend.h"
#include "menu_skin.h"
#include "ui_assets.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_space.h"
#include "app/box2_obj.h"
#include "app/box_search.h"
#include "system/poke_icon.h"
#include "gfl/arc_util.h"
#include "ui_theme.h"
#include "ui_widgets.h"

// The PC Box keeps the game's own tray, party and menus, which the keys drive as they did the lower screen. The port
// lays them out its own way (pc/UI_DESIGN.md, section 13): the party always at the left, the whole box in the
// middle, and at the right the Pokémon under the cursor, whose lower half gives way to what the game asks: the
// actions, the markings, the list of boxes, a yes or a no. Nothing of the game's screen is shown but its wallpaper.
// On the lower screen the party is in a frame that slides over the tray, so a place of the port's screen is not one
// place of the game's: PcBoxUi_Touch says where each is at the moment, and Along the other way.
enum {
    PARTY_LEFT = PC_UI_MENU_PANEL_LEFT + PC_UI_MENU_PADDING, PARTY_WIDTH = 186,
    BAR_TOP = PC_UI_MENU_PANEL_TOP + PC_UI_MENU_HEADER + 2 + PC_UI_SPACE_MD, BAR_HEIGHT = 36,
    BODY_LEFT = 270, BODY_TOP = 150, BODY_WIDTH = 530, BODY_HEIGHT = 430,
    ROW_TOP = 592, ROW_HEIGHT = 40, ROW_BOTTOM = ROW_TOP + ROW_HEIGHT,
    CARD_WIDTH = 88, CARD_HEIGHT = 138, CARD_GAP_X = 10, CARD_GAP_Y = 8,
    SIDE_LEFT = 820, SIDE_WIDTH = 396, SIDE_PAD = PC_UI_SPACE_LG,
    LOWER_TOP = 366, LOWER_STRIDE = 44, LOWER_ROW = 36, ARROW_WIDTH = 44
};
// The tray on the 384 by 216 canvas, for what the frame has to know of it (pc/boot_scene.c)
const PcViewport PcBoxUi_Scene = { 81, 45, 159, 129 };

// The game's own numbers: its tray on the lower screen, and the thirty places in it; the party's frame, its six
// places from the frame's corner, and where it stands: at the left over the tray, at the right beside it, or below
enum { TRAY_LEFT = 6, TRAY_TOP = 36, TRAY_RIGHT = 162, TRAY_BOTTOM = 164, CELL = 24, CELLS_LEFT = 12, CELLS_TOP = 40 };
enum { FRAME_WIDTH = 88, FRAME_HEIGHT = 120, FRAME_LEFT = 2, FRAME_RIGHT = 21, FRAME_UP = 6, FRAME_BELOW = 24 };
enum { MENU_IN = 21, MENU_AWAY = 32, MENU_X = 212 };
static const u8 partyPlaces[6][2] = { { 24, 20 }, { 64, 28 }, { 24, 52 }, { 64, 60 }, { 24, 84 }, { 64, 92 } };
// The game's sprites stand this far over the middle of the place they are at
enum { ICON_RISE = 4, CURSOR_RISE = 16 };
static const float across = (float)BODY_WIDTH / (TRAY_RIGHT - TRAY_LEFT), down = (float)BODY_HEIGHT / (TRAY_BOTTOM - TRAY_TOP);

static MsgData *itemNames, *abilityNames, *natureNames, *moveNames;
static StrBuf *boxName;
// The game's own buttons on the lower screen, which the port's tap
enum {
    ARROW_Y = 28, ARROW_LEFT_X = 16, ARROW_RIGHT_X = 151, NAME_X = 84, WAYS_Y = 5, BOTTOM_Y = 180, WIDE_X = 44, SUMMARY_X = 124,
    FIND_X = 180, CLOSE_X = 212, BACK_X = 244, NOWHERE_X = 165, NOWHERE_Y = 100, SCROLL_UP_Y = 5, SCROLL_DOWN_Y = 163, OWNER_BOX = 1, OWNER_SEARCH
};
static int owner;
// A tap asked for by an event, made when the game next reads its input: the arrow, and for how many ticks more
static unsigned tapX, tapY = ARROW_Y, tapTicks;
// A click on one of the search's controls is a tap where the game has it: its place is the action's value
enum { TAP_ACTION = 0x10000 };
static PcUiAction TapAction(unsigned x, unsigned y) {
    return (PcUiAction){ PC_UI_ACTION_CUSTOM, (int)(TAP_ACTION | x | y << 8) };
}
// The hint for going back takes a click also while the game's own button for it is away, under a menu
static bool backClicked;
static void Tap(unsigned x, unsigned y) {
    tapX = x;
    tapY = y;
    tapTicks = 3;
}

// A place that was clicked while the game had it covered or put away: the thirty of the tray, then the party's. The
// port opens or closes the game's party frame, as its own button does, and then taps the place. With the keys the
// cursor alone goes over to the party beside the tray, and back.
enum { NOTHING_WANTED = -1, TRAY_CURSOR = -2, PARTY_CURSOR = 100, WANT_TICKS = 180, MESSAGE_TICKS = 40, WANT_PAUSE = 10 };
static int wanted = NOTHING_WANTED;
static unsigned wantedTicks, wantedPause;
// The party's place that something is dragged over before the game has its frame up: let go there, it is held until
// the frame is, and for how many ticks more
static int dropPlace = NOTHING_WANTED;
static unsigned dropTicks;

// What the pointer last touched, on both screens, and when: while it is held the game's held Pokémon follow it
static struct {
    float x, y, nativeX, nativeY;
    Uint64 at;
} pointer;
// How many reads of the keys ago the player last touched: a touch right after another is still the same one
enum { SAME_TOUCH = 2 };
static unsigned sinceTouch = SAME_TOUCH + 1;
static bool PointerDown(void) {
    return pointer.at && SDL_GetTicks() - pointer.at < 150;
}
static void PointerAt(float x, float y, float nativeX, float nativeY) {
    pointer.x = x;
    pointer.y = y;
    pointer.nativeX = nativeX;
    pointer.nativeY = nativeY;
    pointer.at = SDL_GetTicks();
}

static bool PartyUp(const Box2NativeState *state) {
    return state->partyX >= FRAME_LEFT && state->partyY < FRAME_BELOW;
}
static bool PartySettled(const Box2NativeState *state) {
    return state->partyY == FRAME_UP && (state->partyX == FRAME_LEFT || state->partyX == FRAME_RIGHT);
}
// Whether the frame can come and go at all: to deposit it stays, to withdraw it stays away
static bool PartyMoves(const Box2NativeState *state) {
    return state->mode != BOX2_MODE_DEPOSIT && state->mode != BOX2_MODE_WITHDRAW;
}
static bool PartyOverTray(const Box2NativeState *state) {
    return PartyUp(state) && state->partyX != FRAME_RIGHT;
}
// Where the game has a place at the moment
static void NativePlace(const Box2NativeState *state, u32 place, float *x, float *y) {
    if (place < BOX2_PARTY_POS) {
        *x = CELLS_LEFT + (place % 6) * CELL + CELL / 2;
        *y = CELLS_TOP + (place / 6) * CELL + CELL / 2;
    } else {
        *x = state->partyX * 8 + partyPlaces[place - BOX2_PARTY_POS][0];
        *y = state->partyY * 8 + partyPlaces[place - BOX2_PARTY_POS][1];
    }
}

// One of the game's sprites, if it is shown and on the lower screen (the game parks some beside it)
static bool Actor(u32 id, Box2NativeActor *actor) {
    return Box2Main_GetNativeActor(id, actor) && actor->x > -24 && actor->x < 280 && actor->y > -24 && actor->y < 200;
}
static bool BoxListUp(void) {
    Box2NativeActor actor;
    for (u32 i = 0; i < 6; i++)
        if (Actor(BOX2_ACTOR_TRAY_ICON + i, &actor))
            return true;
    return false;
}

bool PcBoxUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    Box2NativeState state;
    BoxSearchNativeState search;
    const bool searching = BoxSearch_GetNativeState(&search);
    if (!searching && (!PcBoxUi_IsActive() || !Box2Main_GetNativeState(&state)))
        return false;
    if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN && event->button.button == SDL_BUTTON_LEFT) {
        PcUiAction action = PcUi_PointerAction(video, event, &owner, searching ? OWNER_SEARCH : OWNER_BOX);
        if (action.kind == PC_UI_ACTION_CUSTOM && (action.value & TAP_ACTION)) {
            Tap(action.value & 0xff, (action.value >> 8) & 0xff);
            return true;
        }
        if (action.kind == PC_UI_ACTION_KEY && action.value == PAD_BUTTON_B) {
            backClicked = true;
            return true;
        }
    }
    // The search is the port's own panel: a click is a tap on the game's control, and nothing else of the pointer
    // reaches the game's screen, which is not what is shown
    if (searching)
        return event->type == SDL_EVENT_MOUSE_BUTTON_DOWN || event->type == SDL_EVENT_MOUSE_BUTTON_UP ||
               event->type == SDL_EVENT_MOUSE_MOTION;
    // Another box is one tap on the game's own arrow, so whatever it allows at the moment is what happens. The list
    // of boxes turns by its own two.
    if (event->type == SDL_EVENT_MOUSE_WHEEL && event->wheel.y != 0) {
        if (BoxListUp())
            Tap(MENU_X, event->wheel.y > 0 ? SCROLL_UP_Y : SCROLL_DOWN_Y);
        else
            Tap(event->wheel.y > 0 ? ARROW_LEFT_X : ARROW_RIGHT_X, ARROW_Y);
        return true;
    }
    return false; // the game takes it as a touch, where PcBoxUi_Touch says
}

static float TrayX(float x) {
    return BODY_LEFT + (x - TRAY_LEFT) * across;
}
static float TrayY(float y) {
    return BODY_TOP + (y - TRAY_TOP) * down;
}
static PcUiRect Card(u32 slot) {
    return (PcUiRect){ PARTY_LEFT + (slot & 1) * (CARD_WIDTH + CARD_GAP_X), BODY_TOP + (slot >> 1) * (CARD_HEIGHT + CARD_GAP_Y),
                       CARD_WIDTH, CARD_HEIGHT };
}
// Where the Pokémon stands in its card
enum { CARD_ICON_Y = 46 };

// Where the port shows a point of the lower screen that lies in the tray or in the party's frame
static void Shown(const Box2NativeState *state, float x, float y, float *outX, float *outY) {
    const float left = state->partyX * 8, top = state->partyY * 8;
    if (PartyUp(state) && x >= left && x < left + FRAME_WIDTH && y >= top && y < top + FRAME_HEIGHT) {
        const u32 column = x - left < FRAME_WIDTH / 2, slotColumn = column ? 0 : 1;
        const int row = SDL_clamp((int)((y - top - 8 * (float)slotColumn - 4) / 32), 0, 2);
        const u32 slot = row * 2 + slotColumn;
        const PcUiRect card = Card(slot);
        *outX = card.x + card.width / 2 + (x - left - partyPlaces[slot][0]) * across;
        *outY = card.y + CARD_ICON_Y + (y - top - partyPlaces[slot][1]) * down;
        return;
    }
    *outX = TrayX(x);
    *outY = TrayY(y);
}

static bool Inside(float x, float y, float left, float top, float width, float height) {
    return x >= left && x < left + width && y >= top && y < top + height;
}

// The rows of the right side's lower half, for what the game has up there
static PcUiRect LowerRow(u32 row) {
    return (PcUiRect){ SIDE_LEFT + SIDE_PAD, LOWER_TOP + row * LOWER_STRIDE, SIDE_WIDTH - 2 * SIDE_PAD, LOWER_ROW };
}
static PcUiRect MarkRect(u32 mark) {
    const float width = (SIDE_WIDTH - 2 * SIDE_PAD - PC_UI_SPACE_SM) / 2.0f;
    return (PcUiRect){ SIDE_LEFT + SIDE_PAD + (mark & 1) * (width + PC_UI_SPACE_SM), LOWER_TOP + (mark >> 1) * LOWER_STRIDE, width, LOWER_ROW };
}
// The list of boxes: four at a time and the ends of the next, which slide as it is turned; at its right a strip to
// drag it by, and over and under it the two buttons that turn it
enum { LIST_TOP = LOWER_TOP + 20, LIST_BOTTOM = ROW_BOTTOM - 26, LIST_FIRST = 17, LIST_LAST = 153, LIST_STRIDE = 34, GRIP = 40 };
static float ListY(float y) {
    return LIST_TOP + (y - LIST_FIRST) * (LIST_BOTTOM - LIST_TOP) / (LIST_LAST - LIST_FIRST);
}

typedef enum { LOWER_DETAILS, LOWER_MENU, LOWER_MARKS, LOWER_LIST, LOWER_ANSWERS } Lower;
static Lower LowerHalf(const Box2NativeState *state) {
    AppTaskMenuNativeState answers;
    Box2NativeActor mark;
    if (state->yesNo && AppTaskMenu_GetNativeState(state->yesNo, &answers))
        return LOWER_ANSWERS;
    if (Actor(15, &mark))
        return LOWER_MARKS;
    if (BoxListUp())
        return LOWER_LIST;
    return state->menuX <= MENU_IN && state->menuCount ? LOWER_MENU : LOWER_DETAILS;
}

// Where on the lower screen a point of the right side's lower half is
static bool TouchLower(const Box2NativeState *state, float x, float y, float *nativeX, float *nativeY) {
    AppTaskMenuNativeState answers;
    u32 count = 0;
    const Lower lower = LowerHalf(state);
    switch (lower) {
    case LOWER_ANSWERS:
        AppTaskMenu_GetNativeState(state->yesNo, &answers);
        count = answers.count;
        break;
    case LOWER_MENU:
        count = state->menuCount;
        break;
    case LOWER_LIST: {
        const PcUiRect row = LowerRow(0);
        const float right = row.x + row.width;
        *nativeX = x < right - GRIP ? MENU_X : 242;
        const float at = (y - LIST_TOP) * (LIST_LAST - LIST_FIRST) / (LIST_BOTTOM - LIST_TOP);
        if (y < LIST_TOP || y >= LIST_BOTTOM)
            *nativeY = y < LIST_TOP ? SCROLL_UP_Y : SCROLL_DOWN_Y;
        else if (x >= right - GRIP)
            *nativeY = LIST_FIRST + at;
        else {
            // The game's boxes have room between them, the port's rows have none
            const int slot = (int)(at / LIST_STRIDE);
            *nativeY = LIST_FIRST + LIST_STRIDE * slot + LIST_STRIDE / 2 + (at - LIST_STRIDE * slot - LIST_STRIDE / 2) * 0.6f;
        }
        return x >= row.x && x < right;
    }
    case LOWER_MARKS:
        for (u32 i = 0; i < 8; i++) {
            const PcUiRect mark = i < 6 ? MarkRect(i) : LowerRow(i - 3);
            if (!Inside(x, y, mark.x, mark.y, mark.width, mark.height))
                continue;
            *nativeX = i < 6 ? 196 + (i & 1) * 32 : MENU_X;
            *nativeY = i < 6 ? 52 + (i >> 1) * 24 : 124 + (i - 6) * 24;
            return true;
        }
        return false;
    case LOWER_DETAILS:
        return false;
    }
    for (u32 i = 0; i < count; i++) {
        const PcUiRect row = LowerRow(i);
        if (Inside(x, y, row.x, row.y, row.width, row.height)) {
            // The menu ends at the screen's twentieth row of tiles, the answers of a question at the eighteenth
            *nativeX = 224;
            *nativeY = ((lower == LOWER_ANSWERS ? 18 : 20) - 3 * (count - i)) * 8 + 12;
            return true;
        }
    }
    return false;
}

// The bottom row's buttons: the three ways of moving, the list of boxes and FIND
static PcUiRect RowButton(u32 index) {
    static const float lefts[] = { 0, 108, 216, 332, 442 }, widths[] = { 100, 100, 100, 102, 88 };
    return (PcUiRect){ BODY_LEFT + lefts[index], ROW_TOP, widths[index], ROW_HEIGHT };
}
// Whether a Pokémon is in hand. One that is dragged has a place past the party's before the game says that something
// is picked up; so has the next box's for a moment after the box has changed.
static Uint64 boxChanged;
static bool InHand(const Box2NativeState *state) {
    enum { SLIDE_MILLISECONDS = 500 };
    if (state->pickState != BOX2_PICK_NONE)
        return true;
    if (SDL_GetTicks() - boxChanged <= SLIDE_MILLISECONDS)
        return false;
    for (u32 id = BOX2_ACTOR_POKEICON; id < BOX2_ACTOR_POKEICON + 66; id++) {
        Box2NativeActor actor;
        if (Actor(id, &actor) && actor.chars && actor.place >= BOX2_BOXLIST_POS)
            return true;
    }
    return false;
}

static const u8 rowButtons[5][2] = { { 33, WAYS_Y }, { 84, WAYS_Y }, { 134, WAYS_Y }, { SUMMARY_X, BOTTOM_Y }, { FIND_X, BOTTOM_Y } };

// Where on the lower screen a point of the frame is, so that every touch and drag lands on what the port shows there
bool PcBoxUi_Touch(float x, float y, u32 *nativeX, u32 *nativeY) {
    Box2NativeState state;
    float toX = 0, toY = 0;
    bool found = false;
    const bool held = sinceTouch <= SAME_TOUCH;
    sinceTouch = 0;
    dropPlace = NOTHING_WANTED;
    if (!Box2Main_GetNativeState(&state) || wanted != NOTHING_WANTED)
        return false;
    static bool carrying; // what this touch has picked up it has until it ends
    carrying = (held && carrying) || InHand(&state);
    const Lower lower = LowerHalf(&state);
    // A place that is covered can be had when the player could choose one: not under a question, the marks or the
    // game's words, for which a touch is only a touch
    const bool free = lower == LOWER_MENU || (lower == LOWER_DETAILS && !state.message);
    if (state.message && (Inside(x, y, PARTY_LEFT, ROW_TOP, BODY_LEFT + BODY_WIDTH - PARTY_LEFT, ROW_HEIGHT) ||
                          (lower == LOWER_DETAILS && Inside(x, y, PARTY_LEFT, BODY_TOP, PARTY_WIDTH, BODY_HEIGHT)))) {
        toX = NOWHERE_X;
        toY = NOWHERE_Y;
        found = true;
    } else if (Inside(x, y, PARTY_LEFT, BODY_TOP, PARTY_WIDTH, BODY_HEIGHT)) {
        const u32 column = x >= PARTY_LEFT + CARD_WIDTH + CARD_GAP_X / 2, row = SDL_min((u32)((y - BODY_TOP) / (CARD_HEIGHT + CARD_GAP_Y)), 2);
        const PcUiRect card = Card(row * 2 + column);
        if (PartyUp(&state)) {
            if (held && carrying && !PartySettled(&state))
                dropPlace = BOX2_PARTY_POS + row * 2 + column;
            NativePlace(&state, BOX2_PARTY_POS + row * 2 + column, &toX, &toY);
            toX += SDL_clamp((x - card.x) / card.width - 0.5f, -0.45f, 0.45f) * CELL;
            toY += SDL_clamp((y - card.y) / card.height - 0.5f, -0.45f, 0.45f) * CELL;
            found = true;
        } else if (held && state.buttons && carrying) {
            // What is dragged from the tray has the list of boxes beside it: the wide button puts the party there
            toX = WIDE_X;
            toY = BOTTOM_Y;
            dropPlace = BOX2_PARTY_POS + row * 2 + column;
            found = true;
        } else if (!held && PartyMoves(&state) && free) {
            wanted = BOX2_PARTY_POS + row * 2 + column;
        }
    } else if (Inside(x, y, BODY_LEFT, BODY_TOP, BODY_WIDTH, BODY_HEIGHT)) {
        toX = TRAY_LEFT + (x - BODY_LEFT) / across;
        toY = TRAY_TOP + (y - BODY_TOP) / down;
        found = true;
        if (PartyOverTray(&state)) {
            if (held)
                toX = SDL_max(toX, state.partyX * 8 + FRAME_WIDTH + 2); // out of the frame, which then makes room
            else {
                found = false;
                if (PartyMoves(&state) && free && toX >= CELLS_LEFT && toX < CELLS_LEFT + 6 * CELL && toY >= CELLS_TOP && toY < CELLS_TOP + 5 * CELL)
                    wanted = (int)((toY - CELLS_TOP) / CELL) * 6 + (int)((toX - CELLS_LEFT) / CELL);
            }
        }
    } else if (Inside(x, y, BODY_LEFT, BAR_TOP, BODY_WIDTH, BAR_HEIGHT)) {
        toX = x < BODY_LEFT + ARROW_WIDTH ? ARROW_LEFT_X : x >= BODY_LEFT + BODY_WIDTH - ARROW_WIDTH ? ARROW_RIGHT_X : NAME_X;
        toY = ARROW_Y;
        found = true;
    } else if (Inside(x, y, PARTY_LEFT, ROW_TOP, PARTY_WIDTH, ROW_HEIGHT)) {
        toX = WIDE_X;
        toY = BOTTOM_Y;
        found = true;
    } else if (Inside(x, y, BODY_LEFT, ROW_TOP, BODY_WIDTH, ROW_HEIGHT)) {
        for (u32 i = 0; i < SDL_arraysize(rowButtons); i++) {
            const PcUiRect button = RowButton(i);
            if (Inside(x, y, button.x, button.y, button.width, button.height)) {
                toX = rowButtons[i][0];
                toY = rowButtons[i][1];
                found = true;
            }
        }
    } else if (Inside(x, y, SIDE_LEFT, LOWER_TOP, SIDE_WIDTH, ROW_BOTTOM - LOWER_TOP)) {
        found = TouchLower(&state, x, y, &toX, &toY);
        if (held && carrying && state.partyX == FRAME_RIGHT && PartySettled(&state) && state.buttons) {
            toX = WIDE_X; // and the list of boxes, for the party, the same way
            toY = BOTTOM_Y;
            found = true;
        }
    }
    dropTicks = WANT_TICKS;
    if (wanted != NOTHING_WANTED) {
        wantedTicks = WANT_TICKS;
        wantedPause = 0;
    }
    // A touch that began on nothing is nothing until it comes over something
    static bool touching;
    touching = found || (held && touching);
    if (!found) {
        if (!touching)
            return false;
        // What is held is still held between two things
        toX = pointer.nativeX;
        toY = pointer.nativeY;
    }
    *nativeX = (u32)SDL_clamp(toX, 0.0f, 255.0f);
    *nativeY = (u32)SDL_clamp(toY, 0.0f, 191.0f);
    PointerAt(x, y, (float)*nativeX, (float)*nativeY);
    return true;
}

// Where what is held is shown: by the pointer that holds it, or over what the game's cursor is on
static void ShownHeld(const Box2NativeState *state, float x, float y, float *outX, float *outY) {
    Box2NativeActor cursor;
    if (PointerDown()) {
        *outX = pointer.x + (x - pointer.nativeX) * across;
        *outY = pointer.y + (y - pointer.nativeY) * down;
    } else if (Actor(BOX2_ACTOR_CURSOR, &cursor)) {
        Shown(state, cursor.x, cursor.y + CURSOR_RISE, outX, outY);
        *outX += (x - cursor.x) * across;
        *outY += (y - cursor.y - CURSOR_RISE) * down;
    } else
        Shown(state, x, y, outX, outY);
}

// Whether the game's cursor is up at a place
static bool CursorAt(float x, float y) {
    Box2NativeActor cursor;
    return Actor(BOX2_ACTOR_CURSOR, &cursor) && cursor.x == x && cursor.y == y;
}
static bool CursorOn(const Box2NativeState *state, u32 place) {
    float x, y;
    NativePlace(state, place, &x, &y);
    return CursorAt(x, y - CURSOR_RISE);
}

// The keys as the game is to have them. Its party frame stands over the tray, and is reached by its button; the
// port's party stands beside the tray, so left from the tray's first column and right from the party go across.
static Uint16 KeysAcross(const Box2NativeState *state, Uint16 keys) {
    static Uint16 before, turned;
    const Uint16 pressed = keys & ~before;
    before = keys;
    // A direction that was turned round below is spent until it is let go
    turned &= keys;
    keys &= ~turned;
    const bool crossing = state->pickState != BOX2_PICK_KEY && state->menuX >= MENU_AWAY && !state->message && state->buttons;
    if (crossing && !PartyUp(state) && (state->buttons & BOX2_NATIVE_BUTTON_PARTY) && (keys & PAD_KEY_LEFT)) {
        for (u32 place = 0; place < BOX2_TRAY_POKE_MAX; place += 6)
            if (CursorOn(state, place)) {
                if (pressed & PAD_KEY_LEFT) {
                    wanted = PARTY_CURSOR;
                    wantedTicks = WANT_TICKS;
                    wantedPause = 0;
                }
                return keys & ~PAD_KEY_LEFT;
            }
    } else if (crossing && state->partyX == FRAME_LEFT && PartySettled(state) && (keys & PAD_KEY_RIGHT)) {
        for (u32 place = BOX2_PARTY_POS + 1; place < BOX2_BOXLIST_POS; place += 2)
            if (CursorOn(state, place)) {
                if (!(pressed & PAD_KEY_RIGHT))
                    return keys & ~PAD_KEY_RIGHT;
                wanted = TRAY_CURSOR;
                wantedTicks = WANT_TICKS;
                wantedPause = 2;
                return PAD_BUTTON_B;
            }
    }
    // With its frame at the left the game runs left and right through the party as one line: at a row's ends they go
    // round the row instead. (At the right the game's own way on to the tray is what the port shows.)
    if (state->partyX == FRAME_LEFT && PartyUp(state))
        for (u32 slot = 0; slot < 6; slot++) {
            const Uint16 outward = slot & 1 ? PAD_KEY_RIGHT : PAD_KEY_LEFT;
            if ((keys & outward) && CursorOn(state, BOX2_PARTY_POS + slot)) {
                keys &= ~outward;
                if (pressed & outward) {
                    turned = outward;
                    keys |= outward ^ (PAD_KEY_LEFT | PAD_KEY_RIGHT);
                }
            }
        }
    return keys;
}

// The lists of the search are the game's and stop at their ends, but its L and R jump to the first and the last row: a
// press past one end is given to it as the jump to the other
static Uint16 KeysRound(Uint16 keys) {
    static Uint16 before, turned;
    BoxSearchNativeState search;
    const Uint16 pressed = keys & ~before;
    before = keys;
    turned &= keys;
    if (BoxSearch_GetNativeState(&search) && search.listMode && search.listCount > 1) {
        const int row = search.scroll + search.cursor;
        if ((pressed & PAD_KEY_UP) && row == 0) {
            turned = PAD_KEY_UP;
            keys |= PAD_BUTTON_R;
        } else if ((pressed & PAD_KEY_DOWN) && row == (int)search.listCount - 1) {
            turned = PAD_KEY_DOWN;
            keys |= PAD_BUTTON_L;
        }
    }
    return keys & ~turned;
}

Uint16 PcBoxUi_FilterKeys(Uint16 keys) {
    Box2NativeState state;
    Box2NativeActor cursor;
    const bool box = PcBoxUi_IsActive() && Box2Main_GetNativeState(&state);
    if (sinceTouch <= SAME_TOUCH)
        sinceTouch++;
    if (!box)
        wanted = dropPlace = NOTHING_WANTED;
    if (box && backClicked)
        keys |= PAD_BUTTON_B;
    backClicked = false;
    keys = KeysRound(keys);
    if (tapTicks && (box || PcBoxUi_SearchActive())) {
        tapTicks--;
        PcBoot_Tap(tapX, tapY);
        return keys;
    }
    tapTicks = 0;
    if (!box)
        return keys;
    if (dropPlace != NOTHING_WANTED && !(SDL_GetMouseState(NULL, NULL) & SDL_BUTTON_LMASK) && !PcBootTest_Press(NULL, NULL)) {
        float x = WIDE_X, y = BOTTOM_Y;
        if (PartyUp(&state))
            NativePlace(&state, dropPlace, &x, &y);
        PointerAt(pointer.x, pointer.y, x, y);
        PcBoot_Tap((unsigned)x, (unsigned)SDL_min(y, 191));
        if (!dropTicks-- || PartySettled(&state))
            dropPlace = NOTHING_WANTED;
        return 0;
    }
    if (wanted == NOTHING_WANTED)
        return KeysAcross(&state, keys);
    if (!wantedTicks--) {
        wanted = NOTHING_WANTED;
        return keys;
    }
    if (wantedPause) {
        wantedPause--;
        return 0;
    }
    const Lower lower = LowerHalf(&state);
    if (lower == LOWER_ANSWERS || lower == LOWER_MARKS) {
        wanted = NOTHING_WANTED; // a question has come up instead
        return 0;
    }
    const bool party = wanted >= BOX2_PARTY_POS;
    if (PartyUp(&state) && !PartySettled(&state))
        return 0; // on its way
    if (party ? PartyUp(&state) : !PartyOverTray(&state)) {
        if (wanted == TRAY_CURSOR) {
            // The game leaves its cursor on the button of the party, a moment after the frame is gone: up from there
            // is the tray
            if (CursorAt(WIDE_X, 168)) {
                wantedPause = WANT_PAUSE;
                return PAD_KEY_UP;
            }
            for (u32 place = 0; place < BOX2_TRAY_POKE_MAX; place++)
                if (CursorOn(&state, place))
                    wanted = NOTHING_WANTED;
            return 0;
        }
        if (wanted == PARTY_CURSOR) {
            // The tap put the cursor away: any direction brings it back where it is
            wantedPause = 2;
            if (!Actor(BOX2_ACTOR_CURSOR, &cursor))
                return PAD_KEY_DOWN;
            wanted = NOTHING_WANTED;
            return 0;
        }
        float x, y, shownX, shownY;
        NativePlace(&state, wanted, &x, &y);
        Shown(&state, x, y, &shownX, &shownY);
        PointerAt(shownX, shownY, x, y);
        Tap((unsigned)x, (unsigned)y);
        wanted = NOTHING_WANTED;
    } else if (state.menuX < MENU_AWAY) {
        // The menu of the place that was chosen before is left first
        wantedPause = WANT_PAUSE;
        if (state.menuX == MENU_IN)
            return PAD_BUTTON_B;
    } else if (state.buttons && !state.message) {
        wantedPause = WANT_PAUSE;
        Tap(WIDE_X, BOTTOM_Y);
    } else // a menu is about to come or a message is up: not for long
        wantedTicks = SDL_min(wantedTicks, MESSAGE_TICKS);
    return 0;
}

// The wallpaper is the game's own picture, in the tray and nowhere else (pc/boot_scene.c draws it, behind the cells):
// puts one of its corners, which its place in the picture names, where the tray has it. Its own frame, a few pixels
// all round, is left out.
void PcBoxUi_PlaceWallpaper(PcGxVertex *vertex) {
    enum { LEFT = 10, TOP = 46, RIGHT = 158, BOTTOM = 160 };
    float x = SDL_clamp(vertex->uv[0], (float)LEFT, (float)RIGHT), y = SDL_clamp(vertex->uv[1], (float)TOP, (float)BOTTOM);
    vertex->uv[0] = x;
    vertex->uv[1] = y;
    vertex->clip[0] = (BODY_LEFT + (x - LEFT) * BODY_WIDTH / (RIGHT - LEFT)) * 2 / PC_UI_WIDTH - 1;
    vertex->clip[1] = 1 - (BODY_TOP + (y - TOP) * BODY_HEIGHT / (BOTTOM - TOP)) * 2 / PC_UI_HEIGHT;
}

static void PlacePanel(PcUiRect rect, bool lit, float alpha) {
    PcUi_CutPanel(rect.x, rect.y, rect.width, rect.height, 6, lit ? PcUi_Category()->deep : PC_UI_PANEL, lit ? SDL_max(alpha, 0.75f) : alpha,
                  lit ? PcUi_Category()->pale : PC_UI_PANEL_LINE, lit ? 2 : 1, -0.39f);
}

// The tray: a panel with a cell for each of the thirty places, where the game puts its Pokémon and takes its touch.
// The cell the cursor is over is lit.
static void TrayFrame(const Box2NativeState *state) {
    const PcUiRect tray = { BODY_LEFT, BODY_TOP, BODY_WIDTH, BODY_HEIGHT };
    PcUi_Fill(tray.x, tray.y, tray.width, 2, -0.40f, PcUi_Category()->accent, 1);
    PcUi_Fill(tray.x, tray.y + tray.height - 2, tray.width, 2, -0.40f, PcUi_Category()->accent, 1);
    PcUi_Fill(tray.x, tray.y, 2, tray.height, -0.40f, PcUi_Category()->accent, 1);
    PcUi_Fill(tray.x + tray.width - 2, tray.y, 2, tray.height, -0.40f, PcUi_Category()->accent, 1);
    for (u32 i = 0; i < BOX2_TRAY_POKE_MAX; i++) {
        const float x = TrayX(CELLS_LEFT + (i % 6) * CELL), y = TrayY(CELLS_TOP + (i / 6) * CELL);
        // With the party's frame over the tray the cursor is in that frame
        PlacePanel((PcUiRect){ x + 3, y + 3, CELL * across - 6, CELL * down - 6 }, !PartyOverTray(state) && CursorOn(state, i), 0.45f);
    }
}

// The party, always there: its six places, each with the Pokémon's name and level. While the game has its frame put
// away the port draws the Pokémon itself; while it is up they are the frame's own (Icons), which stay in their cards
// as the frame slides.
static void Party(Font *font, const Box2NativeState *state) {
    char text[16];
    const u32 count = PokeParty_GetPkmCount(state->party);
    PcUi_CutPanel(PARTY_LEFT, BAR_TOP, PARTY_WIDTH, BAR_HEIGHT, 6, PC_UI_PANEL_RAISED, 1, PC_UI_PANEL_LINE, 1, -0.40f);
    PcUi_BoxLabel(font, state->mode == BOX2_MODE_BATTLE_BOX ? "BATTLE BOX" : "PARTY", (PcUiRect){ PARTY_LEFT, BAR_TOP, PARTY_WIDTH - 40, BAR_HEIGHT }, 10,
                  PC_UI_WHITE, PC_UI_TEXT_LABEL);
    SDL_snprintf(text, sizeof(text), "%u/6", count);
    PcUi_RightLabel(font, text, PARTY_LEFT + PARTY_WIDTH - 60, BAR_TOP + 9, PARTY_LEFT + PARTY_WIDTH - 12, BAR_TOP + BAR_HEIGHT, PC_UI_MUTED,
                    PC_UI_TEXT_LABEL);
    for (u32 i = 0; i < 6; i++) {
        const PcUiRect card = Card(i);
        const u32 place = BOX2_PARTY_POS + i;
        bool there = i < count;
        PlacePanel(card, PartyUp(state) && CursorOn(state, place), 1);
        if (!there)
            continue;
        PartyPkm *pkm = PokeParty_GetPkm(state->party, i);
        if (!PartyUp(state))
            PcUi_PokemonIcon(pkm, 2 + i, card.x + card.width / 2 - 32, card.y + CARD_ICON_Y - 36, 64);
        u16 name[16];
        PokeParty_GetParam(pkm, PKM_PARAM_NICKNAME_RAW, name);
        PcUi_BoxText(font, name, (PcUiRect){ card.x, card.y + 82, card.width, 22 }, 5, PC_UI_WHITE, PC_UI_TEXT_CAPTION);
        if (PokeParty_GetParam(pkm, PKM_PARAM_IS_EGG, NULL))
            continue;
        SDL_snprintf(text, sizeof(text), "Lv.%u", (unsigned)PokeParty_GetParam(pkm, PKM_PARAM_LEVEL, NULL));
        PcUi_BoxLabel(font, text, (PcUiRect){ card.x, card.y + 106, card.width, 22 }, 5, PC_UI_MUTED, PC_UI_TEXT_CAPTION);
    }
}

// The Pokémon. Each is one of the game's own icons, drawn where the game has it at the moment (in its cell, under
// the pointer while it is dragged, on its way while two change places, sliding while the box changes) from the
// picture the game gave that icon, at twice its size.
static u16 iconColors[4 * 16];
static bool iconColorsLoaded;
static void Icons(const Box2NativeState *state) {
    if (!iconColorsLoaded) {
        NNSG2dPaletteData *palette;
        void *file = GFL_G2DIOReadNCLR(ARCID_POKEICON, PokeIcon_GetPaletteFile(), &palette, HEAPID_SYSTEM);
        if (file) {
            SDL_memcpy(iconColors, palette->pRawData, SDL_min(sizeof(iconColors), (size_t)palette->szByte));
            GFL_HeapFree(file);
        }
        iconColorsLoaded = true;
    }
    static u8 tray;
    if (tray != state->tray)
        boxChanged = SDL_GetTicks();
    tray = state->tray;
    const bool held = InHand(state);
    u16 *picture = (u16 *)(PcUiTextures + PC_UI_PICTURE_BASE), *atlas = (u16 *)(PcUiTextures + PC_UI_ATLAS_BASE);
    u32 slot = 0;
    for (u32 id = BOX2_ACTOR_POKEICON; id < BOX2_ACTOR_POKEICON + 66; id++) {
        Box2NativeActor actor;
        if (!Box2Main_GetNativeActor(id, &actor) || !actor.chars)
            continue;
        // The tray's own: those in its places, and the box that is coming in, which has the places a held Pokémon has
        // when one is held. A box slides in by the tray's right edge and away by its left, and is not drawn past them.
        const bool party = actor.place >= BOX2_PARTY_POS && actor.place < BOX2_BOXLIST_POS;
        const bool inHand = held && actor.place >= BOX2_BOXLIST_POS;
        if (!party && !Actor(id, &actor))
            continue;
        if (party ? !PartyUp(state) : !inHand && (actor.x < TRAY_LEFT + 4 || actor.x > TRAY_RIGHT - 4))
            continue;
        // The screen's own picture holds 64 of them, less the corner that has the large picture of the one that is
        // looked at. The game has 66 (two boxes' worth and the party), so the last 18 go where the glyphs' atlas has
        // room beside the badges and signs that this screen shows.
        while (slot % 8 < 4 && slot < 32)
            slot += 4;
        const u32 spare = slot - 64;
        const bool beside = slot >= 64;
        const u32 tx = !beside ? (slot % 8) * 32 : spare < 14 ? 32 + (spare % 7) * 32 : 128 + (spare - 14) * 32;
        const u32 ty = !beside ? (slot / 8) * 32 : spare < 14 ? 128 + (spare / 7) * 32 : 192;
        const u32 stride = beside ? PC_UI_ATLAS_WIDTH : PC_UI_PICTURE_SIDE;
        float x, y;
        PcUi_DecodeIconTiles(actor.chars, iconColors + (actor.palette & 3) * 16, 32, (beside ? atlas : picture) + ty * stride + tx, stride);
        if (inHand)
            ShownHeld(state, actor.x, actor.y + ICON_RISE, &x, &y);
        else if (party && !PartySettled(state)) {
            const PcUiRect card = Card(actor.place - BOX2_PARTY_POS);
            x = card.x + card.width / 2;
            y = card.y + CARD_ICON_Y;
        } else if (party)
            Shown(state, actor.x, actor.y + ICON_RISE, &x, &y);
        else {
            x = TrayX(actor.x);
            y = TrayY(actor.y + ICON_RISE);
        }
        PcUi_Quad(x - 32, y - 36, 64, 64, inHand ? -0.56f : party ? -0.45f : -0.41f, 1, 1, 1, beside ? PcUi_FontTexture() : PcUi_PictureTexture(), tx, ty, 32, 32);
        slot++;
    }
}

// The game's fixed sprites, as the port's own controls: the three ways of moving, the bottom row's buttons, the
// cursor and the dots round a range
static void Fixed(Font *font, const Box2NativeState *state) {
    // Test aid: POKEBW2_TEST_BOX_ACTORS=1 lists, every 200 frames, which of the game's sprites are shown and where
    static unsigned frames;
    if (SDL_getenv("POKEBW2_TEST_BOX_ACTORS") && ++frames % 200 == 0) {
        char line[1024] = "";
        for (u32 id = 0; id < BOX2_ACTOR_MAX; id++) {
            Box2NativeActor shown;
            if (id >= BOX2_ACTOR_POKEICON && id < BOX2_ACTOR_POKEICON + 66) {
                if (Box2Main_GetNativeActor(id, &shown) && shown.place >= BOX2_BOXLIST_POS)
                    SDL_snprintf(line + SDL_strlen(line), sizeof(line) - SDL_strlen(line), " held(%d,%d)", shown.x, shown.y);
                continue;
            }
            if (Box2Main_GetNativeActor(id, &shown))
                SDL_snprintf(line + SDL_strlen(line), sizeof(line) - SDL_strlen(line), " %u(%d,%d,%u)", id, shown.x, shown.y, shown.sequence);
        }
        SDL_Log("Box actors:%s | party %d,%d menu %d x%u buttons %u pick %u mode %u", line, state->partyX, state->partyY, state->menuX,
                state->menuCount, state->buttons, state->pickState, state->moveMode);
    }
    static const char *const ways[] = { "SINGLE", "QUICK", "RANGE" };
    Box2NativeActor actor;
    float x, y;
    for (u32 i = 0; i < 3; i++)
        if (Actor(9 + i, &actor)) {
            const PcUiRect tab = RowButton(i);
            PcUi_PlateControl(PC_MENU_TAB, tab, state->moveMode == i, TapAction(rowButtons[i][0], rowButtons[i][1]));
            PcUi_BoxLabel(font, ways[i], tab, 6, state->moveMode == i ? PC_UI_WHITE : PC_UI_MUTED, PC_UI_TEXT_LABEL);
        }
    static const struct {
        u8 id, button;
        const char *label;
    } buttons[] = { { 8, 3, "SUMMARY" }, { 30, 4, "FIND" } };
    for (u32 i = 0; i < SDL_arraysize(buttons); i++)
        if (Actor(buttons[i].id, &actor)) {
            // Its third picture is the one of a button that has nothing to do
            const u32 index = buttons[i].button;
            PcUi_PlateControl(PC_MENU_BUTTON, RowButton(index), 0, TapAction(rowButtons[index][0], rowButtons[index][1]));
            PcUi_BoxLabel(font, buttons[i].label, RowButton(index), 6, actor.sequence == 2 ? PC_UI_DISABLED : PC_UI_WHITE, PC_UI_TEXT_LABEL);
        }
    for (u32 i = 0; i < 16; i++)
        if (Actor(BOX2_ACTOR_RANGE_DOT + i, &actor)) {
            Shown(state, actor.x, actor.y, &x, &y);
            PcUi_Fill(x - 3, y - 3, 6, 6, -0.47f, PcUi_Category()->pale, 1);
        }
    if (Actor(BOX2_ACTOR_ITEM_ICON, &actor) && actor.item) {
        ShownHeld(state, actor.x, actor.y, &x, &y);
        PcUi_ItemIcon(actor.item, 0, x - 24, y - 24, 48);
    }
    // The cursor over a place: a pointer cut in steps. Elsewhere what it is on is lit.
    if (Actor(BOX2_ACTOR_CURSOR, &actor) && actor.y >= TRAY_TOP - 4 && actor.y < TRAY_BOTTOM && (actor.x < 168 || PartyUp(state)) &&
        LowerHalf(state) == LOWER_DETAILS) {
        Shown(state, actor.x, actor.y + CURSOR_RISE, &x, &y);
        y -= 12;
        for (int step = 0; step < 6; step++) {
            PcUi_Fill(x - 3 - step * 3, y - 30 + (5 - step) * 4 - 2, 6 + step * 6, 6, -0.575f, PC_UI_BORDER, 1);
            PcUi_Fill(x - 1 - step * 3, y - 30 + (5 - step) * 4, 2 + step * 6, 4, -0.58f, PcUi_Category()->pale, 1);
        }
    }
}

// A row of the right side's lower half: a button with its words
static void LowerPanel(PcUiRect row, bool lit) {
    PcUi_CutPanel(row.x, row.y, row.width, row.height, 6, lit ? PcUi_Category()->deep : PC_UI_PANEL, 1, lit ? PcUi_Category()->pale : PC_UI_PANEL_LINE, 2,
                  -0.40f);
    PcUi_Control(PcUi_CutShape(row, 6), (PcUiAction){ PC_UI_ACTION_CUSTOM, 0 });
}
static void LowerMessage(Font *font, const Box2NativeState *state, u32 id, u32 row, bool lit) {
    u16 text[48];
    GFL_MsgDataLoadRawStr(state->msgData, id, text, SDL_arraysize(text));
    LowerPanel(LowerRow(row), lit);
    PcUi_BoxText(font, text, LowerRow(row), 8, PC_UI_WHITE, PC_UI_TEXT_BUTTON);
}

// What the game asks, in place of the lower half of the Pokémon's own page
static void DrawLower(Font *font, const Box2NativeState *state, Lower lower) {
    static const char *const marks[] = { "●", "▲", "■", "♥", "★", "◆" };
    AppTaskMenuNativeState answers;
    Box2NativeActor actor;
    char text[16];
    switch (lower) {
    case LOWER_MENU:
        // The game's cursor stands over a row's middle, 4 of its pixels above its top
        for (u32 i = 0; i < state->menuCount; i++)
            LowerMessage(font, state, state->menuMsg[i], i, CursorAt(MENU_X, (2 + 3 * (6 - state->menuCount + i)) * 8 - 4));
        break;
    case LOWER_ANSWERS:
        AppTaskMenu_GetNativeState(state->yesNo, &answers);
        for (u32 i = 0; i < answers.count; i++) {
            LowerPanel(LowerRow(i), i == answers.cursor);
            PcUi_BoxText(font, answers.labels[i], LowerRow(i), 8, PC_UI_WHITE, PC_UI_TEXT_BUTTON);
        }
        break;
    case LOWER_MARKS:
        for (u32 i = 0; i < 6; i++)
            if (Actor(15 + i, &actor)) {
                const bool on = actor.sequence & 1;
                LowerPanel(MarkRect(i), CursorAt(200 + (i & 1) * 32, 36 + (i >> 1) * 24));
                PcUi_BoxLabel(font, marks[i], MarkRect(i), 2, on ? PcUi_Category()->pale : PC_UI_DISABLED, PC_UI_TEXT_CARD_TITLE);
                if (on) // not by its color alone
                    PcUi_Fill(MarkRect(i).x + 8, MarkRect(i).y + LOWER_ROW - 6, MarkRect(i).width - 16, 2, -0.43f, PcUi_Category()->pale, 1);
            }
        LowerMessage(font, state, BtlPokeparamBoxMainSaveInit_Text_Confirm, 3, CursorAt(MENU_X, 108));
        LowerMessage(font, state, BtlPokeparamBoxMainSaveInit_Text_Cancel_3, 4, CursorAt(MENU_X, 132));
        break;
    case LOWER_LIST: {
        const PcUiRect first = LowerRow(0);
        const float height = LIST_STRIDE * (LIST_BOTTOM - LIST_TOP) / (float)(LIST_LAST - LIST_FIRST);
        for (int side = 0; side < 2; side++) {
            const PcUiRect turn = { first.x, side ? LIST_BOTTOM + 4 : LOWER_TOP - 2, first.width, 20 };
            PcUi_CutPanel(turn.x, turn.y, turn.width, turn.height, 6, PC_UI_PANEL, 1, PC_UI_PANEL_LINE, 1, -0.40f);
            PcUi_Control(PcUi_CutShape(turn, 6), (PcUiAction){ PC_UI_ACTION_CUSTOM, 0 });
            for (u32 step = 0; step < 4; step++)
                PcUi_Fill(turn.x + turn.width / 2 - 2 - step * 4, turn.y + (side ? 14 - step * 3 : 4 + step * 3), 4 + step * 8, 3, -0.43f, PC_UI_WHITE, 1);
        }
        for (u32 i = 0; i < 6; i++) {
            if (!Actor(BOX2_ACTOR_TRAY_ICON + i, &actor))
                continue;
            PcUiRect row = { first.x, ListY(actor.y - LIST_STRIDE / 2.0f) + 3, first.width - GRIP, height - 6 };
            if (row.y < LIST_TOP - 2 || row.y + row.height > LIST_BOTTOM + 4)
                continue; // on its way in or out
            const bool on = CursorAt(MENU_X, actor.y - LIST_STRIDE / 2.0f + 5) || (PointerDown() && Inside(pointer.x, pointer.y, row.x, row.y, row.width, row.height));
            if (!boxName)
                boxName = GFL_StrBufCreate(24, HEAPID_SYSTEM);
            loadBoxNameToStrbuf(state->boxes, actor.tray, boxName);
            LowerPanel(row, on);
            if (actor.tray == state->tray)
                PcUi_Fill(row.x + 2, row.y + 8, 4, row.height - 16, -0.43f, PcUi_Category()->pale, 1);
            SDL_snprintf(text, sizeof(text), "%u", actor.tray + 1);
            PcUi_BoxLabel(font, text, (PcUiRect){ row.x + 8, row.y, 36, row.height }, 0, PcUi_Category()->pale, PC_UI_TEXT_BODY);
            PcUi_BoxText(font, GFL_StrBufGetStringPtr(boxName), (PcUiRect){ row.x + 48, row.y, row.width - 124, row.height }, 0, PC_UI_WHITE,
                         PC_UI_TEXT_BODY);
            SDL_snprintf(text, sizeof(text), "%u/30", (unsigned)howManyPokesInGeneralAreInBox(state->boxes, actor.tray));
            PcUi_BoxLabel(font, text, (PcUiRect){ row.x + row.width - 72, row.y, 64, row.height }, 0, PC_UI_MUTED, PC_UI_TEXT_LABEL);
        }
        // The strip it is dragged by
        for (u32 line = 0; line < 3; line++)
            PcUi_Fill(first.x + first.width - GRIP + 14, (LIST_TOP + LIST_BOTTOM) / 2.0f - 8 + line * 7, 18, 3, -0.40f, PC_UI_MUTED, 1);
        break;
    }
    case LOWER_DETAILS:
        break;
    }
}

// The bottom row's left: the game's wide button, which opens and closes its party frame; and
// what the game says, over the row
static void BottomRow(Font *font, const Box2NativeState *state) {
    if (state->message) {
        u32 lines = 1;
        for (const u16 *c = state->message; *c != 0xffff; c++)
            lines += *c == 0xfffe;
        const float height = SDL_max(lines * 30.0f + 12, (float)ROW_HEIGHT + 2);
        const PcUiRect box = { PARTY_LEFT, ROW_BOTTOM - height, BODY_LEFT + BODY_WIDTH - PARTY_LEFT, height };
        static u8 said;
        const float in = PcUi_Shown(&said, 0, 0, PC_UI_MOTION_PANEL);
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUi_CutPanel(box.x, box.y, box.width, box.height, 6, PC_UI_PANEL, 1, PcUi_Category()->accent, 2, -0.52f);
        PcUi_RoleParagraph(font, state->message, box.x + 18, box.y + 10, box.x + box.width - 18, box.y + box.height, PC_UI_WHITE, PC_UI_TEXT_BODY);
        PcUi_MotionEnd(motion, 0, (1 - in) * PC_UI_MOTION_TRAVEL, in);
        return;
    }
    if (!state->buttons)
        return;
    const bool other = state->buttons & BOX2_NATIVE_BUTTON_BOX_LIST;
    const u32 id = other                                ? BtlPokeparamBoxMainSaveInit_Text_BoxList
                 : state->mode == BOX2_MODE_BATTLE_BOX ? BtlPokeparamBoxMainSaveInit_Text_BattleBox
                                                       : BtlPokeparamBoxMainSaveInit_Text_Party;
    u16 text[48];
    const PcUiRect button = { PARTY_LEFT, ROW_TOP, PARTY_WIDTH, ROW_HEIGHT };
    // On the way back to the tray the game's cursor passes over this button, and is not shown there
    const bool lit = CursorAt(WIDE_X, 168) && wanted != TRAY_CURSOR;
    GFL_MsgDataLoadRawStr(state->msgData, id, text, SDL_arraysize(text));
    PcUi_CutPanel(button.x, button.y, button.width, button.height, 6, lit ? PcUi_Category()->deep : PC_UI_PANEL_RAISED, 1,
                  lit ? PcUi_Category()->pale : PcUi_Category()->accent, 2, -0.40f);
    PcUi_Control(PcUi_CutShape(button, 6), (PcUiAction){ PC_UI_ACTION_CUSTOM, 0 });
    // From the party's frame over the tray it is the way back to the tray, which the port shows all the time
    if (other && PartyOverTray(state))
        PcUi_BoxLabel(font, "BACK TO BOX", button, 8, PC_UI_WHITE, PC_UI_TEXT_BUTTON);
    else
        PcUi_BoxText(font, text, button, 8, PC_UI_WHITE, PC_UI_TEXT_BUTTON);
}

// Which box, of how many, what it is called and how full it is, with arrows to the boxes beside it
static void BoxBar(Font *font, const Box2NativeState *state) {
    char text[48];
    if (!boxName)
        boxName = GFL_StrBufCreate(24, HEAPID_SYSTEM);
    loadBoxNameToStrbuf(state->boxes, state->tray, boxName);
    const PcUiRect bar = { BODY_LEFT, BAR_TOP, BODY_WIDTH, BAR_HEIGHT };
    for (int side = 0; side < 2; side++) {
        PcUiRect rect = { side ? bar.x + bar.width - ARROW_WIDTH : bar.x, bar.y, ARROW_WIDTH, bar.height };
        PcUi_CutPanel(rect.x, rect.y, rect.width, rect.height, 6, PC_UI_PANEL_RAISED, 1, PcUi_Category()->accent, 2, -0.40f);
        PcUi_Control(PcUi_CutShape(rect, 6), (PcUiAction){ PC_UI_ACTION_CUSTOM, 0 });
        // A pointer cut in steps, to the left or to the right
        for (unsigned i = 0; i < 4; i++) {
            float x = side ? rect.x + 15 + i * 4 : rect.x + 27 - i * 4;
            PcUi_Fill(x, rect.y + 6 + i * 3, 4, 24 - i * 6, -0.43f, PC_UI_WHITE, 1);
        }
    }
    const PcUiRect name = { bar.x + ARROW_WIDTH + PC_UI_SPACE_SM, bar.y, bar.width - 2 * (ARROW_WIDTH + PC_UI_SPACE_SM), bar.height };
    const float right = name.x + name.width;
    const bool named = CursorAt(NAME_X, 16);
    PcUi_CutPanel(name.x, name.y, name.width, name.height, 6, named ? PcUi_Category()->deep : PC_UI_PANEL_RAISED, 1,
                  named ? PcUi_Category()->pale : PC_UI_PANEL_LINE, named ? 2 : 1, -0.40f);
    PcUi_Control(PcUi_CutShape(name, 6), (PcUiAction){ PC_UI_ACTION_CUSTOM, 0 });
    SDL_snprintf(text, sizeof(text), "%u / %u", state->tray + 1, state->trayMax);
    PcUi_LineLabel(font, text, name.x + 16, name.y + 9, name.x + 90, PcUi_Category()->pale, PC_UI_TEXT_LABEL);
    PcUi_LineText(font, GFL_StrBufGetStringPtr(boxName), name.x + 96, name.y + 6, right - 80, PC_UI_WHITE, PC_UI_TEXT_BODY);
    SDL_snprintf(text, sizeof(text), "%u/30", (unsigned)howManyPokesInGeneralAreInBox(state->boxes, state->tray));
    PcUi_RightLabel(font, text, right - 80, name.y + 9, right - 12, name.y + name.height, PC_UI_MUTED, PC_UI_TEXT_LABEL);
}

bool PcBoxUi_IsActive(void) {
    return GCTX_ProcMgrCurrentFunctions() == &BOX2_PROC_FUNCTIONS;
}

static const char *const modes[] = { "DEPOSIT", "WITHDRAW", "MOVE POKÉMON", "MOVE ITEMS", "BATTLE BOX", "DREAM WORLD" };

// A name of one of the game's lists under its label, beside the picture
enum { FACTS_LEFT = SIDE_LEFT + 212, FACTS_RIGHT = SIDE_LEFT + SIDE_WIDTH - SIDE_PAD };
static void Fact(Font *font, MsgData *names, u32 index, bool none, const char *label, float y) {
    u16 text[64];
    PcUi_LineLabel(font, label, FACTS_LEFT, y, FACTS_RIGHT, PC_UI_MUTED, PC_UI_TEXT_CAPTION);
    if (none) {
        PcUi_LineLabel(font, "None", FACTS_LEFT, y + 18, FACTS_RIGHT, PC_UI_MUTED, PC_UI_TEXT_BODY);
        return;
    }
    GFL_MsgDataLoadRawStr(names, index, text, SDL_arraysize(text));
    PcUi_LineText(font, text, FACTS_LEFT, y + 18, FACTS_RIGHT + PC_UI_SPACE_SM, PC_UI_WHITE, PC_UI_TEXT_BODY);
}

// The Pokémon under the cursor, or the one that is held: who it is at the top, its moves under that
static void Details(Font *font, const Box2NativeInfo *shown, bool moves) {
    const Box2PokeInfo *info = &shown->info;
    const float left = SIDE_LEFT + SIDE_PAD, right = SIDE_LEFT + SIDE_WIDTH - SIDE_PAD;
    char level[16];
    PcUi_LineText(font, shown->name, left, BAR_TOP + 10, right - 110, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
    PcUi_PokemonFront(info->species, shown->form, info->sex, info->rare, info->egg, SIDE_LEFT + 112,
                      LOWER_TOP - 14, 196, -0.40f);
    if (info->egg)
        return;
    SDL_snprintf(level, sizeof(level), "Lv.%u", info->level);
    PcUi_RightLabel(font, level, right - 80, BAR_TOP + 12, right, BAR_TOP + 40, PC_UI_WHITE, PC_UI_TEXT_BODY);
    if (info->sexPut && info->sex < 2)
        PcUi_BattleGender(info->sex, right - 104, BAR_TOP + 14, 20);
    PcUi_TypeBadge(info->type1, 0, 6, FACTS_LEFT, 150, 80, 24);
    if (info->type2 != info->type1)
        PcUi_TypeBadge(info->type2, 1, 6, FACTS_LEFT + 86, 150, 80, 24);
    Fact(font, natureNames, info->nature, false, "NATURE", 188);
    Fact(font, abilityNames, info->ability, false, "ABILITY", 244);
    Fact(font, itemNames, info->item, !info->item, "ITEM", 300);
    for (u32 i = 0; moves && i < 4; i++) {
        const PcUiRect row = { left, LOWER_TOP + i * 68.0f, right - left, 60 };
        PcUi_CutPanel(row.x, row.y, row.width, row.height, 6, PC_UI_PANEL, 1, PC_UI_PANEL_LINE, 1, -0.40f);
        if (!info->moveId[i])
            continue;
        u16 move[64];
        GFL_MsgDataLoadRawStr(moveNames, info->moveId[i], move, SDL_arraysize(move));
        PcUi_TypeBadge(PcUi_MoveParam(info->moveId[i], MOVE_PARAM_TYPE), 2 + i, 6, row.x + 12, row.y + 18, 80, 24);
        PcUi_LineText(font, move, row.x + 108, row.y + 19, row.x + row.width - 8, PC_UI_WHITE, PC_UI_TEXT_BODY);
    }
}

bool PcBoxUi_SearchActive(void) {
    BoxSearchNativeState search;
    return BoxSearch_GetNativeState(&search);
}

// The search (FIND): the game's own, which the keys drive as they did, drawn as the port's panel from what the game
// says each of its windows holds. At the left the six things a Pokémon can be asked for, each with what is asked
// now, and RESET, ON and OFF under them; at the right the list of the one being chosen, or what the game says about
// the row the cursor is on.
bool PcBoxUi_DrawSearch(void) {
    static const char *const marks[] = { "●", "▲", "■", "♥", "★", "◆" };
    BoxSearchNativeState search;
    if (!BoxSearch_GetNativeState(&search) || !search.font || !PcUi_Begin())
        return false;
    Font *font = search.font;
    PcGx.battle_ui = false;
    PcUiMenuFrame frame = PcUiFrame_Panel(font, "PC BOX", "FIND POKÉMON", search.search.active ? "FILTER ON" : "FILTER OFF",
                                          PC_UI_CATEGORY_BOX, NULL);
    PcUi_BeginControls(&owner, OWNER_SEARCH);
    const bool list = search.listMode != 0;
    const float rowHeight = 48, stride = 56;
    static u8 options, choices; // what comes up row by row: the six things to ask for, and the list of one
    for (u32 i = 0; i < 6; i++) {
        const float in = PcUi_Shown(&options, i, i * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUiRect row = { frame.left.x, frame.left.y + i * stride, frame.left.width, rowHeight };
        bool selected = search.menuPos == i;
        PcUi_SkinControl(PC_MENU_ROW, row, selected, list ? (PcUiAction){ PC_UI_ACTION_NONE, 0 } : TapAction(188, 12 + 24 * i));
        u32 ink = selected ? PC_UI_INK : PC_UI_WHITE;
        PcUi_BoxText(font, search.text[1 + i][0], (PcUiRect){ row.x + PC_UI_SPACE_LG, row.y, 200, row.height }, 0,
                     selected ? PC_UI_INK : PC_UI_MUTED, PC_UI_TEXT_LABEL);
        if (i < 5)
            PcUi_BoxText(font, search.text[7 + i][0], (PcUiRect){ row.x + 240, row.y, row.width - 256, row.height }, 0, ink,
                         PC_UI_TEXT_BODY);
        for (u32 mark = 0; i == 5 && mark < 6; mark++) {
            bool on = (search.search.marks >> mark) & 1;
            PcUi_BoxLabel(font, marks[mark], (PcUiRect){ row.x + 240 + mark * 44.0f, row.y, 40, row.height }, 0,
                          on ? (selected ? PC_UI_INK : PcUi_Category()->pale) : PC_UI_DISABLED, PC_UI_TEXT_BODY);
        }
        PcUi_MotionEnd(motion, (in - 1) * PC_UI_MOTION_TRAVEL, 0, in);
    }
    static const struct {
        const char *label;
        u8 x;
    } buttons[] = { { "RESET", 48 }, { "ON", 128 }, { "OFF", 208 } };
    const float buttonsTop = frame.left.y + 6 * stride + PC_UI_SPACE_MD, buttonWidth = (frame.left.width - 2 * PC_UI_SPACE_MD) / 3;
    // The three under them come up last, together
    const float under = PcUi_Shown(&options, 6, 6 * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
    for (u32 i = 0; i < 3; i++) {
        PcUiRect button = { frame.left.x + i * (buttonWidth + PC_UI_SPACE_MD), buttonsTop, buttonWidth, 44 };
        bool lit = i == 1 ? search.search.active : i == 2 ? !search.search.active : false;
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUi_CenteredButtonLabel(font, buttons[i].label, button, search.menuPos == 6 + i && !list, !list,
                                 list ? (PcUiAction){ PC_UI_ACTION_NONE, 0 } : TapAction(buttons[i].x, 154));
        if (lit)
            PcUi_Fill(button.x + 12, button.y + button.height - 6, button.width - 24, 3, -0.45f, PcUi_Category()->pale, 1);
        PcUi_MotionEnd(motion, (under - 1) * PC_UI_MOTION_TRAVEL, 0, under);
    }
    PcUiFrame_SubPanel(frame.right);
    const float left = frame.right.x + PC_UI_SPACE_LG, right = frame.right.x + frame.right.width - PC_UI_SPACE_LG;
    float y = frame.right.y + PC_UI_SPACE_MD;
    if (list) {
        char counter[24];
        PcUi_LineText(font, search.text[15][0], left, y, right - 120, PcUi_Category()->accent, PC_UI_TEXT_LABEL);
        SDL_snprintf(counter, sizeof(counter), "%d / %u", search.scroll + search.cursor + 1, search.listCount);
        PcUi_RightLabel(font, counter, right - 120, y, right, y + 24, PC_UI_MUTED, PC_UI_TEXT_LABEL);
        y += 32;
        for (u32 shown = 0; shown < search.listRows; shown++) {
            u16 text[48];
            BOOL gray, current;
            u32 index = (u32)search.scroll + shown;
            if (!BoxSearch_GetNativeRow(index, text, SDL_arraysize(text), &gray, &current))
                break;
            PcUiRect row = { left, y + shown * 46.0f, right - left, 42 };
            bool selected = (int)shown == search.cursor;
            // By the row's place in the list's window, so that none comes up again as the list scrolls
            const float in = PcUi_Shown(&choices, search.listMode << 8 | shown, shown * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
            const PcUiMotion motion = PcUi_MotionBegin();
            PcUi_SkinControl(PC_MENU_ROW, row, selected, TapAction(148, 12 + 24 * shown));
            // A row that cannot be chosen is still read under the cursor: muted there, on the lit row, and disabled off it
            u32 ink = gray ? (selected ? PC_UI_MUTED : PC_UI_DISABLED) : selected ? PC_UI_INK : PC_UI_WHITE;
            if (search.listMode - 1 == 5) {
                // The markings: each row is one of the six, lit while it is asked for
                PcUi_BoxLabel(font, marks[index % 6], (PcUiRect){ row.x + 44, row.y, 40, row.height }, 0,
                              current ? (selected ? PC_UI_INK : PcUi_Category()->pale) : PC_UI_DISABLED, PC_UI_TEXT_BODY);
                PcUi_BoxLabel(font, current ? "ON" : "OFF", (PcUiRect){ row.x + 110, row.y, 120, row.height }, 0, ink,
                              PC_UI_TEXT_LABEL);
            } else
                PcUi_BoxText(font, text, (PcUiRect){ row.x + 44, row.y, row.width - 60, row.height }, 0, ink, PC_UI_TEXT_BODY);
            // What is asked for now carries the category's mark at its left
            if (current && search.listMode - 1 != 5)
                PcUi_Fill(row.x + 16, row.y + 15, 12, 12, -0.45f, selected ? PC_UI_INK : PcUi_Category()->pale, 1);
            PcUi_MotionEnd(motion, (1 - in) * PC_UI_MOTION_TRAVEL, 0, in);
        }
        y += 7 * 46.0f + PC_UI_SPACE_SM;
    }
    // What the game says about where the cursor is, in its two blocks
    const float bottom = frame.right.y + frame.right.height - PC_UI_SPACE_MD;
    PcUi_RoleParagraph(font, search.text[14][0], left, y, right, bottom, PC_UI_WHITE, PC_UI_TEXT_BODY);
    if (search.text[14][1][0] != 0xffff)
        PcUi_RoleParagraph(font, search.text[14][1], left, y + 84, right, bottom, PC_UI_MUTED, PC_UI_TEXT_BODY);
    float hints = PcUiFrame_DirectionHintAt(font, "Move", PcUiFrame_FooterLeft(), PcUiFrame_FooterCenter()) + PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_A, list ? "Choose" : "Select", hints, PcUiFrame_FooterCenter()) + PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_B, "Back", hints, PcUiFrame_FooterCenter()) + PC_UI_KEY_GROUP_GAP;
    if (list)
        PcUiFrame_ButtonHintAt(font, PAD_BUTTON_SELECT, "Clear", hints, PcUiFrame_FooterCenter());
    return true;
}

bool PcBoxUi_Draw(void) {
    Font *font;
    Box2NativeInfo shown;
    if (!PcBoxUi_IsActive())
        return false;
    bool has = Box2Main_GetNativeInfo(&font, &shown);
    if (!font || !PcUi_Begin())
        return false;
    PcGx.battle_ui = false; // the whole screen is the port's
    if (!itemNames) {
        itemNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ITEM_NAMES, HEAPID_SYSTEM);
        abilityNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ABILITY_NAMES, HEAPID_SYSTEM);
        natureNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_NATURES, HEAPID_SYSTEM);
        moveNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_MOVE_NAMES, HEAPID_SYSTEM);
    }
    // Section 13: the PC Box is teal
    Box2NativeState state;
    bool known = Box2Main_GetNativeState(&state);
    PcUiFrame_Panel(font, "PC BOX", known && state.mode < SDL_arraysize(modes) ? modes[state.mode] : "STORAGE", NULL, PC_UI_CATEGORY_BOX, NULL);
    PcUi_BeginControls(&owner, OWNER_BOX);
    PcUiFrame_SubPanel((PcUiRect){ SIDE_LEFT, BAR_TOP, SIDE_WIDTH, ROW_BOTTOM - BAR_TOP });
    Lower lower = LOWER_DETAILS;
    if (known) {
        lower = LowerHalf(&state);
        TrayFrame(&state);
        Party(font, &state);
        BoxBar(font, &state);
        BottomRow(font, &state);
        if (!state.message)
            Fixed(font, &state);
        Icons(&state);
        // What the game asks comes up from the right; the Pokémon's own moves are part of its page, below
        static u8 asked;
        const float in = lower == LOWER_DETAILS ? 1 : PcUi_Shown(&asked, lower, 0, PC_UI_MOTION_PANEL);
        const PcUiMotion motion = PcUi_MotionBegin();
        DrawLower(font, &state, lower);
        PcUi_MotionEnd(motion, (1 - in) * PC_UI_MOTION_TRAVEL, 0, in);
    }
    // Another Pokémon's page fades in where the last one's was. One that changes while a page is still coming in does
    // not start it over, so that a held key never keeps the side dark.
    static u32 looked, turns;
    static float fading;
    const u32 who = has ? shown.info.pid : 0;
    if (who != looked) {
        looked = who;
        if (fading <= 0)
            turns++;
    }
    fading = PcUi_Changed(&turns, 0, turns, PC_UI_MOTION_PANEL);
    const PcUiMotion page = PcUi_MotionBegin();
    if (has)
        Details(font, &shown, lower == LOWER_DETAILS);
    else
        PcUi_RoleCenteredLabel(font, "No Pokémon selected", SIDE_LEFT, 220, SIDE_LEFT + SIDE_WIDTH, 260, PC_UI_MUTED, PC_UI_TEXT_BODY);
    PcUi_MotionEnd(page, 0, 0, 1 - fading);
    // The game reads these keys itself, so the hints name the ones the player bound; Back and Close are the game's own
    // two buttons, and take a click
    const float center = PcUiFrame_FooterCenter();
    Box2NativeActor button;
    float hints = PcUiFrame_DirectionHintAt(font, "Move", PcUiFrame_FooterLeft(), center) + PC_UI_KEY_GROUP_GAP;
    hints = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_A, "Select", hints, center) + PC_UI_KEY_GROUP_GAP;
    float end = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_B, "Back", hints, center);
    PcUi_Control(PcUi_CutShape((PcUiRect){ hints - 6, center - 16, end - hints + 12, 32 }, 0),
                 Actor(6, &button) ? TapAction(BACK_X, BOTTOM_Y) : (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_B });
    if (Actor(7, &button)) {
        hints = end + PC_UI_KEY_GROUP_GAP;
        end = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_X, "Close", hints, center);
        PcUi_Control(PcUi_CutShape((PcUiRect){ hints - 6, center - 16, end - hints + 12, 32 }, 0), TapAction(CLOSE_X, BOTTOM_Y));
    }
    return true;
}
