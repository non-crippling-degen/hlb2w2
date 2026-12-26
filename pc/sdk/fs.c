#include "nitro/fs.h"
#include "../filesystem.h"
#include "fatal.h"
#include "../heap.h"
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

void FS_InitFile(FSFile *file) {
    SDL_zero(*file);
}
BOOL FS_OpenFile(FSFile *file, const char *path) {
    const Uint64 began = SDL_GetTicksNS();
    char *resolved = NULL;
    if (SDL_strncmp(path, "rom:/", 5) == 0)
        path += 5;
    if (resource_root && path[0] != '/' && !(path[0] && path[1] == ':')) {
        if (SDL_asprintf(&resolved, "%s/%s", resource_root, path) < 0)
            return FALSE;
    } else if (!(resolved = SDL_strdup(path)))
        return FALSE;
    file->hostStream = NULL;
    for (OpenStream *record = openStreams; record; record = record->next) {
        if (record->idle && SDL_strcmp(record->path, resolved) == 0 && SDL_SeekIO(record->stream, 0, SDL_IO_SEEK_SET) == 0) {
            record->idle = false;
            file->hostStream = record->stream;
            SDL_free(resolved);
            break;
        }
    }
    if (!file->hostStream) {
        file->hostStream = TrackStream(SDL_IOFromFile(resolved, "rb"), resolved);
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
s32 FS_ReadFile(FSFile *file, void *dest, s32 size) {
    if (size < 0 || !file->hostStream)
        return -1;
    const Uint64 began = SDL_GetTicksNS();
    size_t read = SDL_ReadIO(file->hostStream, dest, (size_t)size);
    PcFsCounters.reads++;
    PcFsCounters.bytes += read;
    PcFsCounters.nanoseconds += SDL_GetTicksNS() - began;
    // NitroFS returns the available bytes, including zero at EOF, without treating that as a read failure.
    file->error = FS_RESULT_SUCCESS;
    if (read != (size_t)size && SDL_GetIOStatus(file->hostStream) != SDL_IO_STATUS_EOF) {
        file->error = FS_RESULT_FAILURE;
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Short resource read: %zu/%d", read, size);
    }
    return (s32)read;
}
BOOL FS_SeekFile(FSFile *file, s32 offset, FSSeekFileMode whence) {
    SDL_IOWhence mode = whence == FS_SEEK_SET   ? SDL_IO_SEEK_SET
                        : whence == FS_SEEK_CUR ? SDL_IO_SEEK_CUR
                                                : SDL_IO_SEEK_END;
    return SDL_SeekIO(file->hostStream, offset, mode) >= 0;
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

typedef struct HeapAllocation {
    struct HeapAllocation *next;
    void *memory;
    HeapID heap;
    u32 size;
    bool aligned;
} HeapAllocation;
static HeapAllocation *heap_allocations;
static struct {
    BOOL active;
    HeapID parent;
    u64 capacity;
} heaps[HEAPID_TAIL_BIT];

// The game keeps the address of its field across closing it for another screen and opening it again, as many of its
// events do: the console's heap always gave the new field the old one's place. Here that place is kept for it.
static void *fieldMemory;
static bool fieldInUse;

// The game frees some of its events' blocks twice, a tick apart (what the Xtransceiver of a script was given, for one),
// which the console's heap refuses. So that the second time cannot meet another block in the same place, the last
// ones freed are given back only when as many more have been. Every other block is given back at once: the game also
// reads some it has freed, through the one that took their place (PokeListBattle_LoadResources). The Medal Box's are kept
// too: it frees a message as soon as it begins to print it, and goes on reading it to its end.
enum { HEAPID_MEDALBOX = 0x97 }; // src/ov145/medalbox.c
static HeapAllocation *freed[2][64];
static unsigned nextFreed[2];

// The game also frees what it has just asked to be uploaded at the next VBlank, which the console's heap leaves as it was
// (WbtStadiumGimmick_DrawPortrait); the host's clears it or gives it to another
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
    while (heap_allocations) {
        HeapAllocation *allocation = heap_allocations;
        heap_allocations = allocation->next;
        FreeAllocation(allocation);
    }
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
    heapId &= HEAPID_TAIL_BIT - 1;
    if (heaps[heapId].active)
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Heap %u already exists", heapId);
    heaps[heapId].active = TRUE;
    heaps[heapId].parent = parentHeapId & (HEAPID_TAIL_BIT - 1);
    // Preserve the game's cache-sizing budget while allowing wider native structures.
    heaps[heapId].capacity = (u64)size * sizeof(void *) / 4;
}
void GFL_HeapCreateRoot(void *memory, u32 size, HeapID heapId) {
    (void)memory; // The original static arena has DS-sized storage; native allocations have separate ownership.
    GFL_HeapCreateChild(heapId, heapId, size);
}
u32 GFL_HeapGetFreeSize(HeapID heapId) {
    heapId &= HEAPID_TAIL_BIT - 1;
    u64 used = 0;
    for (HeapAllocation *allocation = heap_allocations; allocation; allocation = allocation->next)
        if (allocation->heap == heapId)
            used += allocation->size;
    return used >= heaps[heapId].capacity ? 0 : (u32)(heaps[heapId].capacity - used);
}
u32 GFL_HeapGetHighestAllocatableSize(HeapID heapId) {
    // Host allocations do not share a fragmented DS arena.
    return GFL_HeapGetFreeSize(heapId);
}
void GFL_HeapDumpOnFailure(HeapID heapId) {
    SDL_Log("Native heap %u: %u bytes of cache budget free", heapId, GFL_HeapGetFreeSize(heapId));
}
BOOL GFL_HeapStatusValidate(HeapID heapId) {
    heapId &= HEAPID_TAIL_BIT - 1;
    if (!heaps[heapId].active)
        return FALSE;
    // Native blocks use the host allocator; validate the ownership records instead of DS arena headers.
    for (HeapAllocation *record = heap_allocations; record; record = record->next)
        if (record->heap == heapId && !record->memory)
            GFL_DebugAssertFailEx(__FILE__, __LINE__, "Invalid allocation record in heap %u", heapId);
    return TRUE;
}
void GFL_HeapResize(void *ptr, u32 size) {
    for (HeapAllocation *allocation = heap_allocations; allocation; allocation = allocation->next) {
        if (allocation->memory == ptr) {
            if (size > allocation->size)
                GFL_DebugAssertFailEx(__FILE__, __LINE__, "Native in-place heap growth is unavailable");
            // Shrinking preserves the address, as the game's allocator promises.
            allocation->size = size;
            return;
        }
    }
    GFL_DebugAssertFailEx(__FILE__, __LINE__, "Resizing an unowned allocation");
}
void GFL_HeapDelete(HeapID heapId) {
    heapId &= HEAPID_TAIL_BIT - 1;
    for (unsigned i = 0; i < HEAPID_TAIL_BIT; i++)
        if (i != heapId && heaps[i].active && heaps[i].parent == heapId)
            GFL_HeapDelete((HeapID)i);
    HeapAllocation **link = &heap_allocations;
    while (*link) {
        HeapAllocation *allocation = *link;
        if (allocation->heap == heapId) {
            *link = allocation->next;
            FreeAllocation(allocation);
        } else
            link = &allocation->next;
    }
    heaps[heapId].active = FALSE;
}
// Most of the game's sizes come from sizeof, which knows how wide the host's pointers are. The ones written as numbers
// are counted in the console's four-byte pointers, and what is put there can take up to twice as much, so every block has
// room for that. Not under AddressSanitizer, which is to find such numbers (pc/heap.h).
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
    *record = (HeapAllocation){ heap_allocations, allocation, heapId & (HEAPID_TAIL_BIT - 1), size, false };
    heap_allocations = record;
    return allocation;
}
void GFL_HeapFree(void *ptr) {
    for (HeapAllocation **link = &heap_allocations; *link; link = &(*link)->next) {
        if ((*link)->memory == ptr) {
            HeapAllocation *record = *link;
            *link = record->next;
            FreeAllocation(record);
            return;
        }
    }
    // Freed before, as the console's heap finds by the block's mark, and does nothing
    if (ptr)
        SDL_Log("The game freed a block that is not in use");
}
BOOL GFL_HeapFreeCore(void *ptr) {
    for (HeapAllocation *record = heap_allocations; record; record = record->next) {
        if (record->memory == ptr) {
            GFL_HeapFree(ptr);
            return TRUE;
        }
    }
    return FALSE;
}
static void *AllocateAligned(NNSFndAllocator *allocator, u32 size) {
    void *memory = SDL_aligned_alloc(allocator->heapParam1, HostSize(size));
    HeapAllocation *record = SDL_malloc(sizeof(*record));
    if (!memory || !record) {
        SDL_aligned_free(memory);
        SDL_free(record);
        return NULL;
    }
    *record = (HeapAllocation){ heap_allocations, memory, allocator->heapParam2 & (HEAPID_TAIL_BIT - 1), size, true };
    heap_allocations = record;
    return memory;
}
static void FreeAligned(NNSFndAllocator *allocator, void *memory) {
    (void)allocator;
    GFL_HeapFree(memory);
}
void GFL_HeapCreateAllocator(NNSFndAllocator *allocator, HeapID heapId, int alignment) {
    static const NNSFndAllocatorFunc callbacks = { AllocateAligned, FreeAligned };
    unsigned magnitude = alignment < 0 ? (unsigned)-(s64)alignment : (unsigned)alignment;
    if (magnitude < sizeof(void *))
        magnitude = sizeof(void *);
    if (magnitude & (magnitude - 1))
        GFL_DebugAssertFailEx(__FILE__, __LINE__, "Invalid allocator alignment");
    *allocator = (NNSFndAllocator){ .pFunc = &callbacks, .heapParam1 = magnitude, .heapParam2 = heapId };
}
// A host command buffer has ordinary coherent memory; it does not need the ARM's dedicated DTCM region.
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
