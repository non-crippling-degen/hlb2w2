#include "glyph.h"
#include "dialogue_text.h"
#include "save/box.h"
#include "app/local_tvt/local_tvt_common.h"
#include "save/hollow_rival_savedata.h"
#include "field/player_state.h"
#include "constants/arc.h"
#include "constants/text_banks.h"
#include "gfl/msg.h"
#include "gfl/str.h"
#include "ui_space.h"
#include "boot.h"
#include "start_ui.h"
#include "box_ui.h"
#include "app/bag.h"
#include "app/boot_screens.h"
#include "app/box2.h"
#include "app/cdemo.h"
#include "app/config_panel.h"
#include "app/demo3d.h"
#include "app/event_battle_return.h"
#include "app/game_start.h"
#include "app/name_entry.h"
#include "app/pms_select.h"
#include "app/pokedex.h"
#include "app/pokedex_list.h"
#include "app/pokedex_registration.h"
#include "app/pokelist.h"
#include "app/psel.h"
#include "app/start_menu.h"
#include "app/title.h"
#include "app/townmap.h"
#include "app/local_tvt/local_tvt_util.h"
#include "app/xtransceiver.h"
#include "audio.h"
#include "battle_world/world.h"
#include "battle/battle_proc.h"
#include "battle/trainer_data.h"
#include "constants/battle.h"
#include "battle_ui.h"
#include "constants/flags.h"
#include "constants/items.h"
#include "constants/pokemon.h"
#include "constants/species.h"
#include "demo/evolution_demo.h"
#include "demo/intro.h"
#include "dex_ui.h"
#include "field/encounter.h"
#include "field/event_battle.h"
#include "field/event_battle_lose.h"
#include "field/event_game_clear.h"
#include "field/event_season_banner.h"
#include "field/field.h"
#include "field/field_event.h"
#include "field/subscreen.h"
#include "field/field_3dci.h"
#include "field/field_menu.h"
#include "field/mailsys.h"
#include "field/scrcmd_shop.h"
#include "field/trcard_sys.h"
#include "filesystem.h"
#include "gfl/arc.h"
#include "gfl/bg_sys.h"
#include "gfl/fade.h"
#include "gfl/g3d.h"
#include "gfl/key.h"
#include "gfl/net.h"
#include "gfl/overlay.h"
#include "gfl/proc.h"
#include "gfl/rtc_cache.h"
#include "gfl/sound.h"
#include "gfl/std.h"
#include "gfl/tcb.h"
#include "gfl/touchpanel.h"
#include "gfl/ui.h"
#include "gx_backend.h"
#include "menu_ui.h"
#include "naming_ui.h"
#include "overlay_ui.h"
#include "nitro/host_gx.h"
#include "nitro/os.h"
#include "nnsys/gfd.h"
#include "party_ui.h"
#include "pml/personal.h"
#include "pml/poke_party.h"
#include "pml/species_names.h"
#include "save.h"
#include "save/bag.h"
#include "save/c_gear_savedata.h"
#include "save/config.h"
#include "save/event_work.h"
#include "save/high_link.h"
#include "save/player_info.h"
#include "save/pokedex_savedata.h"
#include "settings.h"
#include "system/season.h"
#include "field/event_mapchange.h"
#include "side_fill.h"
#include "field/event_fly.h"
#include "demo/hall_of_fame_demo.h"
#include "demo/staff_roll.h"
#include "demo/the_end.h"
#include "system/boot_proc.h"
#include "system/brightness.h"
#include "system/game_beacon.h"
#include "system/game_system.h"
#include "system/gfl_use.h"
#include "system/printsys.h"
#include "system/wipe.h"
#include "timing.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "xtransceiver_ui.h"
#include <SDL3/SDL.h>

static GameProcManager *manager;
static char *paths[308];
static SystemUI input;
static bool mouseHeld, touchPressed, tapped;
static u32 tapX, tapY;
static bool completed;
u32 PcOsIrqCheck;
u32 PcOsVBlankCount;
static u64 ticks;
static bool traceDex;
static Uint64 dexOpenTime, dexOpenTick;
static char *replayData;
static const char *replayCursor;
static unsigned long long replayFrame;
static unsigned replayKeys, replayNextKeys;
static TCBManager *vblank, *hblank;
static NNSGfdVramTransferTask vramTransfers[48];
static PcGxVertex *fieldVertices;
static u32 fieldVertexCount;
static u32 fieldVertexCapacity;
static u32 fieldSparseFrames;
static u32 fieldCaptureGrace;
static bool fieldCaptureWasActive;
static u16 pendingBackKeys;

// Test aid: a touch held on the lower screen by the event script's d and u lines
static bool testTouch;
static unsigned testTouchX, testTouchY;

bool PcBoot_Start(const char *root, PcBootEntry entry) {
    ticks = 0;
    pendingBackKeys = 0;
    traceDex = SDL_getenv("POKEBW2_TRACE_DEX") != NULL;
    dexOpenTime = 0;
    PcOsVBlankCount = 0;
    input.frameCount = 0;
    PcFs_SetRoot(root);
    NNS_GfdInitVramTransferManager(vramTransfers, SDL_arraysize(vramTransfers));
    const char *replayPath = SDL_getenv("POKEBW2_INPUT_REPLAY");
    if (replayPath) {
        replayData = SDL_LoadFile(replayPath, NULL);
        if (!replayData)
            return false;
        replayCursor = replayData;
        replayFrame = 0;
        replayKeys = replayNextKeys = 0;
    }
    GFL_HeapCreateChild(HEAPID_SYSTEM, HEAPID_USER, 0x1a3e00);
    initTableArea(HEAPID_SYSTEM);
    input.keypad = GFL_HIDCreateKeypadManager(HEAPID_SYSTEM);
    input.updateRate = PC_GAME_HZ;
    for (unsigned i = 0; i < SDL_arraysize(paths); i++) {
        if (SDL_asprintf(&paths[i], "a/%u/%u/%u", i / 100, (i / 10) % 10, i % 10) < 0)
            return false;
    }
    GFL_ArcSysInit((const char **)paths, SDL_arraysize(paths));
    PML_SpeciesNamesResidentInit(HEAPID_SYSTEM);
    PML_PersonalInit(HEAPID_SYSTEM);
    GFL_FadeCreate(HEAPID_SYSTEM);
    GFL_TextRndInit(HEAPID_SYSTEM);
    RTCCache_Init();
    GFL_NetHeapInit();
    GFL_NetErrInit(HEAPID_NET);
    initKeyBlk();
    GameBeaconSys_Create(HEAPID_USER);
    PassPower_Init();
    if (!PcAudio_Init(root))
        return false;
    vblank =
        GFL_TCBMgrCreate(32, GFL_HeapAllocate(HEAPID_SYSTEM, GFL_TCBMgrCalcAllocSize(32), TRUE, __FILE__, __LINE__));
    hblank =
        GFL_TCBMgrCreate(32, GFL_HeapAllocate(HEAPID_SYSTEM, GFL_TCBMgrCalcAllocSize(32), TRUE, __FILE__, __LINE__));
    GCTX_ProcMgrInit(HEAPID_SYSTEM);
    manager = GCTX_ProcMgrGet();
    completed = false;
    if (entry >= PC_BOOT_MENU && !PcSave_Init())
        return false;
    const GameProcFunctions *process = entry == PC_BOOT_NEW_GAME ? &NEW_GAME_PROC_FUNCTIONS
                                       : entry == PC_BOOT_MENU   ? &START_MENU_PROC_FUNCTIONS
                                       : entry == PC_BOOT_TITLE  ? &TITLE_PROC_FUNCTIONS
                                                                 : &EVENT_TITLE_FUNCS;
    QueueGameProc(manager, OVERLAY_NONE, process, NULL);
    return true;
}
// Test aid: POKEBW2_TEST_WILD_BATTLE=TICK starts a wild battle from the field once that game tick has passed,
// lending the player a Pokémon if the party is empty.
static void TestWildBattle(void) {
    static bool parsed, done, returned;
    static u64 at;
    if (!parsed) {
        const char *value = SDL_getenv("POKEBW2_TEST_WILD_BATTLE");
        at = value ? SDL_strtoull(value, NULL, 10) : 0;
        parsed = true;
    }
    if (returned || !at || ticks < at || GCTX_ProcMgrCurrentFunctions() != &FIELDMAP_PROC_FUNCS || !g_GameSystem)
        return;
    Field *field = GSYS_GetField(g_GameSystem);
    if (!field || !Field_CheckMapLoadFinished(field) || GSYS_CheckNowEvent(g_GameSystem))
        return;
    if (done) {
        // A script fades the field back in after a battle it called; do the same here.
        GSYS_SetNowEvent(g_GameSystem,
                         CallFieldMapEntranceInTransition(g_GameSystem, field, FIELD_TRANSITION_FADE_BLACK, 0, 1, 0, 0));
        returned = true;
        return;
    }
    // POKEBW2_TEST_TRAINER_BATTLE=STYLE (0 single, 1 double, 2 triple, 3 rotation) makes it a battle of that style
    // against the first trainer with enough Pokémon, with three of the player's own.
    const char *styleValue = SDL_getenv("POKEBW2_TEST_TRAINER_BATTLE");
    PokeParty *party = GameData_GetParty(GSYS_GetGameData(g_GameSystem));
    static const u16 lent[] = { SPECIES_SNIVY, SPECIES_TEPIG, SPECIES_OSHAWOTT };
    // POKEBW2_TEST_LEVEL_UP=A[:B[:NAME]] lends a Snivy at level A, one point of experience short of the next, and
    // with B a Tepig at level B behind it that holds an Exp. Share; NAME is the Snivy's nickname.
    const char *levelUp = SDL_getenv("POKEBW2_TEST_LEVEL_UP");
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
    for (u32 i = PokeParty_GetPkmCount(party); i < (styleValue ? SDL_arraysize(lent) : 1u); i++) {
        PartyPkm *pkm = GFL_HeapAllocate(HEAPID_USER, PokeParty_GetPkmRawSize(), TRUE, __FILE__, __LINE__);
        PokeParty_CreateTempPkm(pkm, lent[i], styleValue ? 20 : 5, 0);
        PokeParty_SetDefaultMoves(pkm);
        PokeParty_AddPkm(party, pkm);
        GFL_HeapFree(pkm);
    }
    if (styleValue) {
        u32 style = SDL_strtoul(styleValue, NULL, 10), trainer = 1;
        u32 needed = style == BTL_STYLE_SINGLE ? 1 : style == BTL_STYLE_DOUBLE ? 2 : 3;
        while (trainer < 300 && TrainerData_GetParam(trainer, TRAINER_PARAM_POKE_COUNT) < needed)
            trainer++;
        GSYS_SetNowEvent(g_GameSystem, EventTrainerBattleCall_Create(g_GameSystem, field, style, 0, trainer, 0, 1));
        SDL_Log("Test aid: style %u battle against trainer %u", style, trainer);
    } else {
        // POKEBW2_TEST_WILD_LEVEL=N sets the wild Pokémon's level, to lose to it.
        const char *level = SDL_getenv("POKEBW2_TEST_WILD_LEVEL");
        GSYS_SetNowEvent(g_GameSystem, EventWildBattleCall_CreateStatic(Field_GetEncountSystem(field), SPECIES_PATRAT,
                                                                        level ? (u8)SDL_atoi(level) : 3, 0, 0));
    }
    done = true;
    SDL_Log("Test aid: wild battle started at tick %llu", (unsigned long long)ticks);
}
// Test aid: POKEBW2_TEST_FULL_MENU=1 gives a new game the field menu's Pokémon and Pokédex entries and a few items,
// lending the player a Pokémon if the party is empty.
static void TestFullMenu(void) {
    static bool done;
    if (done || !SDL_getenv("POKEBW2_TEST_FULL_MENU") || GCTX_ProcMgrCurrentFunctions() != &FIELDMAP_PROC_FUNCS ||
        !g_GameSystem)
        return;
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
    const char *partyValue = SDL_getenv("POKEBW2_TEST_PARTY");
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
    // POKEBW2_TEST_CGEAR=1 also gives the player a C-Gear; 2 turns its communications on as well.
    if (SDL_getenv("POKEBW2_TEST_CGEAR")) {
        CGearSettings_SetOn(CGearSettings_GetFromGameData(data), 1);
        if (SDL_atoi(SDL_getenv("POKEBW2_TEST_CGEAR")) > 1)
            GSYS_SetCGearOn(g_GameSystem, TRUE);
    }
    EventWork_FlagSet(GameData_GetEventWork(data), EVENT_FLAG_0x0961);
    EventWork_FlagSet(GameData_GetEventWork(data), EVENT_FLAG_0x0962);
    done = true;
}
// Test aid: POKEBW2_TEST_EVENTS=FILE posts keyboard and mouse events as game ticks pass. Each line is "TICK k KEY" (a
// key by its SDL name, pressed and released), "TICK m X Y" (a left click, in window coordinates), "TICK w DY" (the
// wheel) or "TICK t TEXT" (typed).
static void TestEvents(void) {
    static char *data;
    static const char *cursor;
    static char typed[64];
    static bool loaded;
    if (!loaded) {
        const char *path = SDL_getenv("POKEBW2_TEST_EVENTS");
        cursor = data = path ? SDL_LoadFile(path, NULL) : NULL;
        loaded = true;
    }
    while (cursor && *cursor) {
        unsigned long long at;
        char kind;
        int consumed = 0;
        if (SDL_sscanf(cursor, "%llu %c%n", &at, &kind, &consumed) != 2)
            GFL_DebugAssertFailEx(__FILE__, __LINE__, "Invalid test event entry");
        if (at > ticks)
            return;
        const char *rest = cursor + consumed;
        while (*rest == ' ')
            rest++;
        const char *end = SDL_strchr(rest, '\n');
        size_t length = end ? (size_t)(end - rest) : SDL_strlen(rest);
        char text[64];
        SDL_strlcpy(text, rest, SDL_min(length + 1, sizeof(text)));
        SDL_Event event = { 0 };
        if (kind == 'k') {
            event.type = SDL_EVENT_KEY_DOWN;
            event.key.scancode = SDL_GetScancodeFromName(text);
            event.key.key = SDL_GetKeyFromScancode(event.key.scancode, SDL_KMOD_NONE, false);
            event.key.down = true;
            SDL_PushEvent(&event);
            event.type = SDL_EVENT_KEY_UP;
            event.key.down = false;
            SDL_PushEvent(&event);
        } else if (kind == 'w') {
            event.type = SDL_EVENT_MOUSE_WHEEL;
            event.wheel.y = (float)SDL_atof(text);
            SDL_PushEvent(&event);
        } else if (kind == 'd') {
            // A touch held on the lower screen, in its own pixels, until a 'u'
            SDL_sscanf(text, "%u %u", &testTouchX, &testTouchY);
            testTouch = true;
        } else if (kind == 'u') {
            testTouch = false;
        } else if (kind == 'm') {
            event.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
            event.button.button = SDL_BUTTON_LEFT;
            event.button.down = true;
            SDL_sscanf(text, "%f %f", &event.button.x, &event.button.y);
            SDL_PushEvent(&event);
            event.type = SDL_EVENT_MOUSE_BUTTON_UP;
            event.button.down = false;
            SDL_PushEvent(&event);
        } else {
            SDL_strlcpy(typed, text, sizeof(typed));
            event.type = SDL_EVENT_TEXT_INPUT;
            event.text.text = typed;
            SDL_PushEvent(&event);
        }
        SDL_Log("Test aid: event %c %s at tick %llu", kind, text, (unsigned long long)ticks);
        cursor = end ? end + 1 : NULL;
    }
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
static void TestNickname(void) {
    static bool done;
    const char *value = SDL_getenv("POKEBW2_TEST_NICKNAME");
    if (done || !value || ticks < SDL_strtoull(value, NULL, 10) ||
        GCTX_ProcMgrCurrentFunctions() != &FIELDMAP_PROC_FUNCS || !g_GameSystem || GSYS_CheckNowEvent(g_GameSystem))
        return;
    PokeParty *party = GameData_GetParty(GSYS_GetGameData(g_GameSystem));
    if (!party || !PokeParty_GetPkmCount(party))
        return;
    NameEntryParam *param = setupPokemonNameEntry(HEAPID_USER, PokeParty_GetPkm(party, 0), 10, NULL, NULL);
    GSYS_SetNowEvent(g_GameSystem, EventFieldSubprocessTransition_Create(g_GameSystem, GSYS_GetField(g_GameSystem),
                                                                         OVERLAY_ID(280), &NAME_ENTRY_PROC_FUNCTIONS, param));
    done = true;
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
        if (SDL_getenv("POKEBW2_TEST_SYSMSG_COLOURS")) {
            static const char *const parts[] = { " Red words", " then blue words", " then plain again " };
            for (u16 part = 0; part < 3; part++) {
                const u16 colour = part == 2 ? 0xff : part + 1;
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
static void TestSign(void) {
    static bool done;
    const char *value = SDL_getenv("POKEBW2_TEST_SIGN");
    if (done || !value || ticks < SDL_strtoull(value, NULL, 10) ||
        GCTX_ProcMgrCurrentFunctions() != &FIELDMAP_PROC_FUNCS || !g_GameSystem || GSYS_CheckNowEvent(g_GameSystem))
        return;
    GSYS_SetNowEvent(g_GameSystem, GameEvent_Create(g_GameSystem, NULL, TestSignEvent, 0));
    done = true;
}
static void TestSysMsg(void) {
    static bool done;
    const char *value = SDL_getenv("POKEBW2_TEST_SYSMSG");
    if (done || !value || ticks < SDL_strtoull(value, NULL, 10) ||
        GCTX_ProcMgrCurrentFunctions() != &FIELDMAP_PROC_FUNCS || !g_GameSystem || GSYS_CheckNowEvent(g_GameSystem))
        return;
    GSYS_SetNowEvent(g_GameSystem, GameEvent_Create(g_GameSystem, NULL, TestSysMsgEvent, 0));
    done = true;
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
        if (SDL_getenv("POKEBW2_TEST_CHOICES_SPEECH")) {
            MsgData *bank = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ITEM_DESCRIPTIONS, HEAPID_USER);
            text = GFL_MsgDataLoadStrbufNew(bank, 17);
            GFL_MsgDataFree(bank);
            window = MsgBGPrinter_CreateBottomSysWin(messages, NULL);
            MsgBGPrinter_SysWinPrintStr(window, 0, 0, text);
        }
        // POKEBW2_TEST_CHOICES=N asks with N answers in place of the two
        const char *choices = SDL_getenv("POKEBW2_TEST_CHOICES");
        menu = choices ? MsgBGPrinter_CreateTestMenu(messages, (u32)SDL_atoi(choices), SDL_getenv("POKEBW2_TEST_CHOICES_AWKWARD") != NULL) : MsgBGPrinter_CreateYesNoMenu(messages, 0);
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
static void TestYesNo(void) {
    static bool done;
    const char *value = SDL_getenv("POKEBW2_TEST_YESNO");
    if (done || !value || ticks < SDL_strtoull(value, NULL, 10) ||
        GCTX_ProcMgrCurrentFunctions() != &FIELDMAP_PROC_FUNCS || !g_GameSystem || GSYS_CheckNowEvent(g_GameSystem))
        return;
    GSYS_SetNowEvent(g_GameSystem, GameEvent_Create(g_GameSystem, NULL, TestYesNoEvent, 0));
    done = true;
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
static void TestBoxClosed(void) {
    static bool seenOut;
    if (!testBoxOpened || !g_GameSystem)
        return;
    bool field = GCTX_ProcMgrCurrentFunctions() == &FIELDMAP_PROC_FUNCS;
    seenOut |= !field;
    if (seenOut && field && !GSYS_CheckNowEvent(g_GameSystem)) {
        BoxLedger("after");
        testBoxOpened = false;
    }
}
static void TestShop(void) {
    static bool done;
    const char *shop = SDL_getenv("POKEBW2_TEST_SHOP"), *box = SDL_getenv("POKEBW2_TEST_BOX");
    const char *value = shop ? shop : box;
    if (done || !value || ticks < SDL_strtoull(value, NULL, 10) ||
        GCTX_ProcMgrCurrentFunctions() != &FIELDMAP_PROC_FUNCS || !g_GameSystem || GSYS_CheckNowEvent(g_GameSystem))
        return;
    done = true;
    if (shop) {
        GSYS_SetNowEvent(g_GameSystem, GameEvent_Create(g_GameSystem, NULL, TestShopEvent, 0));
        return;
    }
    static Box2Param param;
    GameData *gameData = GSYS_GetGameData(g_GameSystem);
    BoxFill(SDL_getenv("POKEBW2_TEST_BOX_FILL"));
    if (SDL_getenv("POKEBW2_TEST_BOX_LEDGER")) {
        BoxLedger("before");
        testBoxOpened = true;
    }
    // POKEBW2_TEST_BOX_MODE=N opens it another way (0 deposit, 1 withdraw, 2 move, 3 items, 4 Battle Box)
    const char *mode = SDL_getenv("POKEBW2_TEST_BOX_MODE");
    param = (Box2Param){ .gameData = gameData,
                         .boxes = GameData_GetBoxSaveAccessor(gameData),
                         .party = GameData_GetParty(gameData),
                         .bag = GameData_GetBag(gameData),
                         .playerInfo = GetGameDataPlayerInfo(gameData),
                         .trainerData = getTrainerDataBlkAddress(GameData_GetSaveControl(gameData)),
                         .mode = mode ? (u32)SDL_atoi(mode) : BOX2_MODE_MOVE_POKEMON };
    Field *field = GSYS_GetField(g_GameSystem);
    GSYS_SetNowEvent(g_GameSystem, EventFieldSubprocessCall_CreateWithCallback(
                                       g_GameSystem, field, OVERLAY_BOX2, GAME_PROC_REFERENCE(BOX2_PROC_FUNCTIONS),
                                       &param, NULL, NULL));
}
// Test aids: POKEBW2_TEST_CALL=TICK opens the Xtransceiver from the field as its menu entry does, and
// POKEBW2_TEST_MAP=TICK the Town Map, to look at.
static void TestCallMap(void) {
    static bool done;
    const char *call = SDL_getenv("POKEBW2_TEST_CALL"), *map = SDL_getenv("POKEBW2_TEST_MAP");
    const char *value = call ? call : map;
    if (done || !value || ticks < SDL_strtoull(value, NULL, 10) ||
        GCTX_ProcMgrCurrentFunctions() != &FIELDMAP_PROC_FUNCS || !g_GameSystem || GSYS_CheckNowEvent(g_GameSystem))
        return;
    done = true;
    Field *field = GSYS_GetField(g_GameSystem);
    if (call) {
        static LocalTvtParam param;
        // The scratch save has nobody to call yet: for this run alone, the four people the game lists are made
        // callable, as its own story does with the same flags. Nothing is written to the save file.
        HollowRivalSave *contacts = getHollow_RivalBlk(GameData_GetSaveControl(GSYS_GetGameData(g_GameSystem)));
        for (u16 person = LOCAL_TVT_CALL_DOCTOR; person <= LOCAL_TVT_CALL_MOTHER; person++)
            HollowRivalSave_SetFlag(contacts, person, 1);
        // POKEBW2_TEST_CALL_EGG=N makes the party's member N an Egg for the run; POKEBW2_TEST_CALL_PARTY=N keeps only
        // the first N members
        PokeParty *callParty = GameData_GetParty(GSYS_GetGameData(g_GameSystem));
        const char *egg = SDL_getenv("POKEBW2_TEST_CALL_EGG"), *keep = SDL_getenv("POKEBW2_TEST_CALL_PARTY");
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
    } else {
        static TownMapParam param;
        param = (TownMapParam){ .mode = TOWNMAP_MODE_VIEW, .zoneId = (u16)PlayerState_GetZoneID(GSYS_GetPlayerState(g_GameSystem)),
                                .gsys = g_GameSystem };
        GSYS_SetNowEvent(g_GameSystem, EventFieldSubprocessCall_CreateWithCallback(g_GameSystem, field, OVERLAY_ID(144),
                                                                                   &TOWNMAP_PROC_FUNCTIONS, &param, NULL, NULL));
    }
}
static void TestStarter(void) {
    static bool done;
    const char *value = SDL_getenv("POKEBW2_TEST_STARTER");
    if (done || !value || ticks < SDL_strtoull(value, NULL, 10) ||
        GCTX_ProcMgrCurrentFunctions() != &FIELDMAP_PROC_FUNCS || !g_GameSystem || GSYS_CheckNowEvent(g_GameSystem))
        return;
    GSYS_SetNowEvent(g_GameSystem, GameEvent_Create(g_GameSystem, NULL, TestStarterEvent, 0));
    done = true;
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
        GameEvent_Replace(event, EventBattleLose_Create(g_GameSystem));
        break;
    }
    return GAMEEVENT_CONTINUE;
}
// Test aids: POKEBW2_TEST_GAME_CLEAR=TICK runs the ending (Hall of Fame, credits, the save that follows) from the field
// once that game tick has passed; POKEBW2_TEST_BLACKOUT=TICK runs what follows a lost battle.
static void TestGameClear(void) {
    static bool done;
    const char *clear = SDL_getenv("POKEBW2_TEST_GAME_CLEAR"), *blackout = SDL_getenv("POKEBW2_TEST_BLACKOUT");
    const char *value = clear ? clear : blackout;
    if (done || !value || ticks < SDL_strtoull(value, NULL, 10) ||
        GCTX_ProcMgrCurrentFunctions() != &FIELDMAP_PROC_FUNCS || !g_GameSystem || GSYS_CheckNowEvent(g_GameSystem))
        return;
    GSYS_SetNowEvent(g_GameSystem, clear ? EventGameClear_Create(g_GameSystem, 0)
                                         : GameEvent_Create(g_GameSystem, NULL, TestBlackoutEvent, 0));
    done = true;
}
// Test aid: POKEBW2_TEST_WARP=TICK:ZONE:WARP[,TICK:ZONE:WARP...] moves the player to a zone's numbered door from the
// field, each once its game tick has passed; TICK:ZONE:X:Z stands the player on a grid square of the zone instead.
static void TestWarp(void) {
    static const char *next;
    static bool started;
    if (!started) {
        next = SDL_getenv("POKEBW2_TEST_WARP");
        started = true;
    }
    static bool arriving;
    unsigned long long tick;
    int zone, first, second = -1;
    if (GCTX_ProcMgrCurrentFunctions() != &FIELDMAP_PROC_FUNCS || !g_GameSystem || GSYS_CheckNowEvent(g_GameSystem) ||
        !GSYS_GetField(g_GameSystem) || !Field_CheckMapLoadFinished(GSYS_GetField(g_GameSystem)))
        return;
    Field *field = GSYS_GetField(g_GameSystem);
    // Test aid: POKEBW2_TEST_BATTLE_AUDIT=1 audits battle places on each map that a test warp arrives at
    static u16 audited = 0xffff;
    if (SDL_getenv("POKEBW2_TEST_BATTLE_AUDIT") && started && ticks > 1000 &&
        audited != Field_GetPlayerStateZoneID(field)) {
        audited = Field_GetPlayerStateZoneID(field);
        PcBattleWorld_Audit();
    }
    if (arriving) {
        // The map change that takes a door's number is the one Fly uses, whose own event then sets up the field's
        // message layers as it lands; nothing lands here, so this does it.
        FieldG2D_Prepare3DSurface(field);
        arriving = false;
    }
    if (!next || SDL_sscanf(next, "%llu:%d:%d:%d", &tick, &zone, &first, &second) < 3 || ticks < tick)
        return;
    // POKEBW2_TEST_SEASON=0..3 (spring to winter) sets the saved season before each warp, so that the map arrived
    // at loads in it; give POKEBW2_TEST_CLOCK the matching month, or the game sets it back from the clock.
    const char *season = SDL_getenv("POKEBW2_TEST_SEASON");
    if (season)
        Season_Set(GSYS_GetGameData(g_GameSystem), (u16)SDL_clamp(SDL_atoi(season), 0, 3));
    if (second < 0) {
        ZoneSpawnInfo spawn;
        SetupZoneSpawnInfoWarp(&spawn, (u16)zone, (u16)first, 0);
        GSYS_SetNowEvent(g_GameSystem, EventMapChange_CreateForFly(g_GameSystem, field, 0, &spawn, 0));
        arriving = true;
    } else {
        VecFx32 position = { (first * 16 + 8) * FX32_ONE, 0, (second * 16 + 8) * FX32_ONE };
        GSYS_SetNowEvent(g_GameSystem, EventMapChange_CreateGridDefault(g_GameSystem, field, (u16)zone, &position, 0));
        arriving = true;
    }
    next = SDL_strchr(next, ',');
    if (next)
        next++;
}
// Test aid: POKEBW2_TEST_FLY=TICK:ZONE flies the player to a zone from the field once that game tick has passed, to
// stand outdoors without playing there.
static void TestFly(void) {
    static bool done;
    const char *value = SDL_getenv("POKEBW2_TEST_FLY"), *zone = value ? SDL_strchr(value, ':') : NULL;
    if (done || !zone || ticks < SDL_strtoull(value, NULL, 10) ||
        GCTX_ProcMgrCurrentFunctions() != &FIELDMAP_PROC_FUNCS || !g_GameSystem || GSYS_CheckNowEvent(g_GameSystem))
        return;
    GSYS_SetNowEvent(g_GameSystem, EventFly_CreateMapChangeEvent(g_GameSystem, GSYS_GetField(g_GameSystem),
                                                                 (u32)SDL_atoi(zone + 1)));
    done = true;
}
void PcBoot_Update(void) {
    const GameProcFunctions *current = GCTX_ProcMgrCurrentFunctions();
    TestWarp();
    TestFly();
    TestWildBattle();
    TestEvents();
    TestFullMenu();
    TestStarter();
    TestNickname();
    TestYesNo();
    TestSysMsg();
    TestSign();
    TestCallMap();
    TestShop();
    TestBoxClosed();
    TestGameClear();
    BOOL battleScene = current == &BATTLE_PROC_FUNCTIONS;
    PcGx.wide_scene = current == &FIELDMAP_PROC_FUNCS || current == &gDemo3DProcFunctions || battleScene ||
                      current == &TITLE_PROC_FUNCTIONS || current == &PselProcFunctions;
    // The new game's introduction keeps its 4:3 picture, and what stands at the picture's sides (the gradient, the
    // ground, the checked bands behind the choice of a boy or a girl and behind the rival) goes on to the frame's
    // edges (pc/gx_video.c)
    PcGx.edge_extend = current == &INTRO_PROC_FUNCTIONS;
    PcGx.projection_scale_y = 1;
    PcGx.projection_shift_y = 0;
    PcBattleUi_Projection(&PcGx.projection_scale_y, &PcGx.projection_shift_y);
    // The game's 3D is made for 4:3; a wide scene fills the scene's own shape, so that nothing is stretched at
    // any window from 4:3 to 21:9
    PcGx.projection_scale_x = (4.0f / 3) / PcUiSpace_SceneAspect(PcUiSpace_Get()) * PcGx.projection_scale_y;
    bool mouseDown = !PcBattleUi_IsActive() && !PcDexUi_IsActive() && !PcPartyUi_IsActive() && !PcMenuUi_IsActive() &&
                     ((SDL_GetMouseState(NULL, NULL) & SDL_BUTTON_LMASK) != 0 || testTouch);
    touchPressed = mouseDown && !mouseHeld;
    mouseHeld = mouseDown;
    tapped = false;
    GCTX_HIDUpdateKeypad();
    input.frameCount++;
    ticks++;
    PcOsVBlankCount++;
    PcAudio_Update();
    RTCCache_Update();
    GFL_NetErrUpdate();
    GameBeaconSys_Update();
    PassPower_Update();
    BrightnessController_Update();
    GFL_FadeUpdate();
    GFL_WipeMain();
    PC_GX_REG16(0x04000006) = 192;
    // VBlank effects read DISPSTAT before updating their affine registers.
    reg_GX_DISPSTAT |= REG_GX_DISPSTAT_VBLK_MASK;
    GFL_VBlankExecCallback();
    NNS_GfdDoVramTransfer();
    GFL_TCBMgrUpdate(vblank);
    GFL_BGSysUpdate();
    reg_GX_DISPSTAT &= ~REG_GX_DISPSTAT_VBLK_MASK;
    PC_GX_REG16(0x04000006) = 0;
    if (!completed)
        completed = GFL_ProcMgrUpdate(manager) == 0;
}
void PcBoot_Stop(void) {
    // Closing the host session is not a game event. Never run scripts or synthesize input during teardown.
    // Audio and save handles must close while their game-heap allocations still exist.
    PcAudio_Shutdown();
    PcSave_Shutdown();
    // A battle left by quitting still has its map, and may still be placing it
    PcBattleWorld_End();
    manager = NULL;
    completed = true;
    GameBeaconSys = NULL;
    GFL_ArcSysInit(NULL, 0);
    PcFs_SetRoot(NULL);
    SDL_free(replayData);
    replayData = NULL;
    replayCursor = NULL;
    SDL_free(fieldVertices);
    fieldVertices = NULL;
    fieldVertexCount = fieldVertexCapacity = 0;
    fieldSparseFrames = 0;
    fieldCaptureGrace = 0;
    fieldCaptureWasActive = false;
    for (unsigned i = 0; i < SDL_arraysize(paths); i++) {
        SDL_free(paths[i]);
        paths[i] = NULL;
    }
}
bool PcBoot_InGame(void) {
    return g_GameSystem != NULL;
}
static void DrawScene(void);
// Test aid: POKEBW2_TEST_TEXTURE_GUARD=1 stops the game with an error if drawing a frame, the port's own panels,
// text and pictures included, changes a byte of the console's texture or palette memory, which is the game's alone.
static void GuardGameTextures(bool after) {
    static u8 *saved;
    static int enabled = -1;
    if (enabled < 0)
        enabled = SDL_getenv("POKEBW2_TEST_TEXTURE_GUARD") != NULL;
    if (!enabled || (!saved && !(saved = SDL_malloc(sizeof(PcGx.textures) + sizeof(PcGx.palettes)))))
        return;
    if (!after) {
        SDL_memcpy(saved, PcGx.textures, sizeof(PcGx.textures));
        SDL_memcpy(saved + sizeof(PcGx.textures), PcGx.palettes, sizeof(PcGx.palettes));
        return;
    }
    for (u32 i = 0; i < sizeof(PcGx.textures) + sizeof(PcGx.palettes) && !PcGx.failed; i++) {
        u8 now = i < sizeof(PcGx.textures) ? PcGx.textures[i] : PcGx.palettes[i - sizeof(PcGx.textures)];
        if (now != saved[i]) {
            PcGx.failed = true;
            SDL_snprintf(PcGx.error, sizeof(PcGx.error), "Drawing changed game %s memory at 0x%x",
                         i < sizeof(PcGx.textures) ? "texture" : "palette",
                         (unsigned)(i < sizeof(PcGx.textures) ? i : i - sizeof(PcGx.textures)));
        }
    }
}
void PcBoot_Draw(void) {
    PcUi_NewFrame();
    PcGlyph_NewFrame();
    PcDialogueText_NewFrame();
    PcBattleWorld_NewFrame();
    GuardGameTextures(false);
    DrawScene();
    PcOverlayUi_DrawHost();
    GuardGameTextures(true);
}
static void DrawScene(void) {
    PcViewport scene = { PC_PICTURE_X, 0, PC_PICTURE_WIDTH, PC_CANVAS_HEIGHT };
    // The name entry is drawn whole by the port, from the game's own keyboard
    if (PcNamingUi_Draw() || PcStartUi_Draw())
        return;
    BOOL calling = PcXtransceiverUi_IsActive();
    if (PcBoxUi_IsActive())
        scene = PcBoxUi_Scene;
    if (calling)
        scene.x = 0; // Leave the right edge free for contacts and topics without scaling the video.
    GFL_G3DSysCheckSwapBuffers();
    // The field process briefly yields during building entry while its captured BG2 remains on screen.
    BOOL fieldScene =
        GCTX_ProcMgrCurrentFunctions() == &FIELDMAP_PROC_FUNCS || (fieldCaptureWasActive && PcGx_WideCaptureActive());
    BOOL fieldReady = fieldScene && g_GameSystem != NULL && GSYS_GetField(g_GameSystem) != NULL &&
                      Field_CheckMapLoadFinished(GSYS_GetField(g_GameSystem));
    bool wideCapture = fieldScene && PcGx_WideCaptureActive();
    if (!fieldScene) {
        fieldCaptureWasActive = false;
        fieldCaptureGrace = 0;
    } else if (wideCapture) {
        fieldCaptureWasActive = true;
        fieldCaptureGrace = 0;
    } else if (fieldCaptureWasActive) {
        fieldCaptureWasActive = false;
        fieldCaptureGrace = 24;
    } else if (fieldCaptureGrace) {
        fieldCaptureGrace--;
    }
    if (fieldReady) {
        // The 3D list briefly loses field actors as the captured building scene is released.
        bool sparse = fieldVertexCount && PcGx.vertex_count < fieldVertexCount &&
                      (fieldCaptureGrace || PcGx.vertex_count * 2 < fieldVertexCount) &&
                      fieldSparseFrames < (fieldCaptureGrace ? 4u : 2u);
        if (PcGx.vertex_count && !sparse) {
            fieldSparseFrames = 0;
            if (PcGx.vertex_count > fieldVertexCapacity) {
                PcGxVertex *vertices = SDL_realloc(fieldVertices, PcGx.vertex_count * sizeof(*fieldVertices));
                if (vertices) {
                    fieldVertices = vertices;
                    fieldVertexCapacity = PcGx.vertex_count;
                }
            }
            if (PcGx.vertex_count <= fieldVertexCapacity) {
                fieldVertexCount = PcGx.vertex_count;
                SDL_memcpy(fieldVertices, PcGx.vertices, fieldVertexCount * sizeof(*fieldVertices));
            }
        } else if (fieldVertexCount) {
            if (PcGx.vertex_count)
                fieldSparseFrames++;
            SDL_memcpy(PcGx.vertices, fieldVertices, fieldVertexCount * sizeof(*fieldVertices));
            PcGx.vertex_count = fieldVertexCount;
        }
    } else {
        fieldVertexCount = 0;
        fieldSparseFrames = 0;
    }
    PcGx.composite_scene = true;
    PcGx.scene_viewport = PcGx.wide_scene ? (PcViewport){ 0, 0, PC_CANVAS_WIDTH, PC_CANVAS_HEIGHT } : scene;
    BOOL battleScene = PcBattleUi_IsActive();
    // BG1 carries the lower edge of the original pull-down menu; BG1 and BG2 the shop's own windows.
    unsigned fieldLayers =
        fieldScene && PcOverlayUi_ShopOpen() ? 9 : fieldScene && FieldMenu_IsOpenNative() ? 15 & ~(1u << 1) : 15;
    if (battleScene) {
        PcBattleWorld_Compose();
        // BG0 is the arena. Messages and gauges are composed from their original live state below.
    } else if (wideCapture) {
        PcGx_DrawBackgroundLayers(0, scene, 256, 192, fieldLayers & ~(1u << 2));
        u32 first = PcGx.vertex_count;
        PcGx_DrawBackgroundLayers(0, (PcViewport){ 0, 0, PC_CANVAS_WIDTH, PC_CANVAS_HEIGHT }, PC_CANVAS_WIDTH,
                                  PC_CANVAS_HEIGHT, 1u << 2);
        u32 blend = PcGxRegisters[0].words[20];
        if ((blend & (REG_G2_BLDCNT_EFFECT_MASK | GX_BLEND_PLANEMASK_BG2)) ==
            (REG_G2_BLDCNT_EFFECT_ALPHA | GX_BLEND_PLANEMASK_BG2)) {
            float alpha = SDL_min((blend >> 16) & 31u, 16u) / 16.0f;
            for (u32 i = first; i < PcGx.vertex_count; i++)
                PcGx.vertices[i].color[3] = alpha;
        }
        for (u32 i = first; i < PcGx.vertex_count; i++) {
            PcGx.vertices[i].polygon |= PC_GX_POLYGON_WIDE_CAPTURE;
        }
    } else if (fieldScene && Fld3DCi_IsNativeSceneActive()) {
        PcGx_DrawBackgroundLayers(0, (PcViewport){ 0, 0, PC_CANVAS_WIDTH, PC_CANVAS_HEIGHT }, 256, 192, fieldLayers);
    } else if (fieldScene)
        PcGx_DrawBackgroundLayers(0, scene, 256, 192, fieldLayers);
    else if (PcOverlayUi_HasStarterPrompt()) {
        // BG1 and BG2 contain the starter window, text and answers drawn by the overlay.
        PcGx_DrawBackgroundLayers(0, scene, 256, 192, (1u << 0) | (1u << 3));
    } else if (GCTX_ProcMgrCurrentFunctions() == &PselProcFunctions) {
        PcGx_DrawBackgroundLayers(0, scene, 256, 192, (1u << 0) | (1u << 3));
    } else if (PcBoxUi_IsActive()) {
        // The box's wallpaper, then its frames and windows, join the port's own pass, each at a depth of its own,
        // so that the port's panels can lie between them. Its fixed frame (BG2) is the port's to draw.
        // Of the box's own screen only its wallpaper is drawn, behind the port's cells: the port draws the rest
        // from the game's state (pc/box_ui.c)
        u32 first = PcGx.vertex_count;
        PcGx_DrawBackgroundLayers(0, scene, 256, 192, 1u << 3);
        for (u32 i = first; i < PcGx.vertex_count; i++) {
            PcGx.vertices[i].polygon |= PC_GX_POLYGON_UI;
            PcGx.vertices[i].clip[2] = -0.38f;
            PcUiSpace_FrameClipToScene(PcUiSpace_Get(), &PcGx.vertices[i].clip[0], &PcGx.vertices[i].clip[1]);
        }
    } else {
        PcGx_DrawBackgroundsInViewport(0, scene, 256, 192);
        // The films and the 2D sequences keep the console's shape; the port fills the sides it leaves
        const GameProcFunctions *current = GCTX_ProcMgrCurrentFunctions();
        if (current == &INTRO_PROC_FUNCTIONS) {
            // The introduction's picture is carried to the frame's edges after it is drawn (PcGx.edge_extend)
        } else if (current == &BOOT_SCREENS_PROC_FUNCTIONS || current == &CDEMO_PROC_FUNCTIONS ||
                   current == &STAFF_ROLL_PROC_FUNCTIONS || current == &THE_END_PROC_FUNCTIONS ||
                   current == &HALL_OF_FAME_DEMO_PROC_FUNCTIONS)
            PcSideFill_Draw(ticks);
    }
    bool seasonBanner = EventSeasonBanner_IsNativeActive();
    bool placeBanner = fieldReady && FieldPlaceName_IsNativeActive(Field_GetPlaceName(GSYS_GetField(g_GameSystem)));
    if (seasonBanner || placeBanner) {
        // Repeat the location pattern into the margins; the season splash extends its plain edge pixels.
        float edgeWidth = seasonBanner ? 0 : scene.x * 256.0f / scene.width;
        const SDL_FRect sources[2] = { { seasonBanner ? 0 : 256 - edgeWidth, 0, edgeWidth, 192 }, { seasonBanner ? 255 : 0, 0, edgeWidth, 192 } };
        const unsigned right = scene.x + scene.width;
        const PcViewport margins[2] = { { 0, 0, scene.x, PC_CANVAS_HEIGHT }, { right, 0, PC_CANVAS_WIDTH - right, PC_CANVAS_HEIGHT } };
        for (int side = 0; side < 2; side++)
            PcGx_DrawBackgroundRegion(0, margins[side], sources[side], 1u << 3);
        // A window wider than 16:9 has more beside the frame: the same margin again and again out to the scene's
        // edge (the splash's plain colour, the banner's pattern), still the game's picture and faded as it is, but
        // placed in the scene's rectangle (PC_GX_POLYGON_SCENE_SPACE)
        const PcUiSpace *space = PcUiSpace_Get();
        const float beyond = space->frame.width ? ((float)space->scene.width - space->frame.width) / space->frame.width : 0;
        const float margin = 2.0f * scene.x / PC_CANVAS_WIDTH;
        for (int tile = 1; beyond > 0 && margin > 0 && (tile - 1) * margin < beyond; tile++)
            for (int side = 0; side < 2; side++) {
                u32 first = PcGx.vertex_count;
                PcGx_DrawBackgroundRegion(0, margins[side], sources[side], 1u << 3);
                for (u32 i = first; i < PcGx.vertex_count; i++) {
                    PcGx.vertices[i].clip[0] += (side ? tile : -tile) * margin * PcGx.vertices[i].clip[3];
                    PcUiSpace_FrameClipToScene(space, &PcGx.vertices[i].clip[0], &PcGx.vertices[i].clip[1]);
                    PcGx.vertices[i].polygon |= PC_GX_POLYGON_SCENE_SPACE;
                }
            }
    }
    // The starter's hand is a sprite, which the port's pointer stands in for
    if (!battleScene && !PcOverlayUi_ShopOpen() && GCTX_ProcMgrCurrentFunctions() != &PselProcFunctions && !PcBoxUi_IsActive()) {
        u32 first = PcGx.vertex_count;
        if (placeBanner && !seasonBanner)
            PcGx_DrawBannerObjects(0, scene);
        else
            PcGx_DrawObjects(0, scene);
        // The box's sprites (its Pokémon, the hand, the arrows) go over the port's panels and their text, as they
        // did over the game's, and under a question of the port's. They keep their order among themselves, which
        // is what puts a picked Pokémon over its outline: their depths, from 0.495 back, are pressed into a thin band
        for (u32 i = first; PcBoxUi_IsActive() && i < PcGx.vertex_count; i++) {
            PcGx.vertices[i].polygon |= PC_GX_POLYGON_UI;
            PcGx.vertices[i].clip[2] = -0.629f + (PcGx.vertices[i].clip[2] - 0.495f) * 0.05f;
            PcUiSpace_FrameClipToScene(PcUiSpace_Get(), &PcGx.vertices[i].clip[0], &PcGx.vertices[i].clip[1]);
        }
    }
    if (GCTX_ProcMgrCurrentFunctions() == &CONFIG_PANEL_PROC_FUNCTIONS ||
        GCTX_ProcMgrCurrentFunctions() == &PSTATUS_PROC_FUNCTIONS ||
        GCTX_ProcMgrCurrentFunctions() == &BAG_PROC_FUNCTIONS) {
        PcViewport menu = { 208, 18, 160, 120 };
        PcGx_DrawBackgroundsInViewport(1, menu, 256, 192);
        PcGx_DrawObjects(1, menu);
    }
    if (GCTX_ProcMgrCurrentFunctions() == &TITLE_PROC_FUNCTIONS) {
        // The original lower-screen logo and prompt become an overlay on the animated title scene.
        // Its own prompt is a sprite, which the port's stands in for.
        u32 first = PcGx.vertex_count;
        PcGx_DrawBackgroundLayers(1, scene, 256, 192, (1u << 1) | (1u << 3));
        for (u32 i = first; i < PcGx.vertex_count; i++)
            PcGx.vertices[i].clip[2] -= 0.4f;
        if (PcTitleUi_Draw())
            return;
    }
    if (battleScene && PcBattleUi_Draw())
        return;
    if (calling && PcXtransceiverUi_Draw())
        return;
    if (PcOverlayUi_Draw() || PcBoxUi_Draw())
        return;
    bool partyDrawn = PcPartyUi_Draw();
    bool menuDrawn = PcMenuUi_Draw();
    if (!partyDrawn && !menuDrawn)
        PcDexUi_Draw();
    if (dexOpenTime && PcDexUi_IsActive()) {
        SDL_Log("Pokédex first frame: %.1f ms, %llu game ticks", (SDL_GetTicksNS() - dexOpenTime) / 1000000.0,
                (unsigned long long)(ticks - dexOpenTick));
        dexOpenTime = 0;
    }
    int wipeType;
    float wipeProgress;
    if (fieldScene && GFL_WipeGetHostState(&wipeType, &wipeProgress)) {
        u32 first = PcGx.vertex_count;
        PcUi_Quad(0, 0, PC_UI_WIDTH, PC_UI_HEIGHT, -0.99f, 0, 0, 0, 0, 0, 0, 1, 1);
        for (u32 i = first; i < PcGx.vertex_count; i++)
            PcGx.vertices[i].polygon |= PC_GX_POLYGON_WIPE;
    }
}
u64 OS_GetTick(void) {
    return (ticks + 1) * OS_SYSTEM_CLOCK / (64 * PC_GAME_HZ);
}
TCB *GFL_VBlankTCBAdd(TCBFunc func, void *data, u32 priority) {
    return GFL_TCBMgrAddTask(vblank, func, data, priority);
}
TCB *GFL_HBlankTCBAdd(TCBFunc func, void *data, u32 priority) {
    return GFL_TCBMgrAddTask(hblank, func, data, priority);
}
TCBManager *GFL_VBlankGetTCBMgr(void) {
    return vblank;
}
static u16 MapNativeUiKeys(u16 keys) {
    keys |= pendingBackKeys;
    pendingBackKeys = 0;
    // The question before leaving takes every key, whatever screen is under it: none of that screen's own readers
    // sees them.
    if (PcOverlayUi_Leaving())
        return PcOverlayUi_FilterKeys(keys);
    return PcBoxUi_FilterKeys(PcStartUi_FilterKeys(PcOverlayUi_FilterKeys(PcXtransceiverUi_FilterKeys(
        PcBattleUi_FilterKeys(PcMenuUi_FilterKeys(PcPartyUi_FilterKeys(PcDexUi_FilterKeys(keys))))))));
}

bool PcBoot_HandleEvent(const SDL_Event *event) {
    if (event->type == SDL_EVENT_KEY_DOWN && event->key.scancode == SDL_SCANCODE_ESCAPE) {
        if (!event->key.repeat)
            pendingBackKeys |= PAD_BUTTON_B;
        return true;
    }
    return false;
}

u16 PcPad_Read(void) {
    if (replayData) {
        while (replayCursor && ticks >= replayFrame) {
            replayKeys = replayNextKeys;
            if (!*replayCursor) {
                replayCursor = NULL;
                break;
            }
            int consumed = 0;
            unsigned long long frame;
            unsigned keys;
            if (SDL_sscanf(replayCursor, "%llu %x%n", &frame, &keys, &consumed) != 2 || !consumed ||
                frame < replayFrame || keys > 0xfff)
                GFL_DebugAssertFailEx(__FILE__, __LINE__, "Invalid input replay entry");
            replayCursor += consumed;
            while (*replayCursor == '\n' || *replayCursor == '\r' || *replayCursor == ' ')
                replayCursor++;
            replayFrame = frame;
            replayNextKeys = keys;
        }
        if (replayCursor)
            return MapNativeUiKeys((u16)replayKeys);
    }
    if (PcOverlayUi_Leaving())
        return MapNativeUiKeys(PcUi_KeyboardPad(true));
    if (PcNamingUi_IsActive())
        return MapNativeUiKeys(PcNamingUi_Pad());
    u16 pad = PcUi_KeyboardPad(PcMenuUi_IsActive() || PcDexUi_IsActive() || PcPartyUi_IsActive() ||
                               PcBattleUi_IsActive() || FieldMenu_IsOpenNative());
    if (FieldMenu_IsOpenNative() && SDL_GetKeyboardState(NULL)[SDL_SCANCODE_ESCAPE])
        pad |= PAD_BUTTON_B;
    return MapNativeUiKeys(pad);
}
SystemUI *GCTX_HIDGetInstance(void) {
    return &input;
}
void GCTX_HIDUnblockSoftReset(u8 flags) {
    input.softResetBlock &= ~flags;
}
void GCTX_HIDBlockSoftReset(u8 flags) {
    input.softResetBlock |= flags;
}
BOOL GCTX_HIDIsSoftResetBlocked(u8 flags) {
    return (input.softResetBlock & flags) != 0;
}
void GCTX_HIDResetFrameCount(void) {
    input.frameCount = 0;
}
void GCTX_HIDChangeFPS(u8 rate) {
    input.updateRate = rate;
    GFL_HIDClearKeypadState(&input);
    mouseHeld = touchPressed = false;
}
void GCTX_HIDSetLidCallbacks(UICallback close, UICallback open, void *work) {
    input.lidCloseCallback = close;
    input.lidOpenCallback = open;
    input.lidWork = work;
}
void GCTX_HIDUpdate(void) {
    SDL_PumpEvents();
    GCTX_HIDUpdateKeypad();
    input.frameCount++;
}
void OS_WaitIrq(BOOL clear, OSIrqMask interrupts) {
    (void)clear;
    if (interrupts != OS_IE_V_BLANK)
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Unsupported native interrupt wait %u", interrupts);
    SDL_Delay(16);
    PcOsVBlankCount++;
    PC_GX_REG16(0x04000006) = 192;
    reg_GX_DISPSTAT |= REG_GX_DISPSTAT_VBLK_MASK;
    // Hardware captures the armed display on VBlank, including during synchronous waits.
    PcGx_Capture();
    GFL_VBlankExecCallback();
    NNS_GfdDoVramTransfer();
    GFL_TCBMgrUpdate(vblank);
    GFL_BGSysUpdate();
    reg_GX_DISPSTAT &= ~REG_GX_DISPSTAT_VBLK_MASK;
    PC_GX_REG16(0x04000006) = 0;
}
void OS_WaitInterrupt(BOOL clear, OSIrqMask interrupts) {
    OS_WaitIrq(clear, interrupts);
}
void OS_WaitVBlankIntr(void) {
    OS_WaitIrq(TRUE, OS_IE_V_BLANK);
}
KeypadManager *GFL_HIDGetKeypadManager(SystemUI *ui) {
    return ui->keypad;
}
u8 GCTX_HIDGetUpdateRate(void) {
    return input.updateRate;
}
void GCTX_HIDSetUpdateRate(u8 rate) {
    input.updateRate = rate;
}
BOOL GCTX_HIDIsLidClosed(void) {
    return FALSE;
}
BOOL GetIsShouldUICallback(void) {
    return FALSE;
}
void SetUICallbackStatic(UICallback callback, void *work) {
    input.lowBatteryCallback = callback;
    input.lowBatteryWork = work;
}
void GCTX_HIDSetSleepCheckCallback(UISleepCheckCallback callback, void *work) {
    input.sleepCheckCallback = callback;
    input.sleepCheckWork = work;
}
void GCTX_HIDSetSleepCallback(UICallback callback, void *work) {
    input.sleepCallback = callback;
    input.sleepWork = work;
}
void GCTX_HIDSetWakeCallback(UICallback callback, void *work) {
    input.wakeCallback = callback;
    input.sleepWork = work;
}
UICallback GCTX_HIDGetLidCloseCallback(void) {
    return input.lidCloseCallback;
}
int GCTX_HIDGetBatteryLevel(void) {
    int percent = 100;
    SDL_PowerState state = SDL_GetPowerInfo(NULL, &percent);
    if (state == SDL_POWERSTATE_ON_BATTERY && percent >= 0)
        return (percent * 5 + 99) / 100;
    return 5;
}
void GCTX_HIDSetSoftResetCallback(SoftResetCallback callback, void *work) {
    input.softResetCallback = callback;
    input.softResetWork = work;
}
BOOL GFL_HIDIsTouchPressed(void) {
    return touchPressed;
}
BOOL GFL_HIDIsTouchHeld(void) {
    return mouseHeld;
}
BOOL GCTX_HIDIsUsingTouch(void) {
    return input.usingTouch;
}
void GCTX_HIDSetUsingTouch(BOOL touch) {
    input.usingTouch = touch;
}
BOOL GFL_HIDGetTouchPressedPoint(u32 *x, u32 *y) {
    if (!touchPressed)
        return FALSE;
    return GFL_HIDGetTouchHeldPoint(x, y);
}
void PcBoot_Tap(unsigned x, unsigned y) {
    tapX = x;
    tapY = y;
    tapped = touchPressed = mouseHeld = true;
}
BOOL GFL_HIDGetTouchHeldPoint(u32 *x, u32 *y) {
    if (!mouseHeld)
        return FALSE;
    if (tapped) {
        *x = tapX;
        *y = tapY;
        return TRUE;
    }
    if (testTouch) {
        *x = testTouchX;
        *y = testTouchY;
        return TRUE;
    }
    float mouseX, mouseY, pixelX, pixelY, canvasX, canvasY;
    SDL_GetMouseState(&mouseX, &mouseY);
    // The same way to the game's picture as every other pointer takes (video.c, ui_space.c)
    if (!PcVideo_PointerPixels(SDL_GetMouseFocus(), mouseX, mouseY, &pixelX, &pixelY) ||
        !PcUiSpace_ToCanvas(PcUiSpace_Get(), pixelX, pixelY, &canvasX, &canvasY))
        return FALSE;
    if (GCTX_ProcMgrCurrentFunctions() == &NAME_ENTRY_PROC_FUNCTIONS)
        return FALSE;
    if (PcOverlayUi_CGearRunning() || PcOverlayUi_IsActive()) {
        // The port handles these overlays directly.
        return FALSE;
    }
    if (PcXtransceiverUi_IsActive()) {
        // The port draws the call's rows and the party's itself; nothing of its lower screen takes a touch
        return FALSE;
    }
    if (PcBoxUi_IsActive()) {
        PcViewport box = PcBoxUi_Scene;
        if (canvasX < box.x || canvasX >= box.x + box.width || canvasY < box.y || canvasY >= box.y + box.height)
            return FALSE;
        *x = (u32)((canvasX - box.x) * 256 / box.width);
        *y = (u32)((canvasY - box.y) * 192 / box.height);
        return TRUE;
    }
    if (canvasX < PC_PICTURE_X || canvasX >= PC_PICTURE_X + PC_PICTURE_WIDTH)
        return FALSE;
    *x = (u32)((canvasX - PC_PICTURE_X) * 256 / PC_PICTURE_WIDTH);
    *y = (u32)(canvasY * 192 / 216);
    return TRUE;
}
s32 GFL_HIDGetTouchRectAt(const TouchRect *rects, u32 x, u32 y) {
    for (s32 i = 0; rects[i].top != TOUCH_RECT_END; i++) {
        const TouchRect *rect = &rects[i];
        if (rect->top == TOUCH_RECT_SKIP)
            continue;
        if (rect->top == TOUCH_RECT_CIRCLE) {
            // Circle records store center X, center Y, radius in the remaining three bytes.
            u32 dx = rect->bottom - x;
            u32 dy = rect->left - y;
            if (dx * dx + dy * dy < (u32)rect->right * rect->right)
                return i;
        } else if (x - rect->left <= (u32)(rect->right - rect->left) &&
                   y - rect->top <= (u32)(rect->bottom - rect->top)) {
            return i;
        }
    }
    return TOUCH_RECT_NONE;
}
s32 GFL_HIDGetTouchHeldRect(const TouchRect *rects) {
    u32 x, y;
    return GFL_HIDGetTouchHeldPoint(&x, &y) ? GFL_HIDGetTouchRectAt(rects, x, y) : TOUCH_RECT_NONE;
}
s32 GFL_HIDGetTouchPressedRect(const TouchRect *rects) {
    u32 x, y;
    return GFL_HIDGetTouchPressedPoint(&x, &y) ? GFL_HIDGetTouchRectAt(rects, x, y) : TOUCH_RECT_NONE;
}
extern const GameProcFunctions BATTLE_LOSE_MESSAGE_PROC_FUNCTIONS;
extern const GameProcFunctions HALL_OF_FAME_DEMO_PROC_FUNCTIONS;
extern const GameProcFunctions STAFF_ROLL_PROC_FUNCTIONS;
extern const GameProcFunctions THE_END_PROC_FUNCTIONS;
extern const GameProcFunctions GAME_CLEAR_SAVE_PROC_FUNCTIONS;
extern const GameProcFunctions UNOVA_LINK_PROC_FUNCTIONS;
extern const GameProcFunctions BOX2_PROC_FUNCTIONS;
extern const GameProcFunctions EGG_DEMO_PROC_FUNCTIONS;
extern const GameProcFunctions MoveTutorProcFunctions;
extern const GameProcFunctions MAILBOX_PROC_FUNCTIONS;
extern const GameProcFunctions WIFI_NOTE_PROC_FUNCTIONS;
extern const GameProcFunctions HALL_OF_FAME_PC_PROC_FUNCTIONS;
extern const GameProcFunctions PKWD_BRIEFING_PROC_FUNCTIONS;
extern const GameProcFunctions PKWD_SELECTSCREEN_PROC_FUNCTIONS;
extern const GameProcFunctions PKWD_COUNT_PROC_FUNCTIONS;
extern const GameProcFunctions PKWD_BOOK_PROC_FUNCTIONS;
extern const GameProcFunctions PKWD_RECORD_MONITOR_PROC_FUNCTIONS;
extern const GameProcFunctions PKWD_BRIEFING_CREDITS_PROC_FUNCTIONS;
extern const GameProcFunctions PMS_INPUT_PROC_FUNCTIONS;
extern const GameProcFunctions SUBWAY_MAP_PROC_FUNCTIONS;
extern const GameProcFunctions BADGE_VIEW_PROC_FUNCTIONS;
extern const GameProcFunctions gManualProcFunctions;
extern const GameProcFunctions MONOLITH_PROC_FUNCTIONS;
extern const GameProcFunctions MARINE_TUBE_BOARD_PROC_FUNCTIONS;
extern const GameProcFunctions NATIONAL_POKEDEX_AWARD_PROC_FUNCTIONS;
extern const GameProcFunctions REGIONAL_POKEDEX_AWARD_PROC_FUNCTIONS;
extern const GameProcFunctions TH_AWARD_PROC_FUNCTIONS;
const GameProcFunctions *PcProc_Find(const char *name) {
    SDL_Log("Starting original application %s at tick %llu", name, (unsigned long long)ticks);
    if (SDL_strcmp(name, "gDemo3DProcFunctions") == 0)
        return &gDemo3DProcFunctions;
    if (SDL_strcmp(name, "CONTINUE_PROC_FUNCTIONS") == 0)
        return &CONTINUE_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "CONFIG_PANEL_PROC_FUNCTIONS") == 0)
        return &CONFIG_PANEL_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "FIELDMAP_PROC_FUNCS") == 0)
        return &FIELDMAP_PROC_FUNCS;
    if (SDL_strcmp(name, "BATTLE_PROC_FUNCTIONS") == 0)
        return &BATTLE_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "EVENT_BATTLE_RETURN_PROC_FUNCTIONS") == 0)
        return &EVENT_BATTLE_RETURN_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "POKEDEX_REGISTRATION_PROC_FUNCTIONS") == 0)
        return &POKEDEX_REGISTRATION_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "EVOLUTION_DEMO_PROC_FUNCTIONS") == 0)
        return &EVOLUTION_DEMO_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "GAMESYSTEM_PROC_FUNCTIONS") == 0)
        return &GAMESYSTEM_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "INTRO_PROC_FUNCTIONS") == 0)
        return &INTRO_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "NAME_ENTRY_PROC_FUNCTIONS") == 0)
        return &NAME_ENTRY_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "NEW_GAME_PROC_FUNCTIONS") == 0)
        return &NEW_GAME_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "PselProcFunctions") == 0)
        return &PselProcFunctions;
    if (SDL_strcmp(name, "POKELIST_PROC_FUNCTIONS") == 0)
        return &POKELIST_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "PSTATUS_PROC_FUNCTIONS") == 0)
        return &PSTATUS_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "BAG_PROC_FUNCTIONS") == 0)
        return &BAG_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "MAILSYS_PROC_FUNCTIONS") == 0)
        return &MAILSYS_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "TOWNMAP_PROC_FUNCTIONS") == 0)
        return &TOWNMAP_PROC_FUNCTIONS;
    // Screens whose headers this file has no other use for
    static const struct {
        const char *name;
        const GameProcFunctions *functions;
    } others[] = {
        { "BATTLE_LOSE_MESSAGE_PROC_FUNCTIONS", &BATTLE_LOSE_MESSAGE_PROC_FUNCTIONS },
        { "HALL_OF_FAME_DEMO_PROC_FUNCTIONS", &HALL_OF_FAME_DEMO_PROC_FUNCTIONS },
        { "STAFF_ROLL_PROC_FUNCTIONS", &STAFF_ROLL_PROC_FUNCTIONS },
        { "THE_END_PROC_FUNCTIONS", &THE_END_PROC_FUNCTIONS },
        { "GAME_CLEAR_SAVE_PROC_FUNCTIONS", &GAME_CLEAR_SAVE_PROC_FUNCTIONS },
        { "UNOVA_LINK_PROC_FUNCTIONS", &UNOVA_LINK_PROC_FUNCTIONS },
        { "BOX2_PROC_FUNCTIONS", &BOX2_PROC_FUNCTIONS },
        { "EGG_DEMO_PROC_FUNCTIONS", &EGG_DEMO_PROC_FUNCTIONS },
        { "MoveTutorProcFunctions", &MoveTutorProcFunctions },
        { "MAILBOX_PROC_FUNCTIONS", &MAILBOX_PROC_FUNCTIONS },
        { "WIFI_NOTE_PROC_FUNCTIONS", &WIFI_NOTE_PROC_FUNCTIONS },
        { "HALL_OF_FAME_PC_PROC_FUNCTIONS", &HALL_OF_FAME_PC_PROC_FUNCTIONS },
        { "PKWD_BRIEFING_PROC_FUNCTIONS", &PKWD_BRIEFING_PROC_FUNCTIONS },
        { "PKWD_SELECTSCREEN_PROC_FUNCTIONS", &PKWD_SELECTSCREEN_PROC_FUNCTIONS },
        { "PKWD_COUNT_PROC_FUNCTIONS", &PKWD_COUNT_PROC_FUNCTIONS },
        { "PKWD_BOOK_PROC_FUNCTIONS", &PKWD_BOOK_PROC_FUNCTIONS },
        { "PKWD_RECORD_MONITOR_PROC_FUNCTIONS", &PKWD_RECORD_MONITOR_PROC_FUNCTIONS },
        { "PKWD_BRIEFING_CREDITS_PROC_FUNCTIONS", &PKWD_BRIEFING_CREDITS_PROC_FUNCTIONS },
        { "PMS_INPUT_PROC_FUNCTIONS", &PMS_INPUT_PROC_FUNCTIONS },
        { "SUBWAY_MAP_PROC_FUNCTIONS", &SUBWAY_MAP_PROC_FUNCTIONS },
        { "BADGE_VIEW_PROC_FUNCTIONS", &BADGE_VIEW_PROC_FUNCTIONS },
        { "gManualProcFunctions", &gManualProcFunctions },
        { "MONOLITH_PROC_FUNCTIONS", &MONOLITH_PROC_FUNCTIONS },
        { "MARINE_TUBE_BOARD_PROC_FUNCTIONS", &MARINE_TUBE_BOARD_PROC_FUNCTIONS },
        { "NATIONAL_POKEDEX_AWARD_PROC_FUNCTIONS", &NATIONAL_POKEDEX_AWARD_PROC_FUNCTIONS },
        { "REGIONAL_POKEDEX_AWARD_PROC_FUNCTIONS", &REGIONAL_POKEDEX_AWARD_PROC_FUNCTIONS },
        { "TH_AWARD_PROC_FUNCTIONS", &TH_AWARD_PROC_FUNCTIONS },
    };
    for (u32 i = 0; i < SDL_arraysize(others); i++)
        if (SDL_strcmp(name, others[i].name) == 0)
            return others[i].functions;
    if (SDL_strcmp(name, "XTRANSCEIVER_PROC_FUNCTIONS") == 0)
        return &XTRANSCEIVER_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "TRCARD_SYS_PROC_FUNCTIONS") == 0)
        return &TRCARD_SYS_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "PMS_SELECT_PROC_FUNCTIONS") == 0)
        return &PMS_SELECT_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "POKEDEX_PROC_FUNCTIONS") == 0) {
        if (traceDex) {
            dexOpenTime = SDL_GetTicksNS();
            dexOpenTick = ticks;
        }
        return &POKEDEX_PROC_FUNCTIONS;
    }
    if (SDL_strcmp(name, "START_MENU_PROC_FUNCTIONS") == 0) {
        if (!PcSave_Init())
            GFL_DebugAssertFailEx(__FILE__, __LINE__, "Opening native save: %s", SDL_GetError());
        return &START_MENU_PROC_FUNCTIONS;
    }
    if (SDL_strcmp(name, "TITLE_PROC_FUNCTIONS") == 0)
        return &TITLE_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "BOOT_SCREENS_PROC_FUNCTIONS") == 0)
        return &BOOT_SCREENS_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "CDEMO_PROC_FUNCTIONS") == 0)
        return &CDEMO_PROC_FUNCTIONS;
    GFL_DebugAssertFailEx(__FILE__, __LINE__, "Native application %s has not been linked", name);
    return NULL;
}
BOOL GFL_OvlLoad(u32 overlayId) {
    // Native function references are resolved by the linker; overlay code stays resident.
    // Application entry points are checked separately by PcProc_Find.
    (void)overlayId;
    return TRUE;
}
void GFL_OvlUnload(u32 overlayId) {
    (void)overlayId;
}
void OS_Halt(void) {
    GFL_DebugAssertFailEx(__FILE__, __LINE__, "Unexpected halt in native process manager");
}
void OS_Terminate(void) {
    GFL_DebugAssertFailEx(__FILE__, __LINE__, "Original game requested termination");
}
