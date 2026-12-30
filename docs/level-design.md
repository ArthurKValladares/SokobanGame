# What makes a good level

For anyone, agent or person, who makes or changes a puzzle. It holds what the
owner asked for, what thirty test levels taught us, and the checks a level has
to pass before the owner sees it. Started 2026-12-26. Add to it when the owner
judges a level, and keep apart what they said from what we concluded.

[level-tools.md](level-tools.md) has the tools for the steps below: drawing a
board as text, checking it, playing moves on it, taking pictures and adding it to
the Maker.

The evidence is small: thirty levels, nineteen of them judged, by one person. Treat the
rules as settled and the findings as the best guess so far.

## The owner's rules

1. **One idea.** Every level has an idea it wants to communicate to the player,
   and everything in the level is focused on it. This is the most important
   rule.
2. **No distractions** means exactly two things: no mechanic that has nothing
   to do with the idea, and no geometry with a shape that does not matter to
   the solution. It does not mean short or easy.
   **It does not mean cramped either.** After twenty levels: "a lot of them feel a
   bit cramped, maybe because we are taking the "no distractions" direction a bit
   too far. We can still have a level with no distractions and no cheat solutions
   while giving it a bit of room to breathe." Open floor in a plain shape is not a
   distraction. Do not cut a board down to the cells its solution uses.
3. **Explore the idea deeply.** Do not stop at showing the trick once. Combine
   it with a second element that opens new possibilities, such as mirrors with
   a green beam.
4. **The solution is not obvious.** There should be many things to try, and the
   right order should not be visible at once.
5. **Use what the game has and the levels do not.** Prefer mechanics and pairs
   of mechanics that few levels use. Tile Usage in the Maker shows the counts,
   and `sokoban_level_tool usage` also says which pairs no level has.

## The verdicts so far

| Level | Idea | Difficulty | Actions | Moves | Changes | Luck | Dead ends | Verdict |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| New 1 to 5 | one beam or throw trick each | 19 to 32 | 1 to 5 | 9 to 15 | 3 to 5 | 2 to 8 | 33 to 85% | "an okay start"; ideas not explored enough |
| New 6 | orange beam, skipping crystals | 53 | 11 | 40 | 13 | 10 | 65% | obvious |
| New 7 | pink beam, mirrors | 32 | 5 | 26 | 5 | 5 | 66% | obvious |
| New 8 | yellow beam, a bridge of rocks | 37 | 7 | 39 | 10 | 12 | 91% | obvious |
| New 9 | green beam, mirrors, a sealed room | 40 | 4 | 37 | 5 | 7 | 68% | the best of the first ten: "slightly more non-obvious" |
| New 10 | throwing rocks along a line | 40 | 8 | 26 | 7 | 8 | 77% | obvious |
| New 11 | the Thief on crumbling floor | 64 | 12 | 28 | 16 | 17 | 99% | great |
| New 12 | the Bard, rocks and walls | 94 | 10 | 31 | 16 | 14 | 0% | great; two walls moved since [for new rules](#our-levels-under-the-new-rules) |
| New 13 | portals that turn a push | 56 | 7 | 40 | 10 | 21 | 71% | "a bit simpler than the rest", but "still a very decent level" |
| New 14 | two pistons on one plate | 70 | 9 | 40 | 11 | 22 | 49% | none yet |
| New 15 | linked rocks and portals | 116 | 15 | 49 | 15 | 26 | 83% | great |
| New 16 | the Bard, a green lamp in crystal and a rock | 110 | 12 | 46 | 29 | 18 | 12% | none yet; its lamp was a plain one before 2026-12-29 |
| New 17 | the Bard, enemies and turrets that fight each other | 145 | 23 | 35 | 22 | 15 | 28% | made again three times for new rules, [last](#our-levels-under-the-new-rules) for turrets that turn; none yet |
| New 18 | ice, a lever, two lock plates that take turns | 106 | 19 | 65 | 18 | 34 | 62% | none yet |
| New 19 | linked rocks, a lock plate and its switch | 118 | 16 | 65 | 26 | 34 | 31% | none yet |
| New 20 | a wardrobe that leads one way (Paladin or Thief) | 99 | 17 | 76 | 24 | 34 | 54% | made again for new rules, none yet |
| New 21 | the Cleric, a blue lamp and a mirror on turntables, enemies, a turret | 83 | 20 | 77 | 22 | 38 | 98% | "about as hard as levels should be for now" |
| New 22 | two turrets on turntables, a rock, an enemy | 91 | 16 | 80 | 27 | 35 | 76% | "about as hard as levels should be for now" |
| New 23 | two ice blocks, a piston, portals | 131 | 17 | 84 | 16 | 33 | 65% | "about as hard as levels should be for now" |
| New 24 | the Thief, two pistons, ice and a rock | 126 | 14 | 70 | 28 | 26 | 5% | "about as hard as levels should be for now" |
| New 25 | the Cleric and the Paladin, enemies, a turret, a gap | about 69 | 14 | 67 | 5 | not measured | 71% | "about as hard as levels should be for now" |
| New 26 | the Druid and the Cleric, enemies in the gaps | 56 | 16 | 40 | 4 | 8 | 0% | none yet |
| New 27 | the Witch and the Paladin on two islands | 62 | 9 | 31 | 5 | 9 | 5% | none yet |
| New 28 | the Engineer and the Paladin, orange light | 67 | 11 | 46 | 11 | 23 | 78% | none yet |
| New 29 | the Paladin and the Thief on crumbling floor | 70 | 12 | 33 | 7 | 14 | 72% | none yet |
| New 30 | copies of the Paladin, magic mirrors | about 60 | 7 | 20 | not measured | not measured | not measured | none yet |
| New 31 | an upward mirror and a grate, a rock upstairs | 34 | 5 | 26 | 5 | 7 | 68% | none yet |
| New 32 | an upward mirror, a crystal, a plate on the grate | 39 | 5 | 20 | 10 | 12 | 51% | none yet |
| New 33 | an upward mirror as a step, water | 41 | 8 | 32 | 11 | 13 | 86% | none yet |
| New 34 | an upward mirror and a grate, orange light | 49 | 7 | 23 | 4 | 11 | 88% | none yet |
| New 35 | an upward mirror and a grate, crumbling floor upstairs | 61 | 10 | 29 | 11 | 15 | 83% | none yet |
| New 36 | an upward mirror and two grates, the Thief | 76 | 12 | 48 | 5 | 8 | 82% | none yet |
| New 37 | an upward and a level mirror, a grate, copies of the Paladin | about 63 | 11 | 27 | not measured | not measured | not measured | none yet |
| New 38 | an upward mirror and a grate, enemies and a turret on two floors | 98 | 15 | 62 | 18 | 25 | 76% | none yet |
| New 39 | an upward mirror and two grates, crystals, a trapdoor | 99 | 16 | 61 | 13 | 23 | 80% | none yet |

The gate of New 10 to 15, 17 to 24, 31, 32, 35, 36, 38 and 39 lies on the goal since 2026-12-29. The
rows of New 12 and New 17 are for the boards of today. The others were measured with the
corridor and are one move shorter now.

- **Difficulty** is the measure of [How hard is it](#how-hard-is-it). 100 is as hard
  as levels should be.
- **Actions** is how many things the player has to do. A push along a line is one,
  however far it goes.
- **Moves** is the length of the shortest solution.
- **Changes** is how often the board itself has to change on the way. Walking
  does not count. Pushing a rock does, and so does a floor tile breaking.
- **Luck** is how unlikely a player who changes things at random is to get
  there: 10 means about 1 in 2^10.
- **Dead ends** is the share of the reachable boards from which the level can
  no longer be solved.

`sokoban_level_tool solve` and `rate` measure all six.

## How hard is it

After New 21 to 25 the owner said that they "are about as hard as levels should be for
now", and asked for a measure of difficulty that does not count keys: "pushing a
block from [0,0] to [0,10] will now become 1 move/action instead of 10".

`sokoban_level_tool rank` puts the Maker's levels in order, and `solve` explains the
number for one of them. It is made of four things:

| Part | What it says | Average of New 21 to 25 |
| --- | --- | --- |
| Actions | The fewest things a player has to do. The walk to where a push begins belongs to the push, and so does all of the way that something is dragged along without letting go. A walk that is a step of its own counts, and so does changing to another hero to do something. Copies that a mirror made walk as one, and a step that leaves them further apart or closer together is a thing done and not a walk. | 16 |
| Wrong way | How many of them take things further from where they have to end up. | 3.4 |
| Weaving | How often the player has to turn from one half of the things to the other. The halves are chosen so that it is as little as can be. It is 2 if a level is two puzzles one after the other. | 7.4 |
| Wandering | How many actions someone needs who mostly tries things out, and notices the way more often the nearer the end is. It counts in doublings. | 80 to 8,000 |

One is added to each, they are multiplied, and the fourth root is scaled so that
New 21 to 25 have 100 on average. So a level is hard if it is so in all four ways, and
one huge number does not make it hard.

**Aim at 60 to 110** (our reading: the great levels have 64, 96 and 116). Levels below
35 are for showing something new. The hardest campaign levels have about 65 to 75, and
half of them have less than 30. Well above 130 is harder than what the owner wants
for now.

Why these four: others have measured what makes such puzzles hard.

- Jarušek and Pelánek timed about 300 people on 35 Sokoban levels
  ([2010](https://www.fi.muni.cz/~xpelanek/publications/stairs2010-final.pdf),
  [2011](https://cdn.aaai.org/ocs/2518/2518-11200-1-PB.pdf)). The number of positions
  said nothing about the time, and the length of the solution little (rank correlation
  0.47). Moves that go against what looks right (0.69), how much two groups of boxes
  depend on each other (0.82) and a simulated player (0.66) said more. Those are the
  last three parts.
- Van Kreveld, Löffler and Mutser let people rate levels of other puzzles
  ([2015](https://ics-websites.science.uu.nl/docs/vakken/mscip/assignments/CIG2015-AutomatedPuzzleDifficultyEstimation.pdf)).
  In the one most like ours, moves that go against what looks right mattered most.
- Sokoban players count "box lines" next to pushes: a box pushed along a line counts
  once. That is the owner's action.

How far to trust it: of the 42 pairs of levels that the owner's verdicts put in
order, the measure has 40 the same way round, and the number of moves 33. The times of
their own first plays do not tell the two apart (14 and 15 of 19 pairs within a set). It
was made with these verdicts in sight, so new ones are the real test. It does
not see whether an idea is new to the player, whether a trick is hard to notice, or
whether a level is any good. Differences of less than about 10 mean nothing.

## What we learned

- **Length is not difficulty.** New 6 and New 8 are longer than New 9 and were
  obvious. Walking adds moves and no thought. Count actions instead.
- **The three great levels have the most changes, 15 to 18, and a luck of at
  least 17.** Aim there. It is a filter and not a proof: New 9 has 5 changes
  and beat New 6, which has 13.
- **In a great level the idea is at work all the time.** In New 12, a rock the
  hero does not touch moves in 20 of the 28 steps that move a rock. In New 15
  it is 12 of 15. In New 11 every crossing destroys floor, half of all changes.
  In New 13, which the owner found simpler, a rock goes through the portals
  once in 10 pushes. If the idea appears once or twice, the rest is an ordinary
  block puzzle around it.
- **The solution should have to go backwards.** In New 5 and New 10, both
  obvious, no push ever takes the rocks further from the plates. In New 11 to
  15 some do, even in the shortest solution: 8 of 28 in New 12, 6 of 15 in New
  15. When every push that looks like progress is progress, the player only has
  to follow it.
- **Dead ends are not needed.** New 12 has none and is great. It is hard
  because it has 957 arrangements and little that says which is closer.
- **Bare rooms work, and they need not be small.** The great levels have about 20
  to 30 floor cells, two or three things to move and two or three plates. The
  difficulty comes from how the pieces interact, not from how many there are.
  The owner then found many of the levels "a bit cramped". New 21 to 25 have 46
  to 53 open cells with as few pieces, and score as well: in an open room the
  pieces themselves are the walls.
- **More room gives more ways around the idea.** Most open boards we tried had a
  short solution that skipped it, so check for that first. It also adds
  walking: the first good boards took 120 moves. Ask the search for less than
  about 85.
- **A routine that repeats is not depth.** Some ice boards scored very well because
  both blocks had to be taken round the same seven steps. Count how often the
  same thing goes from the same cell to the same cell, and drop those boards.
- **With two heroes, count the switches too.** On New 25 only five things ever
  change, and it takes 19 switches between the heroes. What matters there is where
  the two stand, which "changes" and "luck" do not see.
- **Join mechanics that act on each other.** New 16 to 20 were asked to be more
  complex, with more mechanics together, "but without going too far". What worked
  was three or four kinds of thing of which each changes what another does: the
  lever swaps which of two locks stops the ice, a linked rock on the switch
  holds its twin still. Adding a mechanic that only stands beside the others
  made boards longer and not harder. (Our conclusion. The owner has not judged
  these five yet.)
- **An idea is one sentence about a consequence**, not the name of a mechanic.
  "Everything near you copies your steps, so use walls to change the distance"
  is an idea. "A level with the Bard" is not.

## Our levels under the new rules

On 2026-12-29 the owner had the rules changed to those of *Sinking Star*
([what that means](#what-we-took-over-from-it)). Then every level of the campaign and of the
Maker was solved again, and once more after the corrections of the same evening: enemies that
strike upward, roots under trees, and gates that must be open before a swap. None of those
three changes a level, also not the seven that have a magic mirror and a gate (New 31, 32, 35, 36,
38 and 39, and Level 5 Screen 0, puzzle 15). These are the levels that needed a look.
Some boards are too large to search to the end. Level 5 Screen 0 (puzzle 15), Level 5
Screen 6 (72) and New 37 were seen up to a few moves before their shortest solution, Level 5
Screen 1 (22) up to 29 of 34 moves, and Level 7 Screen 0 (28) only up to 9 of 29. Nothing shorter came
up in them. In Level 6 Screen 2 (38) and Level 5 Screen 5 (60) nothing falls far enough to be
used. Four of the test boards did not finish either.

| Level | What happened |
| --- | --- |
| New 12 | Had no solution: the Bard's reach is now measured before the step, so the step into the gate takes a rock off its plate. Two loose walls stand elsewhere now, and it works again as hard as before. |
| New 16 | Had no solution: the Bard has to carry the lamp, and plain lamps do not follow the Bard. It has a Crystal Beam Emitter now, and the old solution works. |
| New 17 | Was broken: the Bard turns the turrets now, and they shot everybody in 10 moves for 60. It has a new layout with the same pieces, and another one since 2026-12-30, because the Bard began in the line of a turret and who begins there is dead: three enemies, two turrets that face east, 35 moves. |
| Level 4 Screen 4 (puzzle 40) | Had no solution: the Bard took a rock over a channel, and now it sinks. The rock starts on the far bank instead (21 moves, difficulty 26; it was 17 and 29). |
| New 25 | The old solution fails near its end: the turret that the Paladin shoves over the edge still fires before it falls. Another one works, 67 moves for 65. |
| New 27 | A way around part of the idea: the Witch can trade places with the Paladin. 31 moves for 39, 5 changes for 7. |
| New 30 | A second way: one of the mirrors is pushed over the edge and not needed again. 7 actions for 10. |
| New 37 | The same idea in 27 moves for 29. |
| Level 3 Screen 3 (puzzle 24) | The same idea in 17 moves for 19. |
| Level 5 Screen 1 (puzzle 22) | Its lifts now need Activate. 34 moves for 32. |
| New 31 | A key pressed during the fall saves one move. |

```text
New 12      New 17

######      #######
#..RB#      ##N.N.#
##...#      #..#.>#
#...P#      #.#.B.#
#...##      #N#.>##
#P..R#      ###G###
##G###
```

The solutions of the levels that kept their boards but need other keys now:

- New 25: `URRDCRRRRRURRUULDRDLCLCDLLLLDCRCLURRRDCDCLCLCLCLCLCLULCUURCDDRCDCRCDRRCUCURRCUCULRRRRRRR`
- New 27: `DCLLRULDLLCUCUDRUULRULCDCURDRCRRRRRCDCR`
- New 30: `RADLLRRARRLLAUUARRAL`
- New 37: `RDLAUAARULLAUUDLLURRRLLLADU`

And of the two that were repaired:

- New 12: `LLDDDDLUURDLRRDRLLLUDRRRLLUUDDD`
- New 17, since 2026-12-30: `RLLRRULULLDURRDDDLURDULRDLURDURLDLD`

**The corridor in front of the goal is gone.** A gate can lie on the goal itself. In 27
levels the goal was behind a gate and nothing else led there: New 10 to 15, 17 to 24, 31, 32,
35, 36, 38 and 39, and in the campaign Level 3 Screen 0 (puzzle 6), Level 2 Screen 1 (7), Level 1
Screen 2 (8), Level 3 Screen 1 (11), Level 2 Screen 2 - Icy River (12), Level 5 Screen 0 (15) and
Level 4 Screen 3 (31). The gate is on the goal in all of them now, and all play
as before with one step less at the end. The drawings and solutions further down are older and
still show the corridor. New 26 to 29 have two goals behind one gate and are as they were. With
two gates side by side, each on a goal, they would be two to four steps shorter and otherwise the
same. New 25 has the same shape and is too large to be sure.

## What the great levels look like

`#` wall, `~` crumbling floor, `R` rock, `P` plate, `G` gate, `E` goal, a space
is a gap. All plates of a level open its one gate together.

```text
New 11 (T is the Thief)   New 12 (B is the Bard)   New 15 (C is the Paladin)

  .~.~.                     ######                   a.s.  ....
  .~T~.                     #.#RB#                   #...  .a..
  P~R~P                     #....#                   w..P  ...P
  R~P~R                     #...P#                         C...
    G                       #....#                          G
    E                       #P.#R#                          E
                            ##G###
                              E

                                    a: linked rocks, which move together
                                    s, w: a portal on the near edge of its
                                          cell, and one on the left edge
```

Shortest solutions, in moves up, down, left and right, for the boards as drawn. The one of New 12
is for the rules before 2026-12-29:

- New 11: `LLDUURRDURRDDULDDLULLDRRUDDD`
- New 12: `DDDLULDDURRDUUULLLDDRRLLUUUDDDRRLUDDDD`
- New 15: `UURURDRDLDLULURURDLDDRURULULDLDRDRURULULDLDRRDLDD`

## The fourth set

Not judged yet, so not examples to copy. The owner played it and changed two rules
because of it: enemies fight each other and turrets, and a wardrobe has a
direction and closed sides. New 17 and New 20 were made again for that. `L` lever, `i` ice, `K` a lock plate that
is on, `k` one that is off, `s` the plate that switches the lock, `r` linked rocks,
`w` the Thief's wardrobe, which leads from top to bottom, `N` enemy, `^` `>` turrets
that shoot up and to the right, `l` a lamp that shines green light down. New 16 also has a gem out of reach, not drawn.

```text
New 16      New 17      New 18      New 19      New 20

#######     #######     ..C.##.     #######     .R...
###R..#     #>#N.##     .KLi...     #k.P..#     . w.
#.....#     #.N..^#     .PiP.k.     #.C.s.#      P..P
#...B.#     #.....#     .#.....     #Pr...#     ...RC
#l..###     #..N#B#        G        #.r.#.#       G
#######     ###G###        E        ###G###       E
 E             E                       E
```

- New 16: `UUDLUDDRRUULLDDULLRRDRLDURRDDUULLLLDRRURDLLLDD`
- New 17, before 2026-12-29: `UDULURLUDDLDURUUDLDLRRULLDRRUUDDRLLDUUURDDLDLLRRULLDRUUDRDDD`
- New 18, where `A` pulls the lever:
  `DALDRUADRRULLAULDLDRURADDRRRURULLLLAULDLDRURADDRRURULLLAULDRDDRDD`
- New 19: `LDRRURRDLLDLURUULLDRRRURDDLLDLUURULRRDRDLLULDLDRULURRRDRUDLLLDRDD`
- New 20: `LLLURUURDDLUDDRURDLLUUURDDLDRUUULDDDLRRULUUDURDDDLLURRUULDDDRLLURUUDURDDLDDD`

## The fifth set

Asked for: harder, underused mechanics, even more of them together, and room to
breathe. The owner called them "about as hard as levels should be for
now", and has not said more, so they are not examples to copy. `b` is the plate that turns every
turntable (a clockwise rotator) by a quarter, or pushes out every piston. `N` enemy,
`X` an enemy gate, `^` `>` `v` turrets, `[` `}` `{` pistons that push to the right, to
the left and up, `I` ice, `o` and `u` portals on the upper and on the left edge of
their cell, `T` the Thief, `c` the Cleric. In New 21, `l` is a blue lamp that shines to
the right and `m` a mirror, both on turntables, and the gem is out of reach and not
drawn. In New 22 both turrets are on turntables.

```text
New 21        New 22        New 23        New 24        New 25

##########    ##########    ##########    ##########    .....   .....#
#........#    #.C.....^#    #....o.P.#    #...P....#    .....   v....#
#...N.c..#    #........#    #........#    #[.......#    ....N  ......XEE
#.....lm.#    #.>..R...#    #.#...I..#    #....b...#    .cC..   .....#
#...b....#    #........#    #......b##    #.....{..#    ......N .....#
#.....>..#    #....b...#    #..C..}..#    #.......P#
#...N....#    #....N.#.#    #u..P.I..#    #RIT.....#
#####X####    #####X####    #####G####    #####G####
     E             E             E             E
```

- New 21: she can push only in the light, so the light has to be turned to where the
  work is. Then the lamp has to leave its turntable to the turret.
  `RDDLLLRDDRULULURRLDLUDUDURURRRDDLLDLURRDLLLLDRRUULRRURDLLLURDLUDUDRRRULLDDDDD`
- New 22: every step on the plate turns both turrets. They have to shoot the enemy,
  and then each other.
  `DDDRRRRULULDDLLLDDRUURRDLDRURUUULLLLDRRRRURRDLLDDUDUDUULLDDRRUDUDULLLUUDDDDRRRDD`
- New 23: nothing stops the ice but the other ice, so each block is the brake of the
  other.
  `DLLLRDRDDDLLLUURRURDDRDLLLRRUULLLLLLDURRDDLLLDDRRDDLLRRUUUULLURULURDRDRRRRUULLLDRDDD`
- New 24: the Thief cannot push anything. The pistons can, but only when something
  holds the plate.
  `ULUUUURDDDDDLRRRRULUUUURDRDRDLULLULDRDDLULLLURUURRRLLDDRRURDRRDDDLLLDD`
- New 25: whatever attacks the two carries them over the gap, and all of it has to be
  gone before the gate opens. `C` switches to the other hero, and the Cleric begins.
  `CUCRRCDRRRRRURRUULDRDLCLCDLLLLDLCRCURRRDRRCDCLLLLCUCLUURCDDRCDCRCDRRCUCURUCUCRRRRRRR`

`solve` does not come to an end on New 25: in the turret's line of fire the pair can
walk out over the void for ever. We searched it with a border of two cells around the
board, so its length is sure only within that, and its endings were not counted.

## The sixth set

Asked for: "another batch of mid-difficulty puzzles, again focusing on underused
mechanics, specially mechanics that use more than one character at once". Not judged yet.
We aimed at a difficulty of 50 to 80. `d` the Druid, `c` the Cleric, `W` the Witch, `C` the
Paladin, `e` the Engineer, `T` the Thief, `N` enemy, `X` an enemy gate, `g` a gem, `r` its
receiver, `>` and `v` orange lamps, `\` and `/` magic mirrors, `~` crumbling floor.

```text
New 26           New 27          New 28               New 29          New 30

..N. .. ...      P..  P#.R.          v                ....  P...        \...C.../
...dN.. ...      ...  ...C.                           ...T~R~...
...c .. ...XE    ..W  .....GE      ... ... ..r        ...C R....GE    .....   ...E.
..N. ..N... E    ...  .....#E    > .e. ... ..g        ....~. ... E    .....   .....
.... .. ...      ...  R....        ... .#. .C.GE      .... P ...      #....   #....
                                   ... .R. ... E                      .....   .....
                                   ... ..P ...                        .E...   .....
```

`C` in the solutions switches to the other hero. `A` activates, `G` picks up a gem or
puts it down.

- New 26: the gate waits until every enemy is a crystal, and the Druid can touch one only
  beside the Cleric. But only an enemy that is awake keeps the two from falling, so the ones
  in the gaps have to be passed first and turned from behind.
  `RCLCRLUCRCDDCRCRDRRURUCRCLLRCRRCRRDRDCRCLLRURRRDCRRRR`
- New 27: the Witch cannot cross the gap. She trades places with whatever the Paladin
  lines up for her, and each trade carries a rock to the other side. She can now also trade with the
  Paladin, which is shorter.
  `DDDCDDLLRRRRUCLLLUCDLLLUDLUUUURDRUCRCURRRRCDCR`
- New 28: in the light a step is two tiles long, enough to cross a gap but too long for
  careful work. So the Engineer stays with the gem and turns the light off and on for the
  Paladin. `RCRUCRCLLCRRCDLDLUUCUCDRRUUULLLDRCGCRURDDCGCDUURCGDDCDRRRCDCR`
- New 29: a rock leaves nothing behind it to stand on, so nobody can take it over a
  crumbling tile alone. One pushes it on, and the other pulls it off.
  `CURCDDDRCRDDUCRCUCURCDDURCURDCRURULDDRRRCDCR`
- New 30: both copies take every step. Where the hero stands in the hall decides how far
  down the rooms they land, and a wall holds one back while the other walks on.
  `AUALALLDRALADRDDDLAAR`

`solve` does not come to an end on New 30, as copies can be copied again without limit. Its
length is sure, because all shorter ways were looked at.

What we learned from making them:

- **Two heroes make far more positions than one.** Keep such boards to
  about 45 cells and two or three things to move. The search ran on a small copy of the
  rules that was compared with the game on random moves.
- **Ask for the idea in the search, or it goes away.** The best crumbling boards at first
  had crumbling tiles that did not matter. What helped was to solve every board again with
  solid floor, and to want that to be much shorter.
- **A pair cannot walk side by side.** Whenever one of them steps, they are no longer
  neighbours. The Cleric can hold only the place where the other passes, so an enemy has
  to stand where it reaches her there.
- **Which way there is more room matters.** New 29 stayed as hard with a wider bank on
  the left. Another board like it lost a third when its right bank got wider, because the
  Paladin could then walk around the rock.

## The seventh set

Asked for: "a new batch of levels focused on that mechanic together with a variety of
other mechanics that you think play well with it", the mechanic being vertical mirrors and
grates, "at 9 puzzles, 3 easy, 3 medium, 3 hard". Not judged yet. We took easy as a
difficulty of about 30 to 45, medium as 45 to 80 and hard as 80 to 100.

Every group is one level: the ground floor, the layer above it and the one above that.
`%` ground, `:` a grate, `_` nothing to stand on, `=` water, `f` crumbling floor. `m`, `n` and
`o` are magic mirrors that look up and to the south, west and east, `i` is a level one for
south and east. `c` crystal, `p` and `D` a second color of plate and gate, `a` an orange lamp to
the east, `g` a gem on its receiver, `N` enemy, `T` a turret to the west, `X` an enemy gate. The
gate at the way out is two tiles high.

```text
New 31                       New 32                         New 33

%%%%%%%  %%%%%%%  .......    __....%%  ......%%  ........   %%%..=...  .........
%%%%%%%  %%%%%%%  .R.....    __...n%%  ......%%  ........   %%%..=...  ..R......
..m....  ...:...  .......    __C.c.%%  ......%%  ........   .o...=...  .........
...P...  .......  .......    EG....%%  .G....%%  ........   .C...=...  .........
....C..  .......  .......    __....%%  ......%%  ........   .....=.%%  .........
.......  .......  .......    __....%%  ......%%  ........   .....=.%%  .......E.
___G___  ...G...  .......    __....%%  .....:%%  .....P..
___E___  .......  .......

New 34                                 New 35                            New 36

%%%%.%%%%_  %%%%.%%%%.  ..........   __.......  ..fffffff  .........   %%%%%%%  %%%%%%%  .PR..GE
%%%%.%%%%_  %%%%.%%%%.  ......E...   __.......  ..fffffff  .......R.   ..m.R..  ..:.:..  .......
.....n....  ..........  ..........   __.......  .....:...  .........   .....P.  .......  .......
a.........  ......:...  ..........   __.Pm.P..  .........  .........   .......  .......  .......
.C........  ..........  ..........   EG.......  .G.......  .........   ...C...  .......  .......
.........g  ..........  ..........   __..C....  .........  .........   .......  .......  .......

New 37                     New 38                           New 39

%%%%%%_  %%%%%%.  E......  _%%%%%%%  .%%%%%%%  ..T.....   %%%%%%%__  %%%%%%%..  ....cp...
%%%%%%_  %%%%%%.  .......  _%%%%%%%  .%%%%%%%  .......N   %%%%%%%__  %%%%%%%..  P........
..C.n..  ..:....  .......  ........  .......:  ........   .......__  .D..:....  .........
..i..E.  .......  .......  .....R..  ........  ........   .C.....__  .:.......  .........
.......  .......  .......  ...n.N..  ........  ........   .p..mc.__  .........  .........
                           C.......  ........  ........   .......GE  .......G.  .........
                           ....X...  ....X...  ........
                           ____E___  ........  ........
```

- New 31: what has to come down is upstairs. The mirror takes the hero up, and has to stand
  where it brings them out on the right side of the rock.
  `ULLLURDDRAUULLLDRRURDDDDDDD`
- New 32: the plate lies on the bars, and the hero has to be somewhere else when it is
  pressed. So the crystal goes up in their place: it has to be two tiles from the mirror,
  and the nearest thing in front of it. `UURRRDDDDDUUULULDDDDUULALL`
- New 33: without bars above it, a mirror puts the hero on top of itself, one step higher.
  It is the way up to the rock, and has to come along over the water for the way up to the
  goal. `RUAURURDRDDLLURRDLLLLURRRRRRURDRDADD`
- New 34: the light goes through the mirror the same way as the hero, so both arrive
  upstairs together, and the light carries the hero over the gap.
  `RURUDARLRDLUDLLDRUDLDRLAU`
- New 35: every tile upstairs holds once. The rock has to come down in one trip, and the
  second plate needs the mirror that brought the hero up.
  `ULURDRUDAUURRDDRDLULLLULDLDDLL`
- New 36: the Thief only pulls, and there is a plate on each floor. Which bars the mirror
  stands under decides from which side the Thief gets to a rock.
  `UURDDDLUUUURRDDLAULRDLLLDDRAULLDDDRRRRUULRRDRDLLAURR`
- New 37: a goal on each floor and one hero. The copies walk together, and every use of the
  mirrors decides again who is on which floor.
  `RDDLURUALLDRRUUARULLAUUDLLURRRLLLADU`
- New 38: enemies kill each other, but these two live on different floors. The mirror takes
  one of them to the other. The turret upstairs then has only a back that is safe.
  `RRRULUURRRDLDLLURRRURDDULADRRDDLUDLAUURDRUULAULAULLLLLUDDDDDDRRD`
- New 39: the trapdoor is open only while a crystal holds the plate below. So the mirror takes
  the crystal from that plate up through the open door, and the door shuts under it and is
  the floor it stands on. From there it can be pushed on, and from the bars next to it not.
  `RRRRDLLLDLUDAUUURRRDDDDRRDLLLLUALUDADAULRRRDDRAULLLDDRRRDDRRRR`

`solve` does not come to an end on New 37, for the reason New 30 has. Its length is sure. The
difficulty is that of our own copy of the rules, which leaves out some of the ways in which
copies can get into each other's way. `rate` has 67 for it, from a part of the positions.

What we learned from making them:

- **A mirror is a step.** Whoever stands next to it without bars above comes out on top of
  it, one layer higher, and can walk from there over anything one tile high. The first
  boards with enemies were all solved by climbing over the gate. So a gate on the way out is
  two tiles high wherever a hero could get beside it with a mirror.
- **Two layers of ground make an upstairs that needs the bars, one makes a ledge that needs
  the step.** Do not mix both in one level: the player learns one of them at a time.
- **Bars are the door, and the mirror is the lift.** Two pairs of bars and one mirror make
  a level out of where the lift is. Eight of the nine have a single mirror.
- **The place on the bars stays free only if nothing gets there first.** The nearest thing in
  front of the mirror goes up. That is a rule to build on: New 32 is only about that.
- **Keep the high part at the back or at a side**, and have no upward mirror look away from
  the camera. What stands straight behind a mirror or under the bars cannot be seen well. Turn
  or flip the whole board then, as we did with New 32 and New 38: it plays the same.
- **What stands on a crystal falls when a mirror takes the crystal away**, and a rock on top
  of another comes down onto it when that one sinks. Both stayed in the air until 2026-12-29,
  which these levels brought to light. So a rock can now be let down by taking away what it
  stands on, and two rocks on top of each other fill two tiles of water. No level uses
  either yet.

## What another game's puzzles taught us

The owner looked for one more way to make better puzzles, and saved 135 puzzles of *Order
of the Sinking Star* with a solution for each. This section is what we concluded from them,
and nothing in it is the owner's word yet. [sinking-star-puzzles.md](sinking-star-puzzles.md)
has what every single one is about and lists them by idea, so they need not be read again.
That file is long and not in git, so it is only on the owner's computer.
The names here are short for its headings: Hauling, Mirrors, Water and Depth are the areas
*Heroes of* and *Heroes and*, Isles is *The Mirror Isles*, Buttons is *Mirrors and Buttons*
and Endpoints is *Vertical Endpoints*. The boards are someone else's work: take the ideas,
and never a board.

### Ideas that work in our game today

- **No lock at all.** 71 of the 135 have neither plates nor gates. Getting to the goal is
  the whole puzzle. Of the 27 levels drawn above, 23 have a gate, so a set without any
  would be a change.
- **One surprise, then stop.** In Isles 9 nothing is ever pushed, and the question is only
  where to stand. Hauling 10 (9 moves), Hauling 21 (12) and Mirrors 21 (13) are as short.
  They show an idea before a larger level uses it.
- **The same room for another hero.** Hauling 17 and 21 are one board, cell for cell: the
  Thief pulls a way through in 24 moves, and the Knight pushes one in 12. The player knows
  the room, so all there is to learn is the hero.
- **Every piece has a job, and gets reused.** Half of the puzzles have three movable pieces
  or fewer. In 61 of them a piece goes back to a cell that it had left.
- **Danger is the floor plan.** The Cleric crosses open water in a turret's line or beside
  an enemy, so the threats are a map of paths (Water 2 and 5, Mirrors 8). Nothing on those
  boards ever changes.
- **One moves the turret, the other walks in its line.** The road goes along with the hero
  who is on it (Water 4).
- **Take an enemy along.** Next to the Cleric an enemy keeps her and her neighbor up, so
  the Knight pushes the three over the water together, and leaves the enemy on the other
  bank (Water 9). In Depth 13 the same trick keeps them from pressing a plate that must not
  be pressed.
- **Trade from the plate.** The Witch stands on the plate and swaps, and the crystal comes
  to lie on it in her place (Hauling 11 and 12, Water 17).
- **Send the floor ahead.** The magic mirror throws a crystal into the water first, and then
  the hero onto the same tile (Isles 3, 5, 20, 21 and 22, Mirrors 16).
- **A causeway for the mirror.** Water is filled so that the mirror can come along. The hero
  did not need it (Isles 7, 8 and 14).
- **A chain of throws.** Where one mirror puts the hero, the next one sees them, so three
  presses in a row cross the board (Isles 2, Mirrors 21).
- **A switch from far away.** A magic mirror throws a crystal on and off the one plate. Half
  of the gates open when it is pressed and half when it is not, so the hero walks, presses,
  and walks on (Mirrors 12).
- **A supply that runs out.** Every use of the mirror takes one crystal out of a row of
  five, and the last one has to land where it makes the way (Mirrors 17).
- **A closing gate clears the way.** What stands in an open gate is in the way until the
  gate is closed on it. In Hauling 9 it is a crystal, and in Mirrors 15 the mirror itself,
  which takes some courage.
- **Fill the light.** Something that stands in a pink beam where the beam would put the hero
  makes the beam a floor. The crystals for it are pushed over an edge into the light, which
  takes them there (Endpoints 4 and 11).

The best to study as boards are the hardest that could be rated: Mirrors 6 (116), Hauling 6
(about 106), Mirrors 3 (106), Depth 4 (104) and Water 23 (98).

### Next to our levels

123 of the 135 can be finished in our game with the saved solution as it is, and `rate` came to an
end for 56 of them, most of them from Hauling and Isles. The middle values:

| | Their 56 | New 11 to 39 |
| --- | --- | --- |
| Difficulty | 44 | 76 |
| Actions | 8 | 12 |
| Moves | 34 | 46 |
| Changes | 7 | 13 |

So ours are harder by our own measure, and 16 of the 56 reach the 60 that we aim at. That
is no verdict on them: many are there to show one new thing, which the measure does not
see. Over all 135 the saved solution has 67 moves in the middle, and about two thirds of
the moves are walking.

### What we took over from it

Until 2026-12-29 only 48 of the 135 could be finished here with the saved solution. Then the owner
asked for "parity with the mechanics in the levels here". Now all of them can be. With the rules of that day the game answers 10,159 of
their 10,220 moves with the same board. All of this is what the wiki recorded, and nobody has checked
it in that game itself.

New here, and none of our levels uses any of it yet:

- **Trees.** The Druid turns a crystal into a tree and back. A tree cannot be pushed, can be
  stood on, and never falls, so one that is made while the crystal is falling stays in the
  air as a step (Depth 6 and 7). A tree with no ground right under it sends **roots** down to the
  ground, through grates and around whoever stands there. They close the sides of those cells like
  fences, so an enemy between roots hits nobody who walks past (Depth 5, 6, 10 and 11). 14 puzzles
  use trees. It is the piece most worth building on.
- **An enemy strikes who stands on it** or hangs right above it. So an enemy in a hole carries a Cleric
  over that hole, and with the Cleric whoever stands beside (Depth 15). That it also
  strikes down is our guess. No recording shows it.
- **A gate on the goal itself.** 20 puzzles have one, and need no corridor in front of the
  goal.
- **Gates that lift** what stands in them, when that is chosen (Buttons 3 and 4, Depth 4,
  Endpoints 12).
- **Time during a fall.** A layer takes a moment. The first one never waits, and after it a key
  that is pressed goes before the next (Depth 7, 9, 18, 19, 20 and 22, Endpoints 2). So the
  Witch can swap with what falls, or in her own fall, the Druid can stop a crystal as a
  tree when it comes past on the Druid's own level, and a hero can use the light of a lamp while it goes by. A key that can do nothing
  yet is tried again on every layer. Slow time is the player's tool for it. `solve` does not see such solutions, so play by hand whatever has a
  deeper fall.
- **Catching what slides.** A Thief drags a stone out of its slide when the key is pressed while it is
  on its way into the tile behind the Thief (Water 1). `solve` does not see that either.
- **Heroes who move as one from the start** (Isles 24 and Buttons 2). They are of one kind,
  and a wall that holds one of them changes the distance between them. In a drawing
  they have one color: `key a  paladin blue`.
- **Room under a grate.** A grate is a thin sheet with a cell of space below it, so floors can lie one layer
  apart (Endpoints 1). What stands on the bars is no load for the unit below, and no blow lands
  through them. What a vertical magic mirror moves comes out lying
  down and falls to its feet, even on a floor, so pink light that goes up or down there takes it
  along. Whoever walks into the same light on a mirror stays.
- **A turret that turns.** The Bard aims it by walking (Water 13).
- **A raft.** The Bard moves a crystal that has sunk, with whoever stands on it (Water
  15, 16, 21, 22 and 23).
- Enemy gates that count the enemies of their own room (Mirrors 18), a
  plate under water (Water 1), a lamp that shines straight up (Endpoints 12), and an elevator
  that is called by walking up to it and ridden with Activate (Depth 20).

Changed here, and worth knowing for everyone who knew the old rules:

| Mechanic | Now | Before |
| --- | --- | --- |
| Turret fire, the Witch's sight, magic images | Turn at the front of a mirror, as light does | Stopped by mirrors |
| Thief, Witch and Bard | Move other heroes too | Moved objects and enemies only |
| Druid | Turns turrets to crystal too, and reaches along pink light to where it would take them | Heroes and enemies on the same level |
| Bard | Reaches two layers up and down, pushes nothing, leaves mirrors, gems and lamps (not the Crystal Beam Emitter) | Reached one layer, pushed one block, moved all |
| What the Bard moves over a gap or water | Falls | Floated |
| Turret that the Bard moves | Turns to face the way it goes | Kept its direction |
| A hero at a shore or an edge | Does not walk on | Walked to their death |
| Falling block | Kills the hero, enemy or turret it lands on | Came to rest on an enemy or turret |
| Several magic mirrors | Every one that sees a thing acts, so a crystal can become two | Only the nearest |
| Turret in a magic mirror | Turns, as its image does | Kept its direction |
| Pink light | Holds a unit when anything is where the beam would take it, and lifts one from the floor, or from a gate that lifts | Held only for a unit, and caught only what fell |
| Turrets | Do not shoot crystals | Shot them |
| Elevator | Needs Activate | Left as soon as somebody stepped on |

So all 135 can be solved with their saved solutions since 2026-12-30: 123 with every key at rest, and
12 that need the right moment. Those are Depth 6, 7, 9, 18, 19, 20 and 22, Endpoints 2, 10 and
13, Buttons 2 (one key within a few frames) and Water 1 (one key about half a second after the
one before).

**To try them by hand**, the Maker has small boards whose names begin with Test, one for each new
rule. Three of them can only be solved with a key during a fall, and Test-Catch-Ice only with a
key during a slide.

None of our levels got a new shortcut from the changes of 2026-12-30: the shortest solutions of 60
levels in the Maker, all that a search can finish in half a minute, are as long as before.

## How to make one

1. Count what the campaign and the newer levels use, and pick a mechanic or a
   pair that is rare.
2. Write the idea in one sentence, as a consequence the player will discover.
   [Ideas that work in our game today](#ideas-that-work-in-our-game-today) has some to start
   from.
3. Fix a clean outline with room to walk in: a room, or two islands. Keep the shape fixed and
   move only the pieces.
4. Search. Try many placements, `rate` them, and keep those with a difficulty near
   what you want, a high luck number and few shortest solutions. A person is poor at
   judging this by eye, and so is an agent.
5. Require the idea in the search. Reject a board that can also be solved with
   the mechanic taken out or replaced by a wall. Our first piston boards scored
   very well, and the piston was only ever used as a wall.
6. Read the solution step by step as a player would. If you cannot say what
   each part has to do with the idea, drop the board.
7. Do every check below, then show it.

## Checks before the owner sees it

- **Everything is needed.** Take away each piece and each wall in turn. The
  level has to become unsolvable or clearly easier. Remove what changes nothing,
  unless its absence would leave an odd shape. `sokoban_level_tool needs` does
  this.
- **The idea is needed.** Forbid it and solve again. No solution may be left.
  `needs` does this for pieces, floors and what heroes can do.
- **There is one way for it to end.** `solve` lists the different ways the board
  can be when the level is solved. A second one is usually a way around the idea.
  Water next to the goal is a common cause, as whatever sinks makes a bridge: a
  gate was added to puzzle 17, and four of its five endings were bridges past it.
- **Everything can be seen.** Look at the start of the level through the game's
  own camera. In New 13 a portal ring stood in front of one of the two plates.
  One pixel of the plate could be seen, and the gate looked broken. The game
  now draws the outline of a piece through whatever hides it, once at least
  three quarters of it are hidden. That is a safety net and not a reason to hide
  things: a plate behind a wall still reads worse than one in plain sight.
  Things that hide what is behind them: walls, rocks, and the front of a portal.
  The back of a portal is an empty hoop and hides nothing. A portal on a side
  edge is seen edge-on, so put it on the outer side of the board, facing the
  middle.
  `sokoban_level_tool check` and the Maker's Problems name each piece of which
  a quarter or less shows. Only a picture tells whether a board reads well.
- **It plays in the real game.** Play the shortest solution with
  `sokoban_level_tool play`, which uses the game's rules and timing, and take
  pictures of the start and the end with `sokoban --board`.
- **It looks plain until it is finished.** One ground, one family of walls, no
  decorations. Gaps keep a board easier to read than walls do. Once the puzzle
  stands, dress it by [level-decorating.md](level-decorating.md).

## Rules of the game that matter here

[README.md](../README.md) has all of them. These have cost us a board:

- A gate opens only while **all** the plates linked to it are pressed. The hero
  counts as a weight.
- A gate that closes destroys whatever stands in it, unless it is one that lifts. A gate can
  lie on a goal.
- Enemies kill what stands beside them: heroes, turrets and each other. Two enemies
  that meet both die. An enemy beside a turret lives, unless the turret points at
  it: then both die. From further away the turret shoots first. An enemy gate waits
  for the turrets too, so the last two have to fall together.
- A wardrobe changes a hero that goes in at one end and out at the other. Who
  turns back in it stays the same. Its sides are closed to heroes, but rocks can be
  pushed and pulled through it any way, and may stand in it.
- One rock that is pushed takes one enemy right behind it along, without extra
  strength. A Paladin needs no blue light for that.
- The Cleric cannot be hurt, and stops a turret's shot for whatever is behind her.
  While something attacks her or a hero beside her, neither of them falls. An attack from a lower
  layer also catches her in the middle of a fall.
- Pistons that share a plate fire one after the other, row by row, and each looks at
  the plate again. Ice slides a cell at a time, and what it does to a plate on the way
  counts before it slides on.
- A hero who comes out of a portal cannot push what stands right there.
- Beams are on only when the level has at least one gem receiver and every
  receiver holds a gem.
- Beams act on organic things only: heroes, enemies, crystals and turrets. Rocks,
  mirrors and gems ignore them.
- A thing pushed over an edge falls and is lost, in a gap inside the board too. What
  the Bard moves is no exception. Heroes do not walk over an edge or into water by
  themselves, but anything else can take them there.
- The Thief pulls whatever is directly behind, on every step, wanted or not, another hero too.
- The Bard's reach counts from where the Bard stands before the step.
- A turret that the Bard moves turns to face the way it goes. A shove does not turn it.
- The front of a mirror of either kind turns light, turret fire, the Witch's sight and magic
  images. The back is a wall to all of them.
- A turret does not shoot a crystal, which is a shield for whoever stands behind it.
- Crumbling floor breaks when anything leaves it, not only the hero. Whoever pushes a
  rock off it steps into the hole. Pulling it off works.
- An enemy that the Druid turns back does not attack before the next move.
- Whatever two magic mirrors see comes out of both, however far each is. The copies
  can be copied again, and those that meet become one.
- A mirror that looks up takes the nearest thing on its open side, and puts it as far up as it
  was away. Bars right above the mirror fill the first place, so stand two tiles away to
  arrive on top of them. Beams go the same way as the heroes.
- A magic mirror that is pushed into water fills it, like a rock. In eight of the Sinking
  Star puzzles that makes a shorter way than the saved solution, so look for it wherever
  one stands near water.
- What a mirror brings into the line of a turret is shot at once.
- A push fails when a hero steps off the pushed thing in the same moment, as heroes who move as one
  can do.
- A slide does not have to run to its end. A Thief beside its path can take the stone out of it, so
  look at every tile next to a path that a Thief can reach.
- The cell under a grate is a place to stand, to push into and to hide in from an enemy above.
- Linked things each move if they can. When one is blocked the others still
  move, which is how the distance between them changes.

## Tried and dropped

Not proof that these cannot work, only that a search of a few minutes found
nothing good: crystals carried into a sealed green room,
beams through portals, the Witch inside a lit wall, crystals along a pink beam,
heroes riding on heroes (puzzles 28 and 37 have it already).

Tried for the fourth set, with the same caution: a green lamp on a minecart,
whose buttons were never needed; the Rotator's power on a lamp, where the other
pieces were only pushed out of the way; the Witch with linked rocks, belts or
portals; two pairs of portals with belts. Worth another try: belts that move a
rock while the hero walks. With linked rocks on an island out of reach they gave
59 moves, 17 changes and a luck of 27, which was left out only because New 19 has
linked rocks too.

Tried for the fifth set: the Witch in an open room, who solves nearly anything in a
few swaps; a Paladin with a lamp, who can do most of it in the dark; two pistons with
ice and a rock through portals, where the pistons were not needed.

Tried for the sixth set: the Druid and the Cleric on islands with no enemy in the gaps,
of which none could be solved; rocks in the two rooms of New 30, and a strip of
crumbling tiles between two wide banks, which both had too many positions to search.

Tried for the seventh set: two mirrors on top of each other as a periscope, which is
a pretty sight, but the way through was always plain; the Witch upstairs; two heroes on two
floors; an orange lamp together with rocks that fill the gap, which then did not need the
light. Not tried: downward mirrors as the main thing, upward pistons, and the pink beam on a
fall.

The Bard was tried on boards with gaps while things still floated over them. That is
over since 2026-12-29, so such boards are open again. So are rafts, and the Bard with other heroes.

No campaign or New level uses these yet: robots, fences, trees and their roots, gates that lift, plates under
water, upward lamps, rafts, and anything that has to be done while something falls.
