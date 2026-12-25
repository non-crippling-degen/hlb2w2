# Battles on the map they began on

With `Settings > Graphics > Battle backgrounds` on Real map, a battle is shown in the place where it started: the
field's own map, seen by the battle's own camera, in place of the game's arena. This page says how, what is done and
what is not. The design follows Project Eidos's battle map (`docs/battle-map.md`, `docs/battle-backdrop.md` and
`engine/world/` there, MIT licence), which does the same for Black and White; nothing of its code is copied.

## How this differs from Eidos, and why

Eidos reads the game's archives with readers of its own and builds a map from files. This port links the game's own
map loader and the game's own model renderer, so it does not parse anything: at the encounter it draws the map that is
already loaded once more, through the game's renderer, with the geometry layer keeping positions instead of
projecting them. That gives the same result for less code and keeps the map in its live state (season, opened doors,
the light of the hour) for nothing. The cost is that only the chunks the field has loaded are there (four around the
player on most maps), where Eidos can build further out.

| Eidos | Here |
|---|---|
| `engine/world/map/` builds chunks, models and textures from the archives | `pc/battle_world/capture.c` redraws the loaded chunks and props with `PcGx.eye_capture`, and copies texture memory |
| `map/walk.c`, `ground.c`: the walk grid and heights | the game's `FieldG3DMapper_GetTerrain`, read into a grid of 57 squares a side |
| `place/trees.c`: objects found in the map's mesh | `chunk.c`: a chunk's triangles joined by shared corners; pieces that stand become objects |
| `place/search.c`: the near search | `placement.c`: the same idea with sixteen facings instead of eight and a finer one |
| `bmap_spots.c`, the spot table and its editor | `overrides.c` and `assets/battle_world/placements.tsv`; no editor |
| `map/repair/`, `remade/`: mended and rebuilt models | `repair.c`: both-sided faces, and a table by hand; nothing rebuilt |
| `plat_sun.c`: shadow maps from the field's sun | a shadow laid in the shader on the ground under each sprite, where it is that frame |
| slot tables moved for the foe's height | the map leans between the two sides instead; the game's tables are untouched |

## The path of a battle

1. `EventBattleCall_Callback` (`src/ov012/event_battle.c`) calls `PcBattleWorld_Begin` in its first step, before the
   encounter's effect: the last moment the field is whole.
2. `capture.c`, on the game's thread, about 1 to 6 ms: the encounter (zone, the player's place and facing, season,
   day period, weather, surfing or not, indoors or out), the field's clear colour and fog (`lighting.c`), every loaded
   chunk and prop as map-space triangles with the object each belongs to, a copy of the texture and palette memory,
   and the walk grid. Field actors (people, the player) are left out.
3. A worker thread takes the snapshot, which nothing else touches from then on: `repair.c`, then the override table,
   then `placement.c` (5 to 30 ms), `visibility.c`, and the map moved into battle space (`scene.c`). The encounter's
   effect lasts about two seconds, so the battle's first frame never waits in practice; if it had to, it would.
4. Each battle frame `PcBattleWorld_Compose` takes the game's arena model out of the frame's list and gives the
   renderer the battle camera's matrix. `gx_video.c` draws a sky, then the map from a vertex buffer that was uploaded
   once, with the saved textures, behind the game's own battle picture. The sprites, effects and timing are the game's.

## Placement

A map point goes to battle space by a turn about the vertical and one scale, 0.18 battle units to a map unit (Eidos's
measure for the same maps and the same battle view; a grid square is 2.88 units, and a single battle's two sides are
six squares apart). The search tries every open square within six of the player with sixteen facings (a trainer's
battle within an eighth of a turn of the player's facing). A place costs, in `placement.c`:

- a Pokémon on a wall, off the map, on water in a land battle (or the reverse), or off the tall grass the battle
  began in;
- the two sides' grounds apart; more than 20 units is another level;
- walls and objects on the line between the sides or in a Pokémon's own space;
- a line of sight crossed, from the command camera and from the view the opening pulls back to, to each Pokémon's
  feet, middle, head and two sides. The ground across a line costs most, an object least, since an object can go;
- the rest of the camera's way, read from the game's own camera through whole battles
  (`POKEBW2_BATTLE_WORLD_CAMERA=1`): where the opening starts (beside a wild Pokémon, or before a trainer, who
  stands behind the foe's line), the close-up of the foe that moves use, and the views halfway along the opening's two
  legs. Each is tested for what stands at its lens, in its own place and between it and what it looks at;
- a camera under the ground or in an object;
- little open ground ahead of and behind the player's side;
- distance from the encounter (6 a square) and turn from the player's facing (18 an eighth of a turn).

A side's first Pokémon in a wall, another level, or the command camera under the ground are hard faults. When the best
place has one, the battle uses the game's own background: that is the fallback, and it is the same every time. The
last 32 placements are kept by encounter square, facing and rule.

## What goes, and what is mended

Nothing is cut. `visibility.c` takes an object out whole, for the whole battle, when a still camera (the command
camera, the opening's, a close-up) is in or beside it, a Pokémon stands in it, or it crosses the command camera's
line to a Pokémon. The ground never goes. `repair.c` draws every face from both sides, so a wall seen from behind
shows its picture and not the sky; `assets/battle_world/repairs.tsv` can hide a building model or leave it
one-sided.

## Settings

- Battle backgrounds: Real map, Original (`battle_background` in `host.cfg`). `POKEBW2_REAL_MAP_BATTLES=0` also
  gives the originals.
- Battle shadows: Off, Original (the sprites' own), Soft, Sharp (`shadow_quality`). Soft and Sharp darken whatever
  ground lies under each sprite where it is that frame (`BtlvMcss_GetNativePos`), so they follow slopes, lunges,
  switches and faints, shrink under a sprite that leaves the ground and go when the sprite is hidden.
- A move that fades the game's background toward a colour, or hides it, does the same to the map
  (`BtlvField_GetNativeFade`).

## For developers

- `POKEBW2_BATTLE_WORLD_DEBUG=1`: logs the encounter, the place, each part of its cost, the eight best candidates,
  the objects left out and the memory held; draws a line of it over the battle.
- `POKEBW2_BATTLE_WORLD_DUMP=DIR`: a picture of each battle's map from above (grid kinds and heights, object bounds,
  chunk edges, candidates, the encounter, each Pokémon, the cameras and their views). `debug.c` has the key.
- `POKEBW2_BATTLE_WORLD_SCALE=K`, `POKEBW2_TEST_SHADOWS=0..3`.
- `POKEBW2_TEST_BATTLE_AUDIT=1` with `POKEBW2_TEST_WARP`: on each map arrived at, places a battle from every
  encounter square (every other one, four facings, single and double) and logs how many could not be staged.
- Every battle logs one line: objects, triangles, capture and placement times, cache hits.

## Game-side hooks

All under `POKEBW2_PC`, each a few lines, published as line edits like the port's others:

- `src/ov012/event_battle.c`: `PcBattleWorld_Begin` in the battle call's first step and `PcBattleWorld_End` when the
  battle returns.
- `src/ov168/btlv_effect.c`: skips the stage discs and marks the arena model's triangles (as the old backdrop did),
  turns the sprites' own shadows off when the host draws its own or none, and `BtlvEffect_GetNativeFieldFade`.
- `src/ov168/btlv_mcss.c`: `BtlvMcss_GetNativePos`. `src/ov168/btlv_field.c`: `BtlvField_GetNativeFade`.
- Weather, a fault of the port and not of the battles: `WEATHER_PARTICLE_WORK_SIZE` (`include/field/field_weather.h`)
  gives a particle 0x50 bytes of work on the host where the console has 0x28, because a snowflake's two pointers made
  it 0x30 and its last fields lay over the particle list's link; `WEATHER_PARTICLE_FITS` fails the build if a
  weather's particle outgrows it.

## Checked

- `pc-battle-world` (CTest): open ground, a wall, a trainer's limit, nowhere to stand, levels, a hand-fixed place,
  whole-object visibility, objects in a chunk's mesh.
- The audit over 15 zones (the player's house, Routes 1, 3, 4, 5, 19, 20 and 22, Floccesy Ranch, Virbank Complex,
  Relic Passage, Castelia Sewers, Pinwheel Forest, Lostlorn Forest, Reversal Mountain): 4,920 placements, 0 unfit.
  Again once the camera's whole way was tested, over 8 zones (Routes 6, 19 and 20, Floccesy Ranch, Virbank Complex,
  Relic Passage, Castelia Sewers, Chargestone Cave): 3,528 placements, 0 unfit.
- Screenshots looked at, on Vulkan, one instance at a time, scratch saves: Route 19 (single, double, triple,
  rotation, a trainer's opening), Route 20 in each of the four seasons by day and at night, a battle on water
  (`POKEBW2_TEST_WATER=1` stands it on the nearest water; the player was not surfing), Floccesy Ranch, Virbank
  Complex, Aspertia City, Relic Passage, Castelia Sewers, Virbank and Castelia Gyms, a Pokémon Center, Village
  Bridge, Marvelous Bridge, Driftveil Drawbridge, the town outside Chargestone Cave in snow; openings frame by
  frame; shadows through an attack; the four shadow settings; the original background; 1280x800, 2560x1080,
  1024x768 and 2560x1440 (the port's canvas is 16:9 and is letterboxed at the others, as before).
- Route 6 and Chargestone Cave in winter under AddressSanitizer for a minute: no report after the weather fix.
- Battle frames on an M2 Pro, 1280x720: Route 19 against the first backdrop, 4.84 ms mean (99th percentile 9.4)
  before and 4.47 ms (7.2) after; Aspertia City against unova-ui's later backdrop, 5.08 ms (7.4) before and
  5.13 ms (7.3) after, 395 MB at most in both. One run each: the differences are within what a run varies by.

## Not done

- Tall grass is still the field's flat sheets; Eidos stands tufts up.
- No model is rebuilt as a body, no ledge gets a side, and the map ends at the loaded chunks with sky beyond: no sea
  to the horizon, no clouds.
- The foe's side is levelled by leaning the map, not by moving the game's slot tables.
- Field actors are not in the map.
- The map follows the fade of the game's background model. No move that fades it was among those played in the
  tests, so that path was not seen working; fades of the sprites' and the 2D layers' palettes are the game's own.
- A battle begun by a surfing player was not run.
