#include "menu_skin.h"

PcMenuSkinGeometry PcMenuSkin_GetGeometry(PcMenuSkinAsset asset) {
    switch (asset) {
    case PC_MENU_TAB:
        return (PcMenuSkinGeometry){ 2, 43, 16, 16, 8, 0, 8, 0 };
    case PC_MENU_ROW:
        return (PcMenuSkinGeometry){ 2, 58, 16, 16, 8, 0, 8, 0 };
    case PC_MENU_LIGHT_ROW:
        return (PcMenuSkinGeometry){ 2, 50, 16, 16, 8, 0, 8, 0 };
    case PC_MENU_BUTTON:
        return (PcMenuSkinGeometry){ 2, 36, 16, 16, 8, 0, 8, 0 };
    case PC_MENU_TRAINER_BADGE:
        return (PcMenuSkinGeometry){ 2, 84, 16, 16, 8, 0, 8, 0 };
    case PC_MENU_GREETING_ROW:
        return (PcMenuSkinGeometry){ 2, 112, 16, 16, 8, 0, 8, 0 };
    case PC_BATTLE_NOTICE:
        return (PcMenuSkinGeometry){ .states = 2 };
    case PC_BATTLE_ACTION:
        return (PcMenuSkinGeometry){ 6, 72, 24, 24, 12, 0, 12, 0 };
    case PC_BATTLE_MOVE:
        return (PcMenuSkinGeometry){ 3, 80, 24, 24, 12, 0, 12, 0 };
    case PC_BATTLE_COMMAND:
        return (PcMenuSkinGeometry){ 8, 60, 16, 16, 10, 0, 10, 0 };
    case PC_MENU_FIELD_COMMAND:
        return (PcMenuSkinGeometry){ 2, 88, 290, 35, 12, 0, 12, 0 };
    case PC_MENU_NAMING_KEY:
        return (PcMenuSkinGeometry){ 4, 30, 8, 8, 4, 0, 4, 0 };
    case PC_MENU_FIELD_ICON:
        return (PcMenuSkinGeometry){ .states = 4 };
    case PC_MENU_MARKING:
    case PC_MENU_SAVE_PROGRESS:
        return (PcMenuSkinGeometry){ .states = 2 };
    default:
        return (PcMenuSkinGeometry){ .states = 1 };
    }
}
