#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "gfl/backup_card.h"
#include "gfl/backup_system.h"
#include "gfl/ui.h"
#include "nitro/host_card.h"
#include "../save.h"
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#ifndef _WIN32
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

#define CHECK(condition)                                                                                               \
    do {                                                                                                               \
        if (!(condition)) {                                                                                            \
            fprintf(stderr, "Backup check failed at line %d: %s (%s)\n", __LINE__, #condition, SDL_GetError());        \
            return EXIT_FAILURE;                                                                                       \
        }                                                                                                              \
    } while (0)

// The first byte of a file, or -1
static int FirstByte(const char *path) {
    size_t size;
    u8 *data = SDL_LoadFile(path, &size);
    int value = data && size ? data[0] : -1;
    SDL_free(data);
    return value;
}
static unsigned read_errors;
static void ReadError(void) {
    read_errors++;
}
static u32 BlockSize(void) {
    return 48;
}
static void InitBlock(void *data) {
    SDL_memset(data, 0, BlockSize());
}
static const SaveBlockDef blocks[] = { { 0, BlockSize, InitBlock }, { 1, BlockSize, InitBlock } };
static const SaveDataParams save_params = { blocks, 2, 0, 0x1000, 0x1000, 0x31053527 };

// Saves as the game does, with a first block that starts with the value
static BOOL Save(const char *path, u8 value) {
    if (!PcCard_OpenBackup(path))
        return FALSE;
    SaveData *save = SaveData_InitMain(&save_params, HEAPID_SYSTEM);
    SaveData_Load(save, HEAPID_SYSTEM);
    *(u8 *)SaveData_GetBlockPtr(save, 0) = value;
    SaveData_SaveStart(save);
    u32 status = SAVE_RESULT_CONTINUE;
    for (unsigned i = 0; i < 10000 && status != SAVE_RESULT_OK && status != SAVE_RESULT_NG; i++)
        status = SaveData_SaveStep(save);
    freeSaveBlocks(save);
    PcCard_CloseBackup();
    return status == SAVE_RESULT_OK;
}
static BOOL Damage(const char *path, u32 offset) {
    u8 value = 0;
    SDL_IOStream *file = SDL_IOFromFile(path, "r+b");
    BOOL done = file && SDL_SeekIO(file, offset, SDL_IO_SEEK_SET) >= 0 && SDL_ReadIO(file, &value, 1) == 1;
    value ^= 0x40;
    done = done && SDL_SeekIO(file, offset, SDL_IO_SEEK_SET) >= 0 && SDL_WriteIO(file, &value, 1) == 1;
    return file && SDL_CloseIO(file) && done;
}

int main(void) {
    u8 source[4096], restored[4096];
    char path[256];
    BOOL written = FALSE;
    CHECK(SDL_Init(0));
    SDL_snprintf(path, sizeof(path), "backup-test-%llu.sav", (unsigned long long)SDL_GetPerformanceCounter());
#ifndef _WIN32
    // Force a real short initial write, then retry in the same session and reopen normally.
    struct rlimit original_limit, short_limit;
    CHECK(getrlimit(RLIMIT_FSIZE, &original_limit) == 0);
    short_limit = original_limit;
    short_limit.rlim_cur = 1024;
    CHECK(setrlimit(RLIMIT_FSIZE, &short_limit) == 0);
    CHECK(PcCard_OpenBackup(path));
    u8 marker = 0x5a;
    BOOL short_write = writeFlashWaitSuccess(0, &marker, 1, NULL);
    CHECK(setrlimit(RLIMIT_FSIZE, &original_limit) == 0);
    CHECK(!short_write);
    SDL_PathInfo failed_info;
    CHECK(!SDL_GetPathInfo(path, &failed_info));
    CHECK(writeFlashWaitSuccess(0, &marker, 1, NULL));
    PcCard_CloseBackup();
    CHECK(PcCard_OpenBackup(path));
    CHECK(readFlashWaitSuccess(0, restored, 1, ReadError) && restored[0] == marker);
    PcCard_CloseBackup();
    CHECK(SDL_RemovePath(path));
#endif
#ifndef _WIN32
    {
        // One running game to a save: while this process has it open, another's open is refused
        char lock[300];
        CHECK(PcCard_OpenBackup(path));
        pid_t other = fork();
        if (other == 0)
            _exit(PcCard_OpenBackup(path) ? 1 : 0);
        int status = -1;
        CHECK(other > 0 && waitpid(other, &status, 0) == other && WIFEXITED(status) && WEXITSTATUS(status) == 0);
        PcCard_CloseBackup();
        // ...and once it is closed, the other may have it
        other = fork();
        if (other == 0)
            _exit(PcCard_OpenBackup(path) ? 0 : 1);
        CHECK(other > 0 && waitpid(other, &status, 0) == other && WIFEXITED(status) && WEXITSTATUS(status) == 0);
        SDL_snprintf(lock, sizeof(lock), "%s.lock", path);
        SDL_RemovePath(lock);
    }
#endif
    // A save appearing after open must never be truncated or overwritten by initialization.
    CHECK(PcCard_OpenBackup(path));
    SDL_IOStream *concurrent = SDL_IOFromFile(path, "wb");
    CHECK(concurrent && SDL_WriteIO(concurrent, "old", 3) == 3 && SDL_CloseIO(concurrent));
    u8 replacement = 0x12;
    CHECK(!writeFlashWaitSuccess(0, &replacement, 1, NULL));
    PcCard_CloseBackup();
    concurrent = SDL_IOFromFile(path, "rb");
    CHECK(concurrent && SDL_ReadIO(concurrent, restored, sizeof(restored)) == 3 && SDL_CloseIO(concurrent));
    CHECK(SDL_memcmp(restored, "old", 3) == 0);
    CHECK(SDL_RemovePath(path));
    CHECK(PcCard_OpenBackup(path));
    CHECK(identifyGameCardBackup());
    CHECK(readFlashWaitSuccess(0, restored, sizeof(restored), ReadError));
    for (unsigned i = 0; i < sizeof(source); i++) {
        CHECK(restored[i] == 0xff);
        source[i] = (u8)(i ^ (i >> 8));
    }
    u16 lock = startWriteFlash(0x25f80, source, sizeof(source), NULL);
    CHECK(getLockIDStatus());
    CHECK(finishBackupGetResult(lock, &written, NULL) && written);
    CHECK(!getLockIDStatus());
    CHECK(readFlashWaitSuccess(0x25f80, restored, sizeof(restored), ReadError));
    CHECK(SDL_memcmp(source, restored, sizeof(source)) == 0);
    CHECK(!readFlashWaitSuccess(512 * 1024 - 1, restored, 2, ReadError));
    CHECK(read_errors == 1);
    PcCard_CloseBackup();
    CHECK(PcCard_OpenBackup(path));
    CHECK(readFlashWaitSuccess(0x25f80, restored, sizeof(restored), ReadError));
    CHECK(SDL_memcmp(source, restored, sizeof(source)) == 0);
    CHECK(readFlashWaitSuccess(0x25f7f, restored, 1, ReadError) && restored[0] == 0xff);
    mainBackupSystemInit(HEAPID_SYSTEM, ReadError, NULL);
    SaveData *save = SaveData_InitMain(&save_params, HEAPID_SYSTEM);
    CHECK(SaveData_Load(save, HEAPID_SYSTEM) == SAVE_LOAD_RESULT_NONE);
    SDL_memcpy(SaveData_GetBlockPtr(save, 0), source, BlockSize());
    SDL_memcpy(SaveData_GetBlockPtr(save, 1), source + 128, BlockSize());
    SaveData_SaveStart(save);
    u32 status = SAVE_RESULT_CONTINUE;
    for (unsigned i = 0; i < 10000 && status != SAVE_RESULT_OK && status != SAVE_RESULT_NG; i++)
        status = SaveData_SaveStep(save);
    CHECK(status == SAVE_RESULT_OK && !GCTX_HIDIsSleepBlocked(1));
    freeSaveBlocks(save);
    PcCard_CloseBackup();
    CHECK(PcCard_OpenBackup(path));
    save = SaveData_InitMain(&save_params, HEAPID_SYSTEM);
    CHECK(SaveData_Load(save, HEAPID_SYSTEM) == SAVE_LOAD_RESULT_OK);
    CHECK(SDL_memcmp(SaveData_GetBlockPtr(save, 0), source, BlockSize()) == 0);
    CHECK(SDL_memcmp(SaveData_GetBlockPtr(save, 1), source + 128, BlockSize()) == 0);
    // Damage one saved copy: the original CRC and backup-selection code must recover the other.
    u8 damaged = 0xff;
    CHECK(writeFlashWaitSuccess(0, &damaged, 1, NULL));
    freeSaveBlocks(save);
    save = SaveData_InitMain(&save_params, HEAPID_SYSTEM);
    status = SaveData_Load(save, HEAPID_SYSTEM);
    CHECK(status == SAVE_LOAD_RESULT_OK);
    CHECK(SDL_memcmp(SaveData_GetBlockPtr(save, 0), source, BlockSize()) == 0);
    freeSaveBlocks(save);
    CHECK(writeFlashWaitSuccess(0x1000, &damaged, 1, NULL));
    save = SaveData_InitMain(&save_params, HEAPID_SYSTEM);
    CHECK(SaveData_Load(save, HEAPID_SYSTEM) == SAVE_LOAD_RESULT_BROKEN);
    freeSaveBlocks(save);
    PcCard_CloseBackup();
    CHECK(SDL_RemovePath(path));
    SDL_IOStream *invalid = SDL_IOFromFile(path, "wb");
    CHECK(invalid && SDL_WriteIO(invalid, source, 3) == 3 && SDL_CloseIO(invalid));
    CHECK(!PcCard_OpenBackup(path));
    SDL_PathInfo info;
    CHECK(SDL_GetPathInfo(path, &info) && info.size == 3);
    CHECK(SDL_RemovePath(path));
#ifndef _WIN32
    // A dangling symlink occupies the save path even though following it fails.
    CHECK(symlink("missing-save-target.sav", path) == 0);
    CHECK(!PcCard_OpenBackup(path));
    CHECK(unlink(path) == 0);
#endif
    // The save as it stood before each change is kept beside it, the newest first, five deep
    char copies[PC_CARD_BACKUPS + 1][300];
    for (unsigned i = 0; i <= PC_CARD_BACKUPS; i++) {
        SDL_snprintf(copies[i], sizeof(copies[i]), "%s.bak%u", path, i + 1);
        SDL_RemovePath(copies[i]);
    }
    char named[300];
    CHECK(PcCard_BackupPath(path, 1, named, sizeof(named)) && SDL_strcmp(named, copies[0]) == 0);
    CHECK(!PcCard_BackupPath(path, 0, named, sizeof(named)));
    CHECK(!PcCard_BackupPath(path, PC_CARD_BACKUPS + 1, named, sizeof(named)));
    CHECK(!PcCard_ValidImage(path));
    // A save's first write has nothing to keep
    CHECK(Save(path, 1) && FirstByte(path) == 1 && FirstByte(copies[0]) == -1);
    CHECK(PcCard_ValidImage(path) && PcCard_LoadableImage(path, &save_params));
    // Each later save keeps the one before it, and the sixth copy is never made
    for (u8 value = 2; value <= 7; value++)
        CHECK(Save(path, value));
    CHECK(FirstByte(path) == 7 && FirstByte(copies[0]) == 6 && FirstByte(copies[4]) == 2);
    CHECK(FirstByte(copies[PC_CARD_BACKUPS]) == -1);
    // Writes that follow one another at once are one save, with one copy
    CHECK(PcCard_OpenBackup(path));
    u8 burst = 8;
    CHECK(writeFlashWaitSuccess(0, &burst, 1, NULL));
    burst = 9;
    CHECK(writeFlashWaitSuccess(0, &burst, 1, NULL));
    // An open save is not replaced under the game
    CHECK(!PcCard_RestoreBackup(path, 1, &save_params));
    PcCard_CloseBackup();
    CHECK(FirstByte(path) == 9 && FirstByte(copies[0]) == 7 && FirstByte(copies[1]) == 6);
    // Putting a copy back keeps the save it replaces as the newest copy
    CHECK(PcCard_RestoreBackup(path, 3, &save_params) && FirstByte(path) == 5);
    CHECK(FirstByte(copies[0]) == 9 && FirstByte(copies[1]) == 7 && FirstByte(copies[3]) == 5);
    CHECK(PcCard_OpenBackup(path));
    CHECK(readFlashWaitSuccess(0, restored, 1, ReadError) && restored[0] == 5);
    PcCard_CloseBackup();
    // A copy that is no save is refused, and the save stays as it is
    SDL_IOStream *broken = SDL_IOFromFile(copies[1], "wb");
    CHECK(broken && SDL_WriteIO(broken, source, 3) == 3 && SDL_CloseIO(broken));
    CHECK(!PcCard_ValidImage(copies[1]) && !PcCard_RestoreBackup(path, 2, &save_params) && FirstByte(path) == 5);
    CHECK(!PcCard_RestoreBackup(path, 0, &save_params) &&
          !PcCard_RestoreBackup(path, PC_CARD_BACKUPS + 1, &save_params));
    // One of a save's two copies can be damaged and the save still loads; with the same block damaged in both it
    // does not, though the file is of the right size and holds something
    CHECK(PcCard_LoadableImage(copies[2], &save_params));
    CHECK(Damage(copies[2], 5) && PcCard_LoadableImage(copies[2], &save_params));
    CHECK(Damage(copies[2], 0x1000 + 5) && PcCard_ValidImage(copies[2]));
    CHECK(!PcCard_LoadableImage(copies[2], &save_params) && !PcCard_RestoreBackup(path, 3, &save_params));
    CHECK(FirstByte(path) == 5 && FirstByte(copies[0]) == 9);
    {
        // A copy put back over a file that is no save (its size is wrong) sets that file aside, twice under two
        // names. The newest copy that loads is the one offered for it, and none for a save that opens.
        char cut[300], aside[2][320];
        SDL_snprintf(cut, sizeof(cut), "%s.cut", path);
        CHECK(PcCard_BackupPath(cut, 1, named, sizeof(named)) && SDL_CopyFile(copies[2], named));
        CHECK(PcCard_BackupPath(cut, 2, named, sizeof(named)) && SDL_CopyFile(path, named));
        for (int i = 0; i < 2; i++) {
            SDL_snprintf(aside[i], sizeof(aside[i]), "%s.damaged%d", cut, i + 1);
            SDL_RemovePath(aside[i]);
            source[0] = (u8)(0x61 + i);
            CHECK(SDL_SaveFile(cut, source, 3000) && !PcCard_OpenBackup(cut));
            CHECK(PcCard_CopyFor(cut, &save_params) == 2);
            CHECK(PcCard_RestoreBackup(cut, 2, &save_params) && FirstByte(cut) == 5 && PcCard_CopyFor(cut, &save_params) == 0);
            CHECK(SDL_GetPathInfo(aside[i], &info) && info.size == 3000 && FirstByte(aside[i]) == 0x61 + i);
        }
        CHECK(FirstByte(aside[0]) == 0x61);
        CHECK(SDL_RemovePath(cut) && PcCard_CopyFor(cut, &save_params) == 0);
        for (int i = 0; i < 2; i++)
            CHECK(SDL_RemovePath(aside[i]) && PcCard_BackupPath(cut, i + 1, named, sizeof(named)) && SDL_RemovePath(named));
        SDL_snprintf(named, sizeof(named), "%s.lock", cut);
        SDL_RemovePath(named);
    }
    {
        // A save copied over another: the open one is read as it is, the other's own becomes its newest copy
        char other[300], kept[320];
        SDL_snprintf(other, sizeof(other), "%s.other", path);
        u8 block[4];
        CHECK(Save(other, 0x21) && PcCard_OpenBackup(path));
        CHECK(!PcCard_CopySave(other, path, &save_params) && !PcCard_CopySave(path, path, &save_params));
        CHECK(PcCard_CopySave(path, other, &save_params) && FirstByte(other) == 5);
        CHECK(PcCard_BackupPath(other, 1, kept, sizeof(kept)) && FirstByte(kept) == 0x21);
        // The same save copied again and again pushes nothing off the end of the kept copies
        for (unsigned i = 0; i < PC_CARD_BACKUPS + 1; i++)
            CHECK(PcCard_CopySave(path, other, &save_params));
        CHECK(PcCard_BackupPath(other, 2, kept, sizeof(kept)) && FirstByte(kept) == 0x21);
#ifndef _WIN32
        // The open save's own lock was not let go
        pid_t second = fork();
        if (second == 0) {
            PcCard_CloseBackup();
            _exit(PcCard_OpenBackup(path) ? 1 : 0);
        }
        int status = -1;
        CHECK(second > 0 && waitpid(second, &status, 0) == second && WIFEXITED(status) && WEXITSTATUS(status) == 0);
#endif
        PcCard_CloseBackup();
        // The block is the one saved last, whichever of the two copies that is in
        CHECK(PcCard_ReadBlock(other, &save_params, 0, block, sizeof(block)) && block[0] == 5);
        CHECK(Save(other, 0x22) && PcCard_ReadBlock(other, &save_params, 0, block, sizeof(block)) && block[0] == 0x22);
        CHECK(Save(other, 0x23) && PcCard_ReadBlock(other, &save_params, 0, block, sizeof(block)) && block[0] == 0x23);
        CHECK(!PcCard_ReadBlock(other, &save_params, 9, block, sizeof(block)));
        // A save the game could not load is not copied, and the other stays
        CHECK(!PcCard_CopySave(copies[2], other, &save_params));
        CHECK(PcCard_ReadBlock(other, &save_params, 0, block, sizeof(block)) && block[0] == 0x23);
        // Deleting takes the copies as well, and never the open save
        CHECK(PcCard_OpenBackup(path) && !PcCard_DeleteSave(path) && SDL_GetPathInfo(path, NULL));
        CHECK(PcCard_BackupPath(other, 1, kept, sizeof(kept)) && SDL_GetPathInfo(kept, NULL));
        CHECK(PcCard_DeleteSave(other) && !SDL_GetPathInfo(other, NULL));
        for (unsigned i = 1; i <= PC_CARD_BACKUPS; i++)
            CHECK(PcCard_BackupPath(other, i, kept, sizeof(kept)) && !SDL_GetPathInfo(kept, NULL));
#ifndef _WIN32
        second = fork();
        if (second == 0) {
            PcCard_CloseBackup();
            _exit(PcCard_OpenBackup(path) ? 1 : 0);
        }
        CHECK(second > 0 && waitpid(second, &status, 0) == second && WIFEXITED(status) && WEXITSTATUS(status) == 0);
#endif
        PcCard_CloseBackup();
        SDL_RemovePath(other);
        for (unsigned i = 1; i <= PC_CARD_BACKUPS; i++)
            if (PcCard_BackupPath(other, i, kept, sizeof(kept)))
                SDL_RemovePath(kept);
        SDL_snprintf(kept, sizeof(kept), "%s.lock", other);
        SDL_RemovePath(kept);
    }
    // A folder that cannot be written is not taken for a second running copy of the game
    CHECK(!PcCard_OpenBackup("no-such-folder/a.sav") && !SDL_strstr(SDL_GetError(), "running copy"));
#ifndef _WIN32
    {
        // A write to a save that fails part of the way fails, and leaves the file and the image in memory as they were
        size_t beforeSize, afterSize;
        u8 garbage[4096], marked = 0x33;
        SDL_memset(garbage, 0x77, sizeof(garbage));
        CHECK(PcCard_OpenBackup(path) && writeFlashWaitSuccess(0x40000, &marked, 1, NULL));
        u8 *before = SDL_LoadFile(path, &beforeSize);
        signal(SIGXFSZ, SIG_IGN);
        CHECK(setrlimit(RLIMIT_FSIZE, &short_limit) == 0);
        short_write = writeFlashWaitSuccess(512, garbage, sizeof(garbage), NULL);
        CHECK(setrlimit(RLIMIT_FSIZE, &original_limit) == 0);
        CHECK(!short_write);
        u8 *after = SDL_LoadFile(path, &afterSize);
        CHECK(before && after && beforeSize == afterSize && SDL_memcmp(before, after, beforeSize) == 0);
        CHECK(readFlashWaitSuccess(512, restored, sizeof(restored), ReadError));
        CHECK(SDL_memcmp(restored, before + 512, sizeof(restored)) == 0);
        // ...and the next one is written
        CHECK(writeFlashWaitSuccess(512, garbage, sizeof(garbage), NULL));
        CHECK(readFlashWaitSuccess(512, restored, sizeof(restored), ReadError));
        CHECK(SDL_memcmp(restored, garbage, sizeof(restored)) == 0);
        PcCard_CloseBackup();
        SDL_free(before);
        SDL_free(after);
    }
#endif
    GFL_HeapDelete(HEAPID_SYSTEM);
    for (unsigned i = 0; i <= PC_CARD_BACKUPS; i++)
        SDL_RemovePath(copies[i]);
    CHECK(SDL_RemovePath(path));
    // A test's run that names no saves of its own is known for one, so that it can be refused the player's
    const char *const play[] = { "HOME=/x", "POKEBW2_VSYNC=1", NULL };
    const char *const test[] = { "HOME=/x", "POKEBW2_TEST_WILD_BATTLE=1500", NULL };
    const char *const replay[] = { "POKEBW2_INPUT_REPLAY=/tmp/keys.txt", NULL };
    const char *const testWithFile[] = { "POKEBW2_TEST_TURBO=4", "POKEBW2_SAVE_FILE=/tmp/a.sav", NULL };
    const char *const testWithDirectory[] = { "POKEBW2_SAVE_DIR=/tmp/saves", "POKEBW2_TEST_SHOTS=/tmp/s:10", NULL };
    CHECK(!PcSave_ScriptedRun(NULL) && !PcSave_ScriptedRun(play));
    CHECK(PcSave_ScriptedRun(test) && PcSave_ScriptedRun(replay));
    CHECK(!PcSave_ScriptedRun(testWithFile) && !PcSave_ScriptedRun(testWithDirectory));
    SDL_Quit();
    puts("Original backup callbacks, 64-bit buffers, persistence, save bounds, failed writes, kept copies and the test-run guard "
         "passed");
    {
        char lock[300];
        SDL_snprintf(lock, sizeof(lock), "%s.lock", path);
        SDL_RemovePath(lock);
    }
    return EXIT_SUCCESS;
}
