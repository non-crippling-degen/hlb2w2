#include "ui_space.h"
#include "battle_ui.h"
#include "ability_banner.h"
#include "battle/battle_proc.h"
#include "battle/btl_main.h"
#include "battle/btl_pokeparam.h"
#include "battle/btlv.h"
#include "battle/btlv_effect.h"
#include "battle/btlv_gauge.h"
#include "battle/btlv_input.h"
#include "battle_camera.h"
#include "battle_menu.h"
#include "pml/poke_party.h"
#include "boot.h"
#include "constants/arc.h"
#include "constants/battle.h"
#include "constants/pokemon.h"
#include "constants/sound.h"
#include "constants/text_banks.h"
#include "gfl/key.h"
#include "gfl/msg.h"
#include "gfl/proc.h"
#include "gfl/sound.h"
#include "gx_backend.h"
#include "nnsys/g3d.h"
#include "pml/move.h"
#include "screens/pokestar_set.h"
#include "settings.h"
#include "ui_assets.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_widgets.h"

static BtlvCore *owner;
static MsgData *moveNames;
static Uint16 pendingKeys, previousKeys;
// The command panel's choices after the four moves. Shift belongs to a triple battle's side Pokémon; the two rotations
// to a rotation battle.
enum {
    CHOICE_BAG = 4,
    CHOICE_POKEMON,
    CHOICE_RUN,
    CHOICE_SHIFT,
    CHOICE_ROTATE_LEFT,
    CHOICE_ROTATE_RIGHT,
    CHOICE_COUNT
};
static int cursor, pendingChoice = -1;
static u32 targetCursor;
static u32 previousScreen;
static int targetColumn;
// Ticks until a B at a yes or no that the game has not answered is given to it again
static int cancelAgain;
static PcUiRepeat repeat = { .previous = PC_UI_KEYS_CARRIED };
// The target panels' rows and columns as drawn, by the game's panel number: for two a side and for three
static const u8 targetCells[2][6][2] = { { { 1, 0 }, { 0, 1 }, { 1, 1 }, { 0, 0 } },
                                         { { 1, 0 }, { 0, 2 }, { 1, 1 }, { 0, 1 }, { 1, 2 }, { 0, 0 } } };

static bool Current(BtlvNativeState *state) {
    return GCTX_ProcMgrCurrentFunctions() == &BATTLE_PROC_FUNCTIONS && BtlvCore_GetNativeState(state);
}

bool PcBattleUi_IsActive(void) {
    BtlvNativeState state;
    return Current(&state);
}

static bool Commands(u32 screen) {
    return screen == 1 || screen == 2 || screen == 5;
}

// The Pokémon whose moves show: on the rotation screen, the one rotated to.
static BattleMon *Chooser(const BtlvNativeState *state, const BtlvInputNativeState *input) {
    return input->screen == 5 ? input->rotation[input->rotationSlot] : state->mon;
}

// The command page and the move page share four positions above the player's gauges, whose top this is: set as the
// gauges are counted, since a double battle has one or two of them and a rotation battle three.
static float gridTop = 462;
enum { TARGETS_RISE = 12 };

// The message state of a battle on the 1280x720 canvas. The level-up panel and the player's HP panel share their left
// and right edges, 8 apart, and the message box ends 12 short of them.
enum {
    PLAYER_PANEL_LEFT = 908,
    PLAYER_PANEL_WIDTH = 360,
    PLAYER_PANEL_HEIGHT = 68,
    LEVEL_UP_TOP = 312,
    LEVEL_UP_HEADER = 48,
    LEVEL_UP_ROWS_TOP = 12,
    LEVEL_UP_ROW = 36,
    LEVEL_UP_HEIGHT = LEVEL_UP_HEADER + LEVEL_UP_ROWS_TOP + 6 * LEVEL_UP_ROW + 12,
    LEVEL_UP_GAP = 8,
    LEVEL_UP_PADDING = 16,
    LEVEL_UP_TOTAL_RIGHT = 256,
    LEVEL_UP_GAIN_RIGHT = 344,
    LEVEL_UP_SLIDE = 12,
    LEVEL_UP_SLIDE_MS = 140,
    LEVEL_UP_STAGGER_MS = 40,
    LEVEL_UP_FLASH_MS = 320,
    LEVEL_UP_GAIN = PC_UI_HP_HEALTHY
};
// The message box, in the group held to the bottom left: it ends 12 short of the player's panels, which are held
// to the bottom right, so it is as wide as the scene and the UI scale leave it
static PcUiRect messageBox = { 12, 592, 884, 84 };
static float sceneRight = PC_UI_WIDTH;
// The top of the highest of the player's HP panels this frame
static float playerGaugeTop;
// The stage of the level-up panel on screen: 0 for none, 1 for the gains, 2 with the totals beside them
static u32 shown;
// When that stage came up
static Uint64 staged;
bool PcBattleUi_LevelUpShown(void) {
    return shown != 0;
}

static bool ChoiceExists(const BtlvNativeState *state, const BtlvInputNativeState *input, int choice) {
    BattleMon *mon = Chooser(state, input);
    if (input->screen == 1)
        return choice >= 0 && choice < 4;
    if (choice >= CHOICE_BAG && choice <= CHOICE_RUN)
        return false;
    if (choice < CHOICE_BAG)
        return mon && choice >= 0 && (u32)choice < GetBattleMonMoveCount(mon);
    if (choice == CHOICE_SHIFT)
        return input->rule == BTL_STYLE_TRIPLE && state->mon && state->mon != BtlvCore_GetMonAtViewPos(state->core, 4);
    if (choice >= CHOICE_ROTATE_LEFT)
        return input->rule == BTL_STYLE_ROTATION &&
               (input->screen != 5 || input->enabled[5 + choice - CHOICE_ROTATE_LEFT]);
    return true;
}

static PcUiRect ChoiceRect(const BtlvNativeState *state, const BtlvInputNativeState *input, int choice) {
    (void)state;
    (void)input;
    if (choice < CHOICE_BAG)
        // Section 10: four buttons of 176 by 52 with gutters of 8, sharing the player's panel's left and right edges
        return (PcUiRect){ PLAYER_PANEL_LEFT + (choice & 1) * 184, gridTop + (choice >> 1) * 60, 176, 52 };
    // Shift and the two rotations stand in the footer, at its right end, clear of its hints
    return (PcUiRect){ choice == CHOICE_ROTATE_LEFT ? 780 : 1028, 687, 240, 32 };
}

// Where a screen's entries are drawn, in up to three rows and columns: -1 is an empty place, and an entry as wide as
// several places stands in each
typedef int Places[3][3];

// Whether a column holds no more than one entry from row top down
static bool Alone(Places places, int column, int top) {
    int only = -1;
    for (int row = top; row < 3; row++) {
        const int at = places[row][column];
        if (at >= 0 && only >= 0 && at != only)
            return false;
        if (at >= 0)
            only = at;
    }
    return true;
}

// Takes the place (row, column) where the directions lead. Up and down go round their column, left and right round the
// columns; rows above top span them all. An entry alone in its column, or one left from such, is also reached across
// rows, as up and down do not lead to it.
static void Move(Places places, int columns, int top, Uint16 directions, int *row, int *column) {
    const int from = places[*row][*column];
    if (directions & (PAD_KEY_UP | PAD_KEY_DOWN)) {
        for (int i = 1; i < 3; i++) {
            const int to = (*row + (directions & PAD_KEY_DOWN ? i : 3 - i)) % 3;
            if (places[to][*column] >= 0 && places[to][*column] != from) {
                *row = to;
                return;
            }
        }
        return;
    }
    if (*row < top)
        return;
    for (int i = 1; i < columns; i++) {
        const int side = (*column + (directions & PAD_KEY_RIGHT ? i : columns - i)) % columns;
        const bool across = Alone(places, *column, top) || Alone(places, side, top);
        for (int j = -1; j < 3; j++) {
            const int to = j < 0 ? *row : j;
            if (to >= top && (j < 0 || across) && places[to][side] >= 0 && places[to][side] != from) {
                *row = to;
                *column = side;
                return;
            }
        }
    }
}

// The moves or commands, two by two, and under them Shift and the rotations, each below the column it stands under
static void MoveCommand(const BtlvNativeState *state, const BtlvInputNativeState *input, Uint16 directions) {
    Places places;
    SDL_memset(places, -1, sizeof(places));
    int row = 0, column = 0;
    for (int choice = 0; choice < CHOICE_COUNT; choice++) {
        if (!ChoiceExists(state, input, choice))
            continue;
        const int y = choice < CHOICE_BAG ? choice >> 1 : 2;
        const int x = choice < CHOICE_BAG ? choice & 1 : choice != CHOICE_ROTATE_LEFT;
        places[y][x] = choice;
        if (choice == cursor) {
            row = y;
            column = x;
        }
    }
    Move(places, 2, 0, directions, &row, &column);
    cursor = places[row][column];
}

static void Reset(const BtlvNativeState *state) {
    if (owner == state->core)
        return;
    owner = state->core;
    cursor = 0;
    pendingChoice = -1;
    pendingKeys = 0;
    previousKeys = PC_UI_KEYS_CARRIED;
    previousScreen = 0;
    repeat = (PcUiRepeat){ .previous = PC_UI_KEYS_CARRIED };
}

// Presses a button of the command screens. The rotation screen reads its buttons only from the touch panel, so there
// the press is a touch at the middle of the button, as the game lays its move screen out: the four moves, Back and the
// two rotations.
static bool Press(const BtlvNativeState *state, const BtlvInputNativeState *input, u32 button) {
    if (input->screen != 5)
        return BtlvInput_PressNativeButton(state->input, input->screen, button);
    static const u8 points[][2] = { { 64, 56 },   { 191, 56 }, { 64, 104 }, { 191, 104 },
                                    { 215, 168 }, { 40, 172 }, { 120, 172 } };
    if (!input->ready || button >= SDL_arraysize(points))
        return false;
    PcBoot_Tap(points[button][0], points[button][1]);
    return true;
}

static void Submit(const BtlvNativeState *state, const BtlvInputNativeState *input) {
    if (pendingChoice < 0 || !input->ready || !Commands(input->screen))
        return;
    // The four commands and the four moves are the game's own buttons in the same order; Shift and the rotations
    // follow Back on the move screen
    // A button the game has off, such as a move without PP, is not pressed, so the game says nothing
    if (ChoiceExists(state, input, pendingChoice) &&
        !Press(state, input,
               pendingChoice < CHOICE_BAG      ? (u32)pendingChoice
               : pendingChoice == CHOICE_SHIFT ? 5
                                               : (u32)(5 + pendingChoice - CHOICE_ROTATE_LEFT)))
        PcUi_Sound(PC_UI_SOUND_REFUSE);
    pendingChoice = -1;
}

// Whether a target group of the target screen can be picked: Cancel always, the others while their panel is lit.
static bool StopEnabled(const BtlvInputNativeState *input, u32 stop) {
    return stop < input->stopCount && input->enabled[(u8)input->stops[stop].a];
}

static bool StopCovers(const BtlvInputNativeState *input, u32 stop, int panel) {
    for (u32 i = 0; stop < input->stopCount && i < SDL_arraysize(input->stops[stop].corners); i++)
        if (input->stops[stop].corners[i] == panel)
            return true;
    return false;
}

// The target screen as drawn: Back across the top, the panels under it. A stop that takes several panels stands in
// each of their places.
static void MoveTarget(const BtlvInputNativeState *input, Uint16 directions) {
    const bool triple = input->rule == BTL_STYLE_TRIPLE;
    const int columns = triple ? 3 : 2, back = (int)input->stopCount - 1;
    Places places;
    SDL_memset(places, -1, sizeof(places));
    for (int column = 0; column < columns; column++)
        places[0][column] = back;
    for (int i = 0; i < columns * 2; i++)
        for (int stop = 0; stop < back; stop++)
            if (input->enabled[i] && StopEnabled(input, stop) && StopCovers(input, stop, i))
                places[1 + targetCells[triple][i][0]][targetCells[triple][i][1]] = stop;
    // The cursor's place: in the column it was last in, or the first that its stop stands in
    int row = 0, column = targetColumn;
    if ((int)targetCursor != back)
        for (int i = 0; i < columns * 2; i++) {
            const int x = (targetColumn + i / 2) % columns, y = 1 + i % 2;
            if (places[y][x] == (int)targetCursor) {
                row = y;
                column = x;
                break;
            }
        }
    Move(places, columns, 1, directions, &row, &column);
    targetColumn = column;
    if (places[row][column] >= 0)
        targetCursor = (u32)places[row][column];
}

Uint16 PcBattleUi_FilterKeys(Uint16 keys) {
    // Test aid: POKEBW2_TEST_LEVEL_UP_HOLD=MS keeps each stage of the level-up panel up for that long, whatever is
    // pressed, for a scripted run to photograph it.
    const char *hold = shown ? SDL_getenv("POKEBW2_TEST_LEVEL_UP_HOLD") : NULL;
    if (hold && SDL_GetTicks() - staged < SDL_strtoull(hold, NULL, 10))
        keys &= ~(PAD_BUTTON_A | PAD_BUTTON_B);
    keys = PcBattleMenu_FilterKeys(keys);
    if (PcBattleMenu_IsActive()) {
        // What is held on leaving the Bag or the party is not a press here
        previousKeys = repeat.previous = PC_UI_KEYS_CARRIED;
        return keys;
    }
    BtlvNativeState state;
    BtlvInputNativeState input;
    if (!Current(&state)) {
        owner = NULL;
        pendingChoice = -1;
        pendingKeys = 0;
        previousKeys = repeat.previous = PC_UI_KEYS_CARRIED;
        return keys;
    }
    Reset(&state);
    keys |= pendingKeys;
    pendingKeys = 0;
    if (keys & PAD_BUTTON_START)
        keys = (keys & ~PAD_BUTTON_START) | PAD_BUTTON_A;
    if (PcPokestar_SetPageInput() || !BtlvInput_GetNativeState(state.input, &input))
        return keys;
    u16 pressed = keys & ~previousKeys;
    const Uint16 moved = PcUiRepeat_Read(&repeat, keys);
    previousKeys = keys;
    if (input.screen != previousScreen) {
        pendingChoice = -1;
        cursor = 0;
        cancelAgain = 0;
    }
    if (input.screen != previousScreen)
        targetCursor = targetColumn = 0;
    previousScreen = input.screen;
    if (input.screen == 3) {
        if (input.stopCount) {
            targetCursor %= input.stopCount;
            for (u32 i = 0; !StopEnabled(&input, targetCursor) && i < input.stopCount; i++)
                targetCursor = (targetCursor + 1) % input.stopCount;
            const u32 before = targetCursor;
            if (moved)
                MoveTarget(&input, moved);
            if (targetCursor != before)
                GFL_SndSEPlay(SEQ_SE_SELECT1);
            if (pressed & PAD_BUTTON_A)
                BtlvInput_PressNativeButton(state.input, 3, input.stops[targetCursor].a);
            else if (pressed & PAD_BUTTON_B)
                BtlvInput_PressNativeButton(state.input, 3, input.stops[input.stopCount - 1].a);
        }
        return keys & ~(PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT | PAD_BUTTON_A | PAD_BUTTON_B);
    }
    if (Commands(input.screen)) {
        if (!ChoiceExists(&state, &input, cursor))
            cursor = 0;
        const int before = cursor;
        if (moved)
            MoveCommand(&state, &input, moved);
        if (cursor != before)
            GFL_SndSEPlay(SEQ_SE_SELECT1);
        if ((pressed & PAD_BUTTON_A) && pendingChoice < 0 && input.ready)
            pendingChoice = cursor;
        for (int side = 0; side < 2; side++) {
            if ((pressed & (side ? PAD_BUTTON_R : PAD_BUTTON_L)) && pendingChoice < 0 && input.ready &&
                ChoiceExists(&state, &input, CHOICE_ROTATE_LEFT + side))
                pendingChoice = CHOICE_ROTATE_LEFT + side;
        }
        if (pressed & PAD_BUTTON_B) {
            pendingChoice = -1;
            // On the commands B only takes the cursor back to the first, without the game hearing of it
            if (input.screen != 1)
                Press(&state, &input, 4);
            else if (cursor)
                PcUi_Sound(PC_UI_SOUND_MOVE);
            cursor = 0;
        }
        Submit(&state, &input);
        return keys & ~(PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT | PAD_BUTTON_A | PAD_BUTTON_B |
                        PAD_BUTTON_L | PAD_BUTTON_R);
    }
    // Yes or no, one above the other. The game's own cursor neither goes round nor moves on the first press after a
    // click, so the port keeps it here, and the game is only told the answer. B stays the game's, which knows whether
    // the question can be backed out of.
    if (input.screen == 4) {
        if (moved & (PAD_KEY_UP | PAD_KEY_DOWN)) {
            cursor = !cursor;
            GFL_SndSEPlay(SEQ_SE_SELECT1);
        }
        if (pressed & PAD_BUTTON_A)
            BtlvInput_PressNativeButton(state.input, 4, cursor);
        // A native press leaves the game's cursor hidden, and its first B then only shows it. A question still up on
        // the next tick gets B again, let go for that tick so that it is a press; one with no way back ignores both.
        if (cancelAgain && input.ready)
            keys = --cancelAgain ? keys & ~PAD_BUTTON_B : keys | PAD_BUTTON_B;
        else
            cancelAgain = pressed & PAD_BUTTON_B ? 2 : 0;
        return keys & ~(PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT | PAD_BUTTON_A);
    }
    return keys;
}

bool PcBattleUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    if (PcBattleMenu_IsActive())
        return PcBattleMenu_HandleEvent(video, event);
    BtlvNativeState state;
    BtlvInputNativeState input;
    if (!Current(&state))
        return false;
    Reset(&state);
    if (event->type == SDL_EVENT_KEY_DOWN || event->type == SDL_EVENT_MOUSE_WHEEL) {
        pendingKeys |= PcUi_EventKey(event);
        return true;
    }
    if (PcPokestar_SetPageEvent(video, event))
        return true;
    if (event->type != SDL_EVENT_MOUSE_BUTTON_DOWN || event->button.button != SDL_BUTTON_LEFT)
        return false;
    if (!BtlvInput_GetNativeState(state.input, &input))
        return true;
    PcUiAction action = PcUi_PointerAction(video, event, state.core, input.screen);
    if (action.kind == PC_UI_ACTION_KEY)
        pendingKeys |= action.value;
    else if (action.kind == PC_UI_ACTION_MENU && Commands(input.screen) && ChoiceExists(&state, &input, action.value)) {
        cursor = pendingChoice = action.value;
    } else if (action.kind == PC_UI_ACTION_ROW && input.screen == 4)
        BtlvInput_PressNativeButton(state.input, 4, action.value);
    else if (action.kind == PC_UI_ACTION_ROW && input.screen == 3) {
        for (u32 stop = 0; stop < input.stopCount; stop++) {
            if (StopCovers(&input, stop, action.value)) {
                BtlvInput_PressNativeButton(state.input, 3, input.stops[stop].a);
                break;
            }
        }
    }
    return true;
}

// Reserve the command area even as the camera moves. Triple battles also need a row below the team.
void PcBattleUi_Projection(float *scale, float *shift) {
    // The frame of the scene for each kind of battle: how tall the console's frame is drawn, and how far up it sits
    static const float single[] = { .82f, .30f }, twice[] = { .70f, .30f }, triple[] = { .55f, .26f };
    // In a rotation battle the two at the back stand lowest of all
    static const float rotation[] = { .60f, .33f }, opening[] = { .9f, .122f };
    static PcBattleCamera camera;
    static const float *view = single;
    static float wide = 1;
    BtlvNativeState state;
    BtlvInputNativeState input;
    if (GCTX_ProcMgrCurrentFunctions() != &BATTLE_PROC_FUNCTIONS) {
        // Between battles: the next one may be handed this one's memory, so it is told apart here and not by address
        PcBattleCamera_Reset(&camera);
        view = single;
        wide = 1;
        return;
    }
    // While the battle is being set up or taken down, the view stays as it was
    if (BtlvCore_GetNativeState(&state)) {
        bool known = BtlvInput_GetNativeState(state.input, &input);
        if (known)
            view = input.rule == BTL_STYLE_SINGLE     ? single
                   : input.rule == BTL_STYLE_TRIPLE   ? triple
                   : input.rule == BTL_STYLE_ROTATION ? rotation
                                                      : twice;
        bool out = BtlvEffect_GetWork() && (BtlvEffect_GetTrainerIndex(BTLV_MCSS_POS_TRAINER) != -1 ||
                                            BtlvEffect_GetTrainerIndex(BTLV_MCSS_POS_TRAINER + 2) != -1);
        wide = PcBattleCamera_Step(&camera, out, known && Commands(input.screen));
    }
    float scaleY = view[0], shiftY = view[1];
    if (view == single && wide < 1) {
        // The near stage is ten units along Z. Ease out only when it projects low
        // enough to reach the dialogue, keeping the normal field of view elsewhere.
        const fx32 (*matrix)[3] = NNS_G3dGlb.cameraMtx.m;
        float depth = -(matrix[3][2] + 10.0f * matrix[2][2]);
        float drop = -(matrix[3][1] + 10.0f * matrix[2][1]);
        float low = depth > 0 ? SDL_clamp((drop / depth - .40f) / .16f, 0, 1) : 0;
        scaleY -= .22f * low;
        shiftY += .02f + .11f * low;
    }
    *scale = scaleY + (opening[0] - scaleY) * wide;
    *shift = shiftY + (opening[1] - shiftY) * wide;
}

// A level-up's own panel, over the player's HP panel: the game's two stages in one table, the gains first and the
// new totals beside them once the game shows those. Nothing here is worked out: both come from the game.
static void LevelUp(const BtlvNativeState *state) {
    static const char *const names[] = { "HP", "Attack", "Defense", "Sp. Atk", "Sp. Def", "Speed" };
    static u16 gains[6];
    static Uint64 opened;
    if (!state->statsMode) {
        shown = 0;
        return;
    }
    const u16 values[] = { state->stats.hp,       state->stats.attack,    state->stats.defense,
                           state->stats.spAttack, state->stats.spDefense, state->stats.speed };
    Uint64 now = SDL_GetTicks();
    if (shown != state->statsMode) {
        if (!shown)
            opened = now;
        // The totals come without the gains, so the gains are kept from the stage before
        if (state->statsMode == 1 || !shown)
            SDL_memcpy(gains, values, sizeof(gains));
        staged = now;
        shown = state->statsMode;
    }
    bool still = PcSettings_Get()->reducedMotion != 0;
    float in = still ? 1 : SDL_min((float)(now - opened) / LEVEL_UP_SLIDE_MS, 1);
    float x = PLAYER_PANEL_LEFT;
    // Above whatever panels the player's side has up, and no lower than its place in a single battle
    float top = SDL_min(playerGaugeTop - LEVEL_UP_GAP - LEVEL_UP_HEIGHT, (float)LEVEL_UP_TOP);
    // Keep the stats in the gauge column even with a stack. The entry must clear the top gauge.
    float travel = SDL_min((float)LEVEL_UP_SLIDE, playerGaugeTop - top - LEVEL_UP_HEIGHT - 2);
    float y = top + (1 - in) * SDL_max(0.0f, travel);
    Font *font = state->font;
    u32 first = PcGx.vertex_count;
    PcUi_CutPanel(x, y, PLAYER_PANEL_WIDTH, LEVEL_UP_HEIGHT, PC_UI_CUT, PC_UI_PANEL_RAISED, 0.96f, PC_UI_ACCENT, 2,
                  -0.40f);
    // The header: a rule in the version's colour that ends in three steps, down for Black 2 and up for White 2
    float rule = y + LEVEL_UP_HEADER - 2, right = x + PLAYER_PANEL_WIDTH - LEVEL_UP_PADDING;
    PcUi_Fill(x + LEVEL_UP_PADDING, rule, PLAYER_PANEL_WIDTH - 2 * LEVEL_UP_PADDING - 18, 2, -0.42f, PC_UI_ACCENT_DEEP,
              1);
    for (u32 step = 0; step < 3; step++) {
#ifdef WHITE2
        float stepY = rule - 2 * step;
#else
        float stepY = rule - 4 + 2 * step;
#endif
        PcUi_Fill(right - 18 + step * 6, stepY, 6, 2, -0.42f, PC_UI_ACCENT, 1);
    }
    float center = y + LEVEL_UP_HEADER / 2.0f - 1;
    float line = PcUi_RoleLineTop(font, PC_UI_TEXT_VALUE, PcUi_Style(PC_UI_TEXT_VALUE)->scale, center);
    PcUi_LineLabel(font, "LEVEL UP!", x + LEVEL_UP_PADDING, line, x + 190, PC_UI_WHITE, PC_UI_TEXT_VALUE);
    // The level before and the one reached, the new one in the version's colour: a level-up is one level
    char text[16];
    SDL_snprintf(text, sizeof(text), "%u", state->stats.level);
    float levelX = right - PcUi_RoleLabelWidth(font, text, PC_UI_TEXT_VALUE);
    PcUi_LineLabel(font, text, levelX, line, right + 1, PC_UI_ACCENT, PC_UI_TEXT_VALUE);
    SDL_snprintf(text, sizeof(text), "Lv.%u \xe2\x86\x92 ", state->stats.level - 1);
    float beforeX = levelX - PcUi_RoleLabelWidth(font, text, PC_UI_TEXT_VALUE);
    PcUi_LineLabel(font, text, beforeX, line, levelX + 1, PC_UI_MUTED, PC_UI_TEXT_VALUE);
    for (u32 i = 0; i < SDL_arraysize(names); i++) {
        float rowY = y + LEVEL_UP_HEADER + LEVEL_UP_ROWS_TOP + i * LEVEL_UP_ROW;
        if (i & 1)
            PcUi_Fill(x + 2, rowY, PLAYER_PANEL_WIDTH - 4, LEVEL_UP_ROW, -0.42f, PC_UI_PURE_WHITE, 0.04f);
        // A gain lights its row for a moment, each row a little after the one above
        float since = (float)(now - staged) - i * LEVEL_UP_STAGGER_MS;
        if (!still && gains[i] && since >= 0 && since < LEVEL_UP_FLASH_MS)
            PcUi_Fill(x + 2, rowY, PLAYER_PANEL_WIDTH - 4, LEVEL_UP_ROW, -0.43f, PC_UI_ACCENT,
                      0.16f * (1 - since / LEVEL_UP_FLASH_MS));
        float scale = PcUi_Style(PC_UI_TEXT_BODY)->scale, middle = rowY + LEVEL_UP_ROW / 2.0f;
        float textY = PcUi_RoleLineTop(font, PC_UI_TEXT_BODY, scale, middle), bottom = textY + 16 * scale + 1;
        PcUi_RoleLabel(font, names[i], x + LEVEL_UP_PADDING, textY, x + 170, bottom, PC_UI_MUTED, PC_UI_TEXT_BODY);
        if (shown == 2) {
            SDL_snprintf(text, sizeof(text), "%u", values[i]);
            PcUi_RightLabel(font, text, x + 170, textY, x + LEVEL_UP_TOTAL_RIGHT, bottom, PC_UI_PURE_WHITE, PC_UI_TEXT_BODY);
        }
        SDL_snprintf(text, sizeof(text), "+%u", gains[i]);
        PcUi_RightLabel(font, text, x + LEVEL_UP_TOTAL_RIGHT + 8, textY, x + LEVEL_UP_GAIN_RIGHT, bottom,
                        gains[i] ? LEVEL_UP_GAIN : PC_UI_DISABLED, PC_UI_TEXT_BODY);
    }
    for (u32 i = first; i < PcGx.vertex_count; i++)
        PcGx.vertices[i].color[3] *= in;
}

// The hints of the moment: what confirms (NULL while there are only words to read on) and whether there is a way back
static void Footer(Font *font, const char *confirm, bool back) {
    const float center = PC_UI_FOOTER_HINT_CENTER;
    float left = PC_UI_FOOTER_HINT_LEFT;
    PcUiAnchor before = PcUiSpace_Anchor(PC_UI_ANCHOR_BOTTOM_LEFT);
    if (!confirm) {
        // The key the player has bound to confirming, whatever it is
        PcUiFrame_ButtonHintAt(font, PAD_BUTTON_A, "Continue", left, center);
    } else {
        left = PcUiFrame_DirectionHintAt(font, "Choose", left, center) + PC_UI_KEY_GROUP_GAP;
        left = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_A, confirm, left, center) + PC_UI_KEY_GROUP_GAP;
        if (back)
            PcUiFrame_ButtonHintAt(font, PAD_BUTTON_B, "Back", left, center);
    }
    PcUiSpace_Anchor(before);
}

// The two answers to a question, one above the other inside the message box's right end
static PcUiRect Answer(u32 index) {
    return (PcUiRect){ messageBox.x + messageBox.width - 244, messageBox.y + 7 + index * 37.0f, 232, 33 };
}

static void Message(const BtlvNativeState *state, bool decision) {
    u16 text[1024];
    u32 out = 0;
    for (u32 i = 0; i < 1023 && state->message[i] != 0xffff && out + 7 < SDL_arraysize(text); i++) {
        // The DS font's paired PK/MN ligature becomes the full name in the native font.
        if (state->message[i] == 0x2486 && state->message[i + 1] == 0x2487) {
            const u16 name[] = { 'P', 'o', 'k', 0xe9, 'm', 'o', 'n' };
            for (u32 j = 0; j < SDL_arraysize(name); j++)
                text[out++] = name[j];
            i++;
        } else {
            text[out++] = state->message[i];
        }
    }
    text[out] = 0xffff;
    // Padding 16 across and 10 down (section 10), in the dialogue role: 23 high on lines of 32
    const float right = decision ? Answer(0).x : messageBox.x + messageBox.width;
    PcUi_RoleParagraph(state->font, text, messageBox.x + 16, messageBox.y + 10, right - 16, messageBox.y + messageBox.height - 4,
                       PC_UI_DEFAULT_COLOR, PC_UI_TEXT_DIALOGUE);
}

static void HealthBar(float x, float y, float width, float height, float fill) {
    // The shared rule's colour (pc/ui_widgets.c), for a gauge the game animates in fractions
    u32 color = PcUi_HpColor((u32)(fill * 1000), 1000);
    u32 light = PcUi_Mix(color, PC_UI_PURE_WHITE, 0.5f);
    if (fill > 0) {
        PcUi_Solid(x, y, width * fill, height, color, 1);
        PcUi_Solid(x, y, width * fill, 2, light, 1);
    }
}

// Foes stack at the upper left. Triples leave the right flank open for the moving camera.
static void DrawGauge(const BtlvNativeState *state, u32 pos, u32 slot, u32 count, float panelTop, bool triple) {
    BtlvGaugeNativeState gauge;
    if (!BtlvGauge_GetNativeState(BtlvEffect_GetGauge(), pos, &gauge))
        return;
    BattleMon *mon = BtlvCore_GetMonAtViewPos(state->core, pos);
    if (!mon)
        return;
    bool player = !(pos & 1);
    bool compact = count > 1 || triple;
    bool showExp = player && !compact;
    // Section 10: the foe's panel is (12, 12, 352, 56) and the player's (908, 608, 360, 68)
    // ...and where the player's panels stack (double, rotation) each keeps the grid's left and right edges; three
    // side by side (triple) are compact, as the foe's always are
    float width = player && !triple ? PLAYER_PANEL_WIDTH : compact ? 304 : 352;
    float height = showExp ? PLAYER_PANEL_HEIGHT : compact ? 60 : 56;
    float x = player ? 1268 - width : 12;
    float y = showExp ? panelTop - height - 2 : player ? panelTop - height - 6 : 12;
    if (triple && player)
        x -= (2 - (int)slot) * (width + 4);
    else
        y += slot * (player ? -64.0f : 64.0f);
    // The player's panels hold to the bottom right of the scene, the foe's to the top left
    PcUiAnchor before = PcUiSpace_Anchor(player ? PC_UI_ANCHOR_BOTTOM_RIGHT : PC_UI_ANCHOR_TOP_LEFT);
    // A panel comes in from its own side of the screen, anew for another Pokémon
    static char panels[BTLV_GAUGE_POS_MAX];
    const u32 id = GetMonID(mon);
    const float in = PcUi_Shown(&panels[pos], id, 0, PC_UI_MOTION_PANEL);
    const PcUiMotion motion = PcUi_MotionBegin();
    PcMenuSkin_Add(showExp ? PC_BATTLE_PLAYER_HP : PC_BATTLE_ENEMY_HP, x, y, width, height, 0);
    // Lit as its HP falls, and not as it is healed: what changes is the count of the falls
    static struct {
        u32 id, falls;
        s32 hp;
    } seen[BTLV_GAUGE_POS_MAX];
    if (seen[pos].id == id && gauge.hp < seen[pos].hp)
        seen[pos].falls++;
    seen[pos].id = id;
    seen[pos].hp = gauge.hp;
    const float hurt = PcUi_Changed(&seen[pos], id, seen[pos].falls, PC_UI_MOTION_FLASH);
    // Inside the panel's cut corners
    if (hurt > 0)
        PcUi_Fill(x + 8, y + 6, width - 16, height - 12, -0.405f, PC_UI_DANGER, 0.22f * hurt);
    if (player)
        playerGaugeTop = SDL_min(playerGaugeTop, y);
    // The panel with the experience bar holds three rows in the height the others give two
    float row = showExp ? y - 5 : y;

    char text[48];
    SDL_snprintf(text, sizeof(text), "Lv.%u", gauge.level);
    float right = x + width - 18;
    float levelX = right - PcUi_RoleLabelWidth(state->font, text, PC_UI_TEXT_BODY);
    PcUi_LineLabel(state->font, text, levelX, y + (showExp ? 3 : 5), right + 1, PC_UI_WHITE, PC_UI_TEXT_BODY);
    u16 name[32];
    PokeParty_GetParam(BattleMon_GetViewSrcData(mon), PKM_PARAM_NICKNAME_RAW, name);
    float nameRight = levelX - (gauge.sex < 2 ? 32 : 8);
    PcUiTextFit fit = PcUi_FitText(state->font, name, PC_UI_TEXT_VALUE, nameRight - x - 16);
    PcUi_RoleText(state->font, name, x + 16, y + (showExp ? 2 : 4), nameRight, y + 36, PC_UI_WHITE, PC_UI_TEXT_VALUE);
    if (gauge.sex < 2)
        PcUi_BattleGender(gauge.sex, x + 21 + fit.width, y + (showExp ? 8 : 10), 17);

    // The gauge keeps its status only as the icon it shows: BTLV_GAUGE_STATUS_*.
    static const char *const status[] = { NULL, "PAR", "FRZ", "SLP", "PSN", "BRN" };
    u32 color, icon;
    const char *condition = BtlvGauge_GetStatus(BtlvEffect_GetGauge(), (int)pos, &color, &icon) &&
                                    icon < SDL_arraysize(status)
                                ? status[icon]
                                : NULL;
    PcUi_LineLabel(state->font, condition ? condition : "HP", x + 18, row + 31, x + 60,
                   condition ? PC_UI_WARNING : PC_UI_POKEMON, PC_UI_TEXT_LABEL);
    float barRight = right;
    if (player) {
        SDL_snprintf(text, sizeof(text), "%d/%d", gauge.hp, gauge.maxHp);
        float labelX = right - PcUi_RoleLabelWidth(state->font, text, PC_UI_TEXT_LABEL);
        PcUi_LineLabel(state->font, text, labelX, row + 31, right + 1, PC_UI_WHITE, PC_UI_TEXT_LABEL);
        // Keep the track still when the current HP loses a digit.
        const char *sample = gauge.maxHp >= 100 ? "888/888" : "88/88";
        barRight = right - PcUi_RoleLabelWidth(state->font, sample, PC_UI_TEXT_LABEL) - 12;
    }
    float barWidth = barRight - x - 64;
    float fill = gauge.maxHp ? SDL_clamp((float)gauge.hp / gauge.maxHp, 0, 1) : 0;
    PcUi_Solid(x + 61, row + 37, barWidth + 6, 13, PC_UI_BORDER, 1);
    PcUi_Solid(x + 64, row + 40, barWidth, 7, PC_UI_DIVIDER, 1);
    HealthBar(x + 64, row + 40, barWidth, 7, fill);
    // Where HP was: a pale strip that follows the bar down
    static char trails[BTLV_GAUGE_POS_MAX];
    const float trail = PcUi_Glide(&trails[pos], id, fill, PC_UI_MOTION_VALUE);
    if (trail > fill)
        PcUi_Solid(x + 64 + barWidth * fill, row + 40, barWidth * (trail - fill), 7,
                   PcUi_Mix(PcUi_HpColor((u32)(fill * 1000), 1000), PC_UI_PURE_WHITE, 0.65f), 1);
    if (showExp) {
        float exp = gauge.expMax ? SDL_clamp((float)gauge.exp / gauge.expMax, 0, 1) : 0;
        PcUi_LineLabel(state->font, "EXP", x + 18, y + 44, x + 60, PcUi_Mix(PC_UI_EXPERIENCE, PC_UI_PURE_WHITE, 0.4f), PC_UI_TEXT_CAPTION);
        PcUi_Solid(x + 64, y + 53, width - 82, 4, PC_UI_DIVIDER, 1);
        PcUi_Solid(x + 64, y + 53, (width - 82) * exp, 4, PC_UI_EXPERIENCE, 1);
    }
    PcUi_MotionEnd(motion, (player ? 1 : -1) * (1 - in) * PC_UI_MOTION_TRAVEL, 0, in);
    PcUiSpace_Anchor(before);
}

static void DrawGauges(const BtlvNativeState *state, float panelTop, bool triple) {
    playerGaugeTop = panelTop;
    if (!BtlvEffect_GetWork())
        return;
    u32 positions[2][4], counts[2] = { 0, 0 };
    BtlvGaugeNativeState gauge;
    for (u32 pos = 0; pos < 8; pos++) {
        if (counts[pos & 1] < 4 && BtlvGauge_GetNativeState(BtlvEffect_GetGauge(), pos, &gauge) &&
            BtlvCore_GetMonAtViewPos(state->core, pos))
            positions[pos & 1][counts[pos & 1]++] = pos;
    }
    // The player's gauges: one with its experience bar, a row of three in a triple battle, or a stack
    float stack = triple ? 82 : counts[0] > 1 ? 82 + (counts[0] - 1) * 64.0f : counts[0] == 1 ? 86 : 66;
    // The grid is 112 high and ends 8 above the highest of the player's panels (488 in a single battle)
    gridTop = panelTop - stack - 104;
    for (u32 side = 0; side < 2; side++)
        for (u32 i = 0; i < counts[side]; i++)
            // The opponent's positions run right to left as the player sees them.
            DrawGauge(state, positions[side][i], side ? counts[side] - 1 - i : i, counts[side], panelTop, triple);
}

// The target screen, where the move grid was: the opponent's panels above the player's, laid out as the Pokémon
// stand, under Back.
static void DrawTargets(const BtlvNativeState *state, const BtlvInputNativeState *input) {
    bool triple = input->rule == BTL_STYLE_TRIPLE;
    u32 columns = triple ? 3 : 2;
    float left = 1274 - columns * 178.0f;
    // Its rows are higher than the move grid's, so it starts higher and ends where that one does
    const float top = gridTop - TARGETS_RISE;
    static char up;
    const float in = PcUi_Shown(&up, 0, 0, PC_UI_MOTION_PANEL);
    const PcUiMotion motion = PcUi_MotionBegin();
    for (u32 i = 0; i < columns * 2; i++) {
        const BtlvInputTargetEntry *target = &input->targets[i];
        PcUiRect rect = { left + targetCells[triple][i][1] * 178, top + targetCells[triple][i][0] * 64, 172, 60 };
        bool aimed = StopCovers(input, targetCursor, (int)i) && input->enabled[i];
        PcUi_SkinControl(PC_BATTLE_MOVE, rect, aimed ? 1 : input->enabled[i] ? 0 : 2,
                         (PcUiAction){ input->enabled[i] ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, (int)i });
        if (!target->hp || !target->pkm) {
            PcUi_BoxLabel(state->font, "—", rect, 12, PC_UI_INK_MUTED, PC_UI_TEXT_VALUE);
            continue;
        }
        u16 name[32];
        PokeParty_GetParam(target->pkm, PKM_PARAM_NICKNAME_RAW, name);
        PcUi_RoleText(state->font, name, rect.x + 11, rect.y + 5, rect.x + 164, rect.y + 33,
                      input->enabled[i] ? PC_UI_WHITE : PC_UI_MUTED, PC_UI_TEXT_BODY);
        float fill = target->maxHp > 0 ? SDL_clamp((float)target->hp / target->maxHp, 0, 1) : 0;
        PcUi_Solid(rect.x + 12, rect.y + 40, 148, 9, PC_UI_DIVIDER, 1);
        HealthBar(rect.x + 12, rect.y + 40, 148, 9, fill);
    }
    bool back = input->stopCount && targetCursor == input->stopCount - 1;
    PcUi_SkinControl(PC_BATTLE_ACTION, (PcUiRect){ left, top - 38, 1268 - left, 36 }, back ? 1 : 4,
                     (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_B });
    PcUi_BoxLabel(state->font, "BACK", (PcUiRect){ left, top - 38, 1268 - left, 36 }, 8, back ? PC_UI_INK : PC_UI_WHITE,
                  PC_UI_TEXT_LABEL);
    PcUi_MotionEnd(motion, 0, (1 - in) * PC_UI_MOTION_TRAVEL, in);
}

static void MoveInfo(Font *font, u16 move) {
    static const char *const classes[] = { "STATUS", "PHYSICAL", "SPECIAL" };
    int category = PML_MoveGetCategory(move);
    u32 power = PML_MoveGetParam(move, MOVE_PARAM_POWER);
    u32 accuracy = PML_MoveGetParam(move, MOVE_PARAM_ACCURACY);
    char pwr[12] = "PWR —", acc[12] = "ACC —";
    if (power > 1)
        SDL_snprintf(pwr, sizeof(pwr), "PWR %u", power);
    if (accuracy && !PML_MoveIsAlwaysHit(move))
        SDL_snprintf(acc, sizeof(acc), "ACC %u", accuracy);
    float y = gridTop - 38;
    PcMenuSkin_Add(PC_BATTLE_ACTION, 918, y, 350, 36, PC_MENU_SKIN_FRAME);
    PcUi_LineLabel(font, (unsigned)category < SDL_arraysize(classes) ? classes[category] : "", 932, y + 7, 1040,
                   PC_UI_CYAN, PC_UI_TEXT_LABEL);
    PcUi_LineLabel(font, pwr, 1052, y + 7, 1148, PC_UI_WHITE, PC_UI_TEXT_LABEL);
    PcUi_LineLabel(font, acc, 1160, y + 7, 1258, PC_UI_WHITE, PC_UI_TEXT_LABEL);
}

static void DrawGrid(const BtlvNativeState *state, const BtlvInputNativeState *input) {
    static const char *const commands[2][4] = { { "FIGHT", "BAG", "POKÉMON", "RUN" }, { "ACTION!", "SCENARIO", "POKÉMON", "RETIRE" } };
    const char *const *labels = commands[GetStudioMode(state->mainModule) == BTL_STUDIO_MODE_FILM];
    static const u32 colors[] = { PC_UI_FIGHT, PC_UI_BAG, PC_UI_POKEMON, PC_UI_RUN };
    Font *font = state->font;
    BattleMon *chooser = Chooser(state, input);
    // The grid comes up from below as the choice begins. A grid that takes another's place turns in from the side:
    // the moves from the right, the commands back from the left.
    static char up, turn, details;
    const float risen = PcUi_Shown(&up, 0, 0, PC_UI_MOTION_PANEL);
    const float turned = PcUi_Shown(&turn, input->screen | (chooser ? (unsigned)GetMonID(chooser) << 8 : 0), 0,
                                    PC_UI_MOTION_PANEL);
    const float slide = risen < 1 ? 0 : (input->screen == 1 ? -1 : 1) * (1 - turned) * PC_UI_MOTION_TRAVEL;
    const float rise = (1 - risen) * PC_UI_MOTION_TRAVEL, alpha = SDL_min(risen, turned);
    u16 chosen = 0;
    PcUiMotion motion = PcUi_MotionBegin();
    for (int i = 0; i < 4; i++) {
        PcUiRect rect = ChoiceRect(state, input, i);
        float x = rect.x, y = rect.y;
        PcUiAction action = { PC_UI_ACTION_MENU, i };
        bool selected = cursor == i;
        if (input->screen == 1) {
            PcUi_SkinControl(PC_BATTLE_COMMAND, rect, i * 2 + selected, action);
            PcUi_BoxLabel(font, i == 3 && input->later ? "BACK" : labels[i], rect, 12, selected ? PC_UI_WHITE : colors[i],
                          PC_UI_TEXT_VALUE);
            continue;
        }
        if (!ChoiceExists(state, input, i)) {
            PcMenuSkin_Add(PC_BATTLE_MOVE, x, y, rect.width, rect.height, 2 | PC_MENU_SKIN_FRAME);
            continue;
        }
        u8 pp, maxPP;
        u16 move = BattleMon_GetMoveInfo(chooser, i, &pp, &maxPP);
        PcUi_SkinControl(PC_BATTLE_MOVE, rect, selected ? 1 : pp ? 0 : 2, action);
        u16 name[128];
        GFL_MsgDataLoadRawStr(moveNames, move, name, SDL_arraysize(name));
        PcUi_RoleText(font, name, x + 11, y + 5, x + 164, y + 33, pp ? PC_UI_WHITE : PC_UI_MUTED, PC_UI_TEXT_BODY);
        u32 type = PML_MoveGetParam(move, MOVE_PARAM_TYPE);
        PcMenuSkin_Add(PC_BATTLE_ICON, x + 10, y + 32, 20, 20, type);
        PcUi_TypeBadge(type, i, 6, x + 32, y + 33, 61, 17);
        char value[16];
        SDL_snprintf(value, sizeof(value), "%u/%u", pp, maxPP);
        PcUi_RightLabel(font, value, x + 95, y + 31, x + 155, y + 55, pp ? PC_UI_WHITE : PC_UI_DANGER,
                        PC_UI_TEXT_LABEL);
        if (selected)
            chosen = move;
    }
    PcUi_MotionEnd(motion, slide, rise, alpha);
    // The details move with the grid, and their words fade over when another move is in hand
    if (chosen) {
        const float over = PcUi_Shown(&details, chosen, 0, PC_UI_MOTION_PANEL);
        motion = PcUi_MotionBegin();
        MoveInfo(font, chosen);
        PcUi_MotionEnd(motion, slide, rise, SDL_min(alpha, over));
    }
    static const char *const extras[] = { "Shift", "Rotate left", "Rotate right" };
    motion = PcUi_MotionBegin();
    for (int choice = CHOICE_SHIFT; choice < CHOICE_COUNT; choice++) {
        if (!ChoiceExists(state, input, choice))
            continue;
        PcUiRect rect = ChoiceRect(state, input, choice);
        PcUi_SkinControl(PC_BATTLE_ACTION, rect, cursor == choice ? 1 : 4, (PcUiAction){ PC_UI_ACTION_MENU, choice });
        // The rotations are on L and R, whose keys stand on them
        if (choice >= CHOICE_ROTATE_LEFT) {
            const float end = PcUiFrame_ButtonCap(font, choice == CHOICE_ROTATE_LEFT ? PAD_BUTTON_L : PAD_BUTTON_R, NULL, rect.x + 14, rect.y + rect.height / 2);
            rect.width -= end - rect.x;
            rect.x = end;
        }
        PcUi_BoxLabel(font, extras[choice - CHOICE_SHIFT], rect, 8, cursor == choice ? PC_UI_INK : PC_UI_WHITE, PC_UI_TEXT_LABEL);
    }
    PcUi_MotionEnd(motion, slide, rise, alpha);
    Footer(font, input->screen == 1 ? "Select" : "Use", input->screen != 1 || input->later);
}

// A trainer's party as the game counts it, one ball for each of its six places
typedef enum { PARTY_NONE, PARTY_FIT, PARTY_FAINTED, PARTY_STATUS } PartyBall;

// The parties of a side (0 the player's, 1 the other's), by the rules of the game's own gauge of balls: with two trainers
// on a side each has three places. False without a trainer there.
static bool PartyBalls(const BtlvNativeState *state, u32 side, PartyBall balls[6]) {
    BtlMainModule *battle = state->mainModule;
    const u32 type = BtlSetup_GetBattleType(battle);
    if (type == BTL_TYPE_WILD || type == BTL_TYPE_CAPTURE_DEMO)
        return false;
    u8 clients[2] = { 0 };
    u32 count = 0;
    for (u32 pos = 0; pos <= GetValidPosMax(battle) && count < 2; pos++) {
        const u8 client = GetClientIDFromPos(battle, pos);
        if (IsActivePos(battle, pos) && ((pos ^ battle->playerPos) & 1) == side && client < 4 && (!count || clients[0] != client))
            clients[count++] = client;
    }
    SDL_memset(balls, 0, 6 * sizeof(*balls));
    for (u32 i = 0; i < count; i++) {
        const BattleParty *party = GetClientParty(&battle->pokeCons[0], clients[i]);
        const u32 places = 6 / count, members = SDL_min(GetNumMonsInParty(party), places);
        for (u32 j = 0; j < members; j++) {
            BattleMon *mon = GetBattleMonFromParty(party, j);
            balls[i * places + j] = !mon || !CanPokemonBattle(mon) ? (mon && IsFainted(mon) ? PARTY_FAINTED : PARTY_NONE)
                                    : GetBattleMonStatus(mon)      ? PARTY_STATUS
                                                                   : PARTY_FIT;
        }
    }
    return count != 0;
}

enum { PARTY_BALL = 16, PARTY_BALL_STEP = 20, PARTY_ROW_HEIGHT = 24, PARTY_ROW_WIDTH = 5 * PARTY_BALL_STEP + PARTY_BALL + 20 };

// A ball of the port's own drawing, eight pixels a side of two: whole, with an amber upper half for a status, grey and
// crossed for one that fainted, a small dot where the party has nobody
static void DrawBall(float x, float y, PartyBall ball) {
    static const char *const picture[] = { "..####..", ".#lttd#.", "#lttttd#", "###ww###",
                                           "#w#ww#s#", "#wwwwss#", ".#wwss#.", "..####.." };
    if (ball == PARTY_NONE) {
        PcUi_Fill(x + 6, y + 6, 4, 4, -0.47f, PC_UI_DISABLED, 1);
        return;
    }
    const u32 top = ball == PARTY_FAINTED ? PC_UI_DISABLED : ball == PARTY_STATUS ? PC_UI_WARNING : PC_UI_FIGHT;
    const u32 foot = ball == PARTY_FAINTED ? PC_UI_MUTED : PC_UI_PURE_WHITE;
    for (u32 row = 0; row < PARTY_BALL / 2; row++)
        for (u32 at = 0, end; at < PARTY_BALL / 2; at = end) {
            const char pixel = picture[row][at];
            for (end = at + 1; end < PARTY_BALL / 2 && picture[row][end] == pixel;)
                end++;
            if (pixel == '.')
                continue;
            const u32 color = pixel == '#'   ? PC_UI_BORDER
                              : pixel == 't' ? top
                              : pixel == 'l' ? PcUi_Mix(top, PC_UI_PURE_WHITE, 0.6f)
                              : pixel == 'd' ? PcUi_Mix(top, PC_UI_BORDER, 0.35f)
                              : pixel == 's' ? PcUi_Mix(foot, PC_UI_BORDER, 0.3f)
                                             : foot;
            PcUi_Fill(x + at * 2, y + row * 2, (end - at) * 2, 2, -0.47f, color, 1);
        }
    for (u32 i = 0; ball == PARTY_FAINTED && i < 6; i++) {
        PcUi_Fill(x + 2 + i * 2, y + 2 + i * 2, 4, 2, -0.48f, PC_UI_DANGER, 1);
        PcUi_Fill(x + 10 - i * 2, y + 2 + i * 2, 4, 2, -0.48f, PC_UI_DANGER, 1);
    }
}

// The row of balls of a trainer's party: under the foe's panels, and over the right end of the message box for the player,
// clear of the commands and of the Pokémon (top is what it stands on: a triple battle's panels are over the box). A
// side's shows while its trainer or any panel does, so it goes with the panels when a move takes the screen.
static void DrawParties(const BtlvNativeState *state, u32 rule, float top) {
    if (!BtlvEffect_GetWork())
        return;
    bool panels = false, trainers[2] = { false, false };
    u32 foes = 0;
    BtlvGaugeNativeState gauge;
    for (u32 pos = 0; pos < 8; pos++)
        if (BtlvGauge_GetNativeState(BtlvEffect_GetGauge(), pos, &gauge) && BtlvCore_GetMonAtViewPos(state->core, pos)) {
            panels = true;
            foes += pos & 1;
        }
    for (int pos = BTLV_MCSS_POS_TRAINER; pos < BTLV_MCSS_POS_TRAINER + 6; pos++)
        trainers[pos & 1] |= BtlvEffect_GetTrainerIndex(pos) != -1;
    for (u32 side = 0; side < 2; side++) {
        PartyBall balls[6];
        if ((!panels && !trainers[side]) || !PartyBalls(state, side, balls))
            continue;
        PcUiAnchor before = PcUiSpace_Anchor(side ? PC_UI_ANCHOR_TOP_LEFT : PC_UI_ANCHOR_BOTTOM_LEFT);
        const float x = side ? 12 : messageBox.x + messageBox.width - PARTY_ROW_WIDTH;
        // The foe's row keeps its place while its panels are not up yet, or away for a turn's play
        const u32 over = foes ? foes : rule == BTL_STYLE_SINGLE ? 1 : rule == BTL_STYLE_DOUBLE ? 2 : 3;
        const float y = !side ? top - PC_UI_SPACE_XS - PARTY_ROW_HEIGHT : over < 2 ? 72 : 12 + over * 64.0f;
        // The panel of a move's details
        PcMenuSkin_Add(PC_BATTLE_ACTION, x, y, PARTY_ROW_WIDTH, PARTY_ROW_HEIGHT, PC_MENU_SKIN_FRAME);
        for (u32 i = 0; i < 6; i++) {
            // The balls come up one after another
            static char rows[2];
            const float in = PcUi_Shown(&rows[side], i, i * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
            const PcUiMotion motion = PcUi_MotionBegin();
            // The first of the party stands at the outer end of either row's own side
            DrawBall(x + 10 + (side ? i : 5 - i) * PARTY_BALL_STEP, y + (PARTY_ROW_HEIGHT - PARTY_BALL) / 2, balls[i]);
            PcUi_MotionEnd(motion, 0, (1 - in) * PC_UI_MOTION_TRAVEL, in);
        }
        PcUiSpace_Anchor(before);
    }
}

static bool Draw(void);
bool PcBattleUi_Draw(void) {
    bool drawn = Draw();
    PcUiSpace_Anchor(PC_UI_ANCHOR_FRAME);
    return drawn;
}

// The battle's own screens. Three groups: the message, its bar and the hints hold to the bottom left of the scene;
// the player's panels, the commands, the moves, the targets and the level-up panel to the bottom right; the foe's
// panels to the top left. Each keeps its distance from its corner at any window shape and UI scale.
static bool Draw(void) {
    if (PcBattleMenu_Draw())
        return true;
    BtlvNativeState state;
    BtlvInputNativeState input = { 0 };
    if (!Current(&state) || !PcUi_Begin())
        return false;
    Reset(&state);
    PcGx.battle_ui = true;
    if (!moveNames)
        moveNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_MOVE_NAMES, HEAPID_SYSTEM);
    BtlvInput_GetNativeState(state.input, &input);
    PcUi_BeginControls(state.core, input.screen);
    bool choosing = Commands(input.screen), targeting = input.screen == 3;
    bool triple = input.rule == BTL_STYLE_TRIPLE;
    // A triple battle's three gauges stand in a row over the message box; the others go beside it
    bool beside = !triple;
    float bounds[4];
    PcUiSpace_Anchor(PC_UI_ANCHOR_BOTTOM_LEFT);
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_BOTTOM_LEFT, bounds);
    sceneRight = bounds[2];
    messageBox.width = sceneRight - 384 - messageBox.x;
    // The strip under the hints is one of the pictures the keycaps are, and lies under them: a shape would cover them. It
    // grows and shrinks with them. The box is as wide as the scene leaves it.
    if (SDL_fabsf(sceneRight - PC_UI_WIDTH) < 0.5f && SDL_fabsf(bounds[0]) < 0.5f) {
        // The bar's own picture, box and strip, is drawn for a scene 1280 wide
        PcMenuSkin_Add(PC_BATTLE_NOTICE, 0, 570, PC_UI_WIDTH, 150, 0);
    } else {
        PcMenuSkin_Add(PC_MENU_FOOTER, bounds[0], PC_UI_FOOTER_BAR_TOP, bounds[2] - bounds[0], PC_UI_FOOTER_BAR_HEIGHT, 0);
        PcUi_CutPanel(messageBox.x, messageBox.y, messageBox.width, messageBox.height, PC_UI_CUT, PC_UI_BUTTON, 0.93f,
                      PC_UI_PANEL_LINE, 2, -0.40f);
    }
    const u32 studio = GetStudioMode(state.mainModule);
    // The audience sees no gauges
    if (studio != BTL_STUDIO_MODE_PLAYBACK)
        DrawGauges(&state, beside ? 678 : 570, triple);
    Message(&state, input.screen == 4);
    if (PcPokestar_DrawSetPage(state.font))
        return true;
    PcAbilityBanner_Draw(state.font, triple ? playerGaugeTop : messageBox.y);
    PcUiSpace_Anchor(PC_UI_ANCHOR_BOTTOM_RIGHT);
    if (studio == BTL_STUDIO_MODE_NONE && !state.statsMode)
        DrawParties(&state, input.rule, triple ? playerGaugeTop : messageBox.y);
    if (choosing) {
        DrawGrid(&state, &input);
        return true;
    }
    if (targeting) {
        DrawTargets(&state, &input);
        Footer(state.font, "Confirm", true);
        return true;
    }
    if (!choosing) {
        if (input.screen == 4) {
            PcUiSpace_Anchor(PC_UI_ANCHOR_BOTTOM_LEFT);
            static char up;
            const float in = PcUi_Shown(&up, 0, 0, PC_UI_MOTION_PANEL);
            const PcUiMotion motion = PcUi_MotionBegin();
            for (u32 i = 0; i < 2; i++) {
                // Shapes, as the box is one in a wide scene and would cover the buttons' picture
                const PcUiRect rect = Answer(i);
                const float lit = cursor == (int)i ? PcUi_Lit(rect) : 0;
                PcUi_CutPanel(rect.x, rect.y, rect.width, rect.height, 6, PcUi_Mix(PC_UI_BUTTON, PC_UI_ACCENT_DEEP, lit), 1,
                              PcUi_Mix(PC_UI_PANEL_LINE, PC_UI_ACCENT_PALE, lit), 2, -0.42f);
                PcUi_Control(PcUi_CutShape(rect, 6), (PcUiAction){ PC_UI_ACTION_ROW, (int)i });
                PcUi_BoxText(state.font, input.choices[i], rect, 16, PC_UI_WHITE, PC_UI_TEXT_VALUE);
            }
            PcUi_MotionEnd(motion, 0, (1 - in) * PC_UI_MOTION_TRAVEL, in);
            Footer(state.font, "Confirm", true);
            return true;
        }
        PcUiSpace_Anchor(PC_UI_ANCHOR_BOTTOM_LEFT);
        PcUi_Control(PcUi_CutShape(messageBox, PC_UI_CUT), (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
        PcUiSpace_Anchor(PC_UI_ANCHOR_BOTTOM_RIGHT);
        LevelUp(&state);
        Footer(state.font, NULL, false);
        return true;
    }
    Footer(state.font, "Confirm", true);
    return true;
}
