# hlb2w2

Pokémon Black 2 as a native PC game, on one wide screen instead of two small ones.

hlb2w2 ("headless Black 2 and White 2") is a port, not an emulator: the game's own code, compiled for your computer,
with a host layer that puts everything the two screens showed into one window. Battles happen on the map you are
standing on, the lower screen's menus are overlays, and there are eight saves, remappable keys, controller support and
a speed-up key. You bring your own ROM, and the app builds the game from it on your computer.

It is an alpha. Black 2 (USA, Europe) installs and plays on Apple silicon Macs; the Windows and Linux versions build
but have not been seen running, and White 2 is untested. The aim is a game you can play from start to credits.

## What is in this repository

Only the port's own code:

- `pc/` is the host layer (C99, SDL3 GPU): renderer, input, audio, save handling and the one-screen menus.
- `patches/` holds line edits to 139 files of the decompilation the port is built on (see [Credits](#credits)), as
  `ed` scripts: line numbers and replacement lines, nothing else.
- `launcher.py` and `fetch.py` are the app that installs and starts the game from your ROM, and `package/` makes the
  self-contained versions of it.
- `setup.sh` fetches the decompilation at the commit these edits were written against and lays the port over it, for
  working on the port.

There is no game code, no game data and no ROM here, and there never will be. You need your own copy of the game,
dumped from a cartridge you own. The decompilation's README explains how it builds from that dump.

## Playing

There is a version for each system. Each has all it needs inside it, a compiler included, and installs nothing on the
computer. Open it, choose your dump of Black 2 (USA, Europe) and press Install, then Play.

| Version | Open | State |
| --- | --- | --- |
| `hlb2w2-macos-arm64.dmg`: Apple silicon, macOS 13 or newer | `hlb2w2.app` | Installed from a ROM and run |
| `hlb2w2-windows-x64.zip`: Windows 10 and 11, 64-bit Intel or AMD | `hlb2w2.exe`, once the archive is extracted | The game compiles and links for it with the version's own files; never run there |
| `hlb2w2-linux-x64.tar.xz`: 64-bit Intel or AMD, glibc 2.31 or newer (Ubuntu 20.04, Debian 11) | `hlb2w2` | The same |

An install takes the game's data files out of the ROM, fetches the part of the decompilation the port is built from
(about 11 MB, the only thing that needs the internet), lays the port over it and compiles the game on your computer.
No version contains any of the game, compiled or not. A newer version's button says Update, and only what changed is
compiled again. Everything an install makes is in one folder, about 520 MB; delete it to start over. Saves are kept
elsewhere.

| System | Folder |
| --- | --- |
| macOS | `~/Library/Application Support/hlb2w2` |
| Windows | `%LOCALAPPDATA%\hlb2w2` |
| Linux | `~/.local/share/hlb2w2` |

The versions are not signed by a registered developer, so the first start needs your consent: on a Mac, Open Anyway
under System Settings > Privacy & Security; on Windows, More info, then Run anyway.

The app asks GitHub for a newer release each time it opens, and offers it with a button. "Get alpha N" fetches what
changed in the port, a few megabytes, and builds the game again; nothing is fetched unless you press it. Now and then a
release needs a newer compiler or library than the app carries. It then asks you to download the whole version.

To make them, run `package/make.py` on an Apple silicon Mac that has the tools listed under "Building by hand". They
land in `build/versions`. `python3 tests/test_launcher.py` tests the app. A release is tagged `alpha-N`, with the N of
`PC_VERSION` in `pc/log.h`, and holds the three `hlb2w2-update-*.zip` beside the versions: the app finds updates by
these names.

## Building by hand

```sh
./setup.sh                      # clones the decompilation into ./upstream and applies the port
                                # (it stops, changing nothing, if a file it would replace is yours)
cd upstream                     # then build the decompilation as its README describes
cmake -S pc -B build/pc -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/pc
./build/pc/pokebw2-pc --boot --data-root build/b2_us/files
```

You need CMake, Ninja, Python 3.11+, SDL3 3.2+, FreeType, librsvg and glslc, plus whatever the decompilation asks for.

## What this adds to the upstream port

- **Battles on the map you are standing on.** At an encounter the loaded map is read back through the game's own
  renderer and collision, a place and a facing are found where every Pokémon and the battle camera's whole path are
  clear, and the battle is shown there, with shadows on the map's ground. Whole objects may be left out; nothing is
  cut. `Settings > Graphics` chooses the original backgrounds instead, and the shadows. `pc/BATTLE_WORLD.md` says how
  it works and what it does not do yet.
- **Every battle style on one screen.** Double, triple and rotation battles get HP boxes for everything on the field,
  a target picker, Shift, and rotation controls.
- **Lower-screen features as overlays.** The field menu, the naming prompt, the first partner's choice and the
  Xtransceiver draw over the scene. The C-Gear opens with C or SELECT and can be switched on and off, with Pass Powers
  and Funfest Missions; it reaches no other player, as the port has no wireless.
- **Screens the port could not open before.** The Xtransceiver, the message after a lost battle, the Hall of Fame,
  the credits and the rest of the ending, PC boxes, egg hatching, the move tutor, the mailbox, the Pal Pad and more
  are built in.
- **Smoother films.** The opening and the other prerendered films are enlarged by a smooth, sharpened filter
  instead of as blocks.
- **Speed.** Hold Space for 2x (the settings go up to 8x), Left Shift doubling it, with music at its normal tempo.
  Text speed gains "Instant".
- **A title screen and main menu made for one wide screen.** The title's own scene fills the window, and any key,
  button or click starts. The menu shows the saved game as a card with its party beside the game's own entries, all
  of them clickable, with Save Data, Settings and Exit Game added.
- **Eight saves, and a way back.** Each save is a file of its own, shown with its trainer, play time and badges, and can
  be copied, named or deleted. Before the game writes over a save, the save as it stood is kept beside it, five copies
  deep, and Save Data can put one back after asking. Deleting a save takes its copies too.
- **Settings that hold before a game is loaded.** Window, keys, controller, volumes for music, effects and cries,
  what to do out of focus, reduced motion and contrast live in `host.cfg`, read before the window opens.
- **A bar over the field** with the place, the time and the keys for the menu and the registered item. F2 hides it,
  F3 shows the frame rate, F10 asks before leaving for the title screen or quitting, F12 saves a screenshot.
- **Fixes that only matter off the original hardware.** Sizes that assumed four-byte pointers, a few things used
  just after being freed, and extended background palettes that the console switched on by itself.

## Status

An alpha. Expect crashes, keep more than one save, and see [TESTING.md](TESTING.md) for what to send when it goes wrong.

Checked with scripted runs on a Mac: a new game through the opening to the first town, saving and loading, every
field-menu screen, PC boxes, an Xtransceiver call, single, double, triple and rotation battles, losing a battle, and
the ending from the Hall of Fame to the title screen.

Not checked: anything past the first town in normal play. Most of the newly built screens have never been opened, and
the ending was only reached by a shortcut. Importing a save from the original hardware does not work.

Wireless, Wi-Fi, trading with other players and battle videos are absent. So are some fifty screens, nearly all of them
for those; the game says so and goes on without them.

White 2 has never been built here: its accent colours are chosen when the game is built, and nothing else about it has
been looked at.

## Test switches

Environment variables used by the scripted runs. They are test aids, not features.

| Variable | Effect |
| --- | --- |
| `POKEBW2_TEST_OFFSCREEN=1` | Hidden window, no vsync pacing |
| `POKEBW2_TEST_TURBO=N` | N game ticks per presented frame |
| `POKEBW2_TEST_SHOTS=PREFIX:N` | A screenshot every N ticks |
| `POKEBW2_TEST_SHOTS_LEVEL_UP=1` | Those screenshots only while a battle's level-up panel is up |
| `POKEBW2_TEST_LEVEL_UP=A[:B[:NAME]]` | With a test battle: a Snivy at level A one point short of the next, a Tepig at level B holding an Exp. Share, and the Snivy's nickname |
| `POKEBW2_TEST_LEVEL_UP_HOLD=MS` | Each stage of the level-up panel stays up that long, whatever is pressed |
| `POKEBW2_TEST_FULL_MENU=1` | Party, Pokédex and a few items in a new game |
| `POKEBW2_TEST_WILD_BATTLE=TICK` | A wild battle from the field |
| `POKEBW2_TEST_TRAINER_BATTLE=0..3` | Makes that a single, double, triple or rotation trainer battle |
| `POKEBW2_TEST_WARP=TICK:ZONE:DOOR[,...]` | Moves the player to a zone's numbered door (or `TICK:ZONE:X:Z`, a grid square) |
| `POKEBW2_TEST_CLOCK=MONTH:HOUR`, `POKEBW2_TEST_SEASON=0..3` | The clock's month and hour, and the saved season before a test warp |
| `POKEBW2_TEST_TEXTURE_GUARD=1` | Stops the game if drawing a frame changes the game's texture or palette memory |
| `POKEBW2_BATTLE_WORLD_DEBUG=1`, `POKEBW2_BATTLE_WORLD_DUMP=DIR` | Logs each battle's placement; writes a picture of its map from above |
| `POKEBW2_TEST_NICKNAME=TICK` | Opens the name entry for the first Pokémon of the party from the field; the name typed is not kept |
| `POKEBW2_TEST_UI_SCALE=0..4` | Stands in for the Interface scale setting: 80, 90, 100, 110, 125 percent |
| `POKEBW2_UI_DEBUG_LAYOUT=1` or `2` | The layout view: hit areas and centred text boxes with their middle lines; with 2, the margins, the footer's strip and a grid of 16. Faults of a screen's controls (overlapping, off the screen, too small) are logged |
| `POKEBW2_TEST_FULLSCREEN=TICK` | Goes to a borderless full screen at that tick and back 180 ticks later |
| `POKEBW2_TEST_MINIMIZE=TICK` | Minimises the window at that tick and restores it six seconds later |
| `POKEBW2_TEST_BATTLE_AUDIT=1` | With a test warp: places and judges a battle from every encounter square of each map arrived at, for every rule, wild and against a trainer |
| `POKEBW2_TEST_BLACKOUT=TICK` | What follows a lost battle |
| `POKEBW2_TEST_GAME_CLEAR=TICK` | The ending |
| `POKEBW2_TEST_STARTER=TICK` | The first partner's choice |
| `POKEBW2_TEST_CGEAR=1` | Gives the player a C-Gear and opens its panel once |
| `POKEBW2_TEST_PARTY=N` | Fills the party to N with Pokémon in different states, and the Pokédex with a few entries |
| `POKEBW2_TEST_EVENTS=FILE` | Posts key presses, clicks and typed text at given ticks |
| `POKEBW2_TEST_SIZE=WxH` | Renders the hidden window at that size |
| `POKEBW2_TEST_PAD_HINTS=1` | Shows the controller's button marks in the hints without a press |
| `POKEBW2_TEST_FRAME_TIMES=TICK` | Logs at exit how long frames took and how far apart they came, from that tick on |
| `POKEBW2_TEST_YESNO=TICK` | Asks a yes/no question in the field once that tick has passed |
| `POKEBW2_TEST_SHOP=TICK` | Opens the first Poké Mart's counter in the field once that tick has passed |
| `POKEBW2_TEST_BOX=TICK` | Opens the PC Box, to move Pokémon, once that tick has passed |
| `POKEBW2_TRACE_AUDIO=1` | Logs once a second the music's state and the peak of every sounding player, music and effects apart |

A run with any `POKEBW2_TEST_` switch or a replayed input file must name saves of its own (`POKEBW2_SAVE_FILE` or
`POKEBW2_SAVE_DIR`): it is refused the player's saves and settings otherwise.

Not test aids, but useful with them: `POKEBW2_SAVE_FILE` names a single save (its host settings are then
`<save>.host.cfg`), `POKEBW2_SAVE_DIR` moves the three saves and `host.cfg` to another directory, and
`POKEBW2_CONFIG_FILE` names another host settings file. `POKEBW2_TEST_EVENTS` also takes `TICK w DY` for the wheel.

## Credits

- [fuddlesworth/pokebw2](https://github.com/fuddlesworth/pokebw2) and its contributors: the decompilation and the PC
  port this builds on. Almost everything in `pc/` started there.
- [Project Eidos](https://github.com/Project-Holon/eidos): the reference for what a one-screen remaster of this
  generation can feel like, real-map battles above all. No code was taken from it.
- [swan](https://github.com/ds-pokemon-hacking/swan), which the decompilation draws its names from.
- [SDL](https://libsdl.org), [FreeType](https://freetype.org), [librsvg](https://gitlab.gnome.org/GNOME/librsvg) and
  MoltenVK. The self-contained versions also carry [Zig](https://ziglang.org), for its C compiler, and
  [Python](https://python.org), as [built by Astral](https://github.com/astral-sh/python-build-standalone); the
  licences are in each version's `app/licenses`.
- Pixel Operator by Jayvee Enaguas, the fallback font, released under CC0.

This project is not affiliated with or endorsed by the owners of the game it runs.

## Licence

Copyright (C) 2026 non-crippling-degen, for the changes made in this repository.

GPL-3.0, as the project it is built on. See `LICENSE`.
