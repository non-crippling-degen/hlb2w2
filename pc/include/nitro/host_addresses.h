#ifndef POKEBW2_HOST_ADDRESSES_H
#define POKEBW2_HOST_ADDRESSES_H
#include "../../gx_backend.h"
#include "nitro/hw.h"
// Included ahead of the game's files that read or write the console's hardware by its address themselves, where most go
// through the SDK (CMakeLists.txt lists them): the addresses are those of the port's own copies here. The SDK's
// functions take these as well as the console's.
#undef REG_BLDCNT_ADDR
#undef REG_DB_BLDCNT_ADDR
#undef REG_BLDALPHA_ADDR
#undef REG_DB_BLDALPHA_ADDR
#define REG_BLDCNT_ADDR ((uptr)&PC_GX_REG16(0x04000050))
#define REG_DB_BLDCNT_ADDR ((uptr)&PC_GX_REG16(0x04001050))
#define REG_BLDALPHA_ADDR ((uptr)&PC_GX_REG16(0x04000052))
#define REG_DB_BLDALPHA_ADDR ((uptr)&PC_GX_REG16(0x04001052))
#undef HW_BG_PLTT
#undef HW_DB_BG_PLTT
#undef HW_OAM
#undef HW_DB_OAM
#define HW_BG_PLTT ((uptr)PcGx2D[0].background_palette)
#define HW_DB_BG_PLTT ((uptr)PcGx2D[1].background_palette)
#define HW_OAM ((uptr)PcGx2D[0].oam)
#define HW_DB_OAM ((uptr)PcGx2D[1].oam)
// The port has no interrupts to let through
#define OS_EnableIrq() ((void)0)
#endif
