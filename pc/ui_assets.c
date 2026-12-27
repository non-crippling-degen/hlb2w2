#include "ui_assets.h"
#include "app/pokedex_info.h"
#include "battle/btlv_gauge.h"
#include "constants/arc.h"
#include "gfl/arc_util.h"
#include "gfl/heap.h"
#include "gx_backend.h"
#include "pml/item.h"
#include "pml/move.h"
#include "pml/personal.h"
#include "constants/pokemon.h"
#include "pml/poke_graphic.h"
#include "pml/poke_party.h"
#include "system/app_menu_common.h"
#include "system/poke_icon.h"
#include "ui_draw.h"
#include <SDL3/SDL.h>

static struct {
    u16 pixels[64 * 32];
    u32 type, language, width, height, left, top, visibleWidth, visibleHeight;
    bool loaded;
} typeBadges[16];

static void TypeBadge(u32 type, u32 slot, u32 language, float x, float y, float width, float height, bool centered) {
    if (type >= 18 || slot >= SDL_arraysize(typeBadges))
        return;
    if (!typeBadges[slot].loaded || typeBadges[slot].type != type || typeBadges[slot].language != language) {
        NNSG2dCharacterData *chars;
        NNSG2dPaletteData *palette;
        void *charFile =
            GFL_G2DIOReadOBJNCGR(getUINarcIdx(), AppMenuCommon_GetTypeIconCharFile(type), FALSE, &chars, HEAPID_USER);
        void *paletteFile =
            GFL_G2DIOReadNCLR(getUINarcIdx(), AppMenuCommon_GetTypeIconPaletteFile(), &palette, HEAPID_USER);
        SDL_zero(typeBadges[slot]);
        typeBadges[slot].type = type;
        typeBadges[slot].language = language;
        typeBadges[slot].loaded = true;
        typeBadges[slot].left = 64;
        typeBadges[slot].top = 32;
        if (charFile && paletteFile && chars->szByte >= 256) {
            if (language < 6)
                PokedexInfo_LoadNativeTypeCharacters(type, language, chars->pRawData);
            const u8 *tiles = chars->pRawData;
            const u16 *colors = palette->pRawData;
            u32 paletteBase = AppMenuCommon_GetTypeIconPaletteIndex(type) * 16;
            u32 tilesWide = chars->W == 0xffff ? 4 : chars->W;
            u32 tilesHigh = chars->H == 0xffff ? 2 : chars->H;
            if (tilesWide > 8 || tilesHigh > 4 || tilesWide * tilesHigh * 32 > chars->szByte)
                tilesWide = tilesHigh = 0;
            typeBadges[slot].width = tilesWide * 8;
            typeBadges[slot].height = tilesHigh * 8;
            for (u32 y = 0; y < typeBadges[slot].height; y++) {
                for (u32 x = 0; x < typeBadges[slot].width; x++) {
                    u32 tile = (y / 8) * tilesWide + x / 8;
                    u32 offset = tile * 32 + (y & 7) * 4 + (x & 7) / 2;
                    u32 index = (tiles[offset] >> ((x & 1) * 4)) & 15;
                    typeBadges[slot].pixels[y * 64 + x] = index ? colors[paletteBase + index] | 0x8000 : 0;
                    if (index) {
                        typeBadges[slot].left = SDL_min(typeBadges[slot].left, x);
                        typeBadges[slot].top = SDL_min(typeBadges[slot].top, y);
                        typeBadges[slot].visibleWidth = SDL_max(typeBadges[slot].visibleWidth, x + 1);
                        typeBadges[slot].visibleHeight = SDL_max(typeBadges[slot].visibleHeight, y + 1);
                    }
                }
            }
            if (typeBadges[slot].visibleWidth && typeBadges[slot].visibleHeight) {
                typeBadges[slot].visibleWidth -= typeBadges[slot].left;
                typeBadges[slot].visibleHeight -= typeBadges[slot].top;
            }
        }
        if (paletteFile)
            GFL_HeapFree(paletteFile);
        if (charFile)
            GFL_HeapFree(charFile);
    }
    if (!typeBadges[slot].visibleWidth || !typeBadges[slot].visibleHeight)
        return;
    // Eight places of 64 by 32, and in the lower half of each, which a badge of the game's leaves free, eight more
    const u32 row = 224 - (slot % 8 / 4) * 32 + (slot / 8) * 16;
    u16 *atlas = (u16 *)(PcUiTextures + PC_UI_ATLAS_BASE);
    for (u32 y = 0; y < typeBadges[slot].height; y++)
        SDL_memcpy(atlas + (row + y) * PC_UI_ATLAS_WIDTH + (slot % 4) * 64,
                   typeBadges[slot].pixels + y * 64, typeBadges[slot].width * sizeof(u16));
    float scale = SDL_min(width / typeBadges[slot].visibleWidth, height / typeBadges[slot].visibleHeight);
    if (centered) {
        x += (width - typeBadges[slot].visibleWidth * scale) * 0.5f;
        y += (height - typeBadges[slot].visibleHeight * scale) * 0.5f;
    }
    PcUi_Quad(x, y, typeBadges[slot].visibleWidth * scale, typeBadges[slot].visibleHeight * scale, -0.45f, 1, 1, 1,
              PcUi_FontTexture(), (slot % 4) * 64 + typeBadges[slot].left, row + typeBadges[slot].top,
              typeBadges[slot].visibleWidth, typeBadges[slot].visibleHeight);
}

void PcUi_TypeBadge(u32 type, u32 slot, u32 language, float x, float y, float width, float height) {
    TypeBadge(type, slot, language, x, y, width, height, false);
}

void PcUi_CenteredTypeBadge(u32 type, u32 slot, u32 language, float x, float y, float width, float height) {
    TypeBadge(type, slot, language, x, y, width, height, true);
}

void PcUi_BattleGender(u32 sex, float x, float y, float height) {
    static struct {
        u16 pixels[8 * 16];
        u32 left, top, width, height;
    } signs[2];
    static bool loaded;
    if (sex >= SDL_arraysize(signs))
        return;
    if (!loaded) {
        NNSG2dCharacterData *chars;
        NNSG2dPaletteData *palette;
        void *charFile = GFL_G2DIOReadOBJNCGR(ARCID_BTLV, 0x1b2, FALSE, &chars, HEAPID_USER);
        void *paletteFile = GFL_G2DIOReadNCLR(ARCID_BTLV, BtlvGauge_PaletteFile(), &palette, HEAPID_USER);
        if (charFile && paletteFile && chars->szByte >= 0x400 && palette->szByte >= 32) {
            const u8 *tiles = chars->pRawData;
            const u16 *colors = palette->pRawData;
            for (u32 i = 0; i < SDL_arraysize(signs); i++) {
                signs[i].left = 8;
                signs[i].top = 16;
                for (u32 py = 0; py < 16; py++) {
                    for (u32 px = 0; px < 8; px++) {
                        // BtlvGauge_DrawSex takes two consecutive tiles per mark from this sheet.
                        u32 offset = 0x380 + i * 64 + (py / 8) * 32 + (py & 7) * 4 + px / 2;
                        u32 index = (tiles[offset] >> ((px & 1) * 4)) & 15;
                        signs[i].pixels[py * 8 + px] = index ? colors[index] | 0x8000 : 0;
                        if (index) {
                            signs[i].left = SDL_min(signs[i].left, px);
                            signs[i].top = SDL_min(signs[i].top, py);
                            signs[i].width = SDL_max(signs[i].width, px + 1);
                            signs[i].height = SDL_max(signs[i].height, py + 1);
                        }
                    }
                }
                if (signs[i].width && signs[i].height) {
                    signs[i].width -= signs[i].left;
                    signs[i].height -= signs[i].top;
                }
            }
        }
        if (charFile)
            GFL_HeapFree(charFile);
        if (paletteFile)
            GFL_HeapFree(paletteFile);
        loaded = true;
    }
    if (!signs[sex].width || !signs[sex].height)
        return;
    u16 *atlas = (u16 *)(PcUiTextures + PC_UI_ATLAS_BASE);
    for (u32 row = 0; row < 16; row++)
        SDL_memcpy(atlas + (160 + row) * PC_UI_ATLAS_WIDTH + sex * 8, signs[sex].pixels + row * 8, 16);
    float scale = height / signs[sex].height;
    PcUi_Quad(x, y, signs[sex].width * scale, height, -0.45f, 1, 1, 1, PcUi_FontTexture(), sex * 8 + signs[sex].left,
              160 + signs[sex].top, signs[sex].width, signs[sex].height);
}

void PcUi_DecodeIconTiles(const u8 *tiles, const u16 *colors, u32 rows, u16 *out, u32 stride) {
    u16 shown[16] = { 0 };
    for (u32 i = 1; i < SDL_arraysize(shown); i++)
        shown[i] = colors[i] | 0x8000;
    for (u32 py = 0; py < rows; py++, out += stride)
        for (u32 tile = 0; tile < 4; tile++) {
            const u8 *row = tiles + ((py / 8) * 4 + tile) * 32 + (py & 7) * 4;
            for (u32 pair = 0; pair < 4; pair++) {
                out[tile * 8 + pair * 2] = shown[row[pair] & 15];
                out[tile * 8 + pair * 2 + 1] = shown[row[pair] >> 4];
            }
        }
}

static void ArchiveIcon(u32 arc, u32 charId, u32 paletteId, u32 paletteIndex, u32 slot, float x, float y, float size) {
    static struct {
        u32 arc, charId, paletteId, paletteIndex;
        bool loaded;
        u16 pixels[32 * 32];
    } icons[8];
    if (slot >= SDL_arraysize(icons))
        return;
    if (!icons[slot].loaded || icons[slot].arc != arc || icons[slot].charId != charId ||
        icons[slot].paletteId != paletteId || icons[slot].paletteIndex != paletteIndex) {
        NNSG2dCharacterData *chars;
        NNSG2dPaletteData *palette;
        void *charFile = GFL_G2DIOReadOBJNCGR(arc, charId, FALSE, &chars, HEAPID_USER);
        void *paletteFile = GFL_G2DIOReadNCLR(arc, paletteId, &palette, HEAPID_USER);
        SDL_zero(icons[slot]);
        icons[slot].arc = arc;
        icons[slot].charId = charId;
        icons[slot].paletteId = paletteId;
        icons[slot].paletteIndex = paletteIndex;
        icons[slot].loaded = true;
        if (charFile && paletteFile && chars->szByte >= 512 && palette->szByte >= (paletteIndex + 1) * 32) {
            const u8 *tiles = chars->pRawData;
            const u16 *colors = (const u16 *)palette->pRawData + paletteIndex * 16;
            PcUi_DecodeIconTiles(tiles, colors, 32, icons[slot].pixels, 32);
        }
        if (charFile)
            GFL_HeapFree(charFile);
        if (paletteFile)
            GFL_HeapFree(paletteFile);
    }
    u16 *atlas = (u16 *)(PcUiTextures + PC_UI_ATLAS_BASE);
    for (u32 row = 0; row < 32; row++)
        SDL_memcpy(atlas + (128 + row) * PC_UI_ATLAS_WIDTH + slot * 32, icons[slot].pixels + row * 32, 64);
    PcUi_Quad(x, y, size, size, -0.45f, 1, 1, 1, PcUi_FontTexture(), slot * 32, 128, 32, 32);
}

void PcUi_ItemIcon(u32 item, u32 slot, float x, float y, float size) {
    if (item)
        ArchiveIcon(PML_ItemGetIconArcID(), GetItemGraphicsDatID(item, ITEM_FILE_ICON_CHAR),
                    GetItemGraphicsDatID(item, ITEM_FILE_ICON_PLTT), 0, slot, x, y, size);
}

void PcUi_RibbonIcon(u32 chars, u32 palette, u32 slot, float x, float y, float size) {
    ArchiveIcon(ARCID_P_STATUS, chars, 8, palette, slot, x, y, size);
}

// A front picture into the corner of the screen's own picture, and which part of it shows; false if none does
static bool LoadFront(u32 species, u32 form, u32 sex, bool rare, bool egg, SDL_Rect *shown) {
    // 96 by 96, and a blank column and row after them for a quad's edge to fall on
    enum { SIDE = 96, STORED = SIDE + 1 };
    static struct {
        u16 pixels[STORED * STORED];
        u32 species, form, sex, left, top, right, bottom;
        bool rare, egg;
    } picture;
    if (picture.species != species || picture.form != form || picture.sex != sex || picture.rare != rare || picture.egg != egg) {
        NNSG2dCharacterData *chars;
        NNSG2dPaletteData *palette;
        const u32 arc = GetPokemonGraphicsARCID();
        void *charFile = GFL_G2DIOReadOBJNCGR(arc, GetPokemonSingleCellCharacterDataNo(arc, species, form, sex, rare, POKEGRA_DIR_FRONT, egg),
                                              TRUE, &chars, HEAPID_USER);
        void *paletteFile = GFL_G2DIOReadNCLR(arc, GetPokemonPaletteDataNo(arc, species, form, sex, rare, POKEGRA_DIR_FRONT, egg), &palette, HEAPID_USER);
        SDL_zero(picture);
        picture.species = species;
        picture.form = form;
        picture.sex = sex;
        picture.rare = rare;
        picture.egg = egg;
        picture.left = picture.top = SIDE;
        if (charFile && paletteFile && chars->szByte >= SIDE * SIDE / 2 && palette->szByte >= 32) {
            PokeGra_CellCharsToImage(chars, HEAPID_USER);
            const u8 *tiles = chars->pRawData;
            const u16 *colors = palette->pRawData;
            for (u32 y = 0; y < SIDE; y++)
                for (u32 x = 0; x < SIDE; x++) {
                    const u32 offset = ((y / 8) * (SIDE / 8) + x / 8) * 32 + (y & 7) * 4 + (x & 7) / 2;
                    const u32 index = (tiles[offset] >> ((x & 1) * 4)) & 15;
                    if (!index)
                        continue;
                    picture.pixels[y * STORED + x] = colors[index] | 0x8000;
                    picture.left = SDL_min(picture.left, x);
                    picture.top = SDL_min(picture.top, y);
                    picture.right = SDL_max(picture.right, x + 1);
                    picture.bottom = SDL_max(picture.bottom, y + 1);
                }
        }
        if (charFile)
            GFL_HeapFree(charFile);
        if (paletteFile)
            GFL_HeapFree(paletteFile);
    }
    if (picture.right <= picture.left)
        return false;
    u16 *atlas = (u16 *)(PcUiTextures + PC_UI_PICTURE_BASE);
    for (u32 row = 0; row < STORED; row++)
        SDL_memcpy(atlas + row * PC_UI_PICTURE_SIDE, picture.pixels + row * STORED, STORED * sizeof(u16));
    *shown = (SDL_Rect){ (int)picture.left, (int)picture.top, (int)(picture.right - picture.left), (int)(picture.bottom - picture.top) };
    return true;
}

bool PcUi_LoadPokemonFront(u32 species, u32 form, u32 sex, bool rare, SDL_Rect *shown) {
    return LoadFront(species, form, sex, rare, false, shown);
}

// scale is the picture's, or with 0 the most that room allows
static void FrontPicture(u32 species, u32 form, u32 sex, bool rare, bool egg, float center, float floor, float scale, float room, float depth) {
    SDL_Rect shown;
    if (!LoadFront(species, form, sex, rare, egg, &shown))
        return;
    const float width = (float)shown.w, height = (float)shown.h;
    if (!scale)
        scale = SDL_clamp(SDL_floorf(room / SDL_max(width, height)), 2.0f, 4.0f);
    PcUi_Quad(center - width * scale / 2, floor - height * scale, width * scale, height * scale, depth, 1, 1, 1, PcUi_PictureTexture(),
              (float)shown.x, (float)shown.y, width, height);
}

void PcUi_PokemonPicture(u32 species, float center, float floor, float scale, float depth) {
    FrontPicture(species, 0, 0, false, false, center, floor, scale, 0, depth);
}
void PcUi_PokemonFront(u32 species, u32 form, u32 sex, bool rare, bool egg, float center, float floor, float room, float depth) {
    FrontPicture(species, form, sex, rare, egg, center, floor, 0, room, depth);
}

void PcUi_SpeciesIcon(u32 species, u32 form, u32 sex, u32 slot, float x, float y, float size) {
    ArchiveIcon(ARCID_POKEICON, PokeParty_GetIconIndex(species, form, sex, FALSE), PokeIcon_GetPaletteFile(),
                PokeIcon_GetPalette(species, form, sex, FALSE), slot, x, y, size);
}

PcUiPokemonFacts PcUi_PokemonFacts(BoxPkm *box) {
    // They follow from the Pokémon's own data alone: good for as long as every byte of it is the same
    static struct {
        BoxPkm box;
        PcUiPokemonFacts facts;
        bool known;
    } kept[8];
    static u32 next;
    for (u32 i = 0; i < SDL_arraysize(kept); i++)
        if (kept[i].known && !SDL_memcmp(&kept[i].box, box, sizeof(*box)))
            return kept[i].facts;
    kept[next].box = *box;
    kept[next].facts = (PcUiPokemonFacts){ PokeIcon_GetFileOfPkm(box), PokeIcon_GetPaletteOfPkm(box), PML_PkmGetParam(box, PKM_PARAM_SEX, NULL) };
    kept[next].known = true;
    const PcUiPokemonFacts facts = kept[next].facts;
    next = (next + 1) % SDL_arraysize(kept);
    return facts;
}

void PcUi_PokemonIcon(PartyPkm *pkm, u32 slot, float x, float y, float size) {
    const PcUiPokemonFacts facts = PcUi_PokemonFacts(PokeParty_GetBoxPkm(pkm));
    ArchiveIcon(ARCID_POKEICON, facts.icon, PokeIcon_GetPaletteFile(), facts.palette, slot, x, y, size);
}

u32 PcUi_MoveParam(u32 move, u32 param) {
    // The game's list of moves never changes
    static struct {
        u16 move, param;
        u32 value;
    } moves[32];
    static u32 next;
    for (u32 i = 0; i < SDL_arraysize(moves); i++)
        if (moves[i].move == move && moves[i].param == param && move)
            return moves[i].value;
    const u32 value = (u32)PML_MoveGetParam((u16)move, param);
    moves[next].move = (u16)move;
    moves[next].param = (u16)param;
    moves[next].value = value;
    next = (next + 1) % SDL_arraysize(moves);
    return value;
}

u32 PcUi_LevelExp(u32 species, u32 form, u32 level) {
    static u32 lastSpecies, lastForm, lastLevel, exp;
    if (!level || species != lastSpecies || form != lastForm || level != lastLevel) {
        exp = PML_UtilGetPkmLvExp((u16)species, (u16)form, (u16)level);
        lastSpecies = species;
        lastForm = form;
        lastLevel = level;
    }
    return exp;
}
