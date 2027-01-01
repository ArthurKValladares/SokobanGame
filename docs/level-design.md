# What makes a good level

For anyone, agent or person, who makes or changes a puzzle. It holds what the
owner asked for, what our own levels and those of another game taught us, how to make a
level, and the checks it has to pass before the owner sees it.

| | |
| --- | --- |
| [level-sets.md](level-sets.md) | Every level we made for the owner: what they said, how hard it is, drawings and solutions |
| [level-tools.md](level-tools.md) | Drawing a board as text, checking it, playing moves on it, taking pictures, adding it to the Maker |
| [level-decorating.md](level-decorating.md) | Dressing a level once its puzzle stands |
| [sinking-star-puzzles.md](sinking-star-puzzles.md) | The puzzles of *Order of the Sinking Star*, each with its idea. Long and not in git, so only on the owner's computer |
| [sinking-star-checks.md](sinking-star-checks.md) | Studying more of those puzzles, and checking our rules with them |

**How sure is it?** The owner's rules are settled. The rest is the best guess so far: one person has
judged thirty of our 63 levels, and what we take from *Sinking Star* is our own reading of 225
puzzles and their solutions. Add to this file when the owner judges a level, and keep what they
said apart from what we concluded.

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
6. **A new idea before exact movement.** "Building a puzzle around a unique mechanic/novel idea is better
   than building it around highly specific movement." New 50 was hard "in a bit of an artificial way as it
   just feels like it needs finnicky movement", and not "about figuring out a unique mechanic".
7. **Introduce what is not intuitive.** A mechanic nobody would guess, like the raft of New 46, needs an easy
   level of its own first. And a level that only introduces one, like New 41 and 44, needs a sequence
   after it that goes deeper each time. For the demo this is a strict rule: "every single mechanic we see in
   it will need a pretty easy introductory level for it". Its first list was "much too hard": New 46 had
   "no build up to it so its too hard in this context". New 47 and 48 are its hardest levels now, and New 73 and 67
   lead up to them.
8. **Keep the way out short.** A gate can lie on the goal itself, so a level needs no
   corridor in front of the goal. The owner had 27 levels changed for that.

## What the owner has said about our levels

- **Great:** New 11, the Thief on crumbling floor. New 12, the Bard with rocks and walls. New 15,
  linked rocks and portals.
- **Decent, "a bit simpler than the rest":** New 13, portals that turn a push. New 9 was the best
  of the first ten.
- **The eighth set, best first (2026-12-31):**
  - New 47, "Great. Super minimal setup that uses every item more than once in interesting ways."
  - New 48, very good: "uses every item more than once in slightly different ways", around one clear mechanic.
  - New 43, very good: a very clear idea with some nuance. "I really like that it enables many situations where you
    can get right next to the exit but not actually get to it if the setup is not right."
  - New 49, good, and lower only because it is so close to New 47.
  - New 45, good, but "the rock should have at least one more use to truly make the puzzle shine."
  - New 46, good, but the raft is "extremely unintuitive" for somebody who has never seen it.
  - New 44, like New 41 and a bit harder. Both introduce a mechanic, and need more levels after them.
  - New 41, "an okay easy puzzle": very simple, but the mechanic is the only way through.
  - New 50, "not bad", but hard through finicky movement.
  - New 40, "too simple and obvious, almost not a puzzle."
  - New 42 was not judged. A hero could stand on a mirror in the water there, which was a bug. It has a new
    board since.
  - New 51 is "in the bottom third, its too easy and obvious."
- **"About as hard as levels should be for now":** New 21 to 25.
- **Obvious:** New 6, 7, 8 and 10. New 1 to 5 were "an okay start", with ideas not explored enough.
- **Too tight:** "a lot of them feel a bit cramped", after the first twenty.

New 14, 16 to 20, 26 to 39, 42 and 52 to 84 have no verdict yet, so they are no examples to copy.
[level-sets.md](level-sets.md) has the numbers for all of them.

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

**Aim at 60 to 110** (our reading: the great levels have 64, 94 and 116). Levels below
35 are for showing something new. The hardest campaign levels have about 65 to 75, and
half of them have less than 30. Well above 130 is harder than what the owner wants
for now. When the owner asks for easy, medium and hard, we take 30 to 45, 45 to 80 and 80 to
100, and nothing the owner said speaks for or against that yet.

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
whether a level is any good. The owner's order of New 40 to 50 is not the order of the measure: the three
best have 71, 77 and 45, and New 50 with 85 is second to last. **New 51 is its worst miss:** 87, the highest of
the set, and "too easy and obvious". Our reading is that its 13 actions are one swap done over and over: fetch a
rock, bring the next one nearer. Whoever sees it once can do the rest. So read the list of actions, and
count those that repeat an earlier one as nothing. The puzzles of *Sinking Star* show how much the
measure leaves out: their middle value is 44, and some of the best ideas in them have less than 30. Differences of less
than about 10 mean nothing.

## What makes a puzzle good

**(ours)** marks what our own levels and the verdicts showed, and **(Sinking Star)** what its
puzzles showed. The names of those puzzles are short for the headings in the catalog: Hauling, Mirrors,
Water and Depth are the areas *Heroes of* and *Heroes and*, Isles is *The Mirror Isles*, Buttons is
*Mirrors and Buttons*, Endpoints is *Vertical Endpoints*, Stones is *Mirrors and Stones*, Artifacts is
*Mirrors and Artifacts*, Duplicated is *Heroes Duplicated*, Beams is *Beams Mirrorably* and Falling is
*Endpoint Falling*. Where a number has "of the 135", it was counted before the last six areas were
there.

### The idea

- **An idea is one sentence about a consequence**, not the name of a mechanic.
  "Everything near you copies your steps, so use walls to change the distance"
  is an idea. "A level with the Bard" is not. (ours)
- **In a great level the idea is at work all the time.** In New 12, 22 of the
  31 steps move a rock, and the Bard touches none of them. In New 15, a rock that nobody touches moves in
  12 of the 15 steps that move one. In New 11 every crossing destroys floor, half of all changes.
  In New 13, which the owner found simpler, a rock goes through the portals
  once in 10 pushes. If the idea appears once or twice, the rest is an ordinary
  block puzzle around it. (ours)
- **Or it is there once, and then the level is over.** Isles 9 has no push at all: the only
  question is where to stand. Hauling 10 takes 9 moves, Hauling 21 takes 12 and Mirrors 21 takes 13.
  Such a level shows one surprise before a larger one uses it. What does not work is
  the middle: one surprise inside 40 moves of something else. (Sinking Star, and our New 6 to 10)
- **Every piece has a job, and most have two.** Half of their puzzles (109 of 225) have three movable
  pieces or fewer. In 61 of the 135 a piece goes back to a cell that it had left, because it is needed there again.
  Before you add a piece, try to give one that is there a second job. The owner put New 47 and 48 first for
  exactly that, and missed it in the rock of New 45. (both)
- **Join mechanics that act on each other.** Three or four kinds of thing work when each changes
  what another does: in New 18 a lever swaps which of two locks stops the ice, and in New 19 a linked rock
  on the switch holds its twin still. A mechanic that only stands beside the
  others makes a board longer and not harder. (ours)
- **The way itself can be the whole puzzle.** 143 of the 225 have neither plates nor gates, and none of the
  49 in Stones has one. Of our 41 levels from New 11 on, 29 have a gate, and then the player knows from the
  start what has to be done: put things on plates. Without one, they also have to find out what is needed. (Sinking Star)
- **Let the player stand next to the exit and not get in.** In New 43 that happens again and again, and each
  time it shows what is still wrong with the setup. It is a very good level with 12 moves and a
  difficulty of 45. (ours)
- **Use what is dangerous as the thing that helps.** Enemies and turrets hold the Cleric up,
  a closing gate removes what is in the way, a drowned crystal is a boat. The puzzles we remember best
  turn a threat into a tool. (Sinking Star)
- **Let the right move look like a loss.** In Stones 9 to 13 the mirror is pushed into the water, where it
  goes on working. In Stones 42 and 49 it fills the last gap and is gone, just as it is not needed any more.
  Players do not try what seems to throw a tool away, so it hides in plain sight. (Sinking Star)

### The board

- **Bare rooms work, and they need not be small.** The great levels have about 15
  to 30 floor cells, two or three things to move and two or three plates. The
  difficulty comes from how the pieces interact, not from how many there are. New 21 to 25 have 46
  to 53 open cells with as few pieces, and score as well: in an open room the
  pieces themselves are the walls. (ours)
- **More room gives more ways around the idea.** Most open boards we tried had a
  short solution that skipped it, so check for that first. It also adds
  walking: the first good boards took 120 moves. Ask the search for less than
  about 85. (ours)
- **Danger can be the floor plan.** The Cleric crosses open water in a turret's line or beside
  an enemy, so the threats are a map of paths, and nothing on the board has to change (Water 2
  and 5, Mirrors 8). (Sinking Star)
- **Which way there is more room matters.** New 29 stayed as hard with a wider bank on
  the left. Another board like it lost a third when its right bank got wider, because the
  Paladin could then walk around the rock. (ours)

### What makes it hard

- **Length is not difficulty.** New 6 and New 8 are longer than New 9 and were
  obvious. About two thirds of the moves in the *Sinking Star* solutions are walking. Count actions
  instead. (both)
- **Many changes and high luck are no measure of quality.** The first great levels, New 11, 12 and 15, have 15 or 16
  changes and a luck of at least 14. But New 47 is great with 8 changes and a luck of 10, New 43 very good
  with 3 and 3, and New 9 with 5 changes beat New 6, which had 13. Do not drop a small board for these numbers
  when every piece in it works twice. (ours)
- **The solution should have to go backwards.** In New 5 and New 10, both
  obvious, no push ever takes the rocks further from the plates. In New 11 to
  15 some do, even in the shortest solution. When every push that looks like progress is progress, the
  player only has to follow it. (ours)
- **Dead ends are not needed.** New 12 has none and is great. It is hard
  because it has 779 arrangements and little that says which is closer. (ours)
- **A routine that repeats is not depth.** Some ice boards scored very well because
  both blocks had to be taken round the same seven steps. Count how often the
  same thing goes from the same cell to the same cell, and drop those boards. New 51 was such a board. (ours) A row of the same
  key can still be the reward for a setup that was hard to find: Stones 30 and 33 end with eight and ten
  presses that carry a stone all the way across. (Sinking Star)

### More than one hero

- **The heroes are pieces for each other.** In 37 of the 135 a hero is pushed, pulled,
  swapped or thrown to where they are needed. A second hero who only opens a door
  for the first makes two puzzles side by side. (Sinking Star)
- **Count the switches too.** On New 25 only five things ever
  change, and it takes 19 switches between the heroes. What matters there is where
  the two stand, which "changes" and "luck" do not see. (ours)
- **When one key moves several heroes, only what stops one of them counts.** An edge, a wall, a rock that
  does not move: that is the only way to change how far apart they are. So the walls are the tools, and two
  heroes with 28 moves are enough (Duplicated 4, 7, 8 and 10). (Sinking Star, and New 45)
- **One can lay the road for the other.** In Stones 4 to 6 one hero throws three steps into the water for
  somebody on the other side. Each has half of the work, and neither only waits. (Sinking Star)
- **A pair cannot walk side by side.** Whenever one of them steps, they are no longer
  neighbours. The Cleric can hold only the place where the other passes, so an enemy has
  to stand where it reaches her there. (ours)
- **Two heroes make far more positions than one.** Keep such boards to
  about 45 cells and two or three things to move. (ours)

### A set of levels

- **The same room for another hero.** Hauling 17 and 21 are one board, cell for cell: the
  Thief pulls a way through in 24 moves, and the Knight pushes one in 12. The player knows
  the room, so all there is to learn is the hero. (Sinking Star)
- **Two levels with the same pieces take from each other.** New 49 is good in itself, and was ranked lower
  because it is so close to New 47. A second one has to ask something new of them. (ours)
- **A harder level is an easy one with one thing changed.** That is how their areas grow. Stones 20 to 22 add
  one throw each. In Stones 4 to 7 you stand right, then press in time, then the press moves the heroes too,
  then every stone is thrown twice. Beams 9 is Beams 7 with the light still to be led there. Stones 35 has
  five nearly equal rooms on one board, and in each the way of the last one just fails. (Sinking Star)
- **Show it, use it, join it.** An easy level can show a mechanic with one surprise, a medium one use
  it where the surprise is not enough, and a hard one join it with another. An easy one has one fact that
  the player does not know, and nothing else: Stones 11, Falling 3 and Duplicated 4 take 20 to 26 moves.
  (our conclusion)
- **Let the locks differ.** In a set, have levels without any lock, with a gate on the goal and
  with an enemy gate. (our conclusion from both)

### Mirrors that look up, and grates

All of this is from making New 31 to 39, which have no verdict yet.

- **An upward mirror is a step.** Whoever stands next to it without bars above comes out on top of
  it, one layer higher, and can walk from there over anything one tile high. So a gate on the way out is
  two tiles high wherever a hero could get beside it with a mirror.
- **Two layers of ground make an upstairs that needs the bars, one makes a ledge that needs
  the step.** Do not mix both in one level: the player learns one of them at a time.
- **Bars are the door, and the mirror is the lift.** Two pairs of bars and one mirror make
  a level out of where the lift is.
- **The nearest thing in front of the mirror goes up**, and takes the place on the bars. New 32 is
  only about that.
- **Keep the high part at the back or at a side**, and have no upward mirror look away from
  the camera. What stands straight behind a mirror or under the bars cannot be seen well. Turn
  or flip the whole board then: it plays the same.
- **What stands on a crystal falls when a mirror takes the crystal away**, and a rock on top
  of another comes down onto it when that one sinks.

## Ideas to start from

From the puzzles of *Sinking Star*, all possible in our game. The boards are someone else's
work: take the ideas, and never a board. The catalog lists every puzzle by idea, with more of
them than here. Last comes whether a level of ours uses it.

| Idea | How it goes | There | Ours |
| --- | --- | --- | --- |
| Send the floor ahead | The magic mirror throws a crystal into the water first, and then the hero onto the same tile. | Isles 3, 5, 20 to 22, Mirrors 16 | New 42 |
| A causeway for the mirror | Water is filled so that the mirror can come along. The hero did not need it. | Isles 7, 8, 14 | New 33 a little |
| A chain of throws | Where one mirror puts the hero, the next one sees them, so three presses in a row cross the board. | Isles 2, Mirrors 21 | no |
| A switch from far away | A mirror throws a crystal on and off the one plate. Half of the gates open when it is pressed and half when it is not: walk, press, walk on. | Mirrors 12 | New 47 and 49 a little |
| A supply that runs out | Every use of the mirror takes one crystal out of a row, and the last has to land where it makes the way. | Mirrors 17 | no |
| Copies that become one again | There are more or fewer heroes than goals, so copies are made, and joined by standing them on one another's place. | Isles 15, 16, 23, 24 | New 30 and 37 |
| Trade from the plate | The Witch stands on the plate and swaps, and the crystal comes to lie on it in her place. | Hauling 11, 12, Water 17 | New 51 |
| A closing gate clears the way | What stands in an open gate is in the way until the gate is closed on it: a crystal, or the mirror itself, which takes some courage. | Hauling 9, Mirrors 15 | no |
| One moves the turret, the other walks in its line | The road goes along with the hero who is on it. | Water 4 | New 50 |
| Take an enemy along | Next to the Cleric an enemy keeps her and her neighbor up, so all three are pushed over the water together. | Water 9, Depth 13 | no |
| A raft | The Bard moves a crystal that has sunk, with whoever stands on it. | Water 15, 16, 21 to 23, Duplicated 1 to 3 | New 46 |
| The Bard aims | A turret turns to face the way the Bard takes it. | Water 13 | New 17 and 50 |
| Trees as steps, roots as fences | The Druid turns a crystal into a tree, which never falls. Hanging in the air it sends roots down, which close the sides of the cells below and keep an enemy off whoever walks past. | Depth 5, 6, 10, 11 | trees in New 44, roots in none |
| A gate as a lift | A gate that lifts takes up what stands in it when its plate is let go. | Buttons 3, 4, Depth 4 | New 40 and 48 |
| Fill the light | Something in a pink beam, where the beam would put the hero, makes the beam a floor. | Endpoints 4, 11 | no |
| The hero is lighter than the thing | The Druid turns a hero into a crystal, and so into something that can be pushed, stood on or sunk. | Depth 12 | no |
| One key, many heroes | Linked heroes change their distance only where something stops one of them. | Duplicated 4, 7, 8, 10, 11, 13, Artifacts 8 | New 45 |
| Build the stop first | A skipping stone goes on until something stops it, so a crystal is sunk where it should end. | Stones 40, 41 | New 41 |
| Lay the road for somebody else | One hero throws the floor ahead for another, step by step. | Stones 4 to 6 | no |
| Step off above the light | A crystal fills the pink beam while the hero is in it, so the hero comes out higher up. | Falling 4 | no |
| The light is the road | Plain mirrors lead blue light to the one push that needs it, or green light through rock. | Beams 1 to 6 | New 9 a little |
| A power from far away | The Rotator turns a lamp across the board, and its light carries the hero. | Artifacts 5, 6 | no |
| A tool under water | A mirror that has sunk still throws what lies in the water. Who stands on that stays behind. | Stones 9 to 13 | no |
| Catch it as it passes | A mirror takes a stone in the middle of its skip, and the stone goes on the way it was turned. | Stones 21, 28, 30, 33 | no |
| Ride what drifts | A lily pad carries a hero, a crystal or the mirror itself past the places where they are needed. | Stones 14, 18, 23, 45, 47 | no |
| Steer the current | Rocks and crystals that sink in a stream turn the way of a pad that comes later. | Stones 34, 38, 42, 43 | no |
| The arch takes the top off | A low arch lets only the lowest of a stack through, and the rest stays and falls. | Archways 3 to 5 | no |
| Leap over open water | In orange light the hero lands over water and leaps on, and pushes the mirror ahead. | Beams 7 to 9 | no |

The best to study as boards are the hardest that could be rated: Mirrors 6 (116), Hauling 6
(about 106), Mirrors 3 (106), Depth 4 (104) and Water 23 (98).

**In no campaign or New level yet:** robots, fences, roots, plates under water, lamps that shine up or down, the
Prism, the Crystal Magic Mirror, a mirror that has sunk or that throws a stone in mid-skip, and anything
that has to be done while something falls.

Next to ours, their puzzles are shorter and have fewer things to do. The middle values of the 56 that
`rate` could finish, and of New 11 to 39:

| | Their 56 | New 11 to 39 |
| --- | --- | --- |
| Difficulty | 44 | 70 |
| Actions | 8 | 12 |
| Moves | 34 | 40 |
| Changes | 7 | 13 |

New 40 to 51 were made to be nearer to theirs: a difficulty of 63, 8 or 9 actions, 22 moves and 7 or
8 changes in the middle. Of the 90 puzzles studied last, only four could be rated for their own idea.
Their saved solutions have 94 moves and 32 changes in the middle, against 67 and 22 for the first 135.

## How to make one

1. **Pick what it is about.** Count what the campaign and the newer levels use (`usage`), and take a
   mechanic or a pair that is rare. [Ideas to start from](#ideas-to-start-from) has some, and
   the catalog of *Sinking Star* puzzles lists many more by idea. Look at
   [level-sets.md](level-sets.md), so that it is not one that we have.
2. **Write the idea in one sentence**, as a consequence the player will discover.
3. **Decide what it needs besides.** Which piece can have two jobs? Does it need a lock at all? If
   it does, put the gate on the goal.
4. **Fix a clean outline** with room to walk in: a room, or two or three islands. Keep the shape and
   move only the pieces.
5. **Search.** Try many placements, `rate` them, and keep those with a difficulty near
   what you want, a high luck number and few shortest solutions. A person is poor at
   judging this by eye, and so is an agent.
   **Then take away what does nothing.** `needs` says which pieces and walls make no difference, also when a
   wall stands in their place. Take them out and solve again. A board with five gates, two mirrors and
   odd walls everywhere turned out to need one gate and one mirror, and that became New 47 and 49.
6. **Require the idea in the search.** Reject a board that can also be solved with
   the mechanic taken out, replaced by a wall, or with another hero. Our first piston boards scored
   very well, and the piston was only ever used as a wall. The best crumbling boards at first had crumbling
   tiles that did not matter.
7. **Read the solution** step by step as a player would. If you cannot say what
   each part has to do with the idea, drop the board.
8. **Do every check below**, then show it. Add it to [level-sets.md](level-sets.md) with its drawing
   and solution.

## Checks before the owner sees it

- **Everything is needed.** Take away each piece and each wall in turn. The
  level has to become unsolvable or clearly easier. Remove what changes nothing,
  unless its absence would leave an odd shape. `sokoban_level_tool needs` does
  this.
- **The idea is needed.** Forbid it and solve again. No solution may be left.
  `needs` does this for pieces, floors and what heroes can do. In a level with a magic mirror near
  water, look at the mirror itself: pushed in, it goes on throwing what lies in the water.
  No hero can stand on a level one, and one that looks up is a floor there.
- **Timing is not a way around it.** Where something falls more than one layer, or slides past a Thief,
  a key at the right moment can do more than `solve` knows. The same goes for a magic mirror and
  a stone that skips past it, and for a lily pad that drifts by. Play such a level by hand with slow
  time (Control).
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

[README.md](../README.md) has all of them. These have cost us a board, or make one possible. Most of
them are as in *Sinking Star* since 2026-12-30, when the owner asked for "parity with the
mechanics in the levels here". [sinking-star-checks.md](sinking-star-checks.md) says how far that goes.

**Plates and gates**

- A gate opens only while **all** the plates linked to it are pressed. The hero
  counts as a weight.
- A gate that closes destroys whatever stands in it, unless it is one that lifts: that one takes it up by a
  layer. A gate can lie on a goal, start open, or be red and open in red light.
- What stands on a grate is no load for the plate below.
- A win counts only when every hero stands on an exit and is still alive once everything has stopped moving.
  Going into a gate on the exit as it closes is a death. (the owner, 2026-12-31)

**Pushing, pulling, swapping**

- A Paladin pushes one thing. A Knight pushes a row of any length. A rock that is pushed takes one enemy
  right behind it along, without extra strength.
- A push fails when a hero steps off the pushed thing in the same moment, as heroes who move as one
  can do.
- A stack that is pushed under something low goes on with what fits, and the rest stays and falls.
- Force Push shoves heroes as well as things.
- The Thief pulls whatever is directly behind, on every step, wanted or not, another hero too. A Thief
  beside the path of something that slides can take it out of its slide.
- The Witch swaps with the nearest thing in her line, other heroes too, and pushes nothing. What comes to lie over
  water or a gap sinks or falls.
- The Bard moves everything within two tiles that can move, also two layers up and down, and other heroes. It
  counts where the Bard stands before the step. The Bard pushes nothing, and mirrors, gems, trees and lamps stay,
  except the Crystal Beam Emitter and the Crystal Magic Mirror. What goes over a gap or water that
  way is lost, and a crystal that has sunk is a raft. All of this only while the player controls the Bard
  (since 2027-01-01).
- The Druid turns heroes, enemies and turrets into crystals and back, other crystals into trees and back, and
  pushes nothing. An enemy that is turned back does not strike before the next move.
- Linked things each move if they can. When one is blocked the others still
  move, which is how the distance between them changes.
- A hero does not walk over an edge or into water, except onto a level mirror that has sunk. Anything else can
  take them there.
- A thing that falls onto a hero, an enemy or a turret kills it.

**Enemies and turrets**

- Enemies kill what stands beside them: heroes, turrets and each other. Two enemies
  that meet both die. An enemy beside a turret lives, unless the turret points at
  it: then both die. From further away the turret shoots first. An enemy gate waits
  for the turrets too, so the last two have to fall together.
- An enemy also strikes who stands on it or hangs right above it, so one in a hole carries a Cleric over that hole.
- The Cleric cannot be hurt, and stops a turret's shot for whatever is behind her.
  While something attacks her or a hero beside her, neither of them falls, and nor does a Cleric who walks as
  one with her, wherever that one is. An attack from a lower
  layer also catches her in the middle of a fall.
- A turret does not shoot a crystal, which is a shield for whoever stands behind it.
- A turret that the Bard moves turns to face the way it goes. A shove does not turn it.
- Whoever begins in the line of a turret is dead, and what a mirror brings into it is shot at once.

**Mirrors and light**

- The front of a mirror of either kind turns light, turret fire, the Witch's sight and magic
  images. The back is a wall to all of them.
- One press uses all magic mirrors, wherever the hero is. Whatever two of them see comes out of both,
  however far each is. The copies can be copied again, and those that meet become one.
- A mirror that looks up takes the nearest thing on its open side, and puts it as far up as it
  was away. Bars right above the mirror fill the first place, so stand two tiles away to
  arrive on top of them. Beams go the same way as the heroes.
- What such a mirror moves comes out lying down and falls to its feet, even on a floor. Pink light that
  goes up or down there takes it along. So it does with whoever steps onto a tile or a mirror in such
  light, drop or not, and into the void when nothing ends it. (the owner, 2026-12-31)
- A level mirror, plain, magic or crystal, breaks under a hero, on land and in water. On land the hero comes
  down in its place, in water they are lost. A mirror that looks up or down holds a hero. (the owner, 2026-12-31)
- A magic mirror that is pushed into water goes on working for what lies in the water with it. Something
  pushed onto it breaks it and sinks.
- A mirror throws only what it sees. Who stands on top of that stays behind and falls, into the water if a
  crystal in the water was thrown, unless a second mirror one layer up throws them too.
- A mirror takes a skipping stone in the middle of its skip, and the stone skips on the way the glass turned
  it. So a press at the right moment is a move of its own, and `solve` does not know it.
- A Crystal Magic Mirror can be thrown by other magic mirrors that see its back, and light on its back acts on
  it as on a crystal. Its own glass works like that of any magic mirror. Two that look into each other's glass
  see nobody, and light that its glass turns does nothing to it.
- Orange light carries over open water: a leap may end there, and heroes, enemies, crystals and turrets hang
  over it as long as the light shines. It does not hold over a gap or a hole.
- Who is inside rock when green light goes out lives, and waits there for the light.
- A lamp can also shine up or down. The Prism is a power that changes the color of the lamp in front: red, green,
  yellow, orange and red again.
- Beams are on only when the level has at least one gem receiver and every
  receiver holds a gem. They act on organic things only: heroes, enemies, crystals, turrets,
  and a Crystal Magic Mirror from its back. Rocks, other mirrors and gems ignore them.

**Floors**

- A thing pushed over an edge falls and is lost, in a gap inside the board too.
- Crumbling floor breaks when anything leaves it, not only the hero. Nobody can push a rock off it, as
  they would step into the hole. Pulling it off works.
- The cell under a grate is a place to stand, to push into and to hide in from an enemy above.
- A tree needs nothing under it, cannot be moved, and can be stood on. With no ground right under it, it sends
  roots down to the ground, which close the four sides of every cell on the way.
- A lily pad is a floor on the water, level with the shore. Heroes walk onto it, things are pushed onto it and
  off it, and mirrors see who rides. Nobody pushes the pad: the wake of a stone, a stone that lands on it and a
  current do, a tile in 0.8 seconds, and it never leaves the water.
- An elevator goes when somebody on it presses Activate.

**The rest**

- A wardrobe changes a hero that goes in at one end and out at the other. Who
  turns back in it stays the same. Its sides are closed to heroes, but rocks can be
  pushed and pulled through it any way, and may stand in it.
- Pistons that share a plate fire one after the other, row by row, and each looks at
  the plate again. Ice slides a cell at a time, and what it does to a plate on the way
  counts before it slides on.
- A hero who comes out of a portal cannot push what stands right there.
- Something falls a layer at a time, and a key that is pressed meanwhile goes between two layers. So the Druid
  can stop a crystal as a tree while it falls past, and the Witch can swap in her own fall.

The Maker has a small board for most of the newer rules. Their names begin with Test.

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
light. Not tried yet: downward mirrors as the main thing, upward pistons, and the pink beam on a
fall.

Tried for the eleventh set: a Paladin with a crystal, a plate and pink light that goes up. Hardly any board could be
solved, since the first one in the light takes the only place at its end. The Bard can, because the crystal
moves out of the way with every step. A hero who starts under the upper floor cannot be seen: start in the open.

Tried for the eighth set: trees above a Paladin and a Druid in a room with plates, where the levels ended in
four ways; two magic mirrors for two crystals, the same; a switch thrown on and off from far away with gates
that open in turns, which was very hard (94) and needed a room full of odd walls; an enemy as a boat for a
Knight and a Cleric, which works (57, 30 moves) and waits for another set. A search in the open sea with a
Cleric and a turret does not end, since she can fly on for ever: put a rim around the water.

The Bard was tried on boards with gaps while things still floated over them. That is
over since 2026-12-29, so such boards are open again.
