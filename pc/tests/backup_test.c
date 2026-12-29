// The backup device and the save file: what is written is read back, a write that fails or is cut off costs no save,
// kept copies, restoring, copying and deleting, the lock between two running games, and files of the build before.
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include "../save.h"
#include "check.h"
#include "gfl/backup_card.h"
#include "gfl/backup_system.h"
#include "gfl/ui.h"
#include "nitro/host_card.h"
#include <SDL3/SDL.h>
#ifndef _WIN32
#include <signal.h>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

enum { IMAGE_SIZE = 512 * 1024, SETTINGS_SIZE = 256, RECORD_SIZE = 272 };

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

// The save every part works on, and bytes to write and read back
static char path[256];
static u8 pattern[4096], restored[4096];

// A file beside another, named by what follows its name. Valid until the eighth call after.
static const char *Beside(const char *file, const char *suffix) {
    static char names[8][320];
    static unsigned next;
    char *name = names[next++ % 8];
    CHECK(SDL_snprintf(name, sizeof(names[0]), "%s%s", file, suffix) < (int)sizeof(names[0]));
    return name;
}
static const char *Kept(const char *file, unsigned number) {
    char suffix[16];
    SDL_snprintf(suffix, sizeof(suffix), ".bak%u", number);
    return Beside(file, suffix);
}
static BOOL Exists(const char *file) {
    return SDL_GetPathInfo(file, NULL);
}
// The first byte of a file, or -1
static int FirstByte(const char *file) {
    size_t size;
    u8 *data = SDL_LoadFile(file, &size);
    int value = data && size ? data[0] : -1;
    SDL_free(data);
    return value;
}
static u8 ReadByte(u32 at) {
    u8 value = 0;
    CHECK(readFlashWaitSuccess(at, &value, 1, ReadError));
    return value;
}
static BOOL WriteByte(u32 at, u8 value) {
    return writeFlashWaitSuccess(at, &value, 1, NULL);
}
// The first byte of the save's first block, from the copy the game would load
static int Block(const char *file) {
    u8 block[4];
    return PcCard_ReadBlock(file, &save_params, 0, block, sizeof(block)) ? block[0] : -1;
}
static BOOL GameSave(SaveData *save) {
    SaveData_SaveStart(save);
    u32 status = SAVE_RESULT_CONTINUE;
    for (unsigned i = 0; i < 10000 && status != SAVE_RESULT_OK && status != SAVE_RESULT_NG; i++)
        status = SaveData_SaveStep(save);
    return status == SAVE_RESULT_OK;
}
// Saves as the game does, with a first block that starts with the value
static BOOL Save(const char *file, u8 value) {
    if (!PcCard_OpenBackup(file))
        return FALSE;
    SaveData *save = SaveData_InitMain(&save_params, HEAPID_SYSTEM);
    SaveData_Load(save, HEAPID_SYSTEM);
    *(u8 *)SaveData_GetBlockPtr(save, 0) = value;
    BOOL saved = GameSave(save);
    freeSaveBlocks(save);
    PcCard_CloseBackup();
    return saved;
}
static void Put(const char *file, const void *data, size_t size) {
    CHECK(SDL_SaveFile(file, data, size));
}
static void Damage(const char *file, u32 offset) {
    u8 value = 0;
    SDL_IOStream *stream = SDL_IOFromFile(file, "r+b");
    CHECK(stream && SDL_SeekIO(stream, offset, SDL_IO_SEEK_SET) >= 0 && SDL_ReadIO(stream, &value, 1) == 1);
    value ^= 0x40;
    CHECK(SDL_SeekIO(stream, offset, SDL_IO_SEEK_SET) >= 0 && SDL_WriteIO(stream, &value, 1) == 1);
    CHECK(SDL_CloseIO(stream));
}
// A save with its copies and lock, gone
static void Forget(const char *file) {
    SDL_RemovePath(file);
    for (unsigned number = 1; number <= PC_CARD_BACKUPS; number++)
        SDL_RemovePath(Kept(file, number));
    SDL_RemovePath(Beside(file, ".lock"));
}

#ifndef _WIN32
// Whether another process can open the save while this one stays as it is
static BOOL OtherCanOpen(const char *file) {
    pid_t other = fork();
    if (other == 0) {
        PcCard_CloseBackup();
        _exit(PcCard_OpenBackup(file) ? 0 : 1);
    }
    int status = -1;
    CHECK(other > 0 && waitpid(other, &status, 0) == other && WIFEXITED(status));
    return WEXITSTATUS(status) == 0;
}

// No file may reach past the limit while it holds
static struct rlimit unlimited;
static void Limit(rlim_t bytes) {
    struct rlimit limit = unlimited;
    limit.rlim_cur = bytes;
    CHECK(setrlimit(RLIMIT_FSIZE, &limit) == 0);
}
static void Unlimit(void) {
    CHECK(setrlimit(RLIMIT_FSIZE, &unlimited) == 0);
}

// A real short initial write leaves no file, and the same session can then make one
static void TestShortFirstWrite(void) {
    CHECK(PcCard_OpenBackup(path));
    Limit(1024);
    BOOL wrote = WriteByte(0, 0x5a);
    Unlimit();
    CHECK(!wrote && !Exists(path));
    CHECK(WriteByte(0, 0x5a));
    PcCard_CloseBackup();
    CHECK(PcCard_OpenBackup(path) && ReadByte(0) == 0x5a);
    PcCard_CloseBackup();
    CHECK(SDL_RemovePath(path));
}

// One running game to a save: while this process has it open, another's open is refused, and not after
static void TestOneGame(void) {
    CHECK(PcCard_OpenBackup(path));
    CHECK(!OtherCanOpen(path));
    PcCard_CloseBackup();
    CHECK(OtherCanOpen(path));
}

// A write that fails part of the way fails, and leaves the file and the image in memory as they were
static void TestFailedWrite(void) {
    size_t beforeSize, afterSize;
    u8 garbage[4096];
    SDL_memset(garbage, 0x77, sizeof(garbage));
    CHECK(PcCard_OpenBackup(path) && WriteByte(0x40000, 0x33));
    u8 *before = SDL_LoadFile(path, &beforeSize);
    signal(SIGXFSZ, SIG_IGN);
    Limit(1024);
    BOOL wrote = writeFlashWaitSuccess(512, garbage, sizeof(garbage), NULL);
    Unlimit();
    signal(SIGXFSZ, SIG_DFL);
    CHECK(!wrote);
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

// Forks a process that the system kills as a file reaches the limit, which stops a write where losing power could.
// Returns TRUE in that process, after its file size is limited; in this one, FALSE once it has died of the limit.
static BOOL DiesWriting(rlim_t limit) {
    pid_t child = fork();
    if (child == 0) {
        const struct rlimit no_core = { 0, 0 };
        setrlimit(RLIMIT_CORE, &no_core);
        Limit(limit);
        return TRUE;
    }
    int status = -1;
    CHECK(child > 0 && waitpid(child, &status, 0) == child);
    CHECK(WIFSIGNALED(status) && WTERMSIG(status) == SIGXFSZ);
    return FALSE;
}

// Cut off while the first file is made: there is no save, rather than part of one
static void TestCutWhileCreating(const char *file) {
    CHECK(PcCard_OpenBackup(file));
    if (DiesWriting(0)) {
        WriteByte(0, 1);
        _exit(0);
    }
    PcCard_CloseBackup();
    CHECK(!Exists(file));
    int count = 0;
    char **left = SDL_GlobDirectory(".", Beside(file, ".tmp-*"), 0, &count);
    CHECK(left && count == 1 && SDL_RemovePath(left[0]));
    SDL_free(left);
    CHECK(PcCard_OpenBackup(file) && ReadByte(0) == 0xff);
    PcCard_CloseBackup();
}

// Cut off in the middle of a write into a save: the game's other copy loads, and the kept copy is the whole save
static void TestCutWhileSaving(const char *file) {
    u8 garbage[4096];
    SDL_memset(garbage, 0x77, sizeof(garbage));
    CHECK(Save(file, 0x51));
    if (DiesWriting(IMAGE_SIZE)) {
        // The first write keeps the copy, with room for it
        CHECK(PcCard_OpenBackup(file) && WriteByte(0x40000, 1));
        Limit(1024);
        writeFlashWaitSuccess(0, garbage, sizeof(garbage), NULL);
        _exit(0);
    }
    size_t size;
    u8 *data = SDL_LoadFile(file, &size);
    CHECK(data && size == IMAGE_SIZE && data[0] == 0x77 && data[1023] == 0x77 && data[1024] != 0x77);
    SDL_free(data);
    CHECK(PcCard_LoadableImage(file, &save_params) && Block(file) == 0x51);
    CHECK(Block(Kept(file, 1)) == 0x51 && FirstByte(Kept(file, 1)) == 0x51);
    CHECK(PcCard_OpenBackup(file));
    PcCard_CloseBackup();
}

// Cut off in the middle of a settings record: the one before it is read
static void TestCutWhileSettings(const char *file) {
    u8 settings[SETTINGS_SIZE], got[SETTINGS_SIZE];
    SDL_memset(settings, 0x11, sizeof(settings));
    CHECK(PcCard_OpenBackup(file) && PcCard_WriteSettings(settings, sizeof(settings)));
    PcCard_CloseBackup();
    if (DiesWriting(IMAGE_SIZE + RECORD_SIZE + 100)) {
        SDL_memset(settings, 0x22, sizeof(settings));
        CHECK(PcCard_OpenBackup(file));
        PcCard_WriteSettings(settings, sizeof(settings));
        _exit(0);
    }
    SDL_PathInfo info;
    CHECK(SDL_GetPathInfo(file, &info) && info.size == IMAGE_SIZE + RECORD_SIZE + 100);
    CHECK(PcCard_OpenBackup(file) && PcCard_ReadSettings(got, sizeof(got)));
    CHECK(SDL_memcmp(got, settings, sizeof(got)) == 0);
    PcCard_CloseBackup();
}

static void TestCutShort(void) {
    const char *file = Beside(path, ".power");
    char own[300];
    SDL_strlcpy(own, file, sizeof(own));
    TestCutWhileCreating(own);
    Forget(own);
    TestCutWhileSaving(own);
    Forget(own);
    TestCutWhileSettings(own);
    Forget(own);
}
#endif

// A save appearing after open is never truncated or overwritten by initialization
static void TestNeverOverAnother(void) {
    CHECK(PcCard_OpenBackup(path));
    Put(path, "old", 3);
    CHECK(!WriteByte(0, 0x12));
    PcCard_CloseBackup();
    size_t size;
    char *data = SDL_LoadFile(path, &size);
    CHECK(data && size == 3 && SDL_memcmp(data, "old", 3) == 0);
    SDL_free(data);
    CHECK(SDL_RemovePath(path));
}

// An erased device, a write through the game's own calls, and the bounds
static void TestReadWrite(void) {
    BOOL written = FALSE;
    CHECK(PcCard_OpenBackup(path));
    CHECK(identifyGameCardBackup());
    CHECK(readFlashWaitSuccess(0, restored, sizeof(restored), ReadError));
    for (unsigned i = 0; i < sizeof(pattern); i++) {
        CHECK(restored[i] == 0xff);
        pattern[i] = (u8)(i ^ (i >> 8));
    }
    u16 lock = startWriteFlash(0x25f80, pattern, sizeof(pattern), NULL);
    CHECK(getLockIDStatus());
    CHECK(finishBackupGetResult(lock, &written, NULL) && written);
    CHECK(!getLockIDStatus());
    CHECK(readFlashWaitSuccess(0x25f80, restored, sizeof(restored), ReadError));
    CHECK(SDL_memcmp(pattern, restored, sizeof(pattern)) == 0);
    CHECK(!readFlashWaitSuccess(IMAGE_SIZE - 1, restored, 2, ReadError));
    CHECK(read_errors == 1);
    PcCard_CloseBackup();
    CHECK(PcCard_OpenBackup(path));
    CHECK(readFlashWaitSuccess(0x25f80, restored, sizeof(restored), ReadError));
    CHECK(SDL_memcmp(pattern, restored, sizeof(pattern)) == 0);
    CHECK(ReadByte(0x25f7f) == 0xff);
    PcCard_CloseBackup();
}

static void CheckBlocks(SaveData *save) {
    CHECK(SDL_memcmp(SaveData_GetBlockPtr(save, 0), pattern, BlockSize()) == 0);
    CHECK(SDL_memcmp(SaveData_GetBlockPtr(save, 1), pattern + 128, BlockSize()) == 0);
}
static SaveData *Load(u32 expected) {
    SaveData *save = SaveData_InitMain(&save_params, HEAPID_SYSTEM);
    CHECK(SaveData_Load(save, HEAPID_SYSTEM) == expected);
    return save;
}

// The game's own save code over the device: it recovers one damaged copy and calls two broken
static void TestGameSave(void) {
    CHECK(PcCard_OpenBackup(path));
    mainBackupSystemInit(HEAPID_SYSTEM, ReadError, NULL);
    SaveData *save = Load(SAVE_LOAD_RESULT_NONE);
    SDL_memcpy(SaveData_GetBlockPtr(save, 0), pattern, BlockSize());
    SDL_memcpy(SaveData_GetBlockPtr(save, 1), pattern + 128, BlockSize());
    CHECK(GameSave(save) && !GCTX_HIDIsSleepBlocked(1));
    freeSaveBlocks(save);
    PcCard_CloseBackup();
    CHECK(PcCard_OpenBackup(path));
    save = Load(SAVE_LOAD_RESULT_OK);
    CheckBlocks(save);
    freeSaveBlocks(save);
    CHECK(WriteByte(0, 0xff));
    save = Load(SAVE_LOAD_RESULT_OK);
    CheckBlocks(save);
    freeSaveBlocks(save);
    CHECK(WriteByte(0x1000, 0xff));
    save = Load(SAVE_LOAD_RESULT_BROKEN);
    freeSaveBlocks(save);
    PcCard_CloseBackup();
    CHECK(SDL_RemovePath(path));
}

// What is in the save's place and is no save is refused and left as it is
static void TestUnusableFiles(void) {
    Put(path, pattern, 3);
    CHECK(!PcCard_OpenBackup(path));
    SDL_PathInfo info;
    CHECK(SDL_GetPathInfo(path, &info) && info.size == 3);
    CHECK(SDL_RemovePath(path));
#ifndef _WIN32
    // A dangling symlink occupies the save path even though following it fails
    CHECK(symlink("missing-save-target.sav", path) == 0);
    CHECK(!PcCard_OpenBackup(path));
    CHECK(unlink(path) == 0);
#endif
    // A folder that cannot be written is not taken for a second running copy of the game
    CHECK(!PcCard_OpenBackup("no-such-folder/a.sav") && !SDL_strstr(SDL_GetError(), "running copy"));
}

// The save as it stood before each change is kept beside it, the newest first, five deep
static void TestKeptCopies(void) {
    char named[300];
    Forget(path);
    CHECK(PcCard_BackupPath(path, 1, named, sizeof(named)) && SDL_strcmp(named, Kept(path, 1)) == 0);
    CHECK(!PcCard_BackupPath(path, 0, named, sizeof(named)));
    CHECK(!PcCard_BackupPath(path, PC_CARD_BACKUPS + 1, named, sizeof(named)));
    CHECK(!PcCard_ValidImage(path));
    // A save's first write has nothing to keep
    CHECK(Save(path, 1) && FirstByte(path) == 1 && !Exists(Kept(path, 1)));
    CHECK(PcCard_ValidImage(path) && PcCard_LoadableImage(path, &save_params));
    // Each later save keeps the one before it, and the sixth copy is never made
    for (u8 value = 2; value <= 7; value++)
        CHECK(Save(path, value));
    CHECK(FirstByte(path) == 7 && FirstByte(Kept(path, 1)) == 6 && FirstByte(Kept(path, 5)) == 2);
    CHECK(!Exists(Kept(path, PC_CARD_BACKUPS + 1)));
    // Writes that follow one another at once are one save, with one copy
    CHECK(PcCard_OpenBackup(path) && WriteByte(0, 8) && WriteByte(0, 9));
    // An open save is not replaced under the game
    CHECK(!PcCard_RestoreBackup(path, 1, &save_params));
    PcCard_CloseBackup();
    CHECK(FirstByte(path) == 9 && FirstByte(Kept(path, 1)) == 7 && FirstByte(Kept(path, 2)) == 6);
}

static void TestRestore(void) {
    // Putting a copy back keeps the save it replaces as the newest copy
    CHECK(PcCard_RestoreBackup(path, 3, &save_params) && FirstByte(path) == 5);
    CHECK(FirstByte(Kept(path, 1)) == 9 && FirstByte(Kept(path, 2)) == 7 && FirstByte(Kept(path, 4)) == 5);
    CHECK(PcCard_OpenBackup(path) && ReadByte(0) == 5);
    PcCard_CloseBackup();
    // A copy that is no save is refused, and the save stays as it is
    Put(Kept(path, 2), pattern, 3);
    CHECK(!PcCard_ValidImage(Kept(path, 2)) && !PcCard_RestoreBackup(path, 2, &save_params) && FirstByte(path) == 5);
    CHECK(!PcCard_RestoreBackup(path, 0, &save_params) &&
          !PcCard_RestoreBackup(path, PC_CARD_BACKUPS + 1, &save_params));
    // One of a save's two copies can be damaged and the save still loads; with the same block damaged in both it
    // does not, though the file is of the right size and holds something
    CHECK(PcCard_LoadableImage(Kept(path, 3), &save_params));
    Damage(Kept(path, 3), 5);
    CHECK(PcCard_LoadableImage(Kept(path, 3), &save_params));
    Damage(Kept(path, 3), 0x1000 + 5);
    CHECK(PcCard_ValidImage(Kept(path, 3)) && !PcCard_LoadableImage(Kept(path, 3), &save_params));
    CHECK(!PcCard_RestoreBackup(path, 3, &save_params) && FirstByte(path) == 5 && FirstByte(Kept(path, 1)) == 9);
}

// A copy put back over a file that is no save (its size is wrong) sets that file aside, twice under two names. The
// newest copy that loads is the one offered for it, and none for a save that opens.
static void TestSetAside(void) {
    char cut[300];
    SDL_snprintf(cut, sizeof(cut), "%s.cut", path);
    CHECK(SDL_CopyFile(Kept(path, 3), Kept(cut, 1)));
    CHECK(SDL_CopyFile(path, Kept(cut, 2)));
    const char *aside[2] = { Beside(cut, ".damaged1"), Beside(cut, ".damaged2") };
    for (int i = 0; i < 2; i++) {
        SDL_RemovePath(aside[i]);
        u8 wrong[3000] = { (u8)(0x61 + i) };
        Put(cut, wrong, sizeof(wrong));
        CHECK(!PcCard_OpenBackup(cut));
        CHECK(PcCard_CopyFor(cut, &save_params) == 2);
        CHECK(PcCard_RestoreBackup(cut, 2, &save_params) && FirstByte(cut) == 5 &&
              PcCard_CopyFor(cut, &save_params) == 0);
        SDL_PathInfo info;
        CHECK(SDL_GetPathInfo(aside[i], &info) && info.size == 3000 && FirstByte(aside[i]) == 0x61 + i);
    }
    CHECK(FirstByte(aside[0]) == 0x61);
    CHECK(SDL_RemovePath(cut) && PcCard_CopyFor(cut, &save_params) == 0);
    CHECK(SDL_RemovePath(aside[0]) && SDL_RemovePath(aside[1]));
    Forget(cut);
}

// A save copied over another: the open one is read as it is, the other's own becomes its newest copy
static void TestCopy(const char *other) {
    CHECK(Save(other, 0x21) && PcCard_OpenBackup(path));
    CHECK(!PcCard_CopySave(other, path, &save_params) && !PcCard_CopySave(path, path, &save_params));
    CHECK(PcCard_CopySave(path, other, &save_params) && FirstByte(other) == 5);
    CHECK(FirstByte(Kept(other, 1)) == 0x21);
    // The same save copied again and again pushes nothing off the end of the kept copies
    for (unsigned i = 0; i < PC_CARD_BACKUPS + 1; i++)
        CHECK(PcCard_CopySave(path, other, &save_params));
    CHECK(FirstByte(Kept(other, 2)) == 0x21);
#ifndef _WIN32
    // The open save's own lock was not let go
    CHECK(!OtherCanOpen(path));
    CHECK(OtherCanOpen(other));
#endif
    PcCard_CloseBackup();
    // The block is the one saved last, whichever of the two copies that is in
    CHECK(Block(other) == 5);
    CHECK(Save(other, 0x22) && Block(other) == 0x22);
    CHECK(Save(other, 0x23) && Block(other) == 0x23);
    u8 block[4];
    CHECK(!PcCard_ReadBlock(other, &save_params, 9, block, sizeof(block)));
    // A save the game could not load is not copied, and the other stays
    CHECK(!PcCard_CopySave(Kept(path, 3), other, &save_params) && Block(other) == 0x23);
}

// Deleting takes the copies as well, and never the open save
static void TestDelete(const char *other) {
    CHECK(PcCard_OpenBackup(path) && !PcCard_DeleteSave(path) && Exists(path));
    CHECK(Exists(Kept(other, 1)));
    CHECK(PcCard_DeleteSave(other) && !Exists(other));
    for (unsigned i = 1; i <= PC_CARD_BACKUPS; i++)
        CHECK(!Exists(Kept(other, i)));
#ifndef _WIN32
    CHECK(!OtherCanOpen(path));
#endif
    PcCard_CloseBackup();
    Forget(other);
}

static u32 Hash(const u8 *data, size_t size) {
    u32 hash = 2166136261u;
    for (size_t i = 0; i < size; i++)
        hash = (hash ^ data[i]) * 16777619u;
    return hash;
}
// A save and its settings are, byte for byte, the file the build before wrote, so each build reads the other's
static void TestBuildBefore(void) {
    char old[300];
    u8 settings[SETTINGS_SIZE], got[SETTINGS_SIZE];
    SDL_snprintf(old, sizeof(old), "%s.old", path);
    CHECK(Save(old, 0x42) && PcCard_OpenBackup(old));
    SDL_memset(settings, 0x11, sizeof(settings));
    CHECK(PcCard_WriteSettings(settings, sizeof(settings)));
    SDL_memset(settings, 0x22, sizeof(settings));
    CHECK(PcCard_WriteSettings(settings, sizeof(settings)));
    PcCard_CloseBackup();
    size_t size;
    u8 *data = SDL_LoadFile(old, &size);
    CHECK(data && size == IMAGE_SIZE + 2 * RECORD_SIZE);
    // The hash is of the file the build before this one made by these same calls
    CHECK(Hash(data, size) == 0x25f4e112u);
    SDL_free(data);
    CHECK(PcCard_OpenBackup(old) && PcCard_ReadSettings(got, sizeof(got)));
    CHECK(SDL_memcmp(got, settings, sizeof(got)) == 0);
    PcCard_CloseBackup();
    Forget(old);
}

// A test's run that names no saves of its own is known for one, so that it can be refused the player's
static void TestScriptedRuns(void) {
    const char *const play[] = { "HOME=/x", "POKEBW2_VSYNC=1", NULL };
    const char *const test[] = { "HOME=/x", "POKEBW2_TEST_WILD_BATTLE=1500", NULL };
    const char *const replay[] = { "POKEBW2_INPUT_REPLAY=/tmp/keys.txt", NULL };
    const char *const testWithFile[] = { "POKEBW2_TEST_TURBO=4", "POKEBW2_SAVE_FILE=/tmp/a.sav", NULL };
    const char *const testWithDirectory[] = { "POKEBW2_SAVE_DIR=/tmp/saves", "POKEBW2_TEST_SHOTS=/tmp/s:10", NULL };
    CHECK(!PcSave_ScriptedRun(NULL) && !PcSave_ScriptedRun(play));
    CHECK(PcSave_ScriptedRun(test) && PcSave_ScriptedRun(replay));
    CHECK(!PcSave_ScriptedRun(testWithFile) && !PcSave_ScriptedRun(testWithDirectory));
}

int main(void) {
    CHECK(SDL_Init(0));
    SDL_snprintf(path, sizeof(path), "backup-test-%llu.sav", (unsigned long long)SDL_GetPerformanceCounter());
#ifndef _WIN32
    CHECK(getrlimit(RLIMIT_FSIZE, &unlimited) == 0);
    TestShortFirstWrite();
    TestOneGame();
#endif
    TestNeverOverAnother();
    TestReadWrite();
    TestGameSave();
    TestUnusableFiles();
    TestKeptCopies();
    TestRestore();
    TestSetAside();
    const char *other = Beside(path, ".other");
    char second[300];
    SDL_strlcpy(second, other, sizeof(second));
    TestCopy(second);
    TestDelete(second);
#ifndef _WIN32
    TestFailedWrite();
    TestCutShort();
#endif
    TestBuildBefore();
    TestScriptedRuns();
    GFL_HeapDelete(HEAPID_SYSTEM);
    Forget(path);
    SDL_Quit();
    puts("Save device: callbacks, persistence, bounds, failed and cut-off writes, kept copies, the lock, the build "
         "before's file and the test-run guard passed");
    return EXIT_SUCCESS;
}
