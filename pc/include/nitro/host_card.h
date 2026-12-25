#ifndef POKEBW2_HOST_CARD_H
#define POKEBW2_HOST_CARD_H
#include "types.h"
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
// Puts a kept copy back as the save, which must not be open. The save it replaces becomes the newest copy first, so
// nothing is lost by it.
BOOL PcCard_RestoreBackup(const char *save, unsigned number);
// Puts a file on the disk before it is moved over another, so that losing power leaves one of the two whole
void PcCard_SyncFile(const char *path);
#endif
