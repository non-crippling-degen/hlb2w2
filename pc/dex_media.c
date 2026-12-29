#include "dex_media.h"
#include "cell_art.h"
#include "constants/arc.h"
#include "gfl/heap.h"
#include "gx_backend.h"
#include "nnsys/g3d.h"
#include "pml/poke_graphic.h"
#include "system/mcss.h"
#include "ui_draw.h"
#include "ui_space.h"
#include <SDL3/SDL.h>

enum { SPINDA = 327 };
// Half a unit of a weight at a triangle's edge still counts as inside it
static const float EDGE = 0.001f;

// What a slot's sprite was made from; every member is a u32, so two are compared as memory
typedef struct {
    u32 species, form, sex, rare, personality, egg, back;
} Identity;

// In pixels of the game's 256 by 192 screen from its middle, down being positive
typedef struct {
    float left, top, right, bottom;
} Bounds;

// Where a sprite stands on the port's screens
typedef struct {
    // Its feet and their middle, and the room it is fitted in unless scale says how many times the game's size it is
    float center, floor, width, height, scale;
    // The depths of its nearest cell and of its reflection, and how much of its colour it keeps
    float nearest, reflection, light;
} Stand;

static MCSSSystem *sprites;
static struct {
    MCSS *sprite;
    Identity made;
    // Of the resting pose, once it has been drawn
    bool measured;
    Bounds bounds;
} pokemon[PC_DEX_MEDIA_POKEMON];
static bool playing;
// The masks of the Town Map's routes and caves
static PcCellArt areas;

void PcDexMedia_Free(void) {
    if (sprites) {
        MCSSSys_CloseArc(sprites);
        MCSSSys_Free(sprites);
        sprites = NULL;
    }
    SDL_zeroa(pokemon);
    playing = false;
    PcCellArt_Close(&areas);
}

static void OpenSprites(void) {
    sprites = MCSSSys_Create(PC_DEX_MEDIA_POKEMON, HEAPID_USER);
    MCSSSys_SetTexBase(sprites, 128 * 1024);
    MCSSSys_SetPlttBase(sprites, 64 * 1024);
    MCSSSys_EnableOrtho(sprites);
    MCSSSys_OpenArc(sprites, GetPokemonGraphicsARCID());
}

// A sprite 16 times its cells' units, which the identity matrices make pixels, at rest until it has been measured
static MCSS *AddSprite(const Identity *made) {
    MCSSLoadInfo info;
    SetupPokemonLoaderFSTool(made->species, made->form, made->sex, made->rare, made->egg, &info, made->back);
    if (made->species == SPINDA)
        MCSSSys_SetSpindaLoadCallback(sprites, made->personality);
    MCSS *sprite = MCSSSys_Add(sprites, 0, 0, 0, &info);
    VecFx32 scale = { 16 * FX32_ONE, 16 * FX32_ONE, FX32_ONE };
    MCSS_SetScale(sprite, &scale);
    MCSS_SetNoShadow(sprite, 1);
    MCSS_EnableOrtho(sprite);
    MCSS_PauseAnimation(sprite);
    MCSS_SetLoopAnimation(sprite);
    return sprite;
}

void PcDexMedia_SetPokemon(unsigned slot, u16 species, u32 form, u32 sex, u32 rare, u32 personality, bool egg,
                           bool back) {
    if (slot >= SDL_arraysize(pokemon))
        return;
    const Identity wanted = { species, form, sex, rare, personality, egg, back };
    if (pokemon[slot].sprite && !SDL_memcmp(&pokemon[slot].made, &wanted, sizeof(wanted)))
        return;
    if (!sprites)
        OpenSprites();
    if (pokemon[slot].sprite)
        MCSSSys_Remove(sprites, pokemon[slot].sprite);
    pokemon[slot].made = wanted;
    pokemon[slot].measured = false;
    pokemon[slot].sprite = AddSprite(&wanted);
}

void PcDexMedia_Play(bool play) {
    playing = play;
    for (u32 i = 0; i < SDL_arraysize(pokemon); i++) {
        if (!pokemon[i].sprite || !pokemon[i].measured)
            continue;
        if (play)
            MCSS_ResumeAnimation(pokemon[i].sprite);
        else
            MCSS_PauseAnimation(pokemon[i].sprite);
    }
}

void PcDexMedia_Update(void) {
    if (sprites)
        MCSSSys_Update(sprites);
}

// Adds one slot's cells, and no other's, to the frame's vertices, seen straight on at the screen's own size. Returns
// the index of the first of them.
static u32 DrawAlone(unsigned slot) {
    for (u32 i = 0; i < SDL_arraysize(pokemon); i++) {
        if (!pokemon[i].sprite)
            continue;
        if (i == slot)
            MCSS_Show(pokemon[i].sprite);
        else
            MCSS_Hide(pokemon[i].sprite);
    }
    // What the game has queued is drawn first, so that only the sprite's vertices follow
    NNS_G3dGeFlushBuffer();
    const u32 first = PcGx.vertex_count;
    const NNSG3dGlb globals = NNS_G3dGlb;
    const bool wideScene = PcGx.wide_scene;
    PcGx.wide_scene = false;
    NNS_G3dGlbInit();
    MTX_Identity43_(&NNS_G3dGlb.cameraMtx);
    MTX_Identity44_(&NNS_G3dGlb.projMtx);
    G3_MtxMode(GX_MTXMODE_POSITION_VECTOR);
    G3_Identity();
    MCSSSys_Draw(sprites);
    NNS_G3dGeFlushBuffer();
    NNS_G3dGlb = globals;
    PcGx.wide_scene = wideScene;
    return first;
}

// Whether a texel of a 16-colour texture shows
static bool Opaque(u32 base, u32 width, int x, int y) {
    const u32 pixel = (u32)y * width + (u32)x, address = base + pixel / 2;
    return address < sizeof(PcGx.textures) && ((PcGx.textures[address] >> ((pixel & 1) * 4)) & 15);
}

// Widens bounds to the screen pixels of a triangle's texels that show. A row of texels is a straight line on the
// screen, so only the first and the last that show in it can reach farther than what is already held.
static void CoverTriangle(const PcGxVertex v[3], Bounds *bounds) {
    const float du1 = v[1].uv[0] - v[0].uv[0], dv1 = v[1].uv[1] - v[0].uv[1];
    const float du2 = v[2].uv[0] - v[0].uv[0], dv2 = v[2].uv[1] - v[0].uv[1];
    const float determinant = du1 * dv2 - du2 * dv1;
    // Format 3 is the 16-colour one, which the sprites' characters are
    if (SDL_fabsf(determinant) < 0.001f || ((v->texture >> 26) & 7) != 3)
        return;
    const u32 width = 8u << ((v->texture >> 20) & 7), height = 8u << ((v->texture >> 23) & 7);
    const u32 base = (v->texture & 0xffff) * 8;
    float screen[3][2];
    for (u32 k = 0; k < 3; k++) {
        screen[k][0] = v[k].clip[0] / v[k].clip[3] * 128;
        screen[k][1] = -v[k].clip[1] / v[k].clip[3] * 96;
    }
    const int left = SDL_max(0, (int)SDL_floorf(SDL_min(v[0].uv[0], SDL_min(v[1].uv[0], v[2].uv[0]))));
    const int top = SDL_max(0, (int)SDL_floorf(SDL_min(v[0].uv[1], SDL_min(v[1].uv[1], v[2].uv[1]))));
    const int right = SDL_min((int)width, (int)SDL_ceilf(SDL_max(v[0].uv[0], SDL_max(v[1].uv[0], v[2].uv[0]))));
    const int bottom = SDL_min((int)height, (int)SDL_ceilf(SDL_max(v[0].uv[1], SDL_max(v[1].uv[1], v[2].uv[1]))));
    for (int y = top; y < bottom; y++) {
        // The three corners' weights at a texel u to the right of the first corner are start + step * u
        const float t = y + 0.5f - v[0].uv[1];
        float start[3] = { 0, -du2 * t / determinant, du1 * t / determinant };
        float step[3] = { 0, dv2 / determinant, -dv1 / determinant };
        start[0] = 1 - start[1] - start[2];
        step[0] = -step[1] - step[2];
        float from = left + 0.5f - v[0].uv[0], to = right - 0.5f - v[0].uv[0];
        for (u32 k = 0; k < 3; k++) {
            if (step[k] > 0)
                from = SDL_max(from, (-EDGE - start[k]) / step[k]);
            else if (step[k] < 0)
                to = SDL_min(to, (-EDGE - start[k]) / step[k]);
            else if (start[k] < -EDGE)
                to = from - 1;
        }
        if (from > to)
            continue;
        int first = (int)SDL_ceilf(from + v[0].uv[0] - 0.5f), last = (int)SDL_floorf(to + v[0].uv[0] - 0.5f);
        while (first <= last && !Opaque(base, width, first, y))
            first++;
        if (first > last)
            continue;
        while (!Opaque(base, width, last, y))
            last--;
        const int ends[2] = { first, last };
        for (u32 end = 0; end < 2; end++) {
            const float u = ends[end] + 0.5f - v[0].uv[0];
            float at[2] = { 0, 0 };
            for (u32 k = 0; k < 3; k++) {
                at[0] += (start[k] + step[k] * u) * screen[k][0];
                at[1] += (start[k] + step[k] * u) * screen[k][1];
            }
            bounds->left = SDL_min(bounds->left, at[0] - 0.5f);
            bounds->right = SDL_max(bounds->right, at[0] + 0.5f);
            bounds->top = SDL_min(bounds->top, at[1] - 0.5f);
            bounds->bottom = SDL_max(bounds->bottom, at[1] + 0.5f);
        }
    }
}

// The cells have clear margins: a sprite is placed by what shows of its resting pose, and keeps that place while the
// animation moves its cells. False if nothing shows.
static bool Measure(Bounds *bounds, u32 first) {
    *bounds = (Bounds){ 10000, 10000, -10000, -10000 };
    for (u32 i = first; i + 2 < PcGx.vertex_count; i += 3)
        CoverTriangle(&PcGx.vertices[i], bounds);
    return bounds->right > bounds->left;
}

// The clip space of the game's 3D, which has the whole scene in a wide one and the 16:9 frame in any other
static void ToClip(float x, float y, float *clipX, float *clipY) {
    const PcUiSpace space = *PcUiSpace_Get();
    PcUiSpace_ToClip(&space, PcUiSpace_Current(), x + PcUi_OriginX(), y + PcUi_OriginY(), clipX, clipY);
    if (PcGx.wide_scene || !space.frame.width || !space.frame.height)
        return;
    const float middleX = space.scene.x + space.scene.width / 2.0f - space.frame.x - space.frame.width / 2.0f;
    const float middleY = space.scene.y + space.scene.height / 2.0f - space.frame.y - space.frame.height / 2.0f;
    *clipX = (*clipX * space.scene.width + 2 * middleX) / space.frame.width;
    *clipY = (*clipY * space.scene.height - 2 * middleY) / space.frame.height;
}

// A vertex's image below the floor, fading out: clip is where the vertex went, x and y where that is on the port's
// screen
static void Reflect(const PcGxVertex *vertex, float x, float y, const Stand *stand, float height) {
    PcGxVertex reflected = *vertex;
    const float drop = (stand->floor - y) * 0.35f;
    float unused;
    ToClip(x, stand->floor + drop, &unused, &reflected.clip[1]);
    reflected.clip[2] += stand->reflection - stand->nearest;
    for (u32 c = 0; c < 3; c++)
        reflected.color[c] *= 0.75f;
    reflected.color[3] = SDL_clamp(0.3f * (1 - drop / (height * 0.35f)), 0.0f, 0.3f);
    PcGx.vertices[PcGx.vertex_count++] = reflected;
}

// Moves the vertices drawn since first from the game's screen to where the sprite stands
static void Place(const Bounds *bounds, u32 first, const Stand *stand) {
    const u32 end = PcGx.vertex_count;
    const float wide = bounds->right - bounds->left, tall = bounds->bottom - bounds->top;
    const float scale =
        stand->scale ? stand->scale : SDL_min(stand->width / SDL_max(1.0f, wide), stand->height / SDL_max(1.0f, tall));
    const float height = stand->scale ? tall * scale : stand->height;
    float nearZ = 10000, farZ = -10000;
    for (u32 i = first; i < end; i++) {
        const float z = PcGx.vertices[i].clip[2] / PcGx.vertices[i].clip[3];
        nearZ = SDL_min(nearZ, z);
        farZ = SDL_max(farZ, z);
    }
    for (u32 i = first; i < end; i++) {
        PcGxVertex *vertex = &PcGx.vertices[i];
        const float fromMiddle = vertex->clip[0] / vertex->clip[3] * 128 - (bounds->left + bounds->right) / 2;
        const float fromFeet = -vertex->clip[1] / vertex->clip[3] * 96 - bounds->bottom;
        const float x = stand->center + fromMiddle * scale, y = stand->floor + fromFeet * scale;
        const float z = vertex->clip[2] / vertex->clip[3];
        ToClip(x, y, &vertex->clip[0], &vertex->clip[1]);
        // The cells keep their order, far enough apart for a desktop's depth buffer
        vertex->clip[2] = stand->nearest + (farZ > nearZ ? (z - nearZ) / (farZ - nearZ) * 0.02f : 0.01f);
        vertex->clip[3] = 1;
        for (u32 c = 0; c < 3; c++)
            vertex->color[c] *= stand->light;
        if (PcGx_HasRoom(1))
            Reflect(vertex, x, y, stand, height);
    }
}

static bool DrawSprite(unsigned slot, const Stand *stand) {
    if (slot >= SDL_arraysize(pokemon) || !pokemon[slot].sprite)
        return false;
    const u32 first = DrawAlone(slot);
    if (PcGx.vertex_count == first)
        return false;
    if (!pokemon[slot].measured) {
        pokemon[slot].measured = Measure(&pokemon[slot].bounds, first);
        if (!pokemon[slot].measured) {
            PcGx.vertex_count = first;
            return false;
        }
        // Now it may move
        PcDexMedia_Play(playing);
    }
    Place(&pokemon[slot].bounds, first, stand);
    return true;
}

bool PcDexMedia_DrawPokemon(unsigned slot, float center, float floor, float width, float height) {
    return DrawSprite(slot, &(Stand){ center, floor, width, height, 0, -0.42f, -0.39f, 1 });
}

bool PcDexMedia_DrawOnStage(unsigned slot, float center, float floor, float scale, float depth, float light) {
    return DrawSprite(slot, &(Stand){ center, floor, 0, 0, scale, depth, -0.40f, light });
}

// One layer of the Town Map: a screen of 8 by 8 tiles in 256 colours, over what out already holds
static void DrawMapLayer(u16 *out, const NNSG2dCharacterData *chars, const NNSG2dScreenData *screen,
                         const NNSG2dPaletteData *palette) {
    const u8 *tiles = chars->pRawData;
    const u16 *entries = (const u16 *)screen->rawData, *colors = palette->pRawData;
    const u32 columns = screen->screenWidth / 8;
    for (u32 pixel = 0; pixel < 256 * 256; pixel++) {
        const u32 x = pixel % 256, y = pixel / 256, at = y / 8 * columns + x / 8;
        if (at * 2 >= screen->szByte)
            continue;
        const u16 entry = entries[at];
        const u32 column = (x % 8) ^ (entry & 0x400 ? 7 : 0), row = (y % 8) ^ (entry & 0x800 ? 7 : 0);
        const u32 offset = (entry & 1023) * 64 + row * 8 + column;
        if (offset >= chars->szByte || !tiles[offset])
            continue;
        const u32 color = (entry >> 12) * 256 + tiles[offset];
        if (color * 2 < palette->szByte)
            out[pixel] = colors[color] | 0x8000;
    }
}

const u16 *PcDexMedia_Map(void) {
    static u16 map[256 * 256];
    static bool ready;
    // The habitat screen lays the front layer's characters and screen over the back one's
    static const struct {
        u16 chars, screen;
    } layers[] = { { 7, 16 }, { 5, 17 } };
    if (ready)
        return map;
    NNSG2dPaletteData *palette;
    void *paletteFile = GFL_G2DIOReadNCLR(ARCID_TOWNMAP_GRA, 0, &palette, HEAPID_USER);
    if (!paletteFile)
        return NULL;
    for (u32 i = 0; i < SDL_arraysize(layers); i++) {
        NNSG2dCharacterData *chars;
        NNSG2dScreenData *screen;
        void *charFile = GFL_G2DIOReadBGNCGR(ARCID_TOWNMAP_GRA, layers[i].chars, FALSE, &chars, HEAPID_USER);
        void *screenFile = GFL_G2DIOReadNSCR(ARCID_TOWNMAP_GRA, layers[i].screen, FALSE, &screen, HEAPID_USER);
        if (charFile && screenFile)
            DrawMapLayer(map, chars, screen, palette);
        if (screenFile)
            GFL_HeapFree(screenFile);
        if (charFile)
            GFL_HeapFree(charFile);
    }
    GFL_HeapFree(paletteFile);
    ready = true;
    return map;
}

static bool OpenAreas(void) {
    // A mask has no colours of its own: in a palette of blacks, what a picture writes is where it shows
    static u16 blacks[256];
    static NNSG2dPaletteData palette = { .szByte = sizeof(blacks), .pRawData = blacks };
    if (!areas.files[0]) {
        areas.files[0] = GFL_G2DIOReadOBJNCGR(ARCID_POKEDEX_GRA, 15, FALSE, &areas.chars, HEAPID_USER);
        areas.files[1] = GFL_G2DIOReadNCER(ARCID_POKEDEX_GRA, 29, FALSE, &areas.cells, HEAPID_USER);
        areas.files[2] = GFL_G2DIOReadNANR(ARCID_POKEDEX_GRA, 46, FALSE, &areas.anims, HEAPID_USER);
        areas.palette = &palette;
    }
    return areas.files[0] && areas.files[1] && areas.files[2];
}

// The game's own mask of a route or cave, its cell's middle at left and top of the map's picture, tints what it covers
void PcDexMedia_HighlightArea(u16 *pixels, u16 animation, int left, int top, u32 color) {
    // The masks' cells reach at most 64 from their middle
    enum { WIDTH = 128, HEIGHT = 128, SHOWN_HEIGHT = 168 };
    static u16 mask[WIDTH * HEIGHT];
    if (!OpenAreas())
        return;
    SDL_zeroa(mask);
    PcCellArt_Picture(&areas, animation, mask, WIDTH, WIDTH, HEIGHT);
    const u32 tint = ((color >> 19) & 31) | ((color >> 6) & 0x3e0) | ((color << 7) & 0x7c00);
    const int atX = left - WIDTH / 2, atY = top - HEIGHT / 2;
    for (int y = SDL_max(0, atY); y < SDL_min(SHOWN_HEIGHT, atY + HEIGHT); y++) {
        for (int x = SDL_max(0, atX); x < SDL_min(256, atX + WIDTH); x++) {
            if (!mask[(y - atY) * WIDTH + x - atX])
                continue;
            // Three parts of the map to two of the colour, in each of the pixel's five bits
            const u32 under = pixels[y * 256 + x];
            u32 mixed = 0x8000;
            for (u32 shift = 0; shift <= 10; shift += 5)
                mixed |= (((under >> shift) & 31) * 3 + ((tint >> shift) & 31) * 2) / 5 << shift;
            pixels[y * 256 + x] = (u16)mixed;
        }
    }
}
