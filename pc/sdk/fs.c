#include "nitro/fs.h"
#include "../filesystem.h"
#include "../heap.h"
#include "fatal.h"
#include "gfl/heap.h"
#include "gfl/heapsys.h"
#include "gfl/std.h"
#include "nitro/host_g2d.h"
#include "nnsys/fnd.h"
#include <SDL3/SDL.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

static const char *resource_root;
// The game opens an archive anew for each thing it reads from it, hundreds of times as a game is loaded, and where a
// virus scanner looks on, opening is what costs. A file it closes stays open here and is given out again by its name,
// up to IDLE_STREAMS of them, the last used. The game's files are only read, so what was opened never goes stale.
enum { IDLE_STREAMS = 48 };
typedef struct OpenStream {
    struct OpenStream *next;
    SDL_IOStream *stream;
    char *path; // NULL for memory
    bool idle;
} OpenStream;
static OpenStream *openStreams;
PcFsStats PcFsCounters;

static SDL_IOStream *TrackStream(SDL_IOStream *stream, char *path) {
    if (!stream) {
        SDL_free(path);
        return NULL;
    }
    OpenStream *record = SDL_malloc(sizeof(*record));
    if (!record) {
        SDL_CloseIO(stream);
        SDL_free(path);
        return NULL;
    }
    *record = (OpenStream){ openStreams, stream, path, false };
    openStreams = record;
    return stream;
}

static bool CloseStream(OpenStream **link) {
    OpenStream *record = *link;
    *link = record->next;
    bool result = SDL_CloseIO(record->stream);
    SDL_free(record->path);
    SDL_free(record);
    return result;
}

void PcFs_Shutdown(void) {
    while (openStreams)
        CloseStream(&openStreams);
    resource_root = NULL;
}

void PcFs_SetRoot(const char *root) {
    resource_root = root;
}

// The game's paths count from the cartridge's root; a full path of the host's is taken as it is
static char *HostPath(const char *path) {
    const bool full = path[0] == '/' || (path[0] && path[1] == ':');
    if (!resource_root || full)
        return SDL_strdup(path);
    char *joined = NULL;
    return SDL_asprintf(&joined, "%s/%s", resource_root, path) < 0 ? NULL : joined;
}

// An idle stream of the file, back at its start
static SDL_IOStream *ReuseStream(const char *path) {
    for (OpenStream *record = openStreams; record; record = record->next)
        if (record->idle && SDL_strcmp(record->path, path) == 0 &&
            SDL_SeekIO(record->stream, 0, SDL_IO_SEEK_SET) == 0) {
            record->idle = false;
            return record->stream;
        }
    return NULL;
}

void FS_InitFile(FSFile *file) {
    SDL_zerop(file);
}

BOOL FS_OpenFile(FSFile *file, const char *path) {
    const Uint64 began = SDL_GetTicksNS();
    if (SDL_strncmp(path, "rom:/", 5) == 0)
        path += 5;
    char *host = HostPath(path);
    if (!host)
        return FALSE;
    file->hostStream = ReuseStream(host);
    if (file->hostStream) {
        SDL_free(host);
    } else {
        file->hostStream = TrackStream(SDL_IOFromFile(host, "rb"), host);
        PcFsCounters.opens++;
    }
    PcFsCounters.nanoseconds += SDL_GetTicksNS() - began;
    file->error = file->hostStream ? FS_RESULT_SUCCESS : FS_RESULT_FAILURE;
    if (!file->hostStream)
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Opening %s: %s", path, SDL_GetError());
    return file->hostStream != NULL;
}

BOOL FS_CloseFile(FSFile *file) {
    bool result = true;
    OpenStream **link = &openStreams;
    while (*link && (*link)->stream != file->hostStream)
        link = &(*link)->next;
    if (*link && !(*link)->path) {
        result = CloseStream(link);
    } else if (*link) {
        // The last closed stands first; the idle file that is one too many is the last of them
        OpenStream *record = *link;
        *link = record->next;
        record->next = openStreams;
        record->idle = true;
        openStreams = record;
        unsigned idle = 0;
        for (link = &openStreams; *link; link = &(*link)->next)
            if ((*link)->idle && ++idle > IDLE_STREAMS) {
                result = CloseStream(link);
                break;
            }
    }
    file->hostStream = NULL;
    return result;
}

BOOL FS_CreateFileFromMemory(FSFile *file, void *data, u32 size) {
    file->hostStream = TrackStream(SDL_IOFromConstMem(data, size), NULL);
    return file->hostStream != NULL;
}

// A read past the end gives what is there, down to nothing, and is no failure: NitroFS does the same
s32 FS_ReadFile(FSFile *file, void *dest, s32 size) {
    SDL_IOStream *stream = file->hostStream;
    if (!stream || size < 0)
        return -1;
    const Uint64 began = SDL_GetTicksNS();
    const size_t got = SDL_ReadIO(stream, dest, (size_t)size);
    PcFsCounters.reads++;
    PcFsCounters.bytes += got;
    PcFsCounters.nanoseconds += SDL_GetTicksNS() - began;
    const bool failed = got < (size_t)size && SDL_GetIOStatus(stream) != SDL_IO_STATUS_EOF;
    file->error = failed ? FS_RESULT_FAILURE : FS_RESULT_SUCCESS;
    if (failed)
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Short resource read: %zu/%d", got, size);
    return (s32)got;
}

BOOL FS_SeekFile(FSFile *file, s32 offset, FSSeekFileMode whence) {
    static const SDL_IOWhence origins[] = {
        [FS_SEEK_SET] = SDL_IO_SEEK_SET,
        [FS_SEEK_CUR] = SDL_IO_SEEK_CUR,
        [FS_SEEK_END] = SDL_IO_SEEK_END,
    };
    return SDL_SeekIO(file->hostStream, offset, origins[whence]) >= 0;
}

u32 FS_GetFilePosition(FSFile *file) {
    return (u32)SDL_TellIO(file->hostStream);
}

u32 FS_GetFileLength(FSFile *file) {
    return (u32)SDL_GetIOSize(file->hostStream);
}

u32 FS_GetLength(FSFile *file) {
    return FS_GetFileLength(file);
}

// Every block the game holds has a record, found by the block's address: the game frees one all the time, and asks how
// much of a heap is free, so neither is to walk all that it holds
typedef struct HeapAllocation {
    struct HeapAllocation *next;
    void *memory;
    HeapID heap;
    u32 size;
    bool aligned;
} HeapAllocation;
enum { BLOCK_BUCKETS = 1024 };
static HeapAllocation *blocks[BLOCK_BUCKETS];
static struct {
    bool active;
    HeapID parent;
    u64 capacity, used;
} heaps[HEAPID_TAIL_BIT];

static HeapID HeapIndex(HeapID heapId) {
    return heapId & (HEAPID_TAIL_BIT - 1);
}

// The link to the record of the block at an address, or to NULL if the game holds none there
static HeapAllocation **FindBlock(const void *memory) {
    HeapAllocation **link = &blocks[(uintptr_t)memory / 16 % BLOCK_BUCKETS];
    while (*link && (*link)->memory != memory)
        link = &(*link)->next;
    return link;
}

static void Hold(HeapAllocation *record, void *memory, HeapID heapId, u32 size, bool aligned) {
    HeapAllocation **bucket = &blocks[(uintptr_t)memory / 16 % BLOCK_BUCKETS];
    *record = (HeapAllocation){ *bucket, memory, HeapIndex(heapId), size, aligned };
    *bucket = record;
    heaps[record->heap].used += size;
}

static HeapAllocation *TakeOut(HeapAllocation **link) {
    HeapAllocation *record = *link;
    *link = record->next;
    heaps[record->heap].used -= record->size;
    return record;
}

// The game keeps the address of its field across closing it for another screen and opening it again, as many of its
// events do: the console's heap always gave the new field the old one's place. Here that place is kept for it.
static void *fieldMemory;
static bool fieldInUse;

// The game frees some of its events' blocks twice, a tick apart (what the Xtransceiver of a script was given, for one),
// which the console's heap refuses. So that the second time cannot meet another block in the same place, the last
// ones freed are given back only when as many more have been. Every other block is given back at once: the game also
// reads some it has freed, through the one that took their place (PokeListBattle_LoadResources). The Medal Box's are
// kept too: it frees a message as soon as it begins to print it, and goes on reading it to its end.
enum { HEAPID_MEDALBOX = 0x97 }; // src/ov145/medalbox.c
static HeapAllocation *freed[2][64];
static unsigned nextFreed[2];

// The game also frees what it has just asked to be uploaded at the next VBlank, which the console's heap leaves as it
// was (WbtStadiumGimmick_DrawPortrait); the host's clears it or gives it to another
static NNSGfdVramTransferTask *uploads;
static unsigned uploadCount;
static HeapAllocation *uploading;

static void GiveBack(HeapAllocation *allocation) {
    if (!allocation)
        return;
    if (allocation->memory == fieldMemory)
        fieldInUse = false;
    else if (allocation->aligned)
        SDL_aligned_free(allocation->memory);
    else
        SDL_free(allocation->memory);
    SDL_free(allocation);
}

static bool IsUploading(const HeapAllocation *allocation) {
    const uintptr_t start = (uintptr_t)allocation->memory;
    for (unsigned i = 0; i < uploadCount; i++)
        if ((uintptr_t)uploads[i].pSrc >= start && (uintptr_t)uploads[i].pSrc - start < allocation->size)
            return true;
    return false;
}

void PcHeap_SetUploads(NNSGfdVramTransferTask *tasks, unsigned count) {
    uploads = tasks;
    uploadCount = count;
}

void PcHeap_Uploaded(void) {
    SDL_memset(uploads, 0, uploadCount * sizeof(*uploads));
    while (uploading) {
        HeapAllocation *allocation = uploading;
        uploading = allocation->next;
        GiveBack(allocation);
    }
}

static void FreeAllocation(HeapAllocation *allocation) {
    PcG2d_Release(allocation->memory);
    if (allocation->memory != fieldMemory && IsUploading(allocation)) {
        allocation->next = uploading;
        uploading = allocation;
        return;
    }
    const unsigned kept = allocation->heap == HEAPID_MEDALBOX;
    if ((allocation->heap != HEAPID_GAMEEVENT && !kept) || allocation->memory == fieldMemory) {
        GiveBack(allocation);
        return;
    }
    GiveBack(freed[kept][nextFreed[kept]]);
    freed[kept][nextFreed[kept]] = allocation;
    nextFreed[kept] = (nextFreed[kept] + 1) % SDL_arraysize(freed[kept]);
}

void PcHeap_Shutdown(void) {
    for (unsigned i = 0; i < BLOCK_BUCKETS; i++)
        while (blocks[i])
            FreeAllocation(TakeOut(&blocks[i]));
    PcHeap_Uploaded();
    for (unsigned i = 0; i < SDL_arraysize(freed[0]); i++) {
        GiveBack(freed[0][i]);
        GiveBack(freed[1][i]);
        freed[0][i] = freed[1][i] = NULL;
    }
    SDL_free(fieldMemory);
    fieldMemory = NULL;
    SDL_zero(heaps);
}

void GFL_HeapCreateChild(HeapID parentHeapId, HeapID heapId, u32 size) {
    heapId = HeapIndex(heapId);
    if (heaps[heapId].active)
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Heap %u already exists", heapId);
    heaps[heapId].active = true;
    heaps[heapId].parent = HeapIndex(parentHeapId);
    // The game sizes its caches by what is free, and its structures are wider here
    heaps[heapId].capacity = (u64)size * sizeof(void *) / 4;
}

// The console's arena at `memory` is of its own size: every block here comes from the host
void GFL_HeapCreateRoot(void *memory, u32 size, HeapID heapId) {
    (void)memory;
    GFL_HeapCreateChild(heapId, heapId, size);
}

u32 GFL_HeapGetFreeSize(HeapID heapId) {
    heapId = HeapIndex(heapId);
    const u64 capacity = heaps[heapId].capacity, used = heaps[heapId].used;
    return used < capacity ? (u32)(capacity - used) : 0;
}

// Host blocks do not split a heap into pieces
u32 GFL_HeapGetHighestAllocatableSize(HeapID heapId) {
    return GFL_HeapGetFreeSize(heapId);
}

void GFL_HeapDumpOnFailure(HeapID heapId) {
    SDL_Log("Native heap %u: %u bytes of cache budget free", heapId, GFL_HeapGetFreeSize(heapId));
}

// There are no headers in the blocks for the game to spoil
BOOL GFL_HeapStatusValidate(HeapID heapId) {
    return heaps[HeapIndex(heapId)].active;
}

// A block only shrinks where it is, as the game's allocator promises to keep its address
void GFL_HeapResize(void *ptr, u32 size) {
    HeapAllocation *record = *FindBlock(ptr);
    if (!record)
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Resizing an unowned allocation");
    if (size > record->size)
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Native in-place heap growth is unavailable");
    heaps[record->heap].used -= record->size - size;
    record->size = size;
}

void GFL_HeapDelete(HeapID heapId) {
    heapId = HeapIndex(heapId);
    for (unsigned i = 0; i < HEAPID_TAIL_BIT; i++)
        if (i != heapId && heaps[i].active && heaps[i].parent == heapId)
            GFL_HeapDelete((HeapID)i);
    for (unsigned i = 0; i < BLOCK_BUCKETS; i++) {
        HeapAllocation **link = &blocks[i];
        while (*link) {
            if ((*link)->heap == heapId)
                FreeAllocation(TakeOut(link));
            else
                link = &(*link)->next;
        }
    }
    heaps[heapId].active = false;
}

// Most of the game's sizes come from sizeof, which knows how wide the host's pointers are. The ones written as numbers
// are counted in the console's four-byte pointers, and what is put there can take up to twice as much, so every block
// has room for that. Not under AddressSanitizer, which is to find such numbers (pc/heap.h).
static size_t HostSize(u32 size) {
    return PC_HEAP_EXACT ? size : (size_t)size * sizeof(void *) / 4;
}

void *GFL_HeapAllocate(HeapID heapId, u32 size, BOOL clear, const char *file, u16 line) {
    // The one allocation of a Field (src/ov036/fieldmap.c)
    const bool field = line == 0x22b && !fieldInUse && SDL_strcmp(file, "fieldmap.c") == 0;
    void *allocation;
    if (field && fieldMemory) {
        allocation = fieldMemory;
        SDL_memset(allocation, 0, HostSize(size));
    } else
        allocation = clear ? SDL_calloc(1, HostSize(size)) : SDL_malloc(HostSize(size));
    if (field) {
        fieldMemory = allocation;
        fieldInUse = true;
    }
    HeapAllocation *record = SDL_malloc(sizeof(*record));
    if (!allocation || !record)
        GFL_DebugAssertFailEx(file, line, "Unable to allocate %u bytes", size);
    Hold(record, allocation, heapId, size, false);
    return allocation;
}

BOOL GFL_HeapFreeCore(void *ptr) {
    HeapAllocation **link = FindBlock(ptr);
    if (!*link)
        return FALSE;
    FreeAllocation(TakeOut(link));
    return TRUE;
}

void GFL_HeapFree(void *ptr) {
    // Freed before, as the console's heap finds by the block's mark, and does nothing
    if (!GFL_HeapFreeCore(ptr) && ptr)
        SDL_Log("The game freed a block that is not in use");
}

static void *AllocateAligned(NNSFndAllocator *allocator, u32 size) {
    void *memory = SDL_aligned_alloc(allocator->heapParam1, HostSize(size));
    HeapAllocation *record = SDL_malloc(sizeof(*record));
    if (!memory || !record) {
        SDL_aligned_free(memory);
        SDL_free(record);
        return NULL;
    }
    Hold(record, memory, (HeapID)allocator->heapParam2, size, true);
    return memory;
}

static void FreeAligned(NNSFndAllocator *allocator, void *memory) {
    (void)allocator;
    GFL_HeapFree(memory);
}

void GFL_HeapCreateAllocator(NNSFndAllocator *allocator, HeapID heapId, int alignment) {
    static const NNSFndAllocatorFunc callbacks = { AllocateAligned, FreeAligned };
    // The sign says which end of the heap, which means nothing here
    const u32 asked = alignment < 0 ? 0u - (u32)alignment : (u32)alignment;
    const u32 bytes = SDL_max(asked, (u32)sizeof(void *));
    if (bytes & (bytes - 1))
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Invalid allocator alignment");
    *allocator = (NNSFndAllocator){ .pFunc = &callbacks, .heapParam1 = bytes, .heapParam2 = heapId };
}

// The console keeps command buffers in its fast memory; the host has one kind
void *GFL_HeapDTCMAllocate(u32 size) {
    return GFL_HeapAllocate(HEAPID_SYSTEM, size, FALSE, __FILE__, __LINE__);
}

void _freeBlkFromDTCM(void *ptr) {
    GFL_HeapFree(ptr);
}

void (*PcFatal)(const char *text);
void (*PcTell)(const char *title, const char *text);

void GFL_DebugAssertFail(const char *file, u32 line, const char *expression) {
    GFL_DebugAssertFailEx(file, line, "%s", expression);
}
void GFL_DebugAssertFailEx(const char *file, u32 line, const char *format, ...) {
    char text[1024];
    va_list args;
    int length = SDL_snprintf(text, sizeof(text), "BW2 assertion %s:%u: ", file, line);
    va_start(args, format);
    SDL_vsnprintf(text + length, sizeof(text) - (size_t)length, format, args);
    va_end(args);
    fprintf(stderr, "%s\n", text);
    if (PcFatal)
        PcFatal(text);
    abort();
}
