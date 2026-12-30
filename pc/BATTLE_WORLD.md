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
| `map/walk.c`, `ground.c`: the walk grid and heights | the game's `FieldG3DMapper_GetTerrain`, read into a grid of 57 squares a side; on the streets and bridges that have no grid (Castelia City, Skyarrow Bridge), the rails the player goes along (`ReadRails`) |
| `place/trees.c`: objects found in the map's mesh | `chunk.c`: a chunk's triangles joined by shared corners; pieces that stand become objects |
| `place/search.c`: the near search | `placement.c`: the same idea with sixteen facings instead of eight and a finer one |
| `bmap_spots.c`, the spot table and its editor | `overrides.c` and `assets/battle_world/placements.tsv`; no editor |
| `map/repair/`, `remade/`: mended and rebuilt models | `repair.c`: both-sided faces, and a table by hand; `rebuild.c`: bodies made at run time from the map's own pictures |
| `plat_sun.c`: shadow maps from the field's sun | a shadow laid in the shader on the ground under each sprite, where it is that frame |
| slot tables moved for the foe's height | the map leans between the two sides instead, in eight level steps that triangles are cut at so no edge parts from its neighbour; the game's tables are untouched |

## The path of a battle

1. `EventBattleCall_Callback` (`src/ov012/event_battle.c`) calls `PcBattleWorld_Begin` in its first step, before the
   encounter's effect: the last moment the field is whole.
2. `capture.c`, on the game's thread, about 1 to 6 ms: the encounter (zone, the player's place and facing, season,
   day period, weather, surfing or not, indoors or out), the field's clear colour and fog (`lighting.c`), every loaded
   chunk and prop as map-space triangles with the object each belongs to, a copy of the texture and palette memory,
   and the walk grid. Field actors (people, the player) are left out. Where the field is still reading a chunk
   (it does so a little each frame, for up to a second after the player passes the middle of one), it is read to its
   end first (`FieldChunk_LoadFullSync`, as when the field opens), so half of the map is never missing.
3. A worker thread takes the snapshot, which nothing else touches from then on: `repair.c`, then the override table,
   then `placement.c` (10 to 300 ms, the longest in a street or a town), `visibility.c`, and the map moved into battle space (`scene.c`). The encounter's
   effect lasts about two seconds, so the battle's first frame never waits in practice; if it had to, it would.
4. Each battle frame `PcBattleWorld_Compose` takes the game's arena model out of the frame's list and gives the
   renderer the battle camera's matrix. `gx_world.c` draws a sky, then the map from a vertex buffer that was uploaded
   once, with the saved textures, behind the game's own battle picture. The sprites, effects and timing are the game's.

## Placement

A map point goes to battle space by a turn about the vertical and one scale, 0.18 battle units to a map unit (Eidos's
measure for the same maps and the same battle view; a grid square is 2.88 units, and a single battle's two sides are
six squares apart). The search tries every open square within six of the player with sixteen facings. A place costs,
in `placement.c`:

- a Pokémon on a wall, off the map, on water in a land battle (or the reverse), or off the tall grass the battle
  began in;
- the two sides' grounds apart; more than 20 units is another level; and a battle on another level than the one it
  began on (a walkway over the grass);
- walls and objects on the line between the sides or in a Pokémon's own space;
- a line of sight crossed, from the command camera and from the view the opening pulls back to, to each Pokémon's
  feet, middle, head and two sides. The ground across a line costs most, an object least, since an object can go;
- the rest of the camera's way, read from the game's own camera through whole battles
  (`POKEBW2_BATTLE_WORLD_CAMERA=1`): where the opening starts (beside a wild Pokémon, or before a trainer, who
  stands behind the foe's line), the close-up of the foe that moves use, and the views halfway along the opening's two
  legs. Each is tested for what stands at its lens, in its own place and between it and what it looks at. A rotation
  battle's commands are chosen from a view of its own, further back, and its turns played in the others' command
  view: both count;
- a camera under the ground or in an object, and, for less, what stands close by at a view's lower corners (a rail,
  a bench);
- a side's lead hidden, or something at the lens, at the ends of the way the waiting camera wanders from the command
  view (some four units across, two and a half up or down and two back): less again, and it never rules a place out;
- little open ground ahead of and behind the player's side;
- distance from the encounter (6 a square) and turn from the player's facing (18 an eighth of a turn). A trainer
  stands where the player looks, so a trainer's battle that turns further than an eighth of a turn costs 60 more: it
  does so only where no other place will do.

Any Pokémon in a wall, off the map, on the wrong kind of ground or on another level than its side, and a camera
under the ground at any point of its way, are hard faults: in a double, triple or rotation battle every Pokémon is
held to them, not only each side's first. The last 32 placements are kept by encounter square, facing and rule.

## Whether the place can be shown

The search weighs; `validate.c` judges, by tests of its own, the place the search took, after `visibility.c` has
decided what goes: every Pokémon on open ground of the right kind and level, with ground drawn under it (the walk
grid reaches further than the loaded chunks); each Pokémon in the command camera's view with no ground between; no
camera under the ground; nothing that stays (the ground's mesh, which holds woods and cliffs too) right before a
lens; no held view (the command view and the one the player's Pokémon is sent out in) that the ground's walls right
before it take up over half of, or 30 % of when they stand at the lens (`Walled`; a bank at the side of the picture is
scenery); and no view that is mostly nothing. A view is sampled with twenty lines. In a room or a
cave there is no sky, and the plain black faces that skirt a room count as nothing: more than 12 % of the command
view empty, or 40 % of a view the camera passes through, and the place cannot be shown. Black faces with a picture on
them count too when a place is chosen: with more than 10 % of the command view black, up to eight places are looked at and
the one with the least black is taken. In the open the nothing is
sky past the edge of the loaded map, counted only where a line comes down to the battle's level and then meets
nothing at all, and borne up to 30 % and 60 %. Lower ground over a ledge is not nothing, nor is the sea past the
map's edge, which is laid before a place is looked for.

A place that cannot be shown gives way to the next best of the 64 that the search kept, and then to those of a second
search from seven to twelve squares off. In all of these the ground may also not hide the two leads from the view the
player's Pokémon is sent out in, nor what the opening and the close-up of the foe look at; where every place has that
fault (a small round tower, a walled pond), the best of them is taken all the same. When none can be shown at any scale
(below), the battle uses the game's own background, platforms and all: that is the fallback, and it is the same every
time. A place fixed by hand is never overruled.

Every battle on the game's own background says so in the log, once, with nothing to turn on:
`Battle background: the game's own, not the map: zone 496, square (1, 1), trainer single battle; at 0.18 none of the 58
places judged could be shown (empty view 58); at 0.22 ...`. The numbers count the places with each fault, the commonest
first. The other reasons are no open ground near, none of the places searched holding the battle, the setting, a row of
`placements.tsv`, a field that could not be read, no memory, and a battle that did not begin on the field (the subway's,
recorded ones, link battles), which is said once until the field's next.

## A larger scale

Where nothing can be shown at 0.18, all of it is done again with the map at 0.22 battle units to a map unit, and then at
0.26 (`PcBwScales`, `PcBwValidate_SettleScales`): the two sides are then nearly five and four grid squares apart in place of
six, the camera's way shrinks on the map as much, and the map's things stand that much larger beside the Pokémon. 0.18 is
gone through first, near and far, so a battle that has a place there never changes. The judge's limits are the same at each
scale, but a larger one is taken only for a clean picture. Two things are asked of it that are not asked at 0.18: the ground
may never hide what a passing view is there to show, which 0.18 bears for want of better, and the waiting camera has to see
both leads past the ground from everywhere it turns back (thirteen places, `PcBwLayout_SetScale`; at 0.18 only four of
them count, and only towards the cost). Trees and things before its lens there are left out. A `rock` row in
`placements.tsv` lets trainers' battles in a room bear both all the same (zone 540, until there is something better).
Without the first, trainers' battles on Reversal Mountain had rock over a third of the command view; without the second, the waiting camera slid behind the wall of a Twist Mountain hut for seconds.

What follows the scale is what belongs to the battle: the Pokémon's places and bodies, every camera and line of sight, the
room round a lens, the foe's lift, the lean, the fog's distances, the sea's end, tufts before a lens. What belongs to the
map stays in map units: how far the search goes, what a level is, how high a thing lies over the ground, how far off trees
and grass are fine. The shadows are the Pokémon's own size. The place kept for a square keeps its scale, and a facing fixed
by hand is kept at each scale; a spot fixed by hand stands at 0.18.

A room's floor can be drawn a little under the height the field walks at (2 map units in the huts, 0.5 of a battle unit at
0.26). Once the place is chosen each side is let down to what is drawn under it (`PcBwRebuild_Settle`), so that the feet meet
their shadows at every scale; a deck or a mat holds them up, and water is left alone, its surface being over that height. The
cameras go down too, so the place is judged once more, and stays at the field's height if it would not do.

The battle's line in the log has the scale, and a larger one is followed by why the smaller would not do.

## What goes, and what is mended

Nothing is cut. `visibility.c` takes an object out whole, for the whole battle, when a still camera (the command
camera, the opening's, a close-up) is in or beside it, a Pokémon stands in it, or it crosses the command camera's
line to a Pokémon; the ends of the waiting camera's way count as still cameras for each side's lead. A tree goes too when it stands at the side of one of these views, so near that it would fill a good part of it (`Fills`): no line to a Pokémon meets it there. What else is only at the side of that camera's view stays, or a fence would lose a length; but what looms there so near that only a piece of it is seen goes (`ClearLooming`), and a board between two posts goes with them, and they with it (`ClearHanging`). A building takes with it what stands within it, such as its door. The ground never goes. `repair.c` draws every face from both sides, so a wall seen from behind
shows its picture and not the sky; `assets/battle_world/repairs.tsv` can hide a building model or leave it
one-sided.

The same table says what is made whole, by the name the model or the texture has in the game's files: a building by its
model's, a piece of a block's mesh by the texture that covers the most of it. A thing without a row is left as the
field has it. `rebuild.c` has the builders, `shapes.c` the bodies and `texels.c` reads the pictures; all colours and
drawings are the map's own, read at each battle from the battle's copy of the texture memory.

| Builder | For | What it makes |
|---|---|---|
| `tree` | rows of trees, each a pair of flat pictures and a few leaf discs | a tree for every repeat of the picture (`trees.c`): a plain body on a trunk with roots, and over it a skirt of leaves for each tier, pointed or round. The leaves are the picture's own rows with their lower edge cut out in steps of a texel, painted into a free part of the battle's copy of the texture memory, and go round the tree as often as keeps its texels square. A `tiers` row says in which rows of the picture each tier ends. While a place is looked for a tree is the plain body alone; once the battle has its place each one that stays gets its leaves. Past 20 squares from the encounter it is one flat picture turned to the battle |
| `fence` | fences and railings drawn on one plane | a model of its kind (`fences.c`), in lengths of about four squares, cut between two repeats of the drawing. The word after the row's amount is the kind: `pickets`, `planks`, `logs`, `balusters`, `balustrade`, `stubs`, `bars`, `scrolls`, `ornate`, `lattice`, `frame` or `tubes`. Where its posts stand, how high its rails and tops are and its colours are read from the drawing; its parts are built whole, such as pointed boards, mitred rails with their edges taken off, turned posts with a foot, hoops, and laths with real holes between them, for two to three times the triangles of the plain boxes. They are painted with a small picture of grain, stone or metal made from the drawing's own palette in free texture memory, one for each drawing. Rails that meet are cut along one line, a corner has one post and a free end gets one. The model has a top of its own, so the picture of it from above is left out. Without a kind, or with no texture memory left, it is a fence for the drawing (`PcBwShape_Fence`). The rows that are drawn from end to end are rails, each a beam as deep as the row's amount; the columns that are drawn from the ground up to a rail are posts or pickets, with a pointed or slanted top where the drawing narrows. A post whose own colours cross the rail stands out before it, any other is set back under it. What is drawn between them is a thin sheet with its edges, or, for a mesh with many holes, two flat ones. A picture of one post becomes a square post and moves up to its rail; two that share an edge round a corner are the sides of one post, each with the depth of a rail, and their outer faces go round the corner. Sides and tops show the picture beside them, so texels stay square. Lengths meet at corners, and rail tops, post ends and shadows go with the length they lie on. A picture that shows no fence gets its two faces and a side along every edge; past 20 squares a fence stays a picture |
| `boulder` | rocks that are one leaning picture | a dome with the rock's picture round it, without the rim at the picture's foot (its amount, in texels) that is shadow or water; `surf` puts the surf of that rim round the foot as a line |
| `close` | a trash can modelled without its back | its own wall once more, turned half about |
| `stand` | benches, lamps, stones and stumps built into the ground's mesh | nothing: it is let down to the ground, with all that is within its bounds. With an amount over 7 it is rubble: let down from as high as that, a little into the floor, and alone |
| `stretch` | palms' trunks, gate posts and pit props | nothing: only the foot comes down |

The field's camera looks down from the south, and most things were modelled for it alone: a house has no north wall, a
tank is half a cylinder. After the builders, `backs.c` gives every building and piece its missing sides by one rule and
without a list. It finds the edges that one face alone uses and closes each level cut through the thing with a wall, hangs
a wall under an edge that lies in the air, and turns a round half (a tank, a pipe) once more about its own line. A wall is
made only where a look from outside would meet the inside of the thing's faces. It has the picture of the side it starts
from, a little darker. Of the ground's own mesh only the thin, flat parts that hang clear of the ground get theirs, and an
underside: Virbank Complex's walkways and the pipes across them. Those show the side across from them, in its own light.

`capture.c` mends three things as it reads the map: an upright face stretched from one black corner of a picture gets
the colour of the rest of it, darkened (`ShadeBlack`), the white light on the floor of a cave's mouth is made thin (`ThinLight`), and a ground model
that reaches over the next block, such as Dragonspiral Tower's, is parted at the block's edge (`PartOverhang`), or
`extend.c` would take that block for missing and lay a turned-over one on it.

The field draws much of the map 1 to 6 map units over the ground; its high camera hides it and a battle's does not. So
`PcBwRebuild_Ground` also lets down, without a row for each: level pictures (shadows, flowers, paths, snow) to a tenth
of their height, in the order they lay; the lower edges of the ground's steps and platforms; and buildings, those that
touch as one. A level picture that has walls of its own stays, and so does all over water.
What stands in a block's mesh up to 5 map units over the ground comes down as well (`LowerPieces`): haystacks, carts,
crates, planters, furniture, rocks. Pieces in one another's place, a cart and its wheels, go together by the least that any hangs,
and their shadow stays, 0.15 over the ground if it was level with their foot. They all stay if one of them is as low as the rest and has no ground close under it, as stairs that go down through the floor. A piece stays where something may hold it up or that cannot be told: over water, on another
piece, on a counter's base, where the player walks on it, beside a wall of the ground, higher than 96 map units, only
light or dust, or a single picture higher than it is wide (drips, windows, scrolls). `stand` lets such a thing down all the same.
Faces whose textures were not loaded yet when the battle began are left out (`capture.c`).

A tree or a length of fence is an object of its own, so what is in a camera's way goes alone.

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
  the objects left out and the memory held; draws a line of it over the battle. Everything within 16 squares of the
  place is listed: its name and model, bounds, triangles, least width (`thin`: 0 is a picture) and height over the
  ground, and whether it was made here or left out. That is where a new row of `repairs.tsv` comes from.
- `POKEBW2_BATTLE_WORLD_DUMP=DIR`: a picture of each battle's map from above (grid kinds and heights, object bounds,
  chunk edges, candidates, the encounter, each Pokémon, the cameras and their views). `debug.c` has the key.
- `POKEBW2_BATTLE_WORLD_SCALE=K` (that scale and no other), `POKEBW2_TEST_SHADOWS=0..3`.
- `POKEBW2_TEST_BALL=RESULT[:ITEM]`: what a ball thrown from the Bag at a wild Pokémon comes to: `0`, `1` or `3` shakes
  and out, `caught`, `critical`, `critical-out`. The game works the capture out itself from the numbers it is dealt.
  ITEM (4, a Poké Ball) is put into the Bag. The log gives the tick of every sound.
- `POKEBW2_TEST_BATTLE_AUDIT=1` with `POKEBW2_TEST_WARP` (`audit.c`): goes through the whole of each zone arrived at,
  sixteen squares at a time with the chunks the field would have loaded there, and places a battle from a third of the
  encounter squares: single, wild and against a trainer, and wild double. `2` tries every rule, `3` every encounter
  square in all four facings. A line for each kind of ground and battle says how many fall back, why, the first four
  squares that do, how many stand at each scale and what placing costs. A zone without encounter squares is gone through by its
  open ones. `4` looks for what a battle would show from behind, black, or in the air: rays from the held views, and the
  models with the most of it by name.
- A battle that took another place than the search's own first logs why and how many places were judged.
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

- `pc-battle-world` (CTest): open ground, a wall, a trainer's limit, nowhere to stand, passages too short for each scale in turn, levels,
  a hand-fixed place,
  whole-object visibility, objects in a chunk's mesh, fences by their pictures, each kind of fence as a model (closed, within its bounds, level, on a slope, with corners, a post alone, without texture memory), what is let down to the ground and what stays; a trainer's battle that has to turn about, a place eight squares
  off, a ledge behind the trainer with ground under it and without, a bank before the send-out's view, the log's reason; every rule, wild and against a trainer, on open ground; a
  wall, water or another level under a Pokémon that is not its side's first; a camera under the ground at the
  opening's start; a room with nothing drawn round it; ground between the command camera and a Pokémon.
- The audit over 49 zones (routes, woods, caves, sewers, towers, rooms), a battle from a third of each zone's encounter
  squares, before the search was widened and after. On the game's background: wild single battles on land 97 of 2,355
  and then none, against a trainer 276 and 1, wild double 176 and 21; on water, single, wild 88 of 2,367 and 23, against
  a trainer 245 and 57; in rooms and caves, single, wild 65 of 2,663 and none, against a trainer 521 and 32 (31 of them
  the one small room of zone 496), wild double 301 and 16. From every square of Routes 19 and 20 and Floccesy Ranch, in
  all four facings: no single battle on land in 2,652 places, wild or against a trainer. Placing takes 90 ms in the mean,
  0.3 to 0.7 s at the slowest squares, on the worker.
- Seen before that: a Pokémon Center from its door and Virbank and Aspertia Gyms (the game's background), the middle
  of a Pokémon Center (the room, whole), Routes 19 and 20, a trainer's triple battle on Route 19.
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

## Tall grass and the sky

`plants.c` does the same for lavender and dry bushes (`54lav`, `out57_kusa02`): after the place is found, each repeat of a row's
picture, and each group of pictures that cross, becomes a plant with stalks, leaves, flowers or twigs of its own, in the picture's
colours. Past 22 squares, and where a row was left out for a camera, nothing changes.

What the field draws flat on the ground, as a picture from above, is given its shape there too (`kinds`): each blossom of a flower's
picture is a cup of its own pixels on a stalk with leaves, each clump of grass is blades out of one root, and each stone or
patch of snow is a low dome under its own pixels. What counts as one thing is read from which texels hang together (`ReadParts`).
A new picture needs a row in one of the two tables.

`deadwood.c` makes the dead trees of the Giant Chasm anew, whose boughs and roots are flat pictures. A trunk's middle line and
thickness are read from its own triangles (`ReadTrunk`); along it goes one round trunk, with forking boughs toward where the
field painted them and, where the roots' picture was, a torn-out root end. A trunk that cannot be read stays as it was. Past 8
squares a tree has fewer parts, for they are many: about 50000 triangles in the fullest place seen.

`stairs.c` gives stairs their steps, also after the place is found and before anything grows. The field draws a flight as one slope with
steps painted on it. `../stair_pictures.c`, which the field's steps use too, says which textures are steps and how many the whole
picture has room for; the slope's height over that is how many steps are made. A flight may wind or turn a corner. What is under 3
units wide, or has its picture askew, is a rail and stays. The steps are all inside the slope's own length, the lighter half of a painted step on the tread and the
darker on the riser. The flight's open sides are closed down to its foot. The steps stand on
the slope, or are cut into it where a curb beside it is lower than they would come to (`HasLowCurb`). Curbs that rise as wedges at a flight's head get a level top, 1.3 units over the
landing, and an upright end, and their feet reach the ground. What stairs lie over is kept (`covers`), and no grass, flower or stone
stands there. A battle's place is still looked for on the slope.

`grass.c` stands the tall grass up once the place is found: over every encounter square within reach, a tuft on a low
closed mound of roots. Within ten squares of the battle it has 15 broad leaves, each folded along its rib and bent;
farther off, eight that are not folded. How big a tuft is, how it is turned, how its leaves lean and how light they are
come from a hash of its square, so a square always has the same one. The leaves' pictures are the port's own drawings
(`drawings`, eight pixels by sixteen): two flat shades with a dark edge and clear pixels round them, so that the outline
steps in pixels as the map's and the Pokémon's do. A leaf is lit evenly, so no shade fades across it. At each battle they are painted in the sheet's
own format with the colours its picture uses, ranked from dark to light, into a free part of the battle's copy of the
texture memory; so they are the normal grass's green, the dark grass's teal or winter's snow with nothing said about any
of them. No leaf passes the bed's edge. The field's sheet goes where a tuft stands, but for its shadow, which is laid
on the ground. A tuft whose top would come within 3 battle units of a camera's eye is a lower one, by no more than that takes. A sheet whose format
is not one of the plain palette ones, or a map that leaves no room for the pictures, keeps its flat sheet. The place is
found without any of it.

The tufts take the sheet's vertex colour, which is the field's light of the hour: at 22:00 it is (0.50, 0.55, 1.00)
against (0.99, 0.99, 1.00) at noon. Grass still reads as green at night because its palette has next to no blue to keep;
the field's own tall grass does the same (Route 19, average (45, 74, 47) at 22:00 against (91, 135, 47) at noon).

Out of doors `PcBattleWorld_Compose` gives the frame a sky of the hour and the
weather and the height of the horizon, which takes the colour of the field's fog where it has one; it is kept in the
upper third of the picture where the camera would lose it. Rooms and caves keep the field's clear colour.

While a ball is thrown `clearing.c` makes room for it: the whole tufts and plants round the spot where it lies, and in a
wedge that narrows from there to each of the throw's cameras, are left out of a second list of draws. The vertices stay,
so nothing is uploaded again. A tuft's shadow is parted from the bed's by square (`Part` in `grass.c`), and goes and
comes back with its leaves. It then says whether every camera sees over the spot past all that is left.

## Clouds and the sea

The sky pass of `shaders/gx_sky.frag` draws clouds in fair weather: two rows of heaps of round puffs with flat feet, in
pixels of the console's size, from a hash of where they are; white by day, pink-tinted in the evening, dim at night.
They keep their bearing on the map, so they pass by as the battle's camera turns.

`extend.c` carries the land past the loaded map, out of doors: every place round the captured blocks that has none is
filled with the block beside it turned over about the line its ground ends on, with banks where two heights meet, as
`scenery/edges.c` does for the field and with the same zones left alone. One ring, the blocks' ground and the pieces of
their meshes, no buildings. The blocks are copied before `repair.c` (`PcBwExtend_Keep`), so the copies are the field's
own flat trees and fences, and are laid after the place is found (`PcBwExtend_Land`): no place is chosen by them, and
the walk grid knows nothing of them. What the sea covers is left to it, and within 12 squares of the player only low
ground is laid, since a camera at the map's edge may stand there. A block whose ground stops well short of its own side
leaves that strip open, as in the field. The painted far-country pictures that `edges.c` skips are not told apart here.

`sea.c` carries the sea past the loaded map. The game draws its sea as one level picture twice, a clear surface over a
solid bed; that is how it is known, so rivers and ponds, which are drawn once, end with the map. Where the map ends in
it, both layers go on in the map's own material and phase to 2600 map units, thinning with distance, and the sky's
horizon is set where the sea ends for as much of the view as looks out to sea. It is laid before a place is looked
for, so that a view out to sea is not taken for one of nothing. A side of a chunk counts as sea when a quarter of it is; where more than half of
the map's outer sides are, all that lies past the map is sea.

In a battle on the water the walk grid's height is the one people surf at, 3 map units over the sea's surface and 8
over a river's, so Pokémon hung over the water with their shadows apart from them. `PcBwSea_Level` gives the grid the
drawn surface's height before the search.

## Not done

- Backs that `backs.c` leaves: rooms and pits that are wound inward on purpose, small gaps at some houses' and gates'
  corners, and stairs inside houses. A cliff whose upper step has no ledge drawn behind it shows specks of sky along its
  foot (Route 14).
- What has no row in `repairs.tsv` keeps the field's shape: palms' crowns bent sheets of leaves. Railings that go down
  stairs are sheared pictures, which `ReadCard` does not take, and stay flat. On land one ring of turned-over blocks lies past the loaded chunks (`extend.c`), with haze and sky beyond; the chunks
  the map really has there, which the field has not loaded, are not read.
- The foe's side is levelled by leaning the map, not by moving the game's slot tables.
- Field actors are not in the map.
- A capture of the screen (`CaptureScreen`, `gx_capture.c`) would leave the map out. This is as intended while nothing
  asks for one: no battle code of the game sets `DISPCAPCNT`, and in whole battles the only capture seen is the
  encounter effect's, of the field, before the map stands.

Seen since: a move that fades the background (Dark Pulse) does the same to the map; a battle begun by a surfing player
stands on the water (`POKEBW2_TEST_MOVE`, `POKEBW2_TEST_SURF`).
