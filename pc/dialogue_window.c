#include "dialogue_window.h"

#include <SDL3/SDL.h>

#include "gfl/key.h"
#include "gfl/str.h"
#include "system/printsys.h"
#include "speaker_point.h"
#include "system/wordset.h"
#include "glyph.h"
#include "ui_draw.h"
#include "ui_frame.h"
#include "ui_motion.h"
#include "ui_space.h"
#include "ui_theme.h"
#include "ui_widgets.h"

// Section 14: the window is 1056 wide (never wider than what shows, less the margins), 24 from the bottom or
// the top, at least 156 high, its words 40 in and 24 down, a border of 3 and an inner edge of 2, corners cut by 16.
enum { WINDOW_WIDTH = 1056, EDGE_GAP = 24, MIN_HEIGHT = 156, PAD_X = 40, PAD_Y = 24, CUT = 16, BORDER = 3, EDGE = 2 };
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

float PcDialogue_Edge(bool atTop) {
    return atTop ? bounds[1] + EDGE_GAP : PC_UI_HEIGHT - EDGE_GAP;
}

// The span the windows and the choices share: at 125 % the group shows less than 1056 and its margins
static float Span(void) {
    return SDL_min((float)WINDOW_WIDTH, bounds[2] - bounds[0] - 2 * PC_UI_SPACE_LG);
}
float PcDialogue_Right(void) {
    return (bounds[0] + bounds[2] + Span()) / 2;
}

u32 PcDialogue_Words(const u16 *from, const u16 *to, u16 *out, u8 *tint, u32 max) {
    u32 length = 0;
    u8 colour = 0, chosen = 0;
    const u16 command = GFL_StrCmdGetIdentChar();
    for (const u16 *p = from; p < to && *p != 0xffff && length + 1 < max;) {
        if (*p == command) {
            // The colour command: its number (0 is the window's own ink), or 0xff for the last number again after the
            // command that goes back to the window's ink: "found a Potion" has only the Potion coloured
            const u32 category = GFL_StrCmdGetCommandCategory(p), index = GFL_StrCmdGetCommandIndex(p);
            if (category == STRCMD_CATEGORY_COLOR && index == 0) {
                u16 wanted = GFL_WordSetGetCommandParameter(p, 0);
                if (wanted < 0xff)
                    chosen = (u8)wanted;
                colour = chosen;
            } else if (category == STRCMD_CATEGORY_LAYOUT && index == STRCMD_LAYOUT_RESTORE_COLOR) {
                colour = 0;
            }
            p = GFL_StrCmdSkipCommand(p);
            continue;
        }
        tint[length] = colour;
        out[length++] = *p++;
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

// Whether the picture has the same piece, no wider, in another row
static bool PictureRun(const PcDialoguePicture *picture, u32 row, u32 from, u32 to, u8 colour) {
    const u8 *pixels = picture->pixels + row * picture->stride;
    if ((from && pixels[from - 1] == colour) || (to < picture->width && pixels[to] == colour))
        return false;
    for (u32 i = from; i < to; i++)
        if (pixels[i] != colour)
            return false;
    return true;
}

// A picture of words from the top left of its first line's cells: each of its pixels as large as a glyph's, in pieces as
// wide and as high as one colour goes
static void PictureText(const PcDialoguePicture *picture, float x, float y, bool dark) {
    const u32 height = picture->lines * PC_GLYPH_CELL;
    u32 ink, shadow;
    Ink(0, dark, &ink, &shadow);
    for (u32 row = 0; row < height; row++)
        for (u32 from = 0, to; from < picture->width; from = to) {
            const u8 *run = picture->pixels + row * picture->stride + from;
            for (to = from + 1; to < picture->width && run[to - from] == *run;)
                to++;
            if (!*run || (row && PictureRun(picture, row - 1, from, to, *run)))
                continue;
            u32 foot = row + 1;
            while (foot < height && PictureRun(picture, foot, from, to, *run))
                foot++;
            PcUi_Fill(x + from * PC_DIALOGUE_SCALE, y + row * PC_DIALOGUE_SCALE, (to - from) * PC_DIALOGUE_SCALE, (foot - row) * PC_DIALOGUE_SCALE,
                      -0.6f, *run == PC_GLYPH_LETTER ? ink : shadow, 1);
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

// The tail (section 14): short and in proportion, from the window's edge towards the speaker, up from a window at the
// bottom and down from one at the top (PcSpeakerPoint_Tail has its rule). It is the window's own frame turned towards
// them: border, edge and paper in rows of 4, the outline as thick across the slant as on the window, and at its base its
// paper and edge take the place of the window's line, so that no line crosses it and none shows beside it.
static void Tail(const PcDialogueSpec *spec, u32 index, float left, float width, float y, float height, PcDialogueTail *out) {
    const float way = spec->atTop ? 1 : -1, line = spec->atTop ? y + height : y;
    PcSpeakerTail shape;
    tailDrawn[index] = true;
    if (!PcSpeakerPoint_Tail(line, spec->atTop ? 1 : -1, left + PC_DIALOGUE_TAIL_INSET, left + width - SDL_max(spec->taken, (float)PC_DIALOGUE_TAIL_INSET),
                             spec->speaker, spec->others, spec->otherCount, &tailSide[index], &shape))
        return;
    const float baseWidth = shape.width, base = shape.baseX, tip = shape.tipX, rise = shape.length, tipY = line + way * rise;
    // A row is never thinner than the outline, nor than the slant's step from one row to the next: the point stays whole
    const float thinnest = 4 * SDL_max(1.0f, SDL_fabsf(tip - base) / rise);
    const float leftLean = (tip - (base - baseWidth / 2)) / rise, rightLean = (tip - (base + baseWidth / 2)) / rise;
    const float leftBorder = BORDER * SDL_sqrtf(1 + leftLean * leftLean), rightBorder = BORDER * SDL_sqrtf(1 + rightLean * rightLean);
    const float leftEdge = EDGE * SDL_sqrtf(1 + leftLean * leftLean), rightEdge = EDGE * SDL_sqrtf(1 + rightLean * rightLean);
    for (float out = 0; out < rise; out += 4) {
        float from, to;
        // The rule is written for a tail that goes up
        if (!PcSpeakerPoint_TailRow(base, baseWidth, 0, tip, -rise, -SDL_min(out + 2, rise), &from, &to))
            continue;
        const float row = spec->atTop ? line + out : line - out - 4;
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
    PcUi_Fill(base - baseWidth / 2 + leftBorder, spec->atTop ? line - BORDER : line, baseWidth - leftBorder - rightBorder, BORDER, -0.465f,
              PC_UI_SPEECH_EDGE, 1);
    PcUi_Fill(base - baseWidth / 2 + leftBorder + leftEdge, spec->atTop ? line - BORDER - EDGE : line, baseWidth - leftBorder - rightBorder - leftEdge - rightEdge, BORDER + EDGE, -0.47f,
              PC_UI_SPEECH_PAPER, 1);
    if (out)
        *out = (PcDialogueTail){ true, tip, tipY, base, left, width, y, height };
}

float PcDialogue_Window(const PcDialogueSpec *spec, u32 index, float edge, PcDialogueTail *tail) {
    // Each window of a frame has its own words: the quads keep pointing at nothing of these, but a caller may look
    static u16 words[PC_DIALOGUE_WINDOWS][PC_DIALOGUE_WORDS];
    static u8 tint[PC_DIALOGUE_WINDOWS][PC_DIALOGUE_WORDS];
    if (tail)
        tail->drawn = false;
    if (!spec->font || index >= PC_DIALOGUE_WINDOWS)
        return edge;
    Font *font = spec->font;
    const bool dark = spec->style != PC_DIALOGUE_SPEECH;
    const float pitch = PC_DIALOGUE_PITCH, width = Span(), left = (bounds[0] + bounds[2] - width) / 2;
    float capTop, capBottom;
    PcDialogueText_Capital(font, &capTop, &capBottom);
    PcDialogueLine lines[PC_DIALOGUE_LINES];
    u32 lineCount = 0;
    if (spec->from) {
        u32 length = PcDialogue_Words(spec->from, spec->to, words[index], tint[index], PC_DIALOGUE_WORDS);
        lineCount = PcDialogue_Wrap(font, words[index], length, width - 2 * PAD_X, lines);
    }
    if (spec->picture)
        lineCount = spec->picture->lines;
    // As tall as its lines need, the last of them when there are more than show
    const u32 most = spec->picture ? lineCount : spec->maxLines ? SDL_min(spec->maxLines, (u32)PC_DIALOGUE_LINES) : (u32)PC_DIALOGUE_SHOWN;
    u32 first = lineCount > most ? lineCount - most : 0, shown = lineCount - first;
    const float height = SDL_max((float)MIN_HEIGHT, SDL_max(shown, 2u) * pitch + 2 * PAD_Y);
    // The block of lines (two at least, so that a first line does not move when a second is printed): from the
    // first line's capitals to the last line's foot, centred in the window
    const float capHeight = (capBottom - capTop) * PC_DIALOGUE_SCALE;
    const float blockTop = (height - ((SDL_max(shown, 2u) - 1) * pitch + capHeight)) / 2;
    const float out = spec->slide * (height + EDGE_GAP + PC_UI_SPACE_LG);
    const float y = spec->middle ? (PC_UI_HEIGHT - height) / 2 : spec->atTop ? edge - out : edge - height + out;
    if (spec->style == PC_DIALOGUE_SIGN)
        PcUi_Fill(left + 6, y + 10, 5, height - 20, -0.46f, PC_UI_ACCENT, 1);
    Frame(left, y, width, height, dark);
    if (spec->hasSpeaker && !dark)
        Tail(spec, index, left, width, y, height, tail);
    const float textTop = y + blockTop - capTop * PC_DIALOGUE_SCALE;
    if (spec->picture)
        PictureText(spec->picture, left + PAD_X, textTop, dark);
    for (u32 line = 0; spec->open && !spec->picture && line < shown; line++)
        LineText(font, words[index], tint[index], lines[first + line], left + PAD_X, textTop + line * pitch, dark);
    if (spec->busy) {
        // Three dots, one lit at a time
        const float dotsX = left + width - PAD_X - 28, dotsY = y + height - PAD_Y;
        const Uint64 beat = SDL_GetTicks() / 250 % 3;
        for (unsigned dot = 0; dot < 3; dot++)
            PcUi_Fill(dotsX + dot * 16.0f, dotsY, 8, 8, -0.47f, dark ? PC_UI_ACCENT : PC_UI_DIALOGUE_INK, dot == beat ? 1 : 0.35f);
    } else if (spec->waiting) {
        // The key that reads on, in the lower right corner
        PcUiFrame_ReadOnKey(font, PAD_BUTTON_A, left + width - PC_UI_SPACE_LG, y + height - PC_UI_SPACE_LG - 18, dark);
    }
    PcUi_Control(PcUi_CutShape((PcUiRect){ left, y, width, height }, CUT), spec->click);
    return spec->atTop ? y + height : y;
}

static u32 Length(const u16 *text) {
    u32 length = 0;
    while (text[length] != 0xffff)
        length++;
    return length;
}

u32 PcDialogue_ChoiceWords(const u16 *label, u16 *out, u32 max, u32 *aside) {
    u8 tint[PC_DIALOGUE_CHOICE_WORDS];
    const u16 command = GFL_StrCmdGetIdentChar(), *end = label + Length(label), *split = label;
    max = SDL_min(max, (u32)PC_DIALOGUE_CHOICE_WORDS);
    while (split < end && !(*split == command && GFL_StrCmdGetCommandCategory(split) == STRCMD_CATEGORY_LAYOUT &&
                            GFL_StrCmdGetCommandIndex(split) == STRCMD_LAYOUT_ALIGN_RIGHT))
        split = *split == command ? GFL_StrCmdSkipCommand(split) : split + 1;
    *aside = PcDialogue_Words(label, split, out, tint, max);
    return *aside + (split < end ? PcDialogue_Words(split, end, out + *aside, tint, max - *aside) : 0);
}

void PcDialogue_Panel(PcUiRect rect, bool dark) {
    Frame(rect.x, rect.y, rect.width, rect.height, dark);
}

// Each answer's words, and what of them stands at the row's right end (a price)
static u16 rows[PC_DIALOGUE_CHOICES][PC_DIALOGUE_CHOICE_WORDS];
static u32 lengths[PC_DIALOGUE_CHOICES], asides[PC_DIALOGUE_CHOICES];

float PcDialogue_ChoicesWidth(const PcDialogueChoices *choices) {
    float longest = 0;
    for (int i = 0; i < SDL_min(choices->count, PC_DIALOGUE_CHOICES); i++) {
        lengths[i] = asides[i] = 0;
        if (choices->pictures)
            longest = SDL_max(longest, choices->pictures[i].width * PC_DIALOGUE_SCALE);
        if (choices->pictures || !choices->labels[i])
            continue;
        lengths[i] = PcDialogue_ChoiceWords(choices->labels[i], rows[i], PC_DIALOGUE_CHOICE_WORDS, &asides[i]);
        longest = SDL_max(longest, PcDialogueText_Width(choices->font, rows[i], lengths[i]) + (asides[i] < lengths[i] ? 2 * CHOICE_LEFT : 0));
    }
    // As wide as the longest answer needs: the mark's place, the answer, 24 after it; never wider than the span
    return SDL_clamp(longest + CHOICE_LEFT + 24 + 12, 240.0f, Span());
}

void PcDialogue_Choices(const PcDialogueChoices *choices, float speechTop, float speechFoot) {
    Font *font = choices->font;
    const int count = SDL_min(choices->count, PC_DIALOGUE_CHOICES);
    if (!font || count <= 0)
        return;
    const float width = PcDialogue_ChoicesWidth(choices);
    // Against the window that asks, inside what the group shows at this interface scale: across, within the windows'
    // span; down, between the field's bar or a window at the top and the window at the bottom or the frame's foot
    const bool under = speechFoot > PC_DIALOGUE_NO_FOOT && speechTop >= PC_UI_HEIGHT;
    const float bottom = speechTop < PC_UI_HEIGHT ? speechTop - PC_DIALOGUE_CHOICES_GAP : PC_UI_HEIGHT - PC_UI_SPACE_LG;
    const float top = speechFoot > PC_DIALOGUE_NO_FOOT ? speechFoot + PC_DIALOGUE_CHOICES_GAP : bounds[1] + 36 + PC_UI_SPACE_LG;
    int fit = (int)((bottom - top - 2 * PC_UI_SPACE_SM) / CHOICE_ROW);
    fit = SDL_clamp(fit, 1, count);
    static int first;
    first = (int)PcUi_ListStart((unsigned)SDL_max(first, 0), (unsigned)SDL_max(choices->cursor, 0), (unsigned)fit, (unsigned)count);
    const float height = fit * (float)CHOICE_ROW + 2 * PC_UI_SPACE_SM;
    float capTop, capBottom;
    PcDialogueText_Capital(font, &capTop, &capBottom);
    const float x = PcDialogue_Right() - width, y = under ? top : bottom - height;
    const bool dark = choices->dark;
    // Section 17: the list comes from the right, its rows one after the other, eight apart at most. A row is known by its
    // place, so that scrolling brings none up again
    const unsigned list = (unsigned)count << 8 | (unsigned)dark << 16;
    const float up = PcUi_Shown(&first, list, 0, PC_UI_MOTION_PANEL), away = (1 - up) * PC_UI_MOTION_TRAVEL;
    PcUiMotion motion = PcUi_MotionBegin();
    Frame(x, y, width, height, dark);
    PcUi_MotionEnd(motion, away, 0, up);
    for (int k = 0; k < fit; k++) {
        int i = first + k;
        const PcUiRect row = { x + 6, y + PC_UI_SPACE_SM + k * (float)CHOICE_ROW, width - 12, CHOICE_ROW };
        const float in = PcUi_Shown(&first, list | (unsigned)(k + 1), SDL_min(k, 7) * PC_UI_MOTION_STAGGER, PC_UI_MOTION_PANEL);
        motion = PcUi_MotionBegin();
        if (i == choices->cursor) {
            // The chosen row takes its colours from the panel's own
            const float lit = PcUi_Lit(row);
            const u32 ground = dark ? PC_UI_PANEL : PC_UI_SPEECH_PAPER;
            PcUi_CutPanel(row.x, row.y + 2, row.width, row.height - 4, 6, PcUi_Mix(ground, dark ? PC_UI_ACCENT_DEEP : PC_UI_ACCENT_PALE, lit), 1,
                          PcUi_Mix(ground, dark ? PC_UI_ACCENT_PALE : PC_UI_ACCENT_DEEP, lit), 2, -0.46f);
            PcUi_Fill(row.x + 8, row.y + 14, 6, row.height - 28, -0.47f, dark ? PC_UI_ACCENT_PALE : PC_UI_ACCENT_DEEP, lit);
        }
        const float capHeight = (capBottom - capTop) * PC_DIALOGUE_SCALE, textTop = row.y + (row.height - capHeight) / 2 - capTop * PC_DIALOGUE_SCALE;
        // Left-aligned after the mark, its capitals centred in the row; words longer than the widest row are cut
        // and end in three dots, at their full size
        if (choices->pictures) {
            PictureText(&choices->pictures[i], x + CHOICE_LEFT, textTop, dark);
        } else if (choices->labels[i]) {
            static u16 cut[PC_DIALOGUE_CHOICE_WORDS + 3];
            const u16 *words = rows[i];
            u32 length = asides[i];
            const float ends = row.x + row.width - 24, aside = PcDialogueText_Width(font, rows[i] + length, lengths[i] - length);
            const float room = ends - (x + CHOICE_LEFT) - (aside ? aside + CHOICE_LEFT : 0);
            if (PcDialogueText_Width(font, words, length) > room) {
                SDL_memcpy(cut, words, length * sizeof(u16));
                do {
                    length--;
                    cut[length] = cut[length + 1] = cut[length + 2] = '.';
                } while (length > 1 && PcDialogueText_Width(font, cut, length + 3) > room);
                words = cut;
                length += 3;
            }
            const u32 ink = dark ? (choices->isLabel[i] ? PC_UI_MUTED : PC_UI_SYSTEM_INK)
                                 : (choices->isLabel[i] ? PC_UI_DIALOGUE_MUTED : PC_UI_DIALOGUE_INK);
            const u32 shadow = dark ? PC_UI_SYSTEM_SHADOW : choices->isLabel[i] ? PC_UI_DIALOGUE_MUTED_SHADOW : PC_UI_DIALOGUE_SHADOW;
            PcDialogueText_Draw(font, words, length, x + CHOICE_LEFT, textTop, ink, shadow, -0.6f);
            PcDialogueText_Draw(font, rows[i] + asides[i], lengths[i] - asides[i], ends - aside, textTop, ink, shadow, -0.6f);
        }
        PcUi_MotionEnd(motion, (1 - in) * PC_UI_MOTION_TRAVEL, 0, in);
        if (!choices->isLabel[i])
            PcUi_Control(PcUi_CutShape(row, 6), (PcUiAction){ PC_UI_ACTION_ROW, i });
    }
    // More above or below, in these rows or in the game's own list: a mark at that edge
    motion = PcUi_MotionBegin();
    for (int end = 0; end < 2; end++)
        if (end ? first + fit < count || choices->moreBelow : first > 0 || choices->moreAbove)
            for (int step = 0; step < 3; step++)
                PcUi_Fill(x + width / 2 - 9 + step * 3, end ? y + height - 9 + step * 2 - 4 : y + 9 - step * 2, 18 - step * 6, 2, -0.47f,
                          dark ? PC_UI_ACCENT : PC_UI_ACCENT_DEEP, 1);
    PcUi_MotionEnd(motion, away, 0, up);
}
