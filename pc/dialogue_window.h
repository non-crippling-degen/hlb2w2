#ifndef PC_DIALOGUE_WINDOW_H
#define PC_DIALOGUE_WINDOW_H

#include "dialogue_text.h"
#include "ui_components.h"

// The dialogue window of pc/UI_DESIGN.md, section 14, and its list of choices: the one implementation, for whoever
// has words to show. The field's speech, system messages and signs (pc/overlay_ui.c) and the new game's
// introduction (the same file, from IntroMsg) all come here; nobody else draws a text box of this kind.
//
// The words are the game's own, as it prints them: a caller hands over the part of the game's text that its print
// stream has reached (from the page's start to its cursor), and this takes out the commands, keeps the colours,
// breaks the lines by measured width and draws them in the game's glyphs (pc/dialogue_text.c). Timing, pages and
// pauses stay the game's.
typedef enum {
    // A person speaking: the pale window, dark words, and a tail to the speaker if there is one
    PC_DIALOGUE_SPEECH,
    // The game speaking: the dark panel, light words
    PC_DIALOGUE_SYSTEM,
    // A sign: the dark panel with a bar of the accent at its left, its own line breaks kept
    PC_DIALOGUE_SIGN
} PcDialogueStyle;

typedef struct {
    Font *font;
    PcDialogueStyle style;
    // What has been printed: from the page's start to the cursor. NULL for a window with no words yet.
    const u16 *from, *to;
    // How wide the game's own window is for these words, in the font's pixels (0: not known). It tells a line break
    // the writer meant (two short lines one after the other: a question's two halves, a list) from one that only
    // fitted the console's narrow window: the first is kept, the second rewrapped (PcDialogue_Words).
    float sourceWidth;
    // How many lines show at most, the last ones printed: 0 for PC_DIALOGUE_SHOWN. A window whose text the game
    // scrolls a line at a time shows as many lines as the game's own (two).
    u32 maxLines;
    // The words show (a talk window grows open first)
    bool open;
    // Waiting for the confirming key: the mark at the lower right blinks
    bool waiting;
    // Busy (saving): three dots in the mark's place
    bool busy;
    // How far out of sight the window is: 0 in place, 1 hidden under the frame (a sign slides)
    float slide;
    // The speaker's place in the window's own group of logical pixels (PC_UI_ANCHOR_BOTTOM), for the tail
    bool hasSpeaker;
    float speakerX, speakerY;
    // What a click on the window does
    PcUiAction click;
} PcDialogueSpec;

// The tail's base: how wide, and how far in from the window's end (16 and 64 of the game's pixels)
enum { PC_DIALOGUE_TAIL_BASE = 60, PC_DIALOGUE_TAIL_INSET = 240 };
// Where the tail stood, for the diagnostic view
typedef struct {
    bool drawn;
    float tipX, tipY, baseX, left, width, top;
} PcDialogueTail;

// Call between PcDialogue_Begin and PcDialogue_End: they set the anchor the windows are laid out in.
void PcDialogue_Begin(void);
void PcDialogue_End(void);
// One window standing on bottom; index tells apart the windows of one frame (0 to PC_DIALOGUE_WINDOWS - 1). Returns
// the window's top. tail may be NULL.
enum { PC_DIALOGUE_WINDOWS = 4 };
float PcDialogue_Window(const PcDialogueSpec *spec, u32 index, float bottom, PcDialogueTail *tail);
// Where the lowest window stands when nothing has moved it
float PcDialogue_Floor(void);

// A list of choices at the right end of the dialogue's span, over speechTop (PC_UI_HEIGHT when no window is up).
// Rows that do not fit are reached by moving the cursor: the row in hand is always shown. A row that is a label
// takes no click. moreAbove and moreBelow say the game's own list goes on past these rows.
enum { PC_DIALOGUE_CHOICES = 16 };
typedef struct {
    Font *font;
    int count, cursor;
    const u16 *labels[PC_DIALOGUE_CHOICES];
    bool isLabel[PC_DIALOGUE_CHOICES];
    bool moreAbove, moreBelow;
} PcDialogueChoices;
void PcDialogue_Choices(const PcDialogueChoices *choices, float speechTop);

// The pieces, for tests: the words of a printed range without the game's commands (tint is each word's colour
// number, 0 for the window's own ink), and their lines.
typedef struct {
    u32 start, length;
} PcDialogueLine;
enum { PC_DIALOGUE_WORDS = 1024, PC_DIALOGUE_LINES = 8, PC_DIALOGUE_SHOWN = 3 };
// A line break is kept when keepLines says so (a sign), or when the line it ends and the line it begins are both no
// wider than PC_DIALOGUE_SHORT_LINE of sourceWidth (measured to the line's real end, printed yet or not, so that
// the answer does not change while the words appear); otherwise it becomes a space.
#define PC_DIALOGUE_SHORT_LINE 0.55f
u32 PcDialogue_Words(Font *font, const u16 *from, const u16 *to, u16 *out, u8 *tint, u32 max, bool keepLines, float sourceWidth);
// Lines no wider than width. When there are more than PC_DIALOGUE_LINES the last ones are kept: what was printed
// last is what shows.
u32 PcDialogue_Wrap(Font *font, const u16 *words, u32 length, float width, PcDialogueLine lines[PC_DIALOGUE_LINES]);

#endif
