#ifndef POKEBW2_HOST_CARD_H
#define POKEBW2_HOST_CARD_H
#include "types.h"
#include "gfl/backup_system.h"
BOOL PcCard_OpenBackup(const char *path);
void PcCard_CloseBackup(void);
BOOL PcCard_ReadSettings(void *data, u32 size);
BOOL PcCard_WriteSettings(const void *data, u32 size);
// Whether the open save has a file yet: one is made by its first write.
BOOL PcCard_HasFile(void);
// The save as it stood before each of its last changes is kept beside it, the newest as number 1. A copy is made
// before the first write of each save the game makes, unless the newest copy is already the same.
#define PC_CARD_BACKUPS 5
BOOL PcCard_BackupPath(const char *save, unsigned number, char *path, u32 size);
// Whether the file is a save this port could open, and holds anything
BOOL PcCard_ValidImage(const char *path);
// Whether the game could load the save that params describes from the file: each of its blocks is right, by the game's
// own checksums, in one of the save's two copies
BOOL PcCard_LoadableImage(const char *path, const SaveDataParams *params);
// The start of one of the save's blocks, by its id, from the copy the game would load. False for a save it could not.
BOOL PcCard_ReadBlock(const char *path, const SaveDataParams *params, u32 id, void *data, u32 size);
// Copies a save, which may be the open one, over another, which may not. What was there becomes that save's newest
// kept copy first. A save the game could not load is refused.
BOOL PcCard_CopySave(const char *from, const char *to, const SaveDataParams *params);
// Deletes a save, which may not be the open one, and every kept copy of it. Nothing of it is kept.
BOOL PcCard_DeleteSave(const char *save);
// Puts a kept copy back as the save, which must not be open. The save it replaces becomes the newest copy first, so
// nothing is lost by it. A copy the game could not load is refused.
BOOL PcCard_RestoreBackup(const char *save, unsigned number, const SaveDataParams *params);
// The newest kept copy that the game could load, for a save whose file is there and is of a size no save has. 0 when
// there is none, or when the save's file is absent or can be opened.
unsigned PcCard_CopyFor(const char *save, const SaveDataParams *params);
// Puts a file on the disk before it is moved over another, so that losing power leaves one of the two whole
void PcCard_SyncFile(const char *path);
#endif
