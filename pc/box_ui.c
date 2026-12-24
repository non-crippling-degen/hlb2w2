#include "box_ui.h"
#include "app/box2.h"
#include "app/box2_main.h"
#include "constants/arc.h"
#include "constants/text_banks.h"
#include "gfl/key.h"
#include "gfl/msg.h"
#include "gfl/proc.h"
#include "gx_backend.h"
#include "menu_skin.h"
#include "ui_assets.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_frame.h"
#include "ui_theme.h"
#include "ui_widgets.h"

// The PC Box keeps the game's own tray, party and menus, which the keys drive as they did the lower screen. The port
// frames them and draws what the upper screen showed, the Pokémon under the cursor, beside them.
const PcViewport PcBoxUi_Scene = { 8, 25, 224, 168 };

static MsgData *itemNames, *abilityNames, *natureNames, *moveNames;

bool PcBoxUi_IsActive(void) {
    return GCTX_ProcMgrCurrentFunctions() == &BOX2_PROC_FUNCTIONS;
}

static void Name(Font *font, MsgData *names, u32 index, const char *label, float y) {
    u16 text[64];
    PcUi_LineLabel(font, label, 814, y + 4, 930, PC_UI_MUTED, PC_UI_TEXT_LABEL);
    if (index) {
        GFL_MsgDataLoadRawStr(names, index, text, SDL_arraysize(text));
        PcUi_LineText(font, text, 936, y, 1232, PC_UI_WHITE, PC_UI_TEXT_BODY);
    } else {
        PcUi_LineLabel(font, "None", 936, y, 1232, PC_UI_MUTED, PC_UI_TEXT_BODY);
    }
}

bool PcBoxUi_Draw(void) {
    Font *font;
    Box2NativeInfo shown;
    if (!PcBoxUi_IsActive())
        return false;
    bool has = Box2Main_GetNativeInfo(&font, &shown);
    if (!font || !PcUi_Begin())
        return false;
    PcGx.battle_ui = true; // drawn over the scene, which stays
    if (!itemNames) {
        itemNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ITEM_NAMES, HEAPID_SYSTEM);
        abilityNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ABILITY_NAMES, HEAPID_SYSTEM);
        natureNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_NATURES, HEAPID_SYSTEM);
        moveNames = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_MOVE_NAMES, HEAPID_SYSTEM);
    }
    PcMenuSkin_Add(PC_MENU_HEADER, 0, 0, PC_UI_WIDTH, PC_UI_HEADER_HEIGHT, 0);
    PcUiFrame_Header(font, "PC BOX", "STORAGE");
    PcMenuSkin_Add(PC_MENU_FOOTER, 0, PC_UI_FOOTER_TOP, PC_UI_WIDTH, PC_UI_FOOTER_HEIGHT, 0);
    float right = PcUiFrame_KeyHint(font, "Esc", "Back", 1252, 701, 42, PAD_BUTTON_B) - PC_UI_KEY_GROUP_GAP;
    right = PcUiFrame_KeyHint(font, "Enter", "Select", right, 701, 54, PAD_BUTTON_A) - PC_UI_KEY_GROUP_GAP;
    PcUiFrame_DirectionHint(font, "Move", right, 701);

    // Behind the text and the Pokémon, which a solid would cover
    PcUi_Quad(790, 89, 466, 549, -0.40f, 0.29f, 0.33f, 0.38f, PcUi_FontTexture(), 255, 255, 1, 1);
    PcUi_Quad(793, 92, 460, 543, -0.41f, 0.08f, 0.10f, 0.13f, PcUi_FontTexture(), 255, 255, 1, 1);
    PcUi_Quad(793, 92, 460, 4, -0.42f, 0.21f, 0.78f, 0.93f, PcUi_FontTexture(), 255, 255, 1, 1);
    if (!has) {
        PcUi_RoleCenteredLabel(font, "No Pokémon selected", 800, 340, 1246, 380, PC_UI_MUTED, PC_UI_TEXT_BODY);
        return true;
    }
    const Box2PokeInfo *info = &shown.info;
    char level[16];
    SDL_snprintf(level, sizeof(level), "Lv.%u", info->level);
    PcUi_LineText(font, shown.name, 814, 104, 1120, PC_UI_WHITE, PC_UI_TEXT_CARD_TITLE);
    if (!info->egg) {
        PcUi_RightLabel(font, level, 1120, 106, 1232, 142, PC_UI_WHITE, PC_UI_TEXT_BODY);
        if (info->sexPut && info->sex < 2)
            PcUi_BattleGender(info->sex, 1100, 112, 20);
    }
    // The upper screen's large picture is not drawn here, so the Pokémon's icon stands in for it
    PcUi_PokemonIcon((PartyPkm *)info->pkm, 0, 927, 168, 192);
    if (info->egg)
        return true;
    bool two = info->type2 != info->type1;
    PcUi_TypeBadge(info->type1, 0, 6, two ? 925 : 975, 384, 96, 26);
    if (two)
        PcUi_TypeBadge(info->type2, 1, 6, 1027, 384, 96, 26);
    Name(font, itemNames, info->item, "ITEM", 426);
    Name(font, abilityNames, info->ability, "ABILITY", 460);
    PcUi_LineLabel(font, "NATURE", 814, 498, 930, PC_UI_MUTED, PC_UI_TEXT_LABEL);
    u16 nature[32];
    GFL_MsgDataLoadRawStr(natureNames, info->nature, nature, SDL_arraysize(nature));
    PcUi_LineText(font, nature, 936, 494, 1232, PC_UI_WHITE, PC_UI_TEXT_BODY);
    for (u32 i = 0; i < 4; i++) {
        if (!info->moveId[i])
            continue;
        u16 move[64];
        GFL_MsgDataLoadRawStr(moveNames, info->moveId[i], move, SDL_arraysize(move));
        PcUi_LineText(font, move, 814 + (i & 1) * 216, 542 + (i >> 1) * 38, 1016 + (i & 1) * 216, PC_UI_WHITE,
                      PC_UI_TEXT_BODY);
    }
    return true;
}
