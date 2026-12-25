#ifndef POKEBW2_PC_MENU_SKIN_H
#define POKEBW2_PC_MENU_SKIN_H

#include "ui_space.h"
#include "video.h"

typedef enum {
    PC_MENU_HEADER,
    PC_MENU_FOOTER,
    PC_MENU_BAG,
    PC_MENU_SUMMARY,
    PC_MENU_MAIL,
    PC_MENU_TRAINER,
    PC_MENU_SIGNATURE_PAD,
    PC_MENU_SAVE,
    PC_MENU_TAB,
    PC_MENU_ROW,
    PC_MENU_LIGHT_ROW,
    PC_MENU_BUTTON,
    PC_MENU_MARKING,
    PC_MENU_TRAINER_BADGE,
    PC_MENU_GREETING_ROW,
    PC_MENU_SAVE_PROGRESS,
    PC_BATTLE_PANEL,
    PC_BATTLE_ENEMY_HP,
    PC_BATTLE_PLAYER_HP,
    PC_BATTLE_MOVE,
    PC_BATTLE_ACTION,
    PC_BATTLE_ICON,
    PC_BATTLE_CURSOR,
    PC_BATTLE_NOTICE,
    PC_BATTLE_KEY,
    PC_MENU_SETTINGS,
    PC_MENU_SETTINGS_SELECTION,
    PC_MENU_FIELD_ICON,
    PC_MENU_CGEAR,
    PC_MENU_CALL_HEADER,
    PC_MENU_CALL_PARTY,
    PC_MENU_FIELD_SHADE,
    PC_MENU_FIELD_COMMAND,
    PC_MENU_FIELD_HEADING,
    PC_MENU_FIELD_MEMBER,
    PC_BATTLE_COMMAND,
    PC_MENU_NAMING,
    PC_MENU_NAMING_KEY,
    PC_MENU_START,
    PC_MENU_SKIN_COUNT
} PcMenuSkinAsset;

enum { PC_MENU_SKIN_STATE = 0xff, PC_MENU_SKIN_FRAME = 0x100 };
typedef struct {
    PcMenuSkinAsset asset;
    float x, y, width, height;
    // The picture's state in its low byte; PC_MENU_SKIN_FRAME marks one drawn as a heading or as a control that
    // cannot be used now, which takes no click
    Uint32 state;
    // The group it was added in (PcUiAnchor)
    Uint8 anchor;
} PcMenuSkinLayer;

/* Measurements use the SVG's logical units, before its 2x rasterization. */
typedef struct {
    unsigned states;
    float height, leftCap, rightCap;
    float topLeft, topRight, bottomRight, bottomLeft;
} PcMenuSkinGeometry;
PcMenuSkinGeometry PcMenuSkin_GetGeometry(PcMenuSkinAsset asset);

void PcMenuSkin_Add(PcMenuSkinAsset asset, float x, float y, float width, float height, Uint32 state);
void PcMenuSkin_Blit(SDL_GPUCommandBuffer *commands, SDL_GPUTexture *target, const PcUiSpace *space);

#endif
