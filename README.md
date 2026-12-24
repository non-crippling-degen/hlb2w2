# hlb2w2

Headless Black 2 and White 2: a two-screen handheld RPG, played on one screen, natively on a PC.

This is a set of changes on top of [fuddlesworth/pokebw2](https://github.com/fuddlesworth/pokebw2), a decompilation of
Pokémon Black 2 and White 2 with a native PC port in progress. That project does the heavy lifting. This one pushes
its PC port towards something you can play from start to credits on a single widescreen view.

## What is in this repository

Only the port's own code:

- `pc/` is the host layer (C99, SDL3 GPU): renderer, input, audio, save handling and the one-screen menus.
- `patches/` holds line edits to 35 files of the decompilation, as `ed` scripts: line numbers and replacement lines,
  nothing else.
- `setup.sh` fetches the decompilation at the commit these edits were written against and lays the port over it.

There is no game code, no game data and no ROM here, and there never will be. You need your own copy of the game,
dumped from a cartridge you own. The decompilation's README explains how it builds from that dump.

## Building

```sh
./setup.sh                      # clones the decompilation into ./upstream and applies the port
cd upstream                     # then build the decompilation as its README describes
cmake -S pc -B build/pc -G Ninja
cmake --build build/pc
./build/pc/pokebw2-pc --boot --data-root build/b2_us/files
```

You need CMake, Ninja, Python 3.11+, SDL3 3.2+, FreeType, librsvg and glslc, plus whatever the decompilation asks for.

## What this adds to the upstream port

- **Battles on the map you are standing on.** The battle is staged on the field around the player instead of the
  stock arena. `POKEBW2_REAL_MAP_BATTLES=0` brings the arenas back.
- **Every battle style on one screen.** Double, triple and rotation battles get HP boxes for everything on the field,
  a target picker, Shift, and rotation controls.
- **Lower-screen features as overlays.** The field menu, the naming prompt, the first partner's choice and the
  Xtransceiver draw over the scene. The C-Gear opens with C (view only: the port has no wireless).
- **Screens the port could not open before.** The Xtransceiver, the message after a lost battle, the Hall of Fame,
  the credits and the rest of the ending, PC boxes, egg hatching, the move tutor, the mailbox, the Pal Pad and more
  are built in.
- **Speed.** Hold Space for 2x, Space + Left Shift for 4x, with music at its normal tempo. Text speed gains "Instant".
- **Fixes that only matter off the original hardware.** Sizes that assumed four-byte pointers, a few things used
  just after being freed, and extended background palettes that the console switched on by itself.

## Status

Checked with scripted runs: a new game through the opening, saving and loading, every field-menu screen, an
Xtransceiver call, single, double, triple and rotation battles, losing a battle, and the ending from the Hall of
Fame to the title screen.

Not checked: anything past the first town in normal play. Most of the newly built screens have never been opened.
Mouse input on the new overlays is wired but untried. Importing a save from the original hardware does not work.
Wireless, Wi-Fi, trading and battle videos are absent and stop the game if reached.

The overlays are plain on purpose. Function first; looks later.

## Test switches

Environment variables used by the scripted runs. They are test aids, not features.

| Variable | Effect |
| --- | --- |
| `POKEBW2_TEST_OFFSCREEN=1` | Hidden window, no vsync pacing |
| `POKEBW2_TEST_TURBO=N` | N game ticks per presented frame |
| `POKEBW2_TEST_SHOTS=PREFIX:N` | A screenshot every N ticks |
| `POKEBW2_TEST_FULL_MENU=1` | Party, Pokédex and a few items in a new game |
| `POKEBW2_TEST_WILD_BATTLE=TICK` | A wild battle from the field |
| `POKEBW2_TEST_TRAINER_BATTLE=0..3` | Makes that a single, double, triple or rotation trainer battle |
| `POKEBW2_TEST_BLACKOUT=TICK` | What follows a lost battle |
| `POKEBW2_TEST_GAME_CLEAR=TICK` | The ending |
| `POKEBW2_TEST_STARTER=TICK` | The first partner's choice |
| `POKEBW2_TEST_CGEAR=1` | Gives the player a C-Gear and keeps its overlay open |
| `POKEBW2_TEST_PARTY=N` | Fills the party to N with Pokémon in different states, and the Pokédex with a few entries |
| `POKEBW2_TEST_EVENTS=FILE` | Posts key presses, clicks and typed text at given ticks |
| `POKEBW2_TEST_SIZE=WxH` | Renders the hidden window at that size |
| `POKEBW2_TEST_PAD_HINTS=1` | Shows the controller's button marks in the hints without a press |
| `POKEBW2_TEST_FRAME_TIMES=TICK` | Logs at exit how long frames took and how far apart they came, from that tick on |
| `POKEBW2_TEST_YESNO=TICK` | Asks a yes/no question in the field once that tick has passed |
| `POKEBW2_TEST_SHOP=TICK` | Opens the first Poké Mart's counter in the field once that tick has passed |
| `POKEBW2_TEST_BOX=TICK` | Opens the PC Box, to move Pokémon, once that tick has passed |

## Credits

- [fuddlesworth/pokebw2](https://github.com/fuddlesworth/pokebw2) and its contributors: the decompilation and the PC
  port this builds on. Almost everything in `pc/` started there.
- [Project Eidos](https://github.com/Project-Holon/eidos): the reference for what a one-screen remaster of this
  generation can feel like, real-map battles above all. No code was taken from it.
- [swan](https://github.com/ds-pokemon-hacking/swan), which the decompilation draws its names from.
- [SDL](https://libsdl.org), [FreeType](https://freetype.org), [librsvg](https://gitlab.gnome.org/GNOME/librsvg) and
  MoltenVK.
- Pixel Operator by Jayvee Enaguas, the fallback font, released under CC0.

This project is not affiliated with or endorsed by the owners of the game it runs.

## Licence

GPL-3.0, as the project it is built on. See `LICENSE`.
