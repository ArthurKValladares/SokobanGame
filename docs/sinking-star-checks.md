# Studying Sinking Star puzzles, and checking our rules with them

For anyone, agent or person, who studies more puzzles of *Order of the Sinking Star*, wants to open one
in our game, or wants to know whether a rule of ours still does what that game does. The owner
has saved puzzles of it with one solution each. We turn each puzzle into a board of ours,
play the saved solution with our rules, and compare the board after every move.

- [sinking-star-puzzles.md](sinking-star-puzzles.md) says what each puzzle is about.
- [level-design.md](level-design.md#what-makes-a-puzzle-good) says what we learned from them, and has
  the rules that matter for a level.
- [level-tools.md](level-tools.md) has the tools for boards of our own.

**The boards are someone else's work.** Study them and check rules with them. Do not
commit them, do not ship them, and do not leave them in the owner's Maker. What
`build` writes goes to `out/`, which git ignores.

## When there are more puzzles

Put the files next to the others, in `../puzzle-solutions/Areas`. Then:

1. **`list --new`** names what is left to study, and says why:

   | It says | What to do |
   | --- | --- |
   | `NEW` | Study it. |
   | `NEW: the room of ... with other heroes` | Read the entry of that one first. The heroes are the news. |
   | `the same board as ..., nothing to study` | It was studied under another name. Leave it out. |
   | `CHANGED: its board is not the one that was studied` | Compare it with its entry, and correct that. |
   | `CHANGED: the board that was studied, with another solution` | See whether the entry still holds. |
   | `new, but it has no solution yet` | Wait for the solution. |

2. **`play` and `compare`** with their names. "Cannot be played" and "not compared" say what
   the script or our game does not have. Add new kinds to `our_name` in the script, or
   ask the owner about a mechanic that we lack.
3. **`read`** prints the first line of an entry, the board from above and what every move of the solution
   does, all in some twenty lines. That is enough for most of them. `show` and `build` are for the rest.
4. **Write the entry** in [sinking-star-puzzles.md](sinking-star-puzzles.md) in the form of the others, with
   tags from "Find a puzzle by its idea" in place of `TAGS`. For the difficulty, `build` it and
   `sokoban_level_tool rate` the board.
5. **`studied`** with their names, then **`index`**. `studied` refuses a puzzle that has no entry. A new
   area first needs its own `##` heading there, with a line "24 puzzles, called Water 1 to Water 24 in
   other places." like the others.
6. Bring what is new about design to [level-design.md](level-design.md), and the numbers under
   [After a change to a rule](#after-a-change-to-a-rule) up to date.

**How it knows.** [tools/sinking_star/studied.json](../tools/sinking_star/studied.json) has a fingerprint of
the board, of the room without its heroes, and of the solution, for every puzzle in the
catalog. They are the same wherever the corner of a board is, in whatever order the file
lists its things. The file is in git and the catalog is not, so a fresh copy of the
repository knows it too. The test `sinking_star_study` checks all of this, and that no puzzle of the
catalog is missing there.

## What you need

- The puzzles: `../puzzle-solutions/Areas`, next to this repository. `--puzzles DIR`
  names another folder.
- Python 3.9 or newer, nothing to install.
- The check program, for everything but `list`, `read`, `studied` and `index`:

```powershell
cmake --build --preset dev-fast --target sokoban_sinking_star_check
```

If `out/dev-fast` is not there yet, run `cmake --preset dev-fast` first. `dev` works
too and takes longer to run. The script takes the program in `out/` that was
built last, so **build again after every change to a rule**.

## The commands

```powershell
$star = "tools/sinking_star/sinking_star.py"
python $star list --new                         # what is there to study
python $star read the-mirror-isles-9            # one puzzle in a few lines, to study it
python $star studied the-mirror-isles-9         # it is in the catalog now
python $star index                              # the catalog's list by idea, from its tags
python $star compare                            # every single move of every puzzle
python $star play                               # every solution from start to end
python $star show the-mirror-isles-9 12         # one board, and what the next move does
python $star build the-mirror-isles-9           # a board that our game can open
```

All but `list`, `show` and `index` take names of puzzles, or the start of a name for a whole
area, such as `heroes-and-water-`. Without a name they take all of them. `compare` and `play`
end with exit code 1 when something differs. All 225 take a minute or two.

### `play`: does the saved solution still win?

It plays every key once the board is at rest. If that does not win, it looks for the
moments at which the keys have to be pressed, and prints them:

```text
the-mirror-isles-9: solved, 15 of 15 keys
heroes-and-depth-6: solved, with early keys: 15 after 0.47 s, 28 after 0.53 s
```

Key 15 of the second one is pressed 0.47 seconds after key 14, while something still
falls. `at once` means in the next frame. `--at-rest` leaves this search out, which is faster.

"NOT solved, stuck at key 40" does not prove that it cannot be done. It says that the
search found nothing. Start with `compare` for that puzzle.

### `compare`: does every move do the same?

A solution can still win with a rule that is wrong, so this is the stricter check. It
puts up the recorded board before each move, plays that one key, and compares where
everything is with the recorded board after it. A move that differs looks like this:

```text
heroes-and-depth-18 move 4: there witch at -8,0,10; here witch at -8,0,3
heroes-and-depth-18 move 5 (already before it): there witch at -8,0,10; here witch at -8,0,3
```

`there` is only in the recording and `here` only in our game, with places in the numbers
of the puzzle's file: x to the right, **y up**, z the height. "Already before it" means that
the board was different before the key, so that line says nothing about the move.

### `show`: what happens in one move?

`show PUZZLE 12` prints the board after 12 moves as a drawing of ours, then what
move 13 takes away and adds, there and here. Under the drawing stands what a drawing has no
words for: fences, grates, gates that start open or lift, and the heroes with a number
for those that walk together.

### `build`: open one in our game

It writes `out/sinking-star/NAME.scr` and the keys of the solution in `NAME.keys.txt`. The
other tools take both:

```powershell
$tool = "out/dev/tools/Debug/sokoban_level_tool.exe"
$board = "out/sinking-star/the-mirror-isles-9.scr"
$keys = Get-Content out/sinking-star/the-mirror-isles-9.keys.txt
& $tool play $board $keys --last
& $tool solve $board
out/dev/Debug/sokoban.exe --board $board --play "*$keys" --pictures out/sinking-star/shots
```

`--move 12` writes the board after 12 moves, to look at one situation. To let the owner
play one, save it with `& $tool save "Check - Isles 9" $board`, tell them, and ask them to
delete it afterwards.

A solution with keys at the right moment gets no keys file. Play it by hand
with slow time (Control), at the keys that `play` prints.

## After a change to a rule

```powershell
python $star compare --save out/sinking-star/before.json      # before the change
# change the rule, then
cmake --build --preset dev-fast --target sokoban_sinking_star_check
python $star compare --against out/sinking-star/before.json   # only what changed
python $star play
```

With `--against` it prints the moves that differ now and did not before, and those that
are the same now. Then run the tests, and search our own levels again for solutions that
no longer work or got shorter ([level-tools.md](level-tools.md)). Write the
new numbers here and the new rule in [level-design.md](level-design.md).

At the end of 2026-12-30, after our rules followed the 90 puzzles that came last:

| | The first 135 | The 90 that came last |
| --- | --- | --- |
| Moves that leave the same board | 10,344 of 10,404 | 8,667 of 9,742 |
| Moves that differ | 26 | 419 |
| Moves whose board is already different before the key | 34 | 656 |
| Moves that are not compared | 1 | 282 |
| Solutions that win with every key at rest | 123 | 40 |
| Solutions that win with keys at the right moment | 12 | 22 |
| Solutions that do not win | 0 | 28 |

Most of what differs in the 90 is a stone or a pad on its way: `compare` lets everything come to
rest, and the recording was taken in motion. `play` is the better measure there.

In the first 135 no difference that is left is a rule. In 12 puzzles the recording was taken while
something fell or a robot walked.

Before 2026-12-30 our rules differed from the 90 in eleven places. The owner had us bring them in
line: skipping stones and pads go tile by tile, sunk mirrors work, pads are flat, a stack goes
under an arch with what fits, the Force Push moves heroes, linked Clerics are held up together,
orange light holds over water, whoever is in dark rock lives, and there are lamps that shine
down, the Prism and the Crystal Magic Mirror.

What is left:

| There | Here | Where |
| --- | --- | --- |
| Currents. They are not in the files. | Still water in the converted board. | `mirrors-and-stones-1`, `3`, `24`, `26` to `28`, `32`, `34` to `39`, `42` to `44` |
| Keys pressed while stones and pads move. Two keys can share a frame. | The search finds no moments that work. | `mirrors-and-stones-9`, `23`, `25`, `29`, `46` |
| A pad where our boards cannot have one. | The board cannot be built. | `mirrors-and-artifacts-10`, also `mirrors-and-stones-24` |
| Lamps upstairs shine while a receiver downstairs is empty: a board can have several circuits. | All lamps wait for all receivers. | `mirrors-and-artifacts-4` move 53 |
| The rear one of two linked Thieves in a row does not always pull. | It does. | `heroes-duplicated-5` moves 5 and 40, `-9` move 81 |
| An enemy at the end is gone. | It stays. | `mirrors-and-artifacts-1` move 28 |
| Not understood | | `mirrors-and-artifacts-7` moves 8 and 175, `beams-mirrorably-4` moves 66 and 75 |
| A hero steps sideways out of green light into rock that no light reaches. | They stay. | `beams-mirrorably-5` move 223 |
| `T` calls an elevator and leaves the mirrors alone. | Activate does both. | `beams-mirrorably-5` move 239 |

| A mirror on land holds a hero. | It breaks under a hero, who comes down in its place. **Different on purpose:** the owner decided it on 2026-12-31. | `mirrors-and-artifacts-9`, `mirrors-and-buttons-1`, `2`, `vertical-endpoints-1`, `5`, `9`: their solutions do not win any more. `endpoint-falling-1` does it too and still wins. |

The table with the numbers is from before that decision. Since then the saved solutions of 191 puzzles
win, and those of 34 do not.

**Do not make a rule of the ones that are not understood** without asking the owner: each is a move or
two, and other puzzles speak against the rule that would come to mind.

`compare` looks at where things are and not at which way they face. A mirror that is turned
wrongly shows only later, when `play` gets stuck though every move agrees.

The job `trace` of the check program lists the board each time it changes while something is moving, which
shows such a difference best.

## When a move differs

Look for the cause in this order. Most differences were not a rule.

1. **The recording was taken during a fall.** A unit is higher there than here, and the
   next lines say "already before it". The puzzle's file often lists these moves in
   `mid_fall`. `play` finds the moment, and nothing has to be changed.
2. **A robot was somewhere else.** Its walk depends on when each key came, so everything
   that it pushes or holds down can differ too. The same answer.
3. **We build the board wrongly.** Compare `show` with the puzzle's file. The table
   below has every case so far.
4. **A rule differs.** Draw the smallest board of our own that has the situation, and play it with
   `sokoban_level_tool`. Then look for the same situation in other puzzles: a rule
   that explains one move has to agree with all of them.

**The recordings show where things are, not why.** Twice a rule of ours agreed with every
recorded move and was still wrong. We had added a quick second push to explain a Cleric
over an enemy in a hole, where in truth the Cleric floats there. And we let pink light take
whoever stood on a mirror, where in truth the short fall after a swap does it. The owner
has the game. When two explanations fit, make a small board named `Test-...` in the Maker,
and ask.

## The files

`<area>/<puzzle>/p/<puzzle>.json` is the board and the same under `s` the solution.
[tools/sinking_star/example](../tools/sinking_star/example) has two small puzzles of our own in this
form, which the tests `sinking_star_compare` and `sinking_star_play` use.

| In `p` | |
| --- | --- |
| `cols` | `"x,y"` and the heights with solid ground. Ground at -1 is the floor of what stands at 0. |
| `water` | The columns with water. It is always at height -1. |
| `objs` | Everything else: `id`, kind `t`, sub-kind `k`, place `p`, direction `d`, details `f`. |

| In `s` | |
| --- | --- |
| `moves` | `hero:key`, such as `wizard:N`. `A` acts, `T` throws or takes a gem, or calls an elevator. `wait` is no key. |
| `frames` | The board before every move and one at the end. `dead`, `open`, `group` and `carriedBy` matter. |
| `groups` | The names in `moves`, and the `group` of the heroes that go by it. |
| `mid_fall` | In some: the boards that were taken during a fall. |
| `timing`, `input_timing` | In 61 and 45 of them: how long after each key the next one came, and whether run or slow time was held. We do not use them, as steps, falls and robots take other times in our game. |

### Their names and ours

| There | Here |
| --- | --- |
| x, y, z | x from the left, **y from the top**, height from the lowest layer that matters |
| direction 0, 1, 2, 3 | east, north, west, south |
| `N` `S` `E` `W` `A` `T` | `U` `D` `R` `L` `A` `G` |
| pusher, warrior, wizard, priestess, beamer | Paladin, Knight, Witch, Cleric, Engineer. Thief, Bard and Druid are the same. |
| `Rock` crystal, stone, boulder | crystal, round rock, rock. `objs` knows this better than `frames`. |
| `Monster` goblin, dragon | enemy, turret |
| `Mirror` with direction 0, 1, 2, 3 | facing south-west, south-east, north-east, north-west |
| `Mirror` with `vertical` | mirror up or down. One that faces down is turned half around. |
| `Promesst_Light` | beam emitter: `c` 0 red, 1 green, 2 yellow, 3 orange, 4 blue, 5 pink. `v` 1 shines up, `v` -1 down. |
| `Mirror` that is `mirrorable` | Crystal Magic Mirror. The word is in the board file only, so the script looks it up by `id`. |
| `Rock` that is `stone` in `p` and `crystal` in `s` | skipping crystal |
| `Lily` | lily pad. What lies on it is in the same cell in both. |
| `Artifact` wand, torc, prism | the powers Force Push, Rotator and Prism |
| `Stairs` | nothing. They say between which heights an elevator goes. |
| `Rover`, `Door`, `Gem_Slot` | robot, goal, gem receiver |
| `Gate` A, B, C, D | gate yellow, cyan, purple, green |
| `Switch` ending in A, B, C, D | plate yellow, cyan, **green, purple**: C and D are crossed, but not in `heroes-of-hauling-22`. The script tries both on the recorded boards. |
| `Gate` with only a letter | a gate that lifts. The others sink. |
| `Monster..` and `Promesst..` gates | enemy gate, red light gate |
| `Fence` with `is_floor` | a grate, the floor of the cell at its height. Otherwise a fence. |
| `Fence` with `belongs_to_tree` | nothing, as our trees have their roots by themselves |

A few things are not in the files, and the script works them out from the recorded boards:

- **Which gates start open.** Such a gate is open in the recording while its plates
  are not all pressed.
- **What a crystal was** before a Druid changed it. Whoever vanished from its cell in the same move.
- **Who carries which gems**, and who has which power.
- **What lies under water.** A rock there is a step, so it becomes ground. A crystal or a mirror
  stays one, because light and Bards still reach it.

One puzzle needs more, and `SPECIAL` at the top of the script has it: the enemy gates of
`heroes-and-mirrors-18` count only their own room.

**Currents are not in the files**, and the script cannot work them out. A lily pad that starts or turns
by itself is all that shows them, so a board of ours has still water there.

For single moves the goals are left out, as a board that is won stops, and one goal
stands out of reach in the corner. What stands in an open gate or lies in water cannot be drawn.
It is put in its place when the game starts, so a board from `build` can have it in the
air beside the board, and says so.

## In the code

| File | |
| --- | --- |
| `tools/sinking_star/sinking_star.py` | Reads the files, turns them into drawings, compares. |
| `tools/sinking_star/study.py` | Knows what was studied, and prints a puzzle for reading. |
| `tools/sinking_star/SinkingStarCheck.cpp` | Plays them with `GameplayLoop`, which is what the game itself uses, and looks for the moments. |

The first and the last talk in JSON, one job and one answer a line. A job has a drawing as in
[level-tools.md](level-tools.md#drawings), what the drawing has no words for, and the keys.
The search for the moments tries the times at which something changes on
the board. The one that is most like the recording comes first.
