#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "nitro/card.h"
#include "gfl/std.h"
#include "nitro/host_card.h"
#include "nitro/os.h"
#include <SDL3/SDL.h>
#include <errno.h>
#include <fcntl.h>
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

// Publish a complete erased flash image without replacing a save created by another process.
static BOOL CreateBackup(void) {
    char *temporary = NULL;
    int fd = -1;
    BOOL complete = FALSE;
    if (SDL_asprintf(&temporary, "%s.tmp-%llu", backup_path, (unsigned long long)SDL_GetPerformanceCounter()) < 0)
        return FALSE;
#ifdef _WIN32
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
    fd = open(temporary, O_CREAT | O_EXCL | O_WRONLY, 0600);
    if (fd >= 0) {
        complete = write(fd, backup, sizeof(backup)) == sizeof(backup);
        if (complete && fsync(fd) != 0)
            complete = FALSE;
        if (close(fd) != 0)
            complete = FALSE;
        // link() fails if the destination exists; rename() would overwrite a concurrent creator.
        if (complete)
            complete = link(temporary, backup_path) == 0;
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

BOOL PcCard_ValidImage(const char *path) {
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(path, &info) || info.type != SDL_PATHTYPE_FILE || info.size < BACKUP_SIZE ||
        info.size > BACKUP_SIZE + 544)
        return FALSE;
    SDL_IOStream *file = SDL_IOFromFile(path, "rb");
    if (!file)
        return FALSE;
    // An erased image is no save
    BOOL holds = FALSE;
    u8 block[4096];
    for (unsigned i = 0; i < BACKUP_SIZE / sizeof(block) && !holds; i++) {
        if (SDL_ReadIO(file, block, sizeof(block)) != sizeof(block))
            break;
        for (unsigned j = 0; j < sizeof(block) && !holds; j++)
            holds = block[j] != 0xff;
    }
    SDL_CloseIO(file);
    return holds;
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
    char path[1024];
    if (SDL_snprintf(path, sizeof(path), "%s.lock", save) >= (int)sizeof(path))
        return FALSE;
#ifdef _WIN32
    wchar_t *wide = (wchar_t *)SDL_iconv_string("WCHAR_T", "UTF-8", path, SDL_strlen(path) + 1);
    if (wide)
        save_lock = CreateFileW(wide, GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, FILE_FLAG_DELETE_ON_CLOSE, NULL);
    SDL_free(wide);
    return save_lock != INVALID_HANDLE_VALUE;
#else
    struct flock whole = { .l_type = F_WRLCK, .l_whence = SEEK_SET };
    save_lock = open(path, O_CREAT | O_RDWR, 0600);
    if (save_lock >= 0 && fcntl(save_lock, F_SETLK, &whole) == 0)
        return TRUE;
    Unlock();
    return FALSE;
#endif
}

// The copies move down one place, the oldest drops off, and the file given becomes the newest. It is copied beside
// its place and moved in, so a copy is whole or absent.
static BOOL KeepCopy(const char *save, const char *source) {
    char from[1024], to[1024];
    if (!PcCard_BackupPath(save, 1, to, sizeof(to)) || SDL_snprintf(from, sizeof(from), "%s.tmp", to) >= (int)sizeof(from))
        return FALSE;
    if (!SDL_CopyFile(source, from))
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

BOOL PcCard_RestoreBackup(const char *save, unsigned number) {
    char chosen[1024], staged[1024];
    if (backup_path)
        return SDL_SetError("The save is open");
    if (!PcCard_BackupPath(save, number, chosen, sizeof(chosen)) || !PcCard_ValidImage(chosen))
        return SDL_SetError("That copy of the save cannot be used");
    // The chosen copy is set aside first: keeping the present save moves every copy down a place
    if (SDL_snprintf(staged, sizeof(staged), "%s.restore", save) >= (int)sizeof(staged) ||
        !SDL_CopyFile(chosen, staged))
        return FALSE;
    Sync(staged);
    SDL_PathInfo info;
    if (SDL_GetPathInfo(save, &info) && PcCard_ValidImage(save) && !KeepCopy(save, save)) {
        SDL_RemovePath(staged);
        return FALSE;
    }
    if (!SDL_RenamePath(staged, save)) {
        SDL_RemovePath(staged);
        return FALSE;
    }
    return TRUE;
}

BOOL PcCard_OpenBackup(const char *path) {
    SDL_PathInfo info;
    PcCard_CloseBackup();
    SDL_memset(backup, 0xff, sizeof(backup));
    written = false;
    backup_path = SDL_strdup(path);
    backup_mutex = SDL_CreateMutex();
    if (!backup_path || !backup_mutex) {
        PcCard_CloseBackup();
        return FALSE;
    }
    if (!Lock(path)) {
        PcCard_CloseBackup();
        return SDL_SetError("This save is in use by another running copy of the game");
    }
    if (SDL_GetPathInfo(path, &info)) {
        if (info.type != SDL_PATHTYPE_FILE || (info.size < BACKUP_SIZE || info.size > BACKUP_SIZE + 544)) {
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
BOOL CARDi_RequestStreamCommand(uptr src, uptr dest, u32 size, MIDmaCallback callback, void *arg, BOOL async,
                                CARDRequest request, int retries, CARDRequestMode mode) {
    (void)async;
    (void)retries;
    uptr offset = request == CARD_REQ_READ_BACKUP ? src : dest;
    result = CARD_RESULT_INVALID_PARAM;
    if (backup_path && offset <= BACKUP_SIZE && size <= BACKUP_SIZE - offset) {
        if (request == CARD_REQ_READ_BACKUP && dest) {
            SDL_memcpy((void *)dest, backup + offset, size);
            result = CARD_RESULT_SUCCESS;
        } else if (request == CARD_REQ_WRITE_BACKUP && src) {
            KeepBeforeWrite();
            // A short initial write must not leave a truncated save at the final path.
            if (!backup_file)
                CreateBackup();
            result = CARD_RESULT_FAILURE;
            if (backup_file && SDL_SeekIO(backup_file, (Sint64)offset, SDL_IO_SEEK_SET) >= 0 &&
                SDL_WriteIO(backup_file, (const void *)src, size) == size && SDL_FlushIO(backup_file)) {
                SDL_memcpy(backup + offset, (const void *)src, size);
                result = CARD_RESULT_SUCCESS;
                if (mode == CARD_REQUEST_MODE_SEND_VERIFY) {
                    if (SDL_SeekIO(backup_file, (Sint64)offset, SDL_IO_SEEK_SET) < 0 ||
                        SDL_ReadIO(backup_file, backup + offset, size) != size ||
                        SDL_memcmp(backup + offset, (const void *)src, size) != 0)
                        result = CARD_RESULT_FAILURE;
                }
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
