#include "save.h"
#include "dwc/bm.h"
#include "dwc/init.h"
#include "gfl/backup_system.h"
#include "nitro/host_card.h"
#include "save/join_avenue.h"
#include "save/save_control.h"
#include "save/save_table.h"
#include "settings.h"
#include "system/text_speed.h"
#include <SDL3/SDL.h>

// The game's save data, once the save is open
static SaveControl *loaded;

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

// Each version has saves of its own name: they lie in one directory, and neither may open the other's
#ifdef WHITE2
#define SAVE_NAME "white2"
#define GAME_TITLE "Pokémon White 2"
#else
#define SAVE_NAME "black2"
#define GAME_TITLE "Pokémon Black 2"
#endif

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
        return SDL_snprintf(path, size, "%s" SAVE_NAME ".sav", directory) < (int)size;
    return SDL_snprintf(path, size, "%s" SAVE_NAME "-%u.sav", directory, profile + 1) < (int)size;
}
bool PcSave_Path(char *path, size_t size) {
    return PcSave_ProfilePath(PcSave_HasProfiles() ? PcSettings_Get()->profile : 0, path, size);
}
static bool NamePath(unsigned profile, char *path, size_t size) {
    return PcSave_ProfilePath(profile, path, size) && SDL_strlcat(path, ".name", size) < size;
}
void PcSave_Name(unsigned profile, char name[PC_SAVE_NAME_LENGTH + 1]) {
    char path[1024];
    size_t size = 0;
    char *text = NamePath(profile, path, sizeof(path)) ? SDL_LoadFile(path, &size) : NULL;
    unsigned length = 0;
    for (size_t i = 0; i < size && length < PC_SAVE_NAME_LENGTH; i++)
        if (text[i] >= ' ' && text[i] <= '~')
            name[length++] = text[i];
    name[length] = 0;
    SDL_free(text);
}
bool PcSave_SetName(unsigned profile, const char *name) {
    char path[1024], staged[1024];
    if (!NamePath(profile, path, sizeof(path)) || SDL_snprintf(staged, sizeof(staged), "%s.tmp", path) >= (int)sizeof(staged))
        return SDL_SetError("The save's path is too long");
    if (!*name)
        return !SDL_GetPathInfo(path, NULL) || SDL_RemovePath(path);
    // Written beside its place and moved in, so that a full disk does not cost the old name
    if (SDL_SaveFile(staged, name, SDL_strlen(name)) && SDL_RenamePath(staged, path))
        return true;
    char error[256];
    SDL_strlcpy(error, SDL_GetError(), sizeof(error));
    SDL_RemovePath(staged);
    return SDL_SetError("%s", error);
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

// The save could not be opened. The player is asked what to do, and a run nobody watches stops: save 1 is not played
// in another's place without their knowing, and a save of a size no save has can be replaced by its newest kept copy.
static bool OpenAnyway(char *path, size_t size, bool *first) {
    enum { QUIT, PLAY_FIRST, PUT_BACK };
    char error[256], text[768];
    SDL_strlcpy(error, SDL_GetError(), sizeof(error));
    const unsigned profile = PcSave_HasProfiles() ? PcSettings_Get()->profile : 0, copy = PcCard_CopyFor(path, &save_block_data);
    int answer = QUIT;
    if (!Scripted() && PcSave_HasProfiles() && (profile || copy)) {
        SDL_MessageBoxButtonData buttons[3] = {
            { SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT | SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, QUIT, "Quit" },
        };
        int count = 1;
        if (profile)
            buttons[count++] = (SDL_MessageBoxButtonData){ 0, PLAY_FIRST, "Play save 1" };
        if (copy)
            buttons[count++] = (SDL_MessageBoxButtonData){ 0, PUT_BACK, "Use the kept copy" };
        SDL_snprintf(text, sizeof(text), "Save %u cannot be opened:\n%s\n\n%s%s", profile + 1, error,
                     profile ? "You can play save 1 instead. " : "",
                     copy ? "The newest good copy the game kept can be put back. The damaged file stays beside it." : "");
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "%s", text);
        const SDL_MessageBoxData box = { SDL_MESSAGEBOX_WARNING, NULL, GAME_TITLE, text, count, buttons, NULL };
        if (!SDL_ShowMessageBox(&box, &answer))
            answer = QUIT;
    }
    if (answer == PUT_BACK)
        return PcCard_RestoreBackup(path, copy, &save_block_data) && PcCard_OpenBackup(path);
    *first = answer == PLAY_FIRST;
    if (*first)
        return PcSave_ProfilePath(0, path, size) && PcCard_OpenBackup(path);
    return SDL_SetError("Save %u cannot be opened: %s", profile + 1, error);
}

bool PcSave_Init(void) {
    if (loaded)
        return true;
    char path[1024];
    if (!PcSave_Path(path, sizeof(path)))
        return false;
    bool first = false;
    if (!PcCard_OpenBackup(path) && !OpenAnyway(path, sizeof(path), &first))
        return false;
    PcSettings_Load();
    // Save 1 is the one being played from here on, and every screen that names the save says so
    if (first) {
        PcSettings chosen = *PcSettings_Get();
        chosen.profile = 0;
        if (!PcSettings_Save(&chosen))
            return false;
    }
    mainBackupSystemInit(HEAPID_USER, NULL, NULL);
    loaded = SaveControl_Create(HEAPID_USER);
    saveMainSaveAreaAddress(loaded);
    setImportantJABlockAddresses(loaded);
    return true;
}
void PcSave_Shutdown(void) {
    SaveControl_Free(); // nothing to do when none was made, or the game's save error freed it
    PcCard_CloseBackup();
    loaded = NULL;
}
