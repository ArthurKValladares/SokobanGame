# Tools for making levels

For an agent, or anyone at a terminal, who makes levels without the Maker's
window. [level-design.md](level-design.md) says what makes a level good and
[level-decorating.md](level-decorating.md) how to dress it. This
says how to draw one, check it, play it, look at it and hand it over.
[sinking-star-checks.md](sinking-star-checks.md) does the same for the saved puzzles of *Sinking Star*.

Two programs do it. Both come out of an ordinary build:

```powershell
cmake --build --preset dev --target sokoban_level_tool sokoban
```

- `out/dev/tools/Debug/sokoban_level_tool.exe` needs no window and answers at
  once. Run it without words for a list of its commands.
- `out/dev/Debug/sokoban.exe` takes pictures, in about ten seconds.

Neither touches the player's saves. Only `save` changes the Maker's levels.

## The way from an idea to the Maker

```powershell
$tool = "out/dev/tools/Debug/sokoban_level_tool.exe"
& $tool usage thief portal                       # does any level have both?
& $tool make corner.txt corner.scr               # drawing to board, with a check
& $tool solve corner.scr                         # the solution, and how hard it is
& $tool needs corner.scr                         # what it could do without
& $tool play corner.scr "RRU LL"                 # the board after every key
out/dev/Debug/sokoban.exe --board corner.scr --play "RRU*LL*" --pictures shots
& $tool save "New 16 - Around the Bend" corner.scr
& $tool record "New 16 - Around the Bend" "RRU LL"  # for the Play Solution button
```

`record` reads the lengths of the animations from the `assets` folder beside the campaign. Run it from the project folder or give it
`--campaign`. Without them the recording of a level with enemies has the wrong timing and does not solve it in the game.

Everywhere a board is asked for, a drawing does as well. A file that ends in
`.scr` is a board, and any other is a drawing.

## Drawings

```text
hero cleric
key p  plate cyan
key D  gate cyan
key c  crystal on plate cyan
fence 3,2 east
board
#######
#C.c.D#
#..p.E#
#######
```

First come lines that say what the drawing means, then `board` and one
character for each cell. A line that starts with `//` is a comment. A character
that means nothing yet is a mistake, and the tool names its line.

These need no explanation:

| | | | |
| --- | --- | --- | --- |
| `.` floor | `#` wall | `C` the hero | `>` `<` `^` `v` conveyors |
| `_` or a space: nothing | `%` a block of ground | `E` goal | `R` rock |
| `=` water | `P` plate | `G` gate | `N` enemy |
| `~` crumbling floor | `:` grate floor | `I` ice | `L` ladder |

The lines before the board:

- `hero NAME` says who `C` is. Without it, `C` is the paladin.
- `key X  THING` gives a character a meaning, and can change a usual one. A
  thing is a tile by the name that the Maker shows, in any case:
  `key m  mirror north-west`. After the name can come
  - a color: `yellow`, `cyan`, `purple`, `green`, `red`, `blue`, `orange`,
    `pink`, `white`, or one like `#20c0ff`. **Everything of one color is linked:**
    plates, levers and buttons drive the gates, pistons and other devices of
    their color, two portals of a color are a pair, and movable things of a
    color move together. **Heroes of one kind and one color move as one** from the
    start, with one key: `key a  paladin blue`, and then `a` twice on the board.
    Plates and gates are yellow unless they say otherwise,
    and portals are purple. A gate of the color `red` also opens in red light;
  - `open` for a gate that starts open, `lifting` for one that raises what is in it
    when it closes, `enabled` for a lock plate;
  - the layers an elevator stops at: `elevator 1 3`;
  - which way a minecart starts or a hero looks: `minecart east`;
  - `vertical` for a wardrobe that leads from top to bottom. The others lead from
    side to side.
- `key X  THING on THING` stacks them, such as `rock on plate` or
  `minecart on rail stop east-west`. The last can also be what is below:
  `rock on water`, `gate on crumbling floor`, `plate on nothing`. Otherwise
  that is ground. `gate cyan on end` is a goal behind its own gate.
- `key X  THING under grate` lays a grate over it in the same cell, such as
  `rock on plate under grate`. A grate over an empty cell is `:`.
- `fence COLUMN,ROW SIDE` puts a fence on one side of a cell. Columns and rows
  start at 0.
- A line that starts with `@` goes into the board file as it is. That is the way
  to set a camera, a light, a weather or a ground. Without a `@groundsplat` the
  ground is plain grass. [README.md](../README.md) lists the
  records.

More layers go on after the board, each under a line `above`. There, `.` is
nothing, and `%` is ground to stand on. A board whose lowest layer is more than
plain floor, water and gaps starts with a line `floor` and that layer, drawn in
the same way, and only then `board`. `water 1` fills every empty cell of layer 1
with water. Few levels need either.

Without any `_`, `=` is the sea: it also goes on around the board.

`show BOARD` prints any board as a drawing, which is the quickest way to read
one. A drawing keeps all that a level is played with. It leaves out what only
looks: kinds of rock and wall, decorations, light, weather and islands. So never
send a finished level through one.

## Commands

| Command | |
| --- | --- |
| `make DRAWING BOARD.scr` | Writes the board, then checks it. |
| `show BOARD` | Prints a drawing of it. |
| `check BOARD...` | What the Maker's Problems would say: no hero, no goal, unpaired portals, plates and gates without each other. Also each piece of which a quarter or less can be seen at the start, and each decoration that looks like a wall where a hero can walk, also down from a ledge or over a channel. `--all` lists how much shows of every piece. |
| `islands BOARD...` | Arranges the islands in the sky under a board again, as the Maker does when it saves one. Needs the game's `assets` folder next to the campaign. |
| `play BOARD MOVES` | Plays with the game's own rules and timing, and prints the board after each key. `--last` prints only the end. MOVES can also be a `.solution` file, which shows whether a changed board can still be solved in the recorded way. `--crossings` prints only the lines between cells that heroes, enemies and pushed things cross. |
| `usage [TILE...]` | How many of the shipped and the Maker's levels have a tile, and which others it was never used with. |
| `list` | The levels in the Maker. |
| `export NAME FILE` | Copies one out, as a board or as a drawing. |
| `save NAME BOARD` | Adds a level to the Maker. |
| `demo LIST FOLDER` | Writes the campaign of a [demo](demo.md) with the levels of a list. `tools/build_demo.ps1` does it for you. |
| `route CAMPAIGN FOLDER` | Collects the recorded solutions of a campaign's levels for [a check in the game](#checking-many-solutions). Exit code 1 if a level has none that works. |
| `record NAME MOVES` | Keeps moves that solve a level of the Maker as its solution. A `.solution` file keeps its timing if it solves the level as it is. |

`make` and `check` end with exit code 1 when something is wrong, and every
command does when a file is. 2 means the words make no sense.

`save` never writes over a level. A name that is taken is refused. To change a
level you saved before, keep its old board and say
`save NAME NEW.scr --replaces OLD.scr`: that works only while the level in the
Maker is still exactly the old one, so an edit by its owner is safe. An open
Maker does not notice a new level until its list is opened again.

**Play Solution** in the Maker plays what is recorded for a level, with a timeline
to step through it or go to any move. Whoever solves
it in **Test Play** records that, and `record` does it for a level nobody has
solved by hand yet. Moves that do not solve it are refused, and a shorter
recording that is already there is kept. It needs the game's `assets` folder next to
the campaign, so run it from the repository. `--solutions DIR` writes somewhere else.

The Maker's levels are found where the game keeps them. `--drafts DIR` names
another folder, for trying things out.

## Moves

`play` and `--play` take the same keys, one after another. Spaces and case do
not matter.

| Key | |
| --- | --- |
| `U` `D` `L` `R` | walk |
| `A` | activate a mirror, a lever or a button |
| `G` | pick up or place a gem |
| `C` | the next hero |
| `Z` `S` | undo, start over |
| `.` | wait half a second |
| `*` | take a picture (only with `--pictures`) |
| `!` | film the next key: 24 pictures, a thirtieth of a second apart (only with `--pictures`) |

Each key waits until the board has come to rest from the one before. A robot
never rests, so there a key waits for ten seconds of game time at most.

What `play` prints is a drawing with the changes in it. `'` is an open gate, `o`
is a floor made by something that sank, and `x` is a dead hero. Where there are
beams, a second picture shows where each color goes: `g` green, `o` orange, `p`
pink, `b` blue, `y` yellow, `r` red, and `+` for more than one.

## Pictures

```powershell
out/dev/Debug/sokoban.exe --board BOARD --pictures DIR [--play MOVES]
```

Saves `picture-01.png` and so on, through the camera that the player has. Without
a `*` or `!` in the moves there is one at the start and one at the end, and without moves
only one. No window opens. The game waits until everything is loaded, and then
moves in fixed steps, so the same moves give the same pictures. A solved board
stays on screen. The log is `DIR/run/log.txt`.

Look at a picture of the start of every level. The check for hidden pieces works
with boxes in place of the models, and it cannot tell whether a board is easy to
read.

The game draws only the frames near a picture, and plays the others without drawing
them. So long solutions cost little, and a picture less is time saved.

## Checking many solutions

To see whether solutions still work, use the quickest check that answers the question:

| Question | Check |
| --- | --- |
| Does this recording or list of moves solve this board? | `play BOARD MOVES --last`. No game, no window. |
| Do the campaign's recordings still work? | `ctest --preset dev -R solution_replay` |
| Does every level of a demo work in the packaged game? | `python tools/check_demo.py` ([demo.md](demo.md#checking-it)) |
| Do levels work in the real game, with their models and textures? | `--check-solutions`, below |

```powershell
& $tool route CAMPAIGN FOLDER     # collects the recorded solutions, and names the levels without one
out/dev-fast/RelWithDebInfo/sokoban.exe --solution-route FOLDER/route.json --solutions-directory FOLDER --check-solutions
```

The game has to have that campaign: `campaign` for an ordinary build, and
`assets/campaign` of the package for a demo.

`--check-solutions` plays every recorded step with its own timing, and compares the
state of the board after each. It draws one step in ten and the last one, in a small window without
VSync, and waits at the end of each level until all that it shows has loaded. The log has a
line for each level, and the exit code is 0 only if all of them work.

- **Start one game, never several at once.** The graphics card sets the pace, and they
  only share it: one game drew 52 frames a second, and three together 14 each, which is less in all.
- **Use an optimized build**, `dev-fast` or a package.
- Without `--check-solutions`, a route draws every step at full size. That is for
  [measuring performance](performance-sessions.md), and takes more than ten times as long.

## How hard a board is

The solver goes by the game's own rules and looks at all positions there are, if
they are not too many. Use the fast build for it, which is more than ten times faster:

```powershell
cmake --build --preset dev-fast --target sokoban_level_tool
out/dev-fast/tools/RelWithDebInfo/sokoban_level_tool.exe solve corner.scr
```

| Command | |
| --- | --- |
| `solve BOARD` | A shortest solution, for `play`, and what each part of it does to the board. Then the measures below, and the different ways for the board to be in the end. It is played in the game before it is printed. Exit code 1 if there is none. |
| `rate BOARD...` | The measures of many boards, one line for each, and how many ways there are for the board to be in the end. For choosing between boards that a script made. |
| `rank [NAME...]` | The levels in the Maker, or only those named, from the hardest to the easiest. |
| `needs BOARD` | Solves the board again without each piece and each wall, with a wall in place of each piece, without all of a kind, on plain ground instead of water or crumbling floor, and with paladins for its heroes. |

- **Difficulty** is how hard the board is for a person, where 100 is as hard as levels
  should be. [level-design.md](level-design.md#how-hard-is-it) explains it and says
  how far to trust it. `solve` prints what it is made of, and the solution with the
  fewest actions, one to a line. That one can take more moves than the shortest.
- **Actions**, with `rate` and `rank`, is how many things the player has to do in it.
- **Moves** is the length of a shortest solution. Changing heroes is free.
- **Changes** is the fewest times the board itself has to change. Walking does
  not count, and neither does what springs back when the hero leaves a plate.
- **Luck** is how unlikely it is to get there by changing the board at random:
  10 means once in 2^10 tries. A try ends in a dead end, or after six times the
  changes that are needed.
- **Dead ends** is the share of the boards that can be reached and not solved
  any more. A thing that is lost is lost, wherever it fell. Positions with a dead
  hero are left out, as such a level cannot be finished without undoing.

**Look for ways around the idea** in the last part of `solve`. It lists each way
for the board to be when the level is solved, with what had to be moved for it and
the shortest solution that ends like that. What else was moved on the way does
not count, nor where something is that only had to be out of the way. A level
about one idea should have one. Puzzle 17 with a gate had five:

```
  5 ways for the board to be in the end:
  37 moves  crystal sunk at 16,10,2, crystal sunk at 18,10,2
              URRRRRRRRDLLLULAUUURRULULDDADDLDRRRRU
  ...
  53 moves  crystal at 17,10,2, crystal at 8,10,2, crystal at 8,9,2
              URUUUUULLURURDDDDRDDARDDURRRRDRDLLLUUUUUUURRURULLLLAR
```

Only the last has the crystals on the plates that open the gate. The others sink
them beside the goal. With those cells blocked, only the last was left, which
proves that there is no way around the gate: all 28 million positions were looked
at.

How to read `needs`: "no difference" says that the level can do without the
piece. "with a wall for piston 3,0: 40 moves" says that the piston is only in the
way. "without what its heroes can do" should say "cannot be solved" in a level
about what a hero can do.

The solver first looks at positions in the order of how many moves they take, up
to 1,000,000, or 100,000 with `rate`, `rank` and `needs`, which work on many boards at
once. A solution found like this is a shortest one, even if there are more
positions. The measures and a proof that there is no solution need all of them.
`--limit COUNT` looks at more. Ten million take about half a minute, and half a
gigabyte or more: the more heroes and things to move, the more.

If the limit is reached without a solution, it looks at as many positions again in
another order. First come those where something is where it was not before, and of
them those with the least left to do. Then it looks for shorter solutions around
the one it found. That solves boards that have far too many positions, but it says
"maybe not the fewest" then, or `~32` with `rate`. The difficulty is then measured on
what is near the solution, and has a `~` too. `rank` begins at the recorded solution of
such a level if there is one. A higher `--limit` makes the number better. All campaign levels without robots are solved with
the default limit, except puzzle 21.

A board where magic mirrors can copy a hero again and again has no end of positions, so
its measures always have a `~`. `rank` for every level takes more than ten minutes with
the `dev` build. Name the levels that you want to know about.

It cannot do two things. A board with a robot is refused, as it never rests. And
each move waits for the one before to end, so a solution that needs a step at the
right moment, onto a moving lily pad or for a mirror that takes a stone in mid-skip, is not found. Then it says "no solution
found" and not "cannot be solved".

## In the code

`BoardSketch` reads and writes drawings, through the Maker's own editor, so a
board is wired as one painted there. `MoveScript` times the keys,
`PieceVisibility` works out what the camera sees, and `LevelTool` holds the
commands. `BoardSolver` is the solver. The last two are in the library
`sokoban_level_tools`, which the game does not link. `ApplicationBoardPictures.cpp` is the run that takes pictures. The
suite `level_tool` tests them. It also redraws every campaign level and plays its
recorded solution on the result, so a new tile that a drawing loses fails there.

The solver has three parts. `BoardMover` makes the moves, `BoardPositions` keeps
millions of positions in little memory, and `BoardSolver` searches and measures.
`BoardDifficulty` makes a number of the actions that it finds.
`BoardMover` has two shortcuts that a new rule can make wrong:

- It takes two positions for one when they differ only in what cannot matter, such
  as which of two rocks is where (`BoardMover::played`). The force push made it
  matter where a hero looks, for example (`headingsMatterOn`).
- It does not ask the rules about a step over plain ground with nothing near, or
  about the activate key when nothing is in line with a mirror (`plainStep` and
  `mayActivate`). It still asks them now and then, and stops with an error if they
  do not agree.

The suite `board_solver` checks both for every campaign level and some drawings,
and compares each move with the game. Give it a drawing with the new mechanic when
the campaign has none.
