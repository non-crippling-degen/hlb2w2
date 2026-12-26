// The diplomas: the Pokédex's two, sheets that lie on a desk, and the Trial House's results, on its own green cloth.
// The sheet, its seal and the marks on it are the game's pictures; its words are the game's, set anew in its font.
#include "../ui_frame.h"
#include "../ui_draw.h"
#include "../dialogue_window.h"
#include "app/pokedex_award.h"
#include "app/th_award.h"
#include "constants/sound.h"
#include "gfl/bg_sys.h"
#include "gfl/heap.h"
#include "gfl/msg.h"
#include "gfl/sound.h"
#include "gfl/str.h"
#include "picture.h"
#include "save/trial_house.h"
#include "screens.h"
#include "system/game_data.h"
#include "system/wordset.h"
#include "text/script/global_10440.h"
#include "text/script/title.h"

static PcUiInput input;
enum { LINES = 8, LINE = 64 };
// The lines of the sheet's words, taken from the game once
static u16 lines[LINES][LINE];
static u32 lineCount;
static bool loaded;

static const void *Owner(void) {
    PokedexAwardNativeState dex;
    ThAwardNativeState trial;
    if (RegionalPokedexAward_GetNativeState(&dex) || NationalPokedexAward_GetNativeState(&dex))
        return dex.font;
    return ThAward_GetNativeState(&trial) ? trial.font : NULL;
}

// The lines of one of the game's texts, without the commands that place them
static void AddLines(StrBuf *buffer) {
    static u16 words[PC_DIALOGUE_WORDS];
    static u8 tint[PC_DIALOGUE_WORDS];
    const u16 *text = GFL_StrBufGetStringPtr(buffer);
    const u32 length = PcDialogue_Words(text, text + GFL_StrBufGetCharCount(buffer), words, tint, PC_DIALOGUE_WORDS);
    u32 at = 0;
    for (u32 i = 0; i <= length && lineCount < LINES; i++) {
        if (i < length && words[i] != 0xfffe) {
            if (at + 1 < LINE)
                lines[lineCount][at++] = words[i];
            continue;
        }
        lines[lineCount++][at] = 0xffff;
        at = 0;
    }
}

static void AddMessage(MsgData *messages, u32 id) {
    StrBuf *text = GFL_MsgDataLoadStrbufNew(messages, id);
    AddLines(text);
    GFL_StrBufFree(text);
}

static void LoadDexLines(const PokedexAwardNativeState *state, bool national) {
    WordSet *names = GFL_WordSetSystemCreateDefault(HEAPID_USER);
    StrBuf *format = GFL_MsgDataLoadStrbufNew(state->msgData, national ? ScriptTitle_Text_Player_2 : ScriptTitle_Text_Player);
    StrBuf *player = GFL_StrBufCreate(LINE, HEAPID_USER);
    copyVarForText(names, 0, GetGameDataPlayerInfo(state->param->gameData));
    GFL_WordSetFormatStrbuf(names, player, format);
    AddLines(player);
    GFL_StrBufFree(player);
    GFL_StrBufFree(format);
    GFL_WordSetSystemFree(names);
    AddMessage(state->msgData, national ? ScriptTitle_Text_DocumentCertifiesHaveSuccessfully : ScriptTitle_Text_DocumentCertifiesHaveMade);
    AddMessage(state->msgData, national ? ScriptTitle_Text_GameFreakAllStaff_2 : ScriptTitle_Text_GameFreakAllStaff);
}

// A line on the sheet, its middle (0.5) or an end (0, 1) at x and its capitals' middle at y, in the picture's pixels;
// size is how many of them one of the font's pixels takes
static void SheetLine(Font *font, const u16 *text, PcUiRect sheet, float x, float y, float alignment, float size) {
    const float unit = sheet.width / 256, scale = size * unit;
    const float width = PcUi_TextWidth(font, text, PC_UI_FONT_BOLD, scale);
    const float left = sheet.x + x * unit - width * alignment, top = sheet.y + y * unit - PcUi_CapitalMiddle(font, PC_UI_FONT_BOLD) * scale;
    PcUi_Text(font, text, left, top, left + width + 16, top + 16 * scale + 1, PcUi_Mix(PC_UI_SPEECH_INK, PC_UI_PURE_BLACK, 0.35f), scale,
              PC_UI_FONT_BOLD);
}

// A desk of dark planks, lightest under the lamp over the sheet
static void Desk(PcUiRect room) {
    enum { PLANK = 86, GRAIN = 6 };
    const u32 wood = PcUi_Mix(PC_UI_CANVAS, PcUi_Mix(PC_UI_BAG, PC_UI_DANGER, 0.45f), 0.30f);
    for (int plank = 0; plank * PLANK < room.height; plank++) {
        const float y = room.y + plank * PLANK, height = SDL_min((float)PLANK, room.y + room.height - y);
        const u32 seed = (plank + 3) * 2654435761u;
        PcUi_Fill(room.x, y, room.width, height, -0.20f, PcUi_Mix(wood, PC_UI_CANVAS, (float)(seed >> 28) / 40), 1);
        for (int line = 1; line < GRAIN; line++) {
            const u32 mark = (seed >> 3) * (line * 2 + 1) * 40503u;
            const float at = y + line * PLANK / GRAIN + (float)(mark >> 29);
            const float left = room.x + (float)(mark >> 8 & 1023) / 1023 * room.width * 0.5f;
            if (at + 2 < y + height)
                PcUi_Fill(left, at, room.width * (0.25f + (float)(mark >> 18 & 255) / 1020), 2, -0.21f, PC_UI_PURE_BLACK, 0.13f);
        }
        PcUi_Fill(room.x, y, room.width, 3, -0.22f, PC_UI_PURE_BLACK, 0.45f);
        PcUi_Fill(room.x, y + 3, room.width, 1, -0.22f, PC_UI_PURE_WHITE, 0.07f);
    }
    // The light falls off toward the window's sides
    enum { STEPS = 16 };
    const float step = room.width * 0.32f / STEPS;
    for (int i = 0; i < STEPS; i++) {
        const float alpha = 0.55f * (1 - (float)i / STEPS);
        PcUi_Fill(room.x + i * step, room.y, step, room.height, -0.23f, PC_UI_PURE_BLACK, alpha);
        PcUi_Fill(room.x + room.width - (i + 1) * step, room.y, step, room.height, -0.23f, PC_UI_PURE_BLACK, alpha);
    }
}

// The game leaves only when the jingle of a diploma shown for the first time is over
static bool Leaves(bool jingle) {
    const u32 bgm = GFL_SndBGMGetID();
    return PcPicture_Dark() == 0 && !(jingle && bgm >= SEQ_ME_HYOUKA1 && bgm <= SEQ_ME_HYOUKA6);
}

static void DrawDex(const PokedexAwardNativeState *state, bool national) {
    enum { MAT = 10 };
    if (!loaded)
        LoadDexLines(state, national);
    loaded = true;
    const PcUiRect room = PcPicture_Room();
    PcUiRect sheet = PcPicture_Fit(room, PC_UI_SPACE_LG + MAT);
    const float unit = sheet.width / 256;
    Desk(room);
    // The game slides a diploma it gives for the first time down into its screen: here the whole sheet comes down
    const int above = GFL_BGSysGetBGOffsetY(1);
    PcUiRect lying = sheet;
    lying.y -= above * unit;
    const PcUiRect mat = PcUi_InsetRect(lying, -MAT);
    PcPicture_Shadow(mat, -0.30f);
    PcUi_Fill(mat.x, mat.y, mat.width, mat.height, -0.36f, PC_UI_SPEECH_PAPER, 1);
    PcUi_Fill(lying.x - 3, lying.y - 3, lying.width + 6, lying.height + 6, -0.37f, PcUi_Mix(PC_UI_BAG, PC_UI_PURE_BLACK, 0.35f), 1);
    PcPicture_Layers(1u << 1, (SDL_FRect){ 0, -above, 256, 192 }, lying, -0.40f);
    // The seal is a sprite, which the game has moved up with the sheet already
    PcPicture_Objects(sheet, -0.50f);
    // The name, the four lines of the text and the two of the staff, where the game has them
    static const struct {
        float x, y, alignment;
    } places[2][3] = { { { 128, 32, 0.5f }, { 128, 64, 0.5f }, { 126, 137, 0.5f } }, { { 57, 40, 0 }, { 57, 73, 0 }, { 207, 144, 1 } } };
    const float size = national ? 0.95f : 0.86f, pitch = national ? 16 : 15.5f;
    for (u32 i = 0; i < lineCount; i++) {
        const u32 block = i == 0 ? 0 : i < 5 ? 1 : 2, row = i == 0 ? 0 : i < 5 ? i - 1 : i - 5;
        SheetLine(state->font, lines[i], lying, places[national][block].x, places[national][block].y + row * pitch, places[national][block].alignment, size);
    }
    PcPicture_End(state->font, Leaves(!state->param->unk04) && !above ? "{A}/{B}: Close" : NULL);
}

static void LoadTrialLines(const ThAwardNativeState *state) {
    const TrialHouseRecord *record = &state->param->save->records[state->param->downloaded ? 1 : 0];
    if (state->param->downloaded) {
        StrBuf *name = GFL_StrBufCreate(17, HEAPID_USER);
        GFL_StrBufLoadFixedString(name, (const u16 *)state->param->save->examinationName, 17);
        AddLines(name);
        GFL_StrBufFree(name);
    } else
        AddMessage(state->msgData, record->isDouble ? Global10440_Text_DoubleBattle : Global10440_Text_SingleBattle);
    AddMessage(state->msgData, Global10440_Text_TestResult);
    AddMessage(state->msgData, Global10440_Text_Points);
    AddMessage(state->msgData, state->rankMessage);
}

static void DrawTrial(const ThAwardNativeState *state) {
    if (!loaded && state->msgData)
        LoadTrialLines(state);
    loaded = true;
    const PcUiRect room = PcPicture_Room(), sheet = PcPicture_Fit(room, 0);
    // The cloth it lies on goes on to the window's edges: the picture's own first and last columns and rows
    PcPicture_Layers(6, (SDL_FRect){ 0, 0, 0, 192 }, (PcUiRect){ room.x, sheet.y, sheet.x - room.x, sheet.height }, -0.30f);
    PcPicture_Layers(6, (SDL_FRect){ 255.5f, 0, 0, 192 },
                     (PcUiRect){ sheet.x + sheet.width, sheet.y, room.x + room.width - sheet.x - sheet.width, sheet.height }, -0.30f);
    PcPicture_Layers(6, (SDL_FRect){ 0, 0, 256, 192 }, sheet, -0.40f);
    PcPicture_Objects(sheet, -0.50f);
    if (lineCount == 4) {
        // What is said in two parts stands on one line, 8 of the picture's pixels apart
        static u16 heading[2 * LINE], points[LINE + 8];
        char number[8];
        const TrialHouseRecord *record = &state->param->save->records[state->param->downloaded ? 1 : 0];
        SDL_snprintf(number, sizeof(number), "%u", SDL_min(record->points, 9999u));
        u32 at = 0;
        for (const char *digit = number; *digit; digit++)
            points[at++] = (u16)*digit;
        points[at++] = ' ';
        for (u32 i = 0; (points[at] = lines[2][i]) != 0xffff; i++)
            at++;
        at = 0;
        for (u32 i = 0; lines[0][i] != 0xffff; i++)
            heading[at++] = lines[0][i];
        heading[at++] = ' ';
        for (u32 i = 0; (heading[at] = lines[1][i]) != 0xffff; i++)
            at++;
        SheetLine(state->font, heading, sheet, 128, 39, 0.5f, 1);
        SheetLine(state->font, points, sheet, 128, 71, 0.5f, 1);
        SheetLine(state->font, lines[3], sheet, 128, 119, 0.5f, 1);
    }
    PcPicture_End(state->font, Leaves(state->param->playJingle) ? "{A}/{B}: Close" : NULL);
}

static void Reset(void) {
    input = (PcUiInput){ 0 };
    lineCount = 0;
    loaded = false;
}

static bool Draw(void) {
    PokedexAwardNativeState dex;
    ThAwardNativeState trial;
    PcUiInput_Sync(&input, Owner(), 0);
    PcUi_BeginControls(Owner(), 0);
    if (RegionalPokedexAward_GetNativeState(&dex))
        DrawDex(&dex, false);
    else if (NationalPokedexAward_GetNativeState(&dex))
        DrawDex(&dex, true);
    else if (ThAward_GetNativeState(&trial))
        DrawTrial(&trial);
    return true;
}

static Uint16 Filter(Uint16 keys) {
    return PcPicture_Keys(&input, Owner(), keys);
}

static bool Event(PcVideo *video, const SDL_Event *event) {
    return PcPicture_Event(&input, Owner(), video, event);
}

const PcScreen PcScreenDiplomas = { Owner, Reset, Draw, Filter, Event };
