#include "battle_ui.h"
#include "battle/battle_proc.h"
#include "battle/btl_main.h"
#include "battle/btl_pokeparam.h"
#include "battle/btlv.h"
#include "battle/btlv_effect.h"
#include "battle/btlv_gauge.h"
#include "battle/btlv_input.h"
#include "battle_camera.h"
#include "battle_menu.h"
#include "boot.h"
#include "constants/arc.h"
#include "constants/battle.h"
#include "constants/pokemon.h"
#include "constants/text_banks.h"
#include "gfl/key.h"
#include "gfl/msg.h"
#include "gfl/proc.h"
#include "gx_backend.h"
#include "nnsys/g3d.h"
#include "pml/poke_party.h"
#include "pml/move.h"
#include "settings.h"
#include "ui_assets.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_frame.h"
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
static u32 previousScreen, heldFrames;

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

// In singles, use the native command and move pages in the same four positions.
static bool SingleGrid(const BtlvInputNativeState *input) {
    return input->rule == BTL_STYLE_SINGLE && (input->screen == 1 || input->screen == 2);
}

static bool ChoiceExists(const BtlvNativeState *state, const BtlvInputNativeState *input, int choice) {
    BattleMon *mon = Chooser(state, input);
    if (SingleGrid(input) && (input->screen == 1 || choice >= 4))
        return choice >= 0 && choice < 4;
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
    if (SingleGrid(input))
        return (PcUiRect){ 918 + (choice & 1) * 178, 462 + (choice >> 1) * 64, 172, 60 };
    if (choice < CHOICE_BAG)
        return (PcUiRect){ 616 + (choice & 1) * 328, 546 + (choice >> 1) * 62, 324, 58 };
    if (choice >= CHOICE_ROTATE_LEFT)
        return (PcUiRect){ 12 + (choice - CHOICE_ROTATE_LEFT) * 298, 684, 290, 34 }; // in the footer, left of its hints
    if (ChoiceExists(state, input, CHOICE_SHIFT)) {
        static const PcUiRect rects[] = {
            { 12, 606, 130, 60 }, { 146, 606, 184, 60 }, { 334, 606, 130, 60 }, { 468, 606, 132, 60 }
        };
        return rects[choice - CHOICE_BAG];
    }
    static const PcUiRect rects[] = { { 12, 606, 168, 60 }, { 188, 606, 220, 60 }, { 416, 606, 184, 60 } };
    return rects[choice - CHOICE_BAG];
}

// The nearest choice in the direction pressed, or the same one if there is none.
static int Neighbour(const BtlvNativeState *state, const BtlvInputNativeState *input, int from, u16 direction) {
    PcUiRect a = ChoiceRect(state, input, from);
    float best = 0;
    int found = from;
    for (int choice = 0; choice < CHOICE_COUNT; choice++) {
        if (choice == from || !ChoiceExists(state, input, choice))
            continue;
        PcUiRect b = ChoiceRect(state, input, choice);
        float dx = b.x + b.width / 2 - a.x - a.width / 2, dy = b.y + b.height / 2 - a.y - a.height / 2;
        float along = direction == PAD_KEY_RIGHT  ? dx
                      : direction == PAD_KEY_LEFT ? -dx
                      : direction == PAD_KEY_DOWN ? dy
                                                  : -dy;
        float across = SDL_fabsf(direction & (PAD_KEY_LEFT | PAD_KEY_RIGHT) ? dy : dx);
        if (along < 8)
            continue;
        float score = along + 3 * across;
        if (found == from || score < best) {
            best = score;
            found = choice;
        }
    }
    return found;
}

static void Reset(const BtlvNativeState *state) {
    if (owner == state->core)
        return;
    owner = state->core;
    cursor = 0;
    pendingChoice = -1;
    previousKeys = pendingKeys = 0;
    previousScreen = heldFrames = 0;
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
    if (SingleGrid(input)) {
        if (ChoiceExists(state, input, pendingChoice))
            Press(state, input, (u32)pendingChoice);
        pendingChoice = -1;
        return;
    }
    bool moves = input->screen != 1;
    if (pendingChoice < CHOICE_BAG || pendingChoice >= CHOICE_SHIFT) {
        // A move, a shift and a rotation are all buttons of the move screen, which Fight opens.
        if (!moves) {
            if (!BtlvInput_PressNativeButton(state->input, 1, 0))
                pendingChoice = -1;
            return;
        }
        Press(state, input,
              pendingChoice < CHOICE_BAG      ? (u32)pendingChoice
              : pendingChoice == CHOICE_SHIFT ? 5
                                              : (u32)(5 + pendingChoice - CHOICE_ROTATE_LEFT));
        pendingChoice = -1;
    } else if (moves) {
        if (Press(state, input, 4))
            pendingChoice = -1;
    } else {
        BtlvInput_PressNativeButton(state->input, 1, pendingChoice - 3);
        pendingChoice = -1;
    }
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

Uint16 PcBattleUi_FilterKeys(Uint16 keys) {
    keys = PcBattleMenu_FilterKeys(keys);
    if (PcBattleMenu_IsActive())
        return keys;
    BtlvNativeState state;
    BtlvInputNativeState input;
    if (!Current(&state)) {
        owner = NULL;
        pendingChoice = -1;
        previousKeys = pendingKeys = 0;
        return keys;
    }
    Reset(&state);
    keys |= pendingKeys;
    pendingKeys = 0;
    if (keys & PAD_BUTTON_START)
        keys = (keys & ~PAD_BUTTON_START) | PAD_BUTTON_A;
    if (!BtlvInput_GetNativeState(state.input, &input))
        return keys;
    u16 pressed = keys & ~previousKeys;
    u16 directions = keys & (PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT);
    if (directions != (previousKeys & (PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT)))
        heldFrames = 0;
    previousKeys = keys;
    if (input.screen != previousScreen && (SingleGrid(&input) || input.screen == 1 || !Commands(input.screen))) {
        pendingChoice = -1;
        cursor = 0;
    }
    if (input.screen != previousScreen)
        targetCursor = 0;
    previousScreen = input.screen;
    if (input.screen == 3) {
        if (input.stopCount) {
            targetCursor %= input.stopCount;
            int step = pressed & (PAD_KEY_RIGHT | PAD_KEY_DOWN) ? 1 : pressed & (PAD_KEY_LEFT | PAD_KEY_UP) ? -1 : 0;
            for (u32 i = 0; step && i < input.stopCount; i++) {
                targetCursor = (targetCursor + input.stopCount + step) % input.stopCount;
                if (StopEnabled(&input, targetCursor))
                    break;
            }
            for (u32 i = 0; !StopEnabled(&input, targetCursor) && i < input.stopCount; i++)
                targetCursor = (targetCursor + 1) % input.stopCount;
            if (pressed & PAD_BUTTON_A)
                BtlvInput_PressNativeButton(state.input, 3, input.stops[targetCursor].a);
            else if (pressed & PAD_BUTTON_B)
                BtlvInput_PressNativeButton(state.input, 3, input.stops[input.stopCount - 1].a);
        }
        return keys & ~(PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT | PAD_BUTTON_A | PAD_BUTTON_B);
    }
    if (Commands(input.screen)) {
        if (!ChoiceExists(&state, &input, cursor))
            cursor = SingleGrid(&input) ? 0 : CHOICE_BAG;
        if (directions && (heldFrames == 0 || (heldFrames >= 20 && heldFrames % 5 == 0))) {
            u16 direction = directions & PAD_KEY_RIGHT  ? PAD_KEY_RIGHT
                            : directions & PAD_KEY_LEFT ? PAD_KEY_LEFT
                            : directions & PAD_KEY_DOWN ? PAD_KEY_DOWN
                                                        : PAD_KEY_UP;
            cursor = Neighbour(&state, &input, cursor, direction);
        }
        if ((pressed & PAD_BUTTON_A) && pendingChoice < 0 && input.ready)
            pendingChoice = cursor;
        for (int side = 0; side < 2; side++) {
            if ((pressed & (side ? PAD_BUTTON_R : PAD_BUTTON_L)) && pendingChoice < 0 && input.ready &&
                ChoiceExists(&state, &input, CHOICE_ROTATE_LEFT + side))
                pendingChoice = CHOICE_ROTATE_LEFT + side;
        }
        if (pressed & PAD_BUTTON_B) {
            pendingChoice = -1;
            cursor = 0;
            if (input.screen != 1)
                Press(&state, &input, 4);
        }
        Submit(&state, &input);
        heldFrames++;
        return keys & ~(PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT | PAD_BUTTON_A | PAD_BUTTON_B |
                        PAD_BUTTON_L | PAD_BUTTON_R);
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

static void Footer(Font *font, bool choosing) {
    const float center = 701;
    float right = 1252;
    if (!choosing) {
        PcUiFrame_KeyHint(font, "Enter", "Continue", right, center, 54, PAD_BUTTON_A);
        return;
    }
    right =
        PcUiFrame_KeyHint(font, "Esc", "Back", right, center, 42, PAD_BUTTON_B) - PC_UI_KEY_GROUP_GAP;
    right = PcUiFrame_KeyHint(font, "Enter", "Confirm", right, center, 54, PAD_BUTTON_A) -
            PC_UI_KEY_GROUP_GAP;
    PcUiFrame_DirectionHint(font, "Select", right, center);
}

static void Message(const BtlvNativeState *state, bool choosing, bool decision) {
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
    if (choosing) {
        PcUiTextFit fit = PcUi_FitText(state->font, text, PC_UI_TEXT_VALUE, 534);
        PcUi_RoleCenteredText(state->font, text, 30, 573 - PC_UI_FONT_CELL / 2 * fit.scale, 582, 600,
                              PC_UI_DEFAULT_COLOR, PC_UI_TEXT_VALUE);
    } else {
        PcUi_RoleParagraph(state->font, text, 30, 592,
                           state->statsMode ? 620
                           : decision       ? 820
                                            : 890,
                           664, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_VALUE);
    }
}

static void HealthBar(float x, float y, float width, float height, float fill) {
    u32 color = fill > .5f ? 0x61e77b : fill > .2f ? 0xffcb39 : 0xf85848;
    u32 light = fill > .5f ? 0xb5ffba : fill > .2f ? 0xffec83 : 0xff9a75;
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
    float width = compact ? 304 : player ? 350 : 340;
    float height = showExp ? 80 : 60;
    float x = player ? 1268 - width : 12;
    float y = player ? panelTop - height - 6 : 12;
    if (triple && player)
        x -= (2 - (int)slot) * (width + 4);
    else
        y += slot * (player ? -64.0f : 64.0f);
    PcMenuSkin_Add(showExp ? PC_BATTLE_PLAYER_HP : PC_BATTLE_ENEMY_HP, x, y, width, height, 0);

    char text[48];
    SDL_snprintf(text, sizeof(text), "Lv.%u", gauge.level);
    float right = x + width - 18;
    float levelX = right - PcUi_RoleLabelWidth(state->font, text, PC_UI_TEXT_BODY);
    PcUi_LineLabel(state->font, text, levelX, y + 5, right + 1, PC_UI_WHITE, PC_UI_TEXT_BODY);
    u16 name[32];
    PokeParty_GetParam(BattleMon_GetViewSrcData(mon), PKM_PARAM_NICKNAME_RAW, name);
    float nameRight = levelX - (gauge.sex < 2 ? 32 : 8);
    PcUiTextFit fit = PcUi_FitText(state->font, name, PC_UI_TEXT_VALUE, nameRight - x - 16);
    PcUi_RoleText(state->font, name, x + 16, y + 4, nameRight, y + 36, PC_UI_WHITE, PC_UI_TEXT_VALUE);
    if (gauge.sex < 2)
        PcUi_BattleGender(gauge.sex, x + 21 + fit.width, y + 10, 17);

    // The gauge keeps its status only as the icon it shows: BTLV_GAUGE_STATUS_*.
    static const char *const status[] = { NULL, "PAR", "FRZ", "SLP", "PSN", "BRN" };
    u32 color, icon;
    const char *condition = BtlvGauge_GetStatus(BtlvEffect_GetGauge(), (int)pos, &color, &icon) &&
                                    icon < SDL_arraysize(status)
                                ? status[icon]
                                : NULL;
    PcUi_LineLabel(state->font, condition ? condition : "HP", x + 18, y + 31, x + 60,
                   condition ? PC_UI_WARNING : 0xbce95b, PC_UI_TEXT_LABEL);
    float barRight = right;
    if (player) {
        SDL_snprintf(text, sizeof(text), "%d/%d", gauge.hp, gauge.maxHp);
        float labelX = right - PcUi_RoleLabelWidth(state->font, text, PC_UI_TEXT_LABEL);
        PcUi_LineLabel(state->font, text, labelX, y + 31, right + 1, PC_UI_WHITE, PC_UI_TEXT_LABEL);
        // Keep the track still when the current HP loses a digit.
        const char *sample = gauge.maxHp >= 100 ? "888/888" : "88/88";
        barRight = right - PcUi_RoleLabelWidth(state->font, sample, PC_UI_TEXT_LABEL) - 12;
    }
    float barWidth = barRight - x - 64;
    float fill = gauge.maxHp ? SDL_clamp((float)gauge.hp / gauge.maxHp, 0, 1) : 0;
    PcUi_Solid(x + 61, y + 37, barWidth + 6, 13, 0x060809, 1);
    PcUi_Solid(x + 64, y + 40, barWidth, 7, 0x384147, 1);
    HealthBar(x + 64, y + 40, barWidth, 7, fill);
    if (showExp) {
        float exp = gauge.expMax ? SDL_clamp((float)gauge.exp / gauge.expMax, 0, 1) : 0;
        PcUi_LineLabel(state->font, "EXP", x + 18, y + 53, x + 60, 0x79d8ff, PC_UI_TEXT_CAPTION);
        PcUi_Solid(x + 64, y + 61, width - 82, 4, 0x39434a, 1);
        PcUi_Solid(x + 64, y + 61, (width - 82) * exp, 4, 0x61cbff, 1);
    }
}

static void DrawGauges(const BtlvNativeState *state, float panelTop, bool triple) {
    if (!BtlvEffect_GetWork())
        return;
    u32 positions[2][4], counts[2] = { 0, 0 };
    BtlvGaugeNativeState gauge;
    for (u32 pos = 0; pos < 8; pos++) {
        if (counts[pos & 1] < 4 && BtlvGauge_GetNativeState(BtlvEffect_GetGauge(), pos, &gauge) &&
            BtlvCore_GetMonAtViewPos(state->core, pos))
            positions[pos & 1][counts[pos & 1]++] = pos;
    }
    for (u32 side = 0; side < 2; side++)
        for (u32 i = 0; i < counts[side]; i++)
            // The opponent's positions run right to left as the player sees them.
            DrawGauge(state, positions[side][i], side ? counts[side] - 1 - i : i, counts[side], panelTop, triple);
}

// The target screen: the opponent's panels above the player's, laid out as the Pokémon stand, and Back.
static void DrawTargets(const BtlvNativeState *state, const BtlvInputNativeState *input) {
    bool triple = input->rule == BTL_STYLE_TRIPLE;
    u32 columns = triple ? 3 : 2;
    // Each panel's row and column, by the game's panel number
    static const u8 cells[2][6][2] = { { { 1, 0 }, { 0, 1 }, { 1, 1 }, { 0, 0 } },
                                       { { 1, 0 }, { 0, 2 }, { 1, 1 }, { 0, 1 }, { 1, 2 }, { 0, 0 } } };
    float width = (652 - (columns - 1) * 4.0f) / columns;
    for (u32 i = 0; i < columns * 2; i++) {
        const BtlvInputTargetEntry *target = &input->targets[i];
        PcUiRect rect = { 616 + cells[triple][i][1] * (width + 4), 546 + cells[triple][i][0] * 62, width, 58 };
        bool aimed = StopCovers(input, targetCursor, (int)i) && input->enabled[i];
        PcUi_SkinControl(PC_BATTLE_MOVE, rect, aimed ? 1 : input->enabled[i] ? 0 : 2,
                         (PcUiAction){ input->enabled[i] ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, (int)i });
        if (!target->hp || !target->pkm) {
            PcUi_RoleCenteredLabel(state->font, "—", rect.x + 12, rect.y + 12, rect.x + rect.width - 12, rect.y + 52,
                                   PC_UI_INK_MUTED, PC_UI_TEXT_CARD_TITLE);
            continue;
        }
        u16 name[32];
        PokeParty_GetParam(target->pkm, PKM_PARAM_NICKNAME_RAW, name);
        PcUi_RoleText(state->font, name, rect.x + 16, rect.y + 2, rect.x + rect.width - 12, rect.y + 34,
                      input->enabled[i] ? PC_UI_WHITE : PC_UI_MUTED, PC_UI_TEXT_VALUE);
        float fill = target->maxHp > 0 ? SDL_clamp((float)target->hp / target->maxHp, 0, 1) : 0;
        PcUi_Solid(rect.x + 16, rect.y + 38, rect.width - 40, 9, 0x3c4050, 1);
        HealthBar(rect.x + 16, rect.y + 38, rect.width - 40, 9, fill);
    }
    bool back = input->stopCount && targetCursor == input->stopCount - 1;
    PcUi_SkinControl(PC_BATTLE_ACTION, (PcUiRect){ 12, 606, 168, 60 }, back ? 1 : 4,
                     (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_B });
    PcUi_RoleCenteredLabel(state->font, "Back", 24,
                           636 - PC_UI_FONT_CELL / 2 * PcUi_Style(PC_UI_TEXT_CARD_TITLE)->scale, 168, 664,
                           PC_UI_DEFAULT_COLOR, PC_UI_TEXT_CARD_TITLE);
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
    PcMenuSkin_Add(PC_BATTLE_ACTION, 918, 424, 350, 36, 0);
    PcUi_LineLabel(font, (unsigned)category < SDL_arraysize(classes) ? classes[category] : "", 932, 431, 1040,
                   PC_UI_CYAN, PC_UI_TEXT_LABEL);
    PcUi_LineLabel(font, pwr, 1052, 431, 1148, PC_UI_WHITE, PC_UI_TEXT_LABEL);
    PcUi_LineLabel(font, acc, 1160, 431, 1258, PC_UI_WHITE, PC_UI_TEXT_LABEL);
}

static void DrawSingleGrid(const BtlvNativeState *state, const BtlvInputNativeState *input) {
    static const char *const labels[] = { "FIGHT", "BAG", "POKÉMON", "RUN" };
    static const u32 colors[] = { 0xff526c, 0xffc948, 0x93e255, 0x58c6ff };
    Font *font = state->font;
    for (int i = 0; i < 4; i++) {
        PcUiRect rect = ChoiceRect(state, input, i);
        float x = rect.x, y = rect.y;
        PcUiAction action = { PC_UI_ACTION_MENU, i };
        bool selected = cursor == i;
        if (input->screen == 1) {
            PcUi_SkinControl(PC_BATTLE_COMMAND, rect, i * 2 + selected, action);
            PcUi_RoleCenteredLabel(font, labels[i], x + 12, y + 15, x + 166, y + 54,
                                   selected ? PC_UI_WHITE : colors[i], PC_UI_TEXT_VALUE);
            continue;
        }
        if (!ChoiceExists(state, input, i)) {
            PcMenuSkin_Add(PC_BATTLE_MOVE, x, y, rect.width, rect.height, 2);
            continue;
        }
        u8 pp, maxPP;
        u16 move = BattleMon_GetMoveInfo(state->mon, i, &pp, &maxPP);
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
            MoveInfo(font, move);
    }
    float right = 230;
    if (input->screen == 2)
        right = PcUiFrame_KeyHint(font, "Esc", "Back", right, 701, 42, PAD_BUTTON_B) - PC_UI_KEY_GROUP_GAP;
    PcUiFrame_KeyHint(font, "Enter", input->screen == 1 ? "Select" : "Use", input->screen == 1 ? 138 : right, 701,
                      54, PAD_BUTTON_A);
}

bool PcBattleUi_Draw(void) {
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
    if (SingleGrid(&input)) {
        PcMenuSkin_Add(PC_BATTLE_NOTICE, 0, 570, 1280, 150, 0);
        DrawGauges(&state, 678, false);
        Message(&state, false, false);
        DrawSingleGrid(&state, &input);
        return true;
    }
    if (choosing || targeting)
        PcMenuSkin_Add(PC_BATTLE_PANEL, 0, 538, 1280, 182, 0);
    else
        PcMenuSkin_Add(PC_BATTLE_NOTICE, 0, 570, 1280, 150, state.statsMode || input.screen == 4);
    bool besideMessage = input.rule == BTL_STYLE_SINGLE && !state.statsMode && input.screen != 4;
    DrawGauges(&state, choosing || targeting ? 538 : besideMessage ? 678 : 570, input.rule == BTL_STYLE_TRIPLE);
    Message(&state, choosing || targeting, input.screen == 4);
    if (targeting) {
        DrawTargets(&state, &input);
        Footer(state.font, true);
        return true;
    }
    if (!choosing) {
        if (input.screen == 4) {
            for (u32 i = 0; i < 2; i++) {
                PcUi_SkinControl(PC_BATTLE_ACTION, (PcUiRect){ 848, 582 + i * 46, 400, 42 }, input.cursor == i ? 1 : 4,
                                 (PcUiAction){ PC_UI_ACTION_ROW, (int)i });
                PcUi_RoleCenteredText(state.font, input.choices[i], 870, 588 + i * 46, 1226, 622 + i * 46,
                                      input.cursor == i ? PC_UI_INK : PC_UI_WHITE, PC_UI_TEXT_VALUE);
            }
            Footer(state.font, true);
            return true;
        }
        PcUi_Control((PcUiShape){ .rect = { 12, 580, state.statsMode ? 1256 : 901, 92 },
                                  .topLeft = 12,
                                  .bottomRight = 12 },
                     (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
        if (state.statsMode) {
            const char *names[] = { "HP", "Attack", "Defense", "Sp. Atk", "Sp. Def", "Speed" };
            const u16 values[] = { state.stats.hp,       state.stats.attack,    state.stats.defense,
                                   state.stats.spAttack, state.stats.spDefense, state.stats.speed };
            for (u32 i = 0; i < SDL_arraysize(values); i++) {
                float x = 656 + (i / 3) * 280, y = 582 + (i % 3) * 31;
                char value[16];
                SDL_snprintf(value, sizeof(value), "%s%u", state.statsMode == 1 ? "+" : "", values[i]);
                PcUi_StatRow(state.font, names[i], value, (PcUiRect){ x, y, 264, 30 }, false);
            }
        }
        Footer(state.font, false);
        return true;
    }
    static const unsigned faces[] = { 5, 2, 3, 4, 4, 4 };
    static const char *const actions[] = { "Bag", "Pokémon", "Run", "Shift", "Q: Rotate left", "W: Rotate right" };
    for (int choice = CHOICE_BAG; choice < CHOICE_COUNT; choice++) {
        if (!ChoiceExists(&state, &input, choice))
            continue;
        PcUiRect rect = ChoiceRect(&state, &input, choice);
        const char *label = actions[choice - CHOICE_BAG];
        char rotate[32];
        if (choice >= CHOICE_ROTATE_LEFT && PcSettings_UsingController()) {
            // The rotations are on the shoulder buttons, by whatever the pad calls them
            const char *mark = PcSettings_ControllerMark(choice == CHOICE_ROTATE_LEFT ? PAD_BUTTON_L : PAD_BUTTON_R);
            SDL_snprintf(rotate, sizeof(rotate), "%s%s", mark ? mark : "", label + 1);
            label = rotate;
        }
        bool icon = choice <= CHOICE_RUN;
        unsigned face = faces[choice - CHOICE_BAG];
        PcUi_SkinControl(PC_BATTLE_ACTION, rect, cursor == choice ? 1 : face,
                         (PcUiAction){ PC_UI_ACTION_MENU, choice });
        PcUiTextFit fit = PcUi_FitLabel(state.font, label, PC_UI_TEXT_CARD_TITLE, rect.width - (icon ? 88 : 32));
        float left = rect.x + (rect.width - (icon ? 56 : 0) - fit.width) * 0.5f;
        float middle = rect.y + rect.height / 2;
        if (icon) {
            PcMenuSkin_Add(PC_BATTLE_ICON, left, middle - 21, 42, 42, 17 + choice - CHOICE_BAG);
            left += 56;
        }
        PcUi_RoleLabel(state.font, label, left, middle - PC_UI_FONT_CELL / 2 * fit.scale, left + fit.width,
                       rect.y + rect.height - 2, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_CARD_TITLE);
    }
    BattleMon *chooser = Chooser(&state, &input);
    for (u32 i = 0; i < 4; i++) {
        PcUiRect rect = ChoiceRect(&state, &input, (int)i);
        float x = rect.x, y = rect.y;
        bool selected = cursor == (int)i;
        u8 pp = 0, maxPP = 0;
        u16 move = chooser && i < GetBattleMonMoveCount(chooser) ? BattleMon_GetMoveInfo(chooser, i, &pp, &maxPP) : 0;
        PcUi_SkinControl(
            PC_BATTLE_MOVE, rect, selected ? 1 : move && pp ? 0 : 2,
            (PcUiAction){ ChoiceExists(&state, &input, (int)i) ? PC_UI_ACTION_MENU : PC_UI_ACTION_NONE, (int)i });
        if (!move) {
            PcUi_RoleCenteredLabel(state.font, "—", x + 20, y + 12, x + 304, y + 52, PC_UI_INK_MUTED,
                                   PC_UI_TEXT_CARD_TITLE);
            continue;
        }
        u16 name[128];
        GFL_MsgDataLoadRawStr(moveNames, move, name, SDL_arraysize(name));
        PcUi_RoleText(state.font, name, x + 62, y + 2, x + 308, y + 34, pp ? PC_UI_WHITE : PC_UI_MUTED,
                      PC_UI_TEXT_VALUE);
        u32 type = PML_MoveGetParam(move, MOVE_PARAM_TYPE);
        static const u32 accents[] = {
            0xbab9ac, 0xd8765c, 0xb1c7ed, 0xbc87ce, 0xe5bc78, 0xc7b17b, 0xa9cb53, 0x9a85b7, 0xb6cbd1,
            0xff8752, 0x62baff, 0x82d45f, 0xffdf58, 0xf889af, 0x86e0ed, 0x9381e8, 0x978775
        };
        if (type < SDL_arraysize(accents))
            PcUi_Solid(x + 5, y + 12, 4, 40, pp ? accents[type] : PC_UI_DISABLED, 1);
        PcMenuSkin_Add(PC_BATTLE_ICON, x + 16, y + 10, 38, 38, type);
        PcUi_TypeBadge(type, i, 6, x + 62, y + 33, 76, 20);
        char text[48];
        SDL_snprintf(text, sizeof(text), "PP %u/%u", pp, maxPP);
        PcUi_LineLabel(state.font, text, x + 156, y + 30, x + 310, pp ? PC_UI_WHITE : PC_UI_DANGER, PC_UI_TEXT_BODY);
        if (selected)
            PcMenuSkin_Add(PC_BATTLE_CURSOR, x - 15, y + 11, 26, 36, 0);
    }
    Footer(state.font, true);
    return true;
}
