#include "ability_banner.h"
#include "battle/btl_pokeparam.h"
#include "battle/btlv.h"
#include "constants/arc.h"
#include "constants/pokemon.h"
#include "constants/text_banks.h"
#include "gfl/heap.h"
#include "gfl/msg.h"
#include "pml/poke_party.h"
#include "ui_assets.h"
#include "ui_components.h"
#include "ui_motion.h"
#include "ui_space.h"

enum { WIDTH = 372, HEIGHT = 58, LEAN = 26, PLATE = 74, TAG_HEIGHT = 22, FOE_TOP = 216, ICON = 64, ICON_SLOT = 6 };

static float Lerp(float from, float to, float amount) {
    return from + (to - from) * amount;
}

// The left end of a piece at a height of the banner. The banner reads from its Pokémon's side: at is given from there, and
// the foe's is the other way round. Both lean the same way, as all the port's diagonals do, and every piece on one slant.
static float Across(bool foe, float left, float at, float width, float height) {
    return (foe ? left + WIDTH - at - width - LEAN : left + at) + LEAN * (1 - height / HEIGHT);
}

static void Band(bool foe, float left, float top, float at, float y, float width, float height, float depth, u32 color, float alpha) {
    PcUi_Slant(Across(foe, left, at, width, y + height), top + y, width, height, LEAN * height / HEIGHT, depth, color, alpha);
}

static void DrawBanner(Font *font, MsgData *names, u32 side, const BtlvNativeAbility *popup, float top) {
    static u8 banners[2];
    const bool foe = side != 0;
    // A second ability of the same side comes up as a banner of its own
    const unsigned part = popup->ability | (unsigned)GetMonID(popup->mon) << 16;
    const float plate = PcUi_Shown(&banners[side], part, 0, 120), ribbon = PcUi_Shown(&banners[side], part | 1u << 24, 50, 170);
    const float words = PcUi_Shown(&banners[side], part | 2u << 24, 130, 150), gleam = PcUi_Shown(&banners[side], part | 3u << 24, 200, 340);
    const PokeTypePair types = GetPokeType(popup->mon);
    const u32 first = PcUi_TypeColor(PokeTypePair_GetType1(types)), second = PcUi_TypeColor(PokeTypePair_GetType2(types));
    const u32 ground = PcUi_Mix(PC_UI_CANVAS, first, 0.16f);
    const float left = foe ? 1268 - WIDTH : 12, away = foe ? 1.0f : -1.0f;
    // The ribbon, drawn out from behind the plate: a dark ground tinted by the type, a line of the type under it and three
    // slashes at its end, further apart as they go
    const float length = Lerp(PLATE, WIDTH - LEAN - 44, ribbon), from = 30;
    Band(foe, left, top, from, 8, length - from, HEIGHT - 8, -0.40f, ground, 0.95f * ribbon);
    Band(foe, left, top, from, 8, length - from, 2, -0.41f, PcUi_Mix(first, PC_UI_PURE_WHITE, 0.45f), 0.8f * ribbon);
    Band(foe, left, top, from, HEIGHT - 5, length - from, 5, -0.41f, second, ribbon);
    for (int i = 0; i < 3; i++)
        Band(foe, left, top, length + 5 + i * (9 + 3 * i), 8, 7 - 2 * i, HEIGHT - 8, -0.40f, i & 1 ? second : first, ribbon * (0.95f - 0.25f * i));
    // A gleam that runs along it once
    if (gleam > 0 && gleam < 1)
        Band(foe, left, top, Lerp(PLATE, length - 30, gleam), 10, 26, HEIGHT - 15, -0.415f, PC_UI_PURE_WHITE, 0.30f * (1 - gleam));
    PcUiMotion motion = PcUi_MotionBegin();
    // The plate: the first type's colour with the second's down its inner edge, lighter in its upper half
    Band(foe, left, top, 0, 0, PLATE, HEIGHT, -0.42f, PC_UI_BORDER, 1);
    Band(foe, left, top, 3, 2, PLATE - 6, HEIGHT - 4, -0.425f, first, 1);
    Band(foe, left, top, PLATE - 13, 2, 10, HEIGHT - 4, -0.43f, second, 1);
    Band(foe, left, top, 3, 2, PLATE - 16, HEIGHT * 0.45f, -0.435f, PC_UI_PURE_WHITE, 0.16f);
    // The Pokémon stands on the plate and out over its top, and hops as the banner opens
    const float hop = PcUi_ReducedMotion() ? 0 : SDL_sinf(ribbon * SDL_PI_F) * 7;
    PcUi_PokemonIcon(BattleMon_GetViewSrcData(popup->mon), ICON_SLOT + side, Across(foe, left, (PLATE - ICON) / 2.0f, ICON, HEIGHT / 2.0f), top - 17 - hop, ICON);
    PcUi_MotionEnd(motion, away * (1 - plate) * 48, 0, plate);

    motion = PcUi_MotionBegin();
    u16 text[64];
    // Whose it is, on a tag over the ribbon's top edge; what it is, large
    PokeParty_GetParam(BattleMon_GetViewSrcData(popup->mon), PKM_PARAM_NICKNAME_RAW, text);
    const float tag = SDL_min(PcUi_RoleTextWidth(font, text, PC_UI_TEXT_CAPTION) + 28, 200.0f), tagAt = PLATE + 6, tagTop = -5;
    Band(foe, left, top, tagAt, tagTop, tag, TAG_HEIGHT, -0.46f, PcUi_Mix(first, PC_UI_PURE_BLACK, 0.55f), 1);
    PcUi_BoxText(font, text, (PcUiRect){ Across(foe, left, tagAt, tag, tagTop + TAG_HEIGHT / 2.0f), top + tagTop, tag, TAG_HEIGHT }, 8, PC_UI_PURE_WHITE, PC_UI_TEXT_CAPTION);
    GFL_MsgDataLoadRawStr(names, popup->ability, text, SDL_arraysize(text));
    const float nameTop = tagTop + TAG_HEIGHT, nameHeight = HEIGHT - 5 - nameTop, room = WIDTH - LEAN - 44 - PLATE - 16;
    PcUi_BoxText(font, text, (PcUiRect){ Across(foe, left, PLATE + 8, room, nameTop + nameHeight / 2), top + nameTop, room, nameHeight }, 0, PC_UI_PURE_WHITE, PC_UI_TEXT_CARD_TITLE);
    PcUi_MotionEnd(motion, away * (1 - words) * 16, 0, words);
}

void PcAbilityBanner_Draw(Font *font, float bottom) {
    static MsgData *names;
    if (!names)
        names = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, TEXT_BANK_ABILITY_NAMES, HEAPID_SYSTEM);
    for (u32 side = 0; side < 2; side++) {
        BtlvNativeAbility popup;
        if (!BtlvScu_GetNativeAbility(side, &popup) || !popup.mon)
            continue;
        const PcUiAnchor before = PcUiSpace_Anchor(side ? PC_UI_ANCHOR_TOP_RIGHT : PC_UI_ANCHOR_BOTTOM_LEFT);
        DrawBanner(font, names, side, &popup, side ? FOE_TOP : bottom - PC_UI_SPACE_SM - HEIGHT);
        PcUiSpace_Anchor(before);
    }
}
