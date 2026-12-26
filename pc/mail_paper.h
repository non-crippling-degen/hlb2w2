#ifndef POKEBW2_PC_MAIL_PAPER_H
#define POKEBW2_PC_MAIL_PAPER_H
#include "system/pms_data.h"
#include "ui_theme.h"

enum { PC_MAIL_SENTENCES = 3 };
typedef struct {
    u32 design;
    PMSData sentences[PC_MAIL_SENTENCES];
    u16 word;
    const u16 *writer;
    u32 writerColor;
} PcMail;
// A Mail as the game shows one to be read: its own paper, 256 by 192 of the game's pixels, with the three sentences,
// the word and the writer's name on it in the paper's own ink, and the words that are pictures. Drawn over rect, in the
// screen's own picture, of which it takes the first 192 rows and the icons below the rest.
void PcMailPaper_Draw(Font *font, const PcMail *mail, PcUiRect rect);
// The envelope of the empty mailbox's upper screen, the same way
void PcMailPaper_DrawEnvelope(PcUiRect rect);
// A Mail being read, over all of a menu's content: the paper large, and beside it who wrote it and what it is
void PcMailPaper_DrawReading(Font *font, const PcMail *mail, PcUiRect area);
// Of the item that a kind of paper is: its icon (16 slots, one for each on the screen at a time), name and description
void PcMailPaper_Icon(u32 design, u32 slot, float x, float y, float size);
void PcMailPaper_Name(Font *font, u32 design, float x, float y, float right, u32 color, PcUiTextRole role);
void PcMailPaper_About(Font *font, u32 design, float left, float top, float right, float bottom);
// When a screen that used any of these has closed
void PcMailPaper_Free(void);
#endif
