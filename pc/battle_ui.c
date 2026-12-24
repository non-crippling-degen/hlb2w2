#include "battle_ui.h"
#include "battle/battle_proc.h"
#include "battle/btl_main.h"
#include "battle/btl_pokeparam.h"
#include "battle/btlv.h"
#include "battle/btlv_effect.h"
#include "battle/btlv_gauge.h"
#include "battle/btlv_input.h"
#include "battle_menu.h"
#include "constants/arc.h"
#include "constants/battle.h"
#include "constants/pokemon.h"
#include "constants/text_banks.h"
#include "gfl/key.h"
#include "gfl/msg.h"
#include "gfl/proc.h"
#include "gx_backend.h"
#include "pml/poke_party.h"
#include "pml/move.h"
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

static bool ChoiceExists(const BtlvNativeState *state, const BtlvInputNativeState *input, int choice) {
    BattleMon *mon = Chooser(state, input);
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
    if (choice < CHOICE_BAG)
        return (PcUiRect){ 616 + (choice & 1) * 328, 532 + (choice >> 1) * 62, 324, 58 };
    if (choice >= CHOICE_ROTATE_LEFT)
        return (PcUiRect){ 12 + (choice - CHOICE_ROTATE_LEFT) * 298, 668, 290, 44 }; // in the footer, left of its hints
    if (ChoiceExists(state, input, CHOICE_SHIFT)) {
        static const PcUiRect rects[] = {
            { 12, 592, 130, 60 }, { 146, 592, 184, 60 }, { 334, 592, 130, 60 }, { 468, 592, 132, 60 }
        };
        return rects[choice - CHOICE_BAG];
    }
    static const PcUiRect rects[] = { { 12, 592, 168, 60 }, { 188, 592, 220, 60 }, { 416, 592, 184, 60 } };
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

static void Submit(const BtlvNativeState *state, const BtlvInputNativeState *input) {
    if (pendingChoice < 0 || !input->ready || !Commands(input->screen))
        return;
    bool moves = input->screen != 1;
    if (pendingChoice < CHOICE_BAG || pendingChoice >= CHOICE_SHIFT) {
        // A move, a shift and a rotation are all buttons of the move screen, which Fight opens.
        if (!moves) {
            if (!BtlvInput_PressNativeButton(state->input, 1, 0))
                pendingChoice = -1;
            return;
        }
        BtlvInput_PressNativeButton(state->input, input->screen,
                                    pendingChoice < CHOICE_BAG      ? (u32)pendingChoice
                                    : pendingChoice == CHOICE_SHIFT ? 5
                                                                    : (u32)(5 + pendingChoice - CHOICE_ROTATE_LEFT));
        pendingChoice = -1;
    } else if (moves) {
        if (BtlvInput_PressNativeButton(state->input, input->screen, 4))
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
    if (input.screen != previousScreen && (input.screen == 1 || !Commands(input.screen))) {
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
            cursor = CHOICE_BAG;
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
                BtlvInput_PressNativeButton(state.input, input.screen, 4);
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

bool PcBattleUi_Multi(void) {
    BtlvNativeState state;
    BtlvInputNativeState input;
    return Current(&state) && BtlvInput_GetNativeState(state.input, &input) && input.rule != BTL_STYLE_SINGLE;
}

static void Footer(Font *font, bool choosing) {
    float right = 1252;
    if (!choosing) {
        PcUiFrame_KeyHint(font, "Enter", "Continue", right, PC_UI_FOOTER_KEY_CENTER, 54, PAD_BUTTON_A);
        return;
    }
    right =
        PcUiFrame_KeyHint(font, "Esc", "Back", right, PC_UI_FOOTER_KEY_CENTER, 42, PAD_BUTTON_B) - PC_UI_KEY_GROUP_GAP;
    right = PcUiFrame_KeyHint(font, "Enter", "Confirm", right, PC_UI_FOOTER_KEY_CENTER, 54, PAD_BUTTON_A) -
            PC_UI_KEY_GROUP_GAP;
    PcUiFrame_DirectionHint(font, "Select", right, PC_UI_FOOTER_KEY_CENTER);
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
        PcUi_RoleCenteredText(state->font, text, 30, 558 - PC_UI_FONT_CELL / 2 * fit.scale, 582, 584,
                              PC_UI_DEFAULT_COLOR, PC_UI_TEXT_VALUE);
    } else {
        PcUi_RoleParagraph(state->font, text, 36, 566,
                           state->statsMode ? 620
                           : decision       ? 820
                                            : 1244,
                           650, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_VALUE);
    }
}

// With more than one Pokémon a side, each gets a small box in a row: the opponent's along the top, the player's just
// above the bottom panel, which starts at panelTop.
static void DrawCompactGauge(const BtlvNativeState *state, const BtlvGaugeNativeState *gauge, BattleMon *mon,
                             bool player, u32 slot, float panelTop) {
    const float width = 320, height = 64, scaleX = width / 486, scaleY = height / 76;
    float x = 12 + slot * (width + 4), y = player ? panelTop - height - 4 : 12;
    PcMenuSkin_Add(PC_BATTLE_ENEMY_HP, x, y, width, height, 0);
    u16 name[32];
    PokeParty_GetParam(BattleMon_GetViewSrcData(mon), PKM_PARAM_NICKNAME_RAW, name);
    PcUiTextFit nameFit = PcUi_FitText(state->font, name, PC_UI_TEXT_BODY, 170);
    PcUi_RoleText(state->font, name, x + 12, y + 4, x + 184, y + 34, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    if (gauge->sex < 2)
        PcUi_BattleGender(gauge->sex, x + 12 + nameFit.width + 5, y + 9, 16);
    char text[64];
    SDL_snprintf(text, sizeof(text), "Lv.%u", gauge->level);
    float levelWidth = PcUi_RoleLabelWidth(state->font, text, PC_UI_TEXT_LABEL);
    PcUi_LineLabel(state->font, text, x + width - 14 - levelWidth, y + 7, x + width - 10, PC_UI_WARNING,
                   PC_UI_TEXT_LABEL);
    float barX = x + 198 * scaleX, barY = y + 46 * scaleY;
    float fill = gauge->maxHp ? SDL_clamp((float)gauge->hp / gauge->maxHp, 0, 1) : 0;
    u32 color = fill > .5f ? 0x40d52b : fill > .2f ? 0xf3c840 : 0xef4f45;
    PcUi_Solid(barX, barY, 207 * scaleX * fill, 13 * scaleY, color, 1);
    if (player)
        SDL_snprintf(text, sizeof(text), "%d/%d", gauge->hp, gauge->maxHp);
    else
        SDL_strlcpy(text, "HP", sizeof(text));
    float labelWidth = PcUi_RoleLabelWidth(state->font, text, PC_UI_TEXT_LABEL);
    PcUi_LineLabel(state->font, text, barX - 10 - labelWidth,
                   barY + 13 * scaleY / 2 - PC_UI_FONT_CELL / 2 * PcUi_Style(PC_UI_TEXT_LABEL)->scale, barX - 6,
                   PC_UI_DEFAULT_COLOR, PC_UI_TEXT_LABEL);
}

static void DrawGauge(const BtlvNativeState *state, u32 pos, u32 slot, u32 count, float panelTop) {
    BtlvGaugeNativeState gauge;
    if (!BtlvGauge_GetNativeState(BtlvEffect_GetGauge(), pos, &gauge))
        return;
    BattleMon *mon = BtlvCore_GetMonAtViewPos(state->core, pos);
    if (!mon)
        return;
    bool player = !(pos & 1);
    if (count > 1) {
        DrawCompactGauge(state, &gauge, mon, player, slot, panelTop);
        return;
    }
    float x = player ? 798 : 12, y = player ? 400 : 16;
    PcMenuSkin_Add(player ? PC_BATTLE_PLAYER_HP : PC_BATTLE_ENEMY_HP, x, y, player ? 470 : 486, player ? 115 : 76, 0);
    u16 name[32];
    PokeParty_GetParam(BattleMon_GetViewSrcData(mon), PKM_PARAM_NICKNAME_RAW, name);
    float nameRight = x + 18 + (gauge.sex < 2 ? 273 : 305);
    PcUiTextFit nameFit = PcUi_FitText(state->font, name, PC_UI_TEXT_CARD_TITLE, nameRight - x - 18);
    PcUi_RoleText(state->font, name, x + 18, y + 34 - PC_UI_FONT_BASELINE * nameFit.scale, nameRight, y + 40,
                  PC_UI_DEFAULT_COLOR, PC_UI_TEXT_CARD_TITLE);
    if (gauge.sex < 2) {
        float signX = x + 18 + nameFit.width + 6;
        PcUi_BattleGender(gauge.sex, signX, y + 13, 20);
    }
    PcUi_LineLabel(state->font, "Lv.", x + 334, y + 34 - PC_UI_FONT_BASELINE * PcUi_Style(PC_UI_TEXT_LABEL)->scale,
                   x + 369, PC_UI_WARNING, PC_UI_TEXT_LABEL);
    char text[64];
    SDL_snprintf(text, sizeof(text), "%u", gauge.level);
    PcUi_LineLabel(state->font, text, x + 374, y + 34 - PC_UI_FONT_BASELINE * PcUi_Style(PC_UI_TEXT_CARD_TITLE)->scale,
                   x + 431, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_CARD_TITLE);
    float barX = x + (player ? 206 : 198), barY = y + (player ? 45 : 46);
    float fill = gauge.maxHp ? SDL_clamp((float)gauge.hp / gauge.maxHp, 0, 1) : 0;
    u32 color = fill > .5f ? 0x40d52b : fill > .2f ? 0xf3c840 : 0xef4f45;
    PcUi_Solid(barX, barY, (player ? 195 : 207) * fill, player ? 14 : 13, color, 1);
    float hpWidth = PcUi_RoleLabelWidth(state->font, "HP", PC_UI_TEXT_BODY);
    PcUi_LineLabel(state->font, "HP", barX - 12 - hpWidth,
                   barY + (player ? 7 : 6.5f) - PC_UI_FONT_CELL / 2 * PcUi_Style(PC_UI_TEXT_BODY)->scale, barX - 10,
                   PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    if (player) {
        SDL_snprintf(text, sizeof(text), "%d / %d", gauge.hp, gauge.maxHp);
        float width = PcUi_RoleLabelWidth(state->font, text, PC_UI_TEXT_VALUE);
        PcUi_LineLabel(state->font, text, x + 403 - width, y + 62, x + 405, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_VALUE);
        float expWidth = PcUi_RoleLabelWidth(state->font, "EXP", PC_UI_TEXT_LABEL);
        PcUi_LineLabel(state->font, "EXP", x + 111 - expWidth,
                       y + 100.5f - PC_UI_FONT_CELL / 2 * PcUi_Style(PC_UI_TEXT_LABEL)->scale, x + 113, 0x31b4e7,
                       PC_UI_TEXT_LABEL);
        float exp = gauge.expMax ? SDL_clamp((float)gauge.exp / gauge.expMax, 0, 1) : 0;
        PcUi_Solid(x + 123, y + 97, 280 * exp, 7, 0x29b8e8, 1);
    }
}

static void DrawGauges(const BtlvNativeState *state, float panelTop) {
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
            DrawGauge(state, positions[side][i], side ? counts[side] - 1 - i : i, counts[side], panelTop);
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
        PcUiRect rect = { 616 + cells[triple][i][1] * (width + 4), 532 + cells[triple][i][0] * 62, width, 58 };
        bool aimed = StopCovers(input, targetCursor, (int)i) && input->enabled[i];
        PcUi_SkinControl(PC_BATTLE_MOVE, rect, aimed,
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
        PcUi_Solid(rect.x + 16, rect.y + 38, (rect.width - 40) * fill, 9,
                   fill > .5f   ? 0x40d52b
                   : fill > .2f ? 0xf3c840
                                : 0xef4f45,
                   1);
    }
    bool back = input->stopCount && targetCursor == input->stopCount - 1;
    PcUi_SkinControl(PC_BATTLE_ACTION, (PcUiRect){ 12, 592, 168, 60 }, back,
                     (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_B });
    PcUi_RoleCenteredLabel(state->font, "Back", 24,
                           622 - PC_UI_FONT_CELL / 2 * PcUi_Style(PC_UI_TEXT_CARD_TITLE)->scale, 168, 650,
                           PC_UI_DEFAULT_COLOR, PC_UI_TEXT_CARD_TITLE);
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
    if (choosing || targeting)
        PcMenuSkin_Add(PC_BATTLE_PANEL, 0, 524, 1280, 196, 0);
    else
        PcMenuSkin_Add(PC_BATTLE_NOTICE, 0, 548, 1280, 172, 0);
    DrawGauges(&state, choosing || targeting ? 524 : 548);
    Message(&state, choosing || targeting, input.screen == 4);
    if (targeting) {
        DrawTargets(&state, &input);
        Footer(state.font, true);
        return true;
    }
    if (!choosing) {
        if (input.screen == 4) {
            for (u32 i = 0; i < 2; i++) {
                PcUi_SkinControl(PC_MENU_BUTTON, (PcUiRect){ 848, 560 + i * 46, 400, 42 }, input.cursor == i,
                                 (PcUiAction){ PC_UI_ACTION_ROW, (int)i });
                PcUi_RoleCenteredText(state.font, input.choices[i], 870, 566 + i * 46, 1226, 600 + i * 46,
                                      input.cursor == i ? PC_UI_INK : PC_UI_WHITE, PC_UI_TEXT_VALUE);
            }
            Footer(state.font, true);
            return true;
        }
        PcUi_Control((PcUiShape){ .rect = { 0, 548, 1280, 112 } }, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_A });
        if (state.statsMode) {
            const char *names[] = { "HP", "Attack", "Defense", "Sp. Atk", "Sp. Def", "Speed" };
            const u16 values[] = { state.stats.hp,       state.stats.attack,    state.stats.defense,
                                   state.stats.spAttack, state.stats.spDefense, state.stats.speed };
            for (u32 i = 0; i < SDL_arraysize(values); i++) {
                float x = 656 + (i / 3) * 280, y = 560 + (i % 3) * 31;
                char value[16];
                SDL_snprintf(value, sizeof(value), "%s%u", state.statsMode == 1 ? "+" : "", values[i]);
                PcUi_StatRow(state.font, names[i], value, (PcUiRect){ x, y, 264, 30 }, false);
            }
        }
        Footer(state.font, false);
        return true;
    }
    static const char *const actions[] = { "Bag", "Pokémon", "Run", "Shift", "Q: Rotate left", "W: Rotate right" };
    for (int choice = CHOICE_BAG; choice < CHOICE_COUNT; choice++) {
        if (!ChoiceExists(&state, &input, choice))
            continue;
        PcUiRect rect = ChoiceRect(&state, &input, choice);
        const char *label = actions[choice - CHOICE_BAG];
        bool icon = choice <= CHOICE_RUN;
        PcUi_SkinControl(PC_BATTLE_ACTION, rect, cursor == choice, (PcUiAction){ PC_UI_ACTION_MENU, choice });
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
        PcUi_SkinControl(
            PC_BATTLE_MOVE, rect, selected,
            (PcUiAction){ ChoiceExists(&state, &input, (int)i) ? PC_UI_ACTION_MENU : PC_UI_ACTION_NONE, (int)i });
        u8 pp = 0, maxPP = 0;
        u16 move = chooser && i < GetBattleMonMoveCount(chooser) ? BattleMon_GetMoveInfo(chooser, i, &pp, &maxPP) : 0;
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
        PcMenuSkin_Add(PC_BATTLE_ICON, x + 12, y + 8, 42, 42, type);
        PcUi_TypeBadge(type, i, 2, x + 62, y + 33, 76, 20);
        char text[48];
        SDL_snprintf(text, sizeof(text), "PP %u/%u", pp, maxPP);
        PcUi_LineLabel(state.font, text, x + 156, y + 30, x + 310, pp ? PC_UI_WHITE : PC_UI_DANGER, PC_UI_TEXT_BODY);
        if (selected)
            PcMenuSkin_Add(PC_BATTLE_CURSOR, x - 22, y + 7, 32, 44, 0);
    }
    Footer(state.font, true);
    return true;
}
