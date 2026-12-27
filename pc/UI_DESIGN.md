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
  cut: `unit = frameWidth / 1280`. The films, the introduction and the 3D demos have no menu round their picture: it
  is enlarged to all the scene has room for (`PcUiSpace_PictureScale`).
- **anchored groups**: controls drawn in the frame's coordinates but held to an edge or corner of the scene
  (`PcUiSpace_Anchor`), and scaled about that anchor by the Interface scale (Settings › Graphics: 80, 90, 100, 110,
  125 %). A group at the bottom right keeps its distance from that corner at any window shape and scale. What a
  group can see of its own coordinates is `PcUiSpace_Visible`; a control that spans the scene (the field bar, the
  battle's strip) is drawn across it, and one that fills what another leaves (the battle's message box) is sized
  from it.

Anchored today: the field bar (place top left, clock top middle, hints top right), the field menu (commands
right, party left, hints at the bottom corners), the battle (message, strip and hints bottom left; the
player's panels, commands, moves, targets and level-up panel bottom right; the foe's panels top left), and the windows and
lists of section 14 and the starter choice's band (bottom). Everything else is drawn in the frame, but for a menu's
footer, which stands on the window's own foot (section 7).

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

A picture names a token in braces (`{accent}`). Where the versions differ and no token fits (the dark grounds of the
main menu, the C-Gear and the field menu), it holds the pair, Black 2's first and in lower case:
`{#0c1018|#18100c}`. What a colour means does not follow the version: Run stays blue and ice pale blue in White 2.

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
`#101216` at about 95 %. These are its numbers in the 16:9 frame. The strip runs across the whole window and stands on
its foot, whatever the window's shape: where the window shows more than the frame, the strip and its hints go down
with its foot (`PcUiFrame_FooterDrop`) and the hints start 12 from the window's left edge.

- Primary hints are left-aligned. First keycap at x = 12 (`PC_UI_FOOTER_HINT_LEFT`). Never centred, indented or
  right-aligned; no space kept for hints that are not shown.
- Keycap: 24 high, at least 24 wide, 6 padding across, corner cut 3, border 1, at
  `y = 688 + (32 - 24) / 2 = 692` (`PC_UI_FOOTER_HINT_CENTER` is its middle, 704). Its text is centred.
- Description 8 after the keycap, groups 20 apart, arrow keys 3 apart. Each position follows from the measured
  right edge of the one before (`PcUiFrame_KeyHintAt`, `PcUiFrame_ButtonHintAt`, `PcUiFrame_DirectionHintAt`,
  `PcUiFrame_SidewaysHintAt`).
- Secondary actions may be right-aligned to 12 from the window's right edge (`1280 - 12` at 16:9). The two groups
  never overlap.
- Hints name the keys the player bound, or the pad's own marks while a controller is in use. Every key has a cap of its
  own, also where a footer names several for one thing (Q and W, not "Q/W"); the arrows are pictures, and one cross
  stands for them on a pad. In a battle the hints are those of the moment: Back only where there is a way back.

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

Icons 44 × 44 at 20 from the left, pixel art of 22 × 22 so that a pixel is the size of the label's; label at `button.x + 84`; all labels share that edge; a restrained diagonal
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

Party counts (trainer battles only, by the game's own rules): a row of six balls for each side in the panel of a move's
details, 202 by 36, balls 24 wide 30 apart: whole, amber above for a status, grey and crossed for one that fainted, a dot
for an empty place; two trainers on a side have three places each. The foe's stands under their HP panels at x = 12 and
starts at its left end; the player's starts at its right end and stands 4 over the right end of the message box, or over
the HP panels that a triple battle has there. A row shows while its trainer or any HP panel does.

Ability pop-ups (`ability_banner.c`): when the game shows one, a slanted banner 372 by 58 in the colours of the Pokémon's
own types, 8 over the message box at the left for the player's side, at y = 216 at the right for the foe's, which is its
mirror image. A plate with the Pokémon's icon standing out over its top; a dark ribbon drawn out from behind it that ends
in three slashes; the name on a tag over the ribbon's edge and the ability large on it. The plate comes first (120 ms),
then the ribbon (170), the words (150) and one gleam along it. When it comes, how long it stays and its sound are the
game's.

The keys of a rotation stand on its two buttons, 240 by 32 at the footer's right end.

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

The panel rises 12 px over 140 ms. None of it holds input back: the game reads the keys as it always did. With reduced motion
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
Party blue, Bag amber, PC Box teal; version accents for general navigation.

The Bag in a battle (`DrawBag` in `pc/battle_menu.c`) shows one pocket's items at all times. The four tabs are the
only list of pockets, each with the number of kinds it holds; the game's own page of pockets is passed through unseen.

- List: a raised panel over the left column, padding 12, rows of 56 with gutters of 8, only for items there are.
- Pages: `Previous page` and `Next page`, 296 by 40, at the list's foot, and `PAGE n / m` in the header, only where a
  pocket has more than one page and not while an item is asked about. Up and Down run on into the next page.
- Right column: the item's panel (268 high), and under it what the moment needs: the item used last with its key and
  `Back to battle`, or `USE THIS ITEM?` with Use and Back 8 apart, or the game's message.
- Left, Right, L and R turn to another pocket, SELECT takes the item used last, B goes back one step: from the
  question to the item it was about, from the items to the battle. The Bag opens on the pocket of the item used last,
  also when none of that item is left.
- On its way from one pocket, page or question to the next (under half a second) the Bag takes no click and no key, but
  for another pocket while it turns to one; what is pressed then is dropped, not kept. Its controls keep their look, so
  that nothing blinks. `BagTakes` is the only place that says what is live. A question and a message take a click only
  after 15 ticks, and a message a key too: the second of two quick clicks must not answer what came up under it.
- The footer names only what works at that moment: in an empty pocket neither Select nor Up and Down.

The PC Box has three columns in the same panel, all from y = 102 to 632:

| Element | Rectangle |
| --- | --- |
| Party's heading / its button | `(64, 102, 186, 36)` / `(64, 592, 186, 40)` |
| Party's cards | six of 88 × 138 from `(64, 150)`, two across, 10 apart across and 8 down |
| Box's bar | `(270, 102, 530, 36)`, an arrow of 44 at each end |
| Tray | `(270, 150, 530, 430)`, six cells by five, icons of 64 |
| Row of buttons | `(270, 592, 530, 40)`: SINGLE, QUICK, RANGE, SUMMARY, FIND |
| Details | `(820, 102, 396, 530)`, padding 16; the lower half from y = 366 |

The party always shows, each card with icon, name and level. The bar has the box's number, name and count. What the
game says takes the place of the buttons, from the party's left edge to the tray's right, and grows upwards with its
lines. At the right is the Pokémon under the cursor or in hand: name, gender and level, front picture (two to four
times its size, within 196), types, nature, ability, held item, and four moves in the lower half. That half gives way
to what the game asks: the menu, the markings, the list of boxes, a yes or a no, in rows of 36, 44 from one to the
next; the list of boxes slides, with a button over and under it and a strip at its right to drag it by.

Underneath, the game keeps its own arrangement, in which the party's frame slides over the tray. `Shown` puts the
game's places on the port's screen and `PcBoxUi_Touch` the port's on the game's. A click on a place the game has
covered or put away opens or closes that frame first, and so does dragging a Pokémon there. Left from the tray's first
column goes to the party, and right from the party's second column to the tray.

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
- Window: width 1056 at x = 112, 24 from the bottom or the top, 168 high (two lines), padding 40 across and 24 down, background `#FAFAFA`, outer border `#101116` (3), inner edge `#9699A2` (2),
  corners cut 16. System messages and signs keep the dark panel with the same type, light letters (`#F7F7F7`) over
  one dark shadow (`#4A4A5A`).
- Text block: left-aligned; the block of lines, from the first line's capitals to the last line's foot, is centred
  in the window, counted as two lines at least so that a first line stays where it is while a second is printed.
- Colours in a message: letter and shadow pairs (red, blue, green) for the pale window; light letters over the dark
  shadow on the dark panel.
- Speaker tail (the owner's word of 2026-12-26, between T024's long one and the half-length one after it): it reaches
  a speaker who is near and only points towards one who is farther. As long as the way to them, 20 to 128; its base six tenths of that, 24 to 40
  wide, at least 40 in from the window's ends; its point at most 0.8 across to 1 along. It ends 8 before anybody who
  stands in it, the speaker too, and so crosses nobody. With no room for 20 it stands beside whoever is in the way, no
  farther than 96 from the speaker, and with none there either there is no tail. Base and point keep clear of the
  answers and the money beside the window. The base keeps its side of the speaker while the tail shows, so it does not
  jump. It is the window's frame turned towards them: border 3 and inner edge 2 measured across its slanted sides, in
  rows of 4, the point never broken into dots, and at its base its paper and edge replace the window's line. The rule
  is `PcSpeakerPoint_Tail`.
- Who speaks: the game names the actor its script gave the balloon to (`ActorMsgWin_GetNativeSpeaker`), and the
  tail is theirs. A balloon the game has no name for goes to the nearest actor (another before the player), kept
  while the game's point stays with them.
- Where the speaker is: the game's point (the actor's place and the offset it chooses, which move together) goes through the field's camera and
  projection as they are that frame, the widening the port puts on the projection, the scene's rectangle of the
  drawable and the group's own scale: the steps the actor is drawn with, in fractions, with no screen size, aspect
  or fixed offset in them. It follows the speaker and the camera each frame.
- Lines (Alpha 3): the game's own, two at a time, and the window never grows; a page that goes on scrolls them up a
  line as the game does. A line is broken again only where the window is too narrow for it.
- Place (Alpha 3): where the game puts the window, 24 from the top or from the bottom of what shows. It goes to the
  top when the speaker stands low; the tail then leaves its lower edge and points down.
- Reading on (Alpha 3): in the lower right corner the key that reads on, as the player bound it, or the pad's button,
  a cap that goes down and up twice a second, in place of the console's triangle. A click anywhere reads on, and the
  button held hurries the words as the held key does; while a list asks, only its rows take a click.
  The key shows only while the game's own mark is up: not on a page that turns by itself, nor once the key has been
  pressed and the words stay. Where the game turns its hourglass (saving), three dots stand in the key's place.
- What happened to the player (an item found, a first Pokémon chosen, a medal, saving): the dark panel of the system
  messages.
- Framed messages (a PC, a bookshelf, a notice): the same pale window and type, without a tail.
- Xtransceiver calls: the callers' pictures fill the scene, cut and never stretched, with the eyes kept in view: two
  as halves, three and four in two rows, one alone in its row in the middle over the call's static. Each has a name
  plate, lit and with the game's mark while that person speaks. The words stand in the pale window without a tail, at
  the top when somebody in the lower row speaks. Topics and the party stand in a column at the right, for which the
  pictures make room; contacts and the ring stand in the middle over the static.
- No tail on system messages, signs or anything without a speaker, or while nothing of the speaker is on screen.
- `POKEBW2_UI_DEBUG_SPEAKER=1` draws the game's point, the tip, the distance between them and, as a
  second opinion, where the game's own projection puts it, and logs them; `pc-speaker-point` tests the
  transformation, the tail's rule and the choice of speaker.
- The new game's introduction (Professor Juniper, the questions, the names) uses this same window and type, without
  a tail: its own 4:3 window is not shown. It shows two lines, as the game's does, and fades with the screen.
- The short scenes (a Pokémon that evolves, an Egg that hatches, the nickname of one just caught, a lost battle, saving
  after the ending) use this same window, type and choice list. The game gives nobody their text, so
  `pc/scene_speech.c` reads the letters' pixels off the console's window. The last two, on black, take the dark panel, in
  the screen's middle. The window fades with the scene; a click reads on, or takes the answer it is on.
- One implementation: `pc/dialogue_window.c` draws every window and choice list of this section, with glyphs from
  `pc/dialogue_text.c` and `pc/glyph.c`. No screen draws a text box of its own.
- At a smaller space (a narrow window, a larger interface scale) the window narrows and the text is wrapped again
  before anything is made smaller; the type is never reduced.

Choice list: the same frame, type and shadows. Rows of 60; words start 40 in, after the leading mark; as wide as
the longest answer shown needs (240 at least, the speech window's span at most). It ends at the speech window's right
end and stands 8 from it: over a window at the bottom, under one at the top; without a window, over the screen's foot.
It stays inside the field's bar, and the tail keeps clear of it. Selected row: pale cyan with a
stronger cyan outline, dark text, a cyan leading mark. Marks at the top and bottom edges when rows lie beyond; an
answer too long for the widest row ends in three dots. Every visible answer takes a click, on the rectangle that is
drawn. Answers to the game's own voice (a system message, a sign) stand in its dark panel: light words, the
selected row in the accent's dark fill with its pale edge and mark.

## 15. Starter choice

The case fills the scene; the three balls stay clear. Perspective, animations and the light around the chosen ball are
the game's: nothing else marks the ball.

A band across the foot of the scene, from edge to edge, 172 high over the footer (held to the bottom, so that nothing of
the scene shows under it at any window shape), its upper edge 6 in the type's colour. In it the Pokémon's own front
picture at four times its size, its feet 8 above the footer; its name, type and category on one line; under them what
the Pokédex says of it. While the game asks, its question takes that text's place and the two answers stand at the
right, one over the other (up and down move between them). The footer's hints are left-aligned.

### A Pokémon just caught

A screen of its own, not the Pokédex's (`registration_ui.c`): a black half and a white one that meet on a seam of ice from
the top right to the bottom left, drawn at 4 to a pixel, with a Poké Ball's outline behind. The Pokémon stands across the
seam at four to eight times its size. On black: the game's line, the name at 4, the types' colours, the category, the
badges, the footprint. On white: the number at 8, height, weight and entry. No boxes. The halves slide together, then the
words from their own sides; the Pokémon is an outline, in the other half's colour on each, until a line runs down it
once. A key sends the words out and the question comes in the dialogue's window; the answer parts the halves.

## 16. Modal windows

Width 560 by default, 960 at most; at least 180 high; grows with its content.
`x = (1280 - width) / 2`, `y = (688 - height) / 2`. Padding 24, title to body 16, body to buttons 24, buttons 48
high and 12 apart; two equal buttons are `(innerWidth - 12) / 2` wide and share a baseline. The screen behind is
dimmed 45–55 %. A destructive question starts on the safe answer.

## 17. Motion

Nothing fades in or out, and nothing is lit for a moment and then not: a piece slides into place, or it is there at once.
Button press 60 ms, menu opening 140; a menu goes away at once. A menu moves 12 at most; selection
moves nothing. Timed by the clock, not by frames. Reduced Motion is honoured.
Motion never holds input back longer than it must.

In the scene, a panel slides in over 160 ms from 12 px away, on the side it belongs to, solid from the first. Only a
window that opens as one piece does so. A dialogue box, a question, a list of choices, the words on a page and the cursor have no
motion at all. The Bag's rows follow each other by 18 ms as it opens, and at no other time. HP, money and a counter that
the player sees change go to their new value over 240. Nothing overshoots, bounces or loops,
but for the caret, the read-on key and the title, whose white alone clears over the menu it leads to. All of it goes through `ui_motion.h`, which moves what was drawn and
never the hit shapes.

Sounds are the game's own, by meaning (`PcUi_Sound`): move, choose, back, open, close, page, refuse. A key that does
nothing is silent, except a choice that is refused. Where the game answers the same key with a sound of its own, that
one is heard and the port's is not.

## 18. Implementation

Geometry and text placement live in shared helpers; no second drawing system.

| Need | Helper |
| --- | --- |
| Inset, centre, grid cell | `PcUi_InsetRect`, `PcUi_CenterRect`, `PcUi_GridRect`, `PcUi_RowRect` |
| Measure text | `PcUi_RoleTextWidth`, `PcUi_RoleLabelWidth`, `PcUi_FitText` |
| Centred text | `PcUi_BoxText`, `PcUi_BoxLabel`, `PcUi_RoleLineTop` |
| Right-aligned text | `PcUi_RightLabel` |
| Footer | `PcUiFrame_*HintAt`, `PcUiFrame_Footer`, `PcUiFrame_FooterLeft`, `PcUiFrame_FooterCenter` |
| Panels and hit shapes | `PcUi_CutPanel`, `PcUi_CutShape`, `PcUi_Control` |

To be removed wherever found: hand-set text offsets, guessed centring, arbitrary button widths, uneven margins,
per-screen footer positions, hit areas computed apart from what is drawn.

## 19. Checks

Automated, in `tests/`:

- `ui_text_test.c`: spacing tokens on the grid of 4; the footer's numbers (first key at 12, keys at y = 692, gaps
  of 8, 20 and 3); a line's capitals within 1 pixel of the middle asked for, for every text role.
- `ui_controls_test.c`: centring and insetting of rectangles; equal gaps, sizes and outer bounds of the keyboard's
  grid; hit shapes against their cut corners.

At run time, with `POKEBW2_UI_DEBUG_LAYOUT=1` or `2`, each fault is logged as a `Layout check:` line: controls that
overlap, reach outside the window or are too small; a control's picture with no hit area; a control that moved while its
screen stayed the same; text cut by its box, made less than three quarters of its size to fit, outside the window or over
other text. The view draws hit areas, text boxes and their middle lines; at 2 also the ink of each text, its baseline, the
margins, the footer's strip and a grid of 16.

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
| 17 Motion | Timings in `ui_theme.h`; `PcUi_Ease` and `PcUi_Blink` by the clock, still under Reduced Motion | press in the shared controls, the title fade, caret, field menu, level-up panel; full-screen menus and the keyboard slide in (140) through `PcUiFrame_Opens` and `PcUiFrame_EndFrame`, which move the drawn picture and never the hit areas |
| Unova Link | Lists, titles, explanations and questions are the port's; the game's sprites are drawn in the panel when it has any. Sending and receiving keys, Memory Link and 3DS Link stop at the game's "wireless communications are off" message, so their inner pictures were never on screen to be seen | The port has no wireless |
| 7 Footers | Groups are made from the game's buttons and what is bound to each, all at the left; a footer with no room for a group shows "..." and logs a layout check. Keys of the host that no binding changes (Tab, V, T, D, E, H, C, /, F10, Enter, Esc) are shown as written. A controller was never attached: its marks are code only | No controller on the test machine |
| 19 Checks | Overlapping, off-screen and too-small controls; text cut, made much smaller to fit, off the window or over other text; a control moved by selection; a control's picture with no hit area; conversions at every size and scale; the keyboard's and the modal's numbers; no colour outside the theme. `POKEBW2_UI_DEBUG_LAYOUT=1` or `2` draws hit areas, text boxes and middle lines, margins, the strip and a grid | `ui_controls_test.c`, `ui_space_test.c`, run-time `Layout check:` lines |

### Not met

| Area | Deviation | Why it stands today |
| --- | --- | --- |
| 13 Full-screen menus | All nine are drawn to section 13, each in its category's colour. The Pokédex divides its left column into list and stage and keeps its search and filters in the header. The PC Box is drawn by the port from the game's state in three columns, not two: the party's cards (186 wide), the tray under its bar and over its buttons (530), the chosen Pokémon's details (396), 20 apart | The party, the whole box and the details show at once. The game's own arrangement runs underneath, so that every touch, drag and animation is still the game's (`PcBoxUi_Touch` and `Shown` translate) |
| 13 / 1 Window shapes | The menus stay in the 16:9 frame: bands of the canvas above and below on 16:10 and 4:3, at the sides on ultrawide (seen at 1024 × 768, 1280 × 800, 2560 × 1080). The footer alone leaves the frame, for the window's foot and left edge | The panel's numbers are for 1280 × 720 |
| 13 Categories | Town Map takes the version's colour; phrases take Mail's or the Trainer Card's by where they were opened from | Not named in the list of categories: the owner may want others |
| 14 Dialogue and choices | Speech, system messages, signs and choice lists are the port's windows, to the numbers, in the game's font, with the game's own lines, broken again only where the window is too narrow. Words a message colours keep their colour (theme tokens for the light and the dark window); a word wider than a line is broken inside it; a sign keeps its own lines, two a page, with the key that reads on. Choice lists keep between the field's bar and the speech window at every size and interface scale (25 combinations seen), follow the cursor, mark rows above or below (the port's and the game's own scrolling) and cut an over-long answer with three dots. Still the game's: the place-name banner on entering a map (an animated picture, not a window) | None |
| 10 Battle, wider formats | The panels of a triple battle are 304 wide, three in a row; a triple level-up was not seen | Compact so that three fit |
| 15 Starter | The balls rest near 26 %, 50 % and 74 %: the game's camera, which is not altered | The game's own scene |
| 5 / 6 Pictures | Icons, the battle commands and the field party's blue rows keep their drawn colours, the same in both versions. White 2's colours were seen only on Black 2's game: White 2 compiles and has never been run | Needs White 2's own files |
| 17 Motion | The field menu's closing (110) is not on the screen; the pictured controls (battle commands and moves, field menu, keyboard keys) change to their chosen picture at once, not over 80 | The game closes the field menu itself, at once; a picture has no state between two |
| 20 Review | Seen at 1024 × 768, 1280 × 720, 1280 × 800, 1920 × 1080 and 2560 × 1080: the menu tour. At 1920 × 1080 also keyboard, PC Box, Pokédex, Town Map. Anchored windows at all five interface scales: system message and question; battle at 80, 100 and 125 %. Not run in this pass: live resizing, fullscreen changes, focus loss (seen in an earlier pass on a visible window); Mail writing | Not reached in that pass |
