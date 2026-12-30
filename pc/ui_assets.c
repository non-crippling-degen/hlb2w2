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
#include "ui_layout.h"
#include <SDL3/SDL.h>
#include <math.h>

// A sprite's two files, its tiles and its colours, out of one of the game's archives
typedef struct {
    void *charFile, *paletteFile;
    NNSG2dCharacterData *chars;
    NNSG2dPaletteData *palette;
} Sprite;

static bool OpenSprite(Sprite *sprite, u32 arc, u32 charId, u32 paletteId, bool compressed) {
    sprite->charFile = GFL_G2DIOReadOBJNCGR(arc, charId, compressed, &sprite->chars, HEAPID_USER);
    sprite->paletteFile = GFL_G2DIOReadNCLR(arc, paletteId, &sprite->palette, HEAPID_USER);
    return sprite->charFile && sprite->paletteFile;
}

static void CloseSprite(Sprite *sprite) {
    if (sprite->paletteFile)
        GFL_HeapFree(sprite->paletteFile);
    if (sprite->charFile)
        GFL_HeapFree(sprite->charFile);
}

// 4-bit tiles, across of them a row and rows of pixels high, as the port's 16-bit pixels: colour 0 is nothing
static void DecodeTiles(const u8 *tiles, const u16 *colors, u32 across, u32 rows, u16 *out, u32 stride) {
    for (u32 y = 0; y < rows; y++, out += stride)
        for (u32 x = 0; x < across * 8; x++) {
            const u8 pair = tiles[((y / 8) * across + x / 8) * 32 + (y & 7) * 4 + (x & 7) / 2];
            const u32 index = (pair >> ((x & 1) * 4)) & 15;
            out[x] = index ? colors[index] | 0x8000 : 0;
        }
}

void PcUi_DecodeIconTiles(const u8 *tiles, const u16 *colors, u32 rows, u16 *out, u32 stride) {
    DecodeTiles(tiles, colors, 4, rows, out, stride);
}

// The part of a picture that is not empty; no size if none is
static SDL_Rect Shown(const u16 *pixels, u32 width, u32 height, u32 stride) {
    int left = (int)width, top = (int)height, right = 0, bottom = 0;
    for (int y = 0; y < (int)height; y++)
        for (int x = 0; x < (int)width; x++) {
            if (!pixels[y * (int)stride + x])
                continue;
            left = SDL_min(left, x);
            top = SDL_min(top, y);
            right = SDL_max(right, x + 1);
            bottom = SDL_max(bottom, y + 1);
        }
    return right ? (SDL_Rect){ left, top, right - left, bottom - top } : (SDL_Rect){ 0 };
}

// A picture into one of the port's own, its corner at (x, y)
static void Blit(u32 base, u32 baseWidth, u32 x, u32 y, const u16 *pixels, u32 width, u32 height, u32 stride) {
    u16 *to = (u16 *)(PcUiTextures + base) + y * baseWidth + x;
    for (u32 row = 0; row < height; row++)
        SDL_memcpy(to + row * baseWidth, pixels + row * stride, width * sizeof(u16));
}

// Draws the part shown of a picture that stands in the atlas with its corner at (u, v)
static void AtlasQuad(u32 u, u32 v, SDL_Rect shown, float x, float y, float width, float height) {
    PcUi_Quad(x, y, width, height, -0.45f, 1, 1, 1, PcUi_FontTexture(), (float)(u + shown.x), (float)(v + shown.y),
              (float)shown.w, (float)shown.h);
}

enum { BADGE_WIDTH = 64, BADGE_HEIGHT = 32 };
typedef struct {
    u16 pixels[BADGE_WIDTH * BADGE_HEIGHT];
    u32 type, language, width, height;
    SDL_Rect shown;
    bool loaded;
} TypeBadge;

static void LoadTypeBadge(TypeBadge *badge, u32 type, u32 language) {
    SDL_zerop(badge);
    badge->type = type;
    badge->language = language;
    badge->loaded = true;
    Sprite sprite;
    if (OpenSprite(&sprite, getUINarcIdx(), AppMenuCommon_GetTypeIconCharFile(type),
                   AppMenuCommon_GetTypeIconPaletteFile(), false) &&
        sprite.chars->szByte >= 256) {
        if (language < 6)
            PokedexInfo_LoadNativeTypeCharacters(type, language, sprite.chars->pRawData);
        const u32 across = sprite.chars->W == 0xffff ? 4 : sprite.chars->W;
        const u32 down = sprite.chars->H == 0xffff ? 2 : sprite.chars->H;
        if (across <= BADGE_WIDTH / 8 && down <= BADGE_HEIGHT / 8 && across * down * 32 <= sprite.chars->szByte) {
            badge->width = across * 8;
            badge->height = down * 8;
            const u16 *colors =
                (const u16 *)sprite.palette->pRawData + AppMenuCommon_GetTypeIconPaletteIndex(type) * 16;
            DecodeTiles(sprite.chars->pRawData, colors, across, badge->height, badge->pixels, BADGE_WIDTH);
            badge->shown = Shown(badge->pixels, badge->width, badge->height, BADGE_WIDTH);
        }
    }
    CloseSprite(&sprite);
}

static void DrawTypeBadge(u32 type, u32 slot, u32 language, PcUiRect box, bool centered) {
    static TypeBadge badges[16];
    if (type >= 18 || slot >= SDL_arraysize(badges))
        return;
    TypeBadge *badge = &badges[slot];
    if (!badge->loaded || badge->type != type || badge->language != language)
        LoadTypeBadge(badge, type, language);
    const SDL_Rect shown = badge->shown;
    if (!shown.w)
        return;
    // Eight places of 64 by 32, and in the lower half of each, which a badge of the game's leaves free, eight more
    const u32 column = (slot % 4) * BADGE_WIDTH, row = 224 - (slot % 8 / 4) * 32 + (slot / 8) * 16;
    Blit(PC_UI_ATLAS_BASE, PC_UI_ATLAS_WIDTH, column, row, badge->pixels, badge->width, badge->height, BADGE_WIDTH);
    const float scale = SDL_min(box.width / shown.w, box.height / shown.h);
    if (centered) {
        box.x += (box.width - shown.w * scale) * 0.5f;
        box.y += (box.height - shown.h * scale) * 0.5f;
    }
    AtlasQuad(column, row, shown, box.x, box.y, shown.w * scale, shown.h * scale);
}

void PcUi_TypeBadge(u32 type, u32 slot, u32 language, float x, float y, float width, float height) {
    DrawTypeBadge(type, slot, language, (PcUiRect){ x, y, width, height }, false);
}

void PcUi_CenteredTypeBadge(u32 type, u32 slot, u32 language, float x, float y, float width, float height) {
    DrawTypeBadge(type, slot, language, (PcUiRect){ x, y, width, height }, true);
}

// The two signs of the battle's gauges, one tile across and two down
enum { SIGN_WIDTH = 8, SIGN_HEIGHT = 16, SIGNS_ROW = 160 };
typedef struct {
    u16 pixels[SIGN_WIDTH * SIGN_HEIGHT];
    SDL_Rect shown;
} Sign;

static void LoadSigns(Sign signs[2]) {
    Sprite sprite;
    if (OpenSprite(&sprite, ARCID_BTLV, 0x1b2, BtlvGauge_PaletteFile(), false) && sprite.chars->szByte >= 0x400 &&
        sprite.palette->szByte >= 32) {
        for (u32 i = 0; i < 2; i++) {
            // BtlvGauge_DrawSex takes two consecutive tiles per mark from this sheet.
            const u8 *tiles = (const u8 *)sprite.chars->pRawData + 0x380 + i * 64;
            DecodeTiles(tiles, sprite.palette->pRawData, SIGN_WIDTH / 8, SIGN_HEIGHT, signs[i].pixels, SIGN_WIDTH);
            signs[i].shown = Shown(signs[i].pixels, SIGN_WIDTH, SIGN_HEIGHT, SIGN_WIDTH);
        }
    }
    CloseSprite(&sprite);
}

void PcUi_BattleGender(u32 sex, float x, float y, float height) {
    static Sign signs[2];
    static bool loaded;
    if (sex >= SDL_arraysize(signs))
        return;
    if (!loaded) {
        LoadSigns(signs);
        loaded = true;
    }
    const SDL_Rect shown = signs[sex].shown;
    if (!shown.w)
        return;
    Blit(PC_UI_ATLAS_BASE, PC_UI_ATLAS_WIDTH, sex * SIGN_WIDTH, SIGNS_ROW, signs[sex].pixels, SIGN_WIDTH, SIGN_HEIGHT,
         SIGN_WIDTH);
    AtlasQuad(sex * SIGN_WIDTH, SIGNS_ROW, shown, x, y, shown.w * (height / shown.h), height);
}

// An icon of 32 by 32, in one of eight places of the atlas
static void ArchiveIcon(u32 arc, u32 charId, u32 paletteId, u32 paletteIndex, u32 slot, float x, float y, float size) {
    enum { SIDE = 32, ICONS_ROW = 128 };
    typedef struct {
        u32 arc, charId, paletteId, paletteIndex;
    } Key;
    static struct {
        Key key;
        bool loaded;
        u16 pixels[SIDE * SIDE];
    } icons[8];
    if (slot >= SDL_arraysize(icons))
        return;
    const Key key = { arc, charId, paletteId, paletteIndex };
    if (!icons[slot].loaded || SDL_memcmp(&icons[slot].key, &key, sizeof(key))) {
        SDL_zero(icons[slot]);
        icons[slot].key = key;
        icons[slot].loaded = true;
        Sprite sprite;
        if (OpenSprite(&sprite, arc, charId, paletteId, false) && sprite.chars->szByte >= 512 &&
            sprite.palette->szByte >= (paletteIndex + 1) * 32)
            PcUi_DecodeIconTiles(sprite.chars->pRawData, (const u16 *)sprite.palette->pRawData + paletteIndex * 16,
                                 SIDE, icons[slot].pixels, SIDE);
        CloseSprite(&sprite);
    }
    Blit(PC_UI_ATLAS_BASE, PC_UI_ATLAS_WIDTH, slot * SIDE, ICONS_ROW, icons[slot].pixels, SIDE, SIDE, SIDE);
    AtlasQuad(slot * SIDE, ICONS_ROW, (SDL_Rect){ 0, 0, SIDE, SIDE }, x, y, size, size);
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
        u32 species, form, sex;
        bool rare, egg;
        SDL_Rect shown;
    } picture;
    if (picture.species != species || picture.form != form || picture.sex != sex || picture.rare != rare || picture.egg != egg) {
        const u32 arc = GetPokemonGraphicsARCID();
        SDL_zero(picture);
        picture.species = species;
        picture.form = form;
        picture.sex = sex;
        picture.rare = rare;
        picture.egg = egg;
        Sprite sprite;
        if (OpenSprite(&sprite, arc,
                       GetPokemonSingleCellCharacterDataNo(arc, species, form, sex, rare, POKEGRA_DIR_FRONT, egg),
                       GetPokemonPaletteDataNo(arc, species, form, sex, rare, POKEGRA_DIR_FRONT, egg), true) &&
            sprite.chars->szByte >= SIDE * SIDE / 2 && sprite.palette->szByte >= 32) {
            PokeGra_CellCharsToImage(sprite.chars, HEAPID_USER);
            DecodeTiles(sprite.chars->pRawData, sprite.palette->pRawData, SIDE / 8, SIDE, picture.pixels, STORED);
            picture.shown = Shown(picture.pixels, SIDE, SIDE, STORED);
        }
        CloseSprite(&sprite);
    }
    if (!picture.shown.w)
        return false;
    Blit(PC_UI_PICTURE_BASE, PC_UI_PICTURE_SIDE, 0, 0, picture.pixels, STORED, STORED, STORED);
    *shown = picture.shown;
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
        scale = SDL_clamp(floorf(room / SDL_max(width, height)), 2.0f, 4.0f);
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
