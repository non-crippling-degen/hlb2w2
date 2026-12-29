#include "../gx_backend.h"
#include "nitro/gx.h"
#include "nitro/hw.h"
#include "nitro/os.h"
#include "nitro/std.h"
#include "nnsys/fnd.h"
#include "system/aeabi.h"
#include "twl/mi.h"
#include <SDL3/SDL.h>
#include <stdbool.h>
#include <stdlib.h>

u16 PcMiExMemControl;

// A game screen may copy to or from palette memory by its address on the console: where the host keeps that palette
static void *HostPalette(const void *address) {
    if ((uptr)address < HW_BG_PLTT || (uptr)address >= HW_DB_OBJ_PLTT + 0x200)
        return (void *)address;
    PcGx2DMemory *memory = &PcGx2D[(uptr)address >= HW_DB_BG_PLTT];
    return ((uptr)address & 0x200 ? memory->object_palette : memory->background_palette) + ((uptr)address & 0x1ff);
}

// The geometry engine's command ports: what is stored there is a command, not memory
static bool IsGxPort(const volatile void *address) {
    return (uptr)address >= 0x04000400 && (uptr)address < 0x04000600;
}

// The game copies and clears nothing to and from nowhere, which the host's memcpy may not be given
static void Copy(const void *src, void *dest, u32 size) {
    if (size)
        SDL_memcpy(HostPalette(dest), HostPalette(src), size);
}

static void Fill32(void *dest, u32 value, u32 size) {
    SDL_memset4(HostPalette(dest), value, size / sizeof(u32));
}

// A transfer is over as soon as it is asked for, so whoever waits for it is told at once
static void Finished(MIDmaCallback callback, void *arg) {
    if (callback)
        callback(arg);
}

void MI_CpuCopy8(const void *src, void *dest, u32 size) {
    Copy(src, dest, size);
}

void MI_CpuCopy(const void *src, void *dest, u32 size) {
    Copy(src, dest, size);
}

void MIi_CpuCopy16(const void *src, void *dest, u32 size) {
    Copy(src, dest, size);
}

void MIi_CpuSend32(const void *src, volatile void *dest, u32 size) {
    const u32 *words = src;
    const bool port = IsGxPort(dest);
    for (u32 i = 0; i < size / sizeof(u32); i++) {
        if (port)
            PcGx_Write((uptr)dest, words[i]);
        else
            *(volatile u32 *)dest = words[i];
    }
}

void MIi_CpuCopy32(const void *src, void *dest, u32 size) {
    if (size && IsGxPort(dest))
        MIi_CpuSend32(src, dest, size);
    else
        Copy(src, dest, size);
}

void MIi_CpuCopyFast(const void *src, void *dest, u32 size) {
    MIi_CpuCopy32(src, dest, size);
}

void MI_Copy32B(const void *src, void *dest) {
    SDL_memcpy(dest, src, 32);
}

void MI_Copy36B(const void *src, void *dest) {
    MIi_CpuCopy32(src, dest, 36);
}

void MI_Copy48B(const void *src, void *dest) {
    MIi_CpuCopy32(src, dest, 48);
}

void MI_Copy64B(const void *src, void *dest) {
    MIi_CpuCopy32(src, dest, 64);
}

void MI_CpuFill8(void *dest, u8 value, u32 size) {
    if (size)
        SDL_memset(dest, value, size);
}

// The words of the value, and as much of it as is left over at the end
void MI_CpuFill(void *dest, u32 value, u32 size) {
    if (!size)
        return;
    SDL_memset4(dest, value, size / sizeof(value));
    SDL_memcpy((u8 *)dest + size - size % sizeof(value), &value, size % sizeof(value));
}

void MI_Zero36B(void *dest) {
    SDL_memset(dest, 0, 36);
}

void MIi_CpuClear16(u16 value, void *dest, u32 size) {
    u16 *halves = HostPalette(dest);
    for (u32 i = 0; i < size / sizeof(u16); i++)
        halves[i] = value;
}

void MIi_CpuClear32(u32 value, void *dest, u32 size) {
    Fill32(dest, value, size);
}

void MIi_CpuClearFast(u32 value, void *dest, u32 size) {
    // A game screen clears all the video memory through its banks: the port keeps what is on them by use
    if (dest == PcGxLcdc && size == sizeof(PcGxLcdc) && value == 0)
        PcGx_ClearVRAM();
    else
        Fill32(dest, value, size);
}

void MIi_DmaFill32(u32 dmaNo, void *dest, u32 data, u32 size, BOOL dmaEnable) {
    (void)dmaNo;
    (void)dmaEnable;
    Fill32(dest, data, size);
}

void MIi_DmaFill32Async(u32 dmaNo, void *dest, u32 data, u32 size, MIDmaCallback callback, void *arg, BOOL dmaEnable) {
    MIi_DmaFill32(dmaNo, dest, data, size, dmaEnable);
    Finished(callback, arg);
}

void MI_NDmaFill(u32 ndmaNo, void *dest, u32 data, u32 size) {
    (void)ndmaNo;
    Fill32(dest, data, size);
}

void MI_NDmaFillAsync(u32 ndmaNo, void *dest, u32 data, u32 size, MINDmaCallback callback, void *arg) {
    MI_NDmaFill(ndmaNo, dest, data, size);
    Finished(callback, arg);
}

void GX_SendFifo48B(const void *src, volatile void *dest) {
    MIi_CpuSend32(src, dest, 48);
}

void GX_SendFifo64B(const void *src, volatile void *dest) {
    MIi_CpuSend32(src, dest, 64);
}

static void SendCommands(const void *src, u32 length, MIDmaCallback callback, void *arg) {
    MIi_CpuSend32(src, (volatile void *)0x04000400, length);
    Finished(callback, arg);
}

void MI_SendGXCommandAsync(u32 dmaNo, const void *src, u32 length, MIDmaCallback callback, void *arg) {
    (void)dmaNo;
    SendCommands(src, length, callback, arg);
}

void MI_SendGXCommandAsyncFast(u32 dmaNo, const void *src, u32 length, MIDmaCallback callback, void *arg) {
    (void)dmaNo;
    SendCommands(src, length, callback, arg);
}

void MI_SendNDmaGXCommandAsync(u32 dmaNo, const void *src, u32 length, MINDmaCallback callback, void *arg) {
    (void)dmaNo;
    SendCommands(src, length, callback, arg);
}

void MI_SendNDmaGXCommandAsyncFast(u32 dmaNo, const void *src, u32 length, MINDmaCallback callback, void *arg) {
    (void)dmaNo;
    SendCommands(src, length, callback, arg);
}

// A run of bytes that are already out, to be written again
typedef struct {
    u32 length, distance;
} LzRun;

// A run is two bytes, its length in the first nibble and its distance in the other three. Type 0x11 has longer runs:
// a first nibble of 0 or 1 says that the length takes one or two more nibbles' bytes.
static LzRun ReadRun(const u8 **input, bool extended) {
    const u8 *in = *input;
    u32 byte = *in++;
    const u32 kind = byte >> 4;
    u32 length = kind + (extended ? 1 : 3);
    if (extended && kind < 2) {
        u32 high = byte & 15;
        if (kind == 1)
            high = high << 8 | *in++;
        byte = *in++;
        length = (high << 4 | byte >> 4) + (kind == 1 ? 0x111 : 0x11);
    }
    const u32 distance = ((byte & 15) << 8 | *in++) + 1;
    *input = in;
    return (LzRun){ length, distance };
}

// The console's LZ77: a word of the type and the unpacked size, then tokens in eights, each eight led by a byte that
// says from its high bit down which are runs and which single bytes. Data that reaches outside the output stops the
// game.
void MI_UncompressLZ8(const void *src, void *dest) {
    const u8 *in = src;
    u8 *out = dest;
    const bool extended = (in[0] & 15) != 0;
    const u32 size = in[1] | (u32)in[2] << 8 | (u32)in[3] << 16;
    in += 4;
    u32 flags = 0, tokens = 0;
    for (u32 written = 0; written < size; flags <<= 1, tokens--) {
        if (!tokens) {
            flags = *in++;
            tokens = 8;
        }
        if (!(flags & 0x80)) {
            out[written++] = *in++;
            continue;
        }
        const LzRun run = ReadRun(&in, extended);
        if (run.distance > written || run.length > size - written)
            abort();
        // Byte by byte: a run may repeat what it has itself just written
        for (const u32 end = written + run.length; written < end; written++)
            out[written] = out[written - run.distance];
    }
}

// The game's callbacks all run on the main thread: the interrupt mask only has to nest as the console's does
static OSIntrMode interrupt_mode;

OSIntrMode OS_RestoreInterrupts(OSIntrMode mask) {
    const OSIntrMode previous = interrupt_mode;
    interrupt_mode = mask;
    return previous;
}

OSIntrMode OS_DisableInterrupts(void) {
    return OS_RestoreInterrupts(interrupt_mode | 0x80);
}

OSIntrMode OS_EnableInterrupts(void) {
    return OS_RestoreInterrupts(interrupt_mode & ~0x80u);
}

// The host's memory is coherent and uploads are copies of it: there is no data cache to clean
void DC_FlushAll(void) {
}

void DC_FlushRange(const void *start, u32 size) {
    (void)start;
    (void)size;
}

void DC_InvalidateRange(void *start, u32 size) {
    (void)start;
    (void)size;
}

// The quotient in the low word and the remainder in the high one; dividing by nothing gives the dividend back
u64 _u32_div_f(u32 dividend, u32 divisor) {
    return divisor ? (u64)(dividend % divisor) << 32 | dividend / divisor : dividend;
}

int STD_GetStringLength(const char *str) {
    return (int)SDL_strlen(str);
}

BOOL OS_IsRunOnTwl(void) {
    return FALSE;
}

// A retail DS: a native build has none of a development console's overlays
u32 OS_GetConsoleType(void) {
    return 0x80000001;
}

void *NNS_FndAllocFromAllocator(NNSFndAllocator *allocator, u32 size) {
    return allocator->pFunc->pfAlloc(allocator, size);
}

void NNS_FndFreeToAllocator(NNSFndAllocator *allocator, void *memBlock) {
    allocator->pFunc->pfFree(allocator, memBlock);
}
