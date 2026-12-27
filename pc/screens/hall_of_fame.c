// The Hall of Fame on the PC: a team standing in a ring in its hall at the left, as on the console's lower screen, and at
// the right its Pokémon's names, or everything recorded of the one that has come to the front
#include "app/hall_of_fame_pc_seq.h"
#include "boot.h"
#include "constants/arc.h"
#include "constants/species.h"
#include "constants/text_banks.h"
#include "text/system/btl_pokeparam_3.h"
#include "dex_media.h"
#include "gfl/key.h"
#include "gx_backend.h"
#include "menu_apps.h"
#include "pml/move.h"
#include "pml/poke_party.h"
#include "pml/species_names.h"
#include "screens.h"
#include "ui_assets.h"
#include "ui_frame.h"
#include "ui_motion.h"

enum {
    GAP = PC_UI_SPACE_SM,
    // The hall: a bar with the entry's number and date over it, and one with the pages under it
    BAR = 48,
    // The ring the team stands in, and how much of a Pokémon can be clicked
    RING_RADIUS_X = 200, RING_RADIUS_Y = 95, RING_BOTTOM = 40,
    REACH_X = 75, REACH_Y = 92
};
static PcUiInput input;
static MsgData *moveNames;
// The name in hand in the team's list: the port's own, the game has no cursor there
static int row;
static unsigned held;
static u32 lastView;
// The page on the screen: the game has gone on to the next one some ticks before it has its team standing
static int page;
static Uint64 turned;

static const void *Owner(void) {
    u32 view;
    return HallOfFamePCSeq_GetNativeWork(&view);
}
static void Reset(void) {
    input = (PcUiInput){ 0 };
    if (moveNames)
        GFL_MsgDataFree(moveNames);
    moveNames = NULL;
    PcDexMedia_Free();
    row = 0;
    held = 0;
    lastView = HALL_OF_FAME_PC_NATIVE_TEAM;
    page = -1;
    turned = 0;
}
static bool Chosen(u32 view) {
    return view == HALL_OF_FAME_PC_NATIVE_POKE || view == HALL_OF_FAME_PC_NATIVE_POKE_BUSY;
}
// The screen's work, or NULL; keeps the name in hand with the Pokémon the game has at the front
static const HallOfFamePCWork *Sync(u32 *view) {
    const HallOfFamePCWork *work = HallOfFamePCSeq_GetNativeWork(view);
    if (!work)
        return NULL;
    PcUiInput_Sync(&input, work, *view);
    if (Chosen(*view) != Chosen(lastView))
        turned = SDL_GetTicks();
    if (*view != HALL_OF_FAME_PC_NATIVE_TEAM_BUSY || page < 0) {
        if (Chosen(*view) || Chosen(lastView) || work->page != page)
            row = work->pokePos;
        page = work->page;
    }
    lastView = *view;
    return work;
}

// What moves, by piece
enum { MOTION_STAGE = 0x100, MOTION_SPOT_X = 0x200, MOTION_SPOT_Y = 0x300, MOTION_NAME = 0x400, MOTION_ABOUT = 0x500, MOTION_MOVE = 0x600 };

// How far in a piece is that comes up after those before it
static float Shown(unsigned part, unsigned order) {
    return PcUi_Shown(&input, part, order * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
}
static void Rise(PcUiMotion from, unsigned part, unsigned order) {
    const float shown = Shown(part, order);
    PcUi_MotionEnd(from, (1 - shown) * PC_UI_MOTION_TRAVEL, 0, shown);
}

static void Ellipse(float x, float y, float radiusX, float radiusY, float depth, u32 color, float alpha) {
    const float step = 2;
    for (float at = -radiusY; at < radiusY; at += step) {
        const float level = (at + step / 2) / radiusY, half = radiusX * SDL_sqrtf(SDL_max(0, 1 - level * level));
        PcUi_Fill(x - half, y + at, 2 * half, step, depth, color, alpha);
    }
}
// The gold line along the hall's top or foot, which steps out in the middle
static void Trim(PcUiRect wall, float y, float out) {
    const float side = wall.width * 0.27f, slope = 16;
    PcUi_Fill(wall.x, y, side, 3, -0.371f, PC_UI_HALL_GOLD, 1);
    PcUi_Fill(wall.x + wall.width - side, y, side, 3, -0.371f, PC_UI_HALL_GOLD, 1);
    for (float i = 0; i < slope; i += 2) {
        PcUi_Fill(wall.x + side + i, y + out * (i + 2) / slope, 3, 3, -0.371f, PC_UI_HALL_GOLD, 1);
        PcUi_Fill(wall.x + wall.width - side - i - 3, y + out * (i + 2) / slope, 3, 3, -0.371f, PC_UI_HALL_GOLD, 1);
    }
    PcUi_Fill(wall.x + side + slope, y + out, wall.width - 2 * (side + slope), 3, -0.371f, PC_UI_HALL_GOLD, 1);
}
static void PageArrow(PcUiRect rect, bool right, bool enabled) {
    PcUi_SkinControl(PC_MENU_BUTTON, rect, false, (PcUiAction){ enabled ? PC_UI_ACTION_KEY : PC_UI_ACTION_NONE, right ? PAD_KEY_RIGHT : PAD_KEY_LEFT });
    const float middle = rect.x + rect.width / 2, top = rect.y + rect.height / 2 - 9;
    for (u32 mark = 0; mark < 2; mark++)
        for (u32 i = 0; i < 9; i++) {
            const float x = middle - 10 + mark * 10.0f + (right ? i : 8 - i);
            PcUi_Fill(x, top + i, 4, 1, -0.46f, enabled ? PC_UI_WHITE : PC_UI_DISABLED, 1);
            PcUi_Fill(x, top + 17 - i, 4, 1, -0.46f, enabled ? PC_UI_WHITE : PC_UI_DISABLED, 1);
        }
}

static void DrawHall(const HallOfFamePCWork *work, u32 view, PcUiRect area) {
    const HallOfFamePCTeam *team = &work->teams[page];
    const float text = PcUi_Style(PC_UI_TEXT_VALUE)->scale, title = PcUi_RoleLineTop(work->font, PC_UI_TEXT_VALUE, text, area.y + BAR / 2.0f);
    const float left = area.x + PC_UI_SPACE_LG, right = area.x + area.width - PC_UI_SPACE_LG;
    const PcUiRect wall = { area.x + 2, area.y + BAR, area.width - 4, area.height - BAR - (work->pageMax > 1 ? BAR : 8) };
    char label[32];
    PcUiFrame_SubPanel(area);
    if (work->param->mode == HALL_OF_FAME_PC_MODE_FIRST_CLEAR)
        PcMenu_Name(work->font, work->msgData, BtlPokeparam3_Text_CompletedFirstAdventure, left, title, right - 140, PC_UI_WHITE, PC_UI_TEXT_VALUE);
    else if (team->count) {
        const char *hall = "HALL OF FAME No.";
        PcUi_LineLabel(work->font, hall, left, title, right - 220, PC_UI_WHITE, PC_UI_TEXT_VALUE);
        SDL_snprintf(label, sizeof(label), "%u", team->number);
        PcUi_LineLabel(work->font, label, left + PcUi_RoleLabelWidth(work->font, hall, PC_UI_TEXT_VALUE) + PC_UI_SPACE_MD, title, right - 140,
                       PcUi_Category()->second, PC_UI_TEXT_VALUE);
    }
    if (team->count) {
        SDL_snprintf(label, sizeof(label), "%02u/%02u/20%02u", team->date.month, team->date.day, team->date.year);
        PcUi_RightLabel(work->font, label, right - 130, title, right, title + 16 * text + 1, PcUi_Category()->second, PC_UI_TEXT_VALUE);
    }

    const float eased = PcUi_Ease(turned, PC_UI_MOTION_SCREEN), dark = Chosen(view) ? eased : 1 - eased;
    const float middle = wall.x + wall.width / 2, foot = wall.y + wall.height - RING_BOTTOM, ring = foot - RING_RADIUS_Y;
    PcUi_Fill(wall.x, wall.y, wall.width, wall.height, -0.370f, PC_UI_HALL_WALL, 1);
    for (u32 i = 0; i < 6; i++)
        PcUi_Fill(wall.x, wall.y, wall.width, (i + 1) * 14.0f, -0.3705f, PC_UI_PURE_BLACK, 0.06f);
    Trim(wall, wall.y + 22, -12);
    Trim(wall, wall.y + 30, -12);
    Trim(wall, wall.y + wall.height - 25, 12);
    Trim(wall, wall.y + wall.height - 33, 12);
    // The floor with its Poké Ball
    Ellipse(middle, ring, 230, 104, -0.372f, PC_UI_HALL_FLOOR, 1);
    PcUi_Fill(middle - 230, ring - 3, 460, 6, -0.373f, PC_UI_HALL_WALL, 1);
    Ellipse(middle, ring, 64, 29, -0.374f, PC_UI_HALL_WALL, 1);
    Ellipse(middle, ring, 54, 24, -0.375f, PC_UI_HALL_FLOOR, 1);
    Ellipse(middle, ring, 42, 18, -0.376f, PC_UI_HALL_WALL, 1);
    Ellipse(middle, ring, 34, 14, -0.377f, PC_UI_HALL_FLOOR, 1);
    if (dark > 0) {
        PcUi_Fill(wall.x, wall.y, wall.width, wall.height, -0.378f, PC_UI_CANVAS, 0.9f * dark);
        Ellipse(middle, foot - 6, 150, 42, -0.379f, PC_UI_HALL_SPOT, dark);
    }

    // The team where the game has each on its ring, the nearer over the farther
    unsigned order[HALL_OF_FAME_TEAM_SIZE];
    for (unsigned i = 0; i < team->count; i++) {
        unsigned at = i;
        for (; at && SDL_sinf(work->angle[order[at - 1]] * SDL_PI_F / 180) > SDL_sinf(work->angle[i] * SDL_PI_F / 180); at--)
            order[at] = order[at - 1];
        order[at] = i;
    }
    for (unsigned at = 0; at < team->count; at++) {
        const unsigned i = order[at];
        const HallOfFamePokemon *pokemon = &team->pokemon[i];
        const float angle = work->angle[i] * SDL_PI_F / 180, x = middle + SDL_cosf(angle) * RING_RADIUS_X, y = ring + SDL_sinf(angle) * RING_RADIUS_Y;
        PcDexMedia_SetPokemon(i, pokemon->species, pokemon->form, pokemon->sex, PML_UtilPIDIsRare(pokemon->trainerId, pokemon->personality),
                              pokemon->personality, false, false);
        if (!Chosen(view) && (int)i == row)
            // The light under the one in hand goes over to the next
            Ellipse(PcUi_Glide(&input, MOTION_SPOT_X + page, x, PC_UI_MOTION_PANEL),
                    PcUi_Glide(&input, MOTION_SPOT_Y + page, y, PC_UI_MOTION_PANEL) - 4, 70, 20, -0.3795f, PC_UI_HALL_SPOT, 1);
        // The one that comes to the front in the light is half as large again
        const float front = SDL_clamp((SDL_sinf(angle) - 0.5f) * 2, 0.0f, 1.0f);
        // A team comes out of the dark one after another
        const float shown = Shown(MOTION_STAGE + i + (page << 16), i);
        PcDexMedia_DrawOnStage(i, x, y + (1 - shown) * PC_UI_MOTION_TRAVEL, 2 + dark * front, -0.44f - 0.022f * at,
                               (1 - dark * work->fadeNow[i] / 16) * shown);
        const bool ready = view == HALL_OF_FAME_PC_NATIVE_TEAM || (view == HALL_OF_FAME_PC_NATIVE_POKE && (int)i != work->pokePos);
        if (ready)
            PcUi_Control((PcUiShape){ .rect = { x - REACH_X, y - REACH_Y, 2 * REACH_X, REACH_Y } }, (PcUiAction){ PC_UI_ACTION_ROW, (int)i });
    }
    // The console's own fade is on the Pokémon, which are its 3D: the hall goes dark, and comes to light, with them
    const u32 brightness = PcGxRegisters[0].words[27];
    if (brightness >> 14 == 2)
        PcUi_Fill(wall.x, wall.y, wall.width, wall.height, -0.3798f, PC_UI_PURE_BLACK, SDL_min(brightness & 31u, 16u) / 16.0f);
    PcDexMedia_Play(true);
    PcDexMedia_Update();

    if (work->pageMax > 1) {
        const float top = area.y + area.height - BAR + 6;
        const bool pages = view == HALL_OF_FAME_PC_NATIVE_TEAM;
        SDL_snprintf(label, sizeof(label), "%u/%u", page + 1, work->pageMax);
        PageArrow((PcUiRect){ middle - 130, top, 72, 36 }, false, pages);
        PageArrow((PcUiRect){ middle + 58, top, 72, 36 }, true, pages);
        PcUi_BoxLabel(work->font, label, (PcUiRect){ middle - 58, top, 116, 36 }, PC_UI_SPACE_SM, Chosen(view) ? PC_UI_MUTED : PC_UI_WHITE,
                      PC_UI_TEXT_VALUE);
    }
}

// A species' name and its sign, which both Nidoran have in their names
static void Species(Font *font, const HallOfFamePokemon *pokemon, float x, float center, float right, u32 color, PcUiTextRole role) {
    u16 name[16];
    GFL_MsgDataLoadRawStr(g_PMLSpeciesNamesResident, pokemon->species, name, SDL_arraysize(name));
    const float scale = PcUi_Style(role)->scale;
    PcUi_LineText(font, name, x, PcUi_RoleLineTop(font, role, scale, center), right, color, role);
    if (pokemon->species != SPECIES_NIDORAN_F && pokemon->species != SPECIES_NIDORAN_M)
        PcUi_BattleGender(pokemon->sex, x + PcUi_RoleTextWidth(font, name, role) + PC_UI_SPACE_SM, center - 5 * scale, 10 * scale);
}

static void DrawTeam(const HallOfFamePCWork *work, u32 view, PcUiRect area) {
    const HallOfFamePCTeam *team = &work->teams[page];
    const PcUiRect first = { area.x, area.y, area.width, SDL_floorf((area.height - (HALL_OF_FAME_TEAM_SIZE - 1) * GAP) / HALL_OF_FAME_TEAM_SIZE) };
    if (!team->count) {
        PcUiFrame_SubPanel(area);
        PcUi_BoxLabel(work->font, "There is no record yet.", area, PC_UI_SPACE_LG, PC_UI_MUTED, PC_UI_TEXT_VALUE);
        return;
    }
    PcUiFrame_Page((unsigned)page, area);
    for (int i = 0; i < HALL_OF_FAME_TEAM_SIZE; i++) {
        const HallOfFamePokemon *pokemon = &team->pokemon[i];
        const PcUiRect rect = PcUi_GridRect(first, GAP, 0, (unsigned)i);
        const bool present = i < team->count, chosen = present && i == row;
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUi_SkinControl(PC_MENU_ROW, rect, chosen,
                         (PcUiAction){ present && view == HALL_OF_FAME_PC_NATIVE_TEAM ? PC_UI_ACTION_ROW : PC_UI_ACTION_NONE, i });
        if (!present) {
            Rise(motion, MOTION_NAME + i + (page << 16), i);
            continue;
        }
        const float middle = rect.y + rect.height / 2, x = rect.x + 92, right = rect.x + rect.width - PC_UI_SPACE_LG;
        const float name = PcUi_RoleLineTop(work->font, PC_UI_TEXT_CARD_TITLE, PcUi_Style(PC_UI_TEXT_CARD_TITLE)->scale, middle - 14);
        char level[16];
        SDL_snprintf(level, sizeof(level), "Lv.%u", pokemon->level);
        PcUi_SpeciesIcon(pokemon->species, pokemon->form, pokemon->sex, (u32)i, rect.x + PC_UI_SPACE_LG, middle - 36, 64);
        PcUi_LineText(work->font, GFL_StrBufGetStringPtr(pokemon->nickname), x, name, right - 100, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
        Species(work->font, pokemon, x, middle + 16, right - 100, chosen ? PC_UI_WHITE : PC_UI_MUTED, PC_UI_TEXT_LABEL);
        const float scale = PcUi_Style(PC_UI_TEXT_VALUE)->scale, top = PcUi_RoleLineTop(work->font, PC_UI_TEXT_VALUE, scale, middle);
        PcUi_RightLabel(work->font, level, right - 96, top, right, top + 16 * scale + 1, PC_UI_WHITE, PC_UI_TEXT_VALUE);
        Rise(motion, MOTION_NAME + i + (page << 16), i);
    }
}

static void DrawPokemon(const HallOfFamePCWork *work, PcUiRect area) {
    const HallOfFamePokemon *pokemon = &work->teams[page].pokemon[work->pokePos];
    const PcUiRect about = { area.x, area.y, area.width, 236 };
    const PcUiRect moves = { area.x, about.y + about.height + PC_UI_SPACE_LG, area.width, area.height - about.height - PC_UI_SPACE_LG };
    const float left = area.x + PC_UI_SPACE_XL, right = area.x + area.width - PC_UI_SPACE_XL, value = left + 132;
    const float scale = PcUi_Style(PC_UI_TEXT_VALUE)->scale, small = PcUi_Style(PC_UI_TEXT_LABEL)->scale;
    PcUiFrame_SubPanel(about);
    // Another Pokémon's record comes up anew
    const unsigned which = (unsigned)(page * HALL_OF_FAME_TEAM_SIZE + work->pokePos) << 16;
    PcUiMotion motion = PcUi_MotionBegin();
    PcUi_LineText(work->font, GFL_StrBufGetStringPtr(pokemon->nickname), left,
                  PcUi_RoleLineTop(work->font, PC_UI_TEXT_HERO_VALUE, PcUi_Style(PC_UI_TEXT_HERO_VALUE)->scale, about.y + 42), right, PC_UI_WHITE,
                  PC_UI_TEXT_HERO_VALUE);
    PcUi_Fill(left, about.y + 76, right - left, 2, -0.42f, PC_UI_HALL_GOLD, 1);
    static const char *const labels[] = { "SPECIES", "LEVEL", "OT" };
    for (u32 i = 0; i < SDL_arraysize(labels); i++) {
        const float middle = about.y + 106 + i * 48;
        const float top = PcUi_RoleLineTop(work->font, PC_UI_TEXT_VALUE, scale, middle);
        PcUi_LineLabel(work->font, labels[i], left, PcUi_RoleLineTop(work->font, PC_UI_TEXT_LABEL, small, middle), value, PC_UI_MUTED, PC_UI_TEXT_LABEL);
        if (i == 0)
            Species(work->font, pokemon, value, middle, right, PC_UI_WHITE, PC_UI_TEXT_VALUE);
        else if (i == 1) {
            char level[8];
            SDL_snprintf(level, sizeof(level), "%u", pokemon->level);
            PcUi_LineLabel(work->font, level, value, top, right, PC_UI_WHITE, PC_UI_TEXT_VALUE);
        } else
            PcUi_LineText(work->font, GFL_StrBufGetStringPtr(pokemon->trainerName), value, top, right, PC_UI_WHITE, PC_UI_TEXT_VALUE);
        if (i)
            PcUi_Fill(left, middle - 24, right - left, 1, -0.42f, PC_UI_DIVIDER, 1);
    }
    Rise(motion, MOTION_ABOUT + which, 0);
    PcUiFrame_SubPanel(moves);
    PcUi_LineLabel(work->font, "MOVES", left, moves.y + PC_UI_SPACE_MD, right, PcUi_Category()->second, PC_UI_TEXT_BODY);
    for (u32 i = 0; i < SDL_arraysize(pokemon->moves); i++) {
        const float middle = moves.y + 74 + i * 54;
        motion = PcUi_MotionBegin();
        PcUi_Fill(left, middle - 27, right - left, 1, -0.42f, PC_UI_DIVIDER, 1);
        const float top = PcUi_RoleLineTop(work->font, PC_UI_TEXT_VALUE, scale, middle);
        if (!pokemon->moves[i]) {
            PcUi_LineLabel(work->font, "—", value, top, right, PC_UI_MUTED, PC_UI_TEXT_VALUE);
            Rise(motion, MOTION_MOVE + i + which, i);
            continue;
        }
        PcUi_TypeBadge(PML_MoveGetType(pokemon->moves[i]), i, 6, left, middle - 17, 112, 34);
        PcMenu_Name(work->font, moveNames, pokemon->moves[i], value, top, right, PC_UI_WHITE, PC_UI_TEXT_VALUE);
        Rise(motion, MOTION_MOVE + i + which, i);
    }
}

static bool Draw(void) {
    u32 view;
    const HallOfFamePCWork *work = Sync(&view);
    if (!work)
        return false;
    if (!moveNames)
        moveNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_MOVE_NAMES, HEAPID_USER);
    PcUi_BeginControls(input.owner, input.phase);
    const bool team = !Chosen(view), empty = !work->teams[page].count;
    PcUiMenuFrame frame = PcUiFrame_Panel(work->font, "HALL OF FAME", NULL, NULL, PC_UI_CATEGORY_HALL_OF_FAME,
                                          !team || empty      ? NULL
                                          : work->pageMax > 1 ? "Left/Right: Entry   Up/Down: Pokémon   {A}: Select   {B}: Back   {X}: Close"
                                                              : "Up/Down: Pokémon   {A}: Select   {B}: Back   {X}: Close");
    // Nothing more can be chosen here
    if (empty)
        PcUiFrame_Footer(work->font, "{B}: Back   {X}: Close", NULL, false, false);
    else if (!team)
        PcUiFrame_Footer(work->font, "Arrows: Turn   {B}: Back", NULL, false, false);
    DrawHall(work, view, frame.left);
    if (team)
        DrawTeam(work, view, frame.right);
    else
        DrawPokemon(work, frame.right);
    return true;
}

// Touches a Pokémon where the console has it: on its ring, at a point where no nearer one is touched instead
// (src/ov256/hall_of_fame_pc_ui.c, HallOfFamePCUi_HitPokemon)
static void TapPokemon(const HallOfFamePCWork *work, int wanted) {
    enum { REACH = 40, BUTTONS_TOP = 160 };
    const int count = work->teams[page].count;
    for (int y = 4; y < BUTTONS_TOP; y += 4)
        for (int x = 4; x < 256; x += 4) {
            int hit = -1;
            float lowest = 0;
            for (int i = 0; i < count; i++) {
                const float angle = work->angle[i] * SDL_PI_F / 180, centerX = 128 + 100 * SDL_cosf(angle), centerY = 88 + 44 * SDL_sinf(angle);
                // Some way inside the area of the one wanted, and well clear of the others'
                const float reach = i == wanted ? REACH : 2 * 48 - REACH;
                if (SDL_fabsf(x - centerX) < reach && SDL_fabsf(y - centerY) < reach && (hit < 0 || centerY > lowest)) {
                    hit = i;
                    lowest = centerY;
                }
            }
            if (hit == wanted) {
                PcBoot_Tap((unsigned)x, (unsigned)y);
                return;
            }
        }
}

static Uint16 Filter(Uint16 keys) {
    u32 view;
    const HallOfFamePCWork *work = Sync(&view);
    if (!work)
        return keys;
    Uint16 pressed;
    PcUiAction action;
    keys = PcUiInput_Read(&input, keys, &pressed, &action);
    const int count = work->teams[page].count;
    const Uint16 way = keys & (PAD_KEY_UP | PAD_KEY_DOWN);
    if (Chosen(view)) {
        // Down the list is the ring's turn to the left
        if (way)
            keys = (Uint16)((keys & ~way) | (way & PAD_KEY_DOWN ? PAD_KEY_LEFT : PAD_KEY_RIGHT));
    } else {
        keys &= (Uint16)~way;
        held = pressed & way ? 0 : held + 1;
        if (way && count && view == HALL_OF_FAME_PC_NATIVE_TEAM && PcUi_RepeatDue(held)) {
            const int before = row;
            row = (row + (way & PAD_KEY_DOWN ? 1 : count - 1)) % count;
            // This cursor is the port's own, so the game says nothing of it
            if (row != before)
                PcUi_Sound(PC_UI_SOUND_MOVE);
        }
        // The game's own A takes the one at the front
        if (pressed & PAD_BUTTON_A && view == HALL_OF_FAME_PC_NATIVE_TEAM && row != work->pokePos && count) {
            keys &= (Uint16)~PAD_BUTTON_A;
            TapPokemon(work, row);
        }
        if (!count)
            keys &= (Uint16)~PAD_BUTTON_A;
    }
    if (action.kind == PC_UI_ACTION_ROW && action.value < count && (view == HALL_OF_FAME_PC_NATIVE_TEAM || view == HALL_OF_FAME_PC_NATIVE_POKE))
        TapPokemon(work, action.value);
    return keys;
}
static bool Event(PcVideo *video, const SDL_Event *event) {
    u32 view;
    return Sync(&view) && PcUiInput_Event(&input, video, event);
}
const PcScreen PcScreenHallOfFame = { .owner = Owner, .reset = Reset, .draw = Draw, .filter = Filter, .event = Event };
