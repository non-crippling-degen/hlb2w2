#ifndef PC_DIALOGUE_WINDOW_H
#define PC_DIALOGUE_WINDOW_H

#include "dialogue_text.h"
#include "speaker_point.h"
#include "ui_components.h"

// The dialogue window of pc/UI_DESIGN.md, section 14, and its list of choices: the one implementation, for whoever
// has words to show. The field's speech, system messages and signs (pc/overlay_ui.c) and the new game's
// introduction (the same file, from IntroMsg) all come here; nobody else draws a text box of this kind.
//
// The words are the game's own, as it prints them: a caller hands over the part of the game's text that its print
// stream has reached (from the page's start to its cursor), and this takes out the commands, keeps the colours,
// and draws them in the game's glyphs (pc/dialogue_text.c). Lines, timing, pages and pauses stay the game's; a line
// is broken again only where the window is too narrow for it.
typedef enum {
    // A person speaking: the pale window, dark words, and a tail to the speaker if there is one
    PC_DIALOGUE_SPEECH,
    // The game speaking: the dark panel, light words
    PC_DIALOGUE_SYSTEM,
    // A sign: the dark panel with a bar of the accent at its left, its own line breaks kept
    PC_DIALOGUE_SIGN
} PcDialogueStyle;

// Words for which there is only the console's picture of them (pc/scene_speech.c): the pixels of the game's own letters,
// PC_GLYPH_LETTER, PC_GLYPH_SHADOW or 0, in lines of 16
typedef struct {
    const u8 *pixels;
    u32 stride, width, lines;
} PcDialoguePicture;

typedef struct {
    Font *font;
    PcDialogueStyle style;
    // What has been printed: from the page's start to the cursor. NULL for a window with no words yet.
    const u16 *from, *to;
    // Or their picture, all of it shown, instead of from and to; NULL otherwise
    const PcDialoguePicture *picture;
    // How many lines the game's own window shows, the last ones printed: 0 for its usual two
    u32 maxLines;
    // Across the top of the screen, where the game puts a window whose speaker stands low, or across the bottom
    bool atTop;
    // On a screen with nothing else: in its middle
    bool middle;
    // The words show (a talk window grows open first)
    bool open;
    // Waiting for the confirming key: the key that reads on stands at the lower right
    bool waiting;
    // Busy (saving): three dots in the key's place
    bool busy;
    // How far out of sight the window is: 0 in place, 1 hidden past the frame's edge (a sign slides)
    float slide;
    // The speaker on the screen, for the tail, and the others there, whom it does not cross: in the window's own group of
    // logical pixels (PC_UI_ANCHOR_BOTTOM). taken is how much of the window's edge, from its right end, another panel
    // stands at.
    bool hasSpeaker;
    PcSpeakerBox speaker;
    const PcSpeakerBox *others;
    int otherCount;
    float taken;
    // What a click on the window does
    PcUiAction click;
} PcDialogueSpec;

// How far the tail's base keeps from the window's ends
enum { PC_DIALOGUE_TAIL_INSET = 40 };
// Where the tail stood, for the diagnostic view
typedef struct {
    bool drawn;
    float tipX, tipY, baseX, left, width, top, height;
} PcDialogueTail;

// Call between PcDialogue_Begin and PcDialogue_End: they set the anchor the windows are laid out in.
void PcDialogue_Begin(void);
void PcDialogue_End(void);
// One window at edge (standing on it, or hanging from it when atTop); index tells apart the windows of one frame (0 to PC_DIALOGUE_WINDOWS - 1). Returns
// the window's other edge. tail may be NULL.
enum { PC_DIALOGUE_WINDOWS = 4 };
float PcDialogue_Window(const PcDialogueSpec *spec, u32 index, float edge, PcDialogueTail *tail);
// Where the first window stands at the bottom, or hangs at the top
float PcDialogue_Edge(bool atTop);
// The right end of the span the windows and the choices share
float PcDialogue_Right(void);

// A list of choices at the right end of the dialogue's span, PC_DIALOGUE_CHOICES_GAP from the window that asks: over
// speechTop, or, with no window at the bottom (PC_UI_HEIGHT), under speechFoot. With none at the top either
// (PC_DIALOGUE_NO_FOOT) it stands at the screen's foot.
// Rows that do not fit are reached by moving the cursor: the row in hand is always shown. A row that is a label
// takes no click. moreAbove and moreBelow say the game's own list goes on past these rows.
enum { PC_DIALOGUE_CHOICES = 16 };
typedef struct {
    Font *font;
    int count, cursor;
    const u16 *labels[PC_DIALOGUE_CHOICES];
    // One for each choice instead of the labels, or NULL
    const PcDialoguePicture *pictures;
    bool isLabel[PC_DIALOGUE_CHOICES];
    bool moreAbove, moreBelow;
    bool dark; // answers the game's own voice, and is a panel of the same kind
} PcDialogueChoices;
enum { PC_DIALOGUE_CHOICES_GAP = PC_UI_SPACE_SM };
// No height can say so: in a tall window what stands at the top is above 0
#define PC_DIALOGUE_NO_FOOT -1e30f
void PcDialogue_Choices(const PcDialogueChoices *choices, float speechTop, float speechFoot);
// How wide that list is
float PcDialogue_ChoicesWidth(const PcDialogueChoices *choices);

// The window's panel by itself, for the game's other small windows (pc/field_windows.c)
void PcDialogue_Panel(PcUiRect rect, bool dark);
// An answer's words without the game's commands; from aside on they stand at the row's right end (the game aligns the
// vending machine's prices so), which is their length when nothing does
enum { PC_DIALOGUE_CHOICE_WORDS = 96 };
u32 PcDialogue_ChoiceWords(const u16 *label, u16 *out, u32 max, u32 *aside);
// The pieces, for tests: the words of a printed range without the game's commands (tint is each word's colour
// number, 0 for the window's own ink), and their lines.
typedef struct {
    u32 start, length;
} PcDialogueLine;
enum { PC_DIALOGUE_WORDS = 1024, PC_DIALOGUE_LINES = 8, PC_DIALOGUE_SHOWN = 2 };
u32 PcDialogue_Words(const u16 *from, const u16 *to, u16 *out, u8 *tint, u32 max);
// Lines no wider than width. When there are more than PC_DIALOGUE_LINES the last ones are kept: what was printed
// last is what shows.
u32 PcDialogue_Wrap(Font *font, const u16 *words, u32 length, float width, PcDialogueLine lines[PC_DIALOGUE_LINES]);

#endif
