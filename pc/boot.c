#include "field/field_g3d_mapper.h"
#include "boot.h"
#include "log.h"
#include "boot_internal.h"
#include "app/wifi_bsubway.h"
#include "app/wifi_login.h"
#include "field/event_irc.h"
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
#include "app/pokedex_registration.h"
#include "app/pokelist.h"
#include "app/psel.h"
#include "app/start_menu.h"
#include "app/title.h"
#include "app/townmap.h"
#include "app/xtransceiver.h"
#include "audio.h"
#include "battle_world/world.h"
#include "battle_ui.h"
#include "demo/egg_demo.h"
#include "scene_speech.h"
#include "demo/intro.h"
#include "dex_ui.h"
#include "field/event_battle_lose.h"
#include "field/event_game_clear.h"
#include "field/field.h"
#include "field/field_menu.h"
#include "field/mailsys.h"
#include "field/trcard_sys.h"
#include "filesystem.h"
#include "gfl/fade.h"
#include "gfl/key.h"
#include "gfl/rtc_cache.h"
#include "gfl/ui.h"
#include "heap.h"
#include "menu_apps.h"
#include "menu_ui.h"
#include "naming_ui.h"
#include "overlay_ui.h"
#include "party_ui.h"
#include "pml/species_names.h"
#include "save.h"
#include "screens/pokestar_set.h"
#include "demo/the_end.h"
#include "system/boot_proc.h"
#include "system/brightness.h"
#include "system/game_beacon.h"
#include "system/game_system.h"
#include "system/gfl_use.h"
#include "system/wipe.h"
#include "timing.h"
#include "xtransceiver_ui.h"
#include "pml/move_reminder.h"
#include "app/mailbox.h"
#include "app/wifi_note.h"
#include "app/hall_of_fame_pc.h"
#include "app/pkwd_briefing.h"
#include "app/pkwd_selectscreen.h"
#include "app/pkwd_count.h"
#include "app/pkwd_book.h"
#include "app/pkwd_record_monitor.h"
#include "app/subway_map.h"
#include "app/manual.h"
#include "app/monolith.h"
#include "app/marine_tube_board.h"
#include "app/national_pokedex_award.h"
#include "app/regional_pokedex_award.h"
#include "app/th_award.h"
#include "app/delete_save.h"
#include "app/medalbox.h"
#include "app/medal_info.h"
#include "app/wbt_list.h"
#include "app/win_record.h"
#include "app/festival.h"
#include "app/pass_power.h"

// The game's host: starting it, one tick of it, the console's buttons and touch screen as the game reads them, and
// the table of its processes. What a frame looks like is pc/boot_scene.c; the test aids are pc/boot_test.c.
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
static TCBManager *vblank, *hblank;
static NNSGfdVramTransferTask vramTransfers[48];
static u16 pendingBackKeys;
static unsigned waitsInTick;

// The game's archives are files named by the digits of their numbers: 123 is a/1/2/3
static bool OpenArchives(void) {
    for (unsigned i = 0; i < SDL_arraysize(paths); i++)
        if (SDL_asprintf(&paths[i], "a/%u/%u/%u", i / 100, i / 10 % 10, i % 10) < 0)
            return false;
    GFL_ArcSysInit((const char **)paths, SDL_arraysize(paths));
    return true;
}

static TCBManager *CreateTasks(void) {
    enum { TASKS = 32 };
    void *memory = GFL_HeapAllocate(HEAPID_SYSTEM, GFL_TCBMgrCalcAllocSize(TASKS), TRUE, __FILE__, __LINE__);
    return GFL_TCBMgrCreate(TASKS, memory);
}

// What the console's own start sets up before the first process, in its order
static bool StartSystems(const char *root) {
    GFL_HeapCreateChild(HEAPID_SYSTEM, HEAPID_USER, 0x1a3e00);
    initTableArea(HEAPID_SYSTEM);
    input.keypad = GFL_HIDCreateKeypadManager(HEAPID_SYSTEM);
    input.updateRate = PC_GAME_HZ;
    if (!OpenArchives())
        return false;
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
    vblank = CreateTasks();
    hblank = CreateTasks();
    GCTX_ProcMgrInit(HEAPID_SYSTEM);
    manager = GCTX_ProcMgrGet();
    completed = false;
    return true;
}

bool PcBoot_Start(const char *root, PcBootEntry entry) {
    static const GameProcFunctions *const first[] = { [PC_BOOT_MOVIES] = &EVENT_TITLE_FUNCS,
                                                      [PC_BOOT_TITLE] = &TITLE_PROC_FUNCTIONS,
                                                      [PC_BOOT_MENU] = &START_MENU_PROC_FUNCTIONS,
                                                      [PC_BOOT_NEW_GAME] = &NEW_GAME_PROC_FUNCTIONS };
    ticks = dexOpenTime = 0;
    pendingBackKeys = 0;
    input.frameCount = PcOsVBlankCount = 0;
    traceDex = SDL_getenv("POKEBW2_TRACE_DEX") != NULL;
    PcFs_SetRoot(root);
    NNS_GfdInitVramTransferManager(vramTransfers, SDL_arraysize(vramTransfers));
    PcHeap_SetUploads(vramTransfers, SDL_arraysize(vramTransfers));
    // From its menu on, the game has a save to read
    if (!PcBootTest_Start() || !StartSystems(root) || (entry >= PC_BOOT_MENU && !PcSave_Init()))
        return false;
    QueueGameProc(manager, OVERLAY_NONE, first[entry], NULL);
    return true;
}

// The console's vertical blank: the game's callback, its copies to video memory and its tasks, with the display's
// registers saying that this is the blank, which effects read before they set their affine registers. The console
// captures the armed display here too, also while the game waits inside a tick.
static void VBlank(bool capture) {
    PC_GX_REG16(0x04000006) = 192;
    reg_GX_DISPSTAT |= REG_GX_DISPSTAT_VBLK_MASK;
    if (capture)
        PcGx_Capture();
    GFL_VBlankExecCallback();
    NNS_GfdDoVramTransfer();
    PcHeap_Uploaded();
    GFL_TCBMgrUpdate(vblank);
    GFL_BGSysUpdate();
    reg_GX_DISPSTAT &= ~REG_GX_DISPSTAT_VBLK_MASK;
    PC_GX_REG16(0x04000006) = 0;
}

// Which processes fill a wide scene with their 3D, and the shape it is projected in
static void ShapeScene(const GameProcFunctions *current) {
    static const GameProcFunctions *const wide[] = { &FIELDMAP_PROC_FUNCS,
                                                     &gDemo3DProcFunctions,
                                                     &BATTLE_PROC_FUNCTIONS,
                                                     &TITLE_PROC_FUNCTIONS,
                                                     &PselProcFunctions,
                                                     &EVOLUTION_DEMO_PROC_FUNCTIONS,
                                                     &EGG_DEMO_PROC_FUNCTIONS };
    PcGx.wide_scene = false;
    for (u32 i = 0; i < SDL_arraysize(wide); i++)
        PcGx.wide_scene |= current == wide[i];
    // The new game's introduction keeps its 4:3 picture, and what stands at the picture's sides (the gradient, the
    // ground, the checked bands behind the choice of a boy or a girl and behind the rival) goes on to the frame's
    // edges (pc/gx_video.c)
    PcGx.edge_extend = current == &INTRO_PROC_FUNCTIONS;
    PcGx.projection_scale_y = 1;
    PcGx.projection_shift_y = 0;
    PcBattleUi_Projection(&PcGx.projection_scale_y, &PcGx.projection_shift_y);
    // The game's 3D is made for 4:3; a wide scene fills the scene's own shape, so that nothing is stretched at
    // any window from 4:3 to 21:9
    const PcUiSpace *space = PcUiSpace_Get();
    PcGx.projection_scale_x = (4.0f / 3) / PcUiSpace_SceneAspect(space) * PcGx.projection_scale_y;
    // The introduction's figures keep the size of its picture
    if (PcGx.edge_extend && space->scene.height)
        PcGx.projection_scale_x *= PcUiSpace_PictureScale(space) * space->frame.height / space->scene.height;
}

// The pointer's button, or a test script's press, as a touch of this tick
static void SampleTouch(void) {
    // A click on the question before leaving is not a touch, nor is its button until it has been let go
    static bool answerClick;
    answerClick = PcOverlayUi_Leaving() || (answerClick && (SDL_GetMouseState(NULL, NULL) & SDL_BUTTON_LMASK));
    // These screens of the port take the pointer themselves
    const bool taken = answerClick || PcSceneSpeech_IsActive() || PcBattleUi_IsActive() || PcDexUi_IsActive() ||
                       PcPartyUi_IsActive() || PcMenuUi_IsActive();
    const bool down = !taken && ((SDL_GetMouseState(NULL, NULL) & SDL_BUTTON_LMASK) != 0 ||
                                 PcBootTest_Touch(NULL, NULL) || PcBootTest_Press(NULL, NULL));
    touchPressed = down && !mouseHeld;
    mouseHeld = down;
    tapped = false;
}

// What the console keeps going beside the game's processes, once a tick and in this order
static void (*const services[])(void) = { PcAudio_Update,        RTCCache_Update,  GFL_NetErrUpdate,
                                          GameBeaconSys_Update,  PassPower_Update, BrightnessController_Update,
                                          GFL_FadeUpdate,        GFL_WipeMain };

void PcBoot_Update(void) {
    const GameProcFunctions *current = GCTX_ProcMgrCurrentFunctions();
    PcBootTest_Update();
    // The console drew a frame of the field in two halves, and with every piece of ground in view one of them in the
    // first. The port draws the second half's list alone: all the ground belongs in it. Not once the field closes: it
    // frees its ground a tick or more before it is gone itself.
    Field *field = current == &FIELDMAP_PROC_FUNCS && g_GameSystem ? GSYS_GetField(g_GameSystem) : NULL;
    if (field && Field_CheckMapLoadFinished(field))
        Field_GetG3DMapper(field)->phase1MaxChunkCount = 0;
    ShapeScene(current);
    SampleTouch();
    GCTX_HIDUpdateKeypad();
    input.frameCount++;
    ticks++;
    waitsInTick = 0;
    PcOsVBlankCount++;
    for (u32 i = 0; i < SDL_arraysize(services); i++)
        services[i]();
    VBlank(false);
    if (!completed && GFL_ProcMgrUpdate(manager) == 0) {
        // Started at its menu, the game has nothing under it: a screen that took the menu's place and ended, as one that
        // is not here yet does, would leave a black window. The menu comes back.
        completed = GCTX_ProcMgrIsStopping();
        if (!completed)
            QueueGameProc(manager, OVERLAY_NONE, &START_MENU_PROC_FUNCTIONS, NULL);
    }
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
    PcBootTest_Stop();
    PcBootScene_Stop();
    for (unsigned i = 0; i < SDL_arraysize(paths); i++) {
        SDL_free(paths[i]);
        paths[i] = NULL;
    }
}
bool PcBoot_InGame(void) {
    return g_GameSystem != NULL;
}
u64 PcBoot_Ticks(void) {
    return ticks;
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

// The port's screens, in the order they take their keys from the pad: what one takes, neither the next ones nor the
// game see
static u16 (*const keyTakers[])(u16) = { PcDexUi_FilterKeys,     PcPartyUi_FilterKeys,        PcMenuUi_FilterKeys,
                                         PcBattleUi_FilterKeys,  PcXtransceiverUi_FilterKeys, PcOverlayUi_FilterKeys,
                                         PcStartUi_FilterKeys,   PcBoxUi_FilterKeys };

static u16 FilterKeys(u16 keys) {
    static u16 answered;
    PcUiWalk_BeginTick();
    keys |= pendingBackKeys;
    pendingBackKeys = 0;
    // The question before leaving takes every key, whatever screen is under it: none of that screen's own readers
    // sees them.
    if (PcOverlayUi_Leaving()) {
        answered = 0xffff;
        return PcOverlayUi_FilterKeys(keys);
    }
    // A key that was down when the question was answered is not a press in the screen under it
    answered &= keys;
    keys &= ~answered;
    for (u32 i = 0; i < SDL_arraysize(keyTakers); i++)
        keys = keyTakers[i](keys);
    return keys;
}

bool PcBoot_HandleEvent(const SDL_Event *event) {
    if (event->type != SDL_EVENT_KEY_DOWN || event->key.scancode != SDL_SCANCODE_ESCAPE)
        return false;
    // Escape is one press of B, however long it is held
    pendingBackKeys |= event->key.repeat ? 0 : PAD_BUTTON_B;
    return true;
}

// The buttons of the player's keyboard and pad, as the screen that is up reads them
static u16 HostPad(void) {
    if (PcOverlayUi_Leaving())
        return PcUi_KeyboardPad(true);
    if (PcNamingUi_IsActive())
        return PcNamingUi_Pad();
    const bool fieldMenu = FieldMenu_IsOpenNative();
    u16 pad = PcUi_KeyboardPad(fieldMenu || PcMenuUi_IsActive() || PcDexUi_IsActive() || PcPartyUi_IsActive() ||
                               PcBattleUi_IsActive() || PcStartUi_SavesOpen());
    if (fieldMenu && SDL_GetKeyboardState(NULL)[SDL_SCANCODE_ESCAPE])
        pad |= PAD_BUTTON_B;
    return pad;
}

u16 PcPad_Read(void) {
    u16 pad;
    if (!PcBootTest_Replay(&pad))
        pad = HostPad();
    return FilterKeys(pad);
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
    // As a door is entered, a trainer card opened or a map's people loaded, the game waits for a frame or two within its
    // tick. Nothing here has to pass meanwhile, and time slept is only a picture that stands still. A loop that goes on
    // waiting, for a key or for the other console, still goes at the console's pace.
    if (++waitsInTick > 8)
        SDL_Delay(16);
    PcOsVBlankCount++;
    VBlank(true);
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
    int percent = -1;
    // The game's levels run from 0 to 5; a machine on mains power, or one that cannot tell, counts as full
    if (SDL_GetPowerInfo(NULL, &percent) != SDL_POWERSTATE_ON_BATTERY || percent < 0)
        return 5;
    return (percent + 19) / 20;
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
    unsigned tx, ty;
    if (PcBootTest_Touch(&tx, &ty)) {
        *x = tx;
        *y = ty;
        return TRUE;
    }
    float mouseX, mouseY, pixelX, pixelY, canvasX, canvasY;
    SDL_GetMouseState(&mouseX, &mouseY);
    // The same way to the game's picture as every other pointer takes (video.c, ui_space.c)
    if ((!PcBootTest_Press(&pixelX, &pixelY) &&
         !PcVideo_PointerPixels(SDL_GetMouseFocus(), mouseX, mouseY, &pixelX, &pixelY)) ||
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
    if (PcBoxUi_SearchActive())
        return FALSE; // the port's panel: its clicks are taps it makes itself
    if (PcBoxUi_IsActive()) {
        return PcBoxUi_Touch(canvasX * PC_UI_WIDTH / PC_CANVAS_WIDTH, canvasY * PC_UI_HEIGHT / PC_CANVAS_HEIGHT, x, y);
    }
    const PcViewport picture = PcMenu_TouchScreen();
    if (canvasX < picture.x || canvasX >= picture.x + picture.width || canvasY < picture.y || canvasY >= picture.y + picture.height)
        return FALSE;
    *x = (u32)((canvasX - picture.x) * 256 / picture.width);
    *y = (u32)((canvasY - picture.y) * 192 / picture.height);
    return TRUE;
}
static bool Hits(const TouchRect *rect, u32 x, u32 y) {
    // A circle's record holds its centre's X and Y and its radius where a rectangle's holds three of its sides
    if (rect->top == TOUCH_RECT_CIRCLE) {
        const u32 dx = x - rect->bottom, dy = y - rect->left;
        return dx * dx + dy * dy < (u32)rect->right * rect->right;
    }
    // One comparison for each axis: before the first edge the difference wraps round to a large number
    return x - rect->left <= (u32)(rect->right - rect->left) && y - rect->top <= (u32)(rect->bottom - rect->top);
}
s32 GFL_HIDGetTouchRectAt(const TouchRect *rects, u32 x, u32 y) {
    for (s32 i = 0; rects[i].top != TOUCH_RECT_END; i++)
        if (rects[i].top != TOUCH_RECT_SKIP && Hits(&rects[i], x, y))
            return i;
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
// A screen the port does not have. It opens, says so and closes at once, so that the game goes on from where it asked for
// it; stopping lost the player what they had not saved. Most callers clear the answer first and take that for "nothing
// chosen". The three with a way to leave do not, and are given the answer of a player who left.
static void LeaveIrcMenu(void *param) {
    ((EventIRCWork *)param)->mode = IRCBATTLEMATCH_RESULT_QUIT;
}
static void LeaveIrcBattle(void *param) {
    ((IrcBattleMatchParam *)param)->result = IRCBATTLEMATCH_RESULT_QUIT;
}
static void LeaveWifiSubway(void *param) {
    ((WifiBSubwayParam *)param)->result = WIFI_BSUBWAY_RESULT_CANCEL;
}
static const struct {
    const char *name;
    bool menuEntry; // of the main menu: it stays up, for the port to say why it cannot be used (pc/screens/extras.c)
    void (*leave)(void *param);
} unready[] = {
    { "MYSTERY_GIFT_PROC_FUNCTIONS", true, NULL },       { "WIFIBATTLEMATCH_PROC_FUNCTIONS", true, NULL },
    { "GAME_SYNC_SETTINGS_PROC_FUNCTIONS", true, NULL }, { "DWC_UTILITY_RESET_PROC_FUNCTIONS", true, NULL },
    { "MIC_TEST_PROC_FUNCTIONS", true, NULL },           { "MB_PARENT_PROC_FUNCTIONS", true, NULL },
    { "IRC_MENU_PROC", false, LeaveIrcMenu },            { "IRCBATTLEMATCH_PROC_FUNCTIONS", false, LeaveIrcBattle },
    { "WIFI_BSUBWAY_PROC_FUNCTIONS", false, LeaveWifiSubway },
};
static const char *absent;
static bool absentShown;
const char *PcBoot_Absent(void) {
    return absentShown ? absent : NULL;
}
static BOOL AbsentStep(GameProc *process, u32 *state, void *param, void *work) {
    (void)process;
    (void)state;
    (void)param;
    (void)work;
    return TRUE;
}
static BOOL AbsentMain(GameProc *process, u32 *state, void *param, void *work) {
    (void)process;
    (void)state;
    (void)work;
    for (u32 i = 0; i < SDL_arraysize(unready); i++) {
        if (SDL_strcmp(absent, unready[i].name) != 0)
            continue;
        if (unready[i].menuEntry) {
            absentShown = !GCTX_ProcMgrIsStopping() && !(GCTX_HIDGetPressedKeys() & (PAD_BUTTON_A | PAD_BUTTON_B));
            return !absentShown;
        }
        unready[i].leave(param);
    }
    char text[256];
    SDL_snprintf(text, sizeof(text), "This part of the game is not in this version yet, so it was skipped.\n\n(%s)", absent);
    PcLog_Tell("Not here yet", text);
    return TRUE;
}
static const GameProcFunctions absentFunctions = { AbsentStep, AbsentMain, AbsentStep };

static void OpenSave(void) {
    if (!PcSave_Init())
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Opening native save: %s", SDL_GetError());
}
static void TimeDex(void) {
    if (traceDex) {
        dexOpenTime = SDL_GetTicksNS();
        dexOpenTick = ticks;
    }
}
void PcBoot_DexFirstFrame(void) {
    if (dexOpenTime && PcDexUi_IsActive()) {
        SDL_Log("Pokédex first frame: %.1f ms, %llu game ticks", (SDL_GetTicksNS() - dexOpenTime) / 1000000.0,
                (unsigned long long)(ticks - dexOpenTick));
        dexOpenTime = 0;
    }
}

// The processes the port has, by the names the game asks for them by, and what has to happen as one is asked for
#define PROCESS(symbol) { #symbol, &symbol, NULL }
static const struct {
    const char *name;
    const GameProcFunctions *functions;
    void (*asked)(void);
} processes[] = {
    PROCESS(gDemo3DProcFunctions),
    PROCESS(CONTINUE_PROC_FUNCTIONS),
    PROCESS(CONFIG_PANEL_PROC_FUNCTIONS),
    PROCESS(FIELDMAP_PROC_FUNCS),
    PROCESS(BATTLE_PROC_FUNCTIONS),
    PROCESS(EVENT_BATTLE_RETURN_PROC_FUNCTIONS),
    PROCESS(POKEDEX_REGISTRATION_PROC_FUNCTIONS),
    PROCESS(EVOLUTION_DEMO_PROC_FUNCTIONS),
    PROCESS(GAMESYSTEM_PROC_FUNCTIONS),
    PROCESS(INTRO_PROC_FUNCTIONS),
    PROCESS(NAME_ENTRY_PROC_FUNCTIONS),
    PROCESS(NEW_GAME_PROC_FUNCTIONS),
    PROCESS(PselProcFunctions),
    PROCESS(POKELIST_PROC_FUNCTIONS),
    PROCESS(PSTATUS_PROC_FUNCTIONS),
    PROCESS(BAG_PROC_FUNCTIONS),
    PROCESS(MAILSYS_PROC_FUNCTIONS),
    PROCESS(TOWNMAP_PROC_FUNCTIONS),
    PROCESS(BATTLE_LOSE_MESSAGE_PROC_FUNCTIONS),
    PROCESS(HALL_OF_FAME_DEMO_PROC_FUNCTIONS),
    PROCESS(STAFF_ROLL_PROC_FUNCTIONS),
    PROCESS(THE_END_PROC_FUNCTIONS),
    PROCESS(GAME_CLEAR_SAVE_PROC_FUNCTIONS),
    PROCESS(UNOVA_LINK_PROC_FUNCTIONS),
    PROCESS(BOX2_PROC_FUNCTIONS),
    PROCESS(EGG_DEMO_PROC_FUNCTIONS),
    PROCESS(MoveTutorProcFunctions),
    PROCESS(MAILBOX_PROC_FUNCTIONS),
    PROCESS(WIFI_NOTE_PROC_FUNCTIONS),
    PROCESS(HALL_OF_FAME_PC_PROC_FUNCTIONS),
    PROCESS(PKWD_BRIEFING_PROC_FUNCTIONS),
    PROCESS(PKWD_SELECTSCREEN_PROC_FUNCTIONS),
    PROCESS(PKWD_COUNT_PROC_FUNCTIONS),
    PROCESS(PKWD_BOOK_PROC_FUNCTIONS),
    PROCESS(PKWD_RECORD_MONITOR_PROC_FUNCTIONS),
    PROCESS(PKWD_BRIEFING_CREDITS_PROC_FUNCTIONS),
    PROCESS(PMS_INPUT_PROC_FUNCTIONS),
    PROCESS(SUBWAY_MAP_PROC_FUNCTIONS),
    PROCESS(BADGE_VIEW_PROC_FUNCTIONS),
    PROCESS(gManualProcFunctions),
    PROCESS(MONOLITH_PROC_FUNCTIONS),
    PROCESS(MARINE_TUBE_BOARD_PROC_FUNCTIONS),
    PROCESS(NATIONAL_POKEDEX_AWARD_PROC_FUNCTIONS),
    PROCESS(REGIONAL_POKEDEX_AWARD_PROC_FUNCTIONS),
    PROCESS(TH_AWARD_PROC_FUNCTIONS),
    PROCESS(MEDALBOX_PROC_FUNCTIONS),
    PROCESS(MedalInfo_ProcFunctions),
    PROCESS(MedalInfoBeacon_ProcFunctions),
    PROCESS(WBT_LIST_PROC_FUNCTIONS),
    PROCESS(WIN_RECORD_PROC_FUNCTIONS),
    PROCESS(FMISSION_APP_PROC_FUNCTIONS),
    PROCESS(GPOWER_APP_PROC_FUNCTIONS),
    PROCESS(XTRANSCEIVER_PROC_FUNCTIONS),
    PROCESS(TRCARD_SYS_PROC_FUNCTIONS),
    PROCESS(PMS_SELECT_PROC_FUNCTIONS),
    PROCESS(TITLE_PROC_FUNCTIONS),
    PROCESS(BOOT_SCREENS_PROC_FUNCTIONS),
    PROCESS(CDEMO_PROC_FUNCTIONS),
    PROCESS(WIFILOGIN_PROC_FUNCTIONS),
    PROCESS(WIFILOGOUT_PROC_FUNCTIONS),
    { "POKEDEX_PROC_FUNCTIONS", &POKEDEX_PROC_FUNCTIONS, TimeDex },
    { "START_MENU_PROC_FUNCTIONS", &START_MENU_PROC_FUNCTIONS, OpenSave },
    { "DELETE_SAVE_PROC_FUNCTIONS", &DELETE_SAVE_PROC_FUNCTIONS, OpenSave },
};

const GameProcFunctions *PcProc_Find(const char *name) {
    SDL_Log("Starting original application %s at tick %llu", name, (unsigned long long)ticks);
    for (u32 i = 0; i < SDL_arraysize(processes); i++) {
        if (SDL_strcmp(name, processes[i].name) != 0)
            continue;
        if (processes[i].asked)
            processes[i].asked();
        return processes[i].functions;
    }
    absent = name;
    return &absentFunctions;
}
const char *PcBoot_ProcessName(void) {
    const GameProcFunctions *current = GCTX_ProcMgrCurrentFunctions();
    if (current == &absentFunctions)
        return absent;
    for (u32 i = 0; i < SDL_arraysize(processes); i++)
        if (processes[i].functions == current)
            return processes[i].name;
    return "a process of another's own";
}
BOOL GFL_OvlLoad(u32 overlayId) {
    // Native function references are resolved by the linker; overlay code stays resident.
    // Application entry points are checked separately by PcProc_Find.
    PcPokestar_OverlayLoaded(overlayId, true);
    return TRUE;
}
void GFL_OvlUnload(u32 overlayId) {
    PcPokestar_OverlayLoaded(overlayId, false);
}
void OS_Halt(void) {
    GFL_DebugAssertFailEx(__FILE__, __LINE__, "Unexpected halt in native process manager");
}
void OS_Terminate(void) {
    GFL_DebugAssertFailEx(__FILE__, __LINE__, "Original game requested termination");
}
