#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "nitro/card.h"
#include "gfl/std.h"
#include "nitro/host_card.h"
#include "nitro/math.h"
#include "nitro/os.h"
#include <SDL3/SDL.h>
#include <errno.h>
#include <fcntl.h>
#include <stddef.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
typedef HANDLE SaveLock;
#define NO_LOCK INVALID_HANDLE_VALUE
#else
#include <unistd.h>
typedef int SaveLock;
#define NO_LOCK (-1)
#endif

// The game's image is the whole of the flash it addresses. The host's settings follow it in the file, in two records
// written in turn, so that a write that is cut off leaves the other. Their numbers are little endian.
enum { BACKUP_SIZE = 512 * 1024, LOCK_COUNT = 128 };
#define SETTINGS_MAGIC "BW2PCSET"
typedef struct {
    char magic[8];
    u32 sequence;
    u8 data[256];
    u32 checksum; // of everything before it
} SettingsRecord;
SDL_COMPILE_TIME_ASSERT(settings_record, sizeof(SettingsRecord) == 272);

// The image in memory, which the game reads, and the open save it is written through to
static u8 backup[BACKUP_SIZE];
static struct {
    char *path;
    SDL_IOStream *file; // none until the save's first write
    SDL_Mutex *mutex;
    SaveLock lock;
    CARDResult result;
    // When the save was last written to, to tell one save by the game from the next
    Uint64 lastWrite;
    bool written;
    // Whether the file was open and could not be opened again after a failed write
    bool lost;
} card = { .lock = NO_LOCK };

#ifdef _WIN32
// The path as Windows' own calls take it, to be freed
static wchar_t *Wide(const char *path) {
    return (wchar_t *)SDL_iconv_string("WCHAR_T", "UTF-8", path, SDL_strlen(path) + 1);
}
#endif

// Whether nothing at all is at the path. A link that leads nowhere is something, and so is a path that cannot be
// looked at: a save made there could take the place of one that is only out of reach.
static bool Vacant(const char *path) {
#ifdef _WIN32
    wchar_t *wide = Wide(path);
    const bool vacant = wide && GetFileAttributesW(wide) == INVALID_FILE_ATTRIBUTES &&
                        (GetLastError() == ERROR_FILE_NOT_FOUND || GetLastError() == ERROR_PATH_NOT_FOUND);
    SDL_free(wide);
    return vacant;
#else
    struct stat info;
    return lstat(path, &info) != 0 && errno == ENOENT;
#endif
}

// The image as a file where there was none, on the disk; nothing is left of one that could not be written whole
static BOOL WriteNew(const char *path) {
#ifdef _WIN32
    wchar_t *wide = Wide(path);
    int fd = wide ? _wopen(wide, _O_CREAT | _O_EXCL | _O_WRONLY | _O_BINARY, _S_IREAD | _S_IWRITE) : -1;
    BOOL complete = fd >= 0 && _write(fd, backup, sizeof(backup)) == sizeof(backup) && _commit(fd) == 0;
    if (fd >= 0 && _close(fd) != 0)
        complete = FALSE;
    if (fd >= 0 && !complete)
        DeleteFileW(wide);
    SDL_free(wide);
#else
    int fd = open(path, O_CREAT | O_EXCL | O_WRONLY, 0600);
    BOOL complete = fd >= 0 && write(fd, backup, sizeof(backup)) == sizeof(backup) && fsync(fd) == 0;
    if (fd >= 0 && close(fd) != 0)
        complete = FALSE;
    if (fd >= 0 && !complete)
        unlink(path);
#endif
    return complete;
}

// Gives a whole new image a save's name, unless something has that name by now
static BOOL Publish(const char *from, const char *to) {
#ifdef _WIN32
    wchar_t *wideFrom = Wide(from), *wideTo = Wide(to);
    const BOOL moved = wideFrom && wideTo && MoveFileExW(wideFrom, wideTo, 0);
    SDL_free(wideFrom);
    SDL_free(wideTo);
    return moved;
#else
    // link() fails if the destination exists; rename() would overwrite a concurrent creator. A disk without links
    // (exFAT, FAT) has the save written in its place, which fails in the same way if something is there.
    return link(from, to) == 0 || ((errno == ENOTSUP || errno == EOPNOTSUPP || errno == EPERM) && WriteNew(to));
#endif
}

// The open save's first file: it is whole under another name before it has the save's
static BOOL CreateBackup(void) {
    char *temporary = NULL;
    if (SDL_asprintf(&temporary, "%s.tmp-%llu", card.path, (unsigned long long)SDL_GetPerformanceCounter()) < 0)
        return FALSE;
    BOOL made = FALSE;
    if (WriteNew(temporary)) {
        made = Publish(temporary, card.path);
        SDL_RemovePath(temporary); // still there unless it was moved
    }
    SDL_free(temporary);
    if (!made)
        return SDL_SetError("Could not initialize save file without replacing existing data");
    card.file = SDL_IOFromFile(card.path, "r+b");
    return card.file != NULL;
}

BOOL PcCard_HasFile(void) {
    return card.file != NULL;
}

BOOL PcCard_BackupPath(const char *save, unsigned number, char *path, u32 size) {
    return save && number >= 1 && number <= PC_CARD_BACKUPS &&
           SDL_snprintf(path, size, "%s.bak%u", save, number) < (int)size;
}

// The game's image, and after it as much of the settings' two records as has been written
static bool SaveSized(Uint64 size) {
    return size >= BACKUP_SIZE && size <= BACKUP_SIZE + 2 * sizeof(SettingsRecord);
}

// A save's file in memory. The open save is read through the file that is open: Windows lets no other be opened
// beside one that is written.
static u8 *LoadSaveFile(const char *path, size_t *size) {
    if (!card.file || SDL_strcmp(path, card.path))
        return SDL_LoadFile(path, size);
    Sint64 length = SDL_GetIOSize(card.file);
    u8 *data = length > 0 ? SDL_malloc((size_t)length) : NULL;
    if (data && (SDL_SeekIO(card.file, 0, SDL_IO_SEEK_SET) != 0 ||
                 SDL_ReadIO(card.file, data, (size_t)length) != (size_t)length)) {
        SDL_free(data);
        data = NULL;
    }
    *size = data ? (size_t)length : 0;
    return data;
}

BOOL PcCard_ValidImage(const char *path) {
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE || !SaveSized(info.size))
        return FALSE;
    size_t size;
    u8 *image = LoadSaveFile(path, &size);
    // An erased image is no save
    BOOL holds = FALSE;
    for (unsigned i = 0; image && size >= BACKUP_SIZE && i < BACKUP_SIZE && !holds; i++)
        holds = image[i] != 0xff;
    SDL_free(image);
    return holds;
}

// What the game's loader asks of a save (backup_system.c, SaveData_LoadWithBackup): a footer that is right in one of
// the two copies, and every block that footer's checksums name, right in either copy. The copy saved last goes first,
// as it does there. The file's bytes are returned, to be freed, with where each block wanted is, or NULL.
static u8 *ReadSaveImage(const char *path, const SaveDataParams *params, u32 wantedId, u32 *wantedAt, u32 *wantedSize) {
    enum { FOOTER_SIZE = 16, BLOCK_FOOTER_SIZE = 4 };
    if (!PcCard_ValidImage(path))
        return NULL;
    size_t fileSize;
    u8 *image = LoadSaveFile(path, &fileSize);
    if (!image)
        return NULL;
    u32 crcsSize = (params->count * sizeof(u16) + 3) & ~3u, crcsAt = 0;
    for (u32 i = 0; i < params->count; i++)
        crcsAt += (((params->table[i].getSize() + 3) & ~3u) + BLOCK_FOOTER_SIZE + 0xff) & ~0xffu;
    const u32 offsets[2] = { params->mainOffset, params->backupOffset };
    MATHCRC16Table table;
    MATHi_CRC16InitTable(&table, 0x1021);
    BOOL loadable = FALSE;
    u32 best = 0;
    for (int copy = 0; copy < 2; copy++) {
        const u8 *crcs = image + offsets[copy] + crcsAt, *footer = crcs + crcsSize;
        u32 count, size, magic;
        u16 crc;
        SDL_memcpy(&count, footer, sizeof(count));
        SDL_memcpy(&size, footer + 4, sizeof(size));
        SDL_memcpy(&magic, footer + 8, sizeof(magic));
        SDL_memcpy(&crc, footer + 14, sizeof(crc));
        BOOL right = size == crcsAt + crcsSize + FOOTER_SIZE && magic == params->magic &&
                     crc == MATH_CalcCRC16CCITT(&table, crcs, crcsSize);
        u32 at = 0, foundAt = 0, foundSize = 0;
        for (u32 i = 0; i < params->count && right; i++) {
            u32 blockSize = (params->table[i].getSize() + 3) & ~3u;
            u16 wanted;
            SDL_memcpy(&wanted, crcs + i * sizeof(u16), sizeof(wanted));
            right = FALSE;
            for (int from = 0; from < 2 && !right; from++) {
                const u8 *block = image + offsets[from] + at;
                SDL_memcpy(&crc, block + blockSize + 2, sizeof(crc));
                right = crc == wanted && crc == MATH_CalcCRC16CCITT(&table, block, blockSize);
                if (right && params->table[i].gmdataID == wantedId) {
                    foundAt = offsets[from] + at;
                    foundSize = blockSize;
                }
            }
            at += (blockSize + BLOCK_FOOTER_SIZE + 0xff) & ~0xffu;
        }
        if (right && (!loadable || count > best)) {
            loadable = TRUE;
            best = count;
            *wantedAt = foundAt;
            *wantedSize = foundSize;
        }
    }
    if (!loadable) {
        SDL_free(image);
        return NULL;
    }
    return image;
}

BOOL PcCard_LoadableImage(const char *path, const SaveDataParams *params) {
    u32 at, size;
    u8 *image = ReadSaveImage(path, params, 0, &at, &size);
    SDL_free(image);
    return image != NULL;
}

BOOL PcCard_ReadBlock(const char *path, const SaveDataParams *params, u32 id, void *data, u32 size) {
    u32 at, blockSize;
    u8 *image = ReadSaveImage(path, params, id, &at, &blockSize);
    BOOL found = image && size <= blockSize;
    if (found)
        SDL_memcpy(data, image + at, size);
    SDL_free(image);
    return found;
}

// A copy that is about to be moved into place is on the disk first, so that losing power cannot leave an empty file
// under a save's or a kept copy's name
void PcCard_SyncFile(const char *path) {
#ifndef _WIN32
    int fd = open(path, O_RDONLY);
    if (fd >= 0) {
        fsync(fd);
        close(fd);
    }
#else
    wchar_t *wide = Wide(path);
    HANDLE file =
        wide ? CreateFileW(wide, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL) : INVALID_HANDLE_VALUE;
    if (file != INVALID_HANDLE_VALUE) {
        FlushFileBuffers(file);
        CloseHandle(file);
    }
    SDL_free(wide);
#endif
}

// One running game to a save: a second one would write its own stale picture of the save over the first's. The
// lock is a file beside the save, held while the save is open and let go by the system if the game dies.
static void LetGo(SaveLock lock) {
    if (lock == NO_LOCK)
        return;
#ifdef _WIN32
    CloseHandle(lock);
#else
    close(lock);
#endif
}
// NO_LOCK, and why, when the save's lock cannot be had
static SaveLock TakeLock(const char *save) {
    static const char inUse[] = "This save is in use by another running copy of the game";
    char path[1024];
    if (SDL_snprintf(path, sizeof(path), "%s.lock", save) >= (int)sizeof(path)) {
        SDL_SetError("The save's path is too long");
        return NO_LOCK;
    }
#ifdef _WIN32
    wchar_t *wide = Wide(path);
    HANDLE lock = wide ? CreateFileW(wide, GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, NULL)
                       : INVALID_HANDLE_VALUE;
    DWORD error = GetLastError();
    SDL_free(wide);
    if (lock == INVALID_HANDLE_VALUE && error == ERROR_SHARING_VIOLATION)
        SDL_SetError("%s", inUse);
    else if (lock == INVALID_HANDLE_VALUE)
        SDL_SetError("%s cannot be written (error %lu)", path, (unsigned long)error);
    return lock;
#else
    struct flock whole = { .l_type = F_WRLCK, .l_whence = SEEK_SET };
    int lock = open(path, O_CREAT | O_RDWR, 0600);
    if (lock >= 0 && fcntl(lock, F_SETLK, &whole) == 0)
        return lock;
    const int error = errno;
    const bool opened = lock >= 0;
    LetGo(lock);
    if (opened && (error == EACCES || error == EAGAIN))
        SDL_SetError("%s", inUse);
    else
        SDL_SetError("%s cannot be %s: %s", path, opened ? "locked" : "written", strerror(error));
    return NO_LOCK;
#endif
}

static BOOL CopySaveFile(const char *from, const char *to) {
    size_t size;
    u8 *data = LoadSaveFile(from, &size);
    BOOL copied = data && SDL_SaveFile(to, data, size);
    SDL_free(data);
    // Part of a file is of no use, and takes room on a disk that may be full
    if (data && !copied)
        SDL_RemovePath(to);
    return copied;
}

// The copies move down one place, the oldest drops off, and the file given becomes the newest. It is copied beside
// its place and moved in, so a copy is whole or absent.
static BOOL KeepCopy(const char *save, const char *source) {
    char from[1024], to[1024];
    if (!PcCard_BackupPath(save, 1, to, sizeof(to)) ||
        SDL_snprintf(from, sizeof(from), "%s.tmp", to) >= (int)sizeof(from))
        return FALSE;
    if (!CopySaveFile(source, from))
        return FALSE;
    PcCard_SyncFile(from);
    for (unsigned number = PC_CARD_BACKUPS; number > 1; number--) {
        char older[1024], newer[1024];
        PcCard_BackupPath(save, number, older, sizeof(older));
        PcCard_BackupPath(save, number - 1, newer, sizeof(newer));
        SDL_PathInfo info;
        if (SDL_GetPathInfo(newer, &info) && !SDL_RenamePath(newer, older)) {
            SDL_RemovePath(from);
            return FALSE;
        }
    }
    if (!SDL_RenamePath(from, to)) {
        SDL_RemovePath(from);
        return FALSE;
    }
    return TRUE;
}

// A file in the save's place that is no save is not one of the kept copies, but something of the player's may still be
// got out of it: it is copied under a name of its own, never over another
static BOOL SetAside(const char *save) {
    char path[1024];
    SDL_PathInfo info;
    for (unsigned number = 1; number < 100; number++) {
        if (SDL_snprintf(path, sizeof(path), "%s.damaged%u", save, number) >= (int)sizeof(path))
            return FALSE;
        if (SDL_GetPathInfo(path, &info))
            continue;
        if (!SDL_CopyFile(save, path))
            return FALSE;
        PcCard_SyncFile(path);
        return TRUE;
    }
    return SDL_SetError("Too many damaged saves are kept beside %s", save);
}

static BOOL SameImage(const char *path, const u8 *image) {
    size_t size;
    u8 *data = SDL_LoadFile(path, &size);
    BOOL same = data && size >= BACKUP_SIZE && SDL_memcmp(data, image, BACKUP_SIZE) == 0;
    SDL_free(data);
    return same;
}

// Before the game changes a save that holds something: keep it as it stands. A save is many writes close together,
// so one that follows another within a few seconds belongs to the same save. Failing to keep a copy is reported and
// does not stop the game saving.
static void KeepBeforeWrite(void) {
    Uint64 now = SDL_GetTicks();
    bool sameSave = card.written && now - card.lastWrite < 5000;
    card.lastWrite = now;
    card.written = true;
    if (sameSave || !card.file)
        return;
    bool holds = false;
    for (unsigned i = 0; i < BACKUP_SIZE && !holds; i++)
        holds = backup[i] != 0xff;
    char newest[1024];
    if (!holds || !PcCard_BackupPath(card.path, 1, newest, sizeof(newest)) || SameImage(newest, backup))
        return;
    if (!KeepCopy(card.path, card.path))
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Keeping a copy of the save before writing: %s", SDL_GetError());
}

// The save as it stands becomes its newest kept copy, unless that is what the newest one holds already: the same
// picture again would only push an older one off the end
static BOOL KeepPresent(const char *save) {
    char newest[1024];
    size_t size;
    u8 *image = LoadSaveFile(save, &size);
    BOOL kept =
        image && size >= BACKUP_SIZE && PcCard_BackupPath(save, 1, newest, sizeof(newest)) && SameImage(newest, image);
    SDL_free(image);
    return kept || KeepCopy(save, save);
}

// Puts a file in a save's place. What was there becomes the newest kept copy first.
static BOOL Replace(const char *save, const char *with, const SaveDataParams *params) {
    char staged[1024];
    // The file is set aside first: keeping the present save moves every copy down a place
    if (SDL_snprintf(staged, sizeof(staged), "%s.restore", save) >= (int)sizeof(staged) || !CopySaveFile(with, staged))
        return FALSE;
    PcCard_SyncFile(staged);
    SDL_PathInfo info;
    // What is moved in is looked at as it was written, and not only as it was read
    if (!PcCard_LoadableImage(staged, params)) {
        SDL_RemovePath(staged);
        return SDL_SetError("The copy did not come out whole");
    }
    if ((SDL_GetPathInfo(save, &info) && !(PcCard_ValidImage(save) ? KeepPresent(save) : SetAside(save))) ||
        !SDL_RenamePath(staged, save)) {
        SDL_RemovePath(staged);
        return FALSE;
    }
    return TRUE;
}

BOOL PcCard_RestoreBackup(const char *save, unsigned number, const SaveDataParams *params) {
    char chosen[1024];
    if (card.path)
        return SDL_SetError("The save is open");
    if (!PcCard_BackupPath(save, number, chosen, sizeof(chosen)) || !PcCard_LoadableImage(chosen, params))
        return SDL_SetError("That copy of the save is damaged");
    return Replace(save, chosen, params);
}

BOOL PcCard_CopySave(const char *from, const char *to, const SaveDataParams *params) {
    if (!SDL_strcmp(from, to) || (card.path && !SDL_strcmp(to, card.path)))
        return SDL_SetError("The save is open");
    if (!PcCard_LoadableImage(from, params))
        return SDL_SetError("That save is damaged");
    // Another running game may have either save, and be writing the one that is read. The one open here is locked
    // already, and is not locked twice: closing the second lock would let go of the first.
    const bool isOpen = card.path && !SDL_strcmp(from, card.path);
    SaveLock source = isOpen ? NO_LOCK : TakeLock(from);
    BOOL copied = FALSE;
    if (isOpen || source != NO_LOCK) {
        SaveLock target = TakeLock(to);
        copied = target != NO_LOCK && Replace(to, from, params);
        LetGo(target);
    }
    LetGo(source);
    return copied;
}

BOOL PcCard_DeleteSave(const char *save) {
    char path[1024];
    if (card.path && !SDL_strcmp(save, card.path))
        return SDL_SetError("The save is open");
    // Another running game may have it
    SaveLock lock = TakeLock(save);
    // The save goes first: one that cannot be deleted keeps its copies
    BOOL deleted = lock != NO_LOCK && SDL_RemovePath(save);
    for (unsigned number = 1; deleted && number <= PC_CARD_BACKUPS; number++)
        deleted = PcCard_BackupPath(save, number, path, sizeof(path)) && SDL_RemovePath(path);
    LetGo(lock);
    return deleted;
}

unsigned PcCard_CopyFor(const char *save, const SaveDataParams *params) {
    char path[1024];
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(save, &info) || info.type != SDL_PATHTYPE_FILE || SaveSized(info.size))
        return 0;
    for (unsigned number = 1; number <= PC_CARD_BACKUPS; number++)
        if (PcCard_BackupPath(save, number, path, sizeof(path)) && PcCard_LoadableImage(path, params))
            return number;
    return 0;
}

// Locks the save and reads it. One that is not there yet stays erased in memory until its first write.
static BOOL Take(const char *path) {
    card.path = SDL_strdup(path);
    card.mutex = SDL_CreateMutex();
    if (!card.path || !card.mutex)
        return FALSE;
    card.lock = TakeLock(path);
    if (card.lock == NO_LOCK)
        return FALSE;
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path, &info))
        return Vacant(path) || SDL_SetError("Could not inspect existing save path: %s", path);
    if (info.type != SDL_PATHTYPE_FILE || !SaveSized(info.size))
        return SDL_SetError("Save file has an unsupported size");
    card.file = SDL_IOFromFile(path, "r+b");
    return card.file && SDL_ReadIO(card.file, backup, sizeof(backup)) == sizeof(backup);
}
BOOL PcCard_OpenBackup(const char *path) {
    PcCard_CloseBackup();
    SDL_memset(backup, 0xff, sizeof(backup));
    if (Take(path))
        return TRUE;
    PcCard_CloseBackup();
    return FALSE;
}
void PcCard_CloseBackup(void) {
    if (card.file)
        SDL_CloseIO(card.file);
    if (card.mutex)
        SDL_DestroyMutex(card.mutex);
    SDL_free(card.path);
    LetGo(card.lock);
    SDL_zero(card);
    card.lock = NO_LOCK;
}

// The IDs the game takes its locks by, each handed to one holder at a time
static SDL_AtomicInt lockTaken[LOCK_COUNT];
s32 OS_GetLockID(void) {
    for (int i = 0; i < LOCK_COUNT; i++)
        if (SDL_CompareAndSwapAtomicInt(&lockTaken[i], 0, 1))
            return i + 1;
    return OS_LOCK_ID_ERROR;
}
void OS_ReleaseLockID(u16 id) {
    if (!id || id > LOCK_COUNT)
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Invalid native lock ID %u", id);
    else
        SDL_SetAtomicInt(&lockTaken[id - 1], 0);
}
void CARD_LockBackup(u16 id) {
    (void)id;
    SDL_LockMutex(card.mutex);
}
void CARD_UnlockBackup(u16 id) {
    (void)id;
    SDL_UnlockMutex(card.mutex);
}
BOOL CARD_IdentifyBackup(CARDBackupType type) {
    return card.path && type == CARD_BACKUP_TYPE_FLASH_4MBITS_EX;
}
CARDResult CARD_GetResultCode(void) {
    return card.result;
}

static BOOL FileHolds(uptr offset, const u8 *data, u32 size) {
    u8 block[4096];
    if (SDL_SeekIO(card.file, (Sint64)offset, SDL_IO_SEEK_SET) < 0)
        return FALSE;
    for (u32 at = 0; at < size; at += sizeof(block)) {
        u32 part = SDL_min(size - at, (u32)sizeof(block));
        if (SDL_ReadIO(card.file, block, part) != part || SDL_memcmp(block, data + at, part) != 0)
            return FALSE;
    }
    return TRUE;
}
static BOOL WriteBackup(uptr offset, const u8 *data, u32 size) {
    return SDL_SeekIO(card.file, (Sint64)offset, SDL_IO_SEEK_SET) >= 0 && SDL_WriteIO(card.file, data, size) == size &&
           SDL_FlushIO(card.file) && FileHolds(offset, data, size);
}
// After a write that failed part of the way: the file goes back to what it held, which the image in memory still
// has. It is opened anew first, since the stream may be left with an error or with bytes it never wrote.
static void UndoWrite(uptr offset, u32 size) {
    char *error = SDL_strdup(SDL_GetError());
    BOOL whole = FALSE;
    for (int tries = 0; tries < 2 && !whole; tries++) {
        if (card.file)
            SDL_CloseIO(card.file);
        card.file = SDL_IOFromFile(card.path, "r+b");
        card.lost = card.file == NULL;
        whole = !card.lost && (FileHolds(offset, backup + offset, size) || WriteBackup(offset, backup + offset, size));
    }
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Writing the save: %s. %s", error ? error : "",
                 whole ? "The save is as it was before." : "What it held there before could not be put back.");
    SDL_free(error);
}
// The file to write to, made by the first write. One lost to a failed write is opened again, never made anew.
static BOOL HaveFile(void) {
    if (!card.file && card.lost)
        card.file = SDL_IOFromFile(card.path, "r+b");
    else if (!card.file)
        CreateBackup();
    return card.file != NULL;
}
// A write of the game's reaches the file, and is read back, before the image in memory has it
static CARDResult Store(uptr offset, const u8 *data, u32 size) {
    KeepBeforeWrite();
    if (!HaveFile())
        return CARD_RESULT_FAILURE;
    if (!WriteBackup(offset, data, size)) {
        UndoWrite(offset, size);
        return CARD_RESULT_FAILURE;
    }
    SDL_memcpy(backup + offset, data, size);
    return CARD_RESULT_SUCCESS;
}
static bool InImage(uptr offset, u32 size) {
    return card.path && offset <= BACKUP_SIZE && size <= BACKUP_SIZE - offset;
}
// Every request is over when this returns, with its callback run before the game asks how it went
BOOL CARDi_RequestStreamCommand(uptr src, uptr dest, u32 size, MIDmaCallback callback, void *arg, BOOL async,
                                CARDRequest request, int retries, CARDRequestMode mode) {
    (void)async;
    (void)retries;
    (void)mode; // Every write is read back
    card.result = CARD_RESULT_INVALID_PARAM;
    if (request == CARD_REQ_READ_BACKUP && dest && InImage(src, size)) {
        SDL_memcpy((void *)dest, backup + src, size);
        card.result = CARD_RESULT_SUCCESS;
    } else if (request == CARD_REQ_WRITE_BACKUP && src && InImage(dest, size)) {
        card.result = Store(dest, (const u8 *)src, size);
    }
    if (callback)
        callback(arg);
    return card.result == CARD_RESULT_SUCCESS;
}
BOOL CARD_WaitBackupAsync(void) {
    return card.result == CARD_RESULT_SUCCESS;
}
BOOL CARD_TryWaitBackupAsync(void) {
    return TRUE;
}
void CARD_CancelBackupAsync(void) {
    // No request is still under way by the time this can be called
}

// FNV-1a
static u32 SettingsChecksum(const SettingsRecord *record) {
    const u8 *bytes = (const u8 *)record;
    u32 hash = 2166136261u;
    for (size_t i = 0; i < offsetof(SettingsRecord, checksum); i++)
        hash = (hash ^ bytes[i]) * 16777619u;
    return hash;
}
static long SettingsOffset(int slot) {
    return BACKUP_SIZE + slot * (long)sizeof(SettingsRecord);
}
// The slot of the newer of the records that are whole, which latest is given, or -1
static int LatestSettings(SettingsRecord *latest) {
    int found = -1;
    for (int slot = 0; card.file && slot < 2; slot++) {
        SettingsRecord record;
        if (SDL_SeekIO(card.file, SettingsOffset(slot), SDL_IO_SEEK_SET) >= 0 &&
            SDL_ReadIO(card.file, &record, sizeof(record)) == sizeof(record) &&
            SDL_memcmp(record.magic, SETTINGS_MAGIC, sizeof(record.magic)) == 0 &&
            SDL_Swap32LE(record.checksum) == SettingsChecksum(&record) &&
            (found < 0 || (s32)(SDL_Swap32LE(record.sequence) - SDL_Swap32LE(latest->sequence)) > 0)) {
            *latest = record;
            found = slot;
        }
    }
    return found;
}
BOOL PcCard_ReadSettings(void *data, u32 size) {
    SettingsRecord latest;
    if (!card.mutex || size != sizeof(latest.data))
        return FALSE;
    SDL_LockMutex(card.mutex);
    const BOOL found = LatestSettings(&latest) >= 0;
    if (found)
        SDL_memcpy(data, latest.data, size);
    SDL_UnlockMutex(card.mutex);
    return found;
}
// The new record goes where the newest one is not
BOOL PcCard_WriteSettings(const void *data, u32 size) {
    SettingsRecord latest, record;
    if (!card.mutex || size != sizeof(record.data))
        return SDL_SetError("Save is not open");
    SDL_LockMutex(card.mutex);
    BOOL written = HaveFile();
    const int newest = LatestSettings(&latest);
    SDL_memcpy(record.magic, SETTINGS_MAGIC, sizeof(record.magic));
    record.sequence = SDL_Swap32LE(newest < 0 ? 1 : SDL_Swap32LE(latest.sequence) + 1);
    SDL_memcpy(record.data, data, size);
    record.checksum = SDL_Swap32LE(SettingsChecksum(&record));
    written = written && SDL_SeekIO(card.file, SettingsOffset(newest == 0), SDL_IO_SEEK_SET) >= 0 &&
              SDL_WriteIO(card.file, &record, sizeof(record)) == sizeof(record) && SDL_FlushIO(card.file);
    SDL_UnlockMutex(card.mutex);
    return written;
}
