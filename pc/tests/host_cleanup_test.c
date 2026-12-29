#include "../filesystem.h"
#include "../heap.h"
#include "check.h"
#include "gfl/heap.h"
#include "gfl/heapsys.h"
#include "nitro/fs.h"
#include "nnsys/fnd.h"
#include <SDL3/SDL.h>
#include <stdint.h>
#ifndef _WIN32
#include <errno.h>
#include <fcntl.h>
#endif

// What is free of a heap follows what the game holds of it, and a second freeing changes nothing
static void CheckHeapBooks(void) {
    const u32 whole = GFL_HeapGetFreeSize(HEAPID_USER);
    void *held[2000];
    for (unsigned i = 0; i < SDL_arraysize(held); i++)
        held[i] = GFL_HeapAllocate(HEAPID_USER, 1, FALSE, __FILE__, __LINE__);
    CHECK(GFL_HeapGetFreeSize(HEAPID_USER) == whole - SDL_arraysize(held));
    GFL_HeapResize(held[0], 0);
    CHECK(GFL_HeapGetFreeSize(HEAPID_USER) == whole - SDL_arraysize(held) + 1);
    for (unsigned i = 0; i < SDL_arraysize(held); i++)
        CHECK(GFL_HeapFreeCore(held[i]));
    CHECK(!GFL_HeapFreeCore(held[0]));
    GFL_HeapFree(held[0]);
    CHECK(GFL_HeapGetFreeSize(HEAPID_USER) == whole);
}

static void CheckMemoryFile(char *memory) {
    FSFile file;
    FS_InitFile(&file);
    CHECK(FS_CreateFileFromMemory(&file, memory, 128));
    memory[127] = 0x5a;
    char end[4] = { 0, 0x7f, 0x7f, 0x7f };
    CHECK(FS_SeekFile(&file, -1, FS_SEEK_END) && FS_GetFilePosition(&file) == 127);
    CHECK(FS_ReadFile(&file, end, sizeof(end)) == 1 && end[0] == 0x5a);
    CHECK(end[1] == 0x7f && file.error == FS_RESULT_SUCCESS);
    CHECK(FS_ReadFile(&file, end, sizeof(end)) == 0 && file.error == FS_RESULT_SUCCESS);
}

static void CheckClosedTwice(const char *path) {
    FSFile file;
    FS_InitFile(&file);
    CHECK(FS_OpenFile(&file, path));
    CHECK(FS_CloseFile(&file));
    CHECK(FS_CloseFile(&file));
}

static void CheckAlignedAllocator(void) {
    NNSFndAllocator allocator;
    GFL_HeapCreateAllocator(&allocator, HEAPID_USER, 32);
    void *aligned = NNS_FndAllocFromAllocator(&allocator, 96);
    CHECK(aligned && (uintptr_t)aligned % 32 == 0);
    NNS_FndFreeToAllocator(&allocator, aligned);
    CHECK(NNS_FndAllocFromAllocator(&allocator, 160));
}

// Streams and blocks of root and child heaps are left live, as a game that is interrupted leaves them
static void CheckCycle(const char *path) {
    GFL_HeapCreateRoot(NULL, 4096, HEAPID_SYSTEM);
    GFL_HeapCreateChild(HEAPID_SYSTEM, HEAPID_USER, 4096);
    GFL_HeapCreateRoot(NULL, 2048, HEAPID_FIELD_CLACT);
    CheckHeapBooks();
    FSFile *file = GFL_HeapAllocate(HEAPID_USER, sizeof(*file), TRUE, __FILE__, __LINE__);
    CHECK(FS_OpenFile(file, path));
#ifndef _WIN32
    const int fd =
        (int)SDL_GetNumberProperty(SDL_GetIOProperties(file->hostStream), SDL_PROP_IOSTREAM_FILE_DESCRIPTOR_NUMBER, -1);
    CHECK(fd >= 0);
#endif
    char *memory = GFL_HeapAllocate(HEAPID_FIELD_CLACT, 128, TRUE, __FILE__, __LINE__);
    // A size the game has as a number is the console's: what it is for can take twice as much here
    for (unsigned i = 0; i < (PC_HEAP_EXACT ? 128 : 256); i++)
        CHECK(memory[i] == 0);
    CheckMemoryFile(memory);
    CheckClosedTwice(path);
    CheckAlignedAllocator();
    PcFs_Shutdown();
#ifndef _WIN32
    errno = 0;
    CHECK(fcntl(fd, F_GETFD) == -1 && errno == EBADF);
#endif
    PcHeap_Shutdown();
    PcFs_Shutdown();
    PcHeap_Shutdown();
}

int main(int argc, char **argv) {
    CHECK(argc == 2);
    for (unsigned cycle = 0; cycle < 3; cycle++)
        CheckCycle(argv[1]);
    puts("Host cleanup closes live files and releases independent, child and aligned allocations");
    return 0;
}
