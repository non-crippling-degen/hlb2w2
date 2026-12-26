#ifndef POKEBW2_PC_UI_DRAW_H
#define POKEBW2_PC_UI_DRAW_H

#include "types.h"
#include "struct_decls.h"
#include <stdbool.h>

enum {
    PC_UI_WIDTH = 1280,
    PC_UI_HEIGHT = 720,
    // The port's pictures have memory of their own, apart from the console's texture memory, in three parts that
    // never overlap (checked below). Who writes each:
    //   atlas     512 by 256 at 0: three quadrants of glyph masks (pc/ui_draw.c) and one of icons (pc/ui_assets.c,
    //             pc/party_view.c, pc/box_ui.c, pc/dex_ui.c: one screen's at a time, redrawn each frame)
    //   picture   256 by 256 at 256K: one screen's own picture at a time (the map, the Trainer Card, the Pokédex,
    //             the Box's wallpaper icons, the title)
    //   dialogue  256 by 256 at 384K: the dialogue's glyph masks (pc/dialogue_text.c), nobody else's
    PC_UI_TEX_BYTES = 512 * 1024,
    PC_UI_ATLAS_BASE = 0,
    PC_UI_ATLAS_WIDTH = 512,
    PC_UI_ATLAS_HEIGHT = 256,
    PC_UI_PICTURE_BASE = 256 * 1024,
    PC_UI_PICTURE_SIDE = 256,
    PC_UI_DIALOGUE_BASE = 384 * 1024,
    PC_UI_DIALOGUE_SIDE = 256
};
// The three parts fit one after another (C99 has no static assertion: an array of -1 does not compile)
typedef char PcUiTextureRangesFit[PC_UI_ATLAS_BASE + PC_UI_ATLAS_WIDTH * PC_UI_ATLAS_HEIGHT * 2 <= PC_UI_PICTURE_BASE &&
                                  PC_UI_PICTURE_BASE + PC_UI_PICTURE_SIDE * PC_UI_PICTURE_SIDE * 2 <= PC_UI_DIALOGUE_BASE &&
                                  PC_UI_DIALOGUE_BASE + PC_UI_DIALOGUE_SIDE * PC_UI_DIALOGUE_SIDE * 2 <= PC_UI_TEX_BYTES
                                      ? 1
                                      : -1];
extern u8 PcUiTextures[PC_UI_TEX_BYTES];
typedef enum { PC_UI_FONT_REGULAR, PC_UI_FONT_BOLD, PC_UI_FONT_HEADING, PC_UI_FONT_COUNT } PcUiFont;

// basePath is the asset root, including its trailing directory separator.
bool PcUi_LoadFonts(const char *basePath);
void PcUi_Shutdown(void);
bool PcUi_Begin(void);
// Whether something has begun this frame's text and pictures already: beginning again would take them back
bool PcUi_Started(void);
void PcUi_NewFrame(void);
// Text drawn from here on goes in front of panels as deep as -0.69, which cover the text drawn before: for a
// question over a whole screen. Until the next frame, or until it is turned off.
void PcUi_FrontText(bool front);
u32 PcUi_FontTexture(void);
// The screen's own picture, 256 by 256, at PcUiTextures + PC_UI_PICTURE_BASE
u32 PcUi_PictureTexture(void);
void PcUi_Quad(float x, float y, float width, float height, float depth, float red, float green, float blue,
               u32 texture, float u, float v, float textureWidth, float textureHeight);
void PcUi_Solid(float x, float y, float width, float height, u32 color, float alpha);
// The layout view (pc/UI_DESIGN.md, section 19), asked for with POKEBW2_UI_DEBUG_LAYOUT: 0 off, 1 the rectangles of
// controls and of centred text with their middle lines, 2 with the screen's margins and a grid of 16 as well
// A colour part of the way from one to another, 0 to 1: a lit edge of a bar, a faded tone
u32 PcUi_Mix(u32 from, u32 to, float amount);
float PcUi_CapitalHeight(Font *font, PcUiFont style);
// A band leaning to the right as it rises, drawn in steps of the canvas's pixels: the port's diagonal accent.
// lean is how far its top stands to the right of its bottom.
void PcUi_Slant(float x, float y, float width, float height, float lean, float depth, u32 color, float alpha);
// Where what is drawn from here on is moved to: every quad, picture and hit shape is shifted by this many logical
// pixels until it is set back to (0, 0). A screen uses it to stand a block laid out elsewhere inside one of its
// columns. Returned to nothing at the start of each frame.
void PcUi_Origin(float x, float y);
float PcUi_OriginX(void);
float PcUi_OriginY(void);
int PcUi_DebugLayout(void);
// The layout view's check of what was written this tick: text cut by its box, made much smaller to fit, outside the
// window or over other text is logged, each once
void PcUi_AuditText(void);
// A rectangle's outline, one logical pixel wide, in front of everything; with its middle line across if asked
void PcUi_DebugRect(float x, float y, float width, float height, u32 color, bool middle);
// A flat rectangle at a depth of its own: behind the text at -0.40 and nearer at lower values.
void PcUi_Fill(float x, float y, float width, float height, float depth, u32 color, float alpha);
// A panel with its top left and bottom right corners cut away in steps of the canvas's pixels, the shape of the
// port's controls: a border of the given width around a fill. PcUi_CutShape gives the same outline for hit tests.
void PcUi_CutPanel(float x, float y, float width, float height, float cut, u32 fill, float fillAlpha, u32 border,
                   float borderWidth, float depth);
float PcUi_Text(Font *font, const u16 *text, float x, float y, float right, float bottom, u32 color, float scale,
                PcUiFont style);
// Fitted labels stay on one line; explicit newlines become spaces. The scale is an upper bound.
// alignment is 0 for left, 0.5 for centered ink, or 1 for right-aligned ink.
void PcUi_AlignedText(Font *font, const u16 *text, float left, float y, float right, float bottom, u32 color,
                      float scale, PcUiFont style, float alignment);
void PcUi_AlignedLabel(Font *font, const char *text, float left, float y, float right, float bottom, u32 color,
                       float scale, PcUiFont style, float alignment);
void PcUi_FittedText(Font *font, const u16 *text, float x, float y, float right, float bottom, u32 color, float scale,
                     PcUiFont style);
void PcUi_FittedLabel(Font *font, const char *text, float x, float y, float right, float bottom, u32 color, float scale,
                      PcUiFont style);
// Paragraphs reflow DS hard line breaks as spaces, unlike PcUi_Text's explicit newlines.
// Reflow the complete paragraph, reducing scale only if its wrapped glyphs exceed the rectangle.
void PcUi_FittedParagraph(Font *font, const u16 *text, float x, float y, float right, float bottom, u32 color,
                          float scale, float lineHeight, PcUiFont style);
void PcUi_Paragraph(Font *font, const u16 *text, float x, float y, float right, float bottom, u32 color, float scale,
                    float lineHeight);
void PcUi_StyledLabel(Font *font, const char *text, float x, float y, float right, float bottom, u32 color, float scale,
                      PcUiFont style);
void PcUi_Label(Font *font, const char *text, float x, float y, float right, float bottom, u32 color, float scale);
// Single-line metrics flatten explicit line breaks exactly as the fitted widgets do.
// The row of a font's cell that runs through the middle of its capitals, from their top to the line they stand on.
// A line of text is centred on this row, so that words with and without tails sit at one height.
float PcUi_CapitalMiddle(Font *font, PcUiFont style);
float PcUi_SingleLineTextWidth(Font *font, const u16 *text, PcUiFont style, float scale);
float PcUi_SingleLineLabelWidth(Font *font, const char *text, PcUiFont style, float scale);
float PcUi_LabelWidth(Font *font, const char *text, PcUiFont style, float scale);
float PcUi_TextWidth(Font *font, const u16 *text, PcUiFont style, float scale);
void PcUi_CenteredText(Font *font, const u16 *text, float left, float y, float right, float bottom, u32 color,
                       float scale);
void PcUi_CenteredLabel(Font *font, const char *text, float left, float y, float right, float bottom, u32 color,
                        float scale);

#endif
