#ifndef POKEBW2_PC_HEAP_H
#define POKEBW2_PC_HEAP_H
#include "nnsys/gfd.h"

// Release all native game allocations, including independent root heaps, after host services stop.
void PcHeap_Shutdown(void);

// The queue of what the game uploads at the next VBlank. A block that a task there reads is kept when the game frees it
// until PcHeap_Uploaded, after the upload, which also empties the tasks.
void PcHeap_SetUploads(NNSGfdVramTransferTask *tasks, unsigned count);
void PcHeap_Uploaded(void);

// Whether a block of the game's has the size it asked for and no more: only under AddressSanitizer (pc/sdk/fs.c, HostSize)
#define PC_HEAP_EXACT 0
#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#undef PC_HEAP_EXACT
#define PC_HEAP_EXACT 1
#endif
#elif defined(__SANITIZE_ADDRESS__)
#undef PC_HEAP_EXACT
#define PC_HEAP_EXACT 1
#endif
#endif
