#include "dialogue_window.h"

#include <SDL3/SDL.h>

#include "gfl/str.h"
#include "system/printsys.h"
#include "speaker_point.h"
#include "system/wordset.h"
#include "ui_space.h"
#include "ui_theme.h"
#include "ui_widgets.h"

// Section 14: the window is 1056 wide (never wider than what shows, less the margins), 24 above the bottom, at
// least 156 high, its words 40 in and 24 down, a border of 3 and an inner edge of 2, corners cut by 16.
enum { WINDOW_WIDTH = 1056, BOTTOM_GAP = 24, MIN_HEIGHT = 156, PAD_X = 40, PAD_Y = 24, CUT = 16, BORDER = 3, EDGE = 2 };
// A choice's row is one line of dialogue high; its words start 40 in, after the mark
enum { CHOICE_ROW = 60, CHOICE_LEFT = 40 };

static PcUiAnchor anchorBefore;
static float bounds[4];

// The end of each window its tail stands at (PcSpeakerPoint_Tail), kept from frame to frame while the tail shows
static int tailSide[PC_DIALOGUE_WINDOWS];
static bool tailDrawn[PC_DIALOGUE_WINDOWS];

void PcDialogue_Begin(void) {
    for (u32 i = 0; i < PC_DIALOGUE_WINDOWS; i++) {
        if (!tailDrawn[i])
            tailSide[i] = 0;
        tailDrawn[i] = false;
    }
    anchorBefore = PcUiSpace_Anchor(PC_UI_ANCHOR_BOTTOM);
    PcUiSpace_Visible(PcUiSpace_Get(), PC_UI_ANCHOR_BOTTOM, bounds);
}

void PcDialogue_End(void) {
    PcUiSpace_Anchor(anchorBefore);
}

float PcDialogue_Floor(void) {
    return PC_UI_HEIGHT - BOTTOM_GAP;
}

// The span the windows and the choices share: at 125 % the group shows less than 1056 and its margins
static float Span(void) {
    return SDL_min((float)WINDOW_WIDTH, bounds[2] - bounds[0] - 2 * PC_UI_SPACE_LG);
}

// How wide the line from p stands in the font's pixels, to its break, the next command or the text's end
static float SourceLine(Font *font, const u16 *p, u16 command) {
    u32 count = 0;
    while (p[count] != 0xffff && p[count] != 0xfffe && p[count] != command)
        count++;
    return PcDialogueText_Width(font, p, count) / PC_DIALOGUE_SCALE;
}

u32 PcDialogue_Words(Font *font, const u16 *from, const u16 *to, u16 *out, u8 *tint, u32 max, bool keepLines, float sourceWidth) {
    u32 length = 0;
    u8 colour = 0;
    const u16 command = GFL_StrCmdGetIdentChar();
    // Where the line being read began, in the game's text
    const u16 *lineStart = from;
    for (const u16 *p = from; p < to && *p != 0xffff && length + 1 < max;) {
        if (*p == command) {
            // The colour command: its number, or the window's own ink again (0, or 0xff)
            if (GFL_StrCmdGetCommandCategory(p) == STRCMD_CATEGORY_COLOR && GFL_StrCmdGetCommandIndex(p) == 0) {
                u16 wanted = GFL_WordSetGetCommandParameter(p, 0);
                colour = wanted >= 0xff ? 0 : (u8)wanted;
            }
            p = GFL_StrCmdSkipCommand(p);
            continue;
        }
        if (*p == 0xfffe) {
            // Meant, or only made to fit the console's window
            bool meant = keepLines;
            if (!meant && font && sourceWidth > 0) {
                const float limit = sourceWidth * PC_DIALOGUE_SHORT_LINE;
                // The line just ended is measured without its commands' own width: they have none
                u32 count = (u32)(p - lineStart);
                meant = PcDialogueText_Width(font, lineStart, count) / PC_DIALOGUE_SCALE <= limit && p[1] != 0xffff && p[1] != 0xfffe &&
                        SourceLine(font, p + 1, command) <= limit;
            }
            if (meant) {
                tint[length] = colour;
                out[length++] = 0xfffe;
            } else if (length && out[length - 1] != ' ') {
                tint[length] = colour;
                out[length++] = ' ';
            }
            lineStart = p + 1;
        } else {
            tint[length] = colour;
            out[length++] = *p;
        }
        p++;
    }
    out[length] = 0xffff;
    return length;
}

u32 PcDialogue_Wrap(Font *font, const u16 *words, u32 length, float width, PcDialogueLine lines[PC_DIALOGUE_LINES]) {
    u32 count = 0, start = 0;
    while (start < length) {
        u32 end = start, next = length;
        bool found = false;
        // Widths add up along the line: each character is measured once
        float span = 0;
        for (u32 i = start; i <= length; i++) {
            if (i != length && words[i] != ' ' && words[i] != 0xfffe) {
                span += PcDialogueText_Width(font, words + i, 1);
                continue;
            }
            if (span > width)
                break;
            end = i;
            next = i + 1;
            found = true;
            if (i != length && words[i] == 0xfffe)
                break;
            if (i != length)
                span += PcDialogueText_Width(font, words + i, 1);
        }
        if (!found) {
            // One word wider than the line: as many of its characters as fit, at least one
            end = start + 1;
            span = PcDialogueText_Width(font, words + start, 1);
            while (end < length && words[end] != ' ' && words[end] != 0xfffe &&
                   span + PcDialogueText_Width(font, words + end, 1) <= width)
                span += PcDialogueText_Width(font, words + end++, 1);
            next = end < length && (words[end] == ' ' || words[end] == 0xfffe) ? end + 1 : end;
        }
        if (count == PC_DIALOGUE_LINES) {
            SDL_memmove(lines, lines + 1, (PC_DIALOGUE_LINES - 1) * sizeof(*lines));
            count--;
        }
        lines[count++] = (PcDialogueLine){ start, end - start };
        start = next;
    }
    return count;
}

// The words of a colour command keep their colour, letter and shadow: red, blue and green as pairs for the pale
// window; on the dark panel light letters over its one shadow. A number the game's messages do not use takes the
// accent
static void Ink(u8 colour, bool dark, u32 *ink, u32 *shadow) {
    static const u32 pale[][2] = { { PC_UI_DIALOGUE_INK, PC_UI_DIALOGUE_SHADOW },
                                   { PC_UI_SPEECH_RED, PC_UI_SPEECH_RED_SHADOW },
                                   { PC_UI_SPEECH_BLUE, PC_UI_SPEECH_BLUE_SHADOW },
                                   { PC_UI_SPEECH_GREEN, PC_UI_SPEECH_GREEN_SHADOW } };
    static const u32 light[] = { PC_UI_SYSTEM_INK, PC_UI_SYSTEM_RED, PC_UI_SYSTEM_BLUE, PC_UI_SYSTEM_GREEN };
    if (colour > 3) {
        *ink = PC_UI_ACCENT;
        *shadow = dark ? PC_UI_SYSTEM_SHADOW : PC_UI_DIALOGUE_SHADOW;
    } else {
        *ink = dark ? light[colour] : pale[colour][0];
        *shadow = dark ? PC_UI_SYSTEM_SHADOW : pale[colour][1];
    }
}

// One line, a run of one colour at a time, from the top left of its glyphs' cells
static void LineText(Font *font, const u16 *words, const u8 *tint, PcDialogueLine line, float x, float y, bool dark) {
    u32 at = line.start, end = line.start + line.length;
    while (at < end) {
        u32 stop = at + 1, ink, shadow;
        while (stop < end && tint[stop] == tint[at])
            stop++;
        Ink(tint[at], dark, &ink, &shadow);
        PcDialogueText_Draw(font, words + at, stop - at, x, y, ink, shadow, -0.6f);
        x += PcDialogueText_Width(font, words + at, stop - at);
        at = stop;
    }
}

// The window's two panels: pale for speech and choices, dark for the game's own voice
static void Frame(float x, float y, float width, float height, bool dark) {
    if (dark) {
        PcUi_CutPanel(x, y, width, height, CUT, PC_UI_PANEL_LINE, 1, PC_UI_BORDER, BORDER, -0.44f);
        PcUi_CutPanel(x + BORDER, y + BORDER, width - 2 * BORDER, height - 2 * BORDER, CUT - 2, PC_UI_PANEL, 1, PC_UI_PANEL_LINE, EDGE, -0.45f);
    } else {
        PcUi_CutPanel(x, y, width, height, CUT, PC_UI_SPEECH_EDGE, 1, PC_UI_SPEECH_BORDER, BORDER, -0.44f);
        PcUi_CutPanel(x + BORDER, y + BORDER, width - 2 * BORDER, height - 2 * BORDER, CUT - 2, PC_UI_SPEECH_PAPER, 1, PC_UI_SPEECH_EDGE, EDGE, -0.45f);
    }
}

// The tail (section 14), as the game draws it: long and thin, from a base near the window's end on the speaker's side
// up to the speaker's feet. It is the window's own frame turned upwards: border, edge and paper in rows of 4, the
// outline as thick across the slant as on the window, and at its base its paper and edge take the place of the
// window's top line, so that no line crosses it and none shows beside it.
static void Tail(const PcDialogueSpec *spec, u32 index, float left, float width, float y, PcDialogueTail *out) {
    const float baseWidth = PC_DIALOGUE_TAIL_BASE;
    // Its tip is 8 under where the speaker stands, never lower than 16 over the window
    const float tipY = SDL_clamp(spec->speakerY + 8, bounds[1] + 8, y - 16), rise = y - tipY;
    float tip, base;
    PcSpeakerPoint_Tail(spec->speakerX, left, width, PC_DIALOGUE_TAIL_INSET, baseWidth, rise, bounds[0], bounds[2], &tailSide[index], &tip, &base);
    tailDrawn[index] = true;
    // A row is never thinner than the outline, nor than the slant's step from one row to the next: the point stays whole
    const float thinnest = 4 * SDL_max(1.0f, SDL_fabsf(tip - base) / rise);
    const float leftLean = (tip - (base - baseWidth / 2)) / rise, rightLean = (tip - (base + baseWidth / 2)) / rise;
    const float leftBorder = BORDER * SDL_sqrtf(1 + leftLean * leftLean), rightBorder = BORDER * SDL_sqrtf(1 + rightLean * rightLean);
    const float leftEdge = EDGE * SDL_sqrtf(1 + leftLean * leftLean), rightEdge = EDGE * SDL_sqrtf(1 + rightLean * rightLean);
    for (float row = y - 4; row > tipY - 4; row -= 4) {
        float from, to;
        if (!PcSpeakerPoint_TailRow(base, baseWidth, y, tip, tipY, SDL_max(row + 2, tipY), &from, &to))
            continue;
        if (to - from < thinnest) {
            const float middle = (from + to) / 2;
            from = middle - thinnest / 2;
            to = middle + thinnest / 2;
            // Not past the speaker
            if (tip > base)
                to = SDL_min(to, tip + 2);
            else
                from = SDL_max(from, tip - 2);
        }
        PcUi_Fill(from, row, to - from, 4, -0.46f, PC_UI_SPEECH_BORDER, 1);
        if (to - from > leftBorder + rightBorder)
            PcUi_Fill(from + leftBorder, row, to - from - leftBorder - rightBorder, 4, -0.465f, PC_UI_SPEECH_EDGE, 1);
        if (to - from > leftBorder + rightBorder + leftEdge + rightEdge)
            PcUi_Fill(from + leftBorder + leftEdge, row, to - from - leftBorder - rightBorder - leftEdge - rightEdge, 4, -0.47f,
                      PC_UI_SPEECH_PAPER, 1);
    }
    PcUi_Fill(base - baseWidth / 2 + leftBorder, y, baseWidth - leftBorder - rightBorder, BORDER, -0.465f, PC_UI_SPEECH_EDGE, 1);
    PcUi_Fill(base - baseWidth / 2 + leftBorder + leftEdge, y, baseWidth - leftBorder - rightBorder - leftEdge - rightEdge, BORDER + EDGE, -0.47f,
              PC_UI_SPEECH_PAPER, 1);
    if (out)
        *out = (PcDialogueTail){ true, tip, tipY, base, left, width, y };
}

float PcDialogue_Window(const PcDialogueSpec *spec, u32 index, float bottom, PcDialogueTail *tail) {
    // Each window of a frame has its own words: the quads keep pointing at nothing of these, but a caller may look
    static u16 words[PC_DIALOGUE_WINDOWS][PC_DIALOGUE_WORDS];
    static u8 tint[PC_DIALOGUE_WINDOWS][PC_DIALOGUE_WORDS];
    if (tail)
        tail->drawn = false;
    if (!spec->font || index >= PC_DIALOGUE_WINDOWS)
        return bottom;
    Font *font = spec->font;
    const bool dark = spec->style != PC_DIALOGUE_SPEECH;
    const float pitch = PC_DIALOGUE_PITCH, width = Span(), left = (bounds[0] + bounds[2] - width) / 2;
    float capTop, capBottom;
    PcDialogueText_Capital(font, &capTop, &capBottom);
    PcDialogueLine lines[PC_DIALOGUE_LINES];
    u32 lineCount = 0;
    if (spec->from) {
        u32 length = PcDialogue_Words(font, spec->from, spec->to, words[index], tint[index], PC_DIALOGUE_WORDS, spec->style == PC_DIALOGUE_SIGN,
                                      spec->sourceWidth);
        lineCount = PcDialogue_Wrap(font, words[index], length, width - 2 * PAD_X, lines);
    }
    // As tall as its lines need, the last of them when there are more than show
    const u32 most = spec->maxLines ? SDL_min(spec->maxLines, (u32)PC_DIALOGUE_LINES) : (u32)PC_DIALOGUE_SHOWN;
    u32 first = lineCount > most ? lineCount - most : 0, shown = lineCount - first;
    const float height = SDL_max((float)MIN_HEIGHT, SDL_max(shown, 2u) * pitch + 2 * PAD_Y);
    // The block of lines (two at least, so that a first line does not move when a second is printed): from the
    // first line's capitals to the last line's foot, centred in the window
    const float capHeight = (capBottom - capTop) * PC_DIALOGUE_SCALE;
    const float blockTop = (height - ((SDL_max(shown, 2u) - 1) * pitch + capHeight)) / 2;
    const float y = bottom - height + spec->slide * (height + BOTTOM_GAP + PC_UI_SPACE_LG);
    if (spec->style == PC_DIALOGUE_SIGN)
        PcUi_Fill(left + 6, y + 10, 5, height - 20, -0.46f, PC_UI_ACCENT, 1);
    Frame(left, y, width, height, dark);
    if (spec->hasSpeaker && !dark)
        Tail(spec, index, left, width, y, tail);
    const float textTop = y + blockTop - capTop * PC_DIALOGUE_SCALE;
    for (u32 line = 0; spec->open && line < shown; line++)
        LineText(font, words[index], tint[index], lines[first + line], left + PAD_X, textTop + line * pitch, dark);
    const u32 markColour = dark ? PC_UI_ACCENT : PC_UI_DIALOGUE_INK;
    const float markX = left + width - PAD_X - 4, markY = y + height - PAD_Y - 4;
    if (spec->busy) {
        // Three dots, one lit at a time
        const Uint64 beat = SDL_GetTicks() / 250 % 3;
        for (unsigned dot = 0; dot < 3; dot++)
            PcUi_Fill(markX - 24 + dot * 16.0f, markY + 4, 8, 8, -0.47f, markColour, dot == beat ? 1 : 0.35f);
    } else if (spec->waiting && PcUi_Blink(500)) {
        // Waiting for the confirming key: a mark at the lower right, which blinks
        for (int step = 0; step < 4; step++)
            PcUi_Fill(markX + step * 4, markY + step * 4, 28 - step * 8, 4, -0.47f, markColour, 1);
    }
    PcUi_Control(PcUi_CutShape((PcUiRect){ left, y, width, height }, CUT), spec->click);
    return y;
}

static u32 Length(const u16 *text) {
    u32 length = 0;
    while (text[length] != 0xffff)
        length++;
    return length;
}

void PcDialogue_Choices(const PcDialogueChoices *choices, float speechTop) {
    Font *font = choices->font;
    const int count = SDL_min(choices->count, PC_DIALOGUE_CHOICES);
    if (!font || count <= 0)
        return;
    float longest = 0;
    for (int i = 0; i < count; i++)
        if (choices->labels[i])
            longest = SDL_max(longest, PcDialogueText_Width(font, choices->labels[i], Length(choices->labels[i])));
    // Inside what the group shows at this interface scale, whether or not a window stands under it: across, within
    // the windows' span; down, from 16 under the field's bar to 16 over the window (or the frame's bottom)
    const float span = Span();
    const float bottom = SDL_min(speechTop, (float)PC_UI_HEIGHT) - PC_UI_SPACE_LG;
    const float top = bounds[1] + 36 + PC_UI_SPACE_LG;
    int fit = (int)((bottom - top - 2 * PC_UI_SPACE_SM) / CHOICE_ROW);
    fit = SDL_clamp(fit, 1, count);
    static int first;
    first = (int)PcUi_ListStart((unsigned)SDL_max(first, 0), (unsigned)SDL_max(choices->cursor, 0), (unsigned)fit, (unsigned)count);
    // As wide as the longest answer needs: the mark's place, the answer, 24 after it; never wider than the span
    const float width = SDL_clamp(longest + CHOICE_LEFT + 24 + 12, 240.0f, SDL_min(640.0f, span)), height = fit * (float)CHOICE_ROW + 2 * PC_UI_SPACE_SM;
    float capTop, capBottom;
    PcDialogueText_Capital(font, &capTop, &capBottom);
    const float x = (bounds[0] + bounds[2] + span) / 2 - width, y = bottom - height;
    Frame(x, y, width, height, false);
    for (int k = 0; k < fit; k++) {
        int i = first + k;
        const PcUiRect row = { x + 6, y + PC_UI_SPACE_SM + k * (float)CHOICE_ROW, width - 12, CHOICE_ROW };
        if (i == choices->cursor) {
            PcUi_CutPanel(row.x, row.y + 2, row.width, row.height - 4, 6, PC_UI_ACCENT_PALE, 1, PC_UI_ACCENT_DEEP, 2, -0.46f);
            PcUi_Fill(row.x + 8, row.y + 14, 6, row.height - 28, -0.47f, PC_UI_ACCENT_DEEP, 1);
        }
        // Left-aligned after the mark, its capitals centred in the row; words longer than the widest row are cut
        // and end in three dots, at their full size
        if (choices->labels[i]) {
            static u16 cut[96];
            const u16 *words = choices->labels[i];
            u32 length = Length(words);
            const float room = row.width - (CHOICE_LEFT - 6) - 24;
            if (PcDialogueText_Width(font, words, length) > room) {
                length = SDL_min(length, (u32)SDL_arraysize(cut) - 4);
                SDL_memcpy(cut, words, length * sizeof(u16));
                do {
                    length--;
                    cut[length] = cut[length + 1] = cut[length + 2] = '.';
                } while (length > 1 && PcDialogueText_Width(font, cut, length + 3) > room);
                words = cut;
                length += 3;
            }
            const float capHeight = (capBottom - capTop) * PC_DIALOGUE_SCALE;
            PcDialogueText_Draw(font, words, length, x + CHOICE_LEFT, row.y + (row.height - capHeight) / 2 - capTop * PC_DIALOGUE_SCALE,
                                choices->isLabel[i] ? PC_UI_DIALOGUE_MUTED : PC_UI_DIALOGUE_INK,
                                choices->isLabel[i] ? PC_UI_DIALOGUE_MUTED_SHADOW : PC_UI_DIALOGUE_SHADOW, -0.6f);
        }
        if (!choices->isLabel[i])
            PcUi_Control(PcUi_CutShape(row, 6), (PcUiAction){ PC_UI_ACTION_ROW, i });
    }
    // More above or below, in these rows or in the game's own list: a mark at that edge
    for (int end = 0; end < 2; end++)
        if (end ? first + fit < count || choices->moreBelow : first > 0 || choices->moreAbove)
            for (int step = 0; step < 3; step++)
                PcUi_Fill(x + width / 2 - 9 + step * 3, end ? y + height - 9 + step * 2 - 4 : y + 9 - step * 2, 18 - step * 6, 2, -0.47f,
                          PC_UI_ACCENT_DEEP, 1);
}
