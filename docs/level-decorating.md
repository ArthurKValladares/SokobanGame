# How to decorate a level

For anyone, agent or person, who dresses a puzzle: its ground, rock, walls,
plants, fences, light, sky and weather. [level-design.md](level-design.md) says
what makes the puzzle itself good. A level is dressed after it is finished, and
nothing here may change how it plays.

Started 2026-12-27, after the owner found walls in the middle of a level. Add to
it when the owner judges how a level looks, and keep apart what they said from
what we concluded.

## The owner's rules

1. **Wall decorations stand beside a static block or at an edge of the level.**
   "wall decorations should [not] be placed in the middle of the level, they
   should only be placed right next to another static block or at the edges of
   levels." (2026-12-27) And about walls along the top of a ledge: they "are still
   in a position the player could walk" through. (2026-12-28)
2. **Organic, not geometric.** Ground textures and patches should look painted
   and grown. Only a mosaic may look laid out.
3. **Water does not draw attention to itself**, and it darkens with depth like the
   sea. A clarity of 0.44 to 0.64 was too eye-catching. The levels have 0.29 to
   0.42 since then, with a tint that is a little grey.
4. **Weather is part of the world and quiet.** Snow falling adds no snow to the
   ground: textures and decorations do that. Gusts are the quietest of all. In the
   Maker the owner turned three of the shipped weathers down further: the
   sandstorm from 0.45 to 0.05, the fog and the blizzard from 0.5 to 0.15.
5. **Variety.** Different rock and different tints of it, not one look for all.
6. **Free-standing scenery is placed by the owner.** The 168 `Scenery…` models for
   around the boards are not for a script or an agent to hand out.
7. **No distractions**, as in the puzzle itself.

![Left: loose walls in the field and along the ledges. Right: without them.](images/loose-walls.jpg)

### Wall decorations, exactly

A decoration that looks like a wall says "you cannot walk here". **If a hero can
ever get across a line, nothing that looks like a wall stands on it.** This holds
for everything that looks as if it would stop somebody:

- the low walls: Dry-stone Wall and Box Hedge;
- the fences: Fence, Log Rail, Rope, Wattle, Iron Railing and Snow Fence;
- the banks: Slate Scree, Snow Drift and Sand Drift. A row of rubble looks just
  like a low wall from the camera's height.

A hero gets across a line when there is

- **floor on both sides**;
- **a ledge with floor below it.** A hero walks off a ledge of any height and lands
  unhurt. So nothing goes on top of such a ledge along its edge, and nothing at
  its foot, where the hero comes down;
- **a channel**: water with more of the level across from it. A rock or ice that
  sinks in it can be walked on;
- a gap that this level has a way over, such as orange or pink light, or a hero
  who is carried. The recorded solution shows it.

What is left is the side of a wall whose top nobody walks on, and the edge of the
level: water or nothing at all, with no more of the level beyond it.

```text
. .|. . .     ledge|. . .     . .|~ . .     . #|. . .     . . . . .|
  floor         drop           channel         wall         the edge
  wrong         wrong           wrong          right          right
```

A rock, a plate, a gate or a turret beside it does not count as a block. Rocks
move, and the others are part of the puzzle and not of the scenery.

`sokoban_level_tool check` names each piece that is wrong in one of the first
three ways, and the test `level_tool` fails if a level of the campaign has any.
For the fourth, `play BOARD RECORDING --crossings` lists every line that something
crosses in the solution. `tools/dress_level.py` reads that list.

The fences of the Tiles palette (`@fence`) are something else. They do stop
people, and they stand where the puzzle needs them.

## What we concluded

Best guesses, from dressing the campaign and New 1 to 39. The owner has not
judged them one by one.

### The puzzle is read first

- **Pieces stand out from the ground.** Enemies are dark brown: basalt and mud
  hide them, and clay, sand, grass and snow show them. Rocks are orange-red, so
  keep red sandstone to small patches. Crumbling floor is red too: put it on
  snow or grass. Beams are at their best at dusk, at night or over water.
- **Nothing in front.** No fence and no wall on the side towards the camera. Low
  plants are fine there.
- **Bars stay bare.** Nothing grows on a grate, and what lies on it hides what comes
  through. The face of a high part stands behind the bars, so give it a rock that is
  darker or lighter than they are.
- **Bare floor is good.** The middle is where people walk. Decorate the rim, and
  leave the cells round a piece empty.
- **Steps can be seen.** The face of a ledge that drops away from the camera is
  hidden, so two heights look like one floor. Low plants along its upper edge show
  it, as in Level 5 Screen 1 (the owner agreed to that, 2026-12-28). Take a kind
  that stands out from the ground: green grass on frosty moss could not be seen,
  and dry tufts could.

### A fence tells the truth

It says "the level ends here". So it stands only where

- there is nothing further on in that direction, not even another island;
- no hero, rock or enemy crosses in the solution, also not by falling or leaping;
- no beam goes out and no piston or portal stands. A portal's ring stands on an
  edge itself and cannot be read in front of rails;
- the floor stays. On crumbling floor the fence would be left in the air. That
  holds for every decoration.

One section alone fences nothing in. Use at least two in a row.

### Plants grow in groups

- Along walls and edges, a few cells together and then some bare ones. The same
  density everywhere looks sown.
- Neighbours are mostly of one kind, two kinds in a level, three at most.
- On open floor only now and then, small (half to four fifths of the size) and
  turned any way. A row along the line between two tiles looks like a border. So
  never use the plain edge pieces there.
- At the foot of a wall: what gathers there, such as leaves, moss, drifts or
  rubble. At an edge: what grows there, such as grass, reeds or ferns. Along
  ledges and channels only plants, as drifts and rubble count as walls.

### Ground

- One texture is most of the floor. The others take 5 to 30 percent together or
  each, in soft patches. Dark ones on light ground look like shadows above 15 to
  20 percent, and red sandstone looks like stains above 15.
- Let what grows or gathers lie along the rim, and bare earth where people walk.
- A level of the Maker keeps its patches in the board itself (`maskPng`), so it
  needs no new file in `assets/`.

### One place, all the way

Ground, rock, walls, fence, plants, islands and light belong to one biome. The
table is in `tools/dress_level.py` (`--themes` prints it). Levels that follow each
other are of different ones. Two levels of one biome differ in something large,
such as the walls or the time of day.

- Marble has hedges for walls. Orange sandstone beside it is louder than any
  piece.
- White walls on snow run into the floor. Ice shows where the wall begins.
- Weather is for about one level in three, at 0.1 to 0.2.

## How to do it

```powershell
$tool = "out/dev/tools/Debug/sokoban_level_tool.exe"
& $tool export "New 9 - Three Ways In" plain.scr
& $tool play plain.scr RECORDING --crossings > crossings.txt
python tools/dress_level.py plain.scr dressed.scr --theme jungle --seed 9 --crossings crossings.txt
& $tool islands dressed.scr                  # the islands in the sky under it
& $tool check dressed.scr                    # loose walls, and what is hard to see
& $tool play dressed.scr RECORDING --last    # it still plays the same
out/dev/Debug/sokoban.exe --board dressed.scr --pictures shots
& $tool save "New 9 - Three Ways In" dressed.scr --replaces plain.scr
```

`tools/dress_level.py` follows this page: the ground and its patches, the rock,
the walls, the fences, the plants, the light and the islands. Another `--seed`
moves the patches and the plants. `--fences`, `--weather` and `--set` change one thing. It needs
Python with NumPy and Pillow. Start from it and change by hand what a picture
shows.

It gives walls another look, never another place. Kinds of wall all play the
same, but they do change the board's digest. **Play Solution** still finds the
recording by the level's name. For a level of the campaign, put the new digest
into its `.solution` file: `solution_replay` prints it.

### Before the owner sees it

- [ ] `check` reports nothing, and the recorded solution still wins.
- [ ] A picture of the start: is every piece seen at once, with half-closed eyes?
- [ ] No wall, fence or bank on a line that a hero can get across, also down from a
      ledge. Look at every step in height in the picture.
- [ ] Nothing on crumbling floor, in front of a piece or in a portal.
- [ ] It looks different from the levels before and after it.

## Which level has which look

| Biome | New levels |
| --- | --- |
| Meadow, farm, garden | 1, 29, 41, 45, 58, 66 · 5, 31, 70 · 8, 20, 79, 80 |
| Forest, forest at night, autumn | 24, 51, 55 · 16, 34, 71 · 18, 36, 61, 69, 84 |
| Bog, jungle, temple | 26, 39 · 9, 21, 44, 73, 83 · 4, 27, 49, 60, 67 |
| Marble, highland, steppe | 12, 32, 47, 56 · 3, 22, 40, 52, 64 · 10, 30, 53, 77 |
| Canyon, desert, desert at dusk, volcano | 2, 59, 68 · 14, 38, 75, 81 · 17, 50, 54 · 25, 76 |
| Beach, coast in the mist | 6, 33, 42, 57 · 15, 46, 63, 65, 78 |
| Snow, polar night, alpine, frost | 11, 19, 62 · 23, 37, 72, 82 · 13, 35, 48, 74 · 7, 28, 43 |

Fireflies are in 16 and 34, the polar lights in 23 and 37, light ash in 25, snowfall in
11, 48, 72 and 74, leaves in 18, 36, 61 and 69, petals in 20 and 45, rain in 46 and 73, gusts in 10 and sun
breaks in 2. New 45 is a meadow in evening light. New 53, 54, 56, 57, 60, 62
to 84 have a steeper camera, so that their front walls do not hide what lies behind them.

## What went wrong before

- The campaign was dressed by a script that put a few pieces on open floor, to
  make it less empty. In Level 5 Screen 1 those were low stone walls, and in
  Level 4 Screen 0 rows of rubble.
- The first check for this counted a step down as an edge of the level. So the
  walls along the ledges of Level 5 Screen 1 stayed until the owner saw them. The
  same check passed rubble and drifts along the channels of Level 2 Screen 0, Level
  2 Screen 2 and Level 4 Screen 4. The solution of the first one walks through them.
- Recordings were searched for crossings, and none were found, because most of them
  keep only the last state. A check that finds nothing has to be tried on a case
  where it must find something.
