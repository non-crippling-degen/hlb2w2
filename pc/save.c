#include "save.h"
#include "dwc/bm.h"
#include "dwc/init.h"
#include "gfl/backup_system.h"
#include "nitro/host_card.h"
#include "save/join_avenue.h"
#include "save/save_control.h"
#include "settings.h"
#include "system/text_speed.h"
#include <SDL3/SDL.h>

static bool initialized;

u32 DWCi_GetGameCode(void) {
    return 0x4952414a; // The shared online game code used by DWCRapCommon_Init.
}
void DWC_Auth_GetId(DWCAuthWiFiId *id) {
    // No DS firmware Wi-Fi identity is provisioned on a new PC installation.
    SDL_memset(id, 0, sizeof(*id));
}

// Whether this run is a test's (save_guard.c), asked once
static bool Scripted(void) {
    static int scripted = -1;
    if (scripted < 0) {
        char **variables = SDL_GetEnvironmentVariables(SDL_GetEnvironment());
        scripted = PcSave_ScriptedRun((const char *const *)variables);
        SDL_free(variables);
    }
    return scripted == 1;
}

// The directory of the saves and the host's settings, with its separator
static bool Directory(char *path, size_t size) {
    const char *chosen = SDL_getenv("POKEBW2_SAVE_DIR");
    if (chosen) {
        SDL_CreateDirectory(chosen);
        return SDL_snprintf(path, size, "%s/", chosen) < (int)size;
    }
    if (Scripted()) {
        static bool said;
        if (!said)
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "A test run needs saves of its own: set POKEBW2_SAVE_FILE or "
                                                       "POKEBW2_SAVE_DIR. The player's saves are not opened.");
        said = true;
        return SDL_SetError("A test run may not open the player's saves");
    }
    char *directory = SDL_GetPrefPath("pokebw2", "pokebw2-pc");
    bool fits = directory && SDL_strlcpy(path, directory, size) < size;
    SDL_free(directory);
    return fits;
}
bool PcSave_HasProfiles(void) {
    return SDL_getenv("POKEBW2_SAVE_FILE") == NULL;
}
bool PcSave_ProfilePath(unsigned profile, char *path, size_t size) {
    const char *single = SDL_getenv("POKEBW2_SAVE_FILE");
    char directory[900];
    if (single)
        return !profile && SDL_strlcpy(path, single, size) < size;
    if (profile >= PC_SAVE_PROFILES || !Directory(directory, sizeof(directory)))
        return false;
    // The first is the save the port always had, under the name it always had
    if (!profile)
        return SDL_snprintf(path, size, "%sblack2.sav", directory) < (int)size;
    return SDL_snprintf(path, size, "%sblack2-%u.sav", directory, profile + 1) < (int)size;
}
bool PcSave_Path(char *path, size_t size) {
    return PcSave_ProfilePath(PcSave_HasProfiles() ? PcSettings_Get()->profile : 0, path, size);
}
bool PcSave_HostFilePath(char *path, size_t size) {
    const char *config = SDL_getenv("POKEBW2_CONFIG_FILE"), *single = SDL_getenv("POKEBW2_SAVE_FILE");
    char directory[900];
    if (config)
        return SDL_strlcpy(path, config, size) < size;
    // Beside a save named for a test the settings are that test's own, so no run of one touches the player's
    if (single)
        return SDL_snprintf(path, size, "%s.host.cfg", single) < (int)size;
    return Directory(directory, sizeof(directory)) && SDL_snprintf(path, size, "%shost.cfg", directory) < (int)size;
}

bool PcSave_LogPath(char *path, size_t size) {
    char directory[900];
    if (SDL_getenv("POKEBW2_SAVE_FILE") || Scripted() || !Directory(directory, sizeof(directory)))
        return false;
    return SDL_snprintf(path, size, "%slog.txt", directory) < (int)size;
}

bool PcSave_ScreenshotPath(char *path, size_t size) {
    const char *single = SDL_getenv("POKEBW2_SAVE_FILE");
    char directory[900], folder[960];
    SDL_Time now;
    SDL_DateTime date;
    if (!SDL_GetCurrentTime(&now) || !SDL_TimeToDateTime(now, &date, true))
        return false;
    if (single)
        return SDL_snprintf(path, size, "%s.%04d%02d%02d-%02d%02d%02d.bmp", single, date.year, date.month, date.day,
                            date.hour, date.minute, date.second) < (int)size;
    if (!Directory(directory, sizeof(directory)) ||
        SDL_snprintf(folder, sizeof(folder), "%sscreenshots", directory) >= (int)sizeof(folder) ||
        !SDL_CreateDirectory(folder))
        return false;
    return SDL_snprintf(path, size, "%s/pokebw2-%04d%02d%02d-%02d%02d%02d.bmp", folder, date.year, date.month,
                        date.day, date.hour, date.minute, date.second) < (int)size;
}

bool PcSave_Init(void) {
    if (initialized)
        return true;
    char path[1024];
    if (!PcSave_Path(path, sizeof(path)))
        return false;
    if (!PcCard_OpenBackup(path)) {
        // A save other than the first that cannot be opened must not keep the game from starting
        if (!PcSave_HasProfiles() || !PcSettings_Get()->profile)
            return false;
        // ...nor may the player save over save 1 without knowing: they are asked, and a run nobody watches stops
        char text[512];
        SDL_snprintf(text, sizeof(text), "Save %u cannot be opened:\n%s\n\nPlay save 1 instead?",
                     PcSettings_Get()->profile + 1, SDL_GetError());
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "%s", text);
        const SDL_MessageBoxButtonData buttons[] = {
            { SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 0, "Quit" },
            { 0, 1, "Play save 1" },
        };
        const SDL_MessageBoxData box = { SDL_MESSAGEBOX_WARNING, NULL, "Pokémon Black 2", text, 2, buttons, NULL };
        int answer = 0;
        if (Scripted() || !SDL_ShowMessageBox(&box, &answer) || answer != 1)
            return SDL_SetError("Save %u cannot be opened", PcSettings_Get()->profile + 1);
        if (!PcSave_ProfilePath(0, path, sizeof(path)) || !PcCard_OpenBackup(path))
            return false;
    }
    PcSettings_Load();
    mainBackupSystemInit(HEAPID_USER, NULL, NULL);
    saveMainSaveAreaAddress(SaveControl_Create(HEAPID_USER));
    setImportantJABlockAddresses(SaveControl_GetInstance());
    initialized = true;
    return true;
}
void PcSave_Shutdown(void) {
    if (initialized)
        SaveControl_Free();
    PcCard_CloseBackup();
    initialized = false;
}
