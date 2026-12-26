#include "medal_view.h"
#include "cell_art.h"
#include "constants/arc.h"
#include "gfl/arc.h"
#include "gfl/heap.h"
#include "gfl/msg.h"
#include <SDL3/SDL.h>

const char *const PcMedalKindNames[PC_MEDAL_KINDS] = { "SPECIAL", "ADVENTURE", "BATTLE", "ENTERTAINMENT", "CHALLENGE" };

// What a medal's file of ARCID_MEDAL_DEF holds, as far as a picture needs it
typedef struct {
    u8 unk0[9];
    u8 sequence;
    u8 unkA[2];
} MedalDef;
static u8 sequences[MEDAL_COUNT];
static u16 pictures[PC_MEDAL_PICTURES][PC_MEDAL_WIDTH * PC_MEDAL_HEIGHT];
static u32 pictureCount;

static void Load(void) {
    PcCellArt art;
    if (pictureCount || !PcCellArt_Open(&art, ARCID_MEDAL, 1, 0, 2, 3))
        return;
    pictureCount = SDL_min(art.anims->numSequences, PC_MEDAL_PICTURES);
    for (u32 i = 0; i < pictureCount; i++)
        PcCellArt_Picture(&art, i, pictures[i], PC_MEDAL_WIDTH, PC_MEDAL_WIDTH, PC_MEDAL_HEIGHT);
    PcCellArt_Close(&art);
    ArcTool *arc = GFL_ArcSysCreateFileHandle(ARCID_MEDAL_DEF, HEAPID_USER);
    for (u32 i = 0; i < MEDAL_COUNT; i++) {
        MedalDef def;
        GFL_ArcToolRead(arc, i, &def);
        sequences[i] = def.sequence;
    }
    GFL_ArcToolFree(arc);
}

// The pictures go by kind, five to each but the special ones, as the game counts them for the medals it gives for a
// whole kind (src/ov065/scrcmd_pokemon_center.c)
PcMedalKind PcMedal_Kind(u32 medal) {
    Load();
    return sequences[medal] < 20 ? PC_MEDAL_ADVENTURE + sequences[medal] / 5 : PC_MEDAL_SPECIAL;
}

u32 PcMedal_Picture(u32 medal) {
    Load();
    return sequences[medal];
}

u32 PcMedal_HintPicture(void) {
    Load();
    return pictureCount ? pictureCount - 1 : 0;
}

void PcMedal_CopyPicture(u32 picture, u16 *out, u32 stride) {
    Load();
    for (u32 y = 0; y < PC_MEDAL_HEIGHT; y++)
        SDL_memcpy(out + y * stride, pictures[picture] + y * PC_MEDAL_WIDTH, PC_MEDAL_WIDTH * sizeof(u16));
}

u32 PcMedal_KindCount(PcMedalKind kind) {
    u32 count = 0;
    for (u32 i = 0; i < MEDAL_COUNT; i++)
        count += PcMedal_Kind(i) == kind;
    return count;
}

u32 PcMedal_KindReceived(MedalBox *box, PcMedalKind kind) {
    u32 count = 0;
    for (u32 i = 0; i < MEDAL_COUNT; i++)
        count += PcMedal_Kind(i) == kind && MedalBox_GetMedalStatus(box, i) == MEDAL_STATUS_OBTAINED;
    return count;
}

void PcMedal_Text(u32 bank, u32 message, u16 *out, u32 size) {
    MsgData *data = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, bank, HEAPID_USER);
    GFL_MsgDataLoadRawStr(data, message, out, size);
    GFL_MsgDataFree(data);
}
