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

// Every full-screen menu is a PcScreen: the ones below, then those of pc/screens. An owner says what of the game's the
// menu shows, NULL while it is not on the screen.
static const void *SettingsOwner(void) {
    ConfigPanelNativeState state;
    return ConfigPanel_GetNativeState(&state) ? state.font : NULL;
}
static const void *SaveOwner(void) {
    return PcSaveUi_IsActive() ? "save" : NULL;
}
static const void *TrainerOwner(void) {
    return PcTrainerUi_IsActive() ? "trainer" : NULL;
}
static const void *LinkOwner(void) {
    return PcLinkUi_IsActive() ? "link" : NULL;
}
static const void *PhraseOwner(void) {
    return PMSInput_GetNativeWork();
}
static const void *MailOwner(void) {
    return MailSys_GetNativeWork();
}
static const void *BagOwner(void) {
    return ItemMenu_GetNativeWork();
}
static const void *SummaryOwner(void) {
    return PStatus_GetNativeWork();
}
static const void *MapOwner(void) {
    TownMapNativeState state;
    return TownMap_GetNativeState(&state) ? state.font : NULL;
}

static const PcScreen settings = { SettingsOwner, PcSettingsUi_Reset, PcSettingsUi_Draw, PcSettingsUi_FilterKeys,
                                   PcSettingsUi_HandleEvent };
// These three draw their frames whole, clear themselves, and are told of every tick
static const PcScreen save = { SaveOwner, NULL, PcSaveUi_Draw, PcSaveUi_FilterKeys, PcSaveUi_HandleEvent };
static const PcScreen trainer = { TrainerOwner, NULL, PcTrainerUi_Draw, PcTrainerUi_FilterKeys,
                                  PcTrainerUi_HandleEvent };
static const PcScreen link = { LinkOwner, NULL, PcLinkUi_Draw, PcLinkUi_FilterKeys, PcLinkUi_HandleEvent };
static const PcScreen phrase = { PhraseOwner, PcMenuPhrase_Reset, PcMenuPhrase_Draw, PcMenuPhrase_FilterKeys,
                                 PcMenuPhrase_HandleEvent };
static const PcScreen mail = { MailOwner, PcMenuMail_Reset, PcMenuMail_Draw, PcMenuMail_FilterKeys,
                               PcMenuMail_HandleEvent };
static const PcScreen bag = { BagOwner, PcMenuBag_Reset, PcMenuBag_Draw, PcMenuBag_FilterKeys,
                              PcMenuBag_HandleEvent };
static const PcScreen summary = { SummaryOwner, PcMenuSummary_Reset, PcMenuSummary_Draw, PcMenuSummary_FilterKeys,
                                  PcMenuSummary_HandleEvent };
static const PcScreen map = { MapOwner, PcMenuMap_Reset, PcMenuMap_Draw, PcMenuMap_FilterKeys,
                              PcMenuMap_HandleEvent };

// The first whose owner is not NULL is the one on the screen
static const PcScreen *const menus[] = {
    &settings,
    &save,
    &trainer,
    &link,
    &phrase,
    &mail,
    &bag,
    &summary,
    &map,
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
// Where those of pc/screens start: they are also started afresh when they come up
enum { FIRST_SCREEN = 9 };
static const PcScreen *const wholeFrame[] = { &save, &trainer, &link };

static const PcScreen *active;
static const void *owner;

static const PcScreen *Current(const void **current, bool *screen) {
    for (u32 i = 0; i < SDL_arraysize(menus); i++) {
        if ((*current = menus[i]->owner())) {
            if (screen)
                *screen = i >= FIRST_SCREEN;
            return menus[i];
        }
    }
    return NULL;
}

static const PcScreen *Sync(void) {
    const void *current;
    bool screen = false;
    const PcScreen *menu = Current(&current, &screen);
    if (active != menu || owner != current) {
        if (active && active->reset)
            active->reset();
        if (screen && menu->reset)
            menu->reset();
        active = menu;
        owner = current;
    }
    return menu;
}

static bool DrawsWholeFrame(const PcScreen *menu) {
    for (u32 i = 0; i < SDL_arraysize(wholeFrame); i++)
        if (wholeFrame[i] == menu)
            return true;
    return false;
}

bool PcMenuUi_IsActive(void) {
    const void *current;
    return Current(&current, NULL) != NULL;
}

Uint16 PcMenuUi_FilterKeys(Uint16 keys) {
    const PcScreen *menu = Sync();
    // One that is not on the screen is given no keys, so that it forgets what it was holding
    for (u32 i = 0; i < SDL_arraysize(wholeFrame); i++) {
        if (wholeFrame[i] == menu)
            return menu->filter(keys);
        wholeFrame[i]->filter(0);
    }
    return menu && menu->filter ? menu->filter(keys) : keys;
}

bool PcMenuUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    const PcScreen *menu = Sync();
    return menu && menu->event && menu->event(video, event);
}

bool PcMenuUi_Draw(void) {
    const PcScreen *menu = Sync();
    if (!menu)
        return false;
    if (!DrawsWholeFrame(menu)) {
        PcGx.vertex_count = 0;
        PcGx.composite_scene = false;
        if (!PcUi_Begin()) {
            PcGx.failed = true;
            SDL_strlcpy(PcGx.error, "Unable to load the bundled menu font", sizeof(PcGx.error));
            return true;
        }
    }
    return menu->draw();
}
