// What the decompiled code takes for granted and a 64-bit host could break
#include "check.h"
#include "field/field_effect.h"
#include "nitro/mi.h"
#include "nnsys/g3d.h"
#include "nnsys/snd.h"
#include "pml/poke_party.h"
#include "system/vm.h"
#include <stdint.h>
#include <string.h>

// C99 has no static assertion: an array of no size stops the build in its place
#define HOLDS(name, condition) typedef char name[(condition) ? 1 : -1]

HOLDS(PointerWidth, sizeof(void *) == 8);
HOLDS(AddressWidth, sizeof(uintptr_t) == sizeof(void *));
HOLDS(WordWidth, sizeof(uint32_t) == 4);
HOLDS(DoubleWordWidth, sizeof(uint64_t) == 8);
HOLDS(BoxPokemonSize, sizeof(BoxPkm) == 136);
HOLDS(PartyPokemonSize, sizeof(PartyPkm) == 220);
HOLDS(NameBlockSize, sizeof(PkmBlockC) == 32);
HOLDS(RibbonOffset, offsetof(PkmBlockC, ribbons) == 24);
HOLDS(ResourceHeaderSize, sizeof(NNSG3dResFileHeader) == 16);
HOLDS(ModelInfoSize, sizeof(NNSG3dResMdlInfo) == 44);
HOLDS(TextureDictionaryOffset, offsetof(NNSG3dResTex, dict) == 60);
HOLDS(ModelNodeOffset, offsetof(NNSG3dResMdl, nodeInfo) == 64);
HOLDS(FieldEffectWorkAlignment, offsetof(FieldEffectTask, work) % sizeof(void *) == 0);

// A Pokemon's data is only four-byte aligned in a save
typedef struct {
    u32 prefix;
    PkmBlockC block;
} PokemonBlockAlignment;
HOLDS(FourByteAlignment, offsetof(PokemonBlockAlignment, block) == 4);

static void CheckMemoryPriority(void) {
    MI_SetMainMemoryPriority(MI_PROCESSOR_ARM9);
    CHECK((PcMiExMemControl & REG_MI_EXMEMCNT_EP_MASK) == 0);
    MI_SetMainMemoryPriority(MI_PROCESSOR_ARM7);
    CHECK((PcMiExMemControl & REG_MI_EXMEMCNT_EP_MASK) != 0);
}

static unsigned disposed;

static void DisposeSound(void *memory, u32 size, uptr first, uptr second) {
    CHECK(size == 7 && strcmp(memory, "native") == 0);
    CHECK(first == UINT64_C(0xfedcba9876543210) && second == UINT64_C(0x123456789abcdef0));
    disposed++;
}

// A sound heap's disposers are given their arguments whole
static void CheckSoundHeap(void) {
    static u8 arena[4096];
    NNSSndHeapHandle heap = NNS_SndHeapCreate(arena, sizeof(arena));
    CHECK(heap && NNS_SndHeapSaveState(heap) == 1);
    void *block = NNS_SndHeapAlloc(heap, 7, NULL, 0, 0);
    CHECK(block && (uintptr_t)block % 32 == 0);
    const int level = NNS_SndHeapSaveState(heap);
    void *next = NNS_SndHeapAlloc(heap, 7, DisposeSound, UINT64_C(0xfedcba9876543210), UINT64_C(0x123456789abcdef0));
    CHECK(next);
    memcpy(next, "native", 7);
    NNS_SndHeapLoadState(heap, level);
    CHECK(disposed == 1 && NNS_SndHeapGetCurrentLevel(heap) == level);
    NNS_SndHeapDestroy(heap);
}

// A script machine's words hold addresses, and are cleared over their whole width
static void CheckScriptMachine(void) {
    VMInitParam param = { .workSize = 5, .stackSize = 7 };
    VM *vm = VM_Create(HEAPID_SYSTEM, &param);
    for (unsigned i = 0; i < param.workSize; i++)
        vm->work[i] = UINTPTR_MAX;
    for (unsigned i = 0; i < param.stackSize; i++)
        vm->stack[i] = UINTPTR_MAX;
    VM_Reset(vm);
    for (unsigned i = 0; i < param.workSize; i++)
        CHECK(vm->work[i] == 0);
    for (unsigned i = 0; i < param.stackSize; i++)
        CHECK(vm->stack[i] == 0);
    VM_Free(vm);
}

// The console's offsets in a resource's dictionary, followed from a host address
static void CheckResourceLookup(void) {
    struct {
        NNSG3dResDict dict;
        NNSG3dResDictEntryHeader entry;
        NNSG3dResName name;
    } resource = { 0 };
    resource.dict.numEntry = 1;
    resource.dict.ofsEntry = (u16)((u8 *)&resource.entry - (u8 *)&resource);
    resource.entry.sizeUnit = sizeof(resource.entry.data);
    resource.entry.ofsName = sizeof(resource.entry);
    memcpy(&resource.name, "native-resource", 15);
    NNSG3dResName missing = { 0 };
    CHECK(NNS_G3dGetResDataByName(&resource.dict, &resource.name) == resource.entry.data);
    CHECK(NNS_G3dGetResDictIdxByName(&resource.dict, &resource.name) == 0);
    CHECK(NNS_G3dGetResDataByName(&resource.dict, &missing) == NULL);
    CHECK(NNS_G3dGetResDictIdxByName(&resource.dict, &missing) == -1);
    CHECK(NNS_G3dGetResDataByIdx(&resource.dict, 1) == NULL);
}

int main(void) {
    CheckMemoryPriority();
    CheckSoundHeap();
    CheckScriptMachine();
    CheckResourceLookup();
    printf("64-bit ABI: pointer=%zu, uintptr_t=%zu, uint32_t=%zu, long=%zu\n", sizeof(void *), sizeof(uintptr_t),
           sizeof(uint32_t), sizeof(long));
    return 0;
}
