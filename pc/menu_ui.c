#include "link_ui.h"
#include "menu_ui.h"
#include "app/config_panel.h"
#include "app/itemmenu.h"
#include "app/p_status.h"
#include "app/pms_input.h"
#include "app/townmap.h"
#include "field/mailsys.h"
#include "gx_backend.h"
#include "menu_apps.h"
#include "save_ui.h"
#include "screens/screens.h"
#include "settings_ui.h"
#include "trainer_ui.h"
#include "ui_widgets.h"

typedef enum {
    MENU_NONE,
    MENU_SAVE,
    MENU_TRAINER,
    MENU_LINK,
    MENU_BAG,
    MENU_SUMMARY,
    MENU_MAIL,
    MENU_PHRASE,
    MENU_MAP,
    MENU_SETTINGS,
    MENU_SCREEN // One of pc/screens
} MenuKind;
static const PcScreen controllers[] = {
    [MENU_SETTINGS] = { NULL, PcSettingsUi_Reset, PcSettingsUi_Draw, PcSettingsUi_FilterKeys, PcSettingsUi_HandleEvent },
    [MENU_BAG] = { NULL, PcMenuBag_Reset, PcMenuBag_Draw, PcMenuBag_FilterKeys, PcMenuBag_HandleEvent },
    [MENU_SUMMARY] = { NULL, PcMenuSummary_Reset, PcMenuSummary_Draw, PcMenuSummary_FilterKeys, PcMenuSummary_HandleEvent },
    [MENU_MAIL] = { NULL, PcMenuMail_Reset, PcMenuMail_Draw, PcMenuMail_FilterKeys, PcMenuMail_HandleEvent },
    [MENU_PHRASE] = { NULL, PcMenuPhrase_Reset, PcMenuPhrase_Draw, PcMenuPhrase_FilterKeys, PcMenuPhrase_HandleEvent },
    [MENU_MAP] = { NULL, PcMenuMap_Reset, PcMenuMap_Draw, PcMenuMap_FilterKeys, PcMenuMap_HandleEvent }
};
static const PcScreen *const screens[] = {
    &PcScreenTutor,
    &PcScreenMailbox,
    &PcScreenHallOfFame,
    &PcScreenManual,
    &PcScreenMonolith,
    &PcScreenPassPower,
    &PcScreenMission,
    &PcScreenPalPad,
    &PcScreenBoards,
    &PcScreenDiplomas,
    &PcScreenPokestar,
    &PcScreenFacilities,
    &PcScreenMedals,
    &PcScreenExtras,
};
static const PcScreen *screen;
static MenuKind active;
static const void *owner;

static MenuKind Current(const void **current) {
    *current = NULL;
    ConfigPanelNativeState settings;
    if (ConfigPanel_GetNativeState(&settings)) {
        *current = settings.font;
        return MENU_SETTINGS;
    }
    if (PcSaveUi_IsActive())
        return MENU_SAVE;
    if (PcTrainerUi_IsActive())
        return MENU_TRAINER;
    if (PcLinkUi_IsActive())
        return MENU_LINK;
    if ((*current = PMSInput_GetNativeWork()))
        return MENU_PHRASE;
    if ((*current = MailSys_GetNativeWork()))
        return MENU_MAIL;
    if ((*current = ItemMenu_GetNativeWork()))
        return MENU_BAG;
    if ((*current = PStatus_GetNativeWork()))
        return MENU_SUMMARY;
    TownMapNativeState map;
    if (TownMap_GetNativeState(&map)) {
        *current = map.font;
        return MENU_MAP;
    }
    for (u32 i = 0; i < SDL_arraysize(screens); i++)
        if ((*current = screens[i]->owner())) {
            screen = screens[i];
            return MENU_SCREEN;
        }
    return MENU_NONE;
}

static const PcScreen *Controller(MenuKind kind) {
    return kind == MENU_SCREEN ? screen : &controllers[kind];
}

static MenuKind Sync(void) {
    const void *current;
    MenuKind kind = Current(&current);
    if (active != kind || owner != current) {
        if (Controller(active)->reset)
            Controller(active)->reset();
        if (kind == MENU_SCREEN && screen->reset)
            screen->reset();
        active = kind;
        owner = current;
    }
    return kind;
}

bool PcMenuUi_IsActive(void) {
    const void *current;
    return Current(&current) != MENU_NONE;
}
Uint16 PcMenuUi_FilterKeys(Uint16 keys) {
    MenuKind kind = Sync();
    if (kind == MENU_SAVE)
        return PcSaveUi_FilterKeys(keys);
    PcSaveUi_FilterKeys(0);
    if (kind == MENU_TRAINER)
        return PcTrainerUi_FilterKeys(keys);
    PcTrainerUi_FilterKeys(0);
    if (kind == MENU_LINK)
        return PcLinkUi_FilterKeys(keys);
    PcLinkUi_FilterKeys(0);
    return Controller(kind)->filter ? Controller(kind)->filter(keys) : keys;
}
bool PcMenuUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    MenuKind kind = Sync();
    if (kind == MENU_SAVE)
        return PcSaveUi_HandleEvent(video, event);
    if (kind == MENU_TRAINER)
        return PcTrainerUi_HandleEvent(video, event);
    if (kind == MENU_LINK)
        return PcLinkUi_HandleEvent(video, event);
    return Controller(kind)->event && Controller(kind)->event(video, event);
}
bool PcMenuUi_Draw(void) {
    MenuKind kind = Sync();
    if (kind == MENU_SAVE)
        return PcSaveUi_Draw();
    if (kind == MENU_TRAINER)
        return PcTrainerUi_Draw();
    if (kind == MENU_LINK)
        return PcLinkUi_Draw();
    if (kind == MENU_NONE)
        return false;
    PcGx.vertex_count = 0;
    PcGx.composite_scene = false;
    if (!PcUi_Begin()) {
        PcGx.failed = true;
        SDL_strlcpy(PcGx.error, "Unable to load the bundled menu font", sizeof(PcGx.error));
        return true;
    }
    return Controller(kind)->draw();
}
