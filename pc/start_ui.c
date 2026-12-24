#include "start_ui.h"
#include "app/start_menu.h"
#include "gfl/key.h"
#include "gfl/msg.h"
#include "menu_skin.h"
#include "text/system/startmenu_fieldmap_ctrl_hybrid.h"
#include "ui_draw.h"
#include "ui_frame.h"
#include "ui_theme.h"
#include "ui_widgets.h"

// A dark panel with a line of the accent colour along its top, behind the text drawn after it
static void Panel(float x, float y, float width, float height, u32 accent) {
    PcUi_Quad(x, y, width, height, -0.40f, 0.23f, 0.25f, 0.28f, PcUi_FontTexture(), 255, 255, 1, 1);
    PcUi_Quad(x + 3, y + 3, width - 6, height - 6, -0.41f, 0.07f, 0.08f, 0.10f, PcUi_FontTexture(), 255, 255, 1, 1);
    PcUi_Quad(x + 3, y + 3, width - 6, 4, -0.42f, ((accent >> 16) & 255) / 255.0f, ((accent >> 8) & 255) / 255.0f,
              (accent & 255) / 255.0f, PcUi_FontTexture(), 255, 255, 1, 1);
}

static void Message(const StartMenuNativeState *menu, u32 id, float x, float y, float right, float bottom, u32 color,
                    PcUiTextRole role) {
    u16 text[512];
    GFL_MsgDataLoadRawStr(menu->msgData, id, text, SDL_arraysize(text));
    PcUi_RoleParagraph(menu->font, text, x, y, right, bottom, color, role);
}

bool PcStartUi_Draw(void) {
    StartMenuNativeState menu;
    if (!StartMenu_GetNativeState(&menu) || !PcUi_Begin())
        return false;
    Font *font = menu.font;
    PcMenuSkin_Add(PC_MENU_START, 0, 0, PC_UI_WIDTH, PC_UI_HEIGHT, 0);
    PcUi_RoleLabel(font, "MAIN MENU", 76, 56, 540, 104, PC_UI_WHITE, PC_UI_TEXT_SCREEN_TITLE);

    if (menu.notice == START_MENU_NOTICE_NEW_GAME) {
        Panel(160, 150, 960, 440, 0xff526c);
        Message(&menu, StartmenuFieldmapCtrlHybrid_Text_Warning_2, 200, 176, 1080, 216, PC_UI_DANGER,
                PC_UI_TEXT_CARD_TITLE);
        Message(&menu, StartmenuFieldmapCtrlHybrid_Text_TheresAlreadySavedGame, 200, 232, 1080, 470, PC_UI_WHITE,
                PC_UI_TEXT_VALUE);
        Message(&menu, StartmenuFieldmapCtrlHybrid_Text_ButtonBeginAdventure, 200, 486, 1080, 524, PC_UI_CYAN,
                PC_UI_TEXT_BODY);
        Message(&menu, StartmenuFieldmapCtrlHybrid_Text_BButtonReturnMenu, 200, 528, 1080, 566, PC_UI_CYAN,
                PC_UI_TEXT_BODY);
    } else if (menu.notice == START_MENU_NOTICE_CGEAR) {
        Panel(160, 150, 960, 380, 0xffc948);
        Message(&menu, StartmenuFieldmapCtrlHybrid_Text_Warning, 200, 176, 1080, 216, PC_UI_WARNING,
                PC_UI_TEXT_CARD_TITLE);
        Message(&menu, StartmenuFieldmapCtrlHybrid_Text_CanEnjoyGameIts, 200, 232, 1080, 510, PC_UI_WHITE,
                PC_UI_TEXT_VALUE);
    } else {
        for (u32 i = 0; i < menu.count; i++) {
            bool selected = i == menu.cursor;
            float x = selected ? 96 : 76, y = 150 + i * 68.0f;
            u16 name[64];
            GFL_MsgDataLoadRawStr(menu.msgData, menu.names[i], name, SDL_arraysize(name));
            PcMenuSkin_Add(PC_BATTLE_MOVE, x, y, 500, 60, selected);
            PcUi_RoleText(font, name, x + 24, y + 14, x + 480, y + 52, PC_UI_WHITE, PC_UI_TEXT_VALUE);
        }
        if (menu.saved) {
            Panel(680, 150, 524, 332, 0x17c6e6);
            Message(&menu, StartmenuFieldmapCtrlHybrid_Text_SavedGame, 708, 172, 1180, 204, PC_UI_CYAN,
                    PC_UI_TEXT_LABEL);
            for (u32 i = 0; i < START_MENU_NATIVE_INFO; i++) {
                const u16 *line = menu.info[i];
                if (line[0] == 0 || line[0] == 0xffff)
                    continue;
                PcUi_LineText(font, line, 708, i ? 228 + i * 44.0f : 214, 1180, PC_UI_WHITE,
                              i ? PC_UI_TEXT_VALUE : PC_UI_TEXT_CARD_TITLE);
            }
        }
    }
    if (menu.message) {
        PcMenuSkin_Add(PC_BATTLE_NOTICE, 0, 570, PC_UI_WIDTH, 150, 1);
        PcUi_RoleParagraph(font, menu.message, 30, 592, 820, 664, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_VALUE);
    }
    if (menu.asking) {
        static const char *const answers[] = { "Yes", "No" };
        for (u32 i = 0; i < 2; i++) {
            PcMenuSkin_Add(PC_BATTLE_ACTION, 848, 582 + i * 46, 400, 42, menu.answer == i ? 1 : 4);
            PcUi_RoleCenteredLabel(font, answers[i], 870, 588 + i * 46, 1226, 622 + i * 46,
                                   menu.answer == i ? PC_UI_INK : PC_UI_WHITE, PC_UI_TEXT_VALUE);
        }
    }
    float right = PcUiFrame_KeyHint(font, "Esc", "Back", 1252, 701, 42, PAD_BUTTON_B) - PC_UI_KEY_GROUP_GAP;
    right = PcUiFrame_KeyHint(font, "Enter", "Select", right, 701, 54, PAD_BUTTON_A) - PC_UI_KEY_GROUP_GAP;
    PcUiFrame_DirectionHint(font, "Move", right, 701);
    return true;
}
