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
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

enum { BACKUP_SIZE = 512 * 1024, LOCK_COUNT = 128 };
static u8 backup[BACKUP_SIZE];
static char *backup_path;
static SDL_IOStream *backup_file;
static CARDResult result;
static bool lock_ids[LOCK_COUNT];
static SDL_SpinLock lock_guard;
static SDL_Mutex *backup_mutex;
// When the save was last written to, to tell one save by the game from the next
static Uint64 last_write;
static bool written;
// Whether the save's file was open and could not be opened again after a failed write
static bool lost;

static bool PathMissing(const char *path) {
#ifdef _WIN32
    wchar_t *wide = (wchar_t *)SDL_iconv_string("WCHAR_T", "UTF-8", path, SDL_strlen(path) + 1);
    if (!wide)
        return false;
    DWORD attributes = GetFileAttributesW(wide);
    DWORD error = GetLastError();
    SDL_free(wide);
    return attributes == INVALID_FILE_ATTRIBUTES && (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND);
#else
    struct stat info;
    return lstat(path, &info) != 0 && errno == ENOENT;
#endif
}

#ifndef _WIN32
// The image as a file that was not there before, on the disk; nothing is left of one that could not be written whole
static BOOL WriteNew(const char *path) {
    int fd = open(path, O_CREAT | O_EXCL | O_WRONLY, 0600);
    if (fd < 0)
        return FALSE;
    BOOL complete = write(fd, backup, sizeof(backup)) == sizeof(backup) && fsync(fd) == 0;
    if (close(fd) != 0)
        complete = FALSE;
    if (!complete)
        unlink(path);
    return complete;
}
#endif

// Publish a complete erased flash image without replacing a save created by another process.
static BOOL CreateBackup(void) {
    char *temporary = NULL;
    BOOL complete = FALSE;
    if (SDL_asprintf(&temporary, "%s.tmp-%llu", backup_path, (unsigned long long)SDL_GetPerformanceCounter()) < 0)
        return FALSE;
#ifdef _WIN32
    int fd = -1;
    wchar_t *temporary_w = (wchar_t *)SDL_iconv_string("WCHAR_T", "UTF-8", temporary, SDL_strlen(temporary) + 1);
    wchar_t *path_w = (wchar_t *)SDL_iconv_string("WCHAR_T", "UTF-8", backup_path, SDL_strlen(backup_path) + 1);
    if (temporary_w && path_w)
        fd = _wopen(temporary_w, _O_CREAT | _O_EXCL | _O_WRONLY | _O_BINARY, _S_IREAD | _S_IWRITE);
    if (fd >= 0) {
        complete = _write(fd, backup, sizeof(backup)) == sizeof(backup);
        if (complete && _commit(fd) != 0)
            complete = FALSE;
        if (_close(fd) != 0)
            complete = FALSE;
        if (complete)
            complete = MoveFileExW(temporary_w, path_w, 0) != 0;
        if (!complete)
            DeleteFileW(temporary_w);
    }
    SDL_free(temporary_w);
    SDL_free(path_w);
#else
    if (WriteNew(temporary)) {
        // link() fails if the destination exists; rename() would overwrite a concurrent creator. A disk without links
        // (exFAT, FAT) has the save written in its place, which fails in the same way if something is there.
        complete = link(temporary, backup_path) == 0 ||
                   ((errno == ENOTSUP || errno == EOPNOTSUPP || errno == EPERM) && WriteNew(backup_path));
        unlink(temporary);
    }
#endif
    SDL_free(temporary);
    if (!complete)
        return SDL_SetError("Could not initialize save file without replacing existing data");
    backup_file = SDL_IOFromFile(backup_path, "r+b");
    return backup_file != NULL;
}

BOOL PcCard_HasFile(void) {
    return backup_file != NULL;
}

BOOL PcCard_BackupPath(const char *save, unsigned number, char *path, u32 size) {
    return save && number >= 1 && number <= PC_CARD_BACKUPS &&
           SDL_snprintf(path, size, "%s.bak%u", save, number) < (int)size;
}

// The game's image, and after it as much of the settings' two records as has been written
static bool SaveSized(Uint64 size) {
    return size >= BACKUP_SIZE && size <= BACKUP_SIZE + 544;
}

// A save's file in memory. The open save is read through the file that is open: Windows lets no other be opened
// beside one that is written.
static u8 *LoadSaveFile(const char *path, size_t *size) {
    if (!backup_file || SDL_strcmp(path, backup_path))
        return SDL_LoadFile(path, size);
    Sint64 length = SDL_GetIOSize(backup_file);
    u8 *data = length > 0 ? SDL_malloc((size_t)length) : NULL;
    if (data && (SDL_SeekIO(backup_file, 0, SDL_IO_SEEK_SET) != 0 ||
                 SDL_ReadIO(backup_file, data, (size_t)length) != (size_t)length)) {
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
static void Sync(const char *path) {
#ifndef _WIN32
    int fd = open(path, O_RDONLY);
    if (fd >= 0) {
        fsync(fd);
        close(fd);
    }
#else
    wchar_t *wide = (wchar_t *)SDL_iconv_string("WCHAR_T", "UTF-8", path, SDL_strlen(path) + 1);
    HANDLE file = wide ? CreateFileW(wide, GENERIC_WRITE, FILE_SHARE_READ, NULL, OPEN_EXISTING, 0, NULL)
                       : INVALID_HANDLE_VALUE;
    if (file != INVALID_HANDLE_VALUE) {
        FlushFileBuffers(file);
        CloseHandle(file);
    }
    SDL_free(wide);
#endif
}
void PcCard_SyncFile(const char *path) {
    Sync(path);
}

// One running game to a save: a second one would write its own stale picture of the save over the first's. The
// lock is a file beside the save, held while the save is open and let go by the system if the game dies.
#ifdef _WIN32
static HANDLE save_lock = INVALID_HANDLE_VALUE;
#else
static int save_lock = -1;
#endif
static void Unlock(void) {
#ifdef _WIN32
    if (save_lock != INVALID_HANDLE_VALUE)
        CloseHandle(save_lock);
    save_lock = INVALID_HANDLE_VALUE;
#else
    if (save_lock >= 0)
        close(save_lock);
    save_lock = -1;
#endif
}
static BOOL Lock(const char *save) {
    static const char inUse[] = "This save is in use by another running copy of the game";
    char path[1024];
    if (SDL_snprintf(path, sizeof(path), "%s.lock", save) >= (int)sizeof(path))
        return SDL_SetError("The save's path is too long");
#ifdef _WIN32
    wchar_t *wide = (wchar_t *)SDL_iconv_string("WCHAR_T", "UTF-8", path, SDL_strlen(path) + 1);
    if (wide)
        save_lock = CreateFileW(wide, GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, NULL);
    DWORD error = GetLastError();
    SDL_free(wide);
    if (save_lock != INVALID_HANDLE_VALUE)
        return TRUE;
    return error == ERROR_SHARING_VIOLATION ? SDL_SetError("%s", inUse)
                                            : SDL_SetError("%s cannot be written (error %lu)", path, (unsigned long)error);
#else
    struct flock whole = { .l_type = F_WRLCK, .l_whence = SEEK_SET };
    save_lock = open(path, O_CREAT | O_RDWR, 0600);
    if (save_lock >= 0 && fcntl(save_lock, F_SETLK, &whole) == 0)
        return TRUE;
    const int error = errno;
    const bool opened = save_lock >= 0;
    Unlock();
    if (opened && (error == EACCES || error == EAGAIN))
        return SDL_SetError("%s", inUse);
    return SDL_SetError("%s cannot be %s: %s", path, opened ? "locked" : "written", strerror(error));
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
    if (!PcCard_BackupPath(save, 1, to, sizeof(to)) || SDL_snprintf(from, sizeof(from), "%s.tmp", to) >= (int)sizeof(from))
        return FALSE;
    if (!CopySaveFile(source, from))
        return FALSE;
    Sync(from);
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
        Sync(path);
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
    bool sameSave = written && now - last_write < 5000;
    last_write = now;
    written = true;
    if (sameSave || !backup_file)
        return;
    bool holds = false;
    for (unsigned i = 0; i < BACKUP_SIZE && !holds; i++)
        holds = backup[i] != 0xff;
    char newest[1024];
    if (!holds || !PcCard_BackupPath(backup_path, 1, newest, sizeof(newest)) || SameImage(newest, backup))
        return;
    if (!KeepCopy(backup_path, backup_path))
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Keeping a copy of the save before writing: %s", SDL_GetError());
}

// The save as it stands becomes its newest kept copy, unless that is what the newest one holds already: the same
// picture again would only push an older one off the end
static BOOL KeepPresent(const char *save) {
    char newest[1024];
    size_t size;
    u8 *image = LoadSaveFile(save, &size);
    BOOL kept = image && size >= BACKUP_SIZE && PcCard_BackupPath(save, 1, newest, sizeof(newest)) && SameImage(newest, image);
    SDL_free(image);
    return kept || KeepCopy(save, save);
}

// Puts a file in a save's place. What was there becomes the newest kept copy first.
static BOOL Replace(const char *save, const char *with, const SaveDataParams *params) {
    char staged[1024];
    // The file is set aside first: keeping the present save moves every copy down a place
    if (SDL_snprintf(staged, sizeof(staged), "%s.restore", save) >= (int)sizeof(staged) || !CopySaveFile(with, staged))
        return FALSE;
    Sync(staged);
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
    if (backup_path)
        return SDL_SetError("The save is open");
    if (!PcCard_BackupPath(save, number, chosen, sizeof(chosen)) || !PcCard_LoadableImage(chosen, params))
        return SDL_SetError("That copy of the save is damaged");
    return Replace(save, chosen, params);
}

BOOL PcCard_CopySave(const char *from, const char *to, const SaveDataParams *params) {
    if (!SDL_strcmp(from, to) || (backup_path && !SDL_strcmp(to, backup_path)))
        return SDL_SetError("The save is open");
    if (!PcCard_LoadableImage(from, params))
        return SDL_SetError("That save is damaged");
    // Another running game may have either save, and be writing the one that is read. The lock of the one open here is
    // kept meanwhile, and is not taken twice: closing the second would let go of the first.
#ifdef _WIN32
    HANDLE held = save_lock, source;
    save_lock = INVALID_HANDLE_VALUE;
#else
    int held = save_lock, source;
    save_lock = -1;
#endif
    BOOL copied = (backup_path && !SDL_strcmp(from, backup_path)) || Lock(from);
    source = save_lock;
#ifdef _WIN32
    save_lock = INVALID_HANDLE_VALUE;
#else
    save_lock = -1;
#endif
    copied = copied && Lock(to) && Replace(to, from, params);
    Unlock();
    save_lock = source;
    Unlock();
    save_lock = held;
    return copied;
}

BOOL PcCard_DeleteSave(const char *save) {
    char path[1024];
    if (backup_path && !SDL_strcmp(save, backup_path))
        return SDL_SetError("The save is open");
    // Another running game may have it. The lock of the one open here is kept meanwhile.
#ifdef _WIN32
    HANDLE held = save_lock;
    save_lock = INVALID_HANDLE_VALUE;
#else
    int held = save_lock;
    save_lock = -1;
#endif
    // The save goes first: one that cannot be deleted keeps its copies
    BOOL deleted = Lock(save) && SDL_RemovePath(save);
    for (unsigned number = 1; deleted && number <= PC_CARD_BACKUPS; number++)
        deleted = PcCard_BackupPath(save, number, path, sizeof(path)) && SDL_RemovePath(path);
    Unlock();
    save_lock = held;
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

BOOL PcCard_OpenBackup(const char *path) {
    SDL_PathInfo info;
    PcCard_CloseBackup();
    SDL_memset(backup, 0xff, sizeof(backup));
    written = lost = false;
    backup_path = SDL_strdup(path);
    backup_mutex = SDL_CreateMutex();
    if (!backup_path || !backup_mutex) {
        PcCard_CloseBackup();
        return FALSE;
    }
    if (!Lock(path)) {
        PcCard_CloseBackup();
        return FALSE;
    }
    if (SDL_GetPathInfo(path, &info)) {
        if (info.type != SDL_PATHTYPE_FILE || !SaveSized(info.size)) {
            PcCard_CloseBackup();
            return SDL_SetError("Save file has an unsupported size");
        }
        backup_file = SDL_IOFromFile(path, "r+b");
        if (!backup_file || SDL_ReadIO(backup_file, backup, sizeof(backup)) != sizeof(backup)) {
            PcCard_CloseBackup();
            return FALSE;
        }
    } else if (!PathMissing(path)) {
        PcCard_CloseBackup();
        return SDL_SetError("Could not inspect existing save path: %s", path);
    }
    result = CARD_RESULT_SUCCESS;
    return TRUE;
}
void PcCard_CloseBackup(void) {
    if (backup_file)
        SDL_CloseIO(backup_file);
    if (backup_mutex)
        SDL_DestroyMutex(backup_mutex);
    SDL_free(backup_path);
    Unlock();
    backup_path = NULL;
    backup_file = NULL;
    backup_mutex = NULL;
}
s32 OS_GetLockID(void) {
    SDL_LockSpinlock(&lock_guard);
    for (unsigned i = 0; i < LOCK_COUNT; i++) {
        if (!lock_ids[i]) {
            lock_ids[i] = true;
            SDL_UnlockSpinlock(&lock_guard);
            return (s32)i + 1;
        }
    }
    SDL_UnlockSpinlock(&lock_guard);
    return OS_LOCK_ID_ERROR;
}
void OS_ReleaseLockID(u16 id) {
    if (!id || id > LOCK_COUNT)
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Invalid native lock ID %u", id);
    SDL_LockSpinlock(&lock_guard);
    lock_ids[id - 1] = false;
    SDL_UnlockSpinlock(&lock_guard);
}
void CARD_LockBackup(u16 id) {
    (void)id;
    SDL_LockMutex(backup_mutex);
}
void CARD_UnlockBackup(u16 id) {
    (void)id;
    SDL_UnlockMutex(backup_mutex);
}
BOOL CARD_IdentifyBackup(CARDBackupType type) {
    return backup_path && type == CARD_BACKUP_TYPE_FLASH_4MBITS_EX;
}
CARDResult CARD_GetResultCode(void) {
    return result;
}
static BOOL FileHolds(uptr offset, const u8 *data, u32 size) {
    u8 block[4096];
    if (SDL_SeekIO(backup_file, (Sint64)offset, SDL_IO_SEEK_SET) < 0)
        return FALSE;
    for (u32 at = 0; at < size; at += sizeof(block)) {
        u32 part = SDL_min(size - at, (u32)sizeof(block));
        if (SDL_ReadIO(backup_file, block, part) != part || SDL_memcmp(block, data + at, part) != 0)
            return FALSE;
    }
    return TRUE;
}
static BOOL WriteBackup(uptr offset, const u8 *data, u32 size) {
    return SDL_SeekIO(backup_file, (Sint64)offset, SDL_IO_SEEK_SET) >= 0 &&
           SDL_WriteIO(backup_file, data, size) == size && SDL_FlushIO(backup_file) && FileHolds(offset, data, size);
}
// After a write that failed part of the way: the file goes back to what it held, which the image in memory still
// has. It is opened anew first, since the stream may be left with an error or with bytes it never wrote.
static void UndoWrite(uptr offset, u32 size) {
    char *error = SDL_strdup(SDL_GetError());
    BOOL whole = FALSE;
    for (int tries = 0; tries < 2 && !whole; tries++) {
        if (backup_file)
            SDL_CloseIO(backup_file);
        backup_file = SDL_IOFromFile(backup_path, "r+b");
        lost = backup_file == NULL;
        whole = !lost && (FileHolds(offset, backup + offset, size) || WriteBackup(offset, backup + offset, size));
    }
    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "Writing the save: %s. %s", error ? error : "",
                 whole ? "The save is as it was before." : "What it held there before could not be put back.");
    SDL_free(error);
}
BOOL CARDi_RequestStreamCommand(uptr src, uptr dest, u32 size, MIDmaCallback callback, void *arg, BOOL async,
                                CARDRequest request, int retries, CARDRequestMode mode) {
    (void)async;
    (void)retries;
    (void)mode; // Every write is read back
    uptr offset = request == CARD_REQ_READ_BACKUP ? src : dest;
    result = CARD_RESULT_INVALID_PARAM;
    if (backup_path && offset <= BACKUP_SIZE && size <= BACKUP_SIZE - offset) {
        if (request == CARD_REQ_READ_BACKUP && dest) {
            SDL_memcpy((void *)dest, backup + offset, size);
            result = CARD_RESULT_SUCCESS;
        } else if (request == CARD_REQ_WRITE_BACKUP && src) {
            KeepBeforeWrite();
            // A short initial write must not leave a truncated save at the final path.
            if (!backup_file && lost)
                backup_file = SDL_IOFromFile(backup_path, "r+b");
            else if (!backup_file)
                CreateBackup();
            result = CARD_RESULT_FAILURE;
            if (backup_file && WriteBackup(offset, (const u8 *)src, size)) {
                SDL_memcpy(backup + offset, (const void *)src, size);
                result = CARD_RESULT_SUCCESS;
            } else if (backup_file) {
                UndoWrite(offset, size);
            }
        }
    }
    // The desktop write completes synchronously; callbacks still precede the original GFL completion check.
    if (callback)
        callback(arg);
    return result == CARD_RESULT_SUCCESS;
}
BOOL CARD_WaitBackupAsync(void) {
    return result == CARD_RESULT_SUCCESS;
}
BOOL CARD_TryWaitBackupAsync(void) {
    return TRUE;
}
void CARD_CancelBackupAsync(void) {
    // No request survives CARDi_RequestStreamCommand on this backend.
}

// Alternating, checksummed records keep the previous settings if a write is interrupted.
// Flash addressing remains limited to the original 512 KiB.
static u32 SettingsChecksum(const u8 *data) {
    u32 hash = 2166136261u;
    for (unsigned i = 0; i < 268; i++)
        hash = (hash ^ data[i]) * 16777619u;
    return hash;
}
static u32 SettingsWord(const u8 *data) {
    return data[0] | (u32)data[1] << 8 | (u32)data[2] << 16 | (u32)data[3] << 24;
}
static void SettingsPutWord(u8 *data, u32 value) {
    for (unsigned i = 0; i < 4; i++)
        data[i] = (u8)(value >> (8 * i));
}
static BOOL ReadSettingsRecord(unsigned slot, u8 *record) {
    return backup_file && SDL_SeekIO(backup_file, BACKUP_SIZE + slot * 272, SDL_IO_SEEK_SET) >= 0 &&
           SDL_ReadIO(backup_file, record, 272) == 272 && SDL_memcmp(record, "BW2PCSET", 8) == 0 &&
           SettingsWord(record + 268) == SettingsChecksum(record);
}
static int LatestSettings(u8 records[2][272]) {
    BOOL first = ReadSettingsRecord(0, records[0]), second = ReadSettingsRecord(1, records[1]);
    if (!first)
        return second ? 1 : -1;
    if (!second)
        return 0;
    return (s32)(SettingsWord(records[1] + 8) - SettingsWord(records[0] + 8)) > 0 ? 1 : 0;
}
BOOL PcCard_ReadSettings(void *data, u32 size) {
    if (!backup_mutex || size != 256)
        return FALSE;
    u8 records[2][272];
    SDL_LockMutex(backup_mutex);
    int slot = LatestSettings(records);
    if (slot >= 0)
        SDL_memcpy(data, records[slot] + 12, size);
    SDL_UnlockMutex(backup_mutex);
    return slot >= 0;
}
BOOL PcCard_WriteSettings(const void *data, u32 size) {
    if (!backup_mutex || size != 256)
        return SDL_SetError("Save is not open");
    u8 records[2][272], record[272] = { 0 };
    SDL_LockMutex(backup_mutex);
    BOOL ok = backup_file != NULL || CreateBackup();
    int previous = LatestSettings(records);
    unsigned slot = previous == 0 ? 1 : 0;
    SDL_memcpy(record, "BW2PCSET", 8);
    SettingsPutWord(record + 8, previous < 0 ? 1 : SettingsWord(records[previous] + 8) + 1);
    SDL_memcpy(record + 12, data, size);
    SettingsPutWord(record + 268, SettingsChecksum(record));
    if (ok)
        ok = SDL_SeekIO(backup_file, BACKUP_SIZE + slot * 272, SDL_IO_SEEK_SET) >= 0 &&
             SDL_WriteIO(backup_file, record, sizeof(record)) == sizeof(record) && SDL_FlushIO(backup_file);
    SDL_UnlockMutex(backup_mutex);
    return ok;
}
