#include "../gx_backend.h"
#include <string.h>

// The bank D holds the field's captured frame, and keeps it after BG2 returns to text mode
bool PcGx_WideCaptureActive(void) {
    if (!PcGxWideCaptureValid || !(PcGxCapturedBanks & GX_VRAM_D))
        return false;
    bool bg2Shown = PcGxMainDisplay & (1u << 10);
    bool bg2Extended = (PcGxMainDisplay & REG_GX_DISPCNT_BGMODE_MASK) == GX_BGMODE_5;
    // BG2's control: a bitmap of direct colours
    bool bg2Direct = (PcGxRegisters[0].halves[6] & 0x84u) == 0x84u;
    return bg2Shown && bg2Extended && bg2Direct;
}

// What the game has put the video memory's banks to. Each use has host memory of its own, so an assignment is mostly
// only remembered, for the SDK's queries and for the game's handing banks from one use to another.
typedef enum {
    USE_BG,
    USE_Tex,
    USE_SubBG,
    USE_OBJ,
    USE_SubOBJ,
    USE_TexPltt,
    USE_BGExtPltt,
    USE_SubBGExtPltt,
    USE_OBJExtPltt,
    USE_SubOBJExtPltt,
    USE_LCDC,
    USE_COUNT,
} BankUse;

typedef struct {
    // Memory that shows what the display capture wrote into a bank, while the bank is this use's
    u8 *mapped;
    // Counted when that memory takes a captured bank
    u32 *version;
    // Assigning banks to the extended background palettes also turns them on in the display control register
    u32 *display;
} BankEffect;

static const BankEffect effects[USE_COUNT] = {
    [USE_BG] = { .mapped = PcGxBackground[0] },
    [USE_Tex] = { .mapped = PcGx.textures, .version = &PcGxTextureVersion },
    [USE_BGExtPltt] = { .display = &PcGxMainDisplay },
    [USE_SubBGExtPltt] = { .display = &PcGxSubDisplay },
};

static int assigned[USE_COUNT];

// The captured ones of the banks A to D move between their own memory and where the use's banks show them, one after
// another in the order of the banks
static void MoveCaptured(u8 *mapped, int banks, bool intoMapped) {
    enum { BANK_SIZE = 0x20000 };
    for (unsigned bank = 0; bank < 4; bank++) {
        if (!(banks & (1u << bank)))
            continue;
        u8 *kept = PcGxLcdc + bank * BANK_SIZE;
        if (PcGxCapturedBanks & (1u << bank))
            memcpy(intoMapped ? mapped : kept, intoMapped ? kept : mapped, BANK_SIZE);
        mapped += BANK_SIZE;
    }
}

static void Assign(BankUse use, int banks) {
    const BankEffect *effect = &effects[use];
    assigned[use] = banks;
    if (effect->mapped)
        MoveCaptured(effect->mapped, banks, true);
    if (effect->version)
        ++*effect->version;
    if (effect->display)
        *effect->display =
            banks ? *effect->display | REG_GX_DISPCNT_BG_MASK : *effect->display & ~REG_GX_DISPCNT_BG_MASK;
}

static int Release(BankUse use) {
    int previous = assigned[use];
    if (effects[use].mapped)
        MoveCaptured(effects[use].mapped, previous, false);
    assigned[use] = 0;
    return previous;
}

#define BANK_USE(kind, type)                                                                                           \
    void GX_SetBankFor##kind(type banks) {                                                                             \
        Assign(USE_##kind, banks);                                                                                     \
    }                                                                                                                  \
    GXVRam##kind GX_ResetBankFor##kind(void) {                                                                         \
        return (GXVRam##kind)Release(USE_##kind);                                                                      \
    }                                                                                                                  \
    GXVRam##kind GX_GetBankFor##kind(void) {                                                                           \
        return (GXVRam##kind)assigned[USE_##kind];                                                                     \
    }
#define VRAM_USE(kind) BANK_USE(kind, GXVRam##kind)
VRAM_USE(BG)
VRAM_USE(Tex)
VRAM_USE(SubBG)
VRAM_USE(OBJ)
VRAM_USE(SubOBJ)
VRAM_USE(TexPltt)
VRAM_USE(BGExtPltt)
VRAM_USE(SubBGExtPltt)
VRAM_USE(OBJExtPltt)
VRAM_USE(SubOBJExtPltt)
// The SDK takes any of the banks here, as a plain number
BANK_USE(LCDC, int)
#undef VRAM_USE
#undef BANK_USE

GXVRamLCDC GX_DisableBankForLCDC(void) {
    return GX_ResetBankForLCDC();
}
GXVRamSubBG GX_DisableBankForSubBG(void) {
    return GX_ResetBankForSubBG();
}
GXVRamSubOBJ GX_DisableBankForSubOBJ(void) {
    return GX_ResetBankForSubOBJ();
}
