# UI design standard

The standard for every screen the port draws itself. Numbers are logical pixels on a 1280 × 720 grid (16:9) unless
said otherwise. Shared constants are in `ui_theme.h`, rectangle helpers in `ui_layout.h`, text helpers in
`ui_widgets.h` and `ui_draw.h`, the footer in `ui_frame.h`. A screen that departs from this says why in
[Conformance](#22-conformance) below.

Project Eidos screenshots are the reference for composition, spacing and hierarchy only. The artwork, the angular
geometry, the crystalline accents and the version colours are the port's own; nothing is copied from Eidos or from
the game's art.

## 1. Coordinates

One transform, `ui_space.h`, for drawing, text, the skins' pictures, the pointer, hit shapes, clipping and animation
end points. It knows three rectangles of the window's drawable, in pixels:

- **the scene**: what a real-time 3D scene fills. The whole drawable at any shape from 4:3 to 12:5 (every "21:9"
  display); bars only beyond those. The game's 3D is drawn at the scene's own shape, never stretched.
- **the frame**: the 16:9 design frame, fitted inside the scene and centred. The game's own 2D picture and every
  full-screen menu are drawn in it, 1280 × 720 logical pixels. It is never scaled by the Interface scale and never
  cut: `unit = frameWidth / 1280`.
- **anchored groups**: controls drawn in the frame's coordinates but held to an edge or corner of the scene
  (`PcUiSpace_Anchor`), and scaled about that anchor by the Interface scale (Settings › Graphics: 80, 90, 100, 110,
  125 %). A group at the bottom right keeps its distance from that corner at any window shape and scale. What a
  group can see of its own coordinates is `PcUiSpace_Visible`; a control that spans the scene (the field bar, the
  battle's strip) is drawn across it, and one that fills what another leaves (the battle's message box) is sized
  from it.

Anchored today: the field bar (place top left, clock top middle, hints top right), the field menu (commands
right, party left, hints at the bottom corners), and the battle (message, strip and hints bottom left; the
player's panels, commands, moves, targets and level-up panel bottom right; the foe's panels top left). Everything
else is drawn in the frame.

- Render at the drawable's size. Window and drawable coordinates are separate on HiDPI displays; the pointer goes
  window points → drawable pixels → a group's logical pixels (`PcVideo_PointerLogical`), by the same space.
- Hit shapes are kept in the frame's coordinates whatever group they were drawn in (`PcUi_Control`).
- Controls are never stretched out of proportion.
- Positions come from shared rectangles and constants. A control's text, picture and hit area come from one
  rectangle.

## 2. Spacing

A grid of 4.

| Constant | Value |
| --- | --- |
| `PC_UI_SPACE_XXS` | 2 |
| `PC_UI_SPACE_XS` | 4 |
| `PC_UI_SPACE_SM` | 8 |
| `PC_UI_SPACE_MD` | 12 |
| `PC_UI_SPACE_LG` | 16 |
| `PC_UI_SPACE_XL` | 24 |
| `PC_UI_SPACE_XXL` | 32 |
| `PC_UI_SPACE_SECTION` | 40 |

| Use | Value |
| --- | --- |
| Screen edge margin (`PC_UI_EDGE_MARGIN`) | 12 |
| Large screen edge margin | 16 |
| Panel padding, standard / compact | 16 / 12 |
| Button gap, standard / compact | 8 / 4 |
| Related controls | 8 |
| Unrelated groups | 16 |
| Major sections | 24 |
| Icon to label | 12 |
| Keycap to description (`PC_UI_KEY_GAP`) | 8 |
| Footer action groups (`PC_UI_KEY_GROUP_GAP`) | 20 |

Controls of one group have identical gaps. Adjacent rows share a height and adjacent columns a width. Matching
edges line up across sections. No empty rows or columns, no invisible spacers. Margins are symmetrical unless the
layout needs otherwise. Largest alignment error allowed: 1 pixel.

## 3. Centring and alignment

Every control is a `PcUiRect { x, y, width, height }`.

- **A rectangle in a rectangle** (`PcUi_CenterRect`):
  `child.x = parent.x + (parent.width - child.width) / 2`, the same for `y`. Round once, at the end.
- **Text across** is centred on its measured ink, bearings included: `PcUi_AlignedText` with 0.5. Width is never
  characters times a guessed width.
- **Text down** is centred on the middle of the font's capitals, measured from the glyph (`PcUi_CapitalMiddle`,
  `PcUi_RoleLineTop`). Every label of a role therefore shares one baseline, whatever its letters, and lower-case
  letters, punctuation and tails keep their natural place on it.
- **A label in a box**: `PcUi_BoxLabel` / `PcUi_BoxText`.
- A lit control and a plain one use the same text coordinates. Selection never moves text. Shadows are not
  measured. Cut corners do not shift text. No per-screen text offsets without a written reason.
- **Left-aligned labels**: `button.x + 16`; with an icon, icon at `button.x + 16` and text 12 after it, each
  centred down on its own.
- **Right-aligned values**: right edge at `container.right - 16`; every value of a column shares it.

Accepted when: a centred label's optical centre is within 1 pixel of its button's centre, and buttons of a row
share a baseline within 1 pixel.

## 4. Type

The game's own font, read at run time. The bundled faces only for glyphs it lacks or where it is not loaded.

Visible glyph heights at 1280 × 720:

| Text | Height |
| --- | --- |
| Screen title | 22–24 |
| Section title | 20 |
| Primary button | 18–20 |
| Secondary button | 16–18 |
| Body | 18–20 |
| Dialogue (battle) | 22–24 |
| Overworld dialogue | 37.5 (the game's glyph at 3.75; section 14) |
| Character or Pokémon name | 20–22 |
| HP and stat numbers | 16–18 |
| Small metadata | 14–16 |
| Footer description | 15–16 |
| Footer keycap | 14–16 |
| Keyboard character | 32–36 |

Line heights: body 26, battle dialogue 32, overworld dialogue 60, compact metadata 20. Shadow: 1 across, 2 down, 55–70 % dark neutral. No heavy
outlines or false bold. Nearest-neighbour scaling. Dynamic and translated text is always measured; important text
is never cut short silently.

## 5. Colour

| Token | Value |
| --- | --- |
| Canvas dark | `#080A0E` |
| Panel background | `#101216` |
| Raised panel | `#191C22` |
| Normal button | `#17191D` |
| Secondary surface | `#24272D` |
| Outer border | `#050608` |
| Inner border | `#424750` |
| Subtle divider | `#343943` |
| Primary / secondary / muted / disabled text | `#F4F6F8` / `#C0C5CC` / `#9299A3` / `#686E78` |

| Accent | Black 2 | White 2 |
| --- | --- | --- |
| Primary | `#00D8F0` | `#FF783E` |
| Secondary | `#249BFF` | `#F44A35` |
| Selected fill | `#006C91` | `#A84320` |
| Selected dark | `#083B53` | `#532516` |
| Selected edge | `#74EAFF` | `#FFC296` |

Functional: Fight `#E82950`, Bag `#FFBD32`, Pokémon `#76D930`, Run `#35B9FF`, Pokédex `#E52C50`, Trainer Card
`#35E3AD`, warning `#FFBC42`, error `#FF4055`, HP healthy `#58E86D`, medium `#F4D934`, critical `#F0443E`,
experience `#25BEF5`. HP thresholds are the game's. Selection is never shown by colour alone.

## 6. Panels and buttons

Angular. No round rectangles, pills, large drop shadows or desktop widgets. Opposite corners cut, upper left and
lower right (`PcUi_CutPanel`, `PcUi_CutShape`).

| | Stroke | Highlight | Corner cut | Padding | Height |
| --- | --- | --- | --- | --- | --- |
| Standard panel | 2 | 1 | 10 | 16 | |
| Compact panel | 2 | 1 | 6 | 12 | |
| Standard button | | | 6 | 16 across, 8 down | 52 (minimum width 96) |
| Large menu button | | | 10 | 16 across | 80 |
| Compact button | | | 4 | 12 across | 36 |

Selected: bright 2 px accent border, dark accent-tinted fill, white text, optionally a 4–6 px leading stripe or a
small triangle; geometry unchanged. Disabled: lower fill contrast, disabled text colour, no bright treatment,
boundary still visible, cannot be activated. Hit areas match the drawn shape, cut corners included.

## 7. Footer

Strip `(0, 688, 1280, 32)` (`PC_UI_FOOTER_BAR_TOP`, `PC_UI_FOOTER_BAR_HEIGHT`), divider of 1–2 on top, background
`#101216` at about 95 %.

- Primary hints are left-aligned. First keycap at x = 12 (`PC_UI_FOOTER_HINT_LEFT`). Never centred, indented or
  right-aligned; no space kept for hints that are not shown.
- Keycap: 24 high, at least 24 wide, 6 padding across, corner cut 3, border 1, at
  `y = 688 + (32 - 24) / 2 = 692` (`PC_UI_FOOTER_HINT_CENTER` is its middle, 704). Its text is centred.
- Description 8 after the keycap, groups 20 apart, arrow keys 3 apart. Each position follows from the measured
  right edge of the one before (`PcUiFrame_KeyHintAt`, `PcUiFrame_ButtonHintAt`, `PcUiFrame_DirectionHintAt`,
  `PcUiFrame_SidewaysHintAt`).
- Secondary actions may be right-aligned to `1280 - 12`. The two groups never overlap.
- Hints name the keys the player bound, or the pad's own marks while a controller is in use.

A screen's own actions may stand between its main panel and the footer as compact buttons: panel bottom 648,
buttons at y = 650, 36 high and 8 apart, the whole group centred across the screen, footer top 688. Navigation
hints stay in the footer.

## 8. Field HUD

Bar `(0, 0, 1280, 36)`, translucent dark with a thin accent edge. Left: location mark and name from 12. Centre:
the clock, centred on x = 640 whatever stands beside it. Right: real status only, to 12 from the edge. Nothing
invented (no connectivity or battery). Hidden during cutscenes, dialogue and modal screens.

## 9. Field menu

World visible behind, dimmed 25–35 %. Command column at the right: margin 16, width 360, button 80, gap 8.

For six commands: height `6 × 80 + 5 × 8 = 520`, top `(688 - 520) / 2 = 84`, left `1280 - 16 - 360 = 904`:
Pokémon `(904, 84)`, Pokédex `(904, 172)`, Bag `(904, 260)`, Trainer `(904, 348)`, Save `(904, 436)`, Options
`(904, 524)`, each 360 × 80. Fewer commands: recentre the stack.

Icons 44 × 44 at 20 from the left; label at `button.x + 84`; all labels share that edge; a restrained diagonal
accent behind the icon.

Party preview at the left: `(16, 16)`, width 360, header 40, 8 to the rows, rows of 60 with gaps of 6, showing only
what the game holds (count, slot, icon, nickname, gender, level, HP bar and numbers, status). No empty rows. The
middle of the screen stays open.

## 10. Battle

Full-screen battlefield.

| Element | Rectangle |
| --- | --- |
| Enemy HP panel | `(12, 12, 352, 56)` |
| Player HP panel | `(908, 608, 360, 68)` |
| Dialogue panel | `(12, 592, 884, 84)` |
| Command grid | `(908, 488, 360, 112)` |
| Fight / Bag | `(908, 488, 176, 52)` / `(1092, 488, 176, 52)` |
| Pokémon / Run | `(908, 548, 176, 52)` / `(1092, 548, 176, 52)` |

Grid and player panel share left and right edges; dialogue and player panel share a bottom edge; everything ends at
least 12 above the footer. Dialogue padding 16 across, 10 down. HP panel padding 12 across, 6 down; name and level
on one baseline, level right-aligned; HP bar 8 high with a 2 border, EXP bar 4.

Move selection replaces the command grid in place, same outer size and gutters: name left, type bottom left, PP
bottom right, selection in the type's colour, details 8 above the grid, long names measured.

Doubles, triples and rotation: layouts follow the number of combatants; no panel hides a Pokémon; 12 clear of each
projected Pokémon where possible; a compact arrangement or another camera framing before unreadable text.

### Level-up

| Element | Rectangle |
| --- | --- |
| Level-up panel | `(908, 312, 360, 288)` |
| Footer | `(0, 688, 1280, 32)` |

The level-up panel and the player HP panel share their left and right edges and stand 8 apart; the dialogue panel
and the HP panel stay where they are. The footer's Continue hint starts at x = 12, 8 from its label, and names the
key or pad button bound to confirming.

The panel (`LevelUp` in `pc/battle_ui.c`) is the port's cut panel: graphite fill, corners cut at the top left and
bottom right, a 2 px border in the version's accent, and no glow. Its header is 48 tall with 16 of padding:
`LEVEL UP!` on the left, the level before, an arrow and the new level on the right, the new level in the accent. A
rule under the header ends in three small steps, falling for Black 2 and rising for White 2. Six rows of 36 follow,
12 below the header and 12 above the bottom edge: HP, Attack, Defense, Sp. Atk, Sp. Def, Speed. Names start at
X+16 in the secondary white, totals end at X+256 in white, gains end at X+344 in green, or in the disabled grey for
`+0`. Odd rows are a shade lighter. Every label is centred on its row by its capitals, in the game's font.

Every number is the game's: the panel reads `BtlvScu_GetNativeStats`, which gives the gains while the original
stat window shows them and the new totals once it has moved on. The two stages stay two stages: the gains come up
first, and the totals join them at the next press. The message box keeps only the game's own line
(`Snivy grew to Lv. 8!`), at its usual width.

The panel rises 12 px and fades in over 140 ms. A row with a gain is lit for a moment, each 40 ms after the one
above, at both stages. None of it holds input back: the game reads the keys as it always did. With reduced motion
on, the panel is simply there.

In a double or rotation battle the player's HP panels stack, and in a triple they stand in a row over the message
box. The level-up panel keeps its X and width and ends 8 above the highest of them. A Pokémon that levels up
without being on the field (an Exp. Share holder, or one that was switched out) gets the same panel; the message
names it.

Test aids: `POKEBW2_TEST_LEVEL_UP=A[:B[:NAME]]` with `POKEBW2_TEST_WILD_BATTLE` lends a Snivy at level A one point
short of the next level, with B a Tepig at level B holding an Exp. Share, and NAME as the Snivy's nickname;
`POKEBW2_TEST_SHOTS_LEVEL_UP=1` limits `POKEBW2_TEST_SHOTS` to frames with the panel up;
`POKEBW2_TEST_LEVEL_UP_HOLD=MS` keeps each stage up that long whatever is pressed.

Not met: in a triple or rotation battle the panel's top left corner reaches the far-right opponent's shadow, and
beside the narrower stacked HP panels only the right edges are shared.

Battles on the map: world-space grounding, no floating grounded Pokémon, no scenery through combatants, no platform
circles, no screen-space placement that ignores terrain, visible through every camera move. See `BATTLE_WORLD.md`.

## 11. Naming keyboard

Panel `(100, 80, 1080, 528)`; content from 116 to 1164 (1048 wide). Header 40, title 16 in, counter 16 from the
right.

Tabs at y = 128, 96 × 32, gap 8, right-aligned to 1164: UPPER `(756)`, lower `(860)`, Others `(964)`, qwerty
`(1068)`. One baseline, centred both ways, the same lit or not; visible centre on y = 144 within 1.

Input field `(116, 168, 1048, 40)`, text 12 in, centred down.

Grid from `(116, 224)`: 11 columns, 4 rows, keys 88 × 68, gaps 8 (`keyX = 116 + column × 96`,
`keyY = 224 + row × 76`), 1048 × 296 in all. Letters, punctuation and gender symbols run on in one grid:

```
A B C D E F G H I J ,
. K L M N O P Q R S T
' - U V W X Y Z ♂ ♀ 0
1 2 3 4 5 6 7 8 9
```

Every character the game offers is kept. No detached punctuation, no empty row before the digits, no blank columns.
A short last row is fine. Rows share a left edge.

A page of more than 44 characters has five rows in the same 296: keys 52 high, gutters still 8, and the 4 left over
shared equally, 2 above the grid and 2 below (`keyY = 226 + row × 60`).

Naming a Pokémon, its picture has a place inside the panel: a square `(116, 128, 80, 80)` with the picture, at its
own size and shape, on the square's middle `(156, 168)`. The question and the input field start 12 after it, at
x = 208, so the field is `(208, 168, 956, 40)`. The grid and the bottom actions do not move. Naming the player or
the rival keeps the full width.

Bottom actions at y = 536, height 56, gap 8: DELETE `(116, 312 wide)`, SPACE `(436, 408 wide)`, OK
`(852, 312 wide)`; one top, bottom and baseline. The qwerty page may keep its own rows inside the same bounds.
Navigation and hit areas change with the layout.

## 12. Main menu

Content from 80 to 1200. Continue card `(80, 224, 552, 400)`; command column `(656, 224)`, 544 wide; 24 between;
both share top and bottom. For N commands: `buttonHeight = (400 - (N - 1) × 8) / N`, remainders shared out the same
way every time; overflow handled for many commands; nothing overlaps.

Card: header 44, padding 16. Left: player, location, play time, Pokédex, badges. Right: trainer portrait from the
game's data, and the save profile where there are several. Bottom: six equal party cells on one baseline, with a
mark for an empty place. No large empty areas. The space above the card is for the version heading.

## 13. Full-screen menus

Pokédex, Bag, Party, Summary, Settings and their like. Panel `(48, 40, 1184, 608)`, padding 16, header 48 with a
2 divider, 12 to the content. Two columns in 1152: 624 + 16 + 512. Heading left, counters right. Rows of equal
height with gutters of 8 and fixed icon, name and value columns. Category accents: Pokédex red, Trainer Card green,
Party blue, Bag amber; version accents for general navigation.

## 14. Dialogue and choices

Light windows for overworld speech, dark panels for battle and system text.

Overworld dialogue (revised in T013; measured at 1280 by 720, interface scale 100 %). The reference is the game's own
window as the port shows it, for example the bedroom PC's "Adventure Rule No. 1": where a number below differs from
an earlier one, the reference decided.

- Type: the overworld dialogue role, apart from every menu and battle role. The game's own glyph from the font it
  has loaded, letter and shadow as the font's picture has them (the shadow one font pixel right and one down), each
  font pixel 3.75 frame pixels. A capital stands 37.5 high (10 font pixels); lines are 60 apart (16 font pixels).
  Letter `#5A5252`, shadow `#A5A5AD`. Never a bundled face while the game's font is loaded; nothing made bolder,
  smoothed or stretched; the shadow drawn once, as part of the glyph.
- Window: width 1056 at x = 112, 24 above the bottom, at least 156 high and as tall as its lines need (two lines:
  168), padding 40 across and 24 down, background `#FAFAFA`, outer border `#101116` (3), inner edge `#9699A2` (2),
  corners cut 16. System messages and signs keep the dark panel with the same type, light letters (`#F7F7F7`) over
  one dark shadow (`#4A4A5A`).
- Text block: left-aligned; the block of lines, from the first line's capitals to the last line's foot, is centred
  in the window, counted as two lines at least so that a first line stays where it is while a second is printed.
- Colours in a message: letter and shadow pairs (red, blue, green) for the pale window; light letters over the dark
  shadow on the dark panel.
- Speaker tail (revised in T014.1): a short pointer on the window's upper edge, under the speaker. At most 32 tall
  (16 at least), on a base 40 wide that stands under the speaker and never nearer a window end than its cut corner
  and frame (26). Its tip is the speaker's own place across, within one logical pixel, wherever the base can stand
  under them; past the window's straight edge it leans towards them by no more than its height. It is the window's
  frame turned upwards: border 3 and inner edge 2 measured across its slanted sides, in rows of 4, and where it
  leaves the window its paper and edge replace the window's top line, so no line crosses its base and none shows
  beside it. It does not reach up to the speaker and covers none of the scene but its own 32 rows.
- Who speaks: the game names the actor its script gave the balloon to (`ActorMsgWin_GetNativeSpeaker`), and the
  tail is theirs. A balloon the game has no name for goes to the nearest actor (another before the player), kept
  while the game's point stays with them.
- Where the tail points: the speaker's place comes from the actor's position through the field's camera and
  projection as they are that frame, the widening the port puts on the projection, the scene's rectangle of the
  drawable and the group's own scale: the steps the actor is drawn with, in fractions, with no screen size, aspect
  or fixed offset in them. It follows the speaker and the camera each frame.
- Line breaks (T014.1): a break between two short lines (each no wider than 0.55 of the game's own window) is the
  writer's and is kept: the two halves of a question, a list. Every other break only fitted the console's narrow
  window and becomes a space, and the paragraph is wrapped to this window. The answer is taken from the whole
  message, so no letter moves while it is printed. A sign keeps all its breaks.
- Framed messages (a PC, a bookshelf, a notice): the same pale window and type, without a tail.
- No tail on system messages, signs or anything without a speaker.
- `POKEBW2_UI_DEBUG_SPEAKER=1` draws the speaker's projected middle, the tip, the distance between them and, as a
  second opinion, where the game's own projection puts the speaker, and logs them; `pc-speaker-point` tests the
  transformation, the tail's rule and the choice of speaker.
- The new game's introduction (Professor Juniper, the questions, the names) uses this same window and type, without
  a tail: its own 4:3 window is not shown. It shows two lines, as the game's does, and fades with the screen.
- One implementation: `pc/dialogue_window.c` draws every window and choice list of this section, with glyphs from
  `pc/dialogue_text.c` and `pc/glyph.c`. No screen draws a text box of its own.
- At a smaller space (a narrow window, a larger interface scale) the window narrows and the text is wrapped again
  before anything is made smaller; the type is never reduced.

Choice list: the same frame, type and shadows. Rows of 60; words start 40 in, after the leading mark; as wide as the
longest answer shown needs (240 at least, the speech window's span at most), 16 over the speech window and inside the
field's bar. Selected row: pale cyan with a stronger cyan outline, dark text, a cyan leading mark. Marks at the top
and bottom edges when rows lie beyond; an answer too long for the widest row ends in three dots. Every visible
answer takes a click, on the rectangle that is drawn.

## 15. Starter choice

The case fills the wide screen; the three balls stay clear. Resting centres near 25 %, 50 % and 75 % of the width.
Perspective and animations are the game's.

Information panel `(64, 552, 1152, 120)`, padding 16, 16 clear of the footer: name, type and description in clear
order, never over a ball. Shared left-aligned footer.

## 16. Modal windows

Width 560 by default, 960 at most; at least 180 high; grows with its content.
`x = (1280 - width) / 2`, `y = (688 - height) / 2`. Padding 24, title to body 16, body to buttons 24, buttons 48
high and 12 apart; two equal buttons are `(innerWidth - 12) / 2` wide and share a baseline. The screen behind is
dimmed 45–55 %. A destructive question starts on the safe answer.

## 17. Motion

Selection colour 80 ms, button press 60, menu opening 140, closing 110, modal opening 120, screen change 180. A
menu moves 12 at most; selection moves nothing. Timed by the clock, not by frames. Reduced Motion is honoured.
Motion never holds input back longer than it must.

## 18. Implementation

Geometry and text placement live in shared helpers; no second drawing system.

| Need | Helper |
| --- | --- |
| Inset, centre, grid cell | `PcUi_InsetRect`, `PcUi_CenterRect`, `PcUi_GridRect`, `PcUi_RowRect` |
| Measure text | `PcUi_RoleTextWidth`, `PcUi_RoleLabelWidth`, `PcUi_FitText` |
| Centred text | `PcUi_BoxText`, `PcUi_BoxLabel`, `PcUi_RoleLineTop` |
| Right-aligned text | `PcUi_RightLabel` |
| Footer | `PcUiFrame_*HintAt`, `PcUiFrame_Footer` |
| Panels and hit shapes | `PcUi_CutPanel`, `PcUi_CutShape`, `PcUi_Control` |

To be removed wherever found: hand-set text offsets, guessed centring, arbitrary button widths, uneven margins,
per-screen footer positions, hit areas computed apart from what is drawn.

## 19. Checks

Automated, in `tests/`:

- `ui_text_test.c`: spacing tokens on the grid of 4; the footer's numbers (first key at 12, keys at y = 692, gaps
  of 8, 20 and 3); a line's capitals within 1 pixel of the middle asked for, for every text role.
- `ui_controls_test.c`: centring and insetting of rectangles; equal gaps, sizes and outer bounds of the keyboard's
  grid; hit shapes against their cut corners.

Still to be written: overlap of controls, text outside its control, a visible control without a hit area, a hit
area outside its control, controls outside the viewport, movement of a selected control, and conversion at
different DPI values. A layout view (`POKEBW2_UI_DEBUG_LAYOUT=1`: rectangles, ink bounds, baselines, centre lines,
margins, hit areas, safe regions, a grid of 4) is specified here and not built yet.

## 20. Review

On Vulkan, at 1280 × 720, 1920 × 1080, 1280 × 800, 1920 × 1200, 2560 × 1080 and HiDPI drawables, before and after,
with and without the layout view. For each screen: do matching left and right edges line up; are the outer margins
right; are repeated gaps equal; are labels centred down and controls across where meant; do labels of a row share
a baseline; is the footer left-aligned; are icons centred; is the text readable; is there needless empty space;
does selection keep its geometry; does each hit area match its control; is the scene's subject clear. A failed
answer is fixed and the screenshot taken again. A build that compiles is not evidence.

## 21. Rules

Both repositories carry this standard. New artwork is original. No game data, sprites, fonts, screenshots, music
or proprietary source is distributed. Game logic is untouched. C99, `-Wall -Werror`. Screenshots and review notes
stay outside the repositories.

## 22. Conformance

Sections 1 to 21 are the acceptance criteria. This section records what does not meet them yet; nothing listed here
is accepted for good. A deviation is closed by a change that meets the number, or by the owner saying it stands.

### Met, and how it is held

| Area | State | Held by |
| --- | --- | --- |
| 1 Coordinates | One space (`ui_space.h`) for drawing, skins, the pointer and hit shapes; the scene fills 4:3 to 12:5; Interface scale 80 to 125 % for anchored groups | `ui_space_test.c` |
| 2 Spacing | Tokens on the grid of 4 | `ui_text_test.c` |
| 3 Centring | Every centred label goes through `PcUi_BoxText` / `PcUi_BoxLabel` (which `PcUi_RoleCentered*` and `PcUi_LineCenteredLabel` now are): across on measured ink, down on the capitals' middle in its own box. Labels inside controls are given the control's rectangle | `ui_text_test.c`; the layout view |
| 4 Type | Calibrated to the game font as read at run time (capitals 10 of its pixels): title 24, section 20, button and body 18, name 22, stat numbers 17, labels 16, captions and key hints 14, dialogue 23, keyboard character 34; lines body 26, dialogue 32, labels and captions 20 | the layout view logs each role |
| 5 Colour | `ui_theme.h` holds the table; the pictures name tokens in braces, put in as they load, so both follow the version built. No screen file holds a colour of its own | `tests/theme_colours.cmake` |
| 6 Buttons, selection, disabled | Shared buttons, tabs and rows are drawn by the port, not from pictures: cut corners (6, or 4 for tabs and light rows), the button's fill and the inner border's line; chosen, the accent's dark fill, its pale edge of 2 and a leading stripe, geometry unchanged; unusable, the disabled colours and no hit area | the layout view's check; by eye |
| 7 Footer | One strip `(0, 688, 1280, 32)` on every menu, the starter choice, the keyboard and the battle; hints from x = 12, keys at y = 692, gaps 8 / 20 / 3 | `ui_text_test.c`; measured |
| 8 Field bar | 36 high across the scene; place from 12, clock on the scene's middle, hints to 12 from the right | measured |
| 9 Field menu | Commands `(904, 84 + 88 n, 360, 80)`, recentred for fewer, icons 44 at 20, labels at 84; party preview from `(16, 16)`, 360 wide, header 40, rows of 60 with gaps of 6. Selection moves nothing | measured with the layout view |
| 10 Battle | Foe panel `(12, 12, 352, 56)`, player panel `(908, 608, 360, 68)`, dialogue `(12, 592, 884, 84)` with padding 16 and 10, command grid `(908, 488, 360, 112)` of 176 by 52 with gutters of 8; the move grid in its place | by the code's rectangles and a scaled picture |
| 11 Keyboard | Panel, header, tabs, field, grid of 88 by 68 with gaps of 8 (five rows of 52 for a long page), the picture's square when a Pokémon is named, and the three wide keys, all from constants in `ui_theme.h` that the screen, its pictures and the test share | `ui_controls_test.c`; measured: lit edge within 1 of the key's rectangle, gaps 8; a real nickname entry seen |
| 16 Modals | The three questions (leave, exit, restore a save) use `PcUi_ModalLayout` | `ui_controls_test.c` |
| 17 Motion | Timings in `ui_theme.h`; `PcUi_Ease` and `PcUi_Blink` by the clock, still under Reduced Motion | used by the title fade, caret, field menu, level-up panel |
| Unova Link | Lists, titles, explanations and questions are the port's; the game's sprites are drawn in the panel when it has any. Sending and receiving keys, Memory Link and 3DS Link stop at the game's "wireless communications are off" message, so their inner pictures were never on screen to be seen | The port has no wireless |
| 7 Footers | Groups are made from the game's buttons and what is bound to each, all at the left; a footer with no room for a group shows "..." and logs a layout check. Keys of the host that no binding changes (Tab, V, T, D, E, H, C, /, F10, Enter, Esc) are shown as written. A controller was never attached: its marks are code only | No controller on the test machine |
| 19 Checks | Overlapping, off-screen and too-small controls; text made much smaller to fit; a control's picture with no hit area; conversions at every size and scale; the keyboard's and the modal's numbers; no colour outside the theme. `POKEBW2_UI_DEBUG_LAYOUT=1` or `2` draws hit areas, text boxes and middle lines, margins, the strip and a grid | `ui_controls_test.c`, `ui_space_test.c`, run-time `Layout check:` lines |

### Not met

| Area | Deviation | Why it stands today |
| --- | --- | --- |
| 13 Full-screen menus | All nine are drawn to section 13, each in its category's colour. The Pokédex divides its left column into list and stage and keeps its search and filters in the header. The PC Box is drawn by the port from the game's state in the game's own arrangement (256 by 192 at 2.43, in the left column), over the game's wallpaper: icons are 64 in cells of 56, and the right part of the column is empty until the party, a menu or the box list comes in | The Box keeps the game's arrangement so that every touch, drag and animation is the game's own; a tighter grid would need the game's touch tables changed |
| 13 / 1 Window shapes | The menus stay in the 16:9 frame: bands of the canvas above and below on 16:10 and 4:3, at the sides on ultrawide (seen at 1024 × 768, 1280 × 800, 2560 × 1080) | The panel's numbers are for 1280 × 720 |
| 13 Categories | Town Map takes the version's colour; phrases take Mail's or the Trainer Card's by where they were opened from | Not named in the list of categories: the owner may want others |
| 14 Dialogue and choices | Speech, system messages, signs and choice lists are the port's windows, to the numbers, in the game's font, wrapped to the window. Words a message colours keep their colour (theme tokens for the light and the dark window); a word wider than a line is broken inside it; a sign keeps its own lines, two a page, with the page mark. Choice lists keep between the field's bar and the speech window at every size and interface scale (25 combinations seen), follow the cursor, mark rows above or below (the port's and the game's own scrolling) and cut an over-long answer with three dots. Still the game's: the place-name banner on entering a map (an animated picture, not a window) | None |
| 10 Battle, wider formats | The stacked panels of double and rotation battles are 304 wide, so they share only the right edge with the grid; a triple level-up was not seen | Compact panels were kept so three fit in a row |
| 10 Level-up | Panel within a few pixels of the far-right foe in a rotation battle (not covering it) | Seen once, on the original arena |
| 15 Starter | The balls rest near 26 %, 50 % and 74 %: the game's camera, which is not altered | The game's own scene |
| 16 Exit question | Opens with Exit lit, not the safe answer | The answer is taken by key, not by a cursor; needs a cursor of its own |
| 5 / 6 Pictures | Category pictures (headers, bodies, icons) keep their drawn colours where no token is within reach; only neutrals, the cyan family and the shared controls were moved to tokens. White 2 has never been built or seen | Needs a look at each picture in both versions |
| 17 Motion | Selection (80), press (60), modal (120) and closing (110) motion are not on the screens | Timings exist; the screens do not use them yet |
| 19 Checks | Not checked: selection moving geometry at run time, ink bounds and baselines in the layout view | Not written yet |
| 20 Review | Seen at 1024 × 768, 1280 × 720, 1280 × 800, 1920 × 1080 and 2560 × 1080: the menu tour. At 1920 × 1080 also keyboard, PC Box, Pokédex, Town Map. Anchored windows at all five interface scales: system message and question; battle at 80, 100 and 125 %. Not run in this pass: live resizing, fullscreen changes, focus loss (seen in an earlier pass on a visible window); Mail writing; the Xtransceiver's party rows (the scratch save has nobody to call) | No contact is registered in the scratch save |
