#include "glyph.h"
#include "dialogue_text.h"
#include "save/box.h"
#include "app/local_tvt/local_tvt_common.h"
#include "save/hollow_rival_savedata.h"
#include "field/field_g3d_mapper.h"
#include "field/player_state.h"
#include "constants/arc.h"
#include "constants/text_banks.h"
#include "gfl/msg.h"
#include "gfl/str.h"
#include "ui_space.h"
#include "boot.h"
#include "log.h"
#include "boot_internal.h"
#include "app/ircbattlematch.h"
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
#include "demo/egg_demo.h"
#include "scene_speech.h"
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
#include "heap.h"
#include "menu_apps.h"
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
#include "screens/pokestar_set.h"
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
#include "ui_input.h"
#include "xtransceiver_ui.h"
#include <SDL3/SDL.h>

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
static char *replayData;
static const char *replayCursor;
static unsigned long long replayFrame;
static unsigned replayKeys, replayNextKeys;
static TCBManager *vblank, *hblank;
static NNSGfdVramTransferTask vramTransfers[48];
static u16 pendingBackKeys;
static unsigned waitsInTick;

bool PcBoot_Start(const char *root, PcBootEntry entry) {
    ticks = 0;
    pendingBackKeys = 0;
    traceDex = SDL_getenv("POKEBW2_TRACE_DEX") != NULL;
    dexOpenTime = 0;
    PcOsVBlankCount = 0;
    input.frameCount = 0;
    PcFs_SetRoot(root);
    NNS_GfdInitVramTransferManager(vramTransfers, SDL_arraysize(vramTransfers));
    PcHeap_SetUploads(vramTransfers, SDL_arraysize(vramTransfers));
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
void PcBoot_Update(void) {
    const GameProcFunctions *current = GCTX_ProcMgrCurrentFunctions();
    PcBootTest_Update();
    // The console drew a frame of the field in two halves, and with every piece of ground in view one of them in the
    // first. The port draws the second half's list alone: all the ground belongs in it. Not once the field closes: it
    // frees its ground a tick or more before it is gone itself.
    Field *field = current == &FIELDMAP_PROC_FUNCS && g_GameSystem ? GSYS_GetField(g_GameSystem) : NULL;
    if (field && Field_CheckMapLoadFinished(field))
        Field_GetG3DMapper(field)->phase1MaxChunkCount = 0;
    BOOL battleScene = current == &BATTLE_PROC_FUNCTIONS;
    PcGx.wide_scene = current == &FIELDMAP_PROC_FUNCS || current == &gDemo3DProcFunctions || battleScene ||
                      current == &TITLE_PROC_FUNCTIONS || current == &PselProcFunctions || current == &EVOLUTION_DEMO_PROC_FUNCTIONS ||
                      current == &EGG_DEMO_PROC_FUNCTIONS;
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
    // The introduction's figures keep the size of its picture
    const PcUiSpace *space = PcUiSpace_Get();
    if (PcGx.edge_extend && space->scene.height)
        PcGx.projection_scale_x *= PcUiSpace_PictureScale(space) * space->frame.height / space->scene.height;
    // A click on the question before leaving is not a touch, nor is its button until it has been let go
    static bool answerClick;
    answerClick = PcOverlayUi_Leaving() || (answerClick && (SDL_GetMouseState(NULL, NULL) & SDL_BUTTON_LMASK));
    bool mouseDown = !answerClick && !PcSceneSpeech_IsActive() && !PcBattleUi_IsActive() && !PcDexUi_IsActive() && !PcPartyUi_IsActive() && !PcMenuUi_IsActive() &&
                     ((SDL_GetMouseState(NULL, NULL) & SDL_BUTTON_LMASK) != 0 || PcBootTest_Touch(NULL, NULL) ||
                      PcBootTest_Press(NULL, NULL));
    touchPressed = mouseDown && !mouseHeld;
    mouseHeld = mouseDown;
    tapped = false;
    GCTX_HIDUpdateKeypad();
    input.frameCount++;
    ticks++;
    waitsInTick = 0;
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
    PcHeap_Uploaded();
    GFL_TCBMgrUpdate(vblank);
    GFL_BGSysUpdate();
    reg_GX_DISPSTAT &= ~REG_GX_DISPSTAT_VBLK_MASK;
    PC_GX_REG16(0x04000006) = 0;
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
    SDL_free(replayData);
    replayData = NULL;
    replayCursor = NULL;
    PcBootScene_Stop();
    for (unsigned i = 0; i < SDL_arraysize(paths); i++) {
        SDL_free(paths[i]);
        paths[i] = NULL;
    }
}
bool PcBoot_InGame(void) {
    return g_GameSystem != NULL;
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
    PcUiWalk_BeginTick();
    keys |= pendingBackKeys;
    pendingBackKeys = 0;
    // The question before leaving takes every key, whatever screen is under it: none of that screen's own readers
    // sees them.
    static u16 answered;
    if (PcOverlayUi_Leaving()) {
        answered = 0xffff;
        return PcOverlayUi_FilterKeys(keys);
    }
    // A key that was down when the question was answered is not a press in the screen under it
    answered &= keys;
    keys &= ~answered;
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
                               PcBattleUi_IsActive() || FieldMenu_IsOpenNative() || PcStartUi_SavesOpen());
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
    // As a door is entered, a trainer card opened or a map's people loaded, the game waits for a frame or two within its
    // tick. Nothing here has to pass meanwhile, and time slept is only a picture that stands still. A loop that goes on
    // waiting, for a key or for the other console, still goes at the console's pace.
    if (++waitsInTick > 8)
        SDL_Delay(16);
    PcOsVBlankCount++;
    PC_GX_REG16(0x04000006) = 192;
    reg_GX_DISPSTAT |= REG_GX_DISPSTAT_VBLK_MASK;
    // Hardware captures the armed display on VBlank, including during synchronous waits.
    PcGx_Capture();
    GFL_VBlankExecCallback();
    NNS_GfdDoVramTransfer();
    PcHeap_Uploaded();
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
extern const GameProcFunctions DELETE_SAVE_PROC_FUNCTIONS;
extern GameProcFunctions MEDALBOX_PROC_FUNCTIONS, MedalInfo_ProcFunctions, MedalInfoBeacon_ProcFunctions;
extern const GameProcFunctions WBT_LIST_PROC_FUNCTIONS;
extern const GameProcFunctions WIN_RECORD_PROC_FUNCTIONS;
extern const GameProcFunctions FMISSION_APP_PROC_FUNCTIONS, GPOWER_APP_PROC_FUNCTIONS;
// A screen the port does not have. It opens, says so and closes at once, so that the game goes on from where it asked for
// it; stopping lost the player what they had not saved. Most callers clear the answer first and take that for "nothing
// chosen". The three in AbsentAnswer do not, and are given the answer of a player who left.
static const char *absent;
// The main menu's entries of those stay up instead, for the port to say why they cannot be used (pc/screens/extras.c)
static const char *const absentEntries[] = { "MYSTERY_GIFT_PROC_FUNCTIONS",       "WIFIBATTLEMATCH_PROC_FUNCTIONS",
                                             "GAME_SYNC_SETTINGS_PROC_FUNCTIONS", "DWC_UTILITY_RESET_PROC_FUNCTIONS",
                                             "MIC_TEST_PROC_FUNCTIONS",           "MB_PARENT_PROC_FUNCTIONS" };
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
static void AbsentAnswer(void *param) {
    if (SDL_strcmp(absent, "IRC_MENU_PROC") == 0)
        ((EventIRCWork *)param)->mode = IRCBATTLEMATCH_RESULT_QUIT;
    else if (SDL_strcmp(absent, "IRCBATTLEMATCH_PROC_FUNCTIONS") == 0)
        ((IrcBattleMatchParam *)param)->result = IRCBATTLEMATCH_RESULT_QUIT;
    else if (SDL_strcmp(absent, "WIFI_BSUBWAY_PROC_FUNCTIONS") == 0)
        ((WifiBSubwayParam *)param)->result = WIFI_BSUBWAY_RESULT_CANCEL;
}
static BOOL AbsentMain(GameProc *process, u32 *state, void *param, void *work) {
    char text[256];
    for (u32 i = 0; i < SDL_arraysize(absentEntries); i++)
        if (SDL_strcmp(absent, absentEntries[i]) == 0) {
            absentShown = !GCTX_ProcMgrIsStopping() && !(GCTX_HIDGetPressedKeys() & (PAD_BUTTON_A | PAD_BUTTON_B));
            return !absentShown;
        }
    AbsentAnswer(param);
    SDL_snprintf(text, sizeof(text), "This part of the game is not in this version yet, so it was skipped.\n\n(%s)", absent);
    PcLog_Tell("Not here yet", text);
    return AbsentStep(process, state, param, work);
}
static const GameProcFunctions absentFunctions = { AbsentStep, AbsentMain, AbsentStep };

static const GameProcFunctions *FindProcess(const char *name);
// The processes the game has asked for and their names, for PcBoot_ProcessName; four are begun without asking
static struct {
    const char *name;
    const GameProcFunctions *functions;
} known[80] = { { "FIELDMAP_PROC_FUNCS", &FIELDMAP_PROC_FUNCS },
                { "START_MENU_PROC_FUNCTIONS", &START_MENU_PROC_FUNCTIONS },
                { "TITLE_PROC_FUNCTIONS", &TITLE_PROC_FUNCTIONS },
                { "BATTLE_PROC_FUNCTIONS", &BATTLE_PROC_FUNCTIONS } };
const GameProcFunctions *PcProc_Find(const char *name) {
    const GameProcFunctions *functions = FindProcess(name);
    u32 i = 0;
    while (i < SDL_arraysize(known) - 1 && known[i].functions && known[i].functions != functions)
        i++;
    known[i].name = name;
    known[i].functions = functions;
    return functions;
}
const char *PcBoot_ProcessName(void) {
    const GameProcFunctions *current = GCTX_ProcMgrCurrentFunctions();
    for (u32 i = 0; i < SDL_arraysize(known) && known[i].functions; i++)
        if (known[i].functions == current)
            return known[i].name;
    return "a process of another's own";
}
static const GameProcFunctions *FindProcess(const char *name) {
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
        { "MEDALBOX_PROC_FUNCTIONS", &MEDALBOX_PROC_FUNCTIONS },
        { "MedalInfo_ProcFunctions", &MedalInfo_ProcFunctions },
        { "MedalInfoBeacon_ProcFunctions", &MedalInfoBeacon_ProcFunctions },
        { "WBT_LIST_PROC_FUNCTIONS", &WBT_LIST_PROC_FUNCTIONS },
        { "WIN_RECORD_PROC_FUNCTIONS", &WIN_RECORD_PROC_FUNCTIONS },
        { "FMISSION_APP_PROC_FUNCTIONS", &FMISSION_APP_PROC_FUNCTIONS },
        { "GPOWER_APP_PROC_FUNCTIONS", &GPOWER_APP_PROC_FUNCTIONS },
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
    const bool deleting = SDL_strcmp(name, "DELETE_SAVE_PROC_FUNCTIONS") == 0;
    if (deleting || SDL_strcmp(name, "START_MENU_PROC_FUNCTIONS") == 0) {
        if (!PcSave_Init())
            GFL_DebugAssertFailEx(__FILE__, __LINE__, "Opening native save: %s", SDL_GetError());
        return deleting ? &DELETE_SAVE_PROC_FUNCTIONS : &START_MENU_PROC_FUNCTIONS;
    }
    if (SDL_strcmp(name, "TITLE_PROC_FUNCTIONS") == 0)
        return &TITLE_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "BOOT_SCREENS_PROC_FUNCTIONS") == 0)
        return &BOOT_SCREENS_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "CDEMO_PROC_FUNCTIONS") == 0)
        return &CDEMO_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "WIFILOGIN_PROC_FUNCTIONS") == 0)
        return &WIFILOGIN_PROC_FUNCTIONS;
    if (SDL_strcmp(name, "WIFILOGOUT_PROC_FUNCTIONS") == 0)
        return &WIFILOGOUT_PROC_FUNCTIONS;
    absent = name;
    return &absentFunctions;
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

u64 PcBoot_Ticks(void) {
    return ticks;
}

void PcBoot_DexFirstFrame(void) {
    if (dexOpenTime && PcDexUi_IsActive()) {
        SDL_Log("Pokédex first frame: %.1f ms, %llu game ticks", (SDL_GetTicksNS() - dexOpenTime) / 1000000.0,
                (unsigned long long)(ticks - dexOpenTick));
        dexOpenTime = 0;
    }
}
