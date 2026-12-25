#include "../dialogue_window.h"
#include "check.h"
#include "system/gf_font.h"
#include "system/printsys.h"
#include <SDL3/SDL.h>
#include <string.h>

// The dialogue's words and lines without the game: a font whose every character is 6 wide, the game's command
// format reduced to a colour command, and nothing drawn.
u8 PcUiTextures[PC_UI_TEX_BYTES];
static int fontObject;

void GFL_FontGetGlyph(Font *font, u16 code, void *dest, GlyphInfo *info) {
    (void)font;
    memset(dest, code == '?' ? 0x11 : 0x10, 128);
    info->x = 0;
    info->advance = 6;
    info->width = 6;
    info->height = 16;
}
void GFL_TextRndGetGlobalColors(u8 *letter, u8 *shadow, u8 *background) {
    *letter = 1, *shadow = 2, *background = 0;
}
void GFL_TextRndUpdateColorIndexLUT(u8 letter, u8 shadow, u8 background) {
    (void)letter, (void)shadow, (void)background;
}
// A command: the mark, its kind and number in one word, how many parameters, the parameters
enum { MARK = 0xf000 };
u16 GFL_StrCmdGetIdentChar(void) {
    return MARK;
}
u32 GFL_StrCmdGetCommandCategory(const u16 *cmd) {
    return cmd[1] >> 8;
}
u32 GFL_StrCmdGetCommandIndex(const u16 *cmd) {
    return cmd[1] & 255;
}
u16 GFL_WordSetGetCommandParameter(const u16 *cmd, u32 index) {
    return cmd[3 + index];
}
const u16 *GFL_StrCmdSkipCommand(const u16 *cmd) {
    return cmd + 3 + cmd[2];
}
void PcUi_Quad(float x, float y, float width, float height, float depth, float red, float green, float blue, u32 texture, float u, float v,
               float textureWidth, float textureHeight) {
    (void)x, (void)y, (void)width, (void)height, (void)depth, (void)red, (void)green, (void)blue, (void)texture, (void)u, (void)v;
    (void)textureWidth, (void)textureHeight;
}

void PcUi_CutPanel(float x, float y, float width, float height, float cut, u32 fill, float fillAlpha, u32 border, float borderWidth,
                   float depth) {
    (void)x, (void)y, (void)width, (void)height, (void)cut, (void)fill, (void)fillAlpha, (void)border, (void)borderWidth, (void)depth;
}
void PcUi_Fill(float x, float y, float width, float height, float depth, u32 color, float alpha) {
    (void)x, (void)y, (void)width, (void)height, (void)depth, (void)color, (void)alpha;
}
void PcUi_Control(PcUiShape shape, PcUiAction action) {
    (void)shape, (void)action;
}
bool PcUi_Blink(unsigned period) {
    (void)period;
    return true;
}

static u32 Text(u16 *out, const char *text) {
    u32 n = 0;
    for (; *text; text++)
        out[n++] = *text == '\n' ? 0xfffe : (u16)(unsigned char)*text;
    out[n] = 0xffff;
    return n;
}
static bool Same(const u16 *words, u32 length, const char *want) {
    if (length != strlen(want))
        return false;
    for (u32 i = 0; i < length; i++)
        if (words[i] != (want[i] == '\n' ? 0xfffe : (u16)(unsigned char)want[i]))
            return false;
    return true;
}

int main(void) {
    Font *font = (Font *)&fontObject;
    u16 text[400], words[400];
    u8 tint[400];
    // The console's window is 232 of the font's pixels wide: 38 characters of this font. A line is short when it
    // is no wider than 0.55 of that: 21 characters.
    const float source = 232;

    // Prose broken to fit the console's window is one paragraph again
    u32 n = Text(text, "Well, that's enough from me...\nCould you tell me about yourself?");
    u32 length = PcDialogue_Words(font, text, text + n, words, tint, 400, false, source);
    CHECK(Same(words, length, "Well, that's enough from me... Could you tell me about yourself?"));
    // Two short lines one after the other were meant: the break stays
    n = Text(text, "Are you a boy?\nOr a girl?");
    length = PcDialogue_Words(font, text, text + n, words, tint, 400, false, source);
    CHECK(Same(words, length, "Are you a boy?\nOr a girl?"));
    // A list
    n = Text(text, "Choose one:\n- Snivy\n- Tepig\n- Oshawott");
    length = PcDialogue_Words(font, text, text + n, words, tint, 400, false, source);
    CHECK(Same(words, length, "Choose one:\n- Snivy\n- Tepig\n- Oshawott"));
    // A long line and its short last line are prose; so is a short line before a long one
    n = Text(text, "This is a long line of ordinary prose\nto read.");
    length = PcDialogue_Words(font, text, text + n, words, tint, 400, false, source);
    CHECK(Same(words, length, "This is a long line of ordinary prose to read."));
    n = Text(text, "Oh.\nThat is quite a long thing to say here.");
    length = PcDialogue_Words(font, text, text + n, words, tint, 400, false, source);
    CHECK(Same(words, length, "Oh. That is quite a long thing to say here."));
    // With no width known nothing is kept; a sign keeps everything
    n = Text(text, "Are you a boy?\nOr a girl?");
    CHECK(Same(words, PcDialogue_Words(font, text, text + n, words, tint, 400, false, 0), "Are you a boy? Or a girl?"));
    CHECK(Same(words, PcDialogue_Words(font, text, text + n, words, tint, 400, true, 0), "Are you a boy?\nOr a girl?"));
    // The answer does not change while the words are printed: what has appeared so far is always the beginning of
    // what appears in the end, so no letter moves
    static const char *const messages[] = { "Are you a boy?\nOr a girl?", "Well, that's enough from me...\nCould you tell me about yourself?",
                                            "Wow! A Pokedex...\nFor my child?", "One.\nTwo.\nThree, which is a much longer line than the others.\nFour." };
    for (unsigned m = 0; m < 4; m++) {
        u16 whole[400];
        n = Text(text, messages[m]);
        u32 all = PcDialogue_Words(font, text, text + n, whole, tint, 400, false, source);
        for (u32 shown = 0; shown <= n; shown++) {
            length = PcDialogue_Words(font, text, text + shown, words, tint, 400, false, source);
            // A break just reached may be the last thing shown; everything before it is settled
            CHECK(length <= all);
            for (u32 i = 0; i + 1 < length; i++)
                CHECK(words[i] == whole[i]);
        }
    }
    // A colour command colours the words after it and takes no room; 0xff gives the window's own ink back
    u16 coloured[] = { 'a', ' ', MARK, 0xff00, 1, 2, 'r', 'e', 'd', MARK, 0xff00, 1, 0xff, ' ', 'b', 0xffff };
    length = PcDialogue_Words(font, coloured, coloured + 15, words, tint, 400, false, source);
    CHECK(Same(words, length, "a red b") && tint[0] == 0 && tint[2] == 2 && tint[4] == 2 && tint[5] == 0 && tint[6] == 0);
    // A buffer too small keeps what fits and ends it
    n = Text(text, "abcdefghij");
    length = PcDialogue_Words(font, text, text + n, words, tint, 5, false, source);
    CHECK(length == 4 && words[4] == 0xffff);

    // Lines no wider than the window: 6 * 3.75 a character, so 10 characters in 225
    PcDialogueLine lines[PC_DIALOGUE_LINES];
    n = Text(text, "aaaa bbbb cccc dddd");
    u32 count = PcDialogue_Wrap(font, text, n, 225, lines);
    CHECK(count == 2 && lines[0].start == 0 && lines[0].length == 9 && lines[1].start == 10 && lines[1].length == 9);
    // A kept break ends a line whatever room is left
    n = Text(text, "ab\ncd ef");
    count = PcDialogue_Wrap(font, text, n, 225, lines);
    CHECK(count == 2 && lines[0].length == 2 && lines[1].start == 3 && lines[1].length == 5);
    // A word wider than a line is cut where it must be, never dropped
    n = Text(text, "abcdefghijklmnopqrstuvwxy z");
    count = PcDialogue_Wrap(font, text, n, 225, lines);
    CHECK(count == 3 && lines[0].length == 10 && lines[1].length == 10 && lines[2].start == 20 && lines[2].length == 7);
    u32 covered = 0;
    for (u32 i = 0; i < count; i++)
        covered += lines[i].length;
    CHECK(covered == 27);
    // More lines than can be kept: the last ones are, so what was printed last shows
    char many[200] = "";
    for (int i = 0; i < 12; i++)
        strcat(many, "aaaaaaaaa ");
    n = Text(text, many);
    count = PcDialogue_Wrap(font, text, n, 225, lines);
    CHECK(count == PC_DIALOGUE_LINES && lines[PC_DIALOGUE_LINES - 1].start == 110 && lines[0].start == 40);
    // Nothing to say
    CHECK(PcDialogue_Wrap(font, text, 0, 225, lines) == 0);
    return 0;
}
