#include "types.h"
#include "app/pokedex_common.h"
#include "app/pokedex_detail.h"
#include "app/pokedex_info.h"
#include "app/pokedex_list.h"
#include "app/pokedex_search_engine.h"
#include "app/townmap/townmap_data.h"
#include "constants/arc.h"
#include "constants/text_banks.h"
#include "dex_media.h"
#include "dex_ui.h"
#include "field/townmap_util.h"
#include "field/zone.h"
#include "gfl/arc_util.h"
#include "gfl/heap.h"
#include "gfl/key.h"
#include "gfl/msg.h"
#include "gfl/sound.h"
#include "gx_backend.h"
#include "pml/personal.h"
#include "pml/poke_graphic.h"
#include "pml/species_names.h"
#include "save/medal_box.h"
#include "save/pokedex_savedata.h"
#include "save/save_control.h"
#include "settings.h"
#include "system/game_data.h"
#include "system/gf_font.h"
#include "ui_assets.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_frame.h"
#include "ui_input.h"
#include "ui_motion.h"
#include "ui_widgets.h"
#include <SDL3/SDL.h>
#include <stdlib.h>

// The form-name chain used by pokedex_detail_form.c and pokedex_info.c.
enum { DEX_FORM_NAME_ARC = 97 };
// The controls of this screen's own, shared by its pages. The three options of the Forms page stay together.
enum {
    DEX_SEARCH,
    DEX_FILTERS,
    DEX_LANGUAGE,
    DEX_WAVE,
    DEX_ANIMATION,
    DEX_BACK_VIEW,
    DEX_COMPARE,
    DEX_MAP,
    DEX_HABITATS,
    DEX_AREA_PAGE,
    DEX_RESET_FILTERS
};
// The standard's panel (pc/UI_DESIGN.md, section 13). The search and the way into the filters stand in the header,
// between the heading and the counters. The left column holds two parts side by side:
// the list, and the stage where the Pokémon or the map stands. The right column holds the tabs over two panels.
// What stands on the stage and in the right column keeps the measures it was laid out with, 53 and 130 further
// right; the drawing origin puts it in place.
enum {
    DEX_TOP = 150,
    DEX_BOTTOM = 632,
    DEX_LIST_X = 64,
    DEX_LIST_WIDTH = 304,
    DEX_LIST_TOP = 102,
    DEX_LIST_ROWS = 9,
    DEX_ROW_HEIGHT = 51,
    DEX_STAGE_X = 376,
    DEX_STAGE_WIDTH = 312,
    DEX_STAGE_SHIFT = -53,
    DEX_INFO_SHIFT = -130,
    DEX_UPPER_HEIGHT = 270
};
// The map: 256 by 168 of the game's pixels at 1.2, in the middle of the stage
#define DEX_MAP_SCALE 1.2f
static const PcUiRect mapRect = { 378.4f, 220, 256 * DEX_MAP_SCALE, 168 * DEX_MAP_SCALE };
// The game's numbers for the languages of an entry, in the order L goes round them; after them stands English
static const u8 languageIds[] = { 1, 3, 5, 4, 7, 8 };
enum { DEX_ENGLISH = SDL_arraysize(languageIds) };

// What one opening of the screen holds: CurrentState starts it afresh
static struct DexView {
    PcDexTab tab;
    char search[48];
    u16 results[649];
    u32 resultCount, selected;
    bool filtersOpen, backView, animationPlaying, compareForms, showWave;
    u32 language, season, areaPage;
    Uint16 pendingKeys, previousKeys, previousPad;
    PcUiRepeat repeat;
} view;
// The game's list that the screen was opened for, which also owns the controls
static const u16 *sourceList;
static u16 browseList[649], dexNumbers[650];
static u32 browseCount, seenCount, caughtCount;
static PokedexSearchCriteria criteria, draftCriteria;
static u32 filterRow;
static bool searching, backRequested;
static SDL_Window *textWindow;

// What is known of the species in hand, gathered by LoadDetails
static u16 detailsSpecies;
static struct {
    u32 form, sex, rare;
} variants[112];
static u32 variantCount, variantIndex;
static u16 areaZones[85];
static u32 areaCount;
static float cryWave[192], cryDuration;
static Uint64 cryStarted;
static u32 cryHandle;
static bool cryOwned;

// What is read from the game once and freed when the screen closes. The first three are the chosen language's.
enum { BANK_NAMES, BANK_CATEGORIES, BANK_ENTRIES, BANK_FORMS, BANK_PLACES, BANK_COUNT };
static MsgData *banks[BANK_COUNT];
static u16 *formNameTable;
static u32 loadedLanguage = 0xff;
// Neither these banks nor the species' names are held in memory, so asking for a message reads the file twice: the last
// ones asked for are kept, more than a frame shows. Emptied whenever a bank is freed.
static struct {
    MsgData *bank;
    u32 id;
    u16 words[256];
} kept[32];
static u32 nextKept;
static void *townmap;
static PokedexHabitatListParam *habitatList;
// The Town Map's places, read with it: where each stands on the screen, its zone and whether it is on the map as the
// game now is, none of which changes while the Pokédex is open. The colour is the species' and set by ComposeMap.
static struct {
    float x, y;
    u16 zone;
    bool visible;
    u32 color;
} places[TOWNMAP_PLACE_COUNT];
// The map with the areas lit, put together again when the species, the season or what is shown changes
static u16 mapPicture[PC_UI_PICTURE_SIDE * PC_UI_PICTURE_SIDE];
static bool mapComposed;
static u16 mapPlace = TOWNMAP_PLACE_NONE;
static bool habitatsMode;
static bool areaPaged; // whether the area's list, as last drawn, has another page to turn to

static const u16 *Message(MsgData *bank, u32 id) {
    for (u32 i = 0; i < SDL_arraysize(kept); i++)
        if (kept[i].bank == bank && kept[i].id == id)
            return kept[i].words;
    const u32 slot = nextKept++ % SDL_arraysize(kept);
    kept[slot].bank = bank;
    kept[slot].id = id;
    GFL_MsgDataLoadRawStr(bank, id, kept[slot].words, SDL_arraysize(kept[slot].words));
    return kept[slot].words;
}

static void LoadBank(u32 bank, u32 file) {
    banks[bank] = GFL_MsgSysLoadData(FALSE, ARCID_SYSTEM_MESSAGE, file, HEAPID_USER);
}

static void FreeBank(u32 bank) {
    if (banks[bank])
        GFL_MsgDataFree(banks[bank]);
    banks[bank] = NULL;
    SDL_zeroa(kept);
}

static void StopCry(void) {
    if (cryOwned) {
        PokeVoice_Release(cryHandle);
        cryOwned = false;
    }
}

static void EndSearch(void) {
    searching = false;
    if (textWindow)
        SDL_StopTextInput(textWindow);
}

static void BeginSearch(SDL_Window *window) {
    searching = true;
    if (window)
        SDL_StartTextInput(window);
}

static void Hit(PcUiRect rect, PcUiActionKind kind, int value) {
    PcUi_Control((PcUiShape){ .rect = rect }, (PcUiAction){ kind, value });
}

// ---- The list ----

// By name or number; a species not seen matches no words
static bool MatchesSearch(const PokedexNativeListState *state, u16 species) {
    if (!view.search[0])
        return true;
    if (!PokeDex_IsSeen(state->pokedex, species))
        return false;
    u16 wide[32];
    char name[32], number[16];
    GFL_MsgDataLoadRawStr(g_PMLSpeciesNamesResident, species, wide, SDL_arraysize(wide));
    u32 length = 0;
    for (; length + 1 < sizeof(name) && wide[length] && wide[length] != 0xffff; length++)
        name[length] = wide[length] < 128 ? (char)wide[length] : '?';
    name[length] = 0;
    SDL_snprintf(number, sizeof(number), "%03u", dexNumbers[species]);
    return SDL_strcasestr(name, view.search) || SDL_strstr(number, view.search);
}

// The list as searched and filtered, with the cursor on the species it was on if that is still listed
static void FilterResults(const PokedexNativeListState *state) {
    const u16 old =
        view.selected < view.resultCount ? view.results[view.selected] : PokeDex_GetLastSpecies(state->pokedex);
    const u16 *source = browseList;
    u32 total = browseCount;
    u16 *filtered = NULL;
    // Only an order or a filter needs the game's search
    if (criteria.order ||
        (criteria.initial & criteria.type1 & criteria.type2 & criteria.color & criteria.shape) != 0xff) {
        u16 count = 0;
        PokedexSearchEngine *engine = PokedexSearchEngine_Create(state->pokedex, &criteria, HEAPID_USER);
        while (!PokedexSearchEngine_Step(engine, HEAPID_USER, &count, &filtered)) {
        }
        PokedexSearchEngine_Free(engine);
        source = filtered;
        total = count;
    }
    view.resultCount = view.selected = 0;
    for (u32 i = 0; i < total && view.resultCount < SDL_arraysize(view.results); i++) {
        if (!MatchesSearch(state, source[i]))
            continue;
        if (source[i] == old)
            view.selected = view.resultCount;
        view.results[view.resultCount++] = source[i];
    }
    if (filtered)
        GFL_HeapFree(filtered);
    detailsSpecies = 0;
}

// Every species of the chosen dex with its number, up to the last one seen. Unova's leaves out what has no number
// there until it is seen.
static void BuildBrowseList(const PokedexNativeListState *state) {
    u16 *list;
    const u32 count = PokedexSearchEngine_LoadList(criteria.regional, HEAPID_USER, &list);
    u16 *regional = criteria.regional ? PML_PersonalLoadRegionalDexTable(HEAPID_USER, NULL) : NULL;
    u32 listed = 0;
    browseCount = seenCount = caughtCount = 0;
    SDL_zero(dexNumbers);
    for (u32 i = 0; i < count && i < SDL_arraysize(browseList); i++) {
        const u16 species = list[i];
        const bool seen = PokeDex_IsSeen(state->pokedex, species);
        dexNumbers[species] = regional ? regional[species] : species;
        seenCount += seen;
        caughtCount += PokeDex_IsCaught(state->pokedex, species);
        if (dexNumbers[species] || seen) {
            browseList[listed++] = species;
            if (seen)
                browseCount = listed;
        }
    }
    if (regional)
        GFL_HeapFree(regional);
    GFL_HeapFree(list);
    FilterResults(state);
}

static bool Listed(PokedexNativeListState *state) {
    return PokedexList_GetNativeState(state) && state->count;
}

// The game's list, with the view started afresh if it is another opening's
static bool CurrentState(PokedexNativeListState *state) {
    if (!Listed(state))
        return false;
    if (sourceList != state->species) {
        sourceList = state->species;
        view = (struct DexView){ .tab = PC_DEX_ENTRY,
                                 .language = DEX_ENGLISH,
                                 .previousKeys = PC_UI_KEYS_CARRIED,
                                 .previousPad = PC_UI_KEYS_CARRIED,
                                 .repeat = { .previous = PC_UI_KEYS_CARRIED } };
        PokedexCommon_InitCriteria(state->pokedex, &criteria);
        BuildBrowseList(state);
    }
    return true;
}

static void ChangeSelection(int direction) {
    StopCry();
    if (view.resultCount > 1)
        PcUi_Sound(PC_UI_SOUND_MOVE);
    // Round its ends, from the last to the first and back
    if (view.resultCount)
        view.selected = (view.selected + view.resultCount + direction) % view.resultCount;
}

// ---- The species in hand ----

// Whether a species of that sex ratio has the sex: 0 male, 1 female, 2 none
static bool SexExists(u32 ratio, u32 sex) {
    return ratio == 255 ? sex == 2 : ratio == 0 ? sex == 0 : ratio == 254 ? sex == 1 : sex != 2;
}

// Lists an appearance once. A species with several forms shows each form's colours once, whatever its sex.
static void AddVariant(u32 forms, u32 form, u32 rare, u32 sex) {
    for (u32 i = 0; i < variantCount; i++)
        if (variants[i].form == form && variants[i].rare == rare && (forms > 1 || variants[i].sex == sex))
            return;
    if (variantCount < SDL_arraysize(variants)) {
        variants[variantCount].form = form;
        variants[variantCount].rare = rare;
        variants[variantCount++].sex = sex;
    }
}

// The appearances seen, the one the dex shows first
static void LoadVariants(const PokedexNativeListState *state, u16 species) {
    u32 sex = 0, rare = 0, form = 0;
    PokeDex_GetShownSexRareForm(state->pokedex, species, &sex, &rare, &form, HEAPID_USER);
    const u32 forms = getNumberOfForms(species);
    AddVariant(forms, form, rare, sex);
    const u32 ratio = PML_PersonalGetParamSingle(species, 0, PERSONAL_SEX_RATIO);
    for (form = 0; form < forms; form++)
        for (rare = 0; rare < 2; rare++)
            for (sex = 0; sex < 3; sex++)
                if (SexExists(ratio, sex) && PokeDex_HasSeenVariant(state->pokedex, species, sex, rare, form))
                    AddVariant(forms, form, rare, sex);
}

static void LoadDetails(const PokedexNativeListState *state, u16 species) {
    if (detailsSpecies == species)
        return;
    detailsSpecies = species;
    if (view.language < DEX_ENGLISH &&
        (species > 493 || !PokeDex_HasLanguage(state->pokedex, species, languageIds[view.language])))
        view.language = DEX_ENGLISH;
    StopCry();
    mapComposed = false;
    SDL_zero(cryWave);
    cryDuration = 0;
    variantCount = variantIndex = view.areaPage = areaCount = 0;
    if (!PokeDex_IsSeen(state->pokedex, species))
        return;
    PokedexList_SetNativeSpecies(species);
    LoadVariants(state, species);
    u8 kinds[SDL_arraysize(areaZones)];
    areaCount = PokedexDetailMap_GetNativeHabitats(species, view.season, areaZones, kinds, SDL_arraysize(areaZones));
}

static void PlayCry(const PokedexNativeListState *state) {
    if (view.selected >= view.resultCount)
        return;
    const u16 species = view.results[view.selected];
    if (!PokeDex_IsSeen(state->pokedex, species))
        return;
    LoadDetails(state, species);
    StopCry();
    cryHandle = PokeVoice_Play(species, variants[variantIndex].form, 64, 0, 0, 0, 0, NULL);
    cryOwned = true;
    cryStarted = SDL_GetTicksNS();
    const u32 count = PokeVoice_GetSampleCount(cryHandle);
    const s8 *samples = PokeVoice_GetSamples(cryHandle);
    cryDuration = count * 32768.0f / PokeVoice_GetSampleRate(cryHandle) / PokeVoice_GetSpeed(cryHandle);
    // The wave is each column's peak
    const u32 columns = SDL_arraysize(cryWave);
    for (u32 column = 0; column < columns; column++) {
        cryWave[column] = 0;
        for (u32 i = column * count / columns; samples && i < (column + 1) * count / columns; i++)
            cryWave[column] = SDL_max(cryWave[column], abs(samples[i]) / 128.0f);
    }
    view.showWave = true;
    if (SDL_getenv("POKEBW2_TRACE_DEX"))
        SDL_Log("Pokédex cry: species=%u form=%u samples=%u playing=%d", species, variants[variantIndex].form,
                PokeVoice_GetSampleCount(cryHandle), PokeVoice_IsPlaying(cryHandle));
}

static void ToggleWave(void) {
    view.showWave = !view.showWave;
    if (view.tab != PC_DEX_AREA)
        PcUi_Sound(PC_UI_SOUND_CHOOSE);
}

// A square picture into the icons' part of the atlas; stride is the pixels from one of its rows to the next
static void ToAtlas(u32 u, u32 v, const u16 *pixels, u32 side, u32 stride) {
    u16 *atlas = (u16 *)(PcUiTextures + PC_UI_ATLAS_BASE);
    for (u32 y = 0; y < side; y++)
        SDL_memcpy(atlas + (v + y) * PC_UI_ATLAS_WIDTH + u, pixels + y * stride, side * sizeof(u16));
}

// The front picture standing on the stage, over its reflection
static void DrawStill(const PokedexNativeListState *state, u16 species) {
    SDL_Rect shown;
    if (!PokeDex_IsSeen(state->pokedex, species) ||
        !PcUi_LoadPokemonFront(species, variants[variantIndex].form, variants[variantIndex].sex,
                               variants[variantIndex].rare, &shown))
        return;
    // Copied to the atlas: the list's icons and the map use the screen's own picture
    ToAtlas(0, 128, (const u16 *)(PcUiTextures + PC_UI_PICTURE_BASE), 96, PC_UI_PICTURE_SIDE);
    float width = 170, height = width * shown.h / shown.w;
    if (height > 190) {
        height = 190;
        width = height * shown.w / shown.h;
    }
    const float left = 585 - width / 2, floor = 473, reflection = height * 0.35f;
    const u32 first = PcGx.vertex_count;
    PcUi_Quad(left, floor, width, reflection, -0.39f, 0.75f, 0.75f, 0.75f, PcUi_FontTexture(), shown.x,
              128 + shown.y + shown.h, shown.w, -(float)shown.h);
    for (u32 i = first; i < PcGx.vertex_count; i++) {
        const float y = (1 - PcGx.vertices[i].clip[1]) * PC_UI_HEIGHT / 2;
        PcGx.vertices[i].color[3] = SDL_clamp(0.3f * (1 - (y - floor) / reflection), 0.0f, 0.3f);
    }
    PcUi_Quad(left, floor - height, width, height, -0.4f, 1, 1, 1, PcUi_FontTexture(), shown.x, 128 + shown.y, shown.w,
              shown.h);
}

// ---- The footprint ----

// The original cell puts the two halves of a footprint together from separate character rows
static void ComposeFootprint(const NNSG2dCellData *cell, u32 mapping, const NNSG2dCharacterData *chars,
                             const u16 *colors, u16 *out) {
    const u8 *tiles = chars->pRawData;
    for (u16 i = 0; i < cell->numOAMAttrs; i++) {
        GXOamAttr oam;
        NNS_G2dCopyCellAsOamAttr(cell, i, &oam);
        const GXOamShape shape = (GXOamShape)(oam.attr0 | ((u32)oam.attr1 << 16));
        const int width = NNS_G2dGetOamSizeX(&shape), height = NNS_G2dGetOamSizeY(&shape);
        // The piece's signed place, about the middle of the 16 by 16
        const int left = ((oam.attr1 & 511) ^ 256) - 256 + 8, top = ((oam.attr0 & 255) ^ 128) - 128 + 8;
        const u32 base = (oam.attr2 & 1023) * (32u << mapping);
        for (int y = SDL_max(top, 0); y < SDL_min(top + height, 16); y++) {
            for (int x = SDL_max(left, 0); x < SDL_min(left + width, 16); x++) {
                const int sx = oam.attr1 & 0x1000 ? left + width - 1 - x : x - left;
                const int sy = oam.attr1 & 0x2000 ? top + height - 1 - y : y - top;
                const u32 offset = base + ((sy / 8) * (width / 8) + sx / 8) * 32 + (sy & 7) * 4 + (sx & 7) / 2;
                const u32 index = offset < chars->szByte ? (tiles[offset] >> ((sx & 1) * 4)) & 15 : 0;
                if (index)
                    out[y * 16 + x] = colors[index] | 0x8000;
            }
        }
    }
}

const u16 *PcDexUi_Footprint(u16 species, u32 form) {
    static u16 pixels[16 * 16], keptSpecies;
    static u32 keptForm;
    if (keptSpecies == species && keptForm == form)
        return pixels;
    keptSpecies = species;
    keptForm = form;
    SDL_zero(pixels);
    PokedexNativeFootprintResources resources;
    NNSG2dCharacterData *chars;
    NNSG2dCellDataBank *cells;
    NNSG2dPaletteData *palette;
    PokedexInfo_GetNativeFootprintResources(species, form, &resources);
    void *files[] = { GFL_G2DIOReadOBJNCGR(resources.charArc, resources.charFile, TRUE, &chars, HEAPID_USER),
                      GFL_G2DIOReadNCER(resources.sharedArc, resources.cellFile, FALSE, &cells, HEAPID_USER),
                      GFL_G2DIOReadNCLR(resources.sharedArc, resources.paletteFile, &palette, HEAPID_USER) };
    if (files[0] && files[1] && files[2]) {
        const NNSG2dCellData *cell = NNS_G2dGetCellDataByIdx(cells, 0);
        if (cell)
            ComposeFootprint(cell, cells->mappingMode, chars, palette->pRawData, pixels);
    }
    for (u32 i = 0; i < SDL_arraysize(files); i++)
        if (files[i])
            GFL_HeapFree(files[i]);
    return pixels;
}

// ---- The Entry page ----

static void ChangeLanguage(const PokedexNativeListState *state) {
    if (!view.resultCount)
        return;
    const u16 species = view.results[view.selected];
    for (u32 i = 1; i <= DEX_ENGLISH + 1; i++) {
        const u32 next = (view.language + i) % (DEX_ENGLISH + 1);
        if (next == DEX_ENGLISH ||
            (species <= 493 && PokeDex_HasLanguage(state->pokedex, species, languageIds[next]))) {
            // With English alone there is nothing to change to
            PcUi_Sound(next != view.language ? PC_UI_SOUND_CHOOSE : PC_UI_SOUND_REFUSE);
            view.language = next;
            return;
        }
    }
}

static void LoadLanguage(void) {
    if (loadedLanguage == view.language)
        return;
    u16 files[3];
    PokedexInfo_GetNativeLanguageBanks(view.language, &files[BANK_NAMES], &files[BANK_CATEGORIES],
                                       &files[BANK_ENTRIES]);
    for (u32 bank = BANK_NAMES; bank <= BANK_ENTRIES; bank++) {
        FreeBank(bank);
        LoadBank(bank, files[bank]);
    }
    loadedLanguage = view.language;
}

static void DrawWave(Font *font) {
    if (!view.showWave)
        return;
    const float elapsed = SDL_min(cryDuration ? (SDL_GetTicksNS() - cryStarted) / 1000000000.0f : 0, cryDuration);
    for (u32 i = 0; i < SDL_arraysize(cryWave); i++) {
        const float amplitude = SDL_max(1.0f, cryWave[i] * 32);
        const bool passed = cryDuration > 0 && i / 192.0f <= elapsed / cryDuration;
        PcUi_Solid(441 + i * 1.5f, 551 - amplitude / 2, 1, amplitude,
                   passed ? PcUi_Category()->second : PC_UI_INK_MUTED, 1);
    }
    char text[64];
    SDL_snprintf(text, sizeof(text), "Cry %.2f / %.2f s", elapsed, cryDuration);
    PcUi_RoleLabel(font, text, 477, 570, 757, 600, PC_UI_MUTED, PC_UI_TEXT_STAT_LABEL);
}

static void EntryStage(const PokedexNativeListState *state, u16 species) {
    DrawStill(state, species);
    DrawWave(state->font);
}

static void DrawFootprint(u16 species, u32 form) {
    ToAtlas(128, 224, PcDexUi_Footprint(species, form), 16, 16);
    PcUi_Quad(1188, 293, 48, 48, -0.45f, 1, 1, 1, PcUi_FontTexture(), 128, 224, 16, 16);
}

// Height and weight, known once caught. Units have a column of their own, so their length cannot shift the numbers.
static void DrawMeasurements(Font *font, u16 species, u32 form, bool caught) {
    const struct {
        const char *label, *unit;
        u32 param;
        float left;
    } measures[] = { { "Height", "m", PERSONAL_HEIGHT, 855 }, { "Weight", "kg", PERSONAL_WEIGHT, 1055 } };
    const float baseline = 391;
    for (u32 i = 0; i < SDL_arraysize(measures); i++) {
        const u32 tenths = PML_PersonalGetParamSingle(species, form, measures[i].param);
        const float left = measures[i].left;
        char number[16] = "???";
        if (caught)
            SDL_snprintf(number, sizeof(number), "%u.%u", tenths / 10, tenths % 10);
        PcUi_RoleLabel(font, measures[i].label, left + 23, baseline - 18, left + 98, 408, PC_UI_INK,
                       PC_UI_TEXT_STAT_LABEL);
        const PcUiTextFit fit = PcUi_FitLabel(font, number, PC_UI_TEXT_VALUE, 58);
        PcUi_RightLabel(font, number, left + 93, baseline - PC_UI_FONT_BASELINE * fit.scale, left + 151, 408, PC_UI_INK,
                        PC_UI_TEXT_VALUE);
        PcUi_RoleLabel(font, measures[i].unit, left + 161, baseline - 18, left + 192, 408, PC_UI_INK,
                       PC_UI_TEXT_STAT_LABEL);
    }
}

static void EntryPanel(const PokedexNativeListState *state, u16 species) {
    static const char *const languages[] = { "JA", "FR", "DE", "IT", "ES", "KO", "EN" };
    Font *font = state->font;
    const PcUiRect box = { 1134, 165, 106, 33 };
    Hit(box, PC_UI_ACTION_CUSTOM, DEX_LANGUAGE);
    PcUi_RoleLabel(font, languages[view.language], box.x + 36, box.y + 4, box.x + 86, box.y + box.height,
                   PcUi_Category()->second, PC_UI_TEXT_LABEL);
    PcUi_RoleLabel(font, "L:", box.x, box.y + 4, box.x + 36, box.y + box.height, PC_UI_INK_MUTED, PC_UI_TEXT_LABEL);
    const bool caught = PokeDex_IsCaught(state->pokedex, species);
    const u32 form = variants[variantIndex].form;
    PcUi_RoleText(font, Message(banks[BANK_CATEGORIES], caught ? species : 0), 850, 252, 1248, 294, PC_UI_INK,
                  PC_UI_TEXT_VALUE);
    if (caught) {
        const u32 type = PML_PersonalGetParamSingle(species, form, PERSONAL_TYPE_1);
        PcUi_TypeBadge(type, 0, view.language, 850, 297, 132, 40);
        const u32 type2 = PML_PersonalGetParamSingle(species, form, PERSONAL_TYPE_2);
        if (type != type2)
            PcUi_TypeBadge(type2, 1, view.language, 990, 297, 132, 40);
        DrawFootprint(species, form);
    }
    DrawMeasurements(font, species, form, caught);
    PcUi_RoleParagraph(font, Message(banks[BANK_ENTRIES], caught ? species : 0), 853, 445, 1238, 613, PC_UI_WHITE,
                       PC_UI_TEXT_BODY);
}

// ---- The Area page ----

static void LoadMap(const PokedexNativeListState *state) {
    if (townmap)
        return;
    townmap = TownMapData_Load(HEAPID_USER);
    habitatList = GFL_HeapAllocate(HEAPID_USER, sizeof(*habitatList), FALSE, __FILE__, __LINE__);
    SDL_memset(habitatList, 0, sizeof(*habitatList));
    habitatList->gameData = state->gameData;
    PokedexCommon_BuildHabitatList(SaveControl_GetPokedexHabitatSave(GameData_GetSaveControl(state->gameData)),
                                   habitatList, FALSE);
    for (u16 place = 0; place < TOWNMAP_PLACE_COUNT; place++) {
        const u16 flag = TownMapData_GetParam(townmap, place, TOWNMAP_PARAM_FLAG);
        places[place].x = mapRect.x + TownMapData_GetParam(townmap, place, TOWNMAP_PARAM_X) * DEX_MAP_SCALE;
        places[place].y = mapRect.y + TownMapData_GetParam(townmap, place, TOWNMAP_PARAM_Y) * DEX_MAP_SCALE;
        places[place].zone = TownMapData_GetParam(townmap, place, TOWNMAP_PARAM_ZONE);
        places[place].visible = flag == TOWNMAP_NO_FLAG || TownMap_CheckFlag(state->gameData, flag);
    }
}

static void GoToPlace(u16 place) {
    mapPlace = place;
    view.areaPage = 0;
}

static void PickMapPlace(float x, float y) {
    if (!townmap)
        return;
    float nearest = 24 * 24;
    u16 picked = TOWNMAP_PLACE_NONE;
    for (u16 place = 0; place < TOWNMAP_PLACE_COUNT; place++) {
        const float dx = places[place].x - x, dy = places[place].y - y;
        if (dx * dx + dy * dy < nearest && places[place].visible) {
            nearest = dx * dx + dy * dy;
            picked = place;
        }
    }
    GoToPlace(picked);
}

static void NextMapPlace(void) {
    for (u32 i = 1; i <= TOWNMAP_PLACE_COUNT; i++) {
        const u16 place = mapPlace == TOWNMAP_PLACE_NONE ? i - 1 : (mapPlace + i) % TOWNMAP_PLACE_COUNT;
        if (!places[place].visible)
            continue;
        if (mapPlace != place)
            PcUi_Sound(PC_UI_SOUND_MOVE);
        GoToPlace(place);
        return;
    }
}

static void TurnAreaPage(void) {
    if (areaPaged && (habitatsMode || areaCount > 5))
        PcUi_Sound(PC_UI_SOUND_PAGE);
    if (habitatsMode)
        view.areaPage++;
    else if (areaCount > 5)
        view.areaPage = (view.areaPage + 1) % ((areaCount + 4) / 5);
}

static void ToggleHabitats(void) {
    habitatsMode = !habitatsMode;
    mapComposed = false;
    PcUi_Sound(PC_UI_SOUND_CHOOSE);
}

static void AreaTurn(int direction) {
    // For a species not seen, the season shows only with the habitat list
    if (variantCount || habitatsMode)
        PcUi_Sound(PC_UI_SOUND_MOVE);
    view.season = (view.season + 4 + direction) % 4;
    detailsSpecies = 0;
}

static void AreaPress(Uint16 pressed) {
    if ((pressed & PAD_BUTTON_Y) && townmap)
        NextMapPlace();
    if (pressed & PAD_BUTTON_SELECT) {
        view.areaPage++;
        if (areaPaged)
            PcUi_Sound(PC_UI_SOUND_PAGE);
    }
}

// A place's colour and whether its area is lit: where the species lives, or with the habitat list how complete it is
static bool MapPlaceColor(u16 zone, u32 *color) {
    bool found = false;
    for (u32 i = 0; i < areaCount; i++)
        found |= areaZones[i] == zone;
    *color = found ? PcUi_Category()->second : PC_UI_MUTED;
    if (!habitatsMode)
        return found;
    found = false;
    for (u32 i = 0; i < habitatList->count; i++) {
        if (habitatList->areas[i].zone == zone) {
            found = true;
            *color = habitatList->areas[i].complete ? PC_UI_SUCCESS : PC_UI_WARNING;
        }
    }
    return found;
}

// Only the areas with a place on the map as it is now stay listed. Then the places get their colours, and the lit ones
// are tinted on a copy of the map, in their order.
static void ComposeMap(const u16 *map) {
    u32 listed = 0;
    for (u32 i = 0; i < areaCount; i++) {
        for (u16 place = 0; place < TOWNMAP_PLACE_COUNT; place++) {
            if (places[place].zone == areaZones[i] && places[place].visible) {
                areaZones[listed++] = areaZones[i];
                break;
            }
        }
    }
    areaCount = listed;
    if (map)
        SDL_memcpy(mapPicture, map, sizeof(mapPicture));
    for (u16 place = 0; place < TOWNMAP_PLACE_COUNT; place++) {
        if (places[place].visible && MapPlaceColor(places[place].zone, &places[place].color) && map)
            PcDexMedia_HighlightArea(mapPicture, TownMapData_GetParam(townmap, place, TOWNMAP_PARAM_AREA_ANIM),
                                     TownMapData_GetParam(townmap, place, TOWNMAP_PARAM_AREA_X),
                                     TownMapData_GetParam(townmap, place, TOWNMAP_PARAM_AREA_Y), places[place].color);
    }
    // A map that could not be read is tried again
    mapComposed = map != NULL;
}

static void DrawMapPlaces(void) {
    for (u16 place = 0; place < TOWNMAP_PLACE_COUNT; place++) {
        if (!places[place].visible)
            continue;
        const float x = places[place].x, y = places[place].y;
        PcUi_Solid(x - 2, y - 2, 4, 4, places[place].color, 1);
        if (place == mapPlace) {
            PcUi_Solid(x - 7, y - 7, 14, 2, PC_UI_PURE_WHITE, 1);
            PcUi_Solid(x - 7, y + 5, 14, 2, PC_UI_PURE_WHITE, 1);
            PcUi_Solid(x - 7, y - 5, 2, 10, PC_UI_PURE_WHITE, 1);
            PcUi_Solid(x + 5, y - 5, 2, 10, PC_UI_PURE_WHITE, 1);
        }
    }
}

static void DrawMapWords(Font *font) {
    const float right = DEX_STAGE_X + DEX_STAGE_WIDTH;
    if (mapPlace != TOWNMAP_PLACE_NONE)
        PcUi_RoleCenteredText(font, Message(banks[BANK_PLACES], ZoneData_GetPlaceNameID(places[mapPlace].zone)),
                              DEX_STAGE_X, 513, right, 545, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    else
        PcUi_RoleCenteredLabel(font, "Click a location", DEX_STAGE_X, 513, right, 545, PC_UI_MUTED, PC_UI_TEXT_BODY);
    PcUi_RoleLabel(font, PcUi_Hint("{Y}:"), 407, 548, 435, 577, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_LABEL);
    PcUi_RoleLabel(font, "Next location", 439, 548, 680, 577, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_LABEL);
    PcUi_RoleLabel(font, "H:", 407, 580, 435, 609, PcUi_Category()->second, PC_UI_TEXT_LABEL);
    PcUi_RoleLabel(font, habitatsMode ? "Species habitats" : "Habitat completion", 439, 580, 680, 609,
                   PcUi_Category()->second, PC_UI_TEXT_LABEL);
}

static void AreaStage(const PokedexNativeListState *state, u16 species) {
    (void)species;
    // The map keeps its own place
    PcUi_Origin(0, 0);
    LoadMap(state);
    const u16 *map = PcDexMedia_Map();
    if (!mapComposed)
        ComposeMap(map);
    if (map) {
        SDL_memcpy(PcUiTextures + PC_UI_PICTURE_BASE, mapPicture, sizeof(mapPicture));
        PcUi_Quad(mapRect.x, mapRect.y, mapRect.width, mapRect.height, -0.4f, 1, 1, 1, PcUi_PictureTexture(), 0, 0, 256,
                  168);
    }
    Hit(mapRect, PC_UI_ACTION_CUSTOM, DEX_MAP);
    Hit((PcUiRect){ 407, 548, 273, 29 }, PC_UI_ACTION_KEY, PAD_BUTTON_Y);
    Hit((PcUiRect){ 407, 580, 273, 29 }, PC_UI_ACTION_CUSTOM, DEX_HABITATS);
    PcUi_RoleCenteredLabel(state->font, "UNOVA HABITATS", DEX_STAGE_X, 171, DEX_STAGE_X + DEX_STAGE_WIDTH, 208,
                           PC_UI_DEFAULT_COLOR, PC_UI_TEXT_VALUE);
    DrawMapPlaces();
    DrawMapWords(state->font);
}

// One habitat's species of the season, four to a page, and how far it is completed
static void DrawHabitatArea(const PokedexNativeListState *state, const PokedexHabitatArea *area) {
    Font *font = state->font;
    u32 seen = 0, caught = 0, total = 0;
    for (u32 i = 0; i < SDL_arraysize(area->species) && area->species[i].species; i++) {
        const u16 species = area->species[i].species;
        bool present = false;
        for (u32 kind = 0; kind < 3; kind++)
            present |= area->species[i].present[view.season][kind] != 0;
        if (!present)
            continue;
        if (total >= view.areaPage * 4 && total < view.areaPage * 4 + 4) {
            const u32 row = total - view.areaPage * 4;
            const float y = 450 + row * 28, bottom = 483 + row * 28;
            if (PokeDex_IsSeen(state->pokedex, species)) {
                PcUi_RoleText(font, Message(g_PMLSpeciesNamesResident, species), 850, y, 1238, bottom,
                              PokeDex_IsCaught(state->pokedex, species) ? PC_UI_SUCCESS : PC_UI_WHITE, PC_UI_TEXT_BODY);
            } else
                PcUi_RoleLabel(font, "?????", 850, y, 1238, bottom, PC_UI_MUTED, PC_UI_TEXT_BODY);
        }
        total++;
        seen += PokeDex_IsSeen(state->pokedex, species);
        caught += PokeDex_IsCaught(state->pokedex, species);
    }
    if (view.areaPage * 4 >= total)
        view.areaPage = 0;
    areaPaged = total > 4;
    char text[96];
    SDL_snprintf(text, sizeof(text), "Seen %u/%u   Caught %u/%u", seen, total, caught, total);
    PcUi_RoleLabel(font, text, 850, 572, 1238, 605, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_LABEL);
    SDL_snprintf(text, sizeof(text), "%s  Page %u/%u", area->complete ? "Complete" : "In progress", view.areaPage + 1,
                 SDL_max(1u, (total + 3) / 4));
    PcUi_RoleLabel(font, text, 850, 602, 1210, 630, area->complete ? PC_UI_SUCCESS : PcUi_Category()->second,
                   PC_UI_TEXT_STAT_LABEL);
}

static void DrawHabitatList(const PokedexNativeListState *state) {
    Font *font = state->font;
    if (!PokeDex_IsHabitatListEnabled(state->pokedex)) {
        PcUi_RoleLabel(font, "Habitat list not yet unlocked.", 850, 449, 1238, 490, PC_UI_DEFAULT_COLOR,
                       PC_UI_TEXT_BODY);
        return;
    }
    const u16 zone = mapPlace == TOWNMAP_PLACE_NONE ? 0xffff : places[mapPlace].zone;
    for (u32 i = 0; habitatList && i < habitatList->count; i++) {
        if (habitatList->areas[i].zone == zone) {
            DrawHabitatArea(state, &habitatList->areas[i]);
            return;
        }
    }
    PcUi_RoleLabel(font, "Choose a visited habitat", 850, 449, 1238, 490, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
    PcUi_RoleLabel(font, "on the map.", 850, 482, 1238, 523, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
}

// The places the species lives in this season, five to a page
static void DrawAreaNames(Font *font) {
    if (!areaCount) {
        static const struct {
            const char *words;
            float top, bottom;
        } unknown[] = { { "Area unknown.", 449, 490 },
                        { "No wild habitat recorded", 490, 530 },
                        { "for this season.", 518, 558 } };
        for (u32 i = 0; i < SDL_arraysize(unknown); i++)
            PcUi_RoleLabel(font, unknown[i].words, 850, unknown[i].top, 1238, unknown[i].bottom, PC_UI_DEFAULT_COLOR,
                           PC_UI_TEXT_VALUE);
        return;
    }
    for (u32 row = 0; row < 5 && view.areaPage * 5 + row < areaCount; row++) {
        const u16 *name = Message(banks[BANK_PLACES], ZoneData_GetPlaceNameID(areaZones[view.areaPage * 5 + row]));
        PcUi_RoleText(font, name, 850, 449 + row * 26, 1238, 480 + row * 26, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_VALUE);
    }
    if (areaCount > 5) {
        char text[64];
        SDL_snprintf(text, sizeof(text), "%u / %u  Click for next page", view.areaPage + 1, (areaCount + 4) / 5);
        PcUi_RoleLabel(font, text, 850, 592, 1210, 623, PC_UI_MUTED, PC_UI_TEXT_VALUE);
    }
}

static void AreaPanel(const PokedexNativeListState *state, u16 species) {
    (void)species;
    static const char *const seasons[] = { "SPRING", "SUMMER", "AUTUMN", "WINTER" };
    Font *font = state->font;
    Hit((PcUiRect){ 850, 445, 388, 185 }, PC_UI_ACTION_CUSTOM, DEX_AREA_PAGE);
    areaPaged = !habitatsMode && areaCount > 5;
    PcUi_RoleLabel(font, "HABITAT", 850, 257, 1248, 292, PC_UI_INK, PC_UI_TEXT_VALUE);
    PcUi_RoleLabel(font, seasons[view.season], 850, 302, 1248, 338, PC_UI_INK, PC_UI_TEXT_VALUE);
    PcUi_RoleLabel(font, "Left / Right: change season", 870, 366, 1248, 402, PC_UI_INK, PC_UI_TEXT_LABEL);
    if (habitatsMode)
        DrawHabitatList(state);
    else
        DrawAreaNames(font);
}

// ---- The Forms page ----

// Animation, view and comparison, by key or by click
static void ToggleOption(int option) {
    if (option == DEX_ANIMATION) {
        view.animationPlaying = !view.animationPlaying;
        PcDexMedia_Play(view.animationPlaying);
    } else if (option == DEX_BACK_VIEW)
        view.backView = !view.backView;
    else
        view.compareForms = variantCount > 1 && !view.compareForms;
    if (variantCount)
        PcUi_Sound(option == DEX_COMPARE && variantCount == 1 ? PC_UI_SOUND_REFUSE : PC_UI_SOUND_CHOOSE);
}

static void FormsTurn(int direction) {
    if (!variantCount)
        return;
    StopCry();
    if (variantCount > 1)
        PcUi_Sound(PC_UI_SOUND_MOVE);
    variantIndex = (variantIndex + variantCount + direction) % variantCount;
}

static void SetMediaPokemon(unsigned slot, u16 species, u32 variant, u32 personality) {
    PcDexMedia_SetPokemon(slot, species, variants[variant].form, variants[variant].sex, variants[variant].rare,
                          personality, false, view.backView);
}

static void FormsStage(const PokedexNativeListState *state, u16 species) {
    if (!PokeDex_IsSeen(state->pokedex, species))
        return;
    const u32 personality = PokeDex_GetSpindaPersonality(state->pokedex, 0);
    const bool compare = view.compareForms && variantCount > 1;
    SetMediaPokemon(0, species, variantIndex, personality);
    if (compare)
        SetMediaPokemon(1, species, (variantIndex + 1) % variantCount, personality);
    PcDexMedia_Update();
    PcDexMedia_DrawPokemon(0, view.compareForms ? 513 : 585, 473, view.compareForms ? 120 : 170, 190);
    if (compare)
        PcDexMedia_DrawPokemon(1, 661, 473, 120, 190);
}

// Three options, a row each: the key, what it does and how it stands, in the row that takes the click
static void DrawOptions(Font *font) {
    const struct {
        const char *key, *name, *value;
        float indent;
        bool usable;
    } options[] = { { "Space", "Animation", view.animationPlaying ? "Playing" : "Paused", 12, true },
                    { "V", "View", view.backView ? "Back" : "Front", 34, true },
                    { "C", "Compare",
                      variantCount < 2    ? "N/A"
                      : view.compareForms ? "On"
                                          : "Off",
                      34, variantCount > 1 } };
    for (u32 i = 0; i < SDL_arraysize(options); i++) {
        const PcUiRect row = PcUi_RowRect((PcUiRect){ 850, 295, 398, 38 }, 38, i);
        PcUi_Control(
            (PcUiShape){ .rect = row },
            (PcUiAction){ options[i].usable ? PC_UI_ACTION_CUSTOM : PC_UI_ACTION_NONE, DEX_ANIMATION + (int)i });
        const float top = row.y + 5, bottom = top + 31;
        PcUi_RoleLabel(font, options[i].key, row.x + options[i].indent, top, row.x + 80, bottom, PC_UI_INK,
                       PC_UI_TEXT_LABEL);
        PcUi_RoleLabel(font, options[i].name, row.x + 96, top, row.x + 265, bottom, PC_UI_INK, PC_UI_TEXT_LABEL);
        PcUi_RoleLabel(font, options[i].value, row.x + 280, top, row.x + 390, bottom,
                       options[i].usable ? PcUi_Category()->second : PC_UI_INK_MUTED, PC_UI_TEXT_LABEL);
    }
}

// A row of the appearance list: the form's name where the species has forms, else the sex and colours
static void DrawVariantRow(Font *font, u16 species, u32 i, float y) {
    const u32 color = i == variantIndex ? PcUi_Category()->second : PC_UI_WHITE;
    char text[96];
    if (getNumberOfForms(species) <= 1) {
        const char *sex = variants[i].sex == 0 ? "Male" : variants[i].sex == 1 ? "Female" : "Genderless";
        SDL_snprintf(text, sizeof(text), "%s%s  %s", i == variantIndex ? "> " : "  ", sex,
                     variants[i].rare ? "Shiny" : "Normal");
        PcUi_RoleLabel(font, text, 850, y, 1238, y + 34, color, PC_UI_TEXT_VALUE);
        return;
    }
    PcUi_RoleLabel(font, i == variantIndex ? ">" : "", 850, y, 872, y + 34, PcUi_Category()->second, PC_UI_TEXT_LABEL);
    // The original messages call every Unown letter "One form"; identify the visible glyph too.
    if (species == 201) {
        SDL_snprintf(text, sizeof(text), "Form %c", "ABCDEFGHIJKLMNOPQRSTUVWXYZ!?"[variants[i].form]);
        PcUi_RoleLabel(font, text, 874, y, 1162, y + 34, color, PC_UI_TEXT_LABEL);
    } else {
        u16 message = species;
        for (u32 form = 0; form < variants[i].form && message; form++)
            message = formNameTable[message];
        PcUi_RoleText(font, Message(banks[BANK_FORMS], message), 874, y, 1162, y + 34, color, PC_UI_TEXT_LABEL);
    }
    if (variants[i].rare)
        PcUi_RoleLabel(font, "Shiny", 1168, y, 1240, y + 34, PC_UI_WARNING, PC_UI_TEXT_CAPTION);
}

static void FormsPanel(const PokedexNativeListState *state, u16 species) {
    Font *font = state->font;
    if (!banks[BANK_FORMS]) {
        LoadBank(BANK_FORMS, TEXT_BANK_POKEDEX_DETAIL_FORM);
        formNameTable = GFL_ArcSysReadHeapNew(DEX_FORM_NAME_ARC, 0, HEAPID_USER);
    }
    char text[64];
    SDL_snprintf(text, sizeof(text), "APPEARANCE %u / %u", variantIndex + 1, variantCount);
    PcUi_RoleLabel(font, text, 850, 257, 1248, 294, PC_UI_INK, PC_UI_TEXT_BODY);
    DrawOptions(font);
    PcUi_RoleLabel(font, "Left / Right: appearance", 850, 594, 1218, 624, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_LABEL);
    const u32 first = variantIndex / 5 * 5;
    for (u32 row = 0; row < 5 && first + row < variantCount; row++) {
        const PcUiRect rect = PcUi_RowRect((PcUiRect){ 850, 449, 398, 26 }, 26, row);
        Hit(rect, PC_UI_ACTION_MENU, (int)(first + row));
        DrawVariantRow(font, species, first + row, rect.y);
    }
}

// A page's controls of the game's and drawing
typedef struct {
    const char *label, *footer;
    // Left and right; NULL where they do nothing
    void (*turn)(int direction);
    // The game's buttons that are this page's alone, or NULL
    void (*press)(Uint16 pressed);
    void (*stage)(const PokedexNativeListState *state, u16 species);
    void (*panel)(const PokedexNativeListState *state, u16 species);
} DexPage;
static const DexPage pages[PC_DEX_TAB_COUNT] = {
    [PC_DEX_ENTRY] = { "ENTRY", "Tab: Page   /: Search   {X}: Filters", NULL, NULL, EntryStage, EntryPanel },
    [PC_DEX_AREA] = { "AREA", "{Y}: Location   H: Completion   {SELECT}: List page", AreaTurn, AreaPress, AreaStage,
                      AreaPanel },
    [PC_DEX_FORMS] = { "FORMS", "Tab: Page   /: Search   {X}: Filters", FormsTurn, NULL, FormsStage, FormsPanel },
};
// The keys of each page's own, and the control each works
static const struct {
    PcDexTab tab;
    SDL_Scancode key;
    int control;
} pageKeys[] = {
    { PC_DEX_ENTRY, SDL_SCANCODE_L, DEX_LANGUAGE },      { PC_DEX_ENTRY, SDL_SCANCODE_C, DEX_WAVE },
    { PC_DEX_AREA, SDL_SCANCODE_C, DEX_WAVE },           { PC_DEX_AREA, SDL_SCANCODE_H, DEX_HABITATS },
    { PC_DEX_FORMS, SDL_SCANCODE_SPACE, DEX_ANIMATION }, { PC_DEX_FORMS, SDL_SCANCODE_V, DEX_BACK_VIEW },
    { PC_DEX_FORMS, SDL_SCANCODE_C, DEX_COMPARE },
};

// ---- The filters ----

static const char *const dexNames[] = { "National", "Unova" };
static const char *const orderNames[] = { "Number",         "A to Z",        "Heavy to Light",
                                          "Light to Heavy", "Tall to Short", "Short to Tall" };
static const char *const typeNames[] = { "Normal",   "Fighting", "Flying", "Poison", "Ground", "Rock",
                                         "Bug",      "Ghost",    "Steel",  "Fire",   "Water",  "Grass",
                                         "Electric", "Psychic",  "Ice",    "Dragon", "Dark" };
static const char *const colorNames[] = { "Red",   "Blue",   "Yellow", "Green", "Black",
                                          "Brown", "Purple", "Gray",   "White", "Pink" };
static const char *const shapeNames[] = { "Head",
                                          "Serpentine",
                                          "Fins",
                                          "Arms",
                                          "Base",
                                          "Biped / Tail",
                                          "Head / Legs",
                                          "Quadruped",
                                          "Wings",
                                          "Tentacles",
                                          "Multiple bodies",
                                          "Biped",
                                          "Insect wings",
                                          "Insect body" };
// The rows: the value of the criteria each changes, how many it can take, and from the third on also "Any" (0xff)
static const struct {
    const char *label;
    const char *const *names; // NULL for letters
    size_t value;
    u8 count;
    float top;
} filters[] = {
    { "Pokédex", dexNames, offsetof(PokedexSearchCriteria, regional), 2, 258 },
    { "Order", orderNames, offsetof(PokedexSearchCriteria, order), 6, 300 },
    { "Initial", NULL, offsetof(PokedexSearchCriteria, initial), 26, 342 },
    { "Type 1", typeNames, offsetof(PokedexSearchCriteria, type1), 17, 384 },
    { "Type 2", typeNames, offsetof(PokedexSearchCriteria, type2), 17, 453 },
    { "Color", colorNames, offsetof(PokedexSearchCriteria, color), 10, 495 },
    { "Shape", shapeNames, offsetof(PokedexSearchCriteria, shape), 14, 537 },
};
enum { DEX_FILTER_COUNT = SDL_arraysize(filters) };

// The Pokédex row cannot be changed until the National Dex is had, and the cursor passes it by
static void MoveFilterRow(PokeDexSave *pokedex, int step) {
    filterRow = (filterRow + DEX_FILTER_COUNT + step) % DEX_FILTER_COUNT;
    if (!filterRow && !PokeDex_IsNationalObtained(pokedex))
        filterRow = step < 0 ? DEX_FILTER_COUNT - 1 : 1;
}

static void FirstFilterRow(PokeDexSave *pokedex) {
    filterRow = 0;
    MoveFilterRow(pokedex, 0);
}

static void OpenFilters(PokeDexSave *pokedex) {
    EndSearch();
    draftCriteria = criteria;
    FirstFilterRow(pokedex);
    view.filtersOpen = true;
    PcUi_Sound(PC_UI_SOUND_OPEN);
}

static void CloseFilters(void) {
    view.filtersOpen = false;
    PcUi_Sound(PC_UI_SOUND_CLOSE);
}

static void ResetFilters(PokeDexSave *pokedex) {
    PokedexCommon_InitCriteria(pokedex, &draftCriteria);
    FirstFilterRow(pokedex);
    PcUi_Sound(PC_UI_SOUND_CHOOSE);
}

static void ApplyFilters(const PokedexNativeListState *state) {
    criteria = draftCriteria;
    PokeDex_SetMode(state->pokedex, criteria.regional ? DEX_REGIONAL : DEX_NATIONAL);
    view.filtersOpen = false;
    BuildBrowseList(state);
    PcUi_Sound(PC_UI_SOUND_CHOOSE);
}

static void ChangeFilter(const PokedexNativeListState *state, int direction) {
    if (filterRow == 0 && !PokeDex_IsNationalObtained(state->pokedex))
        return;
    PcUi_Sound(PC_UI_SOUND_MOVE);
    u8 *chosen = (u8 *)&draftCriteria + filters[filterRow].value;
    const int first = filterRow < 2 ? 0 : -1, count = filters[filterRow].count;
    int value = (*chosen == 0xff ? -1 : *chosen) + direction;
    if (value >= count)
        value = first;
    if (value < first)
        value = count - 1;
    *chosen = value < 0 ? 0xff : (u8)value;
}

static void DrawFilterRow(Font *font, u32 row) {
    const u8 chosen = *((const u8 *)&draftCriteria + filters[row].value);
    const char letter[2] = { chosen < 26 ? 'A' + chosen : ' ', 0 };
    const char *value = chosen == 0xff ? "Any" : filters[row].names ? filters[row].names[chosen] : letter;
    // One line: its left part (the name and "<") steps the value back, its right part (the value and ">") on.
    // The words stand in the rectangles the clicks are taken in.
    const PcUiRect less = { 848, filters[row].top - 3, 182, 32 },
                   more = { less.x + less.width, less.y, 400 - less.width, 32 };
    Hit(less, PC_UI_ACTION_MARK, (int)(row * 2));
    Hit(more, PC_UI_ACTION_MARK, (int)(row * 2 + 1));
    const u32 color = row == filterRow ? PcUi_Category()->second : row < 4 ? PC_UI_INK : PC_UI_WHITE;
    const float top = less.y + 3, bottom = top + less.height;
    PcUi_RoleLabel(font, filters[row].label, less.x + 14, top, less.x + 152, bottom, color, PC_UI_TEXT_STAT_VALUE);
    PcUi_RoleLabel(font, "<", less.x + 160, top, less.x + 180, bottom, color, PC_UI_TEXT_STAT_VALUE);
    PcUi_RoleLabel(font, value, more.x + 4, top, more.x + 188, bottom, color, PC_UI_TEXT_STAT_VALUE);
    PcUi_RoleLabel(font, ">", more.x + 194, top, more.x + 214, bottom, color, PC_UI_TEXT_STAT_VALUE);
}

// Over the right column, in place of the pages
static void DrawFilters(Font *font, PokeDexSave *pokedex) {
    PcUi_Origin(DEX_INFO_SHIFT, 0);
    PcUi_RoleLabel(font, "FILTERS", 850, 171, 1245, 220, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_PANEL_TITLE);
    PcUi_RoleLabel(font, "Refine the recorded Pokémon", 850, 219, 1245, 247, PC_UI_INK, PC_UI_TEXT_LABEL);
    for (u32 row = 0; row < DEX_FILTER_COUNT; row++)
        DrawFilterRow(font, row);
    const PcUiRect reset = { 850, 590, 180, 35 }, apply = { 1105, 590, 135, 35 };
    Hit(reset, PC_UI_ACTION_CUSTOM, DEX_RESET_FILTERS);
    Hit(apply, PC_UI_ACTION_KEY, PAD_BUTTON_A);
    PcUi_RoleLabel(font, "R: Reset", reset.x, reset.y + 3, reset.x + reset.width, reset.y + reset.height, PC_UI_MUTED,
                   PC_UI_TEXT_BODY);
    PcUi_RoleLabel(font, PcUi_Hint("{A}: Apply"), apply.x, apply.y + 3, apply.x + apply.width, apply.y + apply.height,
                   PcUi_Category()->second, PC_UI_TEXT_BODY);
    if (!PokeDex_IsNationalObtained(pokedex))
        PcUi_RoleLabel(font, "National Dex locked", 463, 578, 773, 610, PC_UI_DEFAULT_COLOR, PC_UI_TEXT_LABEL);
}

// ---- Events ----

static unsigned ControlPhase(void) {
    return view.tab + (view.filtersOpen ? PC_DEX_TAB_COUNT : 0);
}

static void ChangeTab(int step) {
    view.tab = (view.tab + PC_DEX_TAB_COUNT + step) % PC_DEX_TAB_COUNT;
    PcUi_Sound(PC_UI_SOUND_PAGE);
}

static void FiltersPress(const PokedexNativeListState *state, Uint16 pressed, Uint16 direction) {
    if (pressed & PAD_BUTTON_B)
        CloseFilters();
    else if (pressed & PAD_BUTTON_A)
        ApplyFilters(state);
    else if (direction & (PAD_KEY_UP | PAD_KEY_DOWN)) {
        MoveFilterRow(state->pokedex, direction & PAD_KEY_UP ? -1 : 1);
        PcUi_Sound(PC_UI_SOUND_MOVE);
    } else if (direction)
        ChangeFilter(state, direction & PAD_KEY_LEFT ? -1 : 1);
}

// The list and its pages: gives back B where the game is to close the screen
static Uint16 ListPress(const PokedexNativeListState *state, Uint16 pressed, Uint16 direction) {
    if (pressed & PAD_BUTTON_X) {
        OpenFilters(state->pokedex);
        return 0;
    }
    if (pressed & PAD_BUTTON_START) {
        PcUi_Sound(PC_UI_SOUND_OPEN);
        BeginSearch(textWindow);
    }
    if (pressed & (PAD_BUTTON_L | PAD_BUTTON_R))
        ChangeTab(!(pressed & PAD_BUTTON_L) ? 1 : pressed & PAD_BUTTON_R ? 0 : -1);
    if (pressed & PAD_BUTTON_A)
        PlayCry(state);
    if (pages[view.tab].press)
        pages[view.tab].press(pressed);
    if (pressed & PAD_BUTTON_B) {
        if (view.tab != PC_DEX_ENTRY) {
            view.tab = PC_DEX_ENTRY;
            PcUi_Sound(PC_UI_SOUND_BACK);
        } else if (view.search[0]) {
            PcUi_Sound(PC_UI_SOUND_BACK);
            view.search[0] = 0;
            FilterResults(state);
        } else {
            StopCry();
            return PAD_BUTTON_B;
        }
    }
    // Nothing stands beside the list: left and right only change what the Area and Forms tabs show
    if (direction & (PAD_KEY_UP | PAD_KEY_DOWN))
        ChangeSelection(direction & PAD_KEY_UP ? -1 : 1);
    else if (direction && pages[view.tab].turn)
        pages[view.tab].turn(direction & PAD_KEY_LEFT ? -1 : 1);
    return 0;
}

Uint16 PcDexUi_FilterKeys(Uint16 keys) {
    PokedexNativeListState state;
    if (!CurrentState(&state))
        return keys;
    // Keep a quick press until a simulation tick consumes it, even if SDL also saw its release.
    keys |= view.pendingKeys;
    view.pendingKeys = 0;
    if (backRequested) {
        keys |= PAD_BUTTON_B;
        backRequested = false;
    }
    const Uint16 pressed = keys & ~view.previousKeys;
    view.previousKeys = keys;
    // One direction at a time, so that two held together are one move: up or down first, so that a stick held a
    // little to one side still moves the list
    Uint16 direction = PcUiRepeat_Read(&view.repeat, keys);
    if (direction & (PAD_KEY_UP | PAD_KEY_DOWN))
        direction &= PAD_KEY_UP | PAD_KEY_DOWN;
    direction &= (Uint16)-direction;
    const Uint16 pad = PcSettings_MenuGamepad(), padPressed = pad & ~view.previousPad;
    view.previousPad = pad;
    if (view.filtersOpen) {
        FiltersPress(&state, pressed, direction);
        return 0;
    }
    if (searching) {
        // A pad cannot type: its A or B ends the search, as Enter and Escape do. Only the pad's own buttons: a letter
        // bound to either one is typed.
        if (padPressed & (PAD_BUTTON_A | PAD_BUTTON_B)) {
            EndSearch();
            PcUi_Sound(PC_UI_SOUND_CLOSE);
        }
        return 0;
    }
    return ListPress(&state, pressed, direction);
}

// While the search is typed every key is its own
static void SearchKey(const PokedexNativeListState *state, SDL_Scancode key) {
    if (key == SDL_SCANCODE_BACKSPACE && view.search[0]) {
        // A whole character, however many bytes it is
        size_t length = SDL_strlen(view.search);
        do {
            length--;
        } while (length && ((unsigned char)view.search[length] & 0xc0) == 0x80);
        view.search[length] = 0;
        FilterResults(state);
    } else if (key == SDL_SCANCODE_ESCAPE || key == SDL_SCANCODE_RETURN) {
        EndSearch();
        PcUi_Sound(PC_UI_SOUND_CLOSE);
        view.previousKeys = PC_UI_KEYS_CARRIED;
    }
}

// What a control of the screen's own does, by key or by click. The search and the map are only clicked.
static void Work(const PokedexNativeListState *state, int control) {
    switch (control) {
    case DEX_FILTERS:
        OpenFilters(state->pokedex);
        break;
    case DEX_LANGUAGE:
        ChangeLanguage(state);
        break;
    case DEX_WAVE:
        ToggleWave();
        break;
    case DEX_ANIMATION:
    case DEX_BACK_VIEW:
    case DEX_COMPARE:
        ToggleOption(control);
        break;
    case DEX_HABITATS:
        ToggleHabitats();
        break;
    case DEX_AREA_PAGE:
        TurnAreaPage();
        break;
    case DEX_RESET_FILTERS:
        ResetFilters(state->pokedex);
        break;
    }
}

static bool HandleKey(const PokedexNativeListState *state, const SDL_Event *event) {
    const SDL_Scancode key = event->key.scancode;
    const bool fresh = !event->key.repeat;
    // One resolver for events and held keys alike (pc/ui_input.c)
    if (!searching && fresh)
        view.pendingKeys |= PcUi_MenuEventKey(event);
    if (view.filtersOpen) {
        if (key == SDL_SCANCODE_ESCAPE)
            CloseFilters();
        else if (key == SDL_SCANCODE_R && PcUi_KeyFree(key) && fresh)
            ResetFilters(state->pokedex);
        return true;
    }
    if (searching) {
        SearchKey(state, key);
        return true;
    }
    if (key == SDL_SCANCODE_ESCAPE) {
        backRequested = true;
        return true;
    }
    for (u32 i = 0; fresh && PcUi_KeyFree(key) && i < SDL_arraysize(pageKeys); i++) {
        if (pageKeys[i].tab == view.tab && pageKeys[i].key == key) {
            Work(state, pageKeys[i].control);
            return true;
        }
    }
    if (PcUi_HostShortcut(event, SDL_SCANCODE_TAB)) {
        ChangeTab(event->key.mod & SDL_KMOD_SHIFT ? -1 : 1);
        return true;
    }
    if ((key == SDL_SCANCODE_SLASH && PcUi_KeyFree(key)) ||
        (key == SDL_SCANCODE_F && (event->key.mod & SDL_KMOD_CTRL))) {
        BeginSearch(textWindow);
        PcUi_Sound(PC_UI_SOUND_OPEN);
        return true;
    }
    return false;
}

// A click on one of the game's buttons as the screen draws it
static void ClickKey(const PokedexNativeListState *state, int button) {
    if (view.filtersOpen) {
        if (button == PAD_BUTTON_A)
            ApplyFilters(state);
        if (button == PAD_BUTTON_B)
            CloseFilters();
    } else if (button == PAD_BUTTON_B)
        backRequested = true;
    else if (button == PAD_BUTTON_A)
        PlayCry(state);
    else if (button == PAD_KEY_UP || button == PAD_KEY_DOWN) {
        const int direction = button == PAD_KEY_UP ? -1 : 1;
        // The stage's arrows turn what the page shows, and on the Entry page the list
        if (pages[view.tab].turn)
            pages[view.tab].turn(direction);
        else
            ChangeSelection(direction);
    } else
        view.pendingKeys |= button;
}

static void ClickMap(PcVideo *video, const SDL_Event *event) {
    float x, y;
    const u16 before = mapPlace;
    if (PcVideo_PointerLogical(video, event->button.x, event->button.y, PC_UI_ANCHOR_FRAME, &x, &y))
        PickMapPlace(x, y);
    if (mapPlace != before)
        PcUi_Sound(PC_UI_SOUND_MOVE);
}

// A clicked row of a list: the list stops its cry and takes that row
static void Choose(u32 *chosen, u32 row, u32 count) {
    if (row >= count)
        return;
    StopCry();
    if (*chosen != row)
        PcUi_Sound(PC_UI_SOUND_MOVE);
    *chosen = row;
}

static void HandleClick(const PokedexNativeListState *state, PcVideo *video, const SDL_Event *event) {
    const PcUiAction action = PcUi_PointerAction(video, event, sourceList, ControlPhase());
    if (action.kind == PC_UI_ACTION_NONE)
        return;
    const bool wasSearching = searching;
    if (action.kind != PC_UI_ACTION_CUSTOM || action.value != DEX_SEARCH)
        EndSearch();
    switch (action.kind) {
    case PC_UI_ACTION_KEY:
        ClickKey(state, action.value);
        break;
    case PC_UI_ACTION_TAB:
        if (view.tab != (PcDexTab)action.value)
            PcUi_Sound(PC_UI_SOUND_PAGE);
        view.tab = action.value;
        break;
    case PC_UI_ACTION_ROW:
        Choose(&view.selected, action.value, view.resultCount);
        break;
    case PC_UI_ACTION_MENU:
        Choose(&variantIndex, action.value, variantCount);
        break;
    case PC_UI_ACTION_MARK:
        if (action.value / 2 || PokeDex_IsNationalObtained(state->pokedex)) {
            filterRow = action.value / 2;
            ChangeFilter(state, action.value % 2 ? 1 : -1);
        } else
            PcUi_Sound(PC_UI_SOUND_REFUSE);
        break;
    case PC_UI_ACTION_CUSTOM:
        if (action.value == DEX_SEARCH) {
            BeginSearch(video->window);
            if (!wasSearching)
                PcUi_Sound(PC_UI_SOUND_OPEN);
        } else if (action.value == DEX_MAP)
            ClickMap(video, event);
        else
            Work(state, action.value);
        break;
    default:
        break;
    }
}

bool PcDexUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    PokedexNativeListState state;
    if (!CurrentState(&state))
        return false;
    textWindow = video->window;
    if (event->type == SDL_EVENT_TEXT_INPUT && searching) {
        SDL_strlcat(view.search, event->text.text, sizeof(view.search));
        FilterResults(&state);
        return true;
    }
    if (event->type == SDL_EVENT_KEY_DOWN)
        return HandleKey(&state, event);
    if (event->type == SDL_EVENT_MOUSE_WHEEL) {
        const u16 key = PcUi_EventKey(event);
        if (key && view.filtersOpen) {
            MoveFilterRow(state.pokedex, key == PAD_KEY_UP ? -1 : 1);
            PcUi_Sound(PC_UI_SOUND_MOVE);
        } else if (key)
            ChangeSelection(key == PAD_KEY_UP ? -1 : 1);
        return true;
    }
    if (event->type == SDL_EVENT_MOUSE_BUTTON_DOWN && event->button.button == SDL_BUTTON_LEFT) {
        HandleClick(&state, video, event);
        return true;
    }
    return false;
}

bool PcDexUi_IsActive(void) {
    PokedexNativeListState state;
    return Listed(&state);
}

// ---- Drawing ----

static void Close(void) {
    StopCry();
    // Every frame outside the Pokédex comes here; the other screens' sprites in PcDexMedia go with it too
    PcDexMedia_Free();
    if (!sourceList)
        return;
    if (townmap)
        TownMapData_Free(townmap);
    if (habitatList)
        GFL_HeapFree(habitatList);
    townmap = NULL;
    habitatList = NULL;
    mapPlace = TOWNMAP_PLACE_NONE;
    habitatsMode = false;
    if (banks[BANK_FORMS])
        GFL_HeapFree(formNameTable);
    formNameTable = NULL;
    for (u32 bank = 0; bank < BANK_COUNT; bank++)
        FreeBank(bank);
    loadedLanguage = 0xff;
    sourceList = NULL;
    EndSearch();
}

// The panel with its footer, the search and filters in the header, and the three pages' tabs
static PcUiMenuFrame DrawFrame(Font *font) {
    char counter[48];
    SDL_snprintf(counter, sizeof(counter), "Seen %u   Caught %u", seenCount, caughtCount);
    const PcUiMenuFrame frame =
        PcUiFrame_Panel(font, "POKÉDEX", criteria.regional ? "UNOVA" : "NATIONAL", counter, PC_UI_CATEGORY_DEX, NULL);
    PcUiFrame_Footer(font, view.filtersOpen ? "Up/Down: Row   Left/Right: Value   {B}: Cancel" : pages[view.tab].footer,
                     view.filtersOpen ? "Apply" : "Cry", true, true);
    const PcUiRect searchBox = { frame.panel.x + 340, frame.panel.y + 7, 360, 34 };
    const PcUiRect filterButton = { searchBox.x + searchBox.width + PC_UI_SPACE_SM, searchBox.y, 120, 34 };
    PcUi_Plate(PC_MENU_ROW, searchBox.x, searchBox.y, searchBox.width, searchBox.height, searching);
    PcUi_RoleLabel(font, view.search[0] ? view.search : "Search Pokémon...", searchBox.x + 16, searchBox.y + 5,
                   searchBox.x + searchBox.width - 12, searchBox.y + searchBox.height,
                   searching || view.search[0] ? PC_UI_WHITE : PC_UI_MUTED, PC_UI_TEXT_LABEL);
    PcUi_Plate(PC_MENU_BUTTON, filterButton.x, filterButton.y, filterButton.width, filterButton.height,
               view.filtersOpen);
    PcUi_BoxLabel(font, "FILTERS", filterButton, PC_UI_SPACE_SM, PC_UI_WHITE, PC_UI_TEXT_BUTTON);
    for (u32 i = 0; i < PC_DEX_TAB_COUNT; i++) {
        const PcUiRect tab =
            PcUi_TabRect((PcUiRect){ frame.right.x, frame.content.y, frame.right.width, 0 }, PC_DEX_TAB_COUNT, i);
        PcUi_PlateControl(PC_MENU_TAB, tab, view.tab == i,
                          view.filtersOpen ? (PcUiAction){ 0 } : (PcUiAction){ PC_UI_ACTION_TAB, (int)i });
        PcUi_BoxLabel(font, pages[i].label, tab, PC_UI_SPACE_SM, view.tab == i ? PC_UI_WHITE : PC_UI_MUTED,
                      PC_UI_TEXT_TAB);
    }
    if (!view.filtersOpen) {
        PcUi_Control(PcUi_CutShape(searchBox, 6), (PcUiAction){ PC_UI_ACTION_CUSTOM, DEX_SEARCH });
        PcUi_Control(PcUi_CutShape(filterButton, 6), (PcUiAction){ PC_UI_ACTION_CUSTOM, DEX_FILTERS });
    }
    return frame;
}

// The list's small pictures, 32 across. A row of the list keeps its place among the nine as the list scrolls, so only
// the row that comes into view is read
static u16 iconSpecies[DEX_LIST_ROWS];
static u16 iconPixels[DEX_LIST_ROWS][32 * 32];

// Before the stage is drawn: a front picture is read into the screen's own picture, which the map also uses
static void LoadIcons(const PokedexNativeListState *state, u32 start) {
    const u16 *picture = (const u16 *)(PcUiTextures + PC_UI_PICTURE_BASE);
    for (u32 row = start; row < start + DEX_LIST_ROWS && row < view.resultCount; row++) {
        const u16 species = view.results[row];
        const u32 slot = row % DEX_LIST_ROWS;
        if (iconSpecies[slot] == species || !PokeDex_IsSeen(state->pokedex, species))
            continue;
        u32 sex, rare, form;
        PokeDex_GetShownSexRareForm(state->pokedex, species, &sex, &rare, &form, HEAPID_USER);
        SDL_zero(iconPixels[slot]);
        SDL_Rect shown;
        if (!PcUi_LoadPokemonFront(species, form, sex, rare, &shown)) {
            iconSpecies[slot] = 0;
            continue;
        }
        const u32 extent = SDL_max(shown.w, shown.h);
        const u32 width = SDL_max(1u, shown.w * 32 / extent), height = SDL_max(1u, shown.h * 32 / extent);
        for (u32 y = 0; y < height; y++)
            for (u32 x = 0; x < width; x++)
                iconPixels[slot][(y + (32 - height) / 2) * 32 + x + (32 - width) / 2] =
                    picture[(shown.y + y * shown.h / height) * PC_UI_PICTURE_SIDE + shown.x + x * shown.w / width];
        iconSpecies[slot] = species;
    }
}

static void DrawIcon(u32 slot, float x, float y) {
    const u32 tx = 96 + (slot % 4) * 32, ty = 128 + (slot / 4) * 32;
    ToAtlas(tx, ty, iconPixels[slot], 32, 32);
    PcUi_Quad(x, y, 48, 48, -0.45f, 1, 1, 1, PcUi_FontTexture(), tx, ty, 32, 32);
}

// Nine rows of 51 with gutters of 8. Picture, number, name.
static void DrawList(const PokedexNativeListState *state, u32 start) {
    Font *font = state->font;
    for (u32 row = 0; row < DEX_LIST_ROWS && start + row < view.resultCount; row++) {
        const u16 species = view.results[start + row];
        const PcUiRect rect = { DEX_LIST_X, DEX_LIST_TOP + 3 + row * (DEX_ROW_HEIGHT + PC_UI_SPACE_SM), DEX_LIST_WIDTH,
                                DEX_ROW_HEIGHT };
        PcUi_PlateControl(PC_MENU_ROW, rect, start + row == view.selected,
                          view.filtersOpen ? (PcUiAction){ 0 } : (PcUiAction){ PC_UI_ACTION_ROW, (int)(start + row) });
        const bool seen = PokeDex_IsSeen(state->pokedex, species);
        if (seen)
            DrawIcon((start + row) % DEX_LIST_ROWS, rect.x + 10, rect.y + 1);
        char number[16];
        SDL_snprintf(number, sizeof(number), "%03u", dexNumbers[species]);
        PcUi_RoleLabel(font, number, rect.x + 66, rect.y + 13, rect.x + 116, rect.y + rect.height, PC_UI_MUTED,
                       PC_UI_TEXT_LABEL);
        const float left = rect.x + 122, top = rect.y + 11, right = rect.x + rect.width - 10,
                    bottom = rect.y + rect.height;
        if (seen) {
            PcUi_RoleText(font, Message(g_PMLSpeciesNamesResident, species), left, top, right, bottom,
                          PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        } else
            PcUi_RoleLabel(font, "?????", left, top, right, bottom, PC_UI_MUTED, PC_UI_TEXT_BODY);
    }
}

// The arrows at the stage's sides, to the Pokémon before and after, and the Pokémon itself for its cry. On the Area
// page the map stands there, and the arrows are only their hit areas.
static void DrawStageControls(PcUiRect stage) {
    for (int side = 0; side < 2; side++) {
        const PcUiRect arrow = { side ? stage.x + stage.width - 40 : stage.x + 4, 300, 36, 80 };
        Hit(arrow, PC_UI_ACTION_KEY, side ? PAD_KEY_DOWN : PAD_KEY_UP);
        for (unsigned i = 0; view.tab != PC_DEX_AREA && i < 4; i++)
            PcUi_Fill(side ? arrow.x + 12 + i * 4 : arrow.x + 20 - i * 4, arrow.y + 28 + i * 3, 4, 24 - i * 6, -0.43f,
                      PC_UI_WHITE, 0.8f);
    }
    if (view.tab != PC_DEX_AREA)
        Hit((PcUiRect){ stage.x + 44, 250, stage.width - 88, 285 }, PC_UI_ACTION_KEY, PAD_BUTTON_A);
}

// The right column: the number and name over the page's panels
static void DrawInfo(const PokedexNativeListState *state, u16 species) {
    Font *font = state->font;
    PcUi_Origin(DEX_INFO_SHIFT, 0);
    char number[16];
    SDL_snprintf(number, sizeof(number), "%03u", dexNumbers[species]);
    PcUi_RoleLabel(font, number, 850, 165, 1000, 198, PC_UI_INK, PC_UI_TEXT_VALUE);
    if (!PokeDex_IsSeen(state->pokedex, species)) {
        PcUi_RoleLabel(font, "UNKNOWN", 850, 194, 1245, 246, PC_UI_INK, PC_UI_TEXT_VALUE);
        if (view.tab == PC_DEX_AREA && habitatsMode)
            AreaPanel(state, species);
        else
            PcUi_RoleLabel(font, "Not yet seen.", 850, 260, 1235, 310, PC_UI_INK, PC_UI_TEXT_VALUE);
        return;
    }
    u16 name[32];
    SDL_memcpy(name, Message(banks[BANK_NAMES], species), sizeof(name));
    for (u32 i = 0; i < SDL_arraysize(name) && name[i] != 0xffff && name[i] != 0; i++) {
        if (name[i] >= 'a' && name[i] <= 'z')
            name[i] -= 'a' - 'A';
    }
    PcUi_RoleText(font, name, 850, 206, 1245, 246, PC_UI_INK,
                  view.language < DEX_ENGLISH ? PC_UI_TEXT_VALUE : PC_UI_TEXT_PANEL_TITLE);
    pages[view.tab].panel(state, species);
}

static void DrawScreen(const PokedexNativeListState *state) {
    Font *font = state->font;
    if (!banks[BANK_PLACES])
        LoadBank(BANK_PLACES, TEXT_BANK_PLACE_NAMES);
    PcGx.vertex_count = 0;
    if (!PcUi_Begin()) {
        PcGx.failed = true;
        SDL_strlcpy(PcGx.error, "Unable to load the bundled Pokédex font", sizeof(PcGx.error));
        return;
    }
    PcUi_BeginControls(sourceList, ControlPhase());
    // Drawn here, to the standard's panel; the Pokédex's own picture pass is not used
    PcGx.composite_scene = false;
    const PcUiMenuFrame frame = DrawFrame(font);
    const PcUiRect stage = { DEX_STAGE_X, DEX_LIST_TOP, DEX_STAGE_WIDTH, DEX_BOTTOM - DEX_LIST_TOP };
    PcUiFrame_SubPanel(stage);
    PcUiFrame_SubPanel((PcUiRect){ frame.right.x, DEX_TOP, frame.right.width, DEX_UPPER_HEIGHT });
    PcUiFrame_SubPanel((PcUiRect){ frame.right.x, DEX_TOP + DEX_UPPER_HEIGHT + PC_UI_SPACE_SM, frame.right.width,
                                   DEX_BOTTOM - DEX_TOP - DEX_UPPER_HEIGHT - PC_UI_SPACE_SM });
    if (!view.resultCount) {
        PcUi_RoleCenteredLabel(font, "No matching Pokémon.", stage.x, 310, stage.x + stage.width, 370,
                               PC_UI_DEFAULT_COLOR, PC_UI_TEXT_BODY);
        if (view.filtersOpen) {
            DrawFilters(font, state->pokedex);
            return;
        }
        PcUi_Origin(DEX_INFO_SHIFT, 0);
        PcUi_RoleLabel(font, "Try another name or filter.", 835, 190, 1248, 240, PC_UI_INK, PC_UI_TEXT_VALUE);
        return;
    }
    const u16 species = view.results[view.selected];
    LoadDetails(state, species);
    if (variantCount < 2)
        view.compareForms = false;
    areaPaged = false;
    LoadLanguage();
    PcDexMedia_Play(view.animationPlaying && view.tab == PC_DEX_FORMS);
    const u32 start = PcUi_ListCentered(view.selected, DEX_LIST_ROWS, view.resultCount);
    LoadIcons(state, start);
    PcUi_Origin(DEX_STAGE_SHIFT, 0);
    // Under the filters the Pokémon stands still, whatever the page
    if (view.filtersOpen)
        DrawStill(state, species);
    else
        pages[view.tab].stage(state, species);
    PcUi_Origin(0, 0);
    DrawList(state, start);
    if (view.filtersOpen) {
        DrawFilters(font, state->pokedex);
        return;
    }
    DrawStageControls(stage);
    DrawInfo(state, species);
}

void PcDexUi_Draw(void) {
    PokedexNativeListState state;
    if (CurrentState(&state))
        DrawScreen(&state);
    else
        Close();
    PcUi_Origin(0, 0);
}
