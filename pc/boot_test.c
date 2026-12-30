#include "save/box.h"
#include "app/local_tvt/local_tvt_common.h"
#include "field/player_state.h"
#include "constants/arc.h"
#include "constants/text_banks.h"
#include "app/box2.h"
#include "app/medal_info.h"
#include "app/medalbox.h"
#include "app/name_entry.h"
#include "app/pokedex_registration.h"
#include "app/pokelist.h"
#include "app/psel.h"
#include "app/townmap.h"
#include "app/xtransceiver.h"
#include "battle_world/world.h"
#include "battle/battle_proc.h"
#include "battle/btl_calc.h"
#include "battle/trainer_data.h"
#include "constants/flags.h"
#include "constants/items.h"
#include "constants/pokemon.h"
#include "demo/evolution_demo.h"
#include "field/encounter.h"
#include "field/event_battle.h"
#include "field/event_battle_lose.h"
#include "field/event_egg_demo.h"
#include "field/event_game_clear.h"
#include "field/event_pokewood.h"
#include "field/field_event.h"
#include "field/scrcmd_shop.h"
#include "field/pokewood_system.h"
#include "field/trcard_sys.h"
#include "gfl/key.h"
#include "pml/personal.h"
#include "save/c_gear_savedata.h"
#include "save/event_work.h"
#include "save/pokedex_savedata.h"
#include "save/pokewood.h"
#include "system/season.h"
#include "field/event_mapchange.h"
#include "field/event_fly.h"
#include "system/game_system.h"

#include "boot_internal.h"
#include "app/wifi_login.h"
#include "field/field_actor.h"
#include "field/field_script.h"
#include "field/field_script_event.h"
#include "field/field_script_supervisor.h"

// Test aids: the switches that act on the running game (references/test-switches in the workspace notes says what each
// does), one row each in the table below: its name, how its value is read, and what it does, when. None of this runs
// unless its variable is set, and a run with any of them needs a scratch save (pc/save.c). Nothing here is part of play.

enum {
    REPLAY,
    RECORDS,
    EVOLVE,
    HATCH,
    CAUGHT,
    SCRIPT,
    CRASH,
    FATAL,
    SCREEN,
    TALK,
    BATTLE_AUDIT,
    WARP,
    SEASON,
    SURF,
    FLY,
    WILD_BATTLE,
    TRAINER_BATTLE,
    TRAINER,
    LEVEL_UP,
    MOVE,
    ABILITY,
    WILD_LEVEL,
    WILD_SPECIES,
    BALL,
    EVENTS,
    FULL_MENU,
    PARTY,
    FULL_BAG,
    CGEAR,
    STARTER,
    NICKNAME,
    YESNO,
    CHOICES,
    CHOICES_AWKWARD,
    CHOICES_SPEECH,
    SYSMSG,
    SYSMSG_COLOURS,
    SIGN,
    CALL,
    CALL_EGG,
    CALL_PARTY,
    MAP,
    FILM,
    MEDALS,
    MEDALS_KEEP,
    MEDALS_VIEWER,
    SHOP,
    BOX,
    BOX_FILL,
    BOX_MODE,
    BOX_LEDGER,
    BOX_CLOSED,
    GAME_CLEAR,
    BLACKOUT,
    SWITCH_COUNT
};

typedef struct Switch Switch;
struct Switch {
    const char *name;
    bool (*read)(Switch *self); // false when the value cannot be used; none when the text is all there is
    enum { ANYTIME, IN_FIELD, FIELD_IDLE, MAP_IDLE } when;
    bool (*act)(Switch *self); // true when it is finished with; none for a setting of another row's action
    const char *value;         // NULL when the variable is not set
    u64 at;                    // not before this tick
    const char *next;          // what is left of a list of entries
    void *file;
    bool done;
};

// A switch's text, or NULL, and its number
static const char *Value(int which);
static int Number(int which, int unset);

static bool AtTick(Switch *self) {
    self->at = SDL_strtoull(self->value, NULL, 10);
    return true;
}
static bool AsList(Switch *self) {
    self->next = self->value;
    return true;
}
static bool AsFile(Switch *self) {
    self->next = self->file = SDL_LoadFile(self->value, NULL);
    return self->file != NULL;
}

// A touch held on the lower screen by the event script's d and u lines
static bool testTouch;
static unsigned testTouchX, testTouchY;
// A press held at a place of the window, which goes the way the pointer's goes
static bool testPress;
static float testPressX, testPressY;

bool PcBootTest_Press(float *x, float *y) {
    if (testPress && x && y) {
        *x = testPressX;
        *y = testPressY;
    }
    return testPress;
}

bool PcBootTest_Touch(unsigned *x, unsigned *y) {
    if (testTouch && x && y) {
        *x = testTouchX;
        *y = testTouchY;
    }
    return testTouch;
}

// Test aid: POKEBW2_TEST_BALL=RESULT[:ITEM] decides what a ball thrown from the Bag in a wild battle comes to: 0, 1 or 3
// shakes and out again, "caught", or the critical captures "critical" and "critical-out". The game still works the
// capture out by itself: it is dealt numbers that lead there, high for a shake that fails and low for one that holds.
// ITEM (4, a Poké Ball) is put into the Bag three times.
static bool TestBall(Switch *self) {
    static bool ready;
    char result[16] = "";
    unsigned item = ITEM_POKE_BALL;
    SDL_sscanf(self->value, "%15[^:]:%u", result, &item);
    if (!result[0] || !g_GameSystem)
        return false;
    const bool critical = !SDL_strncmp(result, "critical", 8);
    if (!ready && GCTX_ProcMgrCurrentFunctions() == &FIELDMAP_PROC_FUNCS) {
        GameData *data = GSYS_GetGameData(g_GameSystem);
        BagSave_AddItem(GameData_GetBag(data), (u16)item, 3, HEAPID_USER);
        // Critical captures need a Pokédex with more than 30 species caught
        for (u32 species = 1; critical && species <= 160; species++) {
            PartyPkm *pkm = GFL_HeapAllocate(HEAPID_USER, PokeParty_GetPkmRawSize(), TRUE, __FILE__, __LINE__);
            PokeParty_CreateTempPkm(pkm, (u16)species, 5, 0);
            addPkmToDex(GameData_GetPokedex(data), pkm);
            GFL_HeapFree(pkm);
        }
        ready = true;
    }
    if (GCTX_ProcMgrCurrentFunctions() != &BATTLE_PROC_FUNCTIONS)
        return false;
    // Each number is the one before plus a step. The capture is the first thing the turn draws for: a critical one is
    // asked about first, then each shake.
    const u64 third = 0x5555555555555555ull, high = 0xf000000000000000ull;
    MATHRandContext32 dealt = { 0, 1, 0 };
    if (!SDL_strcmp(result, "0"))
        dealt.x = high;
    else if (!SDL_strcmp(result, "1"))
        dealt = (MATHRandContext32){ third, 1, third }; // 2/3, just under 1
    else if (!SDL_strcmp(result, "3"))
        dealt.add = third; // 1/3, 2/3, just under 1
    else if (!SDL_strcmp(result, "critical-out"))
        dealt = (MATHRandContext32){ 0 - high, 1, high };
    BtlCalc_ResetRand(&dealt);
    return false;
}

static const u16 lent[] = { SPECIES_SNIVY, SPECIES_TEPIG, SPECIES_OSHAWOTT };
// Adds a Pokémon with the moves of its level to the party
static void Lend(PokeParty *party, u16 species, u32 level) {
    PartyPkm *pkm = GFL_HeapAllocate(HEAPID_USER, PokeParty_GetPkmRawSize(), TRUE, __FILE__, __LINE__);
    PokeParty_CreateTempPkm(pkm, species, level, 0);
    PokeParty_SetDefaultMoves(pkm);
    PokeParty_AddPkm(party, pkm);
    GFL_HeapFree(pkm);
}
static void LevelUpParty(PokeParty *party) {
    // POKEBW2_TEST_LEVEL_UP=A[:B[:NAME]] lends an empty party a Snivy at level A, one point of experience short of the
    // next, and with B a Tepig at level B behind it that holds an Exp. Share; NAME is the Snivy's nickname.
    const char *const asked = Value(LEVEL_UP), *levelUp = asked;
    for (u32 i = 0; levelUp && (u32)PokeParty_GetPkmCount(party) == i && i < 2; i++) {
        u32 level = SDL_clamp(SDL_atoi(levelUp), 1, 100);
        const char *next = SDL_strchr(levelUp, ':');
        PartyPkm *pkm = GFL_HeapAllocate(HEAPID_USER, PokeParty_GetPkmRawSize(), TRUE, __FILE__, __LINE__);
        PokeParty_CreateTempPkm(pkm, lent[i], level, 0);
        PokeParty_SetDefaultMoves(pkm);
        if (i == 0 && level < 100)
            PokeParty_SetParam(pkm, PKM_PARAM_EXP, PML_UtilGetPkmLvExp(lent[i], 0, level + 1) - 1);
        if (i == 1)
            PokeParty_SetParam(pkm, PKM_PARAM_ITEM, ITEM_EXP_SHARE);
        // The player's own, so that it obeys at any level
        PlayerInfo *player = GetGameDataPlayerInfo(GSYS_GetGameData(g_GameSystem));
        StrBuf *owner = copyTrainerNameToNewStrbuf(player->name, HEAPID_USER);
        PokeParty_SetParam(pkm, PKM_PARAM_OT_NAME, (uintptr_t)owner);
        PokeParty_SetParam(pkm, PKM_PARAM_OT_GENDER, getTrainerGender(player));
        PokeParty_SetParam(pkm, PKM_PARAM_ID, getIDAsUInt(player));
        GFL_StrBufFree(owner);
        if (i == 0 && next && (next = SDL_strchr(next + 1, ':')) != NULL) {
            u16 name[11];
            u32 length = 0;
            for (next++; *next && length < 10; next++)
                name[length++] = (u8)*next;
            name[length] = 0xffff;
            PokeParty_SetParam(pkm, PKM_PARAM_NICKNAME_RAW, (uintptr_t)name);
        }
        PokeParty_AddPkm(party, pkm);
        GFL_HeapFree(pkm);
        levelUp = i == 0 && (levelUp = SDL_strchr(levelUp, ':')) != NULL ? levelUp + 1 : NULL;
    }
    // A save that has a party already: its own first Pokémon is put one point short of its next level instead
    if (asked && levelUp == asked && PokeParty_GetPkmCount(party)) {
        PartyPkm *lead = PokeParty_GetPkm(party, 0);
        // ...at the level asked for, so that it can win against a trainer (for this run only: nothing is saved)
        u32 level = SDL_clamp(SDL_atoi(levelUp), 1, 99);
        PokeParty_SetParam(lead, PKM_PARAM_EXP,
                           PML_UtilGetPkmLvExp((u16)PokeParty_GetParam(lead, PKM_PARAM_SPECIES, NULL),
                                               (u16)PokeParty_GetParam(lead, PKM_PARAM_FORM, NULL), level + 1) - 1);
        PokeParty_RecalcStats(lead);
        PokeParty_SetParam(lead, PKM_PARAM_HP, PokeParty_GetParam(lead, PKM_PARAM_MAX_HP, NULL));
    }
}
static void StartBattle(Field *field) {
    // POKEBW2_TEST_TRAINER_BATTLE=STYLE (0 single, 1 double, 2 triple, 3 rotation) makes it a battle of that style
    // against the first trainer with enough Pokémon, with three of the player's own.
    const char *styleValue = Value(TRAINER_BATTLE);
    PokeParty *party = GameData_GetParty(GSYS_GetGameData(g_GameSystem));
    LevelUpParty(party);
    for (u32 i = PokeParty_GetPkmCount(party); i < (styleValue ? SDL_arraysize(lent) : 1u); i++)
        Lend(party, lent[i], styleValue ? 20 : 5);
    // POKEBW2_TEST_MOVE=N gives the first Pokémon move N as its first
    if (Value(MOVE))
        PokeParty_SetMove(PokeParty_GetPkm(party, 0), (u16)Number(MOVE, 0), 0);
    // POKEBW2_TEST_ABILITY=N gives it ability N
    if (Value(ABILITY))
        PokeParty_SetParam(PokeParty_GetPkm(party, 0), PKM_PARAM_ABILITY, (u32)Number(ABILITY, 0));
    if (styleValue) {
        u32 style = SDL_strtoul(styleValue, NULL, 10);
        u32 needed = style == BTL_STYLE_SINGLE ? 1 : style == BTL_STYLE_DOUBLE ? 2 : 3;
        // POKEBW2_TEST_TRAINER=N is the trainer to meet
        u32 trainer = (u32)Number(TRAINER, 1);
        while (trainer < 300 && TrainerData_GetParam(trainer, TRAINER_PARAM_POKE_COUNT) < needed)
            trainer++;
        GSYS_SetNowEvent(g_GameSystem, EventTrainerBattleCall_Create(g_GameSystem, field, style, 0, trainer, 0, 1));
        SDL_Log("Test aid: style %u battle against trainer %u", style, trainer);
    } else {
        // POKEBW2_TEST_WILD_LEVEL=N sets the wild Pokémon's level, to lose to it, and _WILD_SPECIES=N makes it
        // another Pokémon
        GSYS_SetNowEvent(g_GameSystem, EventWildBattleCall_CreateStatic(Field_GetEncountSystem(field),
                                                                        (u16)Number(WILD_SPECIES, SPECIES_PATRAT),
                                                                        (u8)Number(WILD_LEVEL, 3), 0, 0));
    }
}
// Test aid: POKEBW2_TEST_WILD_BATTLE=TICK starts a wild battle from the field once that game tick has passed,
// lending the player a Pokémon if the party is empty.
static bool TestWildBattle(Switch *self) {
    static bool started;
    if (!self->at)
        return false;
    Field *field = GSYS_GetField(g_GameSystem);
    if (started) {
        // A script fades the field back in after a battle it called; do the same here.
        GSYS_SetNowEvent(g_GameSystem,
                         CallFieldMapEntranceInTransition(g_GameSystem, field, FIELD_TRANSITION_FADE_BLACK, 0, 1, 0, 0));
        return true;
    }
    StartBattle(field);
    started = true;
    SDL_Log("Test aid: wild battle started at tick %llu", (unsigned long long)PcBoot_Ticks());
    return false;
}
// Test aid: POKEBW2_TEST_FULL_MENU=1 gives a new game the field menu's Pokémon and Pokédex entries and a few items,
// lending the player a Pokémon if the party is empty.
static bool TestFullMenu(Switch *self) {
    (void)self;
    GameData *data = GSYS_GetGameData(g_GameSystem);
    PokeParty *party = GameData_GetParty(data);
    if (PokeParty_GetPkmCount(party) == 0) {
        PartyPkm *pkm = GFL_HeapAllocate(HEAPID_USER, PokeParty_GetPkmRawSize(), TRUE, __FILE__, __LINE__);
        PokeParty_CreateTempPkm(pkm, SPECIES_SNIVY, 5, 0);
        PokeParty_SetDefaultMoves(pkm);
        PokeParty_AddPkm(party, pkm);
        PokeDex_RegistPkm(GameData_GetPokedex(data), pkm);
        GFL_HeapFree(pkm);
    }
    // POKEBW2_TEST_PARTY=N fills the party to N with Pokémon in different states (the second poisoned, the third
    // fainted, the fourth holding a berry, the fifth paralysed and nearly out of HP) and has the Pokédex see or catch
    // them and a few more.
    const char *partyValue = Value(PARTY);
    if (partyValue) {
        static const u16 species[] = { SPECIES_SNIVY,    SPECIES_TEPIG,     SPECIES_OSHAWOTT, SPECIES_PATRAT,
                                       SPECIES_PIDOVE,   SPECIES_VOLCARONA, SPECIES_PURRLOIN, SPECIES_LILLIPUP,
                                       SPECIES_AUDINO,   SPECIES_RIOLU,     SPECIES_MAREEP,   SPECIES_ZORUA };
        static const u8 levels[] = { 5, 12, 20, 3, 36, 100 };
        u32 wanted = SDL_min((u32)SDL_atoi(partyValue), 6u), have = PokeParty_GetPkmCount(party);
        for (u32 i = have; i < SDL_arraysize(species); i++) {
            PartyPkm *pkm = GFL_HeapAllocate(HEAPID_USER, PokeParty_GetPkmRawSize(), TRUE, __FILE__, __LINE__);
            PokeParty_CreateTempPkm(pkm, species[i], i < 6 ? levels[i] : 10, 0);
            PokeParty_SetDefaultMoves(pkm);
            u32 maxHp = PokeParty_GetParam(pkm, PKM_PARAM_MAX_HP, NULL);
            if (i == 1) {
                PokeParty_SetParam(pkm, PKM_PARAM_STATUS, CONDITION_POISON);
                PokeParty_SetParam(pkm, PKM_PARAM_HP, maxHp / 2);
            } else if (i == 2) {
                PokeParty_SetParam(pkm, PKM_PARAM_HP, 0);
            } else if (i == 3) {
                PokeParty_SetParam(pkm, PKM_PARAM_ITEM, ITEM_ORAN_BERRY);
            } else if (i == 4) {
                PokeParty_SetParam(pkm, PKM_PARAM_STATUS, CONDITION_PARALYSIS);
                PokeParty_SetParam(pkm, PKM_PARAM_HP, 1);
            }
            if (i < wanted)
                PokeParty_AddPkm(party, pkm);
            if (i & 1)
                PokeDex_RegistPkm(GameData_GetPokedex(data), pkm);
            else
                addPkmToDex(GameData_GetPokedex(data), pkm);
            GFL_HeapFree(pkm);
        }
    }
    static const u16 items[] = {
        ITEM_POTION, ITEM_POKE_BALL, ITEM_ORAN_BERRY, ITEM_TM01, ITEM_GREET_MAIL, ITEM_TOWN_MAP
    };
    for (u32 i = 0; i < SDL_arraysize(items); i++)
        BagSave_AddItem(GameData_GetBag(data), items[i], 3, HEAPID_USER);
    // POKEBW2_TEST_FULL_BAG=1 fills every pocket of a battle's Bag over several pages.
    for (u32 item = ITEM_MASTER_BALL; Value(FULL_BAG) && item <= ITEM_X_SP_DEF; item++)
        BagSave_AddItem(GameData_GetBag(data), item, 1 + item % 9, HEAPID_USER);
    // POKEBW2_TEST_CGEAR=1 also gives the player a C-Gear; 2 turns its communications on as well.
    if (Value(CGEAR)) {
        CGearSettings_SetOn(CGearSettings_GetFromGameData(data), 1);
        if (Number(CGEAR, 0) > 1)
            GSYS_SetCGearOn(g_GameSystem, TRUE);
    }
    EventWork_FlagSet(GameData_GetEventWork(data), EVENT_FLAG_0x0961);
    EventWork_FlagSet(GameData_GetEventWork(data), EVENT_FLAG_0x0962);
    return true;
}
// A press and its release
static void Click(SDL_Event *event, Uint32 down, Uint32 up, bool *pressed) {
    event->type = down;
    *pressed = true;
    SDL_PushEvent(event);
    event->type = up;
    *pressed = false;
    SDL_PushEvent(event);
}
static void PlayEvent(char kind, const char *text) {
    static char typed[64];
    SDL_Event event = { 0 };
    switch (kind) {
    case 'k':
        event.key.scancode = SDL_GetScancodeFromName(text);
        event.key.key = SDL_GetKeyFromScancode(event.key.scancode, SDL_KMOD_NONE, false);
        Click(&event, SDL_EVENT_KEY_DOWN, SDL_EVENT_KEY_UP, &event.key.down);
        break;
    case 'm':
        event.button.button = SDL_BUTTON_LEFT;
        SDL_sscanf(text, "%f %f", &event.button.x, &event.button.y);
        Click(&event, SDL_EVENT_MOUSE_BUTTON_DOWN, SDL_EVENT_MOUSE_BUTTON_UP, &event.button.down);
        break;
    case 'w':
        event.type = SDL_EVENT_MOUSE_WHEEL;
        event.wheel.y = (float)SDL_atof(text);
        SDL_PushEvent(&event);
        break;
    case 'h':
        // The pointer moved to a place of the window, with no button
        event.type = SDL_EVENT_MOUSE_MOTION;
        SDL_sscanf(text, "%f %f", &event.motion.x, &event.motion.y);
        SDL_PushEvent(&event);
        break;
    case 'd':
        // A touch held on the lower screen, in its own pixels, until a 'u'
        SDL_sscanf(text, "%u %u", &testTouchX, &testTouchY);
        testTouch = true;
        break;
    case 'p':
        SDL_sscanf(text, "%f %f", &testPressX, &testPressY);
        testPress = true;
        break;
    case 'u':
        testTouch = testPress = false;
        break;
    default:
        SDL_strlcpy(typed, text, sizeof(typed));
        event.type = SDL_EVENT_TEXT_INPUT;
        event.text.text = typed;
        SDL_PushEvent(&event);
        break;
    }
}
// Test aid: POKEBW2_TEST_EVENTS=FILE posts keyboard and mouse events as game PcBoot_Ticks() pass. Each line is "TICK k KEY" (a
// key by its SDL name, pressed and released), "TICK m X Y" (a left click, in window coordinates), "TICK w DY" (the
// wheel) or "TICK t TEXT" (typed).
static bool TestEvents(Switch *self) {
    const char *cursor = self->next;
    while (cursor && *cursor) {
        unsigned long long at;
        char kind;
        int consumed = 0;
        if (SDL_sscanf(cursor, "%llu %c%n", &at, &kind, &consumed) != 2)
            GFL_DebugAssertFailEx(__FILE__, __LINE__, "Invalid test event entry");
        if (at > PcBoot_Ticks())
            break;
        const char *rest = cursor + consumed;
        while (*rest == ' ')
            rest++;
        const char *end = SDL_strchr(rest, '\n');
        size_t length = end ? (size_t)(end - rest) : SDL_strlen(rest);
        char text[64];
        SDL_strlcpy(text, rest, SDL_min(length + 1, sizeof(text)));
        PlayEvent(kind, text);
        SDL_Log("Test aid: event %c %s at tick %llu", kind, text, (unsigned long long)PcBoot_Ticks());
        cursor = end ? end + 1 : NULL;
    }
    self->next = cursor;
    return !cursor || !*cursor;
}

// Test aid: POKEBW2_TEST_STARTER=TICK opens the first Pokémon's choice from the field once that game tick has passed,
// as the script that offers it does: the field fades out and closes, the choice runs, and the field opens again.
static GameEventReturnCode TestStarterEvent(GameEvent *event, u32 *state, void *data) {
    static u16 result;
    static PselParam param = { &result, 0 };
    (void)data;
    switch (*state) {
    case 0:
        GameEvent_ChainNext(event, CallFieldMapEntranceOutTransitionDefault(g_GameSystem, GSYS_GetField(g_GameSystem),
                                                                            FIELD_TRANSITION_FADE_BLACK, 0));
        break;
    case 1:
        GameEvent_ChainNext(event, CreateFieldCloseEvent(g_GameSystem, GSYS_GetField(g_GameSystem)));
        break;
    case 2:
        GSYS_QueueProc(g_GameSystem, OVERLAY_PSEL, &PselProcFunctions, &param);
        break;
    case 3:
        if (GSYS_GetProcMgrState(g_GameSystem) != 0)
            return GAMEEVENT_CONTINUE;
        SDL_Log("Test aid: first Pokémon choice returned %u", result);
        GameEvent_ChainNext(event, EventFieldOpen_CreateHeadless(g_GameSystem));
        break;
    case 4:
        GameEvent_ChainNext(event, CallFieldMapEntranceInTransition(g_GameSystem, GSYS_GetField(g_GameSystem),
                                                                    FIELD_TRANSITION_FADE_BLACK, 0, 1, 0, 0));
        break;
    default:
        return GAMEEVENT_DONE;
    }
    (*state)++;
    return GAMEEVENT_CONTINUE;
}
// Test aid: POKEBW2_TEST_NICKNAME=TICK opens the game's own name entry for the first Pokémon of the party from the
// field once that game tick has passed, as the game does when a nickname is asked for. The name typed is not kept.
static bool TestNickname(Switch *self) {
    (void)self;
    PokeParty *party = GameData_GetParty(GSYS_GetGameData(g_GameSystem));
    if (!party || !PokeParty_GetPkmCount(party))
        return false;
    NameEntryParam *param = setupPokemonNameEntry(HEAPID_USER, PokeParty_GetPkm(party, 0), 10, NULL, NULL);
    GSYS_SetNowEvent(g_GameSystem, EventFieldSubprocessTransition_Create(g_GameSystem, GSYS_GetField(g_GameSystem),
                                                                         OVERLAY_ID(280), &NAME_ENTRY_PROC_FUNCTIONS, param));
    return true;
}
// Test aid: POKEBW2_TEST_SYSMSG=TICK puts up a system message in the field once that game tick has passed: an item's
// description, long enough to wrap, which the confirming key closes.
static GameEventReturnCode TestSysMsgEvent(GameEvent *event, u32 *state, void *work) {
    static FieldMsgWin *window;
    static StrBuf *text;
    (void)work;
    FieldMsgBG *messages = Field_GetMsgBGSys(GSYS_GetField(GameEvent_GetGameSystem(event)));
    if (*state == 0) {
        MsgData *bank = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ITEM_DESCRIPTIONS, HEAPID_USER);
        text = GFL_StrBufCreate(512, HEAPID_USER);
        GFL_MsgDataLoadStrbuf(bank, 17, text);
        GFL_MsgDataFree(bank);
        // POKEBW2_TEST_SYSMSG_COLOURS=1 adds words in the game's red and blue and one word wider than a line
        if (Value(SYSMSG_COLOURS)) {
            static const char *const parts[] = { " Red words", " then blue words", " then plain again " };
            for (u16 part = 0; part < 3; part++) {
                const u16 colour = part == 2 ? 0 : part + 1;
                GFL_StrCmdBuild(text, STRCMD_CATEGORY_COLOR, 0, 1, &colour);
                for (const char *c = parts[part]; *c; c++)
                    GFL_StrBufAppend(text, (u16)*c);
            }
            for (int i = 0; i < 90; i++)
                GFL_StrBufAppend(text, (u16)('a' + i % 26));
        }
        window = MsgBGPrinter_CreateBottomSysWin(messages, NULL);
        MsgBGPrinter_SysWinPrintStr(window, 0, 0, text);
        (*state)++;
    } else if (MsgBGPrinter_SysWinMain(window) && (GCTX_HIDGetPressedKeys() & PAD_BUTTON_A)) {
        MsgBGPrinter_DeleteSysWin(window);
        GFL_StrBufFree(text);
        return GAMEEVENT_DONE;
    }
    return GAMEEVENT_CONTINUE;
}
// Test aid: POKEBW2_TEST_SIGN=TICK puts up a sign in the field once that game tick has passed, with three lines, so
// that it has a second page; the confirming key turns the page and closes it.
static GameEventReturnCode TestSignEvent(GameEvent *event, u32 *state, void *work) {
    static SignMsgWin *sign;
    static StrBuf *text;
    (void)work;
    FieldMsgBG *messages = Field_GetMsgBGSys(GSYS_GetField(GameEvent_GetGameSystem(event)));
    if (*state == 0) {
        text = GFL_StrBufCreate(256, HEAPID_USER);
        for (const char *c = "Aspertia City\nA town of new beginnings,\nwhere the far horizon can be seen."; *c; c++)
            GFL_StrBufAppend(text, *c == '\n' ? 0xfffe : (u16)*c);
        sign = MsgBGPrinter_CreateBgWin(messages, 0);
        (*state)++;
    } else if (MsgBGPrinter_BgWinMain(sign, text)) {
        MsgBGPrinter_DeleteBgWin(sign);
        GFL_StrBufFree(text);
        return GAMEEVENT_DONE;
    }
    return GAMEEVENT_CONTINUE;
}
// Test aid: POKEBW2_TEST_YESNO=TICK asks a yes/no question in the field once that game tick has passed.
static GameEventReturnCode TestYesNoEvent(GameEvent *event, u32 *state, void *work) {
    static ListMenuUI *menu;
    static FieldMsgWin *window;
    static StrBuf *text;
    (void)work;
    FieldMsgBG *messages = Field_GetMsgBGSys(GSYS_GetField(GameEvent_GetGameSystem(event)));
    if (*state == 0) {
        // POKEBW2_TEST_CHOICES_SPEECH=1 asks over a message
        if (Value(CHOICES_SPEECH)) {
            MsgData *bank = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ITEM_DESCRIPTIONS, HEAPID_USER);
            text = GFL_MsgDataLoadStrbufNew(bank, 17);
            GFL_MsgDataFree(bank);
            window = MsgBGPrinter_CreateBottomSysWin(messages, NULL);
            MsgBGPrinter_SysWinPrintStr(window, 0, 0, text);
        }
        // POKEBW2_TEST_CHOICES=N asks with N answers in place of the two
        const char *choices = Value(CHOICES);
        menu = choices ? MsgBGPrinter_CreateTestMenu(messages, (u32)SDL_atoi(choices), Value(CHOICES_AWKWARD) != NULL) : MsgBGPrinter_CreateYesNoMenu(messages, 0);
        (*state)++;
    } else if ((window ? (void)MsgBGPrinter_SysWinMain(window) : (void)0), MsgBGPrinter_YesNoMenuMain(menu) != MSGBG_YES_NO_WAITING) {
        MsgBGPrinter_DeleteMenuFunc(menu);
        if (window) {
            MsgBGPrinter_DeleteSysWin(window);
            GFL_StrBufFree(text);
            window = NULL;
        }
        return GAMEEVENT_DONE;
    }
    return GAMEEVENT_CONTINUE;
}
// Test aids: POKEBW2_TEST_SHOP=TICK opens the first Poké Mart's counter in the field once that game tick has passed,
// and POKEBW2_TEST_BOX=TICK the PC Box, to move Pokémon.
static GameEventReturnCode TestShopEvent(GameEvent *event, u32 *state, void *work) {
    (void)state;
    (void)work;
    return ScrcmdShop_RunNativeTest(GameEvent_GetGameSystem(event)) ? GAMEEVENT_DONE : GAMEEVENT_CONTINUE;
}
// Test aid: POKEBW2_TEST_BOX_LEDGER=1 logs what the party and the boxes hold when the Box is opened by the test
// aid and again once the field is back: how many, where, and a sum over every Pokémon's species, personality and
// held item that does not depend on where each one is. Equal sums before and after mean nothing was lost, made or
// changed by moving them.
static void BoxLedger(const char *when) {
    GameData *gameData = GSYS_GetGameData(g_GameSystem);
    BoxSaveAccessor *boxes = GameData_GetBoxSaveAccessor(gameData);
    PokeParty *party = GameData_GetParty(gameData);
    Uint64 sum = 0;
    u32 total = 0, items = 0;
    char line[512];
    int used = SDL_snprintf(line, sizeof(line), "party %u:", (unsigned)PokeParty_GetPkmCount(party));
    for (u32 i = 0; i < (u32)PokeParty_GetPkmCount(party); i++) {
        PartyPkm *pkm = PokeParty_GetPkm(party, i);
        u32 species = PokeParty_GetParam(pkm, PKM_PARAM_SPECIES, NULL), item = PokeParty_GetParam(pkm, PKM_PARAM_ITEM, NULL);
        sum += (Uint64)species * 1000003u + PokeParty_GetParam(pkm, PKM_PARAM_PID, NULL) + (Uint64)item * 7919u;
        items += item != 0;
        total++;
        used += SDL_snprintf(line + used, sizeof(line) - (size_t)used, " %u", (unsigned)species);
    }
    SDL_Log("Box ledger (%s): %s", when, line);
    for (u32 box = 0; box < BoxSaveAccessor_GetAvailableBoxCount(boxes); box++) {
        u32 count = 0;
        used = 0;
        line[0] = 0;
        for (u32 slot = 0; slot < 30; slot++) {
            u32 species = BoxSaveAccessor_GetPkmParam(boxes, box, slot, PKM_PARAM_SPECIES, NULL);
            if (!species)
                continue;
            u32 item = BoxSaveAccessor_GetPkmParam(boxes, box, slot, PKM_PARAM_ITEM, NULL);
            sum += (Uint64)species * 1000003u + BoxSaveAccessor_GetPkmParam(boxes, box, slot, PKM_PARAM_PID, NULL) + (Uint64)item * 7919u;
            items += item != 0;
            count++;
            total++;
            used += SDL_snprintf(line + used, sizeof(line) - (size_t)used, " %u:%u", (unsigned)slot, (unsigned)species);
        }
        if (count)
            SDL_Log("Box ledger (%s): box %u holds %u:%s", when, (unsigned)box + 1, (unsigned)count, line);
    }
    SDL_Log("Box ledger (%s): %u Pokemon in all, %u holding items, sum %llu", when, (unsigned)total, (unsigned)items,
            (unsigned long long)sum);
}
// POKEBW2_TEST_BOX_FILL="30,30,4" puts that many Pokémon in the first boxes for the run (different species and
// levels, every third holding an item)
static void BoxFill(const char *value) {
    static const u16 held[] = { 17, 50, 149, 234 };
    GameData *gameData = GSYS_GetGameData(g_GameSystem);
    BoxSaveAccessor *boxes = GameData_GetBoxSaveAccessor(gameData);
    for (u32 box = 0; value && *value; box++) {
        char *rest;
        u32 count = (u32)SDL_strtoul(value, &rest, 10);
        count = SDL_min(count, 30u);
        value = rest;
        if (*value == ',')
            value++;
        for (u32 slot = 0; slot < count; slot++) {
            if (BoxSaveAccessor_GetPkmParam(boxes, box, slot, PKM_PARAM_SPECIES, NULL))
                continue;
            PartyPkm *pkm = GFL_HeapAllocate(HEAPID_USER, PokeParty_GetPkmRawSize(), TRUE, __FILE__, __LINE__);
            PokeParty_CreateTempPkm(pkm, (u16)(1 + (box * 30 + slot) * 7 % 640), (u8)(5 + slot), 0);
            PokeParty_SetDefaultMoves(pkm);
            if (slot % 3 == 0)
                PokeParty_SetParam(pkm, PKM_PARAM_ITEM, held[slot / 3 % SDL_arraysize(held)]);
            BoxSaveAccessor_SetPkm(boxes, box, slot, PokeParty_GetBoxPkm(pkm));
            GFL_HeapFree(pkm);
        }
    }
}
static bool testBoxOpened;
static bool TestBoxClosed(Switch *self) {
    (void)self;
    static bool seenOut;
    if (!testBoxOpened || !g_GameSystem)
        return false;
    bool field = GCTX_ProcMgrCurrentFunctions() == &FIELDMAP_PROC_FUNCS;
    seenOut |= !field;
    if (seenOut && field && !GSYS_CheckNowEvent(g_GameSystem)) {
        BoxLedger("after");
        testBoxOpened = false;
    }
    return false;
}
static bool TestBox(Switch *self) {
    (void)self;
    static Box2Param param;
    GameData *gameData = GSYS_GetGameData(g_GameSystem);
    BoxFill(Value(BOX_FILL));
    if (Value(BOX_LEDGER)) {
        BoxLedger("before");
        testBoxOpened = true;
    }
    // POKEBW2_TEST_BOX_MODE=N opens it another way (0 deposit, 1 withdraw, 2 move, 3 items, 4 Battle Box)
    param = (Box2Param){ .gameData = gameData,
                         .boxes = GameData_GetBoxSaveAccessor(gameData),
                         .party = GameData_GetParty(gameData),
                         .bag = GameData_GetBag(gameData),
                         .playerInfo = GetGameDataPlayerInfo(gameData),
                         .trainerData = getTrainerDataBlkAddress(GameData_GetSaveControl(gameData)),
                         .mode = (u32)Number(BOX_MODE, BOX2_MODE_MOVE_POKEMON) };
    if (param.mode == BOX2_MODE_BATTLE_BOX) // its own six, not the party
        param.party = convertBoxedPokeSetToParty(getBattleBox(GameData_GetSaveControl(gameData)), HEAPID_GAMEEVENT);
    Field *field = GSYS_GetField(g_GameSystem);
    GSYS_SetNowEvent(g_GameSystem, EventFieldSubprocessCall_CreateWithCallback(
                                       g_GameSystem, field, OVERLAY_BOX2, GAME_PROC_REFERENCE(BOX2_PROC_FUNCTIONS),
                                       &param, NULL, NULL));
    return true;
}
// Test aids for what stops the game: POKEBW2_TEST_SCREEN=TICK:NAME opens a screen by its name from the field (one the
// port does not have, or the online login), POKEBW2_TEST_CRASH=TICK is a bad memory access and POKEBW2_TEST_FATAL=TICK
// a stop of the game's own.
static bool TestCrash(Switch *self) {
    (void)self;
    *(volatile int *)16 = 1;
    return false;
}
static bool TestFatal(Switch *self) {
    (void)self;
    GFL_DebugAssertFailEx(__FILE__, __LINE__, "Test aid: asked to stop");
    return false;
}
static bool TestScreen(Switch *self) {
    static WifiLoginParam param;
    static char name[64];
    unsigned long long tick;
    if (SDL_sscanf(self->value, "%llu:%63s", &tick, name) != 2 || PcBoot_Ticks() < tick)
        return false;
    GSYS_SetNowEvent(g_GameSystem, EventFieldSubprocessCall_CreateWithCallback(g_GameSystem, GSYS_GetField(g_GameSystem), OVERLAY_BOX2,
                                                                               PcProc_Find(name), &param, NULL, NULL));
    return true;
}
// POKEBW2_TEST_MEDALS=TICK or TICK:COUNT gives the first COUNT medals (all but the last kind's by default) of the run's
// scratch save, every fifth as a hint, and the Medal Box, and opens it. With POKEBW2_TEST_MEDALS_KEEP=1 it opens
// nothing, with KEEP=earned three of them are still Mr. Medal's to hand over, and with POKEBW2_TEST_MEDALS_VIEWER=1 the
// screen of a Trainer's favorite medal opens.
static bool TestMedals(Switch *self) {
    static MedalBoxParam param;
    const char *colon = SDL_strchr(self->value, ':');
    u32 count = colon ? (u32)SDL_min(SDL_atoi(colon + 1), MEDAL_COUNT) : 235;
    GameData *data = GSYS_GetGameData(g_GameSystem);
    MedalBox *box = SaveControl_GetMedalBox(GameData_GetSaveControl(data));
    for (u32 i = 0; i < count; i++)
        box->medals[i] = (MedalInfo){ .year = 26, .month = i / 28 + 1, .day = i % 28 + 1, .special = i % 7 == 3,
                                      .status = i % 5 == 4 ? MEDAL_STATUS_DISCOVERED : MEDAL_STATUS_OBTAINED };
    const char *keep = Value(MEDALS_KEEP);
    for (u32 i = 1; keep && SDL_strcmp(keep, "earned") == 0 && i < SDL_min(count, 4); i++)
        box->medals[i].status = MEDAL_STATUS_EARNED;
    if (count)
        box->lastMedal = 0;
    while (box->rank < MEDAL_RANK_MAX && MedalBox_GetObtainedCount(box, FALSE) > MedalBox_GetNextRankRequirement(box))
        box->rank++;
    BagSave_AddItem(GameData_GetBag(data), ITEM_MEDAL_BOX, 1, HEAPID_USER);
    if (keep)
        return true;
    if (Value(MEDALS_VIEWER)) {
        static MedalInfoParam viewer;
        viewer = (MedalInfoParam){ .mode = 1, .parentHeapId = HEAPID_USER, .name = GFL_StrBufCreate(16, HEAPID_USER), .medalCount = 188,
                                   .rank = box->rank, .year = 26, .month = 12, .day = 25, .gsys = g_GameSystem, .gameData = data };
        GFL_StrBufLoadString(viewer.name, GetPlayerName(SaveControl_GetPlayerInfo(GameData_GetSaveControl(data))));
        GSYS_SetNowEvent(g_GameSystem, EventFieldSubprocessCall_CreateWithCallback(
                                           g_GameSystem, GSYS_GetField(g_GameSystem), OVERLAY_MEDAL_INFO,
                                           GAME_PROC_REFERENCE(MedalInfo_ProcFunctions), &viewer, NULL, NULL));
        return true;
    }
    param = (MedalBoxParam){ .gameData = data };
    GSYS_SetNowEvent(g_GameSystem, EventFieldSubprocessCall_CreateWithCallback(
                                       g_GameSystem, GSYS_GetField(g_GameSystem), OVERLAY_MEDALBOX,
                                       GAME_PROC_REFERENCE(MEDALBOX_PROC_FUNCTIONS), &param, NULL, NULL));
    return true;
}

// Test aids: POKEBW2_TEST_CALL=TICK opens the Xtransceiver from the field as its menu entry does, and
// POKEBW2_TEST_MAP=TICK the Town Map, to look at.
static bool TestCall(Switch *self) {
    (void)self;
    Field *field = GSYS_GetField(g_GameSystem);
    static LocalTvtParam param;
    // The scratch save has nobody to call yet: for this run alone, the four people the game lists are made
    // callable, as its own story does with the same flags. Nothing is written to the save file.
    HollowRivalSave *contacts = getHollow_RivalBlk(GameData_GetSaveControl(GSYS_GetGameData(g_GameSystem)));
    for (u16 person = LOCAL_TVT_CALL_DOCTOR; person <= LOCAL_TVT_CALL_MOTHER; person++)
        HollowRivalSave_SetFlag(contacts, person, 1);
    // POKEBW2_TEST_CALL_EGG=N makes the party's member N an Egg for the run; POKEBW2_TEST_CALL_PARTY=N keeps only
    // the first N members
    PokeParty *callParty = GameData_GetParty(GSYS_GetGameData(g_GameSystem));
    const char *egg = Value(CALL_EGG), *keep = Value(CALL_PARTY);
    if (keep)
        while (PokeParty_GetPkmCount(callParty) > SDL_max(SDL_atoi(keep), 1))
            PokeParty_RemovePkm(callParty, PokeParty_GetPkmCount(callParty) - 1);
    if (egg && SDL_atoi(egg) < PokeParty_GetPkmCount(callParty))
        PokeParty_SetParam(PokeParty_GetPkm(callParty, SDL_atoi(egg)), PKM_PARAM_IS_EGG, 1);
    param = (LocalTvtParam){ .mode = LOCAL_TVT_MODE_CALL, .scriptId = 4, .gameData = GSYS_GetGameData(g_GameSystem),
                             .gsys = g_GameSystem };
    GSYS_SetNowEvent(g_GameSystem, EventFieldSubprocessCall_CreateWithCallback(g_GameSystem, field, OVERLAY_ID(259),
                                                                               GAME_PROC_REFERENCE(XTRANSCEIVER_PROC_FUNCTIONS),
                                                                               &param, NULL, NULL));
    return true;
}
// The game reads the film from a file laid out as on the DS
SDL_COMPILE_TIME_ASSERT(film, sizeof(PokewoodBlock) == 0x4b4);
// Test aid: POKEBW2_TEST_FILM=TICK plays the film that Pokéstar Studios shows on the first visit
static bool TestFilm(Switch *self) {
    (void)self;
    // As the studios' script does before it
    *GameData_GetPokewoodSystemPtr(GSYS_GetGameData(g_GameSystem)) = PokewoodSystem_Create(HEAPID_GAMEEVENT);
    GSYS_SetNowEvent(g_GameSystem,
                     GameEvent_CreateOverlayDelegate(g_GameSystem, OVERLAY_EVENT_POKEWOOD, EventPokewood_CreateWatchBlockEvent, NULL));
    return true;
}
static bool TestMap(Switch *self) {
    (void)self;
    static TownMapParam param;
    param = (TownMapParam){ .mode = TOWNMAP_MODE_VIEW, .zoneId = (u16)PlayerState_GetZoneID(GSYS_GetPlayerState(g_GameSystem)),
                            .gsys = g_GameSystem };
    GSYS_SetNowEvent(g_GameSystem, EventFieldSubprocessCall_CreateWithCallback(g_GameSystem, GSYS_GetField(g_GameSystem), OVERLAY_ID(144),
                                                                               &TOWNMAP_PROC_FUNCTIONS, &param, NULL, NULL));
    return true;
}
// A lost battle has already faded the field out and closed it by the time its loss is handled.
static GameEventReturnCode TestBlackoutEvent(GameEvent *event, u32 *state, void *data) {
    (void)data;
    Field *field = GSYS_GetField(g_GameSystem);
    switch ((*state)++) {
    case 0:
        GameEvent_ChainNext(event, CallFieldMapEntranceOutTransitionDefault(g_GameSystem, field,
                                                                            FIELD_TRANSITION_FADE_BLACK, 0));
        break;
    case 1:
        GameEvent_ChainNext(event, EventFieldCloseKeepSound_Create(g_GameSystem, field));
        break;
    default:
        // As a battle leaves the upper screen: its first layer and its sprites on. The message counts on the layer.
        GFL_BGSysSetEnabledBGsA(GX_PLANEMASK_BG0 | GX_PLANEMASK_OBJ);
        GameEvent_Replace(event, EventBattleLose_Create(g_GameSystem));
        break;
    }
    return GAMEEVENT_CONTINUE;
}
// Test aids: POKEBW2_TEST_STARTER, _YESNO, _SYSMSG, _SIGN and _SHOP=TICK start their own event in the field, and
// _BLACKOUT=TICK what follows a lost battle, once that game tick has passed.
static bool Start(GameEventCallback func) {
    GSYS_SetNowEvent(g_GameSystem, GameEvent_Create(g_GameSystem, NULL, func, 0));
    return true;
}
static bool TestStarter(Switch *self) {
    (void)self;
    return Start(TestStarterEvent);
}
static bool TestYesNo(Switch *self) {
    (void)self;
    return Start(TestYesNoEvent);
}
static bool TestSysMsg(Switch *self) {
    (void)self;
    return Start(TestSysMsgEvent);
}
static bool TestSign(Switch *self) {
    (void)self;
    return Start(TestSignEvent);
}
static bool TestShop(Switch *self) {
    (void)self;
    return Start(TestShopEvent);
}
static bool TestBlackout(Switch *self) {
    (void)self;
    return Start(TestBlackoutEvent);
}
// Test aid: POKEBW2_TEST_GAME_CLEAR=TICK runs the ending (Hall of Fame, credits, the save that follows) from the field
// once that game tick has passed.
static bool TestGameClear(Switch *self) {
    (void)self;
    GSYS_SetNowEvent(g_GameSystem, EventGameClear_Create(g_GameSystem, 0));
    return true;
}
// Test aid: POKEBW2_TEST_WARP=TICK:ZONE:WARP[,TICK:ZONE:WARP...] moves the player to a zone's numbered door from the
// field, each once its game tick has passed; TICK:ZONE:X:Z stands the player on a grid square of the zone instead.
static bool TestBattleAudit(Switch *self) {
    (void)self;
    static u16 audited = 0xffff;
    Field *field = GSYS_GetField(g_GameSystem);
    if (PcBoot_Ticks() > 1000 && audited != Field_GetPlayerStateZoneID(field)) {
        audited = Field_GetPlayerStateZoneID(field);
        PcBattleWorld_Audit();
    }
    return false;
}
static bool TestWarp(Switch *self) {
    static bool arriving;
    unsigned long long tick;
    int zone, first, second = -1;
    const char *next = self->next;
    Field *field = GSYS_GetField(g_GameSystem);
    if (arriving) {
        // The map change that takes a door's number is the one Fly uses, whose own event then sets up the field's
        // message layers as it lands; nothing lands here, so this does it.
        FieldG2D_Prepare3DSurface(field);
        arriving = false;
    }
    if (!next || SDL_sscanf(next, "%llu:%d:%d:%d", &tick, &zone, &first, &second) < 3 || PcBoot_Ticks() < tick)
        return false;
    // POKEBW2_TEST_SEASON=0..3 (spring to winter) sets the saved season before each warp, so that the map arrived
    // at loads in it; give POKEBW2_TEST_CLOCK the matching month, or the game sets it back from the clock.
    if (Value(SEASON))
        Season_Set(GSYS_GetGameData(g_GameSystem), (u16)SDL_clamp(Number(SEASON, 0), 0, 3));
    if (second < 0) {
        ZoneSpawnInfo spawn;
        SetupZoneSpawnInfoWarp(&spawn, (u16)zone, (u16)first, 0);
        GSYS_SetNowEvent(g_GameSystem, EventMapChange_CreateForFly(g_GameSystem, field, 0, &spawn, 0));
        arriving = true;
    } else {
        VecFx32 position = { (first * 16 + 8) * FX32_ONE, 0, (second * 16 + 8) * FX32_ONE };
        // POKEBW2_TEST_SURF=1 has the player arrive surfing: give a square of water
        if (Value(SURF)) {
            GameData *data = GSYS_GetGameData(g_GameSystem);
            PlayerState *state = GameData_GetPlayerState(data);
            state->exState = FLD_PLAYER_EXSTATE_SURF;
            FieldPlayerState_SetObjCode(state, FieldPlayer_GetObjCodeByExState(getTrainerGender(GetGameDataPlayerInfo(data)), FLD_PLAYER_EXSTATE_SURF));
        }
        GSYS_SetNowEvent(g_GameSystem, EventMapChange_CreateGridDefault(g_GameSystem, field, (u16)zone, &position, 0));
        arriving = true;
    }
    next = SDL_strchr(next, ',');
    self->next = next ? next + 1 : NULL;
    return false;
}
// Test aid: POKEBW2_TEST_FLY=TICK:ZONE flies the player to a zone from the field once that game tick has passed, to
// stand outdoors without playing there.
static bool TestFly(Switch *self) {
    const char *zone = SDL_strchr(self->value, ':');
    if (!zone)
        return false;
    GSYS_SetNowEvent(g_GameSystem, EventFly_CreateMapChangeEvent(g_GameSystem, GSYS_GetField(g_GameSystem),
                                                                 (u32)SDL_atoi(zone + 1)));
    return true;
}
// Test aid: POKEBW2_TEST_TALK="TICK:N[,TICK:N...]" starts, once each tick has passed and the field is idle, the
// conversation of the map's Nth actor that has one (counted from 0, the player left out), as walking up to them and
// pressing the confirming key would: for conversations with several people in view, each in turn.
static bool TestTalk(Switch *self) {
    const char *next = self->next;
    const char *index = next ? SDL_strchr(next, ':') : NULL;
    if (!index || PcBoot_Ticks() < SDL_strtoull(next, NULL, 10))
        return false;
    Field *field = GSYS_GetField(g_GameSystem);
    MMSys *actors = field && Field_CheckMapLoadFinished(field) ? Field_GetActorSystem(field) : NULL;
    if (!actors)
        return false;
    FieldActor *player = FindFieldActor(actors, ACTOR_UID_PLAYER), *actor = NULL;
    u32 cursor = 0, wanted = (u32)SDL_atoi(index + 1), seen = 0;
    while (NextActor(actors, &actor, &cursor)) {
        u32 script = FldAct_GetSCRID(actor);
        if (actor == player || FieldScript_CheckSCRID(script) != TRUE)
            continue;
        if (seen++ == wanted) {
            GSYS_SetNowEvent(g_GameSystem, CreatePlayerXActorScriptCall(g_GameSystem, field, script, player, actor, Field_GetHeapID(field)));
            SDL_Log("Test aid: talking to actor %u (script %u) at tick %llu", wanted, script, (unsigned long long)PcBoot_Ticks());
            break;
        }
    }
    next = SDL_strchr(index, ',');
    self->next = next ? next + 1 : NULL;
    return false;
}

// Test aid: POKEBW2_TEST_SCRIPT=TICK:ID[:WORDS][,...] runs the field script with that number (of the zone, or a global
// one) once each tick has passed and the field is idle. With WORDS, 16-bit hexadecimal numbers with spaces between,
// those are run in its place, with its messages: commands of the game's own field scripts and what each takes, by
// their numbers in EVCMD_TABLE, so that a screen opens as a script of the game opens it.
static bool TestScript(Switch *self) {
    static bool running;
    static u8 code[512];
    const char *next = self->next;
    if (running)
        SDL_Log("Test aid: script ended by tick %llu", (unsigned long long)PcBoot_Ticks());
    running = false;
    unsigned long long tick;
    unsigned id, word;
    int used = 0;
    if (!next || SDL_sscanf(next, "%llu:%u%n", &tick, &id, &used) != 2 || PcBoot_Ticks() < tick ||
        !Field_CheckMapLoadFinished(GSYS_GetField(g_GameSystem)))
        return false;
    next += used;
    GameEvent *event = EventScriptCall_Create(g_GameSystem, (u16)id, NULL, Field_GetHeapID(GSYS_GetField(g_GameSystem)));
    if (*next == ':') {
        u32 length = 0;
        next++;
        while (length + 4 < sizeof(code) && SDL_sscanf(next, "%x%n", &word, &used) == 1) {
            code[length++] = (u8)word;
            code[length++] = (u8)(word >> 8);
            next += used;
        }
        // The command that ends a script
        code[length++] = 2;
        code[length] = 0;
        VM_Jump(FieldScriptSupervisor_GetVM(ScriptWork_GetSupervisor(EventScriptCall_GetWork(event)), 0), code);
    }
    self->next = *next == ',' ? next + 1 : NULL;
    GSYS_SetNowEvent(g_GameSystem, event);
    SDL_Log("Test aid: script %u started at tick %llu", id, (unsigned long long)PcBoot_Ticks());
    running = true;
    return false;
}

static Switch switches[SWITCH_COUNT];
// Test aids for the short scenes with a message, each once its game tick has passed, from the field and for this run
// alone: POKEBW2_TEST_EVOLVE=TICK:FROM:INTO:LEVEL evolves the first Pokémon of the party after making it species FROM at
// that level with the moves of it (5:6:36 has a move to learn and no place for it), POKEBW2_TEST_HATCH=TICK makes it an
// Egg that hatches, and POKEBW2_TEST_CAUGHT=TICK[:MODE[:BOX[:SPECIES]]] registers it in the Pokédex as if it were caught (MODE 0 with
// its entry, 1 a species caught before; BOX 1 sends it to a Box; with a species it is made one first).
static bool TestScenes(Switch *self) {
    static EvolutionDemoParam evolution;
    static PokedexRegistrationParam caught;
    const bool evolve = self == &switches[EVOLVE], hatch = self == &switches[HATCH];
    unsigned long long tick;
    unsigned first = 0, second = 0, level = 0;
    if (SDL_sscanf(self->value, "%llu:%u:%u:%u", &tick, &first, &second, &level) < 1 || PcBoot_Ticks() < tick)
        return false;
    GameData *data = GSYS_GetGameData(g_GameSystem);
    PokeParty *party = GameData_GetParty(data);
    if (!PokeParty_GetPkmCount(party))
        return false;
    if (self->next) {
        // The field was left dark, as after a battle
        if (!hatch)
            GSYS_SetNowEvent(g_GameSystem, CallFieldMapEntranceInTransition(g_GameSystem, GSYS_GetField(g_GameSystem),
                                                                            FIELD_TRANSITION_FADE_BLACK, 0, 1, 0, 0));
        return true;
    }
    self->next = self->value;
    PartyPkm *lead = PokeParty_GetPkm(party, 0);
    if (hatch) {
        PokeParty_SetParam(lead, PKM_PARAM_IS_EGG, 1);
        PokeParty_SetParam(lead, PKM_PARAM_HAPPINESS, 0);
        GSYS_SetNowEvent(g_GameSystem, GameEvent_CreateOverlayDelegate(g_GameSystem, OVERLAY_ID(16), (GameEventProvider)EventEggDemo_Create, lead));
        return false;
    }
    if (evolve) {
        PokeParty_CreateTempPkm(lead, (u16)first, (u8)level, 0);
        PokeParty_SetDefaultMoves(lead);
        evolution = (EvolutionDemoParam){ .gameData = data, .party = party, .species = (u16)second, .canCancel = TRUE };
    } else {
        if (level)
            PokeParty_CreateTempPkm(lead, (u16)level, 20, 0);
        caught = (PokedexRegistrationParam){ .mode = first, .pkm = lead, .nationalDex = TRUE, .boxes = GameData_GetBoxSaveAccessor(data),
                                             .gameData = data };
        if (second) {
            MsgData *messages = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_BTL_SERVER_FLOW_TITLE, HEAPID_USER);
            caught.boxMessage = GFL_MsgDataLoadStrbufNew(messages, 0xb1); // kept to the end of the run
            GFL_MsgDataFree(messages);
        }
    }
    GSYS_SetNowEvent(g_GameSystem, EventFieldSubprocessCall_CreateWithCallback(
                                       g_GameSystem, GSYS_GetField(g_GameSystem), evolve ? OVERLAY_EVOLUTION_DEMO : OVERLAY_POKEDEX_REGISTRATION,
                                       evolve ? &EVOLUTION_DEMO_PROC_FUNCTIONS : &POKEDEX_REGISTRATION_PROC_FUNCTIONS,
                                       evolve ? (void *)&evolution : (void *)&caught, NULL, NULL));
    return false;
}

// Test aid: POKEBW2_TEST_RECORDS=N[:TEAMS] puts N Mails (20 at most) into the mailbox and TEAMS teams (or N, 15 at most)
// into the Hall of Fame, and the last of them as the team that finished the story. Papers, senders, sentences and the
// teams' sizes, species, forms of names and dates differ. Needs a party (POKEBW2_TEST_PARTY).
static bool AtRecordsTick(Switch *self) {
    self->at = 800;
    return true;
}
static bool TestRecords(Switch *self) {
    const char *value = self->value;
    const int mails = SDL_atoi(value), teams = SDL_strchr(value, ':') ? SDL_atoi(SDL_strchr(value, ':') + 1) : mails;
    GameData *data = GSYS_GetGameData(g_GameSystem);
    static const char *const names[] = { "Hilbert", "Bianca", "WWWWWWW", "Io", "Cheren" };
    for (int i = 0; i < SDL_min(mails, MAIL_COUNT); i++) {
        u16 name[8];
        for (u32 c = 0; c < SDL_arraysize(name); c++)
            name[c] = c <= SDL_strlen(names[i % 5]) && names[i % 5][c] ? (u16)names[i % 5][c] : 0xffff;
        MailData *mail = CreateMailData(HEAPID_USER);
        MailData_InitForPlayer(mail, i % MAIL_DESIGN_COUNT, 0, data);
        MailData_SetTrainerName(mail, name);
        mail->trainerGender = i & 1;
        for (u32 line = 0; line < SDL_arraysize(mail->message); line++) {
            PMSData sentence;
            PMSData_InitWithSentence(&sentence, line, (i * 3 + line) % PMSData_GetSentenceCount(line));
            // Every third Mail's second word is one of the pictures
            sentence.words[0] = (u16)(20 + i * 40);
            sentence.words[1] = (u16)(i % 3 ? 60 + i * 30 : (1 << PMS_WORD_NUMBER_SHIFT) | (i + 1));
            if (i != 4 || line != 1)
                MailData_SetMessage(mail, &sentence, line);
        }
        if (i % 4)
            MailData_SetStampWord(mail, (u16)(100 + i * 20));
        MailBox_SetMail(MailBox_GetFromGameData(data), 0, i, mail);
        GFL_HeapFree(mail);
    }
    if (!teams)
        return true;
    static const u16 species[] = { SPECIES_SERPERIOR, SPECIES_WAILORD,   SPECIES_JOLTIK,  SPECIES_HYDREIGON,
                                   SPECIES_NIDORAN_F, SPECIES_FERROTHORN, SPECIES_LUCARIO, SPECIES_CHANDELURE };
    SaveControl *save = GameData_GetSaveControl(data);
    SaveControl_OpenExtraBlock(save, SAVE_EXTRA_ID_HALL_OF_FAME, HEAPID_USER);
    HallOfFameSave *hallOfFame = getAddressOfExtraSaveBlk(save, SAVE_EXTRA_ID_HALL_OF_FAME, 0);
    for (int i = 0; i < SDL_min(teams, HALL_OF_FAME_TEAMS); i++) {
        HallOfFameTeam *team = &hallOfFame->teams[hallOfFame->next];
        HallOfFameSave_AddTeam(hallOfFame, GameData_GetParty(data), &(RTCDate){ 26 + i / 12, i % 12 + 1, 2 * i + 1, 0 }, HEAPID_USER);
        // The newest is whole, the one before it has five, and so on
        const int count = 6 - (teams - 1 - i) % 6;
        for (int slot = 0; slot < HALL_OF_FAME_TEAM_SIZE; slot++) {
            HallOfFameSavePokemon *pokemon = &team->pokemon[slot];
            if (slot >= count)
                pokemon->species = 0;
            else {
                pokemon->species = species[(i + slot) % SDL_arraysize(species)];
                pokemon->level = (u8)(100 - 9 * slot);
                pokemon->sex = slot % 3;
                for (u32 c = 0; c < SDL_arraysize(pokemon->trainerName); c++)
                    pokemon->trainerName[c] = c < 7 ? 'W' : 0xffff;
                for (u32 c = 0; slot == 1 && c < SDL_arraysize(pokemon->nickname); c++)
                    pokemon->nickname[c] = c < 10 ? 'W' : 0xffff;
                for (u32 move = 0; move < 4; move++)
                    pokemon->moves[move] = (u16)(slot == 2 && move > 1 ? 0 : 130 * move + 17 * slot + i + 1);
            }
        }
        *GameData_GetHallOfFameTeam(data) = *team;
    }
    hallOfFame->count += 1000;
    SaveControl_StartExtraSave(save, SAVE_EXTRA_ID_HALL_OF_FAME);
    for (u32 step = 0, state = 0; step < 100000 && state != 2 && state != 3; step++)
        state = SaveControl_ContinueExtraSave(save, SAVE_EXTRA_ID_HALL_OF_FAME);
    freeIntermediateSaveExtraBlksAfterLoad(save, SAVE_EXTRA_ID_HALL_OF_FAME);
    return true;
}

static Switch switches[SWITCH_COUNT] = {
    [REPLAY] = { .name = "POKEBW2_INPUT_REPLAY", .read = AsFile },
    [RECORDS] = { .name = "POKEBW2_TEST_RECORDS", .read = AtRecordsTick, .when = FIELD_IDLE, .act = TestRecords },
    [EVOLVE] = { .name = "POKEBW2_TEST_EVOLVE", .when = MAP_IDLE, .act = TestScenes },
    [HATCH] = { .name = "POKEBW2_TEST_HATCH", .when = MAP_IDLE, .act = TestScenes },
    [CAUGHT] = { .name = "POKEBW2_TEST_CAUGHT", .when = MAP_IDLE, .act = TestScenes },
    [SCRIPT] = { .name = "POKEBW2_TEST_SCRIPT", .read = AsList, .when = FIELD_IDLE, .act = TestScript },
    [CRASH] = { .name = "POKEBW2_TEST_CRASH", .read = AtTick, .when = ANYTIME, .act = TestCrash },
    [FATAL] = { .name = "POKEBW2_TEST_FATAL", .read = AtTick, .when = ANYTIME, .act = TestFatal },
    [SCREEN] = { .name = "POKEBW2_TEST_SCREEN", .when = FIELD_IDLE, .act = TestScreen },
    [TALK] = { .name = "POKEBW2_TEST_TALK", .read = AsList, .when = FIELD_IDLE, .act = TestTalk },
    [BATTLE_AUDIT] = { .name = "POKEBW2_TEST_BATTLE_AUDIT", .when = MAP_IDLE, .act = TestBattleAudit },
    [WARP] = { .name = "POKEBW2_TEST_WARP", .read = AsList, .when = MAP_IDLE, .act = TestWarp },
    [SEASON] = { .name = "POKEBW2_TEST_SEASON" },
    [SURF] = { .name = "POKEBW2_TEST_SURF" },
    [FLY] = { .name = "POKEBW2_TEST_FLY", .read = AtTick, .when = FIELD_IDLE, .act = TestFly },
    [WILD_BATTLE] = { .name = "POKEBW2_TEST_WILD_BATTLE", .read = AtTick, .when = MAP_IDLE, .act = TestWildBattle },
    [TRAINER_BATTLE] = { .name = "POKEBW2_TEST_TRAINER_BATTLE" },
    [TRAINER] = { .name = "POKEBW2_TEST_TRAINER" },
    [LEVEL_UP] = { .name = "POKEBW2_TEST_LEVEL_UP" },
    [MOVE] = { .name = "POKEBW2_TEST_MOVE" },
    [ABILITY] = { .name = "POKEBW2_TEST_ABILITY" },
    [WILD_LEVEL] = { .name = "POKEBW2_TEST_WILD_LEVEL" },
    [WILD_SPECIES] = { .name = "POKEBW2_TEST_WILD_SPECIES" },
    [BALL] = { .name = "POKEBW2_TEST_BALL", .when = ANYTIME, .act = TestBall },
    [EVENTS] = { .name = "POKEBW2_TEST_EVENTS", .read = AsFile, .when = ANYTIME, .act = TestEvents },
    [FULL_MENU] = { .name = "POKEBW2_TEST_FULL_MENU", .when = IN_FIELD, .act = TestFullMenu },
    [PARTY] = { .name = "POKEBW2_TEST_PARTY" },
    [FULL_BAG] = { .name = "POKEBW2_TEST_FULL_BAG" },
    [CGEAR] = { .name = "POKEBW2_TEST_CGEAR" },
    [STARTER] = { .name = "POKEBW2_TEST_STARTER", .read = AtTick, .when = FIELD_IDLE, .act = TestStarter },
    [NICKNAME] = { .name = "POKEBW2_TEST_NICKNAME", .read = AtTick, .when = FIELD_IDLE, .act = TestNickname },
    [YESNO] = { .name = "POKEBW2_TEST_YESNO", .read = AtTick, .when = FIELD_IDLE, .act = TestYesNo },
    [CHOICES] = { .name = "POKEBW2_TEST_CHOICES" },
    [CHOICES_AWKWARD] = { .name = "POKEBW2_TEST_CHOICES_AWKWARD" },
    [CHOICES_SPEECH] = { .name = "POKEBW2_TEST_CHOICES_SPEECH" },
    [SYSMSG] = { .name = "POKEBW2_TEST_SYSMSG", .read = AtTick, .when = FIELD_IDLE, .act = TestSysMsg },
    [SYSMSG_COLOURS] = { .name = "POKEBW2_TEST_SYSMSG_COLOURS" },
    [SIGN] = { .name = "POKEBW2_TEST_SIGN", .read = AtTick, .when = FIELD_IDLE, .act = TestSign },
    [CALL] = { .name = "POKEBW2_TEST_CALL", .read = AtTick, .when = FIELD_IDLE, .act = TestCall },
    [CALL_EGG] = { .name = "POKEBW2_TEST_CALL_EGG" },
    [CALL_PARTY] = { .name = "POKEBW2_TEST_CALL_PARTY" },
    [MAP] = { .name = "POKEBW2_TEST_MAP", .read = AtTick, .when = FIELD_IDLE, .act = TestMap },
    [FILM] = { .name = "POKEBW2_TEST_FILM", .read = AtTick, .when = FIELD_IDLE, .act = TestFilm },
    [MEDALS] = { .name = "POKEBW2_TEST_MEDALS", .read = AtTick, .when = FIELD_IDLE, .act = TestMedals },
    [MEDALS_KEEP] = { .name = "POKEBW2_TEST_MEDALS_KEEP" },
    [MEDALS_VIEWER] = { .name = "POKEBW2_TEST_MEDALS_VIEWER" },
    [SHOP] = { .name = "POKEBW2_TEST_SHOP", .read = AtTick, .when = FIELD_IDLE, .act = TestShop },
    [BOX] = { .name = "POKEBW2_TEST_BOX", .read = AtTick, .when = FIELD_IDLE, .act = TestBox },
    [BOX_FILL] = { .name = "POKEBW2_TEST_BOX_FILL" },
    [BOX_MODE] = { .name = "POKEBW2_TEST_BOX_MODE" },
    [BOX_LEDGER] = { .name = "POKEBW2_TEST_BOX_LEDGER" },
    [BOX_CLOSED] = { .name = "POKEBW2_TEST_BOX_LEDGER", .when = ANYTIME, .act = TestBoxClosed },
    [GAME_CLEAR] = { .name = "POKEBW2_TEST_GAME_CLEAR", .read = AtTick, .when = FIELD_IDLE, .act = TestGameClear },
    [BLACKOUT] = { .name = "POKEBW2_TEST_BLACKOUT", .read = AtTick, .when = FIELD_IDLE, .act = TestBlackout },
};

static const char *Value(int which) {
    return switches[which].value;
}
static int Number(int which, int unset) {
    return Value(which) ? SDL_atoi(Value(which)) : unset;
}

bool PcBootTest_Start(void) {
    for (u32 i = 0; i < SWITCH_COUNT; i++) {
        Switch *self = &switches[i];
        self->value = SDL_getenv(self->name);
        if (self->value && self->read && !self->read(self)) {
            // A replay that cannot be read stops the game's start; any other switch is left out
            if (i == REPLAY)
                return false;
            self->value = NULL;
        }
    }
    return true;
}

static bool Ready(int when) {
    if (when == ANYTIME)
        return true;
    if (GCTX_ProcMgrCurrentFunctions() != &FIELDMAP_PROC_FUNCS || !g_GameSystem)
        return false;
    if (when == IN_FIELD)
        return true;
    Field *field = GSYS_GetField(g_GameSystem);
    return !GSYS_CheckNowEvent(g_GameSystem) && (when == FIELD_IDLE || (field && Field_CheckMapLoadFinished(field)));
}

// In the table's order, each seeing the event that one before it has started
void PcBootTest_Update(void) {
    for (u32 i = 0; i < SWITCH_COUNT; i++) {
        Switch *self = &switches[i];
        if (self->value && self->act && !self->done && PcBoot_Ticks() >= self->at && Ready(self->when))
            self->done = self->act(self);
    }
}

// Test aid: POKEBW2_INPUT_REPLAY=FILE holds the buttons of its lines of TICK MASK, each until the next line's tick;
// with the last line's tick the player has the pad back.
bool PcBootTest_Replay(u16 *keys) {
    static u64 due;
    static u16 held, following;
    Switch *replay = &switches[REPLAY];
    const char *cursor = replay->next;
    while (cursor && PcBoot_Ticks() >= due) {
        held = following;
        if (!*cursor) {
            cursor = NULL;
            break;
        }
        int consumed = 0;
        unsigned long long tick;
        unsigned mask;
        if (SDL_sscanf(cursor, "%llu %x%n", &tick, &mask, &consumed) != 2 || !consumed || tick < due || mask > 0xfff)
            GFL_DebugAssertFailEx(__FILE__, __LINE__, "Invalid input replay entry");
        cursor += consumed;
        while (*cursor == '\n' || *cursor == '\r' || *cursor == ' ')
            cursor++;
        due = tick;
        following = (u16)mask;
    }
    replay->next = cursor;
    *keys = held;
    return cursor != NULL;
}

void PcBootTest_Stop(void) {
    for (u32 i = 0; i < SWITCH_COUNT; i++) {
        SDL_free(switches[i].file);
        switches[i] = (Switch){ .name = switches[i].name, .read = switches[i].read, .when = switches[i].when, .act = switches[i].act };
    }
}
