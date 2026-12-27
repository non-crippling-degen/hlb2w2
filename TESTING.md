# Testing the alpha

You need your own dump of Pokémon Black Version 2 (USA, Europe), an `.nds` file. White 2 and other regions do not work.
Nobody can send you one, and it is not in the download.

## Starting

1. Open the version for your system (see "Playing" in the README) and choose your dump.
2. Press Install. It needs the internet once and about 520 MB, and compiles the game on your computer, so it takes a
   while on a slow one.
3. Press Play. F10 leaves the game; Settings has the keys and the controller.

Your computer will warn that the app is from an unknown developer. On a Mac: System Settings > Privacy & Security >
Open Anyway. On Windows: More info, then Run anyway.

## Before you play

- Save often, in the game. It keeps the last five saves as copies, and Save Data in the main menu can put one back.
  Deleting a save there deletes its copies too, for good.
- Use this for a new game, not one you care about. Saves from a DS or an emulator do not load.
- Trading, battles with other players and anything else online are missing. The game says so and goes on.

## What is worth trying

Nobody has yet played it by hand past the first town, so simply playing the story is the most useful thing. Also:

- every kind of battle, and whether the scene behind it looks right (a wall in front of the camera, someone in the air)
- buildings, caves, the PC boxes, shops and anything that opens a new screen
- sound: missing, crackling, or the wrong music
- a controller, full screen, and changing the size of the window

## When something goes wrong

Send all of these:

- **What happened**, what you were doing just before, and where in the game you were.
- **Your system**, and the graphics card if you know it.
- **A picture**, if it looked wrong: F12 saves one in the folder of the saves.
- **The log.** It is in this folder:

  | System | Folder |
  | --- | --- |
  | macOS | `~/Library/Application Support/hlb2w2` |
  | Windows | `%LOCALAPPDATA%\hlb2w2` |
  | Linux | `~/.local/share/hlb2w2` |

  `install-log.txt` if it would not install, and `log.txt` if it went wrong while playing. If you have started the game
  again since, send `log-previous.txt`. The logs hold what the game did, your system and graphics card, and the names of
  folders, which can include the name of your account on the computer.
- **The save**, if it happens every time you load it. The saves are apart from the logs, in `pokebw2/pokebw2-pc` in
  `~/Library/Application Support` on a Mac, `%APPDATA%` on Windows and `~/.local/share` on Linux.
