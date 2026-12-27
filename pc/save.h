#ifndef POKEBW2_PC_SAVE_H
#define POKEBW2_PC_SAVE_H
#include <stdbool.h>
#include <stddef.h>
// The player's saves. There are eight, each a file of its own beside the host's settings, and the settings say which
// is played. A save named by POKEBW2_SAVE_FILE is the only one, and POKEBW2_SAVE_DIR moves them all elsewhere.
enum { PC_SAVE_PROFILES = 8, PC_SAVE_NAME_LENGTH = 16 };
bool PcSave_Init(void);
// Whether an environment (NAME=VALUE strings, NULL at the end) is a test run's that names no saves of its own. Such
// a run is refused the player's directory: nothing a test does may reach the player's saves or settings.
bool PcSave_ScriptedRun(const char *const *environment);
void PcSave_Shutdown(void);
// Whether there is more than the one save to choose from
bool PcSave_HasProfiles(void);
// The file of a save, counted from 0, and of the one being played. False when the path does not fit.
bool PcSave_ProfilePath(unsigned profile, char *path, size_t size);
bool PcSave_Path(char *path, size_t size);
// What the player calls a save, kept in a file beside it: empty for a save without a name. An empty name takes the
// file away. Only the characters from the space to the tilde are kept.
void PcSave_Name(unsigned profile, char name[PC_SAVE_NAME_LENGTH + 1]);
bool PcSave_SetName(unsigned profile, const char *name);
// Where the host's settings are kept, for the saves' directory
bool PcSave_HostFilePath(char *path, size_t size);
// Where the game keeps its log: beside the saves. False for a test's run and for a save named by itself.
bool PcSave_LogPath(char *path, size_t size);
// A new file for a screenshot, named for the moment it is taken, in a directory beside the saves
bool PcSave_ScreenshotPath(char *path, size_t size);
#endif
