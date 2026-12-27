#include "ui_assets.h"
#include "pml/poke_party.h"
#include "constants/pokemon.h"
#include "xtransceiver_ui.h"
#include "app/local_tvt/local_tvt_callmode.h"
#include "app/local_tvt/local_tvt_callselect.h"
#include "app/local_tvt/local_tvt_chara.h"
#include "app/local_tvt/local_tvt_message.h"
#include "app/local_tvt/local_tvt_util.h"
#include "app/xtransceiver.h"
#include "dialogue_window.h"
#include "gfl/key.h"
#include "gfl/msg.h"
#include "gfl/proc.h"
#include "gfl/ui.h"
#include "gx_backend.h"
#include "boot_internal.h"
#include "ui_components.h"
#include "ui_draw.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_widgets.h"

// The rows: a column at the scene's right edge beside the callers, or in the middle of the static while nobody is called
enum { ROWS_Y = 174, FEW_ROWS_Y = 330, ROW_WIDTH = 312, ROW_HEIGHT = 52, ROW_STEP = 58, COLUMN_WIDTH = ROW_WIDTH + 2 * PC_UI_EDGE_MARGIN };
enum { PHASE_ROWS, PHASE_PARTY, PHASE_TALK };
static Uint16 pendingKeys;
static int pendingRow = -1;
static PcUiRepeat repeat = { .previous = PC_UI_KEYS_CARRIED };
// PHASE_*, as the screen was last drawn
static unsigned phase;
static float rowsX, rowsY;
// Which list the column holds, as it was last drawn
static unsigned listShown;
// How far the pictures have made room for the column, on its way from one end to the other
static float roomFrom;
static bool roomWanted;
static Uint64 roomSince;
// The game's tick the last words were seen in, or 0
static Uint64 spokenAt;

// The words stay this many of the game's ticks for the next ones, so that their window does not go and come between two
// lines of a talk: the game takes up to three to begin the next
enum { TALK_GAP = 3 };

bool PcXtransceiverUi_IsActive(void) {
    return GCTX_ProcMgrCurrentFunctions() == &XTRANSCEIVER_PROC_FUNCTIONS;
}

static bool Talking(void) {
    LocalTvtTalkNativeState talk;
    return LocalTvtMessage_GetNativeTalk(&talk) && talk.stream;
}

Uint16 PcXtransceiverUi_FilterKeys(Uint16 keys) {
    if (!PcXtransceiverUi_IsActive()) {
        pendingKeys = 0;
        pendingRow = -1;
        repeat = (PcUiRepeat){ .previous = PC_UI_KEYS_CARRIED };
        roomFrom = 0;
        roomWanted = false;
        spokenAt = 0;
        return keys;
    }
    // Test aids, by state and not by the clock (a call's timing differs from run to run):
    // POKEBW2_TEST_CALL_TOPIC=N chooses topic N the first time the topics are up, and
    // POKEBW2_TEST_PICKER=DDUA... presses Down, Up, the confirming key (A) or the one that goes back (B), one every
    // 40 frames, once the party's rows are up.
    {
        static bool topicDone;
        static unsigned pickerStep, pickerWait;
        const char *topic = SDL_getenv("POKEBW2_TEST_CALL_TOPIC"), *script = SDL_getenv("POKEBW2_TEST_PICKER");
        LocalTvtMenuNativeState topics;
        if (topic && !topicDone && !LocalTvtPokeSelect_IsNativeActive() && LocalTvtMenu_GetNativeState(&topics) && topics.count > 1) {
            static unsigned settle;
            if (++settle > 30) {
                pendingRow = SDL_atoi(topic);
                topicDone = true;
                SDL_Log("Test aid: topic %d chosen of %u", pendingRow, (unsigned)topics.count);
            }
        }
        static Uint16 heldKey;
        static unsigned heldFrames;
        if (heldFrames) {
            heldFrames--;
            keys |= heldKey;
        }
        // Until the party rows first come up, the call's own lines are confirmed every two seconds (while no list of
        // the port's is up), so that no key of a clock-timed replay can land on the rows
        static bool reached;
        static unsigned idle;
        LocalTvtMenuNativeState anyMenu;
        LocalTvtCallSelectNativeState anyList;
        reached |= LocalTvtPokeSelect_IsNativeActive();
        if (script && topicDone && !reached && !LocalTvtMenu_GetNativeState(&anyMenu) && !LocalTvtCallSelect_GetNativeState(&anyList) &&
            ++idle % 120 < 8)
            keys |= PAD_BUTTON_A;
        static bool wasUp;
        if (script && wasUp != LocalTvtPokeSelect_IsNativeActive()) {
            wasUp = !wasUp;
            SDL_Log("Test aid: the party rows %s", wasUp ? "came up" : "went away");
        }
        if (script && LocalTvtPokeSelect_IsNativeActive() && script[pickerStep] && ++pickerWait >= 40) {
            char press = script[pickerStep++];
            pickerWait = 0;
            // Held for eight frames, as a finger holds it: the game reads its keys on its own beat
            heldKey = press == 'D' ? PAD_KEY_DOWN : press == 'U' ? PAD_KEY_UP : press == 'A' ? PAD_BUTTON_A : press == 'B' ? PAD_BUTTON_B : 0;
            heldFrames = 8;
            // A digit is a click on that row
            if (press >= '0' && press <= '5')
                pendingRow = press - '0';
            PokeParty *testParty;
            int testCursor = -1;
            LocalTvtPokeSelect_GetNativeState(&testParty, &testCursor);
            SDL_Log("Test aid: picker press %c with the cursor on row %d", press, testCursor);
        }
    }
    // Every list here takes a held direction at the port's own pace: the game is given a press each time one is due,
    // never the direction held
    const Uint16 directions = PAD_KEY_UP | PAD_KEY_DOWN | PAD_KEY_LEFT | PAD_KEY_RIGHT;
    const Uint16 moved = PcUiRepeat_Read(&repeat, keys | pendingKeys);
    keys = (keys & (Uint16)~directions) | moved;
    pendingKeys &= (Uint16)~directions;
    // The party's rows stand in one column, where the game's own panels stood in two: Up and Down go to the row
    // above and below (round the ends), and the game is not given the arrows, which would move by its grid
    PokeParty *party;
    int partyCursor;
    if (!Talking() && LocalTvtPokeSelect_GetNativeState(&party, &partyCursor)) {
        int count = PokeParty_GetPkmCount(party);
        // The game is not given the key, so the move is the port's to sound
        if (count > 1 && (moved & (PAD_KEY_UP | PAD_KEY_DOWN)))
            PcUi_Sound(PC_UI_SOUND_MOVE);
        if (count > 0 && (moved & PAD_KEY_UP))
            LocalTvtPokeSelect_SetNativeCursor((partyCursor + count - 1) % count);
        else if (count > 0 && (moved & PAD_KEY_DOWN))
            LocalTvtPokeSelect_SetNativeCursor((partyCursor + 1) % count);
        keys &= (Uint16)~directions;
    }
    // Native rows always show their cursor. The live picker handles its own touch mode.
    GCTX_HIDSetUsingTouch(FALSE);
    keys |= pendingKeys;
    pendingKeys = 0;
    if (pendingRow >= 0) {
        LocalTvtMenuNativeState menu;
        LocalTvtCallSelectNativeState list;
        if (LocalTvtPokeSelect_IsNativeActive())
            LocalTvtPokeSelect_SetNativeCursor(pendingRow);
        else if (LocalTvtMenu_GetNativeState(&menu))
            LocalTvtMenu_SetNativeSelected(pendingRow);
        else if (LocalTvtCallSelect_GetNativeState(&list))
            LocalTvtCallSelect_SetNativeCursor(pendingRow);
        keys |= PAD_BUTTON_A;
        pendingRow = -1;
    }
    return keys;
}

bool PcXtransceiverUi_HandleEvent(PcVideo *video, const SDL_Event *event) {
    if (!PcXtransceiverUi_IsActive() || event->type != SDL_EVENT_MOUSE_BUTTON_DOWN ||
        event->button.button != SDL_BUTTON_LEFT)
        return false;
    PcUiAction action = PcUi_PointerAction(video, event, &pendingRow, phase);
    if (action.kind == PC_UI_ACTION_ROW)
        pendingRow = action.value;
    else if (action.kind == PC_UI_ACTION_KEY)
        pendingKeys |= action.value;
    return true;
}

static PcUiRect Row(u32 row) {
    return (PcUiRect){ rowsX, rowsY + row * ROW_STEP, ROW_WIDTH, ROW_HEIGHT };
}

// The column's header and rows come in from its side, one after another. The header is slot 0.
static void ComeIn(PcUiMotion from, u32 slot) {
    const float shown = PcUi_Shown(&listShown, listShown | slot << 8, SDL_min(slot, 8u) * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
    PcUi_MotionEnd(from, (1 - shown) * PC_UI_MOTION_TRAVEL, 0, shown);
}

static void TextRow(Font *font, const u16 *text, u32 row, bool selected, u32 color, PcUiAction action) {
    PcUiRect rect = Row(row);
    const PcUiMotion motion = PcUi_MotionBegin();
    PcUi_SkinControl(PC_MENU_BUTTON, rect, selected, action);
    PcUi_BoxText(font, text, rect, 16, color, PC_UI_TEXT_VALUE);
    ComeIn(motion, row + 1);
}

// Keeps the static down behind rows: the menus' shade, twice over, with the footer's strip on the shade's own, which
// begins 339 of its 360 down
static void Shade(float left, const float scene[4]) {
    const float height = PC_UI_FOOTER_BAR_TOP + PcUiFrame_FooterDrop() - scene[1];
    for (int i = 0; i < 2; i++)
        PcMenuSkin_Add(PC_MENU_FIELD_SHADE, left, scene[1], scene[2] - left, height * 360 / 339, 0);
    PcUiFrame_FooterStrip();
}

static void Header(Font *font, const char *section) {
    const PcUiMotion motion = PcUi_MotionBegin();
    PcMenuSkin_Add(PC_MENU_CALL_HEADER, rowsX, rowsY - 64, ROW_WIDTH, 56, 0);
    PcUi_RoleLabel(font, "Xtransceiver", rowsX + 49, rowsY - 47, rowsX + 175, rowsY - 10, PC_UI_WHITE, PC_UI_TEXT_BUTTON);
    PcUi_RoleLabel(font, section, rowsX + 205, rowsY - 47, rowsX + 301, rowsY - 10, PC_UI_MUTED, PC_UI_TEXT_LABEL);
    ComeIn(motion, 0);
}

static void BackRow(Font *font, u32 row) {
    PcUiRect back = Row(row);
    const PcUiMotion motion = PcUi_MotionBegin();
    PcUi_SkinControl(PC_MENU_BUTTON, back, false, (PcUiAction){ PC_UI_ACTION_KEY, PAD_BUTTON_B });
    PcUi_BoxLabel(font, "Back", back, 16, PC_UI_WHITE, PC_UI_TEXT_VALUE);
    ComeIn(motion, row + 1);
}

static float Room(void) {
    const float way = PcUi_Ease(roomSince, PC_UI_MOTION_MENU_OPEN);
    return roomFrom + ((roomWanted ? 1 : 0) - roomFrom) * way;
}

// One caller's place on the scene, in the frame's logical pixels, and the part of the console's screen it shows: the
// picture fills the place in proportion, and what does not fit is left out round the face
enum { LINE = 2 };
typedef struct {
    PcUiRect rect;
    SDL_FRect source;
    // How far in it has come, 0 to 1
    float shown;
} Tile;

// The callers' places: two beside each other from top to bottom; three or four in two rows, one alone in its row in
// the middle of it
static void Tiles(const LocalTvtCharaNativeState *call, Tile tiles[LOCAL_TVT_FACES]) {
    float scene[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, scene);
    const unsigned rows = call->count == 2 ? 1 : 2;
    const float width = (scene[2] - scene[0] - Room() * COLUMN_WIDTH) / 2, height = (scene[3] - scene[1]) / rows;
    // The console's: a half or a quarter of its screen for each, the eyes this far down it
    const float sourceHeight = 192.0f / rows, eyes = rows == 1 ? 104 : 48;
    static u8 callers;
    unsigned order = 0;
    for (unsigned i = 0; i < LOCAL_TVT_FACES; i++) {
        const unsigned column = i % 2, row = i / 2;
        const bool alone = !call->present[i ^ 1];
        Tile *tile = &tiles[i];
        tile->rect = (PcUiRect){ scene[0] + width * (alone ? 0.5f : (float)column), scene[1] + height * row, width, height };
        const float scale = SDL_max(width / 128, height / sourceHeight);
        SDL_FRect source = { 0, 0, width / scale, height / scale };
        source.x = column * 128.0f + (128 - source.w) / 2;
        source.y = row * sourceHeight + SDL_clamp(eyes - 0.4f * source.h, 0.0f, sourceHeight - source.h);
        tile->source = source;
        // The callers come in one after another, each from its own side
        tile->shown = call->present[i] ? PcUi_Shown(&callers, i | call->nameMsgs[i] << 8, order++ * (PC_UI_MOTION_PANEL / 2),
                                                    PC_UI_MOTION_PANEL)
                                       : 0;
        tile->rect.x += (column ? 1 : -1) * (1 - tile->shown) * PC_UI_MOTION_TRAVEL;
    }
}

// A corner of a quad of the console's picture put at a logical point of the frame's group
static void Place(PcGxVertex *vertex, float x, float y) {
    PcUiSpace_ToClip(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, x, y, &vertex->clip[0], &vertex->clip[1]);
    vertex->polygon |= PC_GX_POLYGON_SCENE_SPACE;
}

static void DrawLayers(PcUiRect rect, SDL_FRect source, unsigned layers) {
    const u32 first = PcGx.vertex_count;
    PcGx_DrawBackgroundRegion(0, (PcViewport){ 0, 0, PC_CANVAS_WIDTH, PC_CANVAS_HEIGHT }, source, layers);
    for (u32 i = first; i < PcGx.vertex_count; i++) {
        PcGxVertex *vertex = &PcGx.vertices[i];
        Place(vertex, rect.x + (vertex->clip[0] > 0 ? rect.width : 0), rect.y + (vertex->clip[1] < 0 ? rect.height : 0));
    }
}

// The sprites (eyes, mouths, what moves behind a caller) go with the picture they belong to and end at its edges. The
// speaker's mark is the one sprite in the first palette; it goes to the speaker's name, at mark.
static void DrawSprites(const LocalTvtCharaNativeState *call, const Tile tiles[LOCAL_TVT_FACES], const PcUiRect *mark) {
    const u32 first = PcGx.vertex_count;
    u32 kept = first;
    PcGx_DrawObjects(0, (PcViewport){ 0, 0, PC_CANVAS_WIDTH, PC_CANVAS_HEIGHT });
    for (u32 quad = first; quad + 6 <= PcGx.vertex_count; quad += 6) {
        PcGxVertex *in = &PcGx.vertices[quad], *out = &PcGx.vertices[kept];
        u16 attributes;
        SDL_memcpy(&attributes, PcGx2D[0].oam + (in->texture & 127) * 8 + 4, sizeof(attributes));
        // Its rectangle on the console's screen
        float from[2] = { (in[0].clip[0] + 1) * 128, (1 - in[0].clip[1]) * 96 };
        float to[2] = { (in[2].clip[0] + 1) * 128, (1 - in[2].clip[1]) * 96 };
        const float origin[2] = { from[0], from[1] };
        PcUiRect rect;
        SDL_FRect source;
        const bool isMark = attributes >> 12 == 0;
        float shown = 1;
        if (isMark) {
            if (!mark)
                continue;
            if (call->speaker >= 0 && call->speaker < LOCAL_TVT_FACES)
                shown = tiles[call->speaker].shown;
            source = (SDL_FRect){ from[0], from[1], to[0] - from[0], to[1] - from[1] };
            rect = *mark;
        } else {
            const int column = from[0] + to[0] >= 256, row = call->count != 2 && from[1] + to[1] >= 192;
            const Tile *tile = &tiles[row * 2 + column];
            if (!call->present[row * 2 + column])
                continue;
            rect = tile->rect;
            source = tile->source;
            shown = tile->shown;
        }
        from[0] = SDL_max(from[0], source.x);
        from[1] = SDL_max(from[1], source.y);
        to[0] = SDL_min(to[0], source.x + source.w);
        to[1] = SDL_min(to[1], source.y + source.h);
        if (from[0] >= to[0] || from[1] >= to[1])
            continue;
        for (unsigned i = 0; i < 6; i++) {
            PcGxVertex vertex = in[i];
            const float x = vertex.uv[0] > 0 ? to[0] : from[0], y = vertex.uv[1] > 0 ? to[1] : from[1];
            vertex.uv[0] = x - origin[0];
            vertex.uv[1] = y - origin[1];
            Place(&vertex, rect.x + (x - source.x) * rect.width / source.w, rect.y + (y - source.y) * rect.height / source.h);
            vertex.color[3] *= shown;
            if (isMark) {
                vertex.polygon = (vertex.polygon & ~PC_GX_POLYGON_SCENE_SPACE) | PC_GX_POLYGON_UI;
                vertex.clip[2] = -0.5f;
            }
            out[i] = vertex;
        }
        kept += 6;
    }
    PcGx.vertex_count = kept;
}

// A caller's name. The game writes it over the picture; what it wrote was put together from the same message.
static const u16 *Name(const LocalTvtCharaNativeState *call, unsigned face) {
    static u16 names[LOCAL_TVT_FACES][64];
    static u32 loaded[LOCAL_TVT_FACES];
    static const MsgData *bank;
    const u32 message = call->nameMsgs[face];
    if (message == LOCAL_TVT_PERSON_PLAYER || message == LOCAL_TVT_PERSON_PLAYER_FEMALE)
        return call->playerName;
    if (message == LOCAL_TVT_PERSON_RIVAL)
        return call->rivalName;
    if (bank != call->nameMsgData) {
        bank = call->nameMsgData;
        SDL_memset(loaded, 0xff, sizeof(loaded));
    }
    if (loaded[face] != message) {
        loaded[face] = message;
        GFL_MsgDataLoadRawStr(call->nameMsgData, message, names[face], SDL_arraysize(names[face]));
    }
    return names[face];
}

// The names on their plates, the speaker's lit: at the top of a picture, or beside the line between the two rows,
// where a window of words at the top or the bottom does not reach. Gives the place of the speaker's mark.
static bool DrawNames(Font *font, const LocalTvtCharaNativeState *call, const Tile tiles[LOCAL_TVT_FACES], PcUiRect *mark) {
    enum { HEIGHT = 44, MARK = 32 };
    bool speaks = false;
    for (unsigned i = 0; i < LOCAL_TVT_FACES; i++) {
        if (!call->present[i])
            continue;
        const u16 *name = Name(call, i);
        const bool speaker = call->speaker == (int)i;
        const PcUiRect *tile = &tiles[i].rect;
        // The mark's place is always kept, so that a plate stays as it is when its caller speaks
        const float width = SDL_max(PcUi_RoleTextWidth(font, name, PC_UI_TEXT_VALUE) + 2 * PC_UI_SPACE_LG + MARK + PC_UI_SPACE_SM, 160.0f);
        const bool low = call->count != 2 && i < 2;
        const PcUiRect plate = { tile->x + PC_UI_SPACE_LG, low ? tile->y + tile->height - PC_UI_SPACE_LG - HEIGHT : tile->y + PC_UI_SPACE_LG,
                                 width, HEIGHT };
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUi_CutPanel(plate.x, plate.y, plate.width, plate.height, 8, speaker ? PC_UI_ACCENT_DARK : PC_UI_PANEL, 1,
                      speaker ? PC_UI_ACCENT : PC_UI_PANEL_LINE, 2, -0.42f);
        const float scale = PcUi_Style(PC_UI_TEXT_VALUE)->scale, top = PcUi_RoleLineTop(font, PC_UI_TEXT_VALUE, scale, plate.y + HEIGHT / 2.0f);
        PcUi_RoleText(font, name, plate.x + PC_UI_SPACE_LG, top, plate.x + plate.width - PC_UI_SPACE_LG - MARK, top + PC_UI_FONT_CELL * scale + 1,
                      PC_UI_WHITE, PC_UI_TEXT_VALUE);
        // It has moved with its picture
        PcUi_MotionEnd(motion, 0, 0, tiles[i].shown);
        if (speaker) {
            *mark = (PcUiRect){ plate.x + plate.width - PC_UI_SPACE_LG - MARK + 4, plate.y + (HEIGHT - MARK) / 2.0f, MARK, MARK };
            speaks = true;
        }
    }
    return speaks;
}

// The words, in the dialogue's own window, at the other end of the scene from the one who speaks (the game means its
// own to be, but keeps it where the call's first words put it)
static void DrawTalk(const LocalTvtTalkNativeState *talk, const LocalTvtCharaNativeState *call) {
    // Kept for the ticks between two lines, when the game has let go of its own
    static u16 words[PC_DIALOGUE_WORDS];
    static u32 length;
    static int speaker = -1;
    PcDialogueSpec spec = { .font = talk->font, .style = PC_DIALOGUE_SPEECH, .open = true, .click = { PC_UI_ACTION_KEY, PAD_BUTTON_A } };
    if (talk->stream) {
        PrintStreamNativeState state;
        PrintStream_GetNativeState(talk->stream, &state);
        length = SDL_min((u32)(state.cursor - state.page), (u32)SDL_arraysize(words));
        SDL_memcpy(words, state.page, length * sizeof(u16));
        spec.waiting = state.state == PRINT_STREAM_PAUSED || talk->endWaits;
        speaker = call->speaker;
    }
    spec.from = words;
    spec.to = words + length;
    spec.atTop = call->count != 2 && speaker >= 2;
    // The words come up from the edge their window stands at
    static u8 window;
    const float shown = PcUi_Shown(&window, spec.atTop, 0, PC_UI_MOTION_PANEL);
    PcDialogue_Begin();
    const PcUiMotion motion = PcUi_MotionBegin();
    PcDialogue_Window(&spec, 0, PcDialogue_Edge(spec.atTop), NULL);
    PcUi_MotionEnd(motion, 0, (spec.atTop ? -1 : 1) * (1 - shown) * PC_UI_MOTION_TRAVEL, shown);
    PcDialogue_End();
}

static void DrawParty(Font *font, PokeParty *party, int cursor) {
    Header(font, "POKÉMON");
    u32 count = SDL_min((u32)PokeParty_GetPkmCount(party), 6u);
    for (u32 i = 0; i < count; i++) {
        PartyPkm *pkm = PokeParty_GetPkm(party, i);
        bool egg = PokeParty_GetParam(pkm, PKM_PARAM_IS_EGG, NULL) != 0;
        PcUiRect rect = Row(i);
        u16 name[32];
        char level[16];
        const PcUiMotion motion = PcUi_MotionBegin();
        PcUi_SkinControl(PC_MENU_BUTTON, rect, cursor == (int)i, (PcUiAction){ PC_UI_ACTION_ROW, (int)i });
        PcUi_PokemonIcon(pkm, i, rect.x + 8, rect.y - 8, 64);
        if (egg)
            PcUi_RoleLabel(font, "Egg", rect.x + 80, rect.y + 13, rect.x + rect.width - 12, rect.y + rect.height, PC_UI_MUTED,
                           PC_UI_TEXT_BODY);
        else {
            PokeParty_GetParam(pkm, PKM_PARAM_NICKNAME_RAW, name);
            PcUi_RoleText(font, name, rect.x + 80, rect.y + 13, rect.x + rect.width - 84, rect.y + rect.height, PC_UI_WHITE,
                          PC_UI_TEXT_BODY);
            SDL_snprintf(level, sizeof(level), "Lv.%u", (unsigned)PokeParty_GetParam(pkm, PKM_PARAM_LEVEL, NULL));
            PcUi_RightLabel(font, level, rect.x + rect.width - 84, rect.y + 15, rect.x + rect.width - 14, rect.y + rect.height,
                            PC_UI_MUTED, PC_UI_TEXT_LABEL);
        }
        ComeIn(motion, i + 1);
    }
    BackRow(font, count);
}

static void DrawContacts(const LocalTvtCallSelectNativeState *list) {
    Header(list->font, "CONTACTS");
    for (u32 i = 0; i < list->count; i++)
        TextRow(list->font, list->names[i], i, list->cursor == (int)i,
                list->disabled[i]   ? PC_UI_MUTED
                : list->selected[i] ? PC_UI_WARNING
                                    : PC_UI_WHITE,
                (PcUiAction){ list->disabled[i] ? PC_UI_ACTION_NONE : PC_UI_ACTION_ROW, (int)i });
    // The prompt becomes a Call button once a contact is selected
    PcUiRect rect = Row(list->count);
    // The prompt and the button fade over into each other
    const float changed = PcUi_Changed(&listShown, 0, list->callShown, PC_UI_MOTION_PANEL);
    const PcUiMotion motion = PcUi_MotionBegin();
    if (list->callShown)
        TextRow(list->font, list->call, list->count, list->cursor == (int)list->count, PC_UI_WHITE,
                (PcUiAction){ PC_UI_ACTION_ROW, (int)list->count });
    else {
        const PcUiMotion prompt = PcUi_MotionBegin();
        PcMenuSkin_Add(PC_BATTLE_ACTION, rect.x, rect.y, rect.width, rect.height, PC_MENU_SKIN_FRAME);
        if (list->count)
            PcUi_BoxText(list->font, list->prompt, rect, 16, PC_UI_WHITE, PC_UI_TEXT_VALUE);
        else
            PcUi_BoxLabel(list->font, "No one can be called here.", rect, 16, PC_UI_WHITE, PC_UI_TEXT_VALUE);
        ComeIn(prompt, list->count + 1);
    }
    PcUi_MotionEnd(motion, 0, 0, 1 - changed);
    BackRow(list->font, list->count + 1);
}

// The words while it rings, in the place of the contacts, with the ring going out from them
static void DrawCalling(Font *font, const u16 *text, u32 ringTime) {
    const PcUiRect rect = Row(1);
    Header(font, "CONTACTS");
    const PcUiMotion motion = PcUi_MotionBegin();
    PcMenuSkin_Add(PC_BATTLE_ACTION, rect.x, rect.y - ROW_STEP, rect.width, rect.height, PC_MENU_SKIN_FRAME);
    PcUi_BoxText(font, text, Row(0), 16, PC_UI_WHITE, PC_UI_TEXT_VALUE);
    for (u32 i = 0; i < 5; i++)
        PcUi_Fill(rect.x + rect.width / 2 - 54 + i * 24.0f, rect.y + 4, 12, 12, -0.45f, PC_UI_ACCENT, ringTime / 8 % 5 == i ? 1 : 0.3f);
    ComeIn(motion, 1);
}

static void Footer(Font *font, bool choose, bool back) {
    float at = PcUiFrame_FooterLeft();
    if (choose) {
        at = PcUiFrame_DirectionHintAt(font, "Move", at, PcUiFrame_FooterCenter()) + PC_UI_KEY_GROUP_GAP;
        at = PcUiFrame_ButtonHintAt(font, PAD_BUTTON_A, "Choose", at, PcUiFrame_FooterCenter()) + PC_UI_KEY_GROUP_GAP;
    }
    if (back)
        PcUiFrame_ButtonHintAt(font, PAD_BUTTON_B, "Back", at, PcUiFrame_FooterCenter());
}

// The port's names, rows and words fade with the console's screen, as its own pictures do
static void DrawFade(const float scene[4]) {
    const u32 brightness = PcGxRegisters[0].words[27], mode = (brightness >> 14) & 3;
    const float amount = SDL_min(brightness & 31u, 16u) / 16.0f;
    if ((mode == 1 || mode == 2) && amount > 0)
        PcUi_Fill(scene[0], scene[1], scene[2] - scene[0], scene[3] - scene[1], -0.68f, mode == 1 ? PC_UI_PURE_WHITE : PC_UI_PURE_BLACK, amount);
}

void PcXtransceiverUi_Draw(void) {
    LocalTvtCharaNativeState call;
    LocalTvtTalkNativeState talk;
    if (!LocalTvtChara_GetNativeState(&call) || !LocalTvtMessage_GetNativeTalk(&talk) || !PcUi_Begin())
        return;
    PokeParty *party;
    int partyCursor;
    LocalTvtMenuNativeState topics;
    LocalTvtCallSelectNativeState contacts;
    const bool talks = talk.stream != NULL;
    const bool hasParty = !talks && call.visible && LocalTvtPokeSelect_GetNativeState(&party, &partyCursor);
    const bool hasTopics = !talks && !hasParty && call.visible && LocalTvtMenu_GetNativeState(&topics);
    const bool hasContacts = !call.visible && LocalTvtCallSelect_GetNativeState(&contacts);
    u32 ringTime = 0;
    const u16 *calling = call.visible ? NULL : LocalTvtCallMode_GetNativeCalling(&ringTime);
    if (roomWanted != (hasParty || hasTopics)) {
        roomFrom = Room();
        roomWanted = !roomWanted;
        roomSince = SDL_GetTicks();
    }

    PcGx.battle_ui = true; // the port's rows go over the pictures
    phase = talks ? PHASE_TALK : hasParty ? PHASE_PARTY : PHASE_ROWS;
    PcUi_BeginControls(&pendingRow, phase);
    float scene[4];
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_FRAME, scene);
    const PcUiRect whole = { scene[0], scene[1], scene[2] - scene[0], scene[3] - scene[1] };
    // The static, wherever no caller is, its pixels as large as a call of two has them
    const float grain = SDL_max(whole.width / 256, whole.height / 192);
    DrawLayers(whole, (SDL_FRect){ 0, 0, whole.width / grain, whole.height / grain }, 1u << 1);
    if (call.visible) {
        Tile tiles[LOCAL_TVT_FACES];
        PcUiRect mark;
        Tiles(&call, tiles);
        for (unsigned i = 0; i < LOCAL_TVT_FACES; i++) {
            if (!call.present[i])
                continue;
            const PcUiRect *rect = &tiles[i].rect;
            const float shown = tiles[i].shown;
            const u32 first = PcGx.vertex_count;
            DrawLayers(*rect, tiles[i].source, 1u << 2 | 1u << 3);
            for (u32 v = first; v < PcGx.vertex_count; v++)
                PcGx.vertices[v].color[3] *= shown;
            // A line between two pictures, half of it on each
            PcUi_Fill(rect->x, rect->y, LINE, rect->height, -0.12f, PC_UI_BORDER, shown);
            PcUi_Fill(rect->x + rect->width - LINE, rect->y, LINE, rect->height, -0.12f, PC_UI_BORDER, shown);
            if (call.count != 2)
                PcUi_Fill(rect->x, i < 2 ? rect->y + rect->height - LINE : rect->y, rect->width, LINE, -0.12f, PC_UI_BORDER, shown);
        }
        const bool speaks = DrawNames(talk.font, &call, tiles, &mark);
        DrawSprites(&call, tiles, speaks ? &mark : NULL);
        if (talks)
            spokenAt = PcBoot_Ticks();
        if (!hasParty && !hasTopics && spokenAt && PcBoot_Ticks() - spokenAt <= TALK_GAP)
            DrawTalk(&talk, &call);
    } else {
        spokenAt = 0;
        Shade(scene[0], scene);
    }

    // The rows come into their place while the pictures make room for them
    const float edge = scene[2] - Room() * COLUMN_WIDTH;
    if (call.visible && (roomWanted || edge < scene[2]))
        Shade(edge, scene);
    rowsX = call.visible ? scene[2] - PC_UI_EDGE_MARGIN - ROW_WIDTH : (PC_UI_WIDTH - ROW_WIDTH) / 2.0f;
    rowsY = calling || (hasContacts && !contacts.count) ? FEW_ROWS_Y : ROWS_Y;
    listShown = hasParty ? 1 : hasTopics ? 2 : hasContacts ? 3 : 4;
    if (hasParty)
        DrawParty(talk.font, party, partyCursor);
    else if (hasTopics) {
        Header(talk.font, "TOPICS");
        for (u32 i = 0; i < topics.count; i++)
            TextRow(topics.font, topics.items[i], i, topics.selected == (int)i, PC_UI_WHITE, (PcUiAction){ PC_UI_ACTION_ROW, (int)i });
    } else if (hasContacts)
        DrawContacts(&contacts);
    else if (calling)
        DrawCalling(talk.font, calling, ringTime);
    if (hasParty || hasTopics || hasContacts)
        Footer(talk.font, !hasContacts || contacts.count, !hasTopics);
    DrawFade(scene);
}
