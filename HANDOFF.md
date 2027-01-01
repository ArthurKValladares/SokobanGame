# Sokoban 3D handoff

Updated 2027-01-01. This file describes current operating guidance, implementation
contracts and known limitations. [README.md](README.md) covers player controls,
authoring formats, supported commands and packaging.

## Current status

Sokoban 3D is a C++20, SDL3, Vulkan 1.3 project. Runtime content is declared by
`assets/manifest.json`, staged by `sokoban_content`, and validated against
`content.index` at startup.

Gameplay includes nine puzzle hero types, pushable mirrors of two kinds and hero copies, linked movable
objects, trees, portals, buttons, persistent levers, rotators, lock plates, elevators, minecarts,
lecterns, and beams of light from pushable emitters, which act on everything organic: heroes,
enemies, crystals, turrets and magic mirrors in crystal. Green allows terrain phasing, and who is in
terrain when it goes out is stuck but lives; each orange beam doubles the step
distance and holds its unit up over water, and pink-purple beams teleport toward their endpoints. Falls take time, and heroes can
act during one. Gameplay and solution replay share the production action planner.
Developer builds expose transactional puzzle, asset and animation editors, live tuning,
shader reload, profiling and source watching.

The Maker is the player-facing editor for puzzle and overworld drafts, opened
with Make on the title screen. Its storage and rules are in The Maker below.

The demo is a package with a list of levels instead of an overworld, which asks for an
opinion after each. Its levels are chosen in the developer tools' Demo tab and
`tools/build_demo.ps1` makes the ZIP. See [docs/demo.md](docs/demo.md).

The player UI shapes UTF-8 with HarfBuzz and SheenBidi, uses FreeType coverage
for small text and analytic outlines for large text, and supports inline vector
and texture icons. See [docs/text-rendering.md](docs/text-rendering.md).

Text a player reads comes from a registry and is read in the active language
with `tr()`. English is compiled in; other languages are files under
`assets/localization/`. The game and the Maker are converted, and a draft
Brazilian Portuguese file covers both and the shipped campaign's lecterns.
Campaign, puzzle and mood names stay as their author wrote them. See
Localization contracts below.

CTest is the source of truth for suite availability: use
`ctest --preset dev --show-only`. SDK-free builds omit renderer/device suites;
the package gate is Windows-only. Keep counts out of scripts and operating
instructions.

See Current validation and limitations below for the latest local baseline.
Real-device, display, controller, signing, upgrade and uninstall acceptance
remains release-signoff work in
[packaging/ReleaseValidation.md](packaging/ReleaseValidation.md).

## Where things are

Most of the larger classes have a file for each topic. A new function goes to
the file of its topic, not to the one with the class's name.

| What | Files in `src/engine` |
| --- | --- |
| The rules, one step at a time | `Rules.cpp`, `StateUnits.hpp`, `StateDelta.cpp`, `Beams.cpp` |
| From an input to an action | `GameplaySession`, `ActionPlan`, `ActionScheduler`, `Reservation` |
| What an action looks and sounds like | `GameplayPresentation*.cpp`, `PresentationTransactionBuilder`, `SoundCues.hpp`, `*Audio.cpp` |
| A frame to draw | `RenderFrameBuilder.cpp` (game), `RenderFrameBuilderEditor.cpp` (editors), `render/IsoScene*.cpp` (faces, camera, picking, effects) |
| Drawing it | `render/VulkanRenderer*.cpp`, `render/SceneRecording*.cpp`, `render/VulkanPostTargets` |
| Board files | `PuzzleText.cpp` (lines and rows), `PuzzleRecords` (one table of `@` records), `PuzzleChecks.cpp`, `PuzzleUpgrades.cpp` |
| Saved games and recordings | `JsonFields.hpp` (how a format is described), `GameStateJson.hpp`, `PlayerProfileCodec.cpp`, `Solution.cpp`, `SaveStore` |
| Editing a board | `PuzzleEditor*.cpp`, `AuthoredRecords.hpp`, `EditorParts` |
| The Maker | `MakerSession*.cpp` (what a click does), `MakerController*.cpp` (drafts, playtests, viewport), `ui/MakerView*.cpp` (panels) |
| The application | `Application*.cpp`: startup, frames, UI, campaign, Maker host, evidence, routes, performance |
| The demo | `DemoList`, `DemoCampaign`, `DemoOpinions`, `DemoMode`, `ApplicationDemo.cpp`, `ui/DemoScreen` |
| Developer windows | `ApplicationTools*.cpp`, `PuzzleEditorDebugUi*.cpp`, `*DebugUi.cpp`, `DebugUiWidgets.hpp` |
| Packaged content | `ContentInventory.cpp`, `ContentStage.cpp`, `ContentPackage.cpp`, `GltfContent.cpp`, `AssetPublication.cpp` |

What makes a good level, for whoever makes or changes a puzzle:
[docs/level-design.md](docs/level-design.md). It has the owner's rules, what the
test levels taught us and the checks to do first. Read it before touching a
board, and add to it when the owner judges one.
[docs/level-sets.md](docs/level-sets.md) has every level made so far with its drawing,
its solution, its numbers and the owner's verdict.
[docs/level-tools.md](docs/level-tools.md) has the tools for it: drawing a board
as text, checking, playing, solving and photographing it, and adding it to the
Maker, all from a terminal.
[docs/sinking-star-checks.md](docs/sinking-star-checks.md) says how to open a saved
puzzle of *Order of the Sinking Star* in our game and how to check our rules against
its recorded moves. Use it after every change to a rule.
[docs/level-decorating.md](docs/level-decorating.md) says how a level is dressed:
where walls, fences, plants and patches of ground may go. Read it before
decorating one. `tools/dress_level.py` does the first version.

Small helpers that several of them share: `Math.hpp` (vectors, curves, angles,
`cellPoint`), `Geometry.hpp`, `Lookup.hpp` (`contains`, `findIn`),
`Paths.hpp`, `JsonValues.hpp`, `Stopwatch.hpp`, `LinkColors.hpp` and
`render/KeyedRandom.hpp`. Look there before writing one again.

- A new `@` record of board files is a row of `recordTable` in
  `PuzzleRecords.cpp` with a function to read it and one to write it, and its
  cells in `authored::moveCells`.
- A family of joined walls is four contiguous types in the order of
  `JoinedWall`, a row in each table of `TileTypes.hpp` that its
  `static_assert`s ask for, and its models' names in `joinedWallModelNames`.
- Names of `CpuProfileScope` are kept as views: use string literals.
- Developer-only `.cpp` files are compiled only when the developer tools are
  on (see `CMakeLists.txt`), so they need no `#if SOKOBAN_ENABLE_DEBUG_UI`.

## Current validation and limitations

- Graphics quality settings, power saving and a light first launch, 2027-01-01, at the
  owner's asking, after a demo player's laptop fans went wild on the first launch. The
  rules are under Graphics quality contracts.
  - At High the pictures of puzzles 6 and 16 are the same as before, pixel for pixel. The
    lower qualities were looked at on puzzles 7 and 16 and in the overworld. The owner has
    not judged them yet.
  - `ctest --preset dev` and `dev-fast`: only `sunken_object_shorelines` fails, as before.
    Validation reported nothing while shadow maps were replaced with bloom and shadows off.
    The demo's 56 levels were solved in the packaged game.
  - At rest the game drew an exact 30 frames a second, and a key put into SDL's queue was
    handled within 3 ms. Not tried: a computer with an integrated GPU only, a gamepad, and
    the preset values on anything but the owner's laptop.
- Demo performance, 2026-12-31. In a Release replay of Clear the Row and
  The Raft (three measured runs per build, alternating order, 2880 × 1800
  with 4× MSAA on a laptop RTX 4060), the median GPU frame on The Raft fell
  from 58.8 to 25.3 ms. Weather fell from 40.1 to 3.3 ms. The scene and
  atmosphere took longer on that board. Clear the Row stayed within the
  comparison threshold. Keep the weather bit masks in the uniform block and
  index them there. Passing a mask to a shader function copied all 32
  vectors for one bit. The overworld asset test now supplies the paint of
  each visible screen as the game does. Only `sunken_object_shorelines`
  still fails in Debug, with the same measurements as on December 24.
- The mechanics of *Order of the Sinking Star*, 2026-12-29, at the owner's
  asking: what worked differently here was changed to work as there, and what
  was missing was added. The list is in
  [docs/sinking-star-checks.md](docs/sinking-star-checks.md) and the
  contracts are under Gameplay and input contracts. The source is what a wiki
  recorded of 135 puzzles, and nobody has compared the two games side by side.
  - The tools for that comparison are in `tools/sinking_star`, with the tests `sinking_star_compare`
    and `sinking_star_play`, and the guide is [docs/sinking-star-checks.md](docs/sinking-star-checks.md).
  - New suite `sinking_star_rules`. Played with the saved solutions, 10,337 of
    10,397 moves leave the same board. All 135 puzzles are solved, 123 of them
    with every key at rest (48 before) and 12 with keys at the right moment.
  - What had been in the way of ten of those 12, changed later the same day: nobody
    could act on what was falling, a Druid did not reach along pink light, and a
    gate that lifts did not send anyone along it. A turret that a Bard leads
    turns to face the way it goes, which broke New 17 "Crossfire".
  - The same evening the owner corrected three things from pictures of that game.
    An enemy strikes a hero right above it too, so a Cleric floats over an enemy
    in a hole (the "quick second push" that stood here for some hours was a
    wrong reading of that and is gone). A tree sends roots down that close the
    cells under it, and that, not a pause before the blow, is why heroes there
    walk past enemies. And a gate has to be open before a swap to let an image
    through. All 79 levels were searched again, some large ones not to the end:
    none of the three breaks one.
  - The gate now lies on the goal in 27 levels, New 12 and New 17 have repaired
    boards, and New 16 is played with a Crystal Beam Emitter. The Test levels
    in the Maker are small boards to try each new rule by hand.
  - The two faults that the study of those puzzles had found are fixed: a
    crystal that the Witch swapped to where she floated stayed standing on the
    water, and a hero with a load could not push a block with a load. A third
    came up on the way: whoever stepped onto a head in the same moment as its
    owner walked off was carried along, depending on the order of the units.
  - 19 campaign solutions were recorded again, because falls take time and the
    elevator needs Activate. In puzzle 40 one rock was moved, from (7,11,2) to
    (13,6,2), because the old board can no longer be solved. The owner has not
    seen that yet. All 30 campaign levels have a solution that plays.
  - In the Maker, New 12 "In Step" and New 16 "By Lamplight" could not be solved
    for some hours. New 12 has a repaired board now and New 16 a Crystal Beam
    Emitter, which follows the Bard. All levels of the Maker named New can be
    solved. The old solution of New 25 "Under Fire" fails under the new rules,
    and it has a new one of 67 moves.
  - Looked at on a screen: the tree (still a pine that day; it has its own model with roots now), the
    lamp that shines up (the usual lamp, laid on its back) and a gate over an
    End. Not yet: a raft with its load, falls layer by layer, and running. The
    gamepad defaults for the three time actions are a guess. Only the developer
    editor can set the `enemyArea` of a gate, not the Maker.
  - Built and tested with MSVC on Windows and with Clang on Linux. Of the
    suites only `sunken_object_shorelines` fails, as it did before.
- Nine test levels with vertical mirrors and grates, 2026-12-29, at the owner's
  asking: New 31 to 39, which only the Maker has. What we learned is in
  [docs/level-design.md](docs/level-design.md), and the ideas and drawings are in
  [docs/level-sets.md](docs/level-sets.md). The owner
  has not judged them yet. They play no upward piston and no pink beam.
  - Two faults of the rules came up on the way and were fixed the same day, at
    the owner's word: a unit that stood on another stayed in the air when a
    mirror took the lower one away, and when the lower one sank. The cause of
    the second was that a sunken body still counted as something to land on one
    cell above its own, so a hero or a rock that came off a ledge onto a sunken
    rock floated too. The load of a pushed enemy and of a hero that turns to
    crystal over a gap had the same fault. An End on a rock that sinks is now in
    the cell of that rock (`endCell`). Every recorded solution of the campaign
    and of New 1 to 39 still solves its level, and the shortest solutions that
    the solver finds are as long as before.
  - `tools/dress_level.py` leaves grates bare.
- Vertical mirrors and grate flooring, 2026-12-28, at the owner's asking.
  Four mirrors that turn light, and for the magic two also organic units,
  between a side and straight up or down, and a floor of bars that reflections
  pass through. The contracts are under Gameplay and input contracts, the
  authoring in README.md, and `docs/examples/vertical_mirrors.scr` is the small
  board for both. `sunken_object_shorelines` failed before this and still does;
  every other suite passed. The owner approved the rules and the look, asked for
  no arrow on the mirrors that look down, and wants every back plainly different
  from the glass. No campaign level uses any of these yet.
- Beam powers up and down, 2026-12-28, at the owner's asking: light acts on
  falls and on what an elevator or a piston raises. The owner corrected the
  first version the same day: a level beam acts on a fall too, in the one tile
  where the fall crosses it; pink teleports every movement along the beam,
  slides, belts and falls included; and a lit red unit that stands on a locked
  gate unlocks it. README.md has the rules under the beam powers and the
  contract is under Gameplay and input contracts. Tests are in `beams`,
  `pistons` and `presentation`, and `docs/examples/vertical_beams.scr` and
  `upward_piston.scr` are small boards for them.
- The upward piston (`TileType::PistonUp`), 2026-12-28, at the owner's asking.
  Its models come from `tools/make_piston_models.py`. The owner has not judged
  the look yet, and no campaign level uses it.
- Review of the whole codebase, 2026-12-24, at the owner's asking: simpler
  and faster code that plays, draws, sounds and saves as before. About 18,000
  lines fewer. **Where things are**, above, says which file has what now.
  - Rewritten: the rules and the action planner, the frame builders, puzzle
    loading and saving, saved games and recorded solutions, the puzzle editor,
    the options menu and the developer windows. Split by topic: the
    application, the renderer's recorder, the Maker's view, controller and
    session, and the content pipeline.
  - Compared with the code before it, by programs that ran both: 6.8 million
    random moves, 61,247 frames of 306 boards, 200,000 puzzle files, 780,000
    damaged saves, random sessions in the editor, the Maker and the editor's
    window, the 2,490 packaged files, and captures of 32 scenes and every
    puzzle, which are the same to the pixel.
  - Old faults fixed on the way: autosave failed on boards with the newer
    walls; overworld files with Windows line ends were refused; a new layer
    could get the wrong size; a ladder was accepted without ground; deleting
    a layer selected another flag; the Druid's button had the wrong picture;
    quitting played the wrong sound; and the game could fail to start when the
    list of Vulkan extensions changed while it was read (`vulkanList`).
  - Known differences, all small: a puzzle that could not be read back is
    refused when it is saved; link colors and names are checked when a puzzle
    is loaded; the oldest water ripples give way when there are too many, not
    the newest; keyboard focus starts on the left button of a row with - and
    +.
  - Speed, in ten recorded puzzles played three times by each build
    (`run_performance_benchmarks.py`, AB/BA, RelWithDebInfo): building a frame
    takes 0.62 ms where it took 1.22, preparing the scene 0.20 where it took
    0.26. The graphics card's time did not change (22.3 and 22.6 ms), and it
    sets the frame rate on this machine. Writing a save with 2,000 undo steps
    takes 4 ms where it took 63.
  - Settings are written with shorter numbers (0.1, not 0.10000000149), so the
    benchmark tools say `route_settings_fingerprint` differs between a build
    from before this review and one from after it.
  Validated on Windows: the `dev-all`, `dev-fast` and `release` builds; the
  Clang front end on every source and header with the CI's warnings; the 32
  captures in a Debug build under Vulkan validation; and `ctest --preset dev`,
  where only `sunken_object_shorelines` fails, as it did before this (foam
  brightens the exposed crown of a stone by one step of 255 where the test
  wants less). `python_regressions` reached its limit of 60 seconds with the
  other tests beside it and has 120 now. Not run: the Linux presets, and
  playing by hand.
- Open gates fill with water, 2026-12-25, at the owner's asking. A gate with
  water beside it, directly or through the gates next to it, is water while it
  is open, in how it looks and in how it plays: heroes drown in it, rocks sink
  and make a way across, and a sunken rock holds it open. The bed put under the
  water of puzzle 60 had left its open gates as dry pits. The editors still
  draw a start-open gate as a faded cube over the bed.
- Rules for decorating levels, 2026-12-27, at the owner's asking, in
  [docs/level-decorating.md](docs/level-decorating.md). The owner had found low
  walls in the middle of puzzle 22.
  - `looseWallDecorations` (`WallDecorations.cpp`) finds each decoration that looks
    like a wall where a hero can walk: over floor, down from a ledge, or over a
    channel that something can sink in. `sokoban_level_tool check` reports
    them, and the suite `level_tool` fails if a campaign level has one. A new
    style of decoration that looks like a wall has to be named in `looksLikeWall`
    (`TileDecorations.hpp`).
  - Taken out: 17 pieces of puzzle 22, 6 of puzzle 10, 5 each of puzzles 12 and 40,
    2 of puzzle 3. Four more lost a side. The first version of the check, a day
    earlier, missed those along ledges and channels.
  - `sokoban_level_tool play BOARD MOVES --crossings` lists what is crossed. No
    piece stands on such a line in the 85 recordings that it can play. It cannot
    play that of puzzle 21, which needs a step at the right moment.
  - `tools/dress_level.py` dresses a level from a table of 22 themes. The levels
    New 1 to 30, which only the Maker has, were dressed with it. All 30 recorded
    solutions print the same boards after every key as before. The owner has not
    judged the looks yet.
  - `ctest --preset dev`: only `sunken_object_shorelines` fails, as in the entry
    above. Seven other tests ran into their time limits while the game took
    pictures beside them, and passed when run again without that.
- Tools for making levels from a terminal, 2026-12-26, at the owner's asking,
  for agents above all. [docs/level-tools.md](docs/level-tools.md) describes
  them and says where their code is.
  - Every campaign level was drawn as text and read back, and its recorded
    solution still solves the result with the same final state. The suite
    `level_tool` repeats that.
  - The estimate of what is hidden was compared with pictures of the game: it
    finds the plate behind a portal in an early New 13, of which one pixel
    showed, and nothing in the 30 campaign levels or New 1 to 15. The closest is
    a rock in puzzle 22 with 27% in sight; the pictures say 35 to 40%.
  - A tile that a new mechanic needs more than a color for (a direction, a
    list of layers) needs a word in `parseThing` and `settingsOf` of
    `BoardSketch.cpp`, or drawings lose it.
  - The solver (`BoardSolver`, 2026-12-26, with the owner's consent after an
    older one was removed on 2026-11-12) is for whoever designs levels. It and
    `LevelTool` are the library `sokoban_level_tools`, which the game must not
    link. A move is `rules::scopedStep`, `activate` or `handleGem`, or
    `GameplayLoop::update` when something goes on moving. Only steps over plain
    ground are made without the rules (`BoardMover::plainStep`), and a new kind
    of thing that notices a hero from afar has to be named there. `GameState`'s
    own equality tells positions apart, so a new field counts by itself;
    `BoardMover::played` drops what cannot matter, and a new rule that reads
    where a hero looks has to be named in `headingsMatterOn`. The suite
    `board_solver` checks all three. `BoardPositions` packs a position into about
    fifty bytes. Beyond the limit a second search goes for what is new first
    (`Frontier`), whose solutions may not be the shortest. All campaign levels
    without robots are solved, except puzzle 21, which needs a step at the right
    moment. The answers agree with the older solver's for New 1 to 15.
  - `BoardDifficulty`, 2026-12-27, says how hard a board is for a person, and
    `sokoban_level_tool rank` puts the Maker's levels in order. It counts the actions
    of the player and not the keys. What an action is, `Positions::Step` and
    `takenAlong` say. The scale is set so that New 21 to 25 have 100 on average, as
    the owner called them about as hard as levels should be for now; whoever changes a
    part has to set `asHardAsLevelsShouldBe` again. See
    [docs/level-design.md](docs/level-design.md#how-hard-is-it).
- Weather, 2026-12-25, at the owner's asking: fifteen kinds, chosen for each
  level under **Level > Weather** in the Maker, built after three rounds of
  mockups. Fifteen campaign puzzles have one, each kind once: rain 16, storm
  39, sun shower 24, snow 15, blizzard 22, aurora 7, leaves 38, petals 72,
  gusts 60, sandstorm 4, heat 30, ash 10, fog 6, fireflies 23, sun breaks 31.
  The other puzzles and the overworld have none. The owner's rules for its look: part
  of the world and not laid over the screen, quiet splashes, sparkles and
  seeds, no snow added to the ground, no drawn wind lines, gusts the
  subtlest. On an RTX 4060 laptop at 1280 by 720 it took 0.8 to 1.8 ms of GPU
  time at full intensity, in a Debug build under validation (`GPU weather` in
  the metrics). Looked at in captures of all fifteen on campaign puzzles, of
  the overworld with rain, and of the Maker's panel; not played by hand.
- Twelve biomes for the background islands, 2026-12-22, at the owner's
  asking: islands that suit the biomes the levels have now, chosen for each
  level under **Level > Islands** in the Maker. See **Island biomes** in
  `docs/stylized-rendering.md` for what each looks like, and Renderer
  contracts below for how it works.
  - 192 new models, 40 MB, built by `tools/make_background_island_biomes.py`
    with Blender 5.3 from the woodland kit's script. That script builds the
    same sixteen woodland models as before its changes, byte for byte on the
    same number of threads (`-t 4`).
  - 24 puzzles say their biome: snow 7, 12, 15; frozen 22; highland 3, 6, 39,
    60; desert 4, 30; canyon 8; volcanic 10, 40; beach 2, 21; bog 16; jungle
    17, 23, 24; marble 11, 32; meadow 31, 72; autumn 38. Puzzles 1, 28, 29,
    37 and 49 have no theme and keep the woodland islands; 0 is Grounded.
    Ten of the 24 (3, 7, 11, 12, 17, 21, 30, 38, 40, 60) fill their view and
    show no island: the setting waits for a change to their framing.
  - The lava of the volcanic islands was made brighter after the mockups, at
    the owner's asking: it glows, runs over the columns' edges and shows
    through the haze.
  Validated on Windows: the `dev-all` build, `check_pbr_art_pass.py`, and
  `ctest --preset dev`, where only `background_island_bake` fails, on the
  Windows line endings it has failed on since before this. `solution_route`
  failed in one run of the suite out of two and passed both times on its own
  or with the Vulkan tests; its output was not kept.
  `--bake-background-islands` rewrote no puzzle. Looked at in captures of the
  14 themed puzzles that show islands and four woodland ones, and in `--maker-wiring`'s
  `level-properties.png`, with autumn tried on puzzle 31; not in the running
  Maker, and there is no capture of an overworld screen with a biome.
- Zoom between whole tiles, 2026-12-22, at the owner's asking. Zoom Size in
  the Maker's Camera panel stops at tenths of a tile (`setFramedTiles`; it was
  halves), and - and + go to the whole tile below or above
  (`previousWholeTile`, `nextWholeTile`) where they used to keep the fraction.
  Looked at in `--maker-wiring`'s `camera-panel-zoom.png`, not in the running
  Maker.
- Water gets darker with depth, 2026-12-22, at the owner's asking, for the way
  light fades in the sea and for a sense of depth. The bed fades first and
  the water's own colour after it; the colours the water does not have go
  soonest. See Water depth contracts under Renderer contracts.
  - The beds of levels are flat, one block down, so how far a point is from
    the shore stands in for the slope of a real bed.
  - A Depth slider sits under Clarity in the Maker's Level Properties, and
    `@waterlook` may carry a `depth`. The usual one is 0.6
    (`BoardWater::defaultDepth`); 0 is the look before this. No campaign
    board says its own yet, so none of their files changed.
  - Puzzles 60 and 21 drew with the old and the new water shader in turn, three
    times each: no difference beyond the noise (another program was using
    the GPU, so the times themselves are not comparable with other entries).
  - Measuring the shore takes nothing from the heap (`OffshoreWindow`), as
    `scene_preparation_allocations` requires of building a frame.
  Looked at in 1280 by 720 captures, and the slider in `--maker-wiring`'s
  `level-properties-water.png`, not in the running Maker.
- Quieter water, 2026-12-22, at the owner's asking: it drew too much
  attention. The ten water puzzles have about a third less clarity (0.29 to
  0.42 now) and a slightly greyer tint, which takes the contrast out of the
  bed. For all water, the opacity of the ripples went from 0.22 to 0.13 and
  of the finer second set from 0.08 to 0.05, and of the lines between water
  tiles from 0.12 to 0.085 (`WaterConfig.hpp`); at a lower clarity they stood
  out more. Clearer water with fainter ripples was tried and was busier.
- The ten puzzles with water dressed, 2026-12-22, at the owner's asking. The
  owner put ground under the water in the Maker's copies; the campaign boards
  now have it, and each has a second ground splat, `Bed`, painted on the
  cells that water is seen through, with its own mask
  (`GroundSplatMapPuzzle<N>Bed`), underwater pieces and a `@waterlook`.
  - 7, 11, 12, 21 and 60 keep the land they had. 0 (flower meadow), 3
    (highland lake), 17 (sunken shrine), 38 (autumn riverbank) and 40
    (volcanic hot springs) got their whole look: ground textures and masks,
    ground body and tint, edge decorations, fences or walls, and a mood.
  - The layouts are the same puzzles. 17, 21, 38, 40 and 60 grew on the left
    and the top, so the cells in the winning states of their recordings moved
    along; the inputs are untouched and all 30 recordings still win.
  - No piece stands in a channel one cell wide, where a rock is pushed in to
    make a way across.
  - `water.frag.glsl`: the ripples' lens bends less where the ripple field is
    all but flat (`gentlestLens`). It used to take a full step along any
    slope, however small, which tore the bed of clear water into streaks. It
    changes the look of all water a little.
  - Drawing them costs more. The two largest, 60 and 21, take 6.5 and 6.7 ms
    of GPU time a frame where they took 5.0 (1280 by 720, 4x MSAA, RTX 4060
    laptop, each measured alone), with 0.8 and 0.9 million triangles.
  Looked at in 1280 by 720 captures only.
- Resize Board from any side, 2026-12-22, at the owner's asking. The width
  has Left, Both and Right under it and the height Top, Both and Bottom; Both
  changes the two sides together, so the size steps by two. The panel opens
  on Right and Bottom, which is what it always did.
  - The choice applies to the whole difference from the board's present
    size: picking another side moves the blue or red cells there.
  - The ImGui editor's Resize button still works from the right and bottom.
    Painting past any edge there grows the board already.
  - All suites pass except `background_island_bake`, which fails on Windows
    line endings as before. `--maker-wiring` writes `resize-*.png` with the
    panel in both languages and the preview on every side.
- A zoom per level in place of the decorative block, 2026-12-22, at the
  owner's asking. The decorative block existed to put scenery around a level
  without zooming it out; now the level says what it is framed at (`@zoom`,
  see Persistence and authoring contracts) and anything can stand around it.
  - The Maker's camera panel sets it (slider, Automatic, Fixed, Fit to
    Selection), and Frame Board returns to it. The ImGui editor's Camera
    section has a checkbox and a slider for the same.
  - The six campaign puzzles that had decorative blocks (0, 3, 7, 11, 12 and
    17) have ground there now and a `@zoom` with the frame they had. Older
    Maker drafts and campaigns are converted the same way when read.
  - Ground is solid where a decorative block was not. It matters only in
    puzzle 0, whose raised rim heroes could walk through and drown behind;
    they now bump into it. The solutions replay as before; only the
    `puzzle-digest` lines of those six recordings changed.
  - The beds of lakes in those puzzles now wear the level's own ground paint
    where they had flat blocks, which shows faintly through the water.
  All 30 puzzles captured at 1280 by 720 before and after: 24 are the same to
  the pixel, and the six above keep their framing. The camera panel was looked
  at in English and Portuguese (`sokoban_preview_rendering_tests
  --maker-wiring <dir>` writes `camera-panel*.png`), not in the running Maker.
  At the smallest window (640 by 480) its text shrinks to about two thirds.
  All tests pass on MSVC but `background_island_bake`, which fails as before
  on line endings. `puzzle_editor_debug_ui` passes again: its counts of
  terrain icons and directional brushes predated the newer walls and fences.
- Rock type and tint per tile, 2026-12-23, at the owner's asking: chosen in
  the Maker's tile menu while placing, not per level. A tile's rock is an
  optional `rock` on `Puzzle::GroundPaint` (`body` and `rock` in
  `@groundpaint`, whose `splat` is then optional). `Puzzle::groundRockAt` is
  the one resolver: the tile's own, else its splat map's, else Classic. The
  editor stores a tile's rock only where it differs from its map's, so boards
  that never choose are written and drawn as before; the 20 themed boards
  captured the same to the pixel. Until a rock is chosen the brush follows
  the board; the choice lasts across overworld screens and ends when another
  board loads. Assigning or removing a splat map keeps each tile's rock, and
  a copied area carries it to boards of another rock. The Maker's Ground Paint
  panel no longer has the per-map Rock and Rock Color. The menu's pictures
  (`custom/thumbnails/rock_*.png`) are neutral cut-outs written by
  `tools/make_ground_bodies.py` and tinted when drawn. Tiles of one set but
  different tints join as one rock, with the colour changing at the tile edge.
  Tiles of different sets, or of a set and the kit, used to leave a crack
  that showed the sky; `groundBodyMet` now keeps their shared edge flush.
  All 169 tests pass on MSVC. Seen in captures, not in the running Maker.
- Undersides and buried pieces, 2026-12-31, at the owner's asking. Only rock
  on the lowest layer of a board that has rock or a wall hangs a ragged
  underside (`groundAboveLowest`, from `lowestTerrainLayer`); rock above that
  ends level. The straight part behind a lower block stays, as it closes a gap
  to the sky, and only ground and walls count as such a block (`terrain`): a
  fern used to. A unit that is mostly inside rock (`insideTerrain`) is tested
  for its outline at the far side of its box, as the rock round it is no
  nearer than the near side.
- Four recolourable ground and cliff bodies, 2026-12-21, at the owner's
  asking: Ledges, Crags, Boulders and Earth, chosen per splat map (`body`
  and `rock` in `@groundsplat`, Rock and Rock Color in the editor). See Ground body contracts under Renderer contracts. The 20
  themed campaign boards use them, five to a set, each with its own tint;
  only their `@groundsplat` lines changed, and `--bake-background-islands`
  placed the islands of seven of them anew. The default is still the
  modelled sandstone kit, and files that do not choose a body are written
  as before. Unlike the kit, a floating body has a ragged underside but no
  loose debris under it.
- Normal and ORM maps for every lit model and surface texture,
  2026-12-20, at the owner's asking that all textures and models have
  them. An audit of `assets/manifest.json` found 150 models without maps
  and two ground layers (`GroundAutumnGrass`, `GroundAutumnRock`) without
  companions. The ground layers now have `<Name>Normal` and `<Name>Orm`
  from `tools/make_terrain_layers.py` (its `EXISTING` table: height from
  the albedo as for the other new layers; that script now compares pixels
  before writing, so a rerun no longer rewrites re-encoded files). 132
  models moved from `retained` to `generated` in `tools/pbr_art_pass.json`
  with `"preserve_factors": true`: the art pass gives them its usual UV1
  detail normal from the shared atlas, but their packed map is the new
  `custom/pbr/surface_detail_orm.png` (same cavity AO, roughness channel
  centred on 0.94, metal 1) and their authored metallic and roughness
  factors stay, the roughness divided by 0.94, so they look as authored
  plus grain. Each spec names a profile per material (`materials`) or for
  the whole model (`default_surface`); Druid and Thief use the hero
  palette regions (`palette`). Covered: pistons, plates, buttons, levers,
  beam emitters, gems and receivers, mirrors, power-ups, puzzle selectors
  (`output_name` `...Detail`, since their source already lives in
  `custom/pbr/models`), robot, the seven vendor characters, the three
  rigs, boulder and round rock, crystals, lily pad, wardrobe, edge fence,
  crumbling floor (one output shared by the slab, the shards and
  `FloorCrumble`), and all 72 tile decorations and fences. Gem
  materials get ORM but no normal. Not
  covered: the background island kit (its own vertex-colour shader samples
  no material maps), and the flat dark backing materials
  `GroundModuleRecess`, `CliffSoil_*` and `CliffBottom` of the
  Blender-owned ground and cliff modules (so `CliffWallInteriorA/B`,
  which are only backing, have none). Particles, splat maps and model
  atlases registered as textures are not surfaces and need none.
  `check_pbr_art_pass.py` passes; all Python tests pass; `ctest --preset
  dev` on MSVC: 166 of 168, with `puzzle_editor_debug_ui` and
  `background_island_bake` failing as before. Puzzles 17 and 28 captured
  with `--require-validation` and no error. Not seen on the owner's
  display, and not compared side by side with the old look.
- Water bottoms, 2026-12-22, at the owner's asking for ground textures and
  decorations made for the bed of a lake, river or sea, for water that can
  be cleared and tinted per level, and for sliders on the sun's angles.
  - Sixteen `GroundBed...` layers: rippled sand, coral rubble, seagrass,
    river stones, pondweed, leafy silt, algae stones, glacial silt,
    icebound gravel, oasis clay, mineral crust, black sand, pillow lava,
    mosaic, drowned paving, slate shingle. `tools/make_underwater_layers.py`
    paints the albedos out of the game's own hand-painted ground textures
    (the owner found a first, procedural set too geometric; only the mosaic
    is meant to be), and `tools/make_terrain_layers.py` makes the maps and
    registers them, so they are in the Ground Paint choices.
  - Eighteen decoration styles of four pieces, `TileDecoration<Style>01` to
    `04`: `tools/make_underwater_decorations.py` models them,
    `tools/paint_underwater_atlas.py` paints the one atlas they share. The
    contract is below, by the other tile decorations.
  - `@waterlook` on a board (`BoardWater`) overrides the colour and the
    clarity of `WaterConfig.hpp`; the Maker sets it in Level Properties,
    which shows the section only for a board with water. The shader shifts
    the ripple, tile border and rim colours by as much as the board moves
    the surface colour. Puzzles 12 and 21 captured with the old and the new
    shader are the same to the pixel.
  - Azimuth and tilt have sliders between their - and + in Level
    Properties. A drag is one undo step (`LevelDrag` in `MakerController`).
  The puzzles with water use it (see above). Every bed and piece was looked at in
  1280 by 720 captures of boards made for it, dry and under tinted water,
  not on the owner's display. In the default water a bed keeps about a
  quarter of its colour, so a level that wants to show one needs a
  `@waterlook`; clarity near .6 was used in the captures.
  All tests pass on MSVC but `puzzle_editor_debug_ui` and
  `background_island_bake`, which fail as before.
- Twenty more paintable ground layers, 2026-12-20, at the owner's asking
  for more variety in the splat-painted ground: six grasses (spring
  meadow, dry steppe, forest moss, flower meadow, alpine, frosted), desert
  and beach sand, packed dirt, wet mud, cracked clay, river gravel, soft
  snow, pond ice, and six rocks (blue slate, red sandstone, dark basalt,
  mossy limestone, field stones, white marble). The owner generated the
  albedos in ChatGPT from `tools/terrain_layer_prompts.json`, with the
  existing grass or rock attached as the style reference; the unedited
  images are in `assets/custom/source/terrain_layers/`.
  `tools/make_terrain_layers.py` makes them game-ready (each image repeats
  its first row and column, so it is trimmed to its 1023-pixel period and
  resampled periodically to 1024), encodes normal and ORM maps, and
  registers `<Name>`, `<Name>Normal` and `<Name>Orm` in the manifest, so
  each layer appears in the Ground Paint texture choices of the editor and
  the Maker. No board uses them yet and the defaults are unchanged. Their
  height is estimated from the albedo's high-passed luminance, not from an
  authored height source like the grass and rock ones, so a lighter
  painted patch can read as slightly raised; relief was matched to the
  existing grass (mean normal tilt about .04) and rock (about .16). Not
  yet seen in the running game on the owner's display.
- A pond for each background island's waterfall and roots in the colour
  of their trunks, 2026-12-19, at the owner's asking: the source of a
  waterfall should look like a mid-sized pond with real geometry in the
  island rather than a small particle effect, and the roots should match
  the trunks. The contract below says how a pond is placed and drawn; this
  is what was done and seen. The pond is a sixteenth model of the kit,
  `BackgroundPond` (400 triangles), and it is built of squares like the
  islands: its first form, a round pool in a bank of rough stones, the
  owner found out of the game's style the same day and asked for one made
  of tiles that is still not a plain square. `POND_PLAN` in the kit's
  script is its water on a grid of tiles a sixth of an island's tile wide:
  a few rectangles pushed together, offset by two tiles or more (a first
  plan with jogs of one tile read as a round pond drawn in squares), and
  one stone standing in the water. The water is pale in the tiles against
  the kerb and darker a tile in; the kerb is a ring of square stone blocks
  one to three tiles long, each of its own height and shade; and the
  plan's middle rows run on between two posts to the edge of the column
  and over it. Its water is a seventh material the island shader
  ripples by the effect clock, and lights as if it lay level so that the
  strip turned down over the lip is not a dark bar. The fall's particles
  now begin at that lip; the spring particle of the entry below is gone,
  and so is the catalogue's `farTree`. A pond needs the whole top of a
  column two cells wide on the rim, and the islands had one or two such
  columns each, so `build_columns()` now joins four single rim cells into
  one where a side has none: the three islands went from 48, 37 and 35
  columns to 42, 28 and 26 and have three, three and four places a pond
  may lie. That changes the islands' shapes on those cells, for every
  island and not only the ones with a waterfall: an island without one
  shows the places as open terraces. Columns carry a number of their own
  now (`Anchor::tree`), and the game seeds each column's tree by it, so
  the trees elsewhere stayed: of the 33, 22 and 20 columns that kept
  their number, 27, 18 and 13 are the same in every field, and the rest
  differ only in how far the ground falls on a side that faces a joined
  terrace, which can turn a tree to another edge. A first build without
  the numbers reshuffled every tree, and one without `far_trees()` cost
  the far copies trees; with it they have 12, 11 and 12 as before, 8, 8
  and 6 of them the same trees. No tree hangs over a pond: the game
  leaves off any within `pondClear` (0.9 tiles) of the pond's column, and
  the far copies' trees keep 0.45 from every place (0.9 there left the
  smallest island's far copy five trees). The roots are painted the
  trunk's colour at 0.88, which is the trunk's near its foot, down to
  0.75 at their tips, instead of the pale `ROOT_PALE`; the six tree
  models changed in paint only. The kit was built headless with `bpy`
  5.1, previews and `.blend` included; the three `_rocks` models came out
  byte for byte as they were, and the build for the tile-built pond
  changed no model but the pond's (`pondSpill` went from 0.26 to 0.25,
  half the width of the plan's three middle rows). `BackgroundPond` is in
  `assets/manifest.json` and in `tools/pbr_art_pass.json`, without which
  `python_regressions` fails. Baking every shipped puzzle again rewrote
  no file. Built as `ci-debug` on Ubuntu 24.04 with GCC 13 and run on
  lavapipe under Xvfb: of 167 tests 165 passed, and `maker_thumbnail_gpu`
  and `puzzle_editor_debug_ui` fail as in the entries below.
  `background_islands` checks that a pond is the last draw of its island,
  on one of the catalogue's places, level and as wide as its column, that
  the fall begins at its lip, that no tree is within `pondClear`, that
  each kind has at least three places with a wall of three tiles or more
  under them, and that the numbers are unique; with the clearance taken
  out of `addTrees` it failed more than 270 checks. Puzzles 28 and 29 were
  captured at 1280 by 720 with `--require-validation` and no error. At
  the default share as many islands have a fall as before, two far ones
  of puzzle 29 and two of puzzle 28's five, and each has its pond in the
  open; with the share at 1 for a look the near island of puzzle 29 has
  one too, and there it reads as a stepped pool of squares in a kerb of
  stone blocks, three quarters of its column across and in line with the
  island's squares, with the fall leaving it. Two
  frames half a second apart, with `--evidence-animate` and MSAA off,
  show the ripples somewhere else; they were taken of the round pond,
  whose water had the material the tile-built one has. The roots are dark like the trunks in
  the same captures. Not done or not known: not built with MSVC, not run
  on a hardware GPU, not seen on the owner's display or in motion at full
  frame rate; the overworld was not looked at; the owner's Blender was not
  connected, so the `.blend` was saved from the headless build and wants
  reloading. Known limits: the roots show less than they did against a
  wall in shade, being as dark as it; a far copy's canopy may still reach
  over the edge of a pond, since its trees keep only 0.45 away; an island
  with a waterfall has a few trees fewer than the same island without;
  and the limits of the entry below about which edge a fall takes still
  hold.
- Waterfalls on some of the background islands, 2026-12-18, at the
  owner's asking: on some islands and not all, as an animated particle
  effect, to make the islands feel alive. About two islands in five now
  have one (**Tuning > Background islands > Waterfall Share**, 0.4), and
  **Waterfall Opacity** scales how much the water hides. The contract
  below says how a fall is placed and drawn; this is what was done and
  seen. A fall is eighty particles drawn without vertex buffers by two new
  shaders, `background_island_waterfall.vert.glsl` and `.frag.glsl`,
  through a new blended pipeline: a sheet from the lip down whose strands
  are drawn by how long the water at a point has been falling, forty
  streaks that slide down over it, twenty drops, and balls of mist at its
  foot: eighteen then, when one particle more was a spring on the top,
  which the entry above replaced with a pond. Water leaves the lip at 1.1 tiles a
  second and gathers 2.2 a second each second, slower than the world's on
  purpose, so a fall of nine tiles takes about two and a half seconds.
  The haze and the lay of the banks and mist over a point moved out of
  `background_island.frag.glsl` into `BackgroundIslandAir.glsl`, as one
  function both that shader and the waterfall's vertex shader call; the
  island on puzzle 29 that has no fall is the same pixel for pixel as in
  the capture of the entry below. The kit's script recorded which
  anchor each of a far copy's trees stands on (`anchor` in
  `background_islands.json`) and marked those anchors in the catalogue
  (`farTree`, replaced since by the pond places of the entry above),
  because a first try poured a far copy's fall out from under one of its
  trees. The kit was built again headless with `bpy` 5.1 for that: the
  then fifteen models came out byte for byte as they were, and the
  previews and the `.blend` were left alone. Baking every shipped
  puzzle again rewrote no file. Built as `ci-debug` on Ubuntu 24.04 with
  GCC 13 and run on lavapipe under Xvfb: of 167 tests 165 passed, and
  `maker_thumbnail_gpu` and `puzzle_editor_debug_ui` fail as in the
  entries below. `background_islands` gained the checks of where a fall
  may be, of the share, and of the particle count the draw and the shader
  share; breaking the rule three ways at once (any side, a tree left on
  the spring's column, a far copy's trees ignored) failed 256 of its
  checks, and a wrong count in the shader failed one. Puzzles 28 and 29
  were captured at 1280 by 720 with `--require-validation` and no error:
  at the default share puzzle 29's two far islands have a fall and its
  near one has none, and two of puzzle 28's five have one. With the share
  at 1 for a look, all eight islands of the two had one, each off an edge
  toward the camera, and they read as waterfalls at the islands' real size: a pale
  ribbon in strands with a patch of water above it (the spring, now a
  pond) and a puff of mist below. Eight frames of puzzle 28 a fifteenth of a second apart, taken
  with `--evidence-animate` and MSAA off, show the strands, streaks, drops
  and mist each somewhere else in every frame. Not done or not known: not
  built with MSVC, not run on a hardware GPU, not seen on the owner's
  display or in motion at full frame rate; the cost was not measured (a
  fall is 480 vertices that each work the air out, and its fragments are
  cheap); the overworld was not looked at; a fall seen at 2.4 times its
  island's size was looked at once, early, and the sheet's strands were
  lengthened after it without another close look. Known limits: a fall's edge is
  chosen as a wall of the rim only by how far the ground drops there, so
  one could in principle pour onto a lower terrace and go on through it,
  hidden; and a refraction or inset that looks another way would choose
  another edge.
- Bands of colour in the background islands' stone and quieter grass
  blades, 2026-12-18, at the owner's asking: a little colour variation in
  the stone, in irregular bands and very subtle, and a little less
  variation between the grass's blades. Again only
  `shaders/include/BackgroundIslandSurface.glsl` changed.
  `backgroundIslandStoneTint` gives each band of stone a tint of its own
  between a cooler one (red 0.92, green 0.985, blue 1.07 of the paint)
  and a warmer (1.07, 1.0, 0.90); no two bands are as wide and each passes
  into the next over six tenths of its width. On a wall and on the loose
  rocks the bands lie with the beds, 1.25 beds deep, and drift off them
  along the wall; across a bare top they run one way in strips 0.42 of a
  tile wide that waver and take no notice of the flags. The surface
  functions for rock and for a bare top, and `backgroundIslandSurfaceTone`
  itself, return a colour where they returned a shade, and the bands fade
  with distance and follow **Surface Detail** like the rest. A grass blade
  is now 0.13 lighter or 0.10 darker than the green under it at its
  middle, where it was 0.17 and 0.14; the patches and the streaks are as
  they were. Built and run as below: of 167 tests 164 passed.
  `maker_thumbnail_gpu` and `puzzle_editor_debug_ui` fail as in the
  entries below. `vulkan_smoke`, which draws no islands, ran into CTest's
  limit of 30 seconds in the full run; by hand it ran into it once more
  and then passed in 28 seconds, as it has hovered all day on this
  machine. Puzzles 28 and 29 were captured at 1280 by 720 with
  `--require-validation` and no error, and puzzle 29's middle island at
  2.4 times its baked size from a
  working copy that was put back. Against the capture of the entry below
  the stone's red and blue moved against each other by 2.6% of themselves
  at the median and by 6% or less over nine tenths of the stone, in
  wavering strips across the tops and roughly level bands down the walls:
  at the island's real size it shows on a lit top as a warmer strip
  beside a cooler one when looked for, and on the shaded walls hardly at
  all. A first setting at two thirds of these tints, in wider bands,
  could not be seen even with the picture's colour pushed threefold. Not
  built with MSVC, not run on a hardware GPU, not seen on the owner's
  display.
- Softer marks on the background islands' rock and grass, 2026-12-18,
  after the owner's look at the entry below: a step the right way, but
  the lines of the rock and the grass were too discrete and harsh. Again
  only `shaders/include/BackgroundIslandSurface.glsl` changed. Seams,
  cracks and blades were drawn by `backgroundIslandLine`, full strength
  to a width and gone a pixel past it. `backgroundIslandCrease` replaces
  it for all of them: deepest along its middle, six tenths of its depth
  gone a `core` to either side and the rest fading out to a `reach` about
  2.4 times as far (1.7 times for a blade), with no edge anywhere. The
  marks are also a little
  fainter at their deepest (a seam 0.27 where it was 0.32, a wall's crack
  0.20 for 0.24, a top's crack 0.22 for 0.26, a blade 0.17 for 0.20) and
  come and go more slowly along their length: a seam fades in over a wide
  band of its weight instead of a narrow one, a top's crack falls to a
  fifth of its depth in places where it fell to under a half, and a
  wall's crack starts at the seam over or under its bed and narrows to
  nothing on the way to the other, where it ran the bed's whole height at
  one weight. Two hard steps of shade went as well: across a seam one
  bed's shade now passes into the next's over 0.09 of a tile each side
  (`backgroundIslandBedTone`; both sides are the mean of the two at the
  seam itself), and a flag's own shade is fullest in its middle and gone
  at its borders, so none ends at an edge where no crack runs. Built and
  run as below: of 167 tests 165 passed, and `maker_thumbnail_gpu` and
  `puzzle_editor_debug_ui` fail as in the entries below. Puzzles 28 and 29
  were captured at 1280 by 720 with `--require-validation` and no error,
  and puzzle 29's
  middle island again at 2.4 times its baked size from a working copy
  that was put back: the tops' cracks read as shaded crevices, the walls'
  seams as the soft undersides of ledges and the grass as a soft sward in
  which single blades can still be made out up close. A first attempt
  with one wide fall-off and no core was looked at the same way and
  dropped: at that size the cracks read as out-of-focus smudges and the
  blades were lost. Not built with MSVC, not run on a hardware GPU, not
  seen on the owner's display.
- Rougher rock and thicker grass on the background islands, 2026-12-18,
  after the owner's first look at the grain of the entry below: the rock
  read as too clean and regular and the grass as too sparse. Only
  `shaders/include/BackgroundIslandSurface.glsl` changed; the models, the
  material numbers and **Surface Detail** are as they were. The walls'
  beds were of nearly one height under an unbroken seam, with straight
  upright joints, and read as laid brick. `backgroundIslandSeamAt` now puts each
  seam off its even place and lets it wander along the wall, so beds
  differ in thickness and swell and pinch; a seam bends at three sizes,
  varies in weight, breaks off where its weight is low and widens into
  chips; each bed is lighter along its top than at its foot, like a ledge;
  and the joints are cracks that stand off their even places, lean and
  run crooked. A bare top's flags were even cells with a line of one
  weight round each: the cells are now more scattered and bent out of
  straight, three cracks in ten are left out so that neighbours join into
  slabs of no one size, and a crack varies in weight and chips.
  `backgroundIslandMottle` lays broad blotches and a finer roughness over
  both, so no bed or slab is one flat shade. The grass had a stroke in
  about half of its cells of 0.31; it now has two blades to a cell of
  0.17, nearly everywhere, leaning within 0.75 of a radian of one
  direction, over fine streaks combed the same way: ten times as many
  marks, each half the size, so five times the cover. Grass's `grain` in
  `backgroundIslandSurfaceTone` went from 0.31 to 0.17 with it. Built and
  run as below: of 167 tests 164 passed. `maker_thumbnail_gpu` and
  `puzzle_editor_debug_ui` fail as in the entries below, and `vulkan_smoke`
  ran into CTest's limit of 30 seconds in the full run and passed twice by
  hand, in 27 and 28 seconds. Puzzles 28 and 29 were captured at
  1280 by 720 with `--require-validation` and no error. Since an island is
  some 350 pixels across there, puzzle 29's middle island was also
  captured at 2.4 times its baked size, by editing its record's scale in
  the working copy and putting it back, to see the grain as a display of
  about 1,700 lines shows it: the walls read as weathered ledges, the tops
  as cracked slabs, the grass as a thick sward, and none of it is louder
  than the board's own ground. Not built with MSVC, not run on a hardware
  GPU, not seen on the owner's display. A rock fragment now makes a dozen
  noise lookups where it made one, and a grass fragment tries eighteen
  blades where it tried nine strokes, on the share of the picture the
  islands cover; the cost was not measured.
- Grain on the background islands, 2026-12-18, later the same day: the
  owner found their flat paint too plain and asked for rock, grass, leaf
  and bark textures that stay simple and clean. There are still no texture
  files. Every face of the kit now says what it is made of (the corner
  attribute `Surface` in place of `Leaf`, exported in `TEXCOORD_1`'s second
  channel as before), and `background_island.frag.glsl` draws that
  material's grain over the paint from
  `shaders/include/BackgroundIslandSurface.glsl`: beds about 0.6 of a tile
  high at scale one in the rock, each a shade of its own with a seam under
  it and an upright joint here and there; flags about half a tile across
  with thin cracks between them on a bare top; lighter and darker patches and short
  strokes for tufts on a grass top; clumps in the foliage, each a shade of
  its own and lighter on its upper side, with a soft crease between them;
  grooves along the bark and a faint ripple along the roots. A shade is
  within about a tenth of its paint, and a line (a seam, a joint, a crack,
  a tuft) is thin and 20 to 30% off it. See the contract below for how it
  fades and what must be kept alike.
  **Tuning > Background islands > Surface Detail**
  (`backgroundIslandsSurfaceDetail`, 1 by default, 0 for the plain paint
  of before, up to 2) sets its strength. The catalogue, the bake, the
  shipped puzzles and the three loose-rock models are unchanged; the three
  bodies, their far copies and the six trees were exported again with
  their materials marked, and a far copy's faces are set to the commonest
  material of their corners after it is thinned, so that none blends two.
  The paint did not change, and the kit's three previews came out the same
  pixel for pixel, so they were left as they were. Built as `ci-debug` on
  Ubuntu 24.04 with GCC 13 and run on lavapipe under Xvfb: of 167 tests
  165 passed, and `maker_thumbnail_gpu` and `puzzle_editor_debug_ui` fail
  as in the entries below (`vulkan_smoke` and `rock_scratches` kept within
  their limits this time, at 29 and 53 seconds). `background_islands` now
  also reads the shader's material numbers and the generator's as text
  and fails if they differ; changing one of them by hand made it fail.
  Every triangle of the fifteen exported models was read back: each has
  one of the six materials, the same at its three corners. Puzzles 28 and
  29 were captured at 1280 by 720 with `--require-validation` and no
  error; on the island in the middle of puzzle 29, enlarged three times,
  the flags, the tufts, the foliage's clumps and the beds of the walls
  each show and none is louder than the board's own ground, and the far
  islands of puzzle 28 are plain, as meant. Bark and roots are a few
  pixels wide at these sizes and their grain was not seen. The kit was
  built headless with `bpy` 5.1 as before. Not built with MSVC, not run on
  a hardware GPU, not seen on the owner's display, and the grain's
  strength was chosen on lavapipe captures alone: it is the first thing
  to turn if it reads as too much or too little.
- Islands that do not overlap, and roots that belong to trees, 2026-12-18.
  The bake kept two islands apart by a fixed distance between their
  middles, which let a large one overlap its neighbour or stand in front
  of one in the other layer. It now keeps a place only if its island's
  `BackgroundIslandPictureBox` is clear of every kept island's by 3% of
  the picture's height (`BackgroundIslandBakeSettings::gap`, in place of
  the two separations). All thirty shipped puzzles were baked again:
  seventeen files changed and they hold 61 islands where they held 73, from
  none to five a puzzle; puzzle 29, two small boards in open sky, has
  three where it had five. In the overworld's world grid two islands of a
  layer could touch; each now keeps to the middle of its cell by 1.1 times
  the widest island's radius at the layer's largest scale. The overworld
  can still show one island in front of another, since that depends on
  where its camera is. The roots were part of each island's body, on a
  share of its open edges, and so hung where no tree stood. They are now
  part of each tree model (two or three that hang 1.1 to 5.4 tiles at scale
  one, and two short ones that go into the ground), and a tree is stood
  `rootReach` from an edge of its column so that they lie on the stone:
  see the contract below. The catalogue's anchors carry what that needs
  (half the column's width, its lean, the fall along each side), the body
  models lost their roots (1,200, 908 and 910 triangles) and the trees
  gained theirs (3,500 to 4,300). Trees now face one of four ways on their
  island and stand off the middle of their columns. Built as `ci-debug` on
  Ubuntu 24.04 with GCC 13 and run on lavapipe under Xvfb, on a machine
  that ran the water tests in 45 seconds where the day before's ran them
  in 37: of 167 tests 163 passed. `maker_thumbnail_gpu` and
  `puzzle_editor_debug_ui` fail as in the entries below, and `vulkan_smoke`
  and `rock_scratches` ran into CTest's limits of 30 and 60 seconds; run by
  hand both passed, in 35 and 57 seconds. `background_islands` now checks
  that every tree of every island kind, over twelve arrangements each,
  faces squarely along X or Y from exactly `rootReach` times its scale
  short of an edge of the one column it is over, an open edge wherever the
  column has one, and that no two islands of a world-grid layer touch over
  forty seeds; `background_island_bake` that no two baked islands' boxes
  come within the gap, for five seeds on a test board and, at half the
  gap, for every shipped puzzle. Puzzles 28 and 29 were captured at 1280
  by 720 with `--require-validation` and no error: five and three islands,
  none overlapping another, and on the island in the middle of puzzle 29,
  enlarged three times, each root starts under a trunk, crosses the edge of
  its column and hangs down the face. The kit was again built headless
  with `bpy` 5.1; the previous one is in
  `Claude outputs/background-islands/kit-before-roots-on-trees/`. Not built
  with MSVC, not run on a hardware GPU, not seen on the owner's display.
  The box is upright and generous, so two islands that would not quite
  have touched are also kept apart, and a level can hold fewer islands
  than its sky has room for.
- Square columns and smooth trees for the background islands, 2026-12-17,
  after the owner's first look at them on his own display: the columns
  read as irregular shapes and the canopies showed their triangles.
  `tools/make_background_islands.py` now stands each island on a grid of
  square columns, one cell wide or two (`BLOCK_SHARE`), where it had cut
  uneven cells round jittered points; the radii, peaks and keels are as
  they were, so the catalogue's extents are unchanged and
  `--bake-background-islands` rewrote no puzzle. Only the tree places
  changed: 41, 34 and 32 where there were 53, 41 and 43, a wide column
  being one place. The trees are smooth-shaded and painted by the vertex,
  their bunches of leaves are whole 80-triangle balls pushed out of round
  by smooth noise where they were 20-triangle ones, and their foliage
  carries custom normals that lean 65% toward the way out of the canopy's
  middle (`MASS_SHADING`), so `background_island.frag.glsl` lights a canopy
  as one mass; its wrap on foliage went from 0.80 to 0.60 with that. A tree
  is 3,300 to 4,100 triangles where it was about 1,100, and a far copy
  13,400 to 17,100 where it was 5,800 to 8,900, with its foliage kept
  smooth and its custom normals dropped. The whole kit, the `.blend`
  included, was built headless with the `bpy` 5.1 module, because the
  owner's Blender was not connected; his `.blend` was first checked
  against a fresh run of the old script and held nothing that run did not.
  The old kit is in `Claude outputs/background-islands/kit-before-square-columns/`.
  `export()` used to move an object that has a parent a little further
  from it at every export, which had carried two islands' rocks 60 tiles
  off in the old `.blend` (never in the exported files); it puts back what
  it took away now. Built as `ci-debug` on Ubuntu 24.04 with GCC 13 and run
  on lavapipe under Xvfb: 165 of 167 tests passed, with the same two
  failures as the entry below, and `vulkan_smoke` took 25 seconds. Puzzles
  28 and 29 were captured at 1280 by 720 with `--require-validation` and no
  error, and the canopies were looked at enlarged three times: rounded
  lobes, no triangle or facet to be seen. Not built with MSVC, not run on a
  hardware GPU, not seen on the owner's display, where the fault was found.
  How a canopy of overlapping lobes reads there, beside leaves he first
  asked to be less smooth and then bushier, is his to judge.
- Level types and baked islands, 2026-12-17, on top of the background
  islands below: built as `ci-debug` on Ubuntu 24.04 with GCC 13 and run on
  lavapipe under Xvfb. Of the 167 tests 165 passed; `maker_thumbnail_gpu`
  ran into CTest's 60 seconds and `puzzle_editor_debug_ui` fails
  `families == 20`, both as in the entry below. `background_island_bake` is
  new: the cover map's fill, that every island a bake keeps shows at least
  the asked share past the board, that a level and a seed give the same
  islands and another seed others, that a Grounded or unloadable level
  gets none, that the record round-trips exactly, that baking a campaign
  folder writes each puzzle once and nothing the second time, and that
  every shipped Floating puzzle carries an `@islands` record none of whose
  islands is behind its board (held to 24% showing, not to equality with a
  fresh bake, because two compilers may round a grazing sample to
  different sides). `puzzle` covers the `@level` and `@islands` records,
  `maker_session` the level type's undo and the bake on save and test
  play, `maker_view` and `maker_controller` the Level panel's new row, and
  `background_islands` that baked islands are drawn where they were baked.
  The Level panel's lighting controls moved down by the height of the new
  heading and row, 58.5 units; the Maker tests that click them were moved
  with them. All thirty shipped puzzles were baked with
  `--bake-background-islands`: 73 islands, from none to five a puzzle. Ten
  puzzles get none because water covers their whole picture. Each file
  gained one `@islands` line; `puzzle22.scr` also had an `@elevator` line
  moved by the serializer's canonical order and `puzzle37.scr`, which had
  no records, gained the blank line that follows them. A second run
  rewrote nothing, and `solution_replay`, `solution_route` and
  `content_pipeline` pass on the baked files. Puzzles 15, 28 and 29 were
  captured at 1280 by 720 with `--require-validation` and no error:
  28 shows five islands round its board, 29 five in the open sky between
  and beside its two platforms, and 15, whose board fills the picture, two
  at its upper edge. Puzzle 29 was also captured as a Grounded level, plain
  and under a custom mood with ground fog at 0.75, from a temporary copy:
  no sky, no islands, the tiles lit and fogged by the mood, and the same
  flat magenta in both, sRGB (187, 0, 187) after the tone curve, over 67%
  of the picture. A bake takes one to three milliseconds a level in that
  debug build. Not built with MSVC, not run on a hardware GPU, and the
  Maker's Level type row and its live preview of the bake were exercised
  only through the headless Maker tests, never seen. The bake's counts,
  the 40% share, the separations and the preference for the picture's
  edge are first choices made from those three captures. The developer
  Puzzle Editor bakes on save but has no control for the level type; a
  shipped puzzle is made Grounded in the Maker or by its `@level` line.
  Nothing rebakes a level when the island models' sizes change: run
  `--bake-background-islands` after regenerating them.
- Background islands, 2026-12-17: built as `ci-debug` on Ubuntu 24.04 with
  GCC 13 on top of the pistons below and run on lavapipe under Xvfb. Of the
  166 tests 163 passed. `maker_thumbnail_gpu` and `rock_scratches` ran into
  CTest's 60 seconds on that machine: `rock_scratches` passed alone in 57,
  and `maker_thumbnail_gpu` took 338 seconds with the islands and 349 with
  `backgroundIslandsEnabled` false, so neither is this change. `vulkan_smoke`
  took 29 seconds with the islands and 30 without against a limit of 30,
  and timed out in one of two full runs. `puzzle_editor_debug_ui` fails
  `families == 20` in `directionalFamiliesUseOneBrushAndRotateWithoutPickers`
  with and without the island models in the manifest, and was not looked
  into. `background_islands` covers that a seed and a view give the same
  field and another seed another; that every island lies in its layer and
  ends below the board; that an island keeps its place when the camera
  moves and only rises and falls; and that the settings take the islands
  and the trees away. `ground_tile_geometry` holds every shipped board's
  plan to what its opening frame asks for, which is why
  `puzzleAssetRequirements` plans the island models with every board that
  has baked islands.
  `--require-validation` runs at four samples of puzzles 15 and 28 reported
  no error. Puzzles 3, 15, 28 and 32 were looked at in 1280 by 720 software
  captures, 15 and 28 with the models Blender 5.3.1 exported and 3 and 32
  with the same script's from the `bpy` 5.1 module: puzzle 28 has open sky
  round it and shows three islands with their trees, roots and rocks, cloud
  over one and mist round all; 15 and 32 fill the view and show an island
  at an edge or through a gap in the board; 3 is all water and shows none,
  though it draws them. Two `--evidence-animate` captures of puzzle 28 six
  seconds apart, at half scale, show the rocks moved against their island
  and the islands risen or fallen. Not built with MSVC, not run on a
  hardware GPU, and not seen moving or on the owner's display. Every pixel
  of an island pays for the cloud banks and mist sheets above it, as many
  as five lookups of the cloud function, the islands behind the board are
  drawn like the rest, and a view can hold twenty islands and some two
  hundred draws, where puzzle 15's holds ten and about a hundred; no
  hardware has timed any of it. The densities, the
  trees' share, the drift, the haze and the mist are first choices made
  from those captures. The first far copies were reduced to 15% of their
  triangles corner by corner and came apart into shards at the size the
  far layer shows them; they are joined first now and kept at 35%.
  Whether the Maker's thumbnails and the overworld show the islands, and
  how they look under a moving camera, was not looked at.
  `tests/TileThumbnailBakeTests.cpp` did not build under GCC
  (`-Werror=range-loop-construct`); its two loops take their pairs by
  reference now.
- Pistons, 2026-12-16. Built the Windows MSVC `dev` game, shared tests,
  profile tests and GPU preview runner. The focused piston suite and shared
  core/UI regression suites pass. The four palette icons were baked through
  the production studio with Vulkan validation, and a normal game smoke run
  completed. Every actual piston transition is captured by the rules and
  carried through planning into recorded control tracks, including feedback
  strokes whose head or entire world returns to its initial state. Forward
  playback, sounds, checkpointed history and undo use those same tracks.
- Maker localization, 2026-12-15. Not built with MSVC, not run on a GPU and
  not seen on a screen, in either language. Built as `headless-tests` on
  Ubuntu 24.04 with GCC 13 on top of `7001653b`, the same way and from the
  same partial `assets/` as the entry below, plus the prompt SVGs the icon
  step needs. Of the 129 suites 116 pass and the same 13 fail as on the
  unchanged tree. The Maker's suites assert its English text throughout and
  pass unchanged, which is the evidence that the English reads as it did.
  `localization` now also covers the `campaign` object of a language file
  and checks that each key in a shipped one is still the text of a shipped
  lectern; `maker_view` checks that the help, tile guide and palette tables
  follow the active language while a palette group's name stays English;
  `ui` finds a glyph for every character of the 1,286 Portuguese strings;
  `scene_preparation_allocations` still holds the menus to no allocation.
  Clang 18 read the changed sources with the narrowing warnings of the
  entry below and with `-Wdangling-gsl`, which is what catches
  `condition ? tr(...) : someString + "..."` bound to a view; it raised
  nothing on a changed line. `Application.cpp` was compiled without linking
  against Khronos' Vulkan headers, developer tools on and off. Limits: the
  Portuguese is a machine draft that no native speaker has read, and none
  of it has been seen in the Maker's layout, where it runs about a sixth
  longer than the English; a few status lines are two sentences joined by
  a space; exception text a dialog shows for an unexpected failure, and the
  developer tools, are English; campaign, puzzle and mood names are shown
  as authored.
- Localization, 2026-12-14. Not built with MSVC, not run on a GPU and not
  seen on a screen. Built as `headless-tests` on Ubuntu 24.04 with GCC 13 on
  top of `e89d2078`, with `-DSDL_X11=OFF -DSDL_UNIX_CONSOLE_BUILD=ON` because
  that machine lacked SDL's X11 extension headers, from a copy of the tree
  whose `assets/` held only the manifest, the animation catalog, the fonts
  and the input prompt sheets. Of the 129 suites 116 pass. The 13 others
  fail there on the unchanged tree as well: twelve need models or textures,
  and `profiler` ends in a segmentation fault that was not looked into.
  `localization` is the new suite: every domain's keys are unique and its
  rows have English; the Controls domain is `InputActions.def` row for row;
  placeholders, doubled braces, numbers to the ends of their range and the
  fixed-storage forms, which cut between characters; the plural categories
  of ten languages; each way a language file can be wrong, by the line
  that reports it; the English template reading back as the registry; the
  active language, its fallback to English, the pseudo-language, and text
  read before a reinstall staying valid; a saved or system language resolving
  to an offered one; and `pt-BR.json` itself against the registry. `ui`
  covers the Language row: its choices, the tag it saves, the menu and the
  control names reading in the chosen language while markup still resolves
  against the English labels. `content_pipeline` stages the language file
  and refuses one with an unknown key, a dropped placeholder, another
  language's tag or no file. `scene_preparation_allocations` holds the menus
  to no allocation a frame with the formatted labels in them; the first
  version of this work failed it with `trf`, which is why `TextBuffer`
  exists. Clang 18 read the changed sources with `-Wshorten-64-to-32
  -Wimplicit-int-conversion -Wimplicit-float-conversion` and raised nothing.
  `Application.cpp`, `main.cpp`, `VulkanDiagnostics.cpp` and
  `tools/ContentTool.cpp` are not in that preset: they were compiled without
  linking, the first three against Khronos' Vulkan headers with developer
  tools on and off. The fatal dialog's `MessageBoxW` path is Windows-only
  and was not compiled at all. Limits: the Portuguese is a machine draft
  that no native speaker has read; key names, `Pad` labels and `FPS` are
  fixed text; no CJK font is bundled; a language file is read at launch
  only; a label formatted into a `TextBuffer` is cut if a translation
  outgrows it, and nothing checks that. The tree at
  `9c9ea49b` did not build with GCC: `-Werror=shadow` on `label` in
  `MakerView.cpp` and `-Werror=range-loop-construct` in `RulesTests.cpp`
  and `PlayerProfileTests.cpp`. All three are fixed here.
- Two kinds of mirror, 2026-12-02. Not built with MSVC and not run on a GPU.
  Built as `ci-debug` on Ubuntu 24.04 with GCC 13 on top of `3c2987d0` and
  run on lavapipe. All 160 tests pass, in two full runs with nothing else
  running; a first run beside another job timed `vulkan_smoke` out, as that
  two-core renderer does. Clang 18 took every changed source with the
  `ci-sanitize` warnings. `rules` covers the plain mirror: Activate reflects
  nothing in one of any facing, hero or crystal, and warns of nothing; one
  standing between a hero and a magic mirror hides them from each other, and
  one standing where a chained reflection would turn voids the activation;
  it keeps its kind when pushed and when a rotator turns it. Returning every
  mirror from `magicMirrorTileAt` fails 60 of those checks. `beams` runs the
  face-and-back table over all eight mirrors and holds a board of plain,
  magic and mixed mirrors to one trace. `puzzle` covers the `@mirror`
  record's round trip and its errors, and that the symbols `1` to `4`, the
  raw ids and the stored names of the old mirrors are what they were. All 30
  recorded solutions replay unchanged: no shipped board has a plain mirror.
  The look was judged in 1280x720 lavapipe captures of a board made for it
  and not kept (both kinds in all four facings, two emitters, a beam turned
  by each kind) against the owner's two reference pictures, and in the baked
  thumbnails; a `--require-validation` run of that board at four samples
  reported no error. The eight mirror thumbnails were baked on lavapipe;
  `--bake-tile-thumbnails` on a GPU replaces them, and should be run to
  bring them in line with the rest. Under Xvfb the bake needs a window
  manager (`openbox` served), because bake mode honours the profile's
  fullscreen setting and nothing else acknowledges it. Limits: no shipped
  puzzle uses a plain mirror; both kinds still sound of wood when pushed,
  though the magic one is now silver on crystal; `PictureFrameLargeA`, the
  old mirror model, is still in the manifest with no tile using it.
- Beams, 2026-12-02, in two passes. The owner built and ran the first on
  Windows and sent it back with two things to change, which are the second
  pass: terrain a beam lights is no longer drawn as glass, and a beam now
  says which way it is going (see the renderer contracts). The second pass
  has not been built with MSVC or run on a GPU. It was built as `ci-debug`
  on Ubuntu 24.04 with GCC 13 on top of `bb090d98` and run on lavapipe. All
  160 tests pass. On that two-core software renderer `vulkan_smoke` and
  `rock_scratches` meet their limits only when run one at a time, as they do
  without this change, and in the first pass `atmospheric_audio` hung in one
  full run and in 3 of 166 runs alone: the job thread of miniaudio's
  resource manager spinning in `ma_slot_allocator_alloc` while the test
  waits to open a music stream, code this change does not touch and a thing
  to watch for elsewhere. Clang 18 took every changed source with the
  `ci-sanitize` warnings. `beams` covers the trace (what a beam passes, what
  stops it and where, both sides and the back of each mirror, a pair of
  portals, a beam led back to its own emitter, an emitter pushed, turned or
  sunk), the record's round trip and its errors, the green power (into,
  through and out of lit terrain, along a stretch a mirror turned, between
  two beams that cross, not for a pushed rock or a shoved hero), the hero
  that dies where the light is cut, in and out of a step's scope, and that a
  step which moves a beam raises the flag that makes its action run alone.
  `beam_effects` covers where the ribbons, their terrain stretches, their
  lights and the touches stand, that the clock alone moves the sparks, and
  that every trail points down its beam from behind the sprite that draws
  it, which itself moves that way. `--require-validation` runs at one and
  four samples reported no error on a board made for it and not kept (three
  emitters, a crystal, a mirror, walls, cliffs and a ground block in the
  light, a hero stepping into a lit wall). All 30 recorded solutions replay
  unchanged: no shipped board has an emitter. The look was judged in
  1280x720 lavapipe captures against the reference picture and the owner's
  screenshot, and the streaks first in a copy of the shader run on the CPU;
  how they read in motion on a GPU is for the owner to say, and
  `beamFlowSpeed` and `beamStreakStrength` are there to set it. The four
  emitter thumbnails were baked on lavapipe, and the copies handed over hold
  a content-credentials chunk (`caBX`) the bake does not write, which
  `--bake-tile-thumbnails` on a GPU replaces. Limits: the editors draw an
  emitter but not its beam, which shows in play and playtest; the power
  covers terrain only, so a crystal or a character the beam passes is to a
  hero in it what it always was; a hero inside terrain is hidden by it,
  marked only by the cloud the light raises; no shipped puzzle uses an
  emitter.
- Repeated benchmark runner, 2026-12-01: real subprocess regression tests cover
  alternating order, discarded warmups, save isolation, route proof, timeouts,
  cancellation and provenance changes. An RTX 4060 Laptop control experiment
  completed eight verified launches of the same optimized executable, including
  a discarded warmup per side and three measured runs per side. Its comparison
  remained inconclusive under run-to-run variability; no optimization was being
  tested. The bundle retains all captures, logs and comparison evidence.
- Slow-frame diagnostics, 2026-12-01: MSVC Debug/optimized developer builds and
  focused profiler, recorder, particle and analysis checks pass. A 360-frame
  flamethrower workload on the RTX 4060 Laptop wrote correlated CPU/GPU rows,
  flame source counts and retained CPU trace scopes without dropped records;
  optimized replay verified the same gameplay workload. Offline analysis joins
  those artifacts and reports exact tails with explicit trace coverage. Player
  mode source compilation passed with warnings as errors; no player link/runtime
  check was performed.
- Solution performance routes, 2026-12-01: native MSVC Debug and optimized
  developer builds pass focused route, solution, editor, CLI and recorder
  checks. All 30 current solutions compile into 17504 rendered gameplay frames
  and independently replay with matching mechanical proofs. RTX 4060 Laptop
  runs of a mixed legacy/timed selection each verified 372 CPU/GPU frames and
  both completed solutions; the comparison loader accepts their matching
  provenance. The actual debug-menu create/select/save/run workflow also
  completed an isolated capture. Player-mode source compilation passed; no
  player-mode link/runtime check was performed.
- Offline performance-session comparison uses
  `tools/compare_performance_sessions.py` (Python standard library). It joins GPU
  samples by original frame identity inside each recording, matches scene/settings
  cohorts across recordings, compares exact raw statistics and repeated-run
  variation, and writes Markdown/JSON reports with explicit compatibility and
  integrity findings. See [comparison usage and verdicts](docs/performance-sessions.md#comparing-recordings).
- Gameplay performance sessions, 2026-12-01: native MSVC Debug and optimized
  developer builds pass the profiler, session-recorder, CLI, telemetry and Vulkan
  correlation checks. RTX 4060 Laptop captures exported 240 optimized and 120
  validation-enabled Debug application/GPU frame pairs, including final in-flight
  results, with no dropped or failed records. The complete Debug CTest run has
  one failure: `scene_preparation_allocations`, on idle/moving/held gameplay
  updates. An isolated allocation executable with the original HEAD profiler
  object reproduces the same counts; this is not a full clean-HEAD rebuild.
  Player Release compilation of the changed application, recorder and renderer
  sources passed with developer tools off and warnings as errors; no Release
  link/runtime test was performed. See [performance sessions](docs/performance-sessions.md)
  for capture controls, output schema and timing/integrity definitions.
- Windows, 2026-11-24: the owner built `de8fba92` with MSVC 19.51 and
  reported that the build works. `dev-asan-check` passed all 139 tests at that
  commit, its first complete run. Later that day the owner built the `dev`
  preset with the parallel texture catalog scan and the `shadow.vert.glsl`
  rewrite and ran it; the scan took 0.5 s where it had taken 5.9 s. No test
  run was reported for that build. On 2026-11-25 the owner built `83af62f3`,
  which holds the optional renderer work of that day (bloom sampling the
  scene target in place, pipelines kept across a resize, the dead code
  removed, the energy-material helpers, the long scene-recorder functions
  split), and reported that everything looks fine and that all CI steps
  pass. Later that day the owner built `09c9c868`, which holds the cleanup
  that followed (the pipeline factory's named shader modules,
  `DrawInstanceBudget`, `appendTileFaces`, the one-shot helpers in the UI
  image upload and the ground chunk upload, three reformatted files), and
  reported that the build works. No test run was reported for it. Five
  shader files changed after that commit and have not been built on Windows:
  the alpha clamp in `mirror_energy.frag.glsl` and the explicit mip level in
  the shadow and atmosphere lookups.
- Asset streaming and startup, 2026-11-25: the per-frame publication
  budgets, the three load priorities, upload-ring backpressure, the startup
  content overlap, the lazy decoration mesh scan, the exact ground and cliff
  bodies and the overworld crossing warm were built on Ubuntu 24.04 with GCC
  13 and lavapipe as `ci-debug`, warnings as errors, on top of the island
  mist change below. All 140 tests passed, and a 100-frame
  `--require-validation` run of a new game reported nothing.
  `puzzle_editor_debug_ui` has failed once in an earlier run on
  `fencePaletteBuildsSeparatePartsAndKeepsRandomPreviewStable`, on the
  unchanged tree as well: "Randomize Fences" can draw the arrangement it
  started with. The changed engine files were also compiled, not linked or
  run, with the `ci-release` flags, where developer tools are off. None of
  this has been built on Windows or run on a hardware GPU. Measured on
  lavapipe under validation with a Debug build, counting frames because a
  software rasterizer's milliseconds mean nothing: puzzle 49 showed
  its 59 visible assets after 25 frames where it had taken 283, and its
  queue drained after 147 assets and 68 frames where it had been 309 assets
  and 309 frames; a new game's overworld showed its 140 visible assets after
  64 frames where it had taken 156, and spent 21 more on the 52 assets of
  the crossing warm and the first screen's puzzles. A crossing on the
  shipped map brings 9 to 32 models and two or three textures into view
  that the settled frame had not asked for; those are what the warm loads
  ahead. Resolving one drawn set took at most 12 ms in that Debug build,
  the first plan of a session had seven sets and later ones none to three.
  A publication cost about 2 ms on lavapipe. The owner's Debug evidence
  runs record about 0.7 ms on the RTX 4060, so the same budgets should
  publish more per frame on that machine; the `Visible assets ready` log
  line reports what it actually does.
- Island mist, atmosphere reconstruction and cloud light, 2026-11-25: the
  cloud light was built as `ci-debug` on Ubuntu 24.04 with GCC 13, on top of
  the mist, the reconstruction and the asset-streaming change above, with
  Ubuntu's Vulkan 1.3.275 headers and shaderc 2023.8 in place of the pinned
  SDK, and run on lavapipe. All 141 tests passed, and `--require-validation`
  runs of a new game and of puzzle 28 reported no error. The changed files
  were also compiled, not linked or run, with the `ci-release` flags. The
  owner committed the mist and the reconstruction as `41242f7e` without
  reporting a build or a test run; the cloud light, which came after, has
  not been built on Windows or run on a hardware GPU.
  Neither has had a synchronization-validation run, which needs the SDK's
  layer; neither adds an image or a barrier of its own. The mist costs one
  quarter-resolution integration of 24 steps and one full-resolution
  composite of nine taps a frame. Only a software rasterizer has timed any
  of it, so read **Global** and **Bounded volumes** under the atmosphere in
  the profiler on real hardware before trusting the defaults. The cloud
  light as built then is gone; the entry below describes the one that
  replaced it.
- Cloud light cut from the sky's clouds, 2026-11-30: built as `ci-debug` on
  Ubuntu 24.04 with GCC 13, with Ubuntu's Vulkan 1.3.275 headers and shaderc
  2023.8 in place of the pinned SDK, and run on lavapipe. All 146 tests
  passed, `sky_cloud_layer` being the new one, and `--require-validation`
  runs of a new game and of puzzles 15 and 28 reported no error. The changed
  C++ sources passed the Clang syntax check with the `ci-sanitize` flags.
  It has not been built with MSVC or run on a hardware GPU, and it has had
  no synchronization-validation run, which needs the SDK's layer. That
  matters more than it did for the cloud light it replaces, because this
  one adds an image, a render pass and two barriers of its own: the cloud
  light map, transitioned and cleared at the start of every frame. The
  barriers follow the atmosphere target's, and the ordinary validation
  layer accepted every layout. It costs one 512 by 512 draw of the three
  cloud banks a frame, about a twentieth of what the sky itself costs at
  2880 by 1800, and in exchange a lit fragment and a step through the
  mist each read one texel where they worked out two and three noise
  lookups. The shafts' look is a judgement made on software captures at
  1280 by 720: the owner has not seen it on the game's own display. No
  hardware has timed either; the map's draw is recorded with the frame setup,
  outside every profiler phase. `cloud_light` checks on a sheet at height zero
  that the sun is whole on at least 98 pixels in 100 with open sky behind them
  and dimmed on 97 in 100 with a cloud behind, at two times four minutes
  apart; lavapipe measured 99.8 and 99.5.
- Fog-of-war and outline fixes, 2026-11-26: the shadow-free fog of war, the
  blurred-solid depth and the outlines resting on the floor were built and
  run the same way, on top of `1f9c071a`. All 141 tests passed, and
  `--require-validation` runs of a new game and of puzzles 15 and 28 reported
  no error with MSAA off and at four samples. They have no regression test
  of their own: captures of the overworld's first screen and of puzzles 15 and 28 were compared by eye and by pixel difference. Not built on Windows
  or run on a hardware GPU. One fault is left: the fog column still spans
  absolute heights, zero to `fogOfWarHeight`, so anything on a board's
  third layer reaches its top and shows through it. Raising the height
  hides that and covers about 0.7 of a row more of the discovered board in
  front of the camera for every unit.
- Wider bloom and ambient motes, 2026-11-26: built and run the same way on
  top of the fixes above. All 142 tests passed, and `--require-validation`
  runs of a new game and of puzzles 15 and 28 reported no error with MSAA off
  and at four samples. The bloom's skirt has no regression of its own
  beyond `bloomMix` in `scene_draw_lanes`; `ambient_motes` covers the motes
  on the CPU. Both were looked at only in 1280 by 720 software captures, in
  which a mote is two or three pixels, so their defaults are a first guess
  for a larger display. Not built on Windows or run on a hardware GPU. The
  skirt adds two half-resolution passes of 21 taps each.
- Wind, the regenerated tile decorations and ambient life in the editors,
  2026-11-26: built and run the same way on top of `b76045c8`, and again
  after each of two later changes that made the decorations plainer, the
  last on top of `bb8980a4`. All 142 tests passed,
  `puzzle_editor_debug_ui` not every time: the Randomize Fences draw
  described above failed it in two of four full runs and in 2 of 32 runs on
  its own, each time on that one check. `--require-validation` runs of a new
  game and of puzzles 15 and 28 reported no error with MSAA off and at four
  samples. The 48 decoration models, their catalog and their palettes were
  written there by `tools/update_tile_decorations.py` under Blender 5.3's
  `bpy` module, and pass `tools/validate_tile_decorations.py`;
  `tools/make_tile_decorations.py`, run from an empty scene, wrote the same
  48 files byte for byte. The owner's Blender could not be reached for that
  step, so `assets/custom/source/tile_decorations.blend` and the three
  previews beside it still hold the kit from before this work. Opening that
  file in Blender and running the refresh script once brings them up to
  date and re-exports the models, from 5.0.1 this time. The sway has no GPU
  regression of its own: two `--evidence-animate` captures of one board,
  forty frames apart, were differenced, and the grass had moved while the
  stones and the ground had not. `scene_draw_lanes` covers `windLanes`,
  `gltf_dependencies` the `_WIND` reader, `presentation` the switch and the
  editors' ambient life, and `tile_decoration_assets` the models' weights.
  The look of the decorations was judged against the owner's reference
  pictures in 1280 by 720 software captures and in Cycles close-ups, at less
  than half the size they have on the owner's display, and the motion in
  stills, never in motion. Not built on Windows or run on a hardware GPU.
  The wind costs every model vertex one test of its weight, and the
  weighted ones three sines; the largest decoration is about 2,300
  triangles, up from about 1,500 before this work.
- Ground seams, 2026-11-27: built and run the same way on top of
  `e976850a`. All 143 tests passed, the new `ground_seams` among them, and
  `--require-validation` runs of a new game, of puzzles 15 and 28 and of the
  ground-rim fixture reported no error, the first three with MSAA off and
  at four samples. With the switch off, a capture of puzzle 15 matched one
  from before this work pixel for pixel, and `ground_seams` draws the plain
  lines on painted ground as well as the seams. Two paths were not seen
  drawing them: the Maker has no evidence run, and the run with
  `--ground-chunks` resolved no chunk, so the chunk pass rests on including
  the same fragment code. The look was judged against the owner's reference
  picture in 1280 by 720 software captures of puzzles 6, 15 and 28 and of a
  five-by-three board that filled the frame, where a tile is about 170
  pixels wide, a little under its size on the owner's display. Not built on
  Windows or run on a hardware GPU. A fragment of painted ground pays about
  thirty integer hashes unless it is far from every border; that cost was
  not measured, since lavapipe's timings say nothing about a GPU's.
- Action feedback, 2026-11-29: the dust of pushes and landings and the bump
  are in `fc18a3b3` and the shove in `466c6094`; the footsteps as they are
  now, found in the frame being drawn, were built and run the same way on top
  of that. All 145 tests passed, and Clang 18 took the seven changed sources
  with the `ci-sanitize` warnings. `--require-validation` runs of a new game,
  and of puzzles 15 and 28 each playing five keys, reported no error. The launch
  optimization of `8fe825bd` reached the folder before this did: merged with
  it, all 145 tests passed again, Clang took the changed sources again, and
  the run of puzzle 15 was repeated without error. `action_feedback` covers
  which actions raise a cue and when, which blocked steps a hero shows and
  what a shove does to its animation and its drawn facing, that a cue becomes
  particles, and a knight walked across a board through the real frame
  builder: a foot pushing off, a step every twenty-four frames, both feet set
  down as it stops, each where the bone is drawn to a ten-thousandth of a
  tile, and none in the air or while an undo walks it back. `footfalls` covers
  the tracker on a skeleton of two feet: the frame a foot comes down in, its
  place under a tile drawn every way one can be, heroes not on ground or not
  walking, a foot that shuffles, a walk fading out, a take-off, two heroes at
  once; and that each of the nine shipped heroes steps twice a loop in each
  walking clip at 30, 60 and 144 frames a second, where its bone is.
  `asset_requirements` checks that a board warms the sprites its manifest
  declares, and `command_line` the key script. Nothing checks the look. That
  was judged in 1280 by 720 software captures played by `--evidence-moves` on
  boards made for it and not kept, where a tile is 110 to 140 pixels wide:
  stills of a push, of a stone and of a hero landing from a ledge, and every
  frame in order of a walk ending at a wall, of a shove at a wall to the
  hero's side, and of a knight running each of the four ways, turning round at
  the board's edge, and stepping one tile at a time. The owner's recordings of
  a knight led each change to the footsteps. The first had each puff a tenth
  of a second ahead of the shoe that raised it, from a foot called down two
  frames early at the hero's middle. The second, with the puff by then beside
  the shoe, had no dust for the first stride of a run, nor any toward the
  camera. The first stride now has the dust of the foot that pushes off.
  Running toward the camera still shows next to none: the foot comes down
  under the hero, and a knight's helmet covers the place until the dust has
  faded. Running across the view, the puff of the foot nearer the camera shows
  at the shoe as it lands and the other foot's a few frames later, from behind
  the hero. A step of one tile raises three puffs, one where the hero leaves
  and two where it arrives. Only the knight was looked at, and the other eight
  heroes rest on the test. Frame by frame is not at speed, so the timing of
  the shove is a first guess, and so is how any of it feels under a hand;
  `ActionFeedbackConfig.hpp` has the tunables. A footstep's puff is hard to
  find at that size on ground in the sun and was sized for a larger display.
  No sound was added. The footsteps as they are now have not been built with
  MSVC or run on a hardware GPU; the launch overlap entry records a Windows
  `dev` build of `466c6094` that launched. Every board keeps four 256 by 256
  sprites resident for the dust; a push is six particles, a bump four, a
  landing six to eleven and a footstep one. A walking hero costs one more pose
  of its skeleton a frame on the processor, beside the one the renderer makes.
- A hero left facing what it shoved at, 2026-11-30: built as `ci-debug` on
  Ubuntu 24.04 with GCC 13 and run on lavapipe. All 146 tests passed, and
  Clang 18 took the three changed sources with the `ci-sanitize` warnings.
  `action_feedback` covers that the hero stays turned after the shove,
  through a held direction, a released one and a board put at rest; that
  neither the state nor the visual's facing changed; that a step, a shove
  the other way, an undo and a restart each do what the contract below
  says; and that another hero's action leaves it turned. A
  `--require-validation` run of a board made for it and not kept, played
  by `--evidence-moves`, reported no error, and its frames show a knight
  turn to the wall at its side, stand facing it for a second after the
  shove, and face the way it walks when it next takes a step. Not built
  with MSVC, and not seen at speed. A hero carrying another unit was not
  looked at: by the contract it turns under what it carries, which stays
  as the rules have it.
- Lights that light, 2026-11-30: built as `ci-debug` on Ubuntu 24.04 with
  GCC 13 on top of `e3da2e0e` and run on lavapipe. All 153 tests passed,
  and Clang 18 took the eight sources that changed or include what did
  with the `ci-sanitize` warnings. `effect_lights` covers where each
  kind's light stands and its colour, brightness and reach; a jet that
  grows, fades, flickers, passes through a portal or is long enough for
  two lights, and that one becomes two without a jump; a gate half
  closed, open or an enemy's, and a row of cells sharing a light; that
  the frame's own lights stay, the order in which the kinds keep theirs
  and that the choice follows neither a flame's flicker nor chance; and
  the fade at the edge of the view. `--require-validation` runs at four
  samples reported no error on a board made for it and not kept (a turret
  firing along a row into a wall, two portals, a row of three gate
  cells), on puzzle 15 as it opens (a gate), on `puzzle49` (a jet
  through a pair of portals onto an ice block) and on `puzzle32`,
  whose turrets have nothing to fire at. The board was captured with the
  switch on and off: the ground along the flame gains warm light, the
  ground at each doorway violet and the ground around the gates teal.
  Those frames, at 1280 by 720 and drawn in software, are all that was
  looked at, so each kind's brightness and reach is a first guess, and
  the flicker was not seen in motion. Not built with MSVC and not run on
  a hardware GPU: what up to eight more unshadowed lights cost there is
  not measured. `tests/PhysicalAudioTests.cpp` at `e3da2e0e` did not
  build under GCC (`-Werror=range-loop-construct`); it takes its pairs by
  reference now.
- Island shadow on the cloud sea, 2026-11-30: built as `ci-debug` on
  Ubuntu 24.04 with GCC 13 on top of `08807631` and run on lavapipe. All
  155 tests passed, and Clang 18 took the ten sources that changed or
  include what did with the `ci-sanitize` warnings. `island_shadow` covers
  which tiles cast; the shadow's shape and soft edge under a sun overhead;
  a slanting sun, a wall's top and a slab in the air; the drop; the view a
  grid is given; that a pan leaves every node two views share as it was;
  the larger nodes of a wide view; what the cache keeps and what makes it
  fill again; and the grid's size against `IslandShadow.glsl` and
  `SceneFrame.glsl`. It prints what a fill costs: about 0.4 ms in this
  unoptimized build for an island of 3,258 tiles. `island_shadow_render`
  (`sokoban_preview_rendering_tests --island-shadow`, evidence in
  `out/island-shadow-evidence`) draws two slabs under the sky with the
  shadow at full strength and asks the CPU twin about the ray of every
  sky pixel: of the 177,081 the twin calls open none changed, all 7,756
  it calls whole shadow lost a third of their light or more, and no pixel
  of the slabs changed. `--require-validation` runs at four samples of
  `puzzle32` and `puzzle49` reported no error. Those two
  puzzles were looked at against the same frames without the shadow, at
  1280 by 720 and drawn in software, and so was the fixture. In both
  puzzles the board fills the view, and what shows is the cloud under the
  board's near and right-hand edges gone from pale peach to a duller
  blue-violet, a pixel's three channels losing 50 between them at the
  most; the fixture, with sky all round, shows a whole soft patch
  down-sun of its slabs. Whether the edge alone reads as a shadow at the
  game's own size, and how the patch looks while the overworld's camera
  pans, was not seen. The defaults (strength 0.65, below 0.5, drop 2.5,
  softness 1.8) were chosen from three rounds of such captures. Not built
  with MSVC and not run on a hardware GPU: the sky reads nine nodes of
  the grid for nearly every pixel of the view, and what that costs there
  is not measured.
- Smoother shadows in the mist, 2026-12-01: on the owner's display the
  island's shadow through the mist had a dotted weave and stepped edges.
  Built as `ci-debug` on Ubuntu 24.04 with GCC 13 on top of the island
  shadow above and run on lavapipe. All 155 tests passed, and Clang 18
  took the five changed sources with the `ci-sanitize` warnings.
  `atmosphere_math` holds `atmosphereMarchDither` to a texel's parities
  and shows that the composite's weights take it out whole.
  `--require-validation` runs at four samples reported no error on
  `puzzle49` and on a board made for it and not kept: an island
  three tiles square with open sky under it, as in the owner's picture.
  On that board the weave was measured as how far the mean difference
  from a 17-pixel blur spreads over the sixteen places a pixel can have
  in the old dither's tile, on the sum of the three channels. Inside the
  shadow it fell from 0.58 of a level to 0.09, and in open mist from 0.28
  to 0.02; with one shadow tap a step in place of four it is 0.36 inside
  the shadow. `puzzle49`, whose board fills the view, changed by
  six levels at the most. All of it was looked at in 1280 by 720 software
  captures enlarged three times, and as the difference from a nine-pixel
  blur enlarged twenty-four times, in which only the capture's own 8-bit
  steps are left. Not built with MSVC, not run on a hardware GPU and not
  seen on the owner's display. Every medium now reads the shadow map four
  times a step where it read it once, 96 reads to a quarter-resolution
  pixel for the mist and 64 for the atmosphere, and no hardware has timed
  that. `islandMistShadowSoftening` at 0.15 is a first guess.
- Heroes pushing heroes, 2026-11-27: built as `headless-tests` on Ubuntu
  24.04 with GCC 13, on top of the uncommitted action feedback work, with
  `-DSDL_X11=OFF -DSDL_UNIX_CONSOLE_BUILD=ON` because that machine lacked
  SDL's X11 headers, from a copy of the tree whose `assets/` held only
  `manifest.json` and `animation_catalog.json`. Of the 111 suites, 94 passed,
  among them `rules`, `gameplay_session`, `gameplay_loop`, `action_plan`,
  `presentation`, `action_feedback`, `state_delta`, `reservation` and
  `solution_replay` with all 30 recordings; the other 17 need fonts, models
  or textures and could not run there. `Rules.cpp` and
  `GameplayPresentation.cpp` also compile under Clang 18 with the warning
  gate. The new checks in `rules`, `gameplay_session` and `presentation`
  fail on the code from before the change. Not built on Windows, no Vulkan
  suite run, and not played: nobody has pushed the Knight on puzzle 28 with
  the game open yet. Every recorded solution still replays, but any hero
  with push power can now move any other hero, so puzzles with several
  heroes may have solutions their recordings do not use.
- Launch overlap, 2026-11-28: the Vulkan instance created on a worker, the
  deferred texture requirement and the split window phases were built on
  Ubuntu 24.04 with GCC 13 and lavapipe as `ci-debug`, warnings as errors,
  on top of `fc18a3b3` and the uncommitted action feedback and footfall
  work. All 145 tests passed, as they did on that tree before the change,
  and seven `--require-validation` launches of a new game exited cleanly.
  The changed engine files were also compiled, not linked or run, with the
  `ci-release` flags. On 2026-11-29 the owner built `466c6094` as `dev`
  with the MSVC 14.51 toolset, which adds the footfall work to these
  changes, and two `--smoke-frames 2` launches exited cleanly; no test run
  was reported for that build. On the RTX 4060 laptop, with a warm disk,
  device setup took 55 and 66 ms where the build before it had taken 239.
  The main thread no longer creates the instance, which had cost it 110 ms
  and which a worker now does in 74 to 79 ms during gamepad start-up, and
  no longer waits for the texture count, which had cost 68 ms; neither the
  startup task nor render resources waited for the catalog. Construction
  took 1264 and 1314 ms against 1341, less of a gain than the waits
  removed, because `input-prompts` took 227 and 299 ms against 92. That
  phase parses a few XML files on the main thread, in 12 ms when nothing
  runs beside it, while the texture scan runs on the task workers. Over
  four launches it took longer the earlier in the scan it began: 92 ms
  when it began 272 ms in, and 192 to 299 ms when it began 111 to 154 ms
  in, so a window that comes up sooner makes it slower. Of the old
  `sdl-init`, video is 24 to 34 ms and gamepads 134 to 200; of the old
  window `create`, 86 ms is the Vulkan loader's first call, which `Window`
  now makes itself. `out\build-launch-check.cmd` configures and builds
  `dev` inside the Visual Studio environment and makes the two launches;
  `cmake --build` on `out/dev` from a shell without that environment makes
  CMake discard the cache and the object files. Later that day the small
  startup files moved onto the worker chain and the instance worker took
  over the loader's first call, built as `ci-debug` on Ubuntu 24.04 with
  GCC 13 and lavapipe on top of `466c6094`: all 145 tests passed, as they
  did before the change, and nine `--require-validation` launches exited
  cleanly. Clang 18 read the changed sources with their `ci-debug` flags
  and `-Wshorten-64-to-32 -Wimplicit-int-conversion
  -Wimplicit-float-conversion` and raised nothing, and the changed engine
  files compiled, without linking, with the `ci-release` flags. Two cores
  and a software rasterizer show no gain from that step, having no idle
  core for the workers: construction took 1.71 to 1.98 s against 1.75 to
  1.79. The owner then built `8fe825bd`, which holds that step, as `dev`
  with the MSVC 14.51 toolset and made two `--smoke-frames 2` launches.
  Both logs run to a normal shutdown without the early instance being
  replaced, and their one error line is the loader failing to open a
  layer manifest that an Epic overlay left registered, as in every
  launch on that laptop; no test run was reported for that build. The
  second launch is the one to compare with the warm launches of `466c6094`:
  1196 ms to construct and 1276 ms to the first frame, against 1264 and
  1314 ms and 1347 and 1394 ms. The first followed the link directly and
  took 1707 ms, slower also in phases the step did not touch, the puzzle
  catalog taking 98 ms against 28. In the second launch the window took 218
  ms against 293 and 336, the loader call costing the main thread 4 ms
  where it had cost 86, and the main thread waited 21 ms for the small
  files, which loaded in 23 ms ahead of the scan. The gain is well short of
  the 350 to 430 ms taken off the main thread because the renderer now
  starts as the texture scan does. Swapchain creation, which had run mostly
  after the scan, ran wholly beside it and took 515 ms against 324 and 348,
  and UI resources took 471 ms against 270. The scan parses every glTF
  document on all the task workers for about 0.6 s, and across the three
  warm launches swapchain creation fits about 285 ms of work that advances
  at a little over half speed while the scan runs. Render resources waited
  69 ms for the startup task, which had waited 54 ms for the catalog. One
  warm launch is a thin sample.
- Texture catalog cache, 2026-11-29: the catalog kept between launches was
  built as `ci-debug` on Ubuntu 24.04 with GCC 13 and lavapipe on top of
  `ba26ba40`. All 145 tests passed, and nine `--require-validation` launches
  of a new game against one save directory exited cleanly, their logs
  showing each case in turn: no file, a reused catalog, a document written a
  moment before, a changed document and a damaged file. A launch that reused
  the catalog spent 5 ms in `texture-catalog` where one that scanned spent
  111 to 236, and writing the 98 KB file took 2 to 7 ms. The changed engine
  files also compiled, without linking, with the `ci-release` flags, and
  Clang 18 read the changed sources with their `ci-debug` flags and
  `-Wshorten-64-to-32 -Wimplicit-int-conversion -Wimplicit-float-conversion`
  and raised nothing. Construction took 1.26 to 1.47 s whether the catalog
  was reused or not: two cores and a software rasterizer are bound
  elsewhere. The owner then built it as `dev` with the MSVC 14.51 toolset on
  top of `ba26ba40` and made four `--smoke-frames 2` launches, whose logs
  all run to a normal shutdown with only the known loader and shader-output
  messages; no test run was reported for that build. After a warm-up launch
  the script deleted the file. The launch that then scanned took 1243 ms to
  construct and 1314 ms to its first frame, and the two that reused the
  catalog 952 and 973 ms and 1021 and 1044 ms. `texture-catalog` took 16 and
  18 ms against 647, and writing the file 14 ms. Most of the gain is in what
  had run beside the scan: swapchain creation took 345 and 367 ms against
  535, UI resources 287 and 291 ms against 527, and render resources no
  longer waited for the startup task, which had cost 58 ms. The laptop's
  staged documents carry their sources' modification times after a restage,
  so a kept catalog outlives one there; on Linux all 395 took the time of
  the restage.
- Narrowing gate, 2026-11-29: `-Wshorten-64-to-32` joined the Clang warnings
  after the owner's MSVC build stopped on a `size_t` passed as a `uint32_t`.
  Clang 18 raised it nowhere in the tree: every first-party source was read
  without generating code, 317 with their `ci-debug` flags and 316 with their
  `ci-sanitize` flags, and so were the seven ImGui sources that are compiled
  with the project's warnings. With the offending field put back as it was,
  the `ci-sanitize` compile of `Footfalls.cpp` and of its test failed on the
  two lines MSVC would have, and as fixed both compiled. GCC's flags are
  unchanged and `ci-debug` built. No Clang preset was built whole or run, and
  `ci-tidy` and `ci-fuzz` were not configured.
- Linux, 2026-11-19: every CI preset was built and run on Ubuntu 24.04 with
  GCC 13, Clang 18 and lavapipe: `ci-debug` with its 240-frame validation
  capture, `ci-release`, `ci-dev-fast`, `headless-tests`, `ci-sanitize` with
  leak detection, `ci-tidy` and `ci-fuzz`. All passed, with no clang-tidy
  findings. After the changes of 2026-11-20, `ci-debug` with its validation
  capture, `ci-release`, `ci-dev-fast` and `ci-sanitize` were rebuilt and
  passed again, and clang-tidy was rerun on the files those changes touched.
  After the renderer fixes of 2026-11-22, `ci-debug` with a 60-frame
  validation run, `ci-release`, `ci-dev-fast` and `ci-sanitize` were rebuilt
  and passed, and clang-tidy was rerun on the touched files.
- Python: `tools/run_python_tests.py`, `tools/check_pbr_art_pass.py` and
  `tools/validate_current_ground.py` pass from a tree with LF line endings.
  The ground validation also passes on the Windows working tree, where the
  cap tables have CRLF.
- GitHub Actions has not been confirmed green since these fixes. Check the
  latest run before relying on it.

Known limitations:

- CI renders on lavapipe, and hosted Windows runners have no Vulkan ICD.
  Real-device, display, controller, signing, upgrade and uninstall acceptance
  is manual; see
  [packaging/ReleaseValidation.md](packaging/ReleaseValidation.md).
  A passing package fixture is not acceptance of a newly produced shipping
  ZIP. Follow the full release checklist before publication.
- Synchronization validation runs in CI as its own 60-frame step of the
  Debug job, with the SDK's layer. To run it locally, set
  `VK_LAYER_VALIDATE_SYNC=1` and run the smoke command with
  `--require-validation`. Layers 1.4.357 and 1.4.363 report nothing on the
  smoke run, on an evidence run with `--evidence-msaa 1`, or on the thumbnail
  bake, so any hazard is a regression. The 1.3.275 layer that Ubuntu 24.04
  packages ignores that variable and wrongly reports two classes: the depth
  resolve reading multisampled depth that draws of the same rendering pass
  wrote, and a geometry upload writing one range of an arena buffer while an
  earlier frame's indexed draw reads another. No hardware GPU has run it yet.
- GPU regressions compare 8-bit captures, and a software rasterizer can land
  one rounding step away from a hardware GPU. When a tolerance has to allow
  for that, state the reason in the test.
- `thumbnail_loading_budget` has a 30-second limit and takes 25 to 30
  seconds on a two-core machine with lavapipe, where it has timed out once.
  A timeout there on a slow machine is not a regression by itself.
- Optimized GCC builds print `-Warray-bounds`, `-Wmaybe-uninitialized` and
  `-Wstringop-*` reports from inlined standard-library code. They are
  deliberately not errors (see `sokoban_enable_warnings`); every other
  warning is.
- Debug runs on the development machine print a loader error for a missing
  Epic overlay manifest and unused shader-output warnings at location 10.
  Both predate the current renderer work and are not validation failures.
- Native tools need unsandboxed access locally: sandboxed MSVC reports C1902
  for its PDB server, and sandboxed content staging reports access denied
  while resolving its output directory.
- Player profiles use a fresh-start policy for older formats rather than
  migrations. Define compatibility before promising public-release save
  upgrades.
- Source models require a restart after edits.
- Text supports the configured fallback scripts; color emoji and
  bitmap-only fonts are not implemented. Additional scripts need licensed
  fallback fonts, and none is bundled for Chinese, Japanese or Korean.
- Campaign, puzzle and mood names are not localized, and lectern prose is
  only where a language file's `campaign` object has the authored text; see
  Localization contracts.
- Maker decoration controls are documented in [README.md](README.md); the
  in-game Help covers the remaining Maker controls.

Ground kit. `assets/custom/source/ground_modules/README.md` is the authoring
reference for the 240 native bodies and 310 caps: revisions, editable groups,
export commands and the square, bottom and floating selections. Use
`python tools/validate_current_ground.py` for the current kit. It runs from a
clean checkout using the tracked source-bound
`assets/custom/source/ground_modules/current_source_audit.json.gz`, native
source, exports and cap tables, and binds the cap tables by content, so LF
and CRLF checkouts agree. After native edits and finalized exports, refresh
that bundle with `tools/snapshot_current_ground.py` in background Blender,
then rerun the audit. `tools/validate_regular_relief.py` and
`tools/validate_ground_shoulders.py` keep historical retention proofs: they
deliberately enforce their earlier exact geometry and need ignored local
snapshots under `out/ground-modules/`. Keep the frozen construction
collections (`GroundRegularReliefConstructionSources`,
`GroundShoulderConstructionSources`, `GroundModuleConstructionSources`)
intact and out of runtime exports.

Feature-by-feature validation narratives from before 2026-10-16 were removed
from this section on 2026-11-20. They are in Git: `git log -p -- HANDOFF.md`.
The rules they stated are in README.md, in the READMEs under
`assets/custom/source/` and in the contract sections below; the few that
were recorded only here moved into those sections.

## Text and lectern contracts

- Measurement and drawing share cached `TextLayout` results. Keep shaping,
  bidirectional ordering, grapheme boundaries and line breaking consistent;
  never split UTF-8 or a binding chord while wrapping lectern text.
- `FontAtlas` owns pinned HarfBuzz/FreeType integration and the analytic encoder.
  Upgrade the HarfBuzz GPU encoder and `shaders/include/HbGpu.glsl` together.
  Preserve fallback-face em scale, weight and baseline conventions. Detailed
  atlas budgets and lifetime rules are in [docs/text-rendering.md](docs/text-rendering.md).
- Atlas changes use fence-owned upload buffers and ordered sampling/write
  barriers. Runtime glyph insertion must not require queue/device idle.
  The display target remains at least native window resolution independently
  of scene render scale, including the docked Game Viewport.
- Input action names, saved keys, labels, aliases, contexts and defaults come
  from `InputActions.def`. Lectern tags resolve that registry and the current
  bindings/device theme. Unknown or unbound actions show an inline error.
- Reading a lectern pauses gameplay when there is no movement input. Walking
  away closes it; Activate or Back closes it and requires movement release
  before reopening the same book. Font limits live in `ui/LecternConfig.hpp`.

## Localization contracts

- Everything a player reads is a row in a registry and is read with `tr()`
  (`engine/Text.hpp`). Logs, exception text, developer tools and anything
  written to a file stay English and do not go through it.
- A registry is a domain: one table of key and English. `Common`, `Shell`,
  `Maker`, `MakerHelp` and `MakerGuide` are `.def` files under
  `src/engine/text/`, each with an enum beside it (`ShellText::SlotEmpty`).
  `Controls` is `InputActions.def`, keyed by an action's saved name;
  `Heroes` is `characterRoster`, keyed by the name board files use; `Tiles`
  is the tile table, keyed by `tileTypeDisplayName` with everything but
  letters and digits removed. `Localization.cpp` lists them. Append rows.
  A key is what a language file names, so renaming one, or a tile, orphans
  its translations and staging fails until the files follow.
- English is compiled in. `tr()` returns it when no language is active or
  the language lacks the entry, so text exists before content loads and a
  half-translated language is usable. Language tables are never freed: a
  view from `tr()` stays valid for the process, in the language it was read
  in. Do not keep one across frames if it should follow a language change.
- Never build a sentence by joining pieces. Register the whole sentence
  with `{name}` placeholders and fill it with `trf`. A counted string is
  `SOKOBAN_TEXT_PLURAL(Id, "one", "other")` read with `trn`, which picks the
  language's CLDR category; `pluralCategory` lists the languages it knows
  and counts any other as English does.
- Drawing code that runs every frame must not allocate;
  `scene_preparation_allocations` and `maker_frame_allocations` hold the menus
  and the Maker to that. `trf` and `trn` return `std::string`; a label rebuilt
  every frame passes the UI's frame arena first (`trf(ui.frameArena(), ...)`,
  `joinText`, in `ArenaText.hpp`) and gets a view good until the next frame.
  `TextBuffer<N>`, `formatTextTo` and `trnTo` are for places with no arena.
  Size the buffer for the longest translation: text that does not fit is cut
  at a character boundary, silently.
- A table built before a language is known holds `Text`, never a `tr()`
  result: `Text` is a registered string read on use, or `Text::fixed` for
  text that is the same everywhere. A namespace-scope or `static` table
  initialized with `tr()` would freeze in English. `OptionsMenuChoice`,
  `makerHelp::Row` and the Maker's palette tables are the model. A table
  local to a function may hold `tr()` results if it is not `static`.
- A sentence is one row. Never join fragments around a name or a number:
  register the sentence with `{placeholders}` and fill them with `trf`, or
  with `trn` and a `SOKOBAN_TEXT_PLURAL` row when a count decides the
  wording. Two complete sentences may be joined with a space.
- `tr()` returns a view. Where a `std::string` is needed, write
  `std::string(tr(...))`, and write it on both sides of a `?:` whose other
  side is a `std::string`: `condition ? tr(A) : name + suffix` compiles to
  a view of a temporary.
- A palette group's `name` in `EditorTilePalette.hpp` identifies the group
  to developer tools and tests and stays English; the Maker shows
  `editorTilePalette::localizedName`. `makerTileGuide::name` is the
  localized name of a tile as the palette shows it, and the tile guide's
  `aliases` are English search keywords that are never shown.
- Exception text a player can read because a Maker dialog shows `what()`
  (a draft name that is taken, a file that is not a draft) is registered
  and thrown as `std::runtime_error(std::string(tr(...)))`. Other exception
  text and all logs stay English.
- `InputActionDefinition::label`, `tileTypeName`, `tileTypeDisplayName` and
  the roster's `displayName` stay English, because lectern markup, files,
  developer tools and tests refer to them. What a player sees comes from
  `inputActionLabel`, `tileTypeLocalizedName` and `characterLocalizedName`.
- A language is `assets/localization/<tag>.json` (format 1: `language`,
  `name`, optional `comment`, and `strings` by domain and key; a counted
  string is an object of plural forms) and its tag in
  `config::shippedLanguages`. Staging copies exactly those files and fails
  on a key or domain the registry lacks, a placeholder or `<!action!>` tag
  that differs from the English (tags are compared as written), a plural
  form the language does not use, or a counted string without `other`. The
  game applies the same checks, logs a file that fails them and leaves that
  language out; a language file is never a reason for a launch to fail. A
  missing entry is not an error: the `Language pt-BR: N of M strings
  translated` log line counts the rest.
- Campaign prose is content, so it has no registry row. A language file's
  optional `campaign` object maps lectern text as authored to its
  translation, and `localization::campaignText` returns the translation
  when the active language has one and the authored text otherwise. Only
  reading a lectern calls it; the Maker edits the authored text. Its
  `<!action!>` tags are checked like any other. Rewording a shipped lectern
  orphans its translations, which the `localization` test reports.
- `sokoban_content_tool --language-template <file>` writes every key with
  its English, which is what a translator starts from.
- The saved choice is `settings.locale.language`, a BCP 47 tag; absent
  follows the system. `Application::applyLanguage` resolves it against
  `SDL_GetPreferredLocales`: the same tag, then the same language from
  another country, then English. The Language row in Options lists "System
  default", English and each installed language under its own name.
- Developer builds also install the pseudo-language `qps-ploc`: accented,
  padded English in brackets. Text on screen without brackets did not come
  through `tr()`; text that is cut has no room for a longer language.
- The fatal error dialog is UTF-8 handed to `MessageBoxW`. Do not go back
  to `MessageBoxA`, which reads it in the system code page.
- Next step: a native speaker's review of `pt-BR.json`, with the Maker open
  in Portuguese and in the pseudo-language to find labels that no longer
  fit. After that, campaign and puzzle names, which need a place in the
  campaign format rather than in a language file.

## Build and validation

Inner development loop (Ninja, Debug, editor tools; open the folder in Visual
Studio or use a Developer PowerShell):

```powershell
cmake --preset dev
cmake --build --preset dev        # sokoban and its content only
cmake --build --preset dev-all    # plus the test runners
ctest --preset dev
```

`--preset release` (and `release-all`, `ctest --preset release`) is the same
Ninja build optimized, in `out/release`, without editor tools. The
`dev-check`, `dev-fast-check` and `release-check` workflow presets each
configure, build all targets and run their tests.

`dev-asan` (`cmake --workflow --preset dev-asan-check`) is the Debug build
under MSVC AddressSanitizer, in `out/dev-asan`. `SOKOBAN_ENABLE_SANITIZERS`
with MSVC adds `/fsanitize=address` to Sokoban's own targets, removes `/RTC1`
from the Debug flags of the whole tree and turns incremental linking off,
because cl and link refuse those beside ASan. The standard library's
container annotations are disabled so that instrumented objects link with
the uninstrumented third-party libraries. There is no UBSan and no leak
detection on MSVC. This configuration was written on Linux from Microsoft's
documentation and has not been built yet; treat its first run as the test of
the configuration itself.

Optimized authoring uses `dev-fast`: RelWithDebInfo with the full editor, live
tuning, profiler, source-content paths, automatic recordings and debugger
symbols, without Vulkan validation. `dev-fast-all` builds every target;
`ctest --preset dev-fast` tests it; `cmake --workflow --preset dev-fast-check`
does all three steps. Run `out/dev-fast/RelWithDebInfo/sokoban.exe`.
`SOKOBAN_ENABLE_DEVELOPER_TOOLS` enables tools in Debug and RelWithDebInfo;
Release and MinSizeRel remain editor-free, and shipping/headless force it off.
Keep `SOKOBAN_DEVELOPER_TOOLS_ENABLED` as the single CMake condition for the
public class-layout flag, developer sources and source-content paths.

Full Windows validation build (the Visual Studio generator, as CI uses):

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Debug --parallel 4
ctest --test-dir build -C Debug --output-on-failure --no-tests=error --timeout 120 -j 4
cmake --build build --config Release --parallel 4
ctest --test-dir build -C Release --output-on-failure --no-tests=error --timeout 120 -j 4
```

Vulkan-free build using the same production libraries and test declarations:

```powershell
cmake --preset headless-tests
cmake --build --preset headless-tests
ctest --preset headless-tests
```

Use `-DSOKOBAN_WARNINGS_AS_ERRORS=ON` for a local warning gate. CI enables it
for both GCC/Clang and MSVC. The compilers do not gate the same things. MSVC's
`/W4` rejects a 64-bit integer handed to a 32-bit one, `size_t` to `uint32_t`
above all (C4267). Clang builds carry `-Wshorten-64-to-32` for that, so
`ci-sanitize` stops on it, and `ci-tidy` and `ci-fuzz` report it. GCC has no
warning that narrow, only `-Wconversion`, so `ci-debug`, `ci-release` and
`ci-dev-fast` let it through. Work checked only with GCC needs one Clang
compile before it is handed over: configure `ci-sanitize` and run each changed
source's command from its `compile_commands.json` with `-fsyntax-only` in
place of the output and the precompiled header's `-include-pch` left out. That
needs nothing built; asking Ninja for the objects builds everything their
targets depend on first. The Linux Debug job performs the standalone 240-frame
render under Vulkan validation. Linux Release runs the registered CTest device
smoke without the separate validation-frame command. Hosted Windows runners
build and run the SDK-independent and packaging tests but omit device smoke
because they do not provide a Vulkan ICD.

CI (`.github/workflows/required-tests.yml`) runs one Linux job per preset:
`ci-debug`, `ci-release`, `ci-dev-fast`, `headless-tests`, `ci-sanitize`
(Clang with ASan, UBSan and leak detection), `ci-tidy` and `ci-fuzz`. It also
runs MSVC Debug, RelWithDebInfo and Release, the Python regressions on
Windows and Ubuntu, and a line-ending check. To reproduce a Linux job,
configure and build its preset; for the five presets with tests, then run
`ctest --preset <name>` under `xvfb-run` with `VK_DRIVER_FILES` pointing at
lavapipe. The jobs depend on these rules:

- The Debug Linux jobs first run `tools/check_core_is_vulkan_free.sh`, which
  compiles every `sokoban_core` source by hand. A new third-party include
  directory for core must be added to that script as well as to CMake.
- Clang-tidy treats every finding as an error, and a library that fails
  stops the targets that depend on it, so one run can hide later findings.
  Run the complete `ci-tidy` preset to zero before pushing. Suppress only
  with `// NOLINT(<check>)` on the reported line, next to the reason.
- `tests/lsan.supp` is applied to every test labelled `vulkan`; give a new
  GPU suite that label. Sanitizer builds multiply every test's time limit by
  four.
- The Python steps run from a fresh checkout. A test must create the `out/`
  subdirectory it uses, and no check may depend on the line endings, or on
  the last floating-point digits, of the machine that produced a tracked
  file.

Test suites are declared with `sokoban_add_test` and linked into shared
runners (`sokoban_tests`, `sokoban_vulkan_tests`); CTest runs
`<runner> <suite>` in a separate process per suite. A suite that changes
process-wide state must be `STANDALONE`, as `player_profile` is.
Sanitizer builds default to one executable per suite
(`SOKOBAN_TEST_RUNNERS=OFF`) because GNU ld's memory for an instrumented
runner exceeds ordinary CI runners.

Development content staging is incremental: `sokoban_content` skips an
unchanged tree using `<config>/assets.stage-record` and takes BC7 textures
from `content-cache/<config>/`. The cache key must describe everything the
encoder's output depends on. Change
`compressedTextureEncoderRevision` whenever `buildBc7Ktx2` would produce
different bytes for the same input. Shipping presets set
`SOKOBAN_INCREMENTAL_CONTENT=OFF` and stage from scratch. `sokoban_bc7enc16`
is built with Release flags in every configuration from
`cmake/bc7enc16/`.

The persisted rim stage was verified with `dev-fast-all`, all 102 optimized
CTest suites (the two Windows missing-audio-path suites passed outside the
filesystem sandbox), and a `dev` validation capture. Geometry staging produced
26 artifacts / 1,304 cap surfaces / 2,821,840 bytes; a subsequent stage skipped
the unchanged package. puzzle 24, puzzle 15 and the initial
overworld imported all 44, 46 and 138 resolved caps respectively. Their scene
and SSAO images, plus the live-only rim fixture, match the prior runtime-cache
captures pixel for pixel. The 240-frame Debug capture exercised 44 baked caps
with zero VUID messages; existing loader/unused-shader-output diagnostics remain.
Local evidence is under `out/ground-geometry/processed-artifacts/` (ignored).

For shipping artifacts and human GPU acceptance, follow
[`packaging/ReleaseValidation.md`](packaging/ReleaseValidation.md). A package is
acceptable only after the bounded package gate succeeds from a fresh extraction
and the required real-device checks are recorded.

## Repeated benchmark contracts

- `tools/run_performance_benchmarks.py` accepts explicit before/after executable
  paths and a solution or recorded-input route. Runs are sequential AB/BA pairs,
  including warmups in the alternating schedule. Each launch gets its own
  capture root and fresh save/cache parent. Discarded warmups are verified and
  retained, but never enter the measured comparison.
- Freeze route bytes and selected solution files once and pass absolute snapshot
  paths to both builds. Editing an original afterward cannot change the workload;
  changing consumed snapshots, command-input scripts, executables, adjacent
  libraries or runtime assets fails the experiment. Runtime assets come from
  `assets/` beside each executable, independently of cwd.
- Preserve full SHA-256 inventories before/after every launch, relevant runtime
  environment controls, argv, cwd, exit codes, UTC times and logs. Full hashing
  warms filesystem pages. Warmups cannot preserve another process's GPU assets
  or its isolated per-run pipeline cache; no cold-cache claim is made.
- Output roots are new and exclusive. Fsync the append-only journal and atomically
  publish manifest transitions. A failed/timeout/cancelled process or invalid
  capture stops remaining runs and forbids a comparison of a successful subset.
  A killed runner leaves an unfinished manifest/journal for diagnosis; runs are
  not silently retried or resumed.
- Require clean process exit, exactly one complete capture and matching verified
  replay provenance for every warmup and measurement. Final comparison retains
  all hardware/settings, sample, cohort, workload and measurement guards. Each
  run has equal weight; median/range/MAD and overlapping run ranges describe
  variability, not statistical significance. A completed benchmark can still
  produce an inconclusive performance verdict.

## Performance outlier contracts

- Raw session rows are the statistical population. `tail5_mean` and `tail1_mean`
  average exactly the largest `ceil(N/20)` and `ceil(N/100)` valid durations;
  higher frame times are slower. Never infer full-session scope percentiles from
  selected CPU traces. `tools/analyze_performance_outliers.py` writes exact tail
  IDs, neighbors and diagnostic links; comparison keeps its existing guards.
- Session `outliers.json` and `outliers.trace.json` retain bounded top-eight
  examples for application time, intervals, GPU frame time, shared GPU particle
  time and the largest individual effect CPU scope. Each requests adjacent CPU
  frames. Missing/truncated history and optional diagnostic failure remain
  explicit and separate from numeric capture integrity.
- Preserve both interval IDs: the metric row ends the interval;
  `interval_frame_id` identifies the preceding frame. Delayed GPU rows retain
  their original submitted ID. CPU trace `frame_id` is the collecting snapshot,
  while `origin_frame_id` identifies a scope's starting frame. GPU durations have
  no fabricated CPU clock alignment.
- Call `CpuProfiler::beginCaptureEpoch()` at Application run startup. The editor
  and isolated route runner can reuse frame IDs within one process; epochs reject
  old buffered/in-flight scopes and preserve new nesting depth.
- CPU trace windows end after rendering, before post-render maintenance,
  profiler processing, capture collection and pacing. These costs still appear
  in numeric regions/intervals. Copying snapshots is recorder overhead.
- Effect counts describe the actual main gameplay/Maker source primitives,
  before culling, tessellation or texture readiness. Unmeasured views serialize
  null. Reset emission/render counters once per frame, including pauses. Flames
  share GPU particle batches and lighting with other effects; do not label
  `scene_particles` as flame-only GPU milliseconds.

## Gameplay route contracts

- Solution-based routes are the primary selection workflow: **Session →
  Performance Routes...** edits named, ordered puzzle selections in
  `profiling/routes`. `--solution-route <file>` runs a definition headlessly
  with respect to input (the real game still renders). A missing, stale or
  failing solution rejects the whole plan. Discovery never reconciles or
  rewrites `solutions/`.
- `SolutionRoute` preflight compiles production GameplayLoop inputs, deltas,
  and mechanical state fingerprints for each frame. Format 6 preserves the
  recorded timing and draft or campaign win semantics. The timing policy is
  `solution_frames_v1`. Every puzzle begins at its authored state; setup and
  direct jumps between puzzles are outside measured frame work.
- Each solution route run reserves fresh scratch saves, suppresses ordinary
  campaign advancement/solution recording, and completes all selected puzzles
  before producing verified proof. UI launches destroy the editor's Application
  before constructing the isolated benchmark, and carry current user settings;
  CLI launches use default settings. Playback deltas are final simulation time,
  so simulation speed is fixed to 1. Unsaved editor work blocks UI launch.
- Solution proof declares `route_mode=solution_replay`, exact selected solution
  bytes, expected frames and solution count. `route_result` additionally proves
  expected/completed solutions and an ordered aggregate of final state hashes.
  Comparison requires the same verified workload and preserves its hardware,
  settings, streaming-cohort, sample and variability checks.
- `--check-solutions` turns a solution route into a check of whether the
  solutions work. It is the way to check many levels in the game: one process,
  never several at once, as the GPU sets the pace. Every step is simulated, built and verified; one in
  ten is drawn (`Application::drawsThisFrame`), and each puzzle ends only when
  its visible assets are loaded. It records no metrics. A frame that is not
  drawn must drop `preparedRenderFrame_`, which refers to a frame arena that is
  used again. Runs with `--pictures` skip frames in the same way, except from the key
  before a picture on, because animations fade from what was drawn before. Use
  `tools/check_demo.py` for a demo's ZIP. See
  [docs/level-tools.md](docs/level-tools.md#checking-many-solutions).
- `--record-route` records the selected campaign save after reloading a normalized
  checkpoint boundary; ordinary progress persistence remains active. Replay
  restores the embedded current-format profile in a newly reserved `replay-*`
  save directory. A replay `--save-directory` names the scratch parent, never a
  normal save to resume or replace. See [route usage](docs/performance-sessions.md#recording-and-replaying-gameplay-routes).
- Route version 1 preserves all fourteen gameplay pressed/held flags and three
  held view flags. It records sanitized wall-clock deltas before simulation-speed
  scaling, including zero, and reuses that exact float stream during replay.
  It does not substitute a fixed 1/60-second step. Keep the timing-policy label
  `recorded_delta_v1` coupled to these semantics.
- The route origin resets presentation and particle/audio RNG state, resolves
  hero skeleton readiness and preserves starting progress/settings. Per-frame
  checks cover logical/projected world state, actions and selected presentation
  state. Divergence, early replay exit, changed settings/window dimensions or
  failed rendering must fail the run and leave an incomplete metrics capture.
- Recordings stop with F10/window close, `--route-frames`, or the 216000-frame
  ceiling. Valid files contain at least one frame. `--route-moves` uses the
  evidence move syntax with zero-based route frames and requires a bounded
  recording. Pointer/menu/editor/tuning interaction is unsupported; lectern page
  buttons must fail explicitly rather than disappear from the input stream.
  Route mode hides developer UI and suspends source/shader watching.
- `GameplayRoute` validates strict schema/profile data, bit masks, durations,
  count and payload fingerprints. Limits are 216000 frames, 16 MiB of initial
  profile text and 64 MiB per file. Publish a complete route without replacing
  an existing path; the current writer uses durable sibling staging followed by
  atomic no-overwrite hard-link publication, requiring filesystem hard links.
- Content identity hashes sorted relative names and actual bytes of staged
  campaign board (`.scr`) and metadata (`.json`) files, the manifest and animation catalog. Shader/model/
  texture payloads remain outside that identity so their optimization can reuse
  routes. Verification is not pixel-equivalence evidence. Asynchronous streaming
  remains active (`normal_streaming_v1`); residency and cache state need separate
  analysis.
- Replay captures declare route identity/start/settings/content/timing/asset
  provenance and one final `route_result` event. The comparison tool requires
  matching verified proof and complete rendered frames 1..N before attributing
  that provenance; hardware, sample, workload and variability checks still apply.
  Route hashing/verification is capture overhead excluded from application CPU
  costs, but remains in frame intervals and can perturb submission and waits.

## Persistence and authoring contracts

- `SaveStore` owns primary, backup, temporary, displaced, and deletion-marker
  artifacts. A deletion marker commits deletion before cleanup and prevents old
  recovery candidates from reviving a slot.
- `AsyncSaveStore` management operations are owner-thread operations. Producers
  may request snapshots through the documented synchronized boundary. Flush and
  channel replacement return revisions and a typed durable/retryable outcome;
  an empty queue is not evidence that bytes reached storage.
- The player profile writer uses format 46, which adds the quality settings of
  **Graphics quality contracts** and `settings.video.automaticGraphics`. An older profile
  reads as the game at its best, as it was. If its graphics are still the old defaults
  nobody chose them, so `automaticGraphics` is true and the next launch may lower them.
  Format 45 added the ground paint brush's bindings.
  Every action needs a binding, so an older profile is given the default ones as it is read.
  Format 44 added `settings.video.makerUiScalePercent`; profiles without that key inherit
  their saved UI scale. The reader accepts formats 41–45, including format 41 puzzle progress and checkpoints and format 43's `settings.locale`.
  Bump `currentPlayerProfileFormat`
  when the document shape or meaning changes. `SaveStore` renames files older than `oldestReadablePlayerProfileFormat` (41)
  to `.obsolete-format-<N>-<stamp>`.
  A decoded valid profile remains usable if promotion cannot be persisted.
  Future formats stay on disk for a compatible build.
- `characterRoster` in `engine/Character.hpp` defines each hero's canonical
  name, display name, start tile and wardrobe. Keep enum values and grid
  symbols stable because stored content uses them. The puzzle reader accepts
  `@character druid` for Druid and `@character thief` for Thief.
- A board's zoom is a `BoardZoom` (`@zoom`): the box of cells the camera fits,
  and a scale of its width and height about their middle. Without one,
  `Puzzle::automaticZoom` is what gets framed: everything but air and water,
  plus fences and elevator stops. `RenderFrameBuilder` works the automatic
  frame out from the running puzzle and must agree with it; a presentation
  test compares the two. The box also bounds the grid lines drawn on water,
  and the scale does not touch those. `PuzzleEditor` moves the box with the
  cells when a board grows to the left or top or gains or loses a layer.
  Overworld screens are framed by the world camera and ignore it.
- A resize is a `BoardResize`: the new bounds in the cells of the board as it
  is, so its origin is negative when cells are added on the left or at the
  top. The Maker panel, its preview and `PuzzleEditor::resizeDocument` share
  it. Everything that names a cell goes through `authored::moveCells` in
  `AuthoredRecords.hpp`, which painting past an edge and pasting a region use
  too; a new kind of record belongs there. Painted ground masks move
  with their cells. Ground still blended by a manifest texture (a shipped
  level, or a new board's default) gets a painted copy when the first cell
  changes, since those textures are anchored there.
- `D` in a board's rows is the placeholder of a piston or an uncovered
  powerup. It was once a tile, the decorative block, so
  `Puzzle::parseDefinition` turns any left without a record into ground, and
  sets a zoom that keeps the old frame when the ground would change it.
- A beam emitter has no printable symbol. In memory its four tiles are the
  control characters `\x0f` to `\x12`; in a board file it is the turret
  facing the same way plus a `@beam` record, read by
  `readBeam` and written by `serializeDefinition`, as
  `@crystal` and `@cleric` do for theirs. A puzzle without an emitter is
  written exactly as before.
- Puzzle source writes use durable atomic replacement. Runtime mirrors and
  package-index refresh have explicit outcomes, and a committed source with a
  stale mirror stays dirty and retryable.
- Successful authoring publication refreshes and validates `content.index`
  after the runtime tree is complete. Puzzles, overworld transactions, splat
  maps, manifests, decoration imports, animation catalogs, and thumbnail baking
  use this boundary.
- Puzzle publication commits the campaign tree and its splat/music
  manifest associations together across source and runtime. Deleted puzzles keep
  a private association archive so restoration preserves their map paths and
  soundtrack under the same ID.
- Overwriting an external texture invalidates all prepared interpretations of
  that source before `content.index` is refreshed. A failed invalidation leaves
  the authoring session dirty and retryable.
- Numbered puzzle paths are interpreted and constructed through `PuzzleCatalog`.
  Callers remain responsible for source/runtime root containment.
- Decoration registration resolves structured GLTF/GLB dependencies, validates
  external files before manifest mutation, and copies the complete dependency
  set before package-index publication.

## The Maker

The Maker and UI sources (`src/engine/Maker*` and `src/engine/ui/`) are
formatted with the repository's `.clang-format`. Run clang-format 18 over a
file there after editing it. Three renderer files are clean under it too:
`GroundChunkGeometry.cpp`, `GroundRimSurfaceCache.cpp` and
`VulkanGroundChunkCache.cpp`. The rest of the tree is not formatted with it;
see the note at the top of `.clang-format` before changing that.

The Maker is the player-facing editor behind **Make** on the title screen, in
every build configuration. It edits puzzle and overworld drafts, either
standalone or in a campaign workspace, using `PuzzleEditor` as its document
model. `CampaignLibrary` reads the bundled puzzles and stores user projects and
local edits to the bundled campaign under the save directory.

- Layers. `MakerSession` (`sokoban_core`) is the document: tools, strokes,
  selection, undo, problems, save and load. `ui/MakerView` draws the
  workspace and returns one `MakerViewAction` a frame; it keeps only view
  state such as scrolling, focus and the toolbar overflow. `MakerController`
  (`sokoban_ui`) owns the sessions, panels, dialogs, autosave, board cursor,
  viewport and Test Play state, and reaches the renderer, the window, the
  shell and the shared text input only through `MakerHost`, which
  `Application` implements. `tests/MakerControllerTests.cpp` drives it with
  a host that has no window and no GPU. `Application` still steps and
  renders a Test Play, because those share the campaign's effects and audio.
- Two sessions. The controller keeps one session for puzzles and one for the
  overworld and switches between them; each keeps its draft, history and
  unsaved state while the other is on screen. A new `MakerSession` edits a
  puzzle. It becomes an overworld session when it is given an overworld
  (`newOverworldDraft`) and never goes back: from then on `newDraft` and
  `loadDraft` create and load overworlds. `restoreRecovery` refuses an
  autosave of the other kind. Create the overworld session through
  `MakerController::ensureOverworldSession`.
- Puzzle drafts live in the shared `maker-drafts/` library. Standalone maps
  and recovery journals use their original directories. Each campaign's
  overworld and working journals live under `campaign-workspaces/<id>/`.
  A selector can target any shared puzzle. Its stable ID keeps it attached
  through renames. Saving for play gathers the distinct puzzles referenced
  by the overworld and resolves flags to stable campaign-local puzzle IDs. The
  campaign's `campaigns/<id>/campaign.json` stores its display name and selects
  the installed revision. A rename updates that name in place. A local name for
  the original shipped puzzles uses a null revision and an empty progress key.
  Each overworld flag stores its own prerequisites. Completing its puzzle
  returns to that flag. Separate flags can share a puzzle and its progress. Saved campaigns refer to named assets in
  the installed game catalog. Puzzles with no authored ground material use
  the default ground, regardless of which other campaign shares their number.
- Ground Paint uses the same `Puzzle::GroundSplat` definitions and tile
  assignments as the debug editor. Maker stores painted RGBA weights in each ground splat's
  optional `maskPng` field. The draft, recovery journal and playable
  snapshot all use the puzzle codec. Named masks supplied by the game stay
  editable through a board-local copy. Neighboring overworld screens blend across
  matching material sets using their layout offsets.
- Mask brushes. `SplatBrush` is the one description of a brush for Maker and
  the debug editor. `splatBrushFields` holds each number's limits and
  `splatBrushPresets` the brushes offered. `SplatStroke` turns pointer
  positions into evenly spaced dabs, with the scatter, variation and smoothing;
  `SplatDabShape` is the coverage of one dab, and `SplatCanvas` puts it on the
  mask. The stroke works on board positions, so each screen of an overworld is
  given the same dabs and seams match. Grain comes from the board position
  too, so going over a spot again does not fill its gaps unless flow is under 1.
  The dabs of a stroke allocate nothing (`maker_frame_allocations`).
  `sokoban_preview_rendering_tests --maker-ground-brushes <dir>` writes captures
  of a stroke of every preset and of the panel.
- Play storage. `active-campaign.txt` identifies the title selection. Original
  official progress keeps its historical filenames. Other campaigns use
  `campaign-progress/<id>/` for their slots and active-slot marker. A changed
  puzzle address mapping starts a separate progress directory. Audio, inputs,
  and other settings still use the global settings store.
- Submit and the online catalog are UI stubs pending a server. The local
  campaign browser lists playable campaigns from `CampaignLibrary`.
- Names. A draft name is 1 to 64 bytes of UTF-8 with no control characters,
  slashes, or leading or trailing spaces (`MakerDraftStore::maxNameBytes`).
  A name never appears in a path as text: file names carry its bytes in
  lowercase hex, so filesystem case folding and reserved device names cannot
  make two drafts collide.
- Puzzle drafts are `maker-drafts/puzzle-<id>.puzzle`. The ID is 32 lowercase
  hex digits chosen at the first save and never changes. Line 1 is a JSON
  header, `{"format":1,"name":"..."}` with optional `"legacyName"` and
  `"deleted"`, kept under `maxNameBytes * 4 + 64` bytes so that listing
  drafts never parses a board. The rest is ordinary puzzle text
  (`Puzzle::serializeDefinition`). The display name lives only in the header:
  `renamePuzzle` replaces that line and copies the board bytes unchanged.
- The Maker edits a copy of each shipped puzzle, made the first time the
  library opens. Its header keeps `importBoard`, the fingerprint of the
  shipped board it came from. `preparePuzzleLibrary` replaces the copy when
  the shipped board has changed and the copy still matches that fingerprint
  (`refreshImportedPuzzle`). An edited copy is never replaced, nor is an
  older one without a fingerprint unless it already equals the shipped board.
- Deleting a puzzle draft rewrites its file as a header with
  `"deleted": true` and no board. The tombstone keeps the ID, the name and
  the legacy name retired, so that an old selector cannot attach itself to a
  later draft that reuses the name. Do not remove tombstones.
- Legacy puzzle drafts are `maker-drafts/draft-<hex name>.draft`: plain puzzle
  text with no header, from before IDs. One is listed under the ID
  `legacy-<hex name>` and is never modified. Saving or renaming it writes
  `puzzle-legacy-<hex name>.puzzle`; from then on the `.draft` file is a backup
  and is no longer listed. Deleting it writes the tombstone first and then
  removes the `.draft` file.
- `legacyName` in a header is the name that selectors written before IDs
  used for this puzzle. It is recorded the first time a puzzle is renamed
  while name-only references still resolve to it.
- Selector targets. A `Puzzle::PuzzleSelector` has either `target`, a
  campaign `PuzzleId` that the Maker shows as "Legacy puzzle", or a
  Maker puzzle given by `draftId`, `draftName`, or both (JSON keys `draftId`
  and `draft`); never both kinds. The Maker writes the ID and the name
  together, and the ID decides. `MakerDraftStore::resolvePuzzle` is the rule.
  An ID resolves to that ID or to nothing; it never falls back to a name. A
  name alone resolves to the legacy draft that had that name, and to nothing
  if that draft was deleted; failing that, to the puzzle whose `legacyName`
  it is; failing that, and unless the name is retired, to the puzzle now
  shown under that name.
  `MakerControllerCampaigns.cpp` applies the same order to
  a list already in memory. Change the two together.
- Overworld drafts are `maker-drafts/draft-<hex name>.world`, one JSON object
  from `makerDraftCodec`: `{"format":1,"width":W,"height":H,"screens":[...]}`
  with one `{"id":N,"slot":[x,y],"screen":[board text lines]}` per screen.
  The name is the identity: there is no ID, a rename renames the file, and
  nothing refers to an overworld draft. `OverworldMap::validateDraft` decides
  what may be saved and runs on both encode and decode. Every screen's
  character is the Lorekeeper, and one screen at most holds the player
  start.
- Drafts may be incomplete. Saving needs only a well-formed grid
  (`makerDraftCodec::validateDraftGrid`). `MakerSession::problems` reports
  what would stop play (missing start, unpaired portal, broken selector,
  unwired device, unused signal source) and, in a puzzle, each piece that is
  at least three quarters hidden from the game's camera (`PieceVisibility`,
  which works with boxes: see `boxOf` when a tile's model changes its size).
  Puzzle Test Play builds the draft with `buildPlaytestPuzzle`. An overworld
  selector opens only when its target loads as a playable puzzle.
- **Play Solution** is a Test Play without a solution capture that
  `solution::Playback` plays. The host finds the recordings
  (`MakerHost::recordedSolutions`, in developer builds only), and `Playback::of`
  turns the first that still solves the draft into keys for a `MoveScript`,
  without detours. `MakerController::playSolution` replaces the frame's input
  before `updatePlaytestGameplay`. `Application` must use that input and that time
  for the board, and the frame's own time for sound and the camera.
  `Playback::show`, `stepForward` and `stepBack` go to a move from the timeline
  (`MakerView::drawPlaytest` with a `MakerTimeline`) and from the keys. A board
  that comes to rest has the state before each move stored, and a jump sets the
  session to it; a step back undoes one move, so that it can be seen. A board that
  never rests has only its recorded frames, and a jump back plays them again from
  the start. When one of these returns true the board has jumped, so effects that
  are still in the air have to go (`MakerController::controlSolution`). The toolbar
  has the button when `MakerLayout::solutionButton` is set, and wraps earlier.
- Undo in a puzzle session is `PuzzleEditor`'s history (see Developer
  iteration contracts). An overworld session does not use it: the editor
  holds only the screen being edited, and `MakerSession` keeps whole-world
  history. One step is an `OverworldState`: the layout, one
  `shared_ptr<const Puzzle::Definition>` per screen, and a revision. A state
  shares every definition it did not change, so a step costs one screen.
  Every edit installs a new definition object, and caches may key on the
  pointer; the neighbour hover preview does. A stroke copies the state at
  `beginStroke` and records one step at `endStroke` if anything changed;
  `updateUnsavedChanges` folds the editor's document back into the world for
  single edits. Undo and redo swap states and reload the editor from the
  current screen. History keeps up to `PuzzleEditor::HistoryLimits {}.maxRecords`
  states (128 by default). Replaced mask images also count toward a 64 MiB
  budget. Eviction keeps the newest whole overworld stroke, including every
  screen it crossed. Undoing to the saved revision clears the unsaved flag.
- `MakerSession::editRevision` increases on every change to the document or
  to its saved state, including undo, redo, save and rename. Autosave and the
  Problems panel key on it. Anything that changes what would be saved must
  increase it.
- Autosave journals are `maker-recovery/puzzle.autosave.json` and
  `maker-recovery/overworld.autosave.json`, format 1: `draftName`, optional
  `draftId`, `document` (board text lines, or the `.world` object) and, for
  an overworld, `activeScreen`. They are working copies and never replace a
  named draft.
- Autosave policy (`MakerController::updateAutosave`): once a frame for the
  session on screen; never during a stroke or a Test Play; at most one
  request a second for each kind; only when `editRevision` has moved. A session with unsaved
  changes writes its journal. A session without them discards its journal by
  writing `null` through the same durable path. Closing the Maker, switching
  between puzzle and overworld, and shutdown force the write and end any
  stroke first; shutdown does both sessions.
- Journal writes run on `MakerAutosaveWriter`'s thread, because a durable
  replacement flushes the disk. The frame only copies the snapshot. A newer
  request replaces one that has not started, results arrive on a later frame
  through `applyAutosaveResults`, and `flush()` must come before any direct
  use of the recovery store.
- Recovery. The journals are read once, the first time the Maker opens. A
  journal equal to its saved draft is discarded without asking. Otherwise
  that slot is unresolved and the Maker asks whether to recover or discard,
  starting with the kind on screen. An unresolved slot is not autosaved, so
  a journal cannot be overwritten before the player has answered. Recovery
  follows a rename, because the ID finds the current name, and survives a
  deletion, where the draft comes back untitled. A recovered session always
  counts as unsaved.
- Test Play of an overworld resolves its selector targets once, when it
  starts. `MakerPuzzleProgress` belongs to that one playtest and is keyed by
  the resolved puzzle, so several selectors for one saved puzzle share its
  completion.
- `MakerViewportCamera` holds view-only pan, zoom, top-down and selection
  framing; the camera angles and the zoom size belong to the draft. It starts
  from the draft's zoom, or from the whole board and a cell around it when the
  zoom is automatic, except that the camera panel always shows the player's
  own framing. Pan and zoom keep the
  board reaching 12% into the viewport (`limitPan`). The test uses the
  board's own four corners on its top surface, projected through
  `MakerHost::projectToScene` with the previous frame's camera, not their
  bounding box: at the default angle the corners of that box are empty, and
  limiting the box let the board leave the screen.
- Tile Usage. The overworld footer's button opens `ui/MakerTileGraphView`, a
  graph of the tiles that the saved puzzles attached to the overworld's
  selectors use. `MakerTileGraph` (`sokoban_core`) counts them and places the
  nodes. Tiles are grouped as in **Filter by tiles** (`makerPuzzleTiles`), and
  the puzzle that is open counts as it is on its board. The boards are read
  once, when the graph opens. Nodes are placed again only when the graph, the
  room for it, its scale or the language changes, never in a steady frame. The
  filters choose which puzzles are counted, and the kinds which tiles are;
  both rebuild the graph and stay for the next time it opens. The kinds are the
  palette's sections (`makerView::tileKind`), with rocks under Objects. The
  graph is one control whose ID is the tile or line under the pointer, so a
  press and its release have to be on the same one. Loading goes through
  `MakerController::loadTileGraphPuzzle`, which asks before it discards edits
  to the open puzzle. `sokoban_preview_rendering_tests --maker-tile-usage
  <dir>` writes captures of it with the shipped campaign.
- Puzzle numbers. **Load** and **Choose Puzzle** show "Puzzle 60" below the name
  of a puzzle of the default campaign, the number of its file. It comes from
  `CampaignLibrary::defaultPuzzleNumbers`, once when the dialog opens. A puzzle
  outside that campaign has no number. `sokoban_preview_rendering_tests
  --maker-load <dir>` writes captures.
- Suites: `maker_session`, `maker_draft_store`, `maker_recovery_store`,
  `maker_autosave_writer`, `maker_view`, `maker_tile_graph` and
  `maker_controller` run headless;
  `maker_thumbnail_gpu` and `maker_wiring_projection` need a device.
- Palette variations. Tiles and decorations with alternatives expose a dot at
  the bottom right of their palette entry. Its popup uses tile thumbnails and
  color swatches for beam emitters. Art-only ground, stone wall and cliff wall
  meshes offer Random without changing rotation. Ground and cliff popups begin
  with the rock type; a baked type shows tints in place of the mesh
  variations, which only the classic kit has. Decoration popups show four
  tile-edge layout icons, four mesh versions and Random; fence popups contain
  only mesh choices. The remappable Rotate action owns rotation, so tiles with
  only directional alternatives have no submenu. Layout changes preserve the
  brush's rotation. The popup owns pointer and keyboard navigation until
  dismissal.
- Decorations. The palette exposes tile decoration brushes for grass, pebbles,
  moss, fallen leaves and fences, and an Underwater section for the bed of
  water. Brush choices configure placement through
  `PuzzleEditor`; fences use one rotated edge and assemble shared posts against
  exposed stone or cliff walls. Maker
  paint and erase strokes retain the usual undo grouping, save/autosave and
  Test Play paths. Decoration edits leave gameplay tiles intact.

## Developer iteration contracts

- Shader hot reload (`ShaderHotReload`, developer builds) compiles with
  the same `SOKOBAN_GLSLC_FLAGS` list as the build rule; keep shader options
  in that one CMake list. Compiles run off the main thread into
  `<config>/shader-hot-reload/`, never inside the staged tree; a pass
  publishes only if every module in it compiled, then refreshes
  `content.index`. The renderer rebuilds pipelines through the
  pipeline-only reconfiguration path (`requestShaderReload`), and a pipeline
  creation failure caused only by a shader reload keeps the old pipelines.
- Tunables (`engine/Tuning.hpp`) are `inline constexpr` when
  `SOKOBAN_ENABLE_DEBUG_UI` is 0 and registered variables when it is 1. Read
  them only at runtime. Values that size arrays, feed `static_assert`, or
  define pipeline or resource shape must stay plain constants. The header
  writer replaces only the literal value arguments of single
  `SOKOBAN_TUNABLE_*` invocations; the `tuning` test checks that every
  registered header round-trips unchanged.
- `dev-session.json` lives in the save directory and is read and written
  only by developer builds; smoke and evidence runs neither resume nor
  save it. It never stores game progress, which stays in the save slot.
- Puzzle editor edits go through `PuzzleEditor::recordDocumentChange`. While a
  stroke is open (`beginStroke`/`endStroke`) it folds changes into one record,
  and `endStroke` writes that record. Capture through
  `captureBeforeDocumentChange` to avoid per-cell snapshots during strokes or
  suppressed subcommands; commands that need rollback capture separately.
  Any recorded edit clears the redo stack; no-op edits preserve it.
  Undo, redo, save shortcuts, draft playback and document switches close an
  open stroke first. Compound commands that make intermediate edits (such as
  `moveObject`) suppress recording and record once themselves; they must not
  modify history directly. Redo is carried everywhere undo is: the draft
  cache and puzzle file remaps. Histories move into and out of cached drafts
  rather than being duplicated. `HistoryLimits` defaults to 128 records and
  64 MiB across active and cached undo/redo histories. Eviction removes an
  undo stack's oldest step or a redo stack's farthest future step, preserving
  a contiguous replay chain. An oversized edit clears the active document's
  history and still applies. Changed mask images count toward the byte budget.
  `historyStats` estimates snapshot storage,
  including nested allocations; it excludes live draft documents, temporary
  stroke/transform rollback snapshots and allocator/container overhead.
  `PuzzleEditor::applyPuzzleFileRemaps` remeasures history and enforces the limits again.
- Tile rotation is stored as optional sorted `@tilerotation` records and
  survives saves, drafts, moves, undo/redo and overworld composition.
  Directional devices still rotate their existing enums, which keeps gameplay
  semantics and older grid symbols compatible. Connected ground and cliffs
  constrain effective rotations to the symmetries that preserve their joins.
- Decoration layer locking uses the unit-height interval that contains each
  decoration's pivot. Locked editor rendering, picking, point lights, placed
  lists and inspectors exclude other layers without renumbering saved
  decoration indices, and switching layer or lock state ends the current
  transform session. A fence's pivot belongs to the base layer of the wall
  that supports it.
- Every editor control is an `InputAction`. `inputActionContext` decides
  which actions may share a key; a new action needs a context, a default, a
  name, and (when it is a player-facing control) an Options row. Adding one
  changes the profile document, so bump the format.
- The arrow keys and Enter are the one fixed exception. They always move
  through lists and dialogs, beside whatever is bound to the Move and Confirm
  actions, and Enter also uses the tool at the Maker board cursor. They are
  read in one place: `InputRouter::NavigationKeys`.
- The Maker board cursor moves with its own four actions, `MakerBoardUp`,
  `Down`, `Left` and `Right`, on every device. Their defaults are the arrow
  keys, the D-pad and the left stick. It does not use the Move actions,
  because in the Maker W, A, S and D are editing shortcuts. Help and the
  status line name these controls through
  `makerHelp::boardCursorDirectionsLabel`, so a rebound key shows there.
- Keyboard bindings may carry Ctrl/Shift/Alt modifiers. Among the bindings on
  one key whose modifiers are all held, only those needing the most
  modifiers fire, for held and pressed queries alike. Capture records a chord
  on the non-modifier key's press and a lone modifier key on its release.

- Recorded solutions (`engine/Solution.hpp`, `solutions/`) use format 6.
  The recording stores the mode, each frame's controls and elapsed simulation
  time, and the complete state on the first winning frame. A new part of
  GameState is described once, in `GameStateJson.hpp`, for saved games and
  recorded solutions alike. Leave it out while it has its default
  (`json.optional`), so that existing recordings and their digests stay
  valid, and extend the round-trip tests.
  The `solution_replay` gate requires matching, passing recordings for all
  current puzzles by default. `solutions/coverage.json` allows only explicit
  unfinished-puzzle exceptions pinned to a gameplay digest and a reason;
  gameplay edits or removed puzzles invalidate them.
  Recordings are matched to
  puzzles by `solution::puzzleDigest`, which hashes only what gameplay reads:
  the layers with trailing spaces trimmed, the water layer and the hero (plus
  gate/rotator/lock links, elevator/minecart records, object/portal groups,
  and covered-plate records on puzzles that use them).
  If gameplay starts reading another part of the definition, add it to the
  digest. Use the canonical character names for puzzle and state fingerprints.
  Developer builds record a player's campaign or draft clear as timed frames.
  `solution::auditCoverage` replays the files in `solution_replay` without
  writing to the store.
- `solution::reconcileStore` (`engine/SolutionStore.hpp`) is the only code
  that decides where a recording lives: one `puzzle<ID>.solution`
  per puzzle holding the shortest run (ties keep the file in
  place), unsaved-draft content in `solutions/drafts/` (gitignored), and
  displaced recordings parked there instead of deleted. Developer builds call
  it on a worker thread after every solve, once at startup and after any
  source puzzle change; jobs run one at a time. It must stay free of game,
  UI and GPU state.
- `GameplaySession::inputLog()` lists the inputs that started actions since
  the last restart or restore. Record from the authored start so the input
  sequence replays against the puzzle's initial state. Replay fixtures and
  tests use `resetToState`. Live gameplay restores snapshots.
- The source watcher (`SourceWatcher`, `Application::serviceSourceWatcher`,
  developer builds) polls stamps every 500 ms and never runs in smoke
  or evidence runs. It writes only into the staged tree and content index,
  never into source. `PuzzleEditor::reloadFromDisk` refuses while the
  document is dirty or a stroke or transform is open, and ignores files that
  match the document (its own saves). `AssetManifest::adoptLiveFields` is the
  list of manifest fields that may change without a restart; anything else
  it reports as structural. Models are deliberately not reloaded (see the
  `VulkanModelResources` guidance below).
- Precompiled headers hold standard headers, `Math.hpp` and, for the
  renderer and game, `<vulkan/vulkan.h>`. Do not add config, tuning or
  render-type headers: every edit to them would rebuild the PCH. The shared
  test runners stay without a PCH, because GCC rejects a PCH built without
  the runners' per-source `-Dmain=` define. `RenderTypes.hpp` must not
  include `WaterConfig.hpp` or `PuzzleCatalog.hpp` again; water defaults come
  from `RenderFrameData::defaultWaterRendering()` in `RenderTypes.cpp`, and
  `PuzzleId` has its own header.
- `--evidence-moves <script>` plays keys in an `--evidence-animate` run, so
  that a capture can catch a push, a landing or a bump while it happens.
  `24:R,40:U*30,90:Z` presses Right on frame 24, holds Up for thirty frames
  from frame 40 and undoes on frame 90; frames count from zero, and
  `parseEvidenceMoves` in `EvidenceScenarios.hpp` is the whole grammar.
  `Application::run` writes the keys into the routed gameplay input, after the
  router and before anything reads it, so they reach the session the way a
  player's do. An animated run advances a sixtieth of a second a frame and
  captures its last one, so a step is fifteen frames.

## Gameplay and input contracts

- Pistons are fixed directional solid bases with one-cell solid heads. Their
  `@piston` records carry ordinary all-source links and a required direction over
  a `D` placeholder; internal tiles encode the direction. `GameState::pistons`
  follows canonical authored order and stores actual extension, including jams.
  Device strokes reuse the mixed atomic push path, including riders, linked
  moves, portals, fences, locks and hazards. Source release retracts without
  pulling and settles lost support. Each piston can extend once per resolved
  action; feedback may retract it immediately, and a powered jam retries after
  subsequent board changes. Pose changes serialize with other world signals.
  The optional nonempty state array preserves existing saves/solution digests
  for boards without pistons. Split model parts and control tracks animate the
  actual ordered strokes, including extend/retract cycles and undo. Chained
  movement and physical cue clocks include added stroke travel. Deferred
  consequences wait for their source stroke and retain path claims until
  completion, including at simulation steps shorter than mechanical travel.
  `PistonUp` is the one without a direction (`pistonOffset`). It raises the stack
  on its base with `moveStack`, which elevators use too, so light acts on both
  alike. Maker exposes all four directional brushes, the upward one and
  the usual links. `pistons` is the focused regression suite.

- Crumbling floors occupy the support layer. When a hero, enemy, or movable
  object moves off a platform, the floor becomes air in that micro-step.
  Resolve falls for any replacement, including a hero pushing a rock off.
  Query `rules::liveTileAt` for collision and support. The puzzle stays intact
  while `GameState::crumbledFloors` records spent cells in z/y/x order.
  Files use `@crumble` over a plain ground symbol. The static slab and the
  falling shards share `assets/custom/models/crumbling_floor.glb`. Regenerate
  both with `python tools/generate_crumbling_floor.py` using NumPy and Pillow.
  Keep the clip length aligned with `GameplayPresentation::floorBreakDuration`
  and the animation catalog. The effect continues after the move commits.
- Action planning uses `planPlayerStep`, `planSlides` and `planConveyorRides`.
  Slide and conveyor batches arbitrate simultaneous motion in one scope;
  their tests must exercise these runtime entry points. Checkpoint validation
  replays scoped rules independently of the planner's transient legs.
- Ends always render active. Pressure plates control linked devices, while
  completion requires every hero on an End and every End occupied by a hero;
  there is no separate end-unlock query or state.
- Beams are derived, never stored. `rules::traceBeams` in `Beams.cpp` reads
  them from the board and the state each time they are wanted, so
  `GameState`, the profile and the solution format hold nothing of them and
  undo, restart and replay need no care. `meet` there is the one place that
  says what a beam does at a cell: terrain, organic units and open cells
  are lit, a mirror of either kind turns it between the two sides
  `mirrorFaces` names (the sides Activate reflects between in a magic
  mirror) and stops it at its back (one in crystal is lit then, by the light that ends there
  and not by what it turns), a portal
  carries it on, and every other unit and solid thing stops it. Give a new
  tile or unit its answer there. A beam acts on every unit that
  `unitIsOrganic` accepts (heroes, enemies, crystals, turrets; the owner's
  rule of 2026-12-26; also the Crystal Beam Emitter and the Crystal Magic Mirror), whatever moves it. Its powers are asked of the trace in
  one place each: `beamAdmits` (green), `unitStepDistance` (orange),
  `unitTeleportTarget` (pink) and `lightPowersOf` (blue, yellow, red). In
  `MicroStepResolver`, `displacementOf` says where a unit that something moves
  goes and `displacementOpen` whether it may; a new way to move a unit must ask
  those two, and offer `pushByLight` or `useLightInLine` the push it refuses.
  Light is read before anything in a push moves. Slides, belts and motors use
  no blue, yellow or red. `fallTarget` is the one place for falls, through its
  `FallingLight`: `beamAdmits` (green), `orangeStepDistance` and
  `beamTeleportTarget` (pink, down). It returns the `LightJump`s on the way, and
  what a unit carries has to pass the same cells (`ridersCanMove`). It can be
  asked for one layer only, which is what falls do.
- Who goes along on a head is asked of `ridersOf` in `MicroStepResolver`. When
  the one below walks by itself or with a Bard, whoever arrived on it in the
  same micro-step is not a rider: that one takes the place, and then falls if
  nothing is left under it. Do not look for riders by position alone.
  `launchByLight` and `applyLaunch` do the same for the stack on an elevator or
  a piston that goes up. All of these report `LightMove`s, which the
  presentation needs, because the endpoints alone look like a plain fall or
  ride. With anything at the end of a vertical pink beam a fall is `held` in
  mid-air, and nothing in the state says so. Pink light also takes a unit off
  terrain that it goes through, up or down. `unlockGatesUnderfoot` is red light
  on what stands on a gate. Only pink light that leaves the board takes a unit through the terrain of layer 0.
  A pink run that leaves the board kills whoever moves along it to that end, heroes who
  walk included, up and down as well (2026-12-31). A fall down it does the
  same through every floor, and so does standing on one (`taken` in `fallTarget`, 2027-01-01). A `Walker`
  whom the light took along may fall into a gap (`walkedToDeath`), but not into water. A unit in terrain that no green light shines on is stuck and lives
  (`isStuckWithoutLight`, 2026-12-30; before, it died). `isUnitLocked` answers for it as
  for a lock plate, so whatever moves units leaves it alone. The resolver asks at the start
  of each micro-step (`findStuck`) and not in the middle, because a hero in
  rock and the lamp that lights them can move together. `unitsStuckInTerrain` lists
  them for the presentation. An object that is not organic gets into terrain when a
  Witch in green light swaps with it, and is stuck in any light.
  `fallTarget` lets nothing sink from a cell in orange light. A beam's reach is not local, so
  `PressurePlateActivityTracker` sets `pressurePlateActivityChanged` when
  `beamsChanged` does, and `GameplaySession` does the same for undo and restart:
  an action that changes what any beam lights is scheduled alone. Read that flag
  as "a signal crossed the board". A new color is a `BeamColor`, four emitter
  tiles, one that shines up and one that shines down, its name in `beamColorName`, its colors in
  `BeamConfig.hpp` and its power beside `beamAdmits`.
- Nothing about a fall is stored: whatever has nothing under it is falling
  (`rules::isFalling`). `dropUnsupported` in `Rules.cpp` is the one place that
  takes everything one layer down, or into the water, the lowest units first,
  and `applySupportChanges` closes and opens the gates and lets what remains
  answer. What lands on a hero, an enemy or a turret kills it, unless that came
  down in the same layer. A rule that takes support away has nothing to call.
  Whether anything falls can take a trace of the light, which allocates, so a
  frame must not ask it. The session asks once for each state (`tryStartFalls`)
  and uses `hasPendingMotionBesidesFalls` in its frame.
  - The rules can end a step in two ways. `rules::step` lets everything come to
    rest. `scopedStep` with `leavesFalling` ends while things are in the air,
    and `fallWithEvents` goes one layer further. The live game uses the second:
    `GameplaySession::tryStartFalls` plans a layer as an action of its own
    (`plans::planFalls`), and it folds into the last undo entry, so undo takes
    back a move with its whole fall. The solver, `play` and the previews see
    boards at rest only, so a solution that acts in the middle of a fall is not
    found.
  - After its first layer a key that was pressed goes before the next one
    (`tryStartDuringFall`), so it acts on the board as it is between two layers.
    The first does not wait (`fallenLayer_`): if it did, a lamp pushed over the
    edge would still light the row, and New 28 "Light Switch" would have a way
    around its idea. A pressed direction that does nothing on the board of the
    moment stays in the queue and is tried again after every layer, and only
    when nothing falls any more is the hero blocked. A held direction and every
    plan that would carry on sideways what is in the air (`midAirMove`) wait
    for the fall. Two units that change places are the exception. While they
    do, no layer starts (`midAirSwap_`), or what falls together would get out of
    step and lose the cover of what falls beside it.
  - Heroes act on what is falling only while it is on their own level and in
    reach (owner, 2026-12-29). For some hours the Druid also reached straight up
    through any number of layers, which was read out of the saved solutions of
    that other game; that is gone, and `testTheDruidDoesNotReachUp` keeps it so.
  - A hero in the air cannot walk but can swap and crystallize. A gate that a
    button opened is open for the pulse only, so what falls through it comes all
    the way down in it.
  - A hero never walks to its death by falling or by water. `scopedStep` takes
    the step, looks where every walking hero ends up, and takes it again with
    those `staying_` who would have died. Only the hero's own walk is judged
    like this. A shove, a pull, a Bard, a slide or a belt can still kill one,
    and so can fire and blows.
- Whoever starts in the line of a turret is dead from the start
  (`killThoseUnderFire` in `initialState`; owner, 2026-12-30). A hero that starts
  beside an enemy is not: it still has the first move. Enemies and turrets that
  fight each other do that as an action. The Maker reports such a hero
  (`ProblemKind::StartsDead`).
- A dead hero does not stop the level (owner, 2026-12-31). Undo and Restart always
  work, and while anybody lives the board goes on and the living play. It cannot be
  won, though: every hero has to stand on an End. Only when all are dead
  (`rules::allPlayersDead`) is every other key dropped and the board still.
  `GameplaySession::leaveDeadHero` hands over to the next one as soon as the rules
  say that the active hero died, before the death is over on screen. A direction
  that is still held then does nothing until it is let go, so that the next hero
  does not walk after the first. Undoing the death gives the dead one back, unless
  the player has changed heroes since. The change is not an input, so it is not in
  the `inputLog`.
- Two prompts stand above the heroes (`Application::drawHeroPrompts`, in the game and
  in Test Play): Activate above the active hero while it would do something
  (`offersActivate`, wherever on the board that is), and a small faint
  key above the one `nextHero` names. `cycleActiveHero` picks by the same rule, so
  they cannot disagree. On a selector its own prompt takes their place.
- An open gate keeps a thin frame (`gateOpenFrameOpacity`), unless it can never
  close again (`rules::isGateGoneForGood`).
- A Witch and what she changes places with round a mirror or through a portal
  travel along her line of sight (`rules::witchSight`, `findSwaps` in the
  timeline), not straight across the board. Every swap, a straight one too,
  marks its tracks with `ActionMotionTrack::swap`. While such a track runs, both
  units turn to violet light (`EntityVisual::ether`, `RenderTile::ether`,
  `etherealSurface` in `triangle.frag.glsl`), and its cues `SwapLeave`,
  `SwapTrail` and `SwapArrive` raise the mist, the threads along the way and the
  rings. Undo plays the light and raises no particles. A unit made of light has
  no outline. The tunables are `witchSwap...` in `ActionFeedbackConfig.hpp`.
- A gate that lifts is drawn rising while it closes (`appendRisingGate`): a
  block of light grows out of the floor under a bright lid, and a ring runs
  ahead of it the way it pushes. It takes the whole step, as long as what it
  lifts, and its top stays under that unit (`liftedOutOfGate`). At rest it looks
  like any other gate. It raises no particles: the owner found lines of light
  flying up from it too much (2027-01-01). Gates that destroy still fade in.
- Heroes that move as one from the start share a color in `@objectlink`, on their
  start cells. `Puzzle::leadingStart` gives the first of a group, and
  `rules::initialState` makes that one the `controller` of all, as for mirror
  copies. A group never mixes kinds of heroes, nor heroes with objects: the
  Maker refuses it, and so does loading.
- A slide is one action of many legs. A Thief who catches something in it ends that action
  at the end of the leg under way (`GameplaySession::waitsToCatch`,
  `ActionScheduler::endAfterLegs`), and the key goes first. What still has
  momentum goes on as its own action in the causal group of the push, so
  a key stays one undo. Only a pressed key does this. A restored checkpoint
  replays such an entry by holding what was caught where the entry leaves it
  (`replayMatches`). Do not make every hop an action of its own: that changes
  how existing recordings and undo behave.
- Time in play has three keys. Run (`playerRunning` of an action plan) makes the
  steps that a hero takes itself shorter and nothing else, so an action keeps
  the speed it started with. Fast and slow time scale the clock of the whole
  simulation in `GameplayLoop`. The factors are in `GameplayConfig.hpp`. A
  recorded solution holds the steps of time that passed in the simulation, with
  fast and slow time already in them (`asRecorded` in `Solution.cpp`), and of these
  keys only `q` for running. So tuning the factors breaks no recording. While a puzzle is played, `InputState::actionDownInPlay` leaves out
  what only the editors bind; otherwise Ctrl+S would hide the key that walks
  down.
- `StateDelta` owns canonical player, movable, and enemy entity order, append,
  and overlap interpretation. Scheduling and gameplay validation must use it
  instead of rebuilding changed-ID lists.
- Completing one scheduled action synchronizes committed/structural presentation
  state, then re-samples every surviving action at its existing elapsed time.
  This must also happen when completion consumes the frame's remaining time.
- Functional undo history is separate from the scalar completed-action
  diagnostic counter. Do not retain completed world-state actions for telemetry.
- Binding capture continues forwarding physical state changes while suppressing
  action edges. Releases and axis neutralization during capture must remain
  visible when capture completes or is cancelled.
- Rotator plates are resolved inside `rules` steps, not as separate actions.
  `MicroStepResolver` samples which rotators are engaged (every linked plate
  occupied) when a step begins and, once the step's movement settles, turns
  the occupant of every rotator that became engaged. That keeps rotation
  stateless (no latch in `GameState`), deterministic for replay and undo, and
  identical between whole-world and scoped steps: a turned unit joins the
  step's closure, so `StateDelta` and reservations see it. Mirror activation
  applies the same rule. A turned turret sweeps its new line of fire once.
  An enemy's `quarterTurns` has no rule effect; `GameplayPresentation` holds
  the turn only until the next action begins, then the enemy faces the
  nearest hero again.
- Enemies strike heroes, enemies and turrets beside them. `visitEnemyFoes` finds
  the pairs of a fight; `MicroStepResolver::resolveBlows` lands the fire of the
  turrets and the blows of the enemies in the same moment, once everything has
  moved. An enemy strikes at once, but not while it falls. `enemyReaches` says
  whom: beside it on its own layer with nothing closed in between, and heroes
  right above or below it, which is also what makes the Cleric float
  (`clericGravityProtection`). That it reaches down too is our guess by
  symmetry; only the way up is on record. Turrets do not shoot crystals. A turret that shoots from a distance comes first. `unitsAtStandoff`
  lists live units that fight without a move, which `GameplaySession` plans as a
  standoff. `foeKilledBeside` tells the presentation and the audio whom an enemy
  killed.
- A wardrobe leads along the axis `rules::leadsThroughWardrobe` reads from its
  tile rotation. `Player::enteredWardrobe` holds the way a hero came in,
  and `passWardrobes` exchanges the characters when the hero leaves the same
  way. Whatever else moves a hero (`setUnitCell`) clears it. Its two sides are
  closed edges, like fences but for heroes only: `crossesClosedEdge` in
  `Rules.cpp` answers for both, and everything that moves a unit across an edge
  has to ask it with the unit's kind. Green light on both sides opens the edge.
- Every unit carries `quarterTurns` (0-3, clockwise). Turret firing direction
  is `rules::turretDirection` (authored tile turned by `quarterTurns`); do not
  read turret direction from the tile type alone. Profiles write the field only
  when non-zero and read it as optional. Replay expectations include it.
  Solution digests hash rotator links in puzzles that use rotators. The
  digest also includes gate links and start-open state. Changing either
  requires a fresh recording.
- Plates are the tiles with `TileProperty::Plate`, including pressure plates,
  buttons, levers, rotators, lock plates, portals, rail stops and Ends. New plate kinds get
  the property in the tile table; code asks
  `tileTypeIsPlate`, and anything that asks "what plate is here" must use
  `Puzzle::plateAt`, not `tileAt`: movable units, including mirrors, leave the
  underlying plate in the static grid. `@plate`
  records (`Puzzle::Plate`, `Puzzle::coveredPlates`) hold plates authored beneath
  an occupant; the editor keeps them in `document_.plates` and every command
  that moves, crops or deletes cells must update them like gate records.
- Gates are full-tile blocks: closed is solid (blocks entry and sight, supports
  units above through `cellAllowsEntity` in `fallTarget`), open is Air, or Water
  where `Puzzle::gateHoldsWater`. That is worked out once, when the puzzle is
  loaded; ask `rules::liveTileAt` and `rules::supportingTileAt` for what is
  there now, not `Puzzle::supportingTileAt`. While such a gate opens or closes,
  the frame builder raises or lowers its water. `rules::isGateOpen` is
  `activated != Gate::startOpen`, except that an extended piston head holds the
  gate open. No unit does (the owner's rule of 2026-12-26): a closing gate
  destroys what is in it. Gate state stays derived (nothing in `GameState`).
  `applySupportChanges` applies the consequences: what stood on a gate that is
  now open has nothing under it and falls, and a closed gate with a unit in its
  cell, or one sunk in its water (whose cell is the one above), kills it in
  place, or raises the stack with `liftStack` when it is a `Gate::lifts` one
  with room above. It repeats until nothing changes, after every micro-step,
  after elevators and minecarts and in mirror activation. Units that it moved
  join the closure; a unit that was outside the scope is also marked done so it
  cannot take the step's input. Crushed units join the closure finished. What
  has nothing to land on falls out of the board. An End can lie under a gate
  (`TileProperty` pairs in `TileTypes.hpp`), and an enemy gate can count only an
  `enemyArea`. `startOpen` is written to `@gate` only when true, and solution
  digests hash it only for start-open gates, so older digests are unchanged.
- Live mirrors are movable entities: position and rotation travel in
  `GameState::movables` and `StateDelta::movables`.
  Rules resolve orientation through `rules::mirrorTileAt`; callers must use
  live state for moved mirrors.
- A gate lets a reflection through only if it is open before the swap (owner's
  rule of 2026-12-29, as in *Sinking Star*; from 2026-12-26 until then one that
  the swap opened counted too). So everything in the way counts as it stands
  before, and a swap is not always its own inverse. `ReflectionBoard` in
  `Rules.cpp` is that board, and the preview and Activate share it.
  `testASwapNeedsItsGatesOpenBefore` has the cases.
- The roots of a tree are not stored. `treeRootDepth` counts the cells under a
  living tree down to the ground, and `treeRootedIn` asks whether a cell is one
  of them. `closedBetween` joins that with fences, and every check of a closed
  edge goes through it: steps, pushes, carts, pistons and blows. Light, sight
  and magic images pass. A Druid who walks against roots touches their tree
  (`treeTouchedByDruid`). `appendTreeRoots` draws one `TreeRoots` model a layer.
- There are two kinds of mirror, and they differ in one thing. A magic mirror
  (`MagicMirror*`) reflects organic units on Activate; a plain one
  (`PlainMirror*`) does not. Everything else is shared and asks
  `tileTypeIsMirror`: both are pushed, turned by rotators, press plates and turn
  at their front whatever goes along a line. `turnedByMirror` in `Rules.cpp`
  answers that for the fire of turrets, the sight of a Witch and magic
  reflections, and `Beams.cpp` for light. The back is a solid unit like a rock.
- `mirrorHits` lists what every magic mirror sees, and `reflectedPath` where it
  goes. All of them act: a unit that two mirrors see becomes two, heroes and
  objects alike. Images of one unit that meet are one again. `turnAsImage` turns
  what has a direction as its image is turned, a turret and a hero's facing
  included. The whole activation is one transaction: when one path is blocked
  nothing is reflected. `magicMirrorTileFor` and `plainMirrorTileFor` map a
  mirror to the other kind facing the same corner; orientation and faces are
  computed on the magic tile.
- The magic mirrors are the mirrors the game had before the split, and
  everything stored about them is unchanged so that boards, saves and
  recorded solutions read as they did: raw ids 22 to 25, the grid symbols
  `1` to `4`, and the stored names `Mirror North-West` and so on, which is
  also what the manifest's tile entries and the thumbnail file names use.
  Only the enumerators were renamed. The plain mirrors are appended, are
  stored as `Plain Mirror ...`, and in a board file are the magic mirror's
  symbol plus an `@mirror {"cell":[x,y,z],"kind":"plain"}` record
  (`readMirror`), as an emitter is a turret plus `@beam`.
  `tileTypeDisplayName` gives what a person reads, `Magic Mirror ...` and
  `Mirror ...`; the palettes take their names from
  `editorTilePalette::groups`. Do not rename the stored names: a solution
  file is rejected unless it re-serializes to itself, and the profile reader
  matches the table exactly.
- `CrystalMagicMirror*` are magic mirrors that are organic (record kind `crystal`).
  `firstUnitSeen` finds them from behind only, `turnAsImage` turns them by their
  faces, and `beamAdmits` lets one go on into the terrain that it keeps the light
  from. There is no plain or vertical one.
- **Tile characters have nearly run out.** Each tile has a character of its own in memory, and
  `\xff` and a few control characters are all that is left. That is why a crystal lamp
  cannot shine down. The next family of tiles needs a wider type first.
- The Prism (`CharacterAbility::Prism`, `applyPrisms`) changes the type of the lamp in
  front, so a lamp's color can differ from the authored one: read it from the
  state, not from the puzzle. A board with a Prism loads the models of
  all colors in `prismColors`.
- Vertical mirrors are four more families of each four tiles, appended:
  `MagicMirrorUp*`, `MagicMirrorDown*`, `PlainMirrorUp*`, `PlainMirrorDown*`,
  named for the side that the level face looks to. They are magic or plain
  mirrors in every query above; `tileTypeIsVerticalMirror` and
  `mirrorVerticalFace` tell them apart. `rules::mirrorFaces` gives offsets in
  three dimensions, and `ReflectionRay` and `rules::LightDirection` go up and
  down as well as to the sides. Portals are only asked about on level steps.
  Light passes every terrain, up and down too. A magic reflection passes a
  grate, whose cell is as open as air, and can end below its bars;
  `rules::platformClosesWay` is what an elevator platform stops of both. A
  reflection can end above the board's top layer and then falls to what is
  below, and cannot end under the bottom one. They are drawn without
  `mirrorModelRotationOffsetRadians`: use `config::mirrorModelRotationOffset`.
- A grate is a sheet at the top of its cell, and `Puzzle::hasGrate(cell)` is the
  question to ask. It is a floor for what is in the cell above (`isFloor`) and lets
  no unit through, up or down, except in green light. `tileTypeIsSolidBlock` is true
  for `GrateFloor` for the same reason, but its cell admits units
  (`cellAllowsEntity`). Code that goes up a stack must stop at a grate
  (`stackAbove`, `stackOnLift`), or units under one get a load they do not carry.
  It does not bank water (`tileTypeBanksWater`).
- A grate alone in its cell is that cell's tile, and files keep it as `@grate` over a
  plain ground symbol, as `@crumble` is. Over a unit, a plate or a conveyor
  (`tileTypeFitsUnderGrate`) it is a `Puzzle::Fence` with the tile `GrateFloor`
  and side 2 in its `edgeKey`, written as the same `@grate`.
  `puzzleRecords::settleGrates` turns one form into the other whenever what is
  below comes or goes, so no board has two forms and old digests stay.
- A mirror path that turns a unit over, so that up is not up in its image, sets `tumbling` on
  the unit: it lies on its side and has yet to come to its feet. In the cell where it
  came out, that is a fall for vertical pink light even with a floor below
  (`FallingLight::tumblesIn` in `fallTarget`), if the end of the light is free. The next layer of falling ends
  it, and `standUpAtRest` ends it at once for whatever no light takes along. It is saved, as a
  checkpoint can be made in between. Whoever walks into such light on a standing mirror stays;
  over a mirror sunk in water, light takes them (`shinesThrough`).
- A level mirror breaks under a hero, on land and in water (`heroBreaks` and `breaksMirrorIn`), since 2026-12-31,
  at the owner's word: the hero comes down in its place. A vertical mirror holds heroes and enemies. Things
  stand on any mirror on land, and break any in water.
- `MirrorEntityPreview::destination` is the cell of the image, at the end of the beam. Where the unit
  ends after a fall is in `after`. `axes` are the images of x, y and up. The ghost and the unit are drawn
  with the heading and the head of the image (`overturnedBy` in RenderFrameBuilder.cpp), turned about the
  middle of the cell. Left and right are not exchanged, as no turn does that.
- A unit that comes out lying gets up in its own time (`EntityVisual::overturned`: 0.1 seconds lying,
  0.2 getting up), and nothing waits for that. A step makes it faster. The one exception is a unit that
  light takes from a floor: that action lasts 0.4 seconds instead of one layer of falling, as light takes
  units in the middle of an action (`overturnedInLightSeconds`, `plans::planFalls`). The undo of a swap
  lasts at least 0.2 seconds, to lay the unit down again. `ActionPresentationTimeline::overturned` keeps the
  axes for it, in saves too.
- Completion requires every living hero on an End and every End occupied by a
  hero. An End authored one cell above a movable binds to that original
  movable's stable index. `rules::endCell` derives its current cell; an End
  beneath a block stays fixed. Missing/dead supports cannot remove a goal from
  completion requirements. Rendering follows the support's actual drawn deck,
  and goal audio resolves each before/after position. No extra save fields are
  needed because attachment derives from the authored board and live movables.
  Pressure plates drive devices; a rock or mirror on an End cannot satisfy
  completion. Space/Activate pulses all buttons and toggles all levers occupied
  by living heroes, and activates eligible magic mirrors together. Button pulses
  switch on and off within that activation, resolving both device phases before
  commit; lever signals persist until toggled again. Transient button cues retain
  physical cap/gate cycles and sounds when final signal state matches the start.
  Persistent switch state belongs in deltas and replay expectations.
- Levers, buttons and pressure plates animate through ordinary action
  timelines. Control travel is recorded for chained movement, concurrent
  actions, undo/restart and profile persistence. An empty control track
  array restores the settled poses. Lever and button cycles take
  0.22 seconds; pressure travel takes up to 0.12 seconds, including zero-time
  mirror actions. Gameplay draws the generator's fixed and moving component
  pairs with affine model transforms; editor previews and thumbnails keep the
  combined models.
- Buttons and levers use N/E/S/W edge placements facing the owning cell's
  center. Button characters are `b`, `y`, `z`, `~`; lever characters are `%`,
  `&`, `[`, `]`. The `b` tile and the `Button` spelling in puzzle files both
  designate Button North. Solution digests use the full tile name. Append new enum variants to
  preserve existing raw tile IDs. `tileTypeQuarterTurns` says how far a tile
  is turned from the north-edge asset orientation. Types that turn into each
  other are one row of `tileRings`, and `tileTypeDefinitionTable` keeps the
  order of `TileType`.
- Maker enables `PuzzleEditor::enableExplicitLinkEditing`: device source lists
  remain authoritative, including different lists on same-colored devices.
  Connect keeps its starting endpoint selected for source fan-out or device
  fan-in. Clicking an existing source/device wire selects the clicked endpoint
  without recording an edit. Disconnect detaches the selected endpoint;
  Deselect only clears selection. These menu commands consume their frame so
  board-cursor activation cannot immediately reconnect or reselect.
- The legacy puzzle editor authors signal-source links by color.
  `PuzzleEditor` keeps a color for every pressure plate, button and lever
  (`linkColors`) and device; a device is linked to the plates of
  its color (`linkGroups`, `linkedPressurePlates`, compared as 8-bit RGB).
  Editor device records keep empty `pressurePlates`; `linkedDefinition` is
  the single place colors become explicit lists, for saving, drafts and
  `documentToPuzzle`. Loading derives colors from the explicit lists
  (`linkColors::groupByColor`), recoloring legacy groups so links survive a
  save.
  `Puzzle::LinkColor` (`@linkcolor`) stores only the colors of plates that
  drive nothing. Rules, rendering and solution digests use the explicit
  `pressurePlates` lists.
- The puzzle editor's tool cursors (eyedropper while Pick Tile is held, a
  brush tinted with the active link color while Paint Link Color is held)
  are drawn in code (`EditorCursorArt.hpp`) and owned by `ApplicationTools`.
  `updateEditorInteraction` records which one the pointer wants;
  `Application::update` applies it once a frame, before any early return, so
  menus, modals and the fly camera restore the system cursor. While either
  key is held, `updateHeldTool` owns the pointer outright: it ends
  any tile, ground or gizmo drag, sets no `hoverCell` (so no preview), and
  nothing else in `updateEditorInteraction` runs.
- Elevators (`Puzzle::Elevator`, tile `=`) keep their platforms in
  `GameState::elevators`: one entry per board record, in record order, holding
  the platform cell and cycle phase (`rules::elevatorStopIndex`/
  `elevatorNextPhase`). Activate sends the platform that a hero stands on to the
  other stop (`applyElevatorActivations`). A hero who walks into the empty stop
  calls it: `MicroStepResolver::bringCalledElevators` brings the platform in one
  micro-step and the hero steps on in the next. `StepResult::calledLift` is the
  board in between, which the planner shows as a first leg (`liftComesFirst`),
  so the lift is seen to arrive before the hero walks. An occupied stop is for
  an ordinary push. Rules that ask about static solidity or support around a
  platform must use `rules::liveTileAt`/`cellAllowsEntity`, never
  `Puzzle::tileAt`, because the authored cell is open shaft once the platform
  leaves. A move is all or nothing; a blocked shaft drops the call. Carried
  units join the closure and count as moved for turrets and attacks.
  `StateDelta::elevators` carries platform changes by index. The profile writes
  `elevators` only when non-empty. Solution digests hash elevator records for
  boards that use them. Reservations claim the full shaft of a moving platform
  (`addPlatformReservations`). Presentation animates platforms as
  `EntityKind::Elevator` motion tracks; a leg in which a platform moves runs
  longer by its travel time (`config::elevatorSecondsPerLayerPerStep`), riders
  walk first and then ride, and `GameplaySession` takes the longer timeline as
  the action duration. Platform drawing keeps the model's top flush with the top
  of its layer (`ElevatorVisuals.hpp`); do not apply per-tile scale to it.
- What moves a unit moves heroes too: the Thief's pull, the Witch's swap and the
  Bard's aura treat them as any other unit, and must go on doing so. The aura is
  judged before the step (`deriveBardInfluences`), reaches two tiles and two
  layers, never pushes, and leaves mirrors, emitters, gems and trees
  (`tileTypeFollowsSong`). A turret turns with it, and with nothing else that moves it.
  Only a Bard of the played hero sings (`StepScope::singer`, unset for every Bard).
  Each planner that lets units move by themselves takes the singer from
  `GameplaySession`, the planning stamp contains the played hero, and the solver
  passes the hero of its move. A saved action does not say who was played, so the
  check of a save tries each Bard and nobody (`possibleSingers`). A slide that was
  planned to its end goes on as planned when the player changes the hero halfway.
  `moveRaftsForBard` moves a crystal that sank, with what stands on it. A `Tree`
  is a movable entity that `isUnitLocked` always holds and `isFalling` never
  lets go. A Druid's crystal remembers what it was (`crystalOrigin`); one
  without that turns into a tree and back.
- A hero is a unit to another hero's push. `resolvePlayer` builds one line
  with `pushChainAt`, which counts heroes with blocks, turrets and enemies and
  ends at the pusher, and `pushPower` is the most units that line may hold.
  One hero with room behind it goes through `resolveAllyPush`, a longer line
  through `pushChain`. Both judge Cleric protection where the whole line comes
  to rest, before any hero in it falls, and finish a shoved hero's step so a
  shove never spends its input. Only direct input pushes: a hero with no push
  power, or one sliding or riding a conveyor, waits for the hero ahead as
  before. `CharacterAbility::PushAlly` and `PushableAlly` gate nothing now;
  their bits stay for saved grants. A hero another control group's hero
  shoved plays its walk, not the push (`shovedByAnotherHero` in
  `GameplayPresentationTimeline.cpp`); one shoved through a rock in a Knight's line
  still plays the push.
- Gameplay outcome audio is transient. `PhysicalAudio` shares contact calculations
  with water rings and landing dust; audio stays enabled when dust is disabled.
  `CombatAudio` follows resolved attack markers, death animations and per-leg
  turret impacts. `HeroAudio` follows committed crystal, wardrobe and gravity
  protection visuals. `MechanismAudio` follows lock/lever/goal state edges,
  platform travel boundaries, gate rear clearance, robot reversals, actual Bard
  aura displacement and ladder rung contacts. `movementLoopState` filters the
  robot, ice and lily beds against active motion and carrier state.
  Bard attribution uses resolved motion and state rather than a rule cause
  marker. A completely blocked secondary Bard whose intent changes no state
  remains indistinguishable from an inactive Bard when resolving aura conflicts.
  Turret fire is emitted with the authoritative shot event.
  The scheduler caches presentation leg ends separately from mechanical times,
  so platform arrivals and late animation tails do not lose or precede cues.
  Neither those cached ends nor the restart's `silentReset` flag enters saves.
  A new forward solve emits one puzzle reward; solved checkpoints and undo do
  not. Completion rewards and world-transition accents set
  `SoundSource::survivesWorldChange` so their tails can finish after a world
  change. Explicit cancellation still stops them. Undo/restart acknowledge only
  newly accepted actions, after cancelling outstanding one-shots; holding undo
  must not cancel its own tail every frame. Blocked-step audio shares the visual
  bump throttle. UI components and Maker queue semantic `UiSound`s, drained by
  Application; no-op controls, hover and repeated pointer/stroke updates are quiet.
  Music selection falls back to the loaded track for puzzle 0, then the lowest available puzzle ID;
  the manifest lookup itself remains exact for editor semantics. Title and Maker
  editing use the default track, gameplay/playtests retain character overrides.
- Action feedback is what the world does back when something is done to it:
  dust where a hero shoves or drags a stone off its spot, dust where a stone,
  a hero or an enemy lands from a drop, a little dust under a walking hero's
  feet, and a shove at whatever a hero walks into that will not move. It is
  drawn and nothing else. No rule reads it, an action running backward raises
  none, and neither a checkpoint nor the input log carries it.
  `GameplayPresentation::buildActionFeedbackCues` reads a started action's
  motion tracks and returns `GameplayFeedbackCue`s for the pushes and the
  landings. They ride on the scheduler's in-flight action beside its sound
  cues, come back from `GameplaySession::appendReadyFeedback` when the action's
  clock reaches them, leave `GameplayLoop::update` in
  `UpdateResult::feedback`, and `ActionFeedbackEffects` turns each into
  particles. A push raises dust once, where the stone sets off, and only from
  ground. A landing raises it only on ground: not for a unit that sinks in
  water or falls off the board, that climbed down a ladder, or that an
  elevator or a minecart carried down. Its strength grows with the unit's
  weight and the height of the drop. Footsteps are found another way, below.
- A footstep's dust leaves the ground where the foot is seen to come down, on
  the frame it does, and no action schedules it: `FootfallTracker` in
  `Footfalls.hpp` finds it in the frame being drawn. Anything worked out
  beforehand from the clip and the action predicts the picture, and is wrong
  wherever the picture is not the plain clip. A walk fades in from standing
  and out again, a shove plays a few frames of the push in place, a turn
  carries the clip's phase across it, and a table of footfalls placed by the
  action's timeline missed steps at each of those; the owner saw them missing.
  So `Application::presentFootfalls` hands the tracker every gameplay frame
  once its tiles are built and before its particles are added, in
  `Application::addBoardEffects`, which the game's frame and the Maker's
  playtest frame share. The tracker keeps
  an `AnimationController` of its own and feeds it the frame's tiles, as the
  renderer feeds its own, so both fade from the same clip by the same amount;
  it poses each walking hero's skeleton by the calls the renderer makes
  (`sampleGltfSkinPose` or `sampleGltfSkinPoseBlended`) and places the foot
  bone by `IsoScenePreparer::modelTransformPoints`, which is the renderer's
  own transform for the tile: position, facing, the lean and turn of a shove,
  and the hero's scale. A foot has landed when its bone, having been lifted
  past three times the height it stands at, is back within a quarter over that
  height; each hero's standing height is measured from its own skeleton, as
  each model is fitted into its tile by its own bounds. One foot counts as it
  goes up. A run fades in from standing with no step behind it, and the foot
  that pushes the hero off then kicks back in plain view over ground nothing
  has landed on, which read as a step the dust had missed at the start of
  every run; so the last foot to leave the ground a hero has stood on since it
  took up walking, with the other already in the air, is a footstep too,
  placed where the bone is as it clears the ground. A walk that always has a
  foot down never has one. The cue is the bone's place on the ground, the way
  the hero is travelling, and the foot's outer side, `outward`, at which
  `ActionFeedbackEffects` raises the puff: raised at the bone it is inside the
  shoe, and unseen until the hero has left it behind. Skeletons and clips are
  read once by `loadHeroSkeletons`, on another thread, with their vertices
  dropped; until they are in, a second or so after startup, walking raises no
  dust. Audio uses the same contact cues independently of the dust setting,
  retaining a grounded cadence only for models/clips without pose data.
  `walkingHeroesOnGround` in `GameplayAudioMotion.hpp`
  further filters carried, sliding, belt, airborne and reverse travel; an idle
  tail is retained only for a hero the pose tracker already followed.
  `heroesOnGround` names the heroes whose feet count in a frame: on
  ground, not in the air, on a ladder or between floors, and not being walked
  backward by an undo. Only a hero drawn in a walking use, or fading out of
  one, is posed, so a hero standing still costs nothing; a hero is taken up
  while it walks and followed until its feet are set down, which makes the
  feet it stops on steps, two if it stops in mid-stride, and those an undo
  stops on not. Keep the tracker fed every gameplay frame, steps or none: the
  crossfade it mirrors is carried from frame to frame. It does not see the
  animation editor's preview pose or a clip the renderer is still loading, and
  for those few frames may differ from what is drawn. What nothing helps is
  that the dust stays where it rose while the hero runs on at a fifteenth of a
  tile a frame, and that a foot comes down under the hero: walking away from
  the camera the puff comes out from behind the hero beside the foot that
  kicks up, and walking toward the camera the hero hides nearly all of it.
- A step that cannot be taken at all is the planner's `Impossible`, fresh or
  remembered, and `GameplaySession::takeBlockedSteps` returns those since it
  was last asked, one for each controller and direction. A step refused
  because an action is still in flight is not one. A held direction is tried
  on every frame, so `GameplayPresentation::noteBlockedStep` picks the reports
  a hero shows: a press always, a held direction only if the hero has moved
  since its last bump, which is what makes walking into a wall bump it once
  and standing against it not at all. The bump waits until the heroes
  concerned have stopped. Then the hero shoves: the push animation for
  `actionFeedbackBumpSeconds`, a lean toward the obstacle and back
  (`stepBumpOffset`), and a turn to face it (`shoveFacingOffsetRadians`).
  All three are added to the hero's own tile in `RenderFrameBuilder` and to
  nothing else. The lean and the push end with the shove. The turn does
  not: the owner asked that a hero be left facing what it pushed at. It is
  `PlayerVisual::shovedToward`, the way the hero looks, drawn as an offset
  from its facing. A blocked step is no move, so the state's `facing` and
  the visual's `facingQuarterTurns` stay as they were: what a hero carries
  turns with those, `carriedTurnOffset` draws the difference between
  them on its riders, and a recorded solution holds no blocked step to turn
  anything by. Do not make the turn stick by writing either. So a hero
  that carries something turns under it, and the turn is not in a saved
  game. `beginAction` takes the turn away from a hero the action moves,
  changes in any way, gives an animation other than standing, or whose
  controller acts, which is every case where the action says where the
  hero faces; a hero the action only keeps standing goes on looking at its
  wall. Rewinding and resetting take it from everyone. Any action that
  moves or animates the hero ends its bump at once (`endStepBump`), and
  `syncToGameState`, which puts every hero at rest, puts a shoving one back
  into its push and leaves a turned one turned. The puff of dust needs
  ground under the hero and something on the board in the way; with nothing
  in the way, as past the board's edge, the hero only leans, and does not
  turn. A long step through orange light that has no room to arrive is shown
  as refused instead (`BlockedStep::strideDestination`, from
  `rules::heroStrideTarget`): the hero leans without pushing and is tinted red,
  and a red copy of it flashes where it would have arrived, drawn through what
  stands there (`GameplayPresentation::stepRefusal`, `appendRefusedGhost`,
  `RenderTile::overlayTint` and `seenThroughWalls`). A refused pink teleport
  is shown the same way, at the end of its beam (2027-01-01).
- The dust is ordinary particles: unlit, tinted by `actionFeedbackDustColor`,
  depth-tested and never on top. Its four sprites, `DustPuff01` to
  `DustPuff04`, are drawn by `tools/make_dust_puffs.py`, and the
  `python_regressions` suite holds the shipped files to what that script
  draws, pixel for pixel. Their bytes differ: the shipped files carry a
  content-credentials chunk (`caBX`) that was added on their way into the
  repository, which the script does not write and stb_image skips, so running
  the script again changes the four files and nothing that is drawn. A puff is
  about seven tenths of its quad across, and the sizes in
  `ActionFeedbackEffects.cpp` are tuned to that, so a sprite of another fill
  needs them changed. `renderActionAssetRequirementsForPuzzle` requires all
  four for every board, because the effect is over before a texture first
  asked for on its first frame would have streamed in.
  `ActionFeedbackConfig.hpp` holds the switch and the tunables.
- The content pipeline accepts `KHR_texture_transform` only when it is an
  identity (the Kenney kits attach one naming just the texture coordinate set
  in use). Any real offset, scale, rotation or texcoord override is still
  rejected until MeshMaterial represents UV transforms.
- Starting a new game on a selected slot is one dependent shell command. The
  start action runs only after the slot switch commits successfully; a switch
  failure preserves the current profile and title error state.
- Options pages measure their required height from the declared layout rows.
  When space is short, the page scaffold, row geometry, prompt glyphs, control
  strokes, and type share one vertical scale so all rows and Back remain usable.
- Static loading, CPU skinning, and GPU skinning share the source-to-model
  transform. Positions and tangents use the forward linear transform; normals
  use its inverse transpose. Tangent frames remain normalized, orthogonal, and
  preserve handedness. `skinGltfMesh` remains a single-clip CPU reference for
  geometry and attachment tests. Runtime animation uses `sampleGltfSkinPose`
  and `sampleGltfSkinPoseBlended` to build GPU palettes; the unused blended
  CPU vertex-skinning API has been removed.

## Renderer contracts

- A bard's song area is drawn by `song_area.frag.glsl` alone, from the faces that
  `appendBardAura` makes: a carpet (`SongCarpet`), pieces of a sheet of music that
  stand on its border (`SongSheet`), and light that hangs below them where the ground
  drops (`SongVeil`). Its measures are in `SongAreaConfig.hpp`; `songAreaSize` and
  `songVeilDepth` have to agree with `reach` in `deriveBardInfluences`. The sheet leans
  outward at the left and right of the view, since an upright one shows only its edge
  from above. The notes are distance functions in staff spaces with the proportions of
  engraved music, so there is no texture. They only go along the straight sides, and
  the shader turns them round where the back of the sheet is seen.
- What the song does to the units in its area is drawn only, and no part of the
  state or the action timelines: `RenderFrameBuilder.cpp` has it under "Moved by the
  song". `danceToSong` puts a dance clip in place of standing and of walking
  (`song.dance` and `song.dance-move` in the animation catalog) and leaves every other
  clip alone. `bopOf` lifts and stretches objects, and `bopUnder` carries what stands on
  them. All of it runs on the world clock at `songBeatsPerSecond`, the tempo of the
  Bard's music, so clips, objects and notes keep one beat. The clips come from
  `tools/make_dance_animation.py`, and the shader repeats the tempo. `GameplayLoop`
  tells the presentation who is played (`followPlayedHero`), which fades the area.
- Model geometry arena buffers are reclaimed when their last slice is released.
  Runtime eviction releases slices only after every referencing frame fence
  clears the retirement mask; uploads must also complete before release.
  Empty slots are reused without renumbering live allocations, and allocation
  rollback reclaims newly empty buffers while preserving shared live owners.
- Geometry statistics separate requested slice payload from reserved VkBuffer
  capacity (free space and alignment gaps included). Both uploading and retiring
  slices count until release. Capacity is included in VMA allocation totals;
  VMA allocation padding and heap blocks are separate. The model residency
  budget still limits payload, not a strict cap on geometry capacity: partly
  occupied blocks and the preferred 32 MiB vertex / 16 MiB index sizes retain
  slack. Do not interpret geometry reclamation as a strict physical-memory cap.
- Nothing made for one frame comes from the heap: see
  [AGENTS.md](AGENTS.md) for the rule and
  [docs/frame-allocations.md](docs/frame-allocations.md) for the arena types,
  how to find an allocation in the running game (`SOKOBAN_TRACK_ALLOCATIONS`),
  and what still allocates when an action starts or ends.
- `frameArenaMemoryStats()` reports all live CPU `FrameArena` reservations and
  their peak combined capacity. Accounting changes only on construction and
  destruction; bump allocations, reset and borrowed array views do not change
  reserved bytes. This payload storage is already included in process memory
  and excludes allocator overhead. Keep it separate from resident memory and
  from each arena's used-byte high-water mark.
- Legacy ground glTF/bin sources and PBR GLBs remain inputs to current ground
  validation, geometry/GPU fixtures and optional PBR authoring. Their absence
  from the active runtime manifest does not make them deletion candidates.
- `AnimationController::updateInstances` owns playback per nonzero
  `animationInstanceId` and emits a pose for every valid instance on every
  frame, including paused clips and previews. Frame-indexed GPU palettes need
  that publication even when clip/time are unchanged. Preview overrides only
  instances of its selected model. Crossfades use the separate frame transition
  clock, so clip resets, paused clips and reverse playback preserve fade timing.
  `clear()` resets loaded clips, preview inputs and all instance playback.
- Ground geometry processing derives exposure from the final emitted tiles on
  the same layer, even when loading baked rim caps.
  Eligible terrain is opaque, fixed, unanimated unit ground at its authored
  integer cell, using the canonical GroundRock01–10 source model contracts.
  Hidden overworld screens, custom models, scaled/transformed tiles and editor previews
  cannot occlude eligible ground. Validate all side patches and the bottom
  before using source index variants. A candidate hidden side
  remains visible until its neighbor has a validated, resident mesh.
  Index variants share original vertices/materials and retain the original
  index prefix, painted top and bottom. Main draws, shadows, batching and the
  point-shadow cache must use the resolved mask. Account for every appended
  index in upload/residency budgets; compare draw calls and GPU time using
  `--disable-ground-geometry` before expanding the experiment.
- Portals share `renderFrameParts::appendPortalVisual` across gameplay, editor
  and thumbnails. An invisible upright hull retains the authored edge's pick
  cell and camera bounds. The elongated oval aperture stands upright on that
  cardinal edge; its horizontal face normal follows that edge's cardinal axis.
  Animated rings surround a nearly black cool-purple center, and a diffuse
  horizontal beam fades away from it without defined trails. Tiny subtle dots
  concentrate near the center. That is the front, the side the face's normal
  points away from and the only one that transports. From the other side the
  same shader draws an empty hoop with a clear middle, so do not flip the
  normal. The aperture uses `PortalEnergy`; twelve radial
  axial sheets use `PortalBeam`, with translucent, two-sided HDR rendering and
  no shadows. Composite `PortalEnergy` after the beam and other translucent
  faces so the dark core covers their intersections, while retaining depth
  testing against the opaque world. The 64 tiny round dots reuse `ParticleGlow`.
  Shader animation uses the existing effect clock. Evidence fixtures must
  retain `isoFaces` as well as particles and tiles so their rings and beams
  reach the same renderer path. Thumbnail crops include the energy geometry.
  Visual Studio's default launch uses `out/dev/Debug/sokoban.exe`; rebuilding
  `dev-fast` leaves that executable unchanged. Verify the user's launch build
  and capture a puzzle with an authored portal from that executable after changes.
- `ProcessedGround` is the Vulkan-free boundary description: cells are sorted
  by layer/row/column, with exposed side masks, side/diagonal model identities,
  and convex/concave corner masks. Side order is N/E/S/W; corner/diagonal order
  is NW/NE/SE/SW. `GroundGeometryCache` compares exact sorted eligible cell/model
  signatures, rather than trusting a hash. Ground edits, model assignments,
  move/delete source previews and view/layer visibility changes rebuild it;
  paint colors, unrelated actors and render-list ordering do not. Application
  owns separate gameplay, editor and puzzle-preview caches. Cache storage must
  retain capacity, and descriptions must not borrow frame or manifest pointers.
  GPU readiness remains a renderer decision and must not invalidate this cache.
- `GroundRimSurfaceCache` owns completed world-space cap patches, normals and
  wall coverage, keyed by exact resolved geometry inputs. It stores only active
  rim surfaces and retains working capacity. Reordering tiles, painting and
  camera movement reuse geometry; changed inputs rebuild affected surfaces.
  Main and preview preparers own separate caches. Update before auxiliary tasks
  start, then keep lookups immutable until those tasks finish. Prepared faces
  and shadow lists own copies, so older frame leases survive subsequent updates.
  Readiness and draw-budget fallback must update the cache from the newly
  resolved flat/rim profiles before preparing either pass. Keep paint/material
  state per-frame. Snapshot counters and retained bytes in each prepared scene
  for evidence; a cache hit does not eliminate projection/culling/sorting work.
  `compileGroundRimSurfaces` is the owning renderer-independent live compiler;
  the optional chunk path below avoids per-frame cap projection and sorting.
- `GroundChunkGeometryCache` compares exact sorted eligible cell and surface
  keys, plus the optimizer flag, and owns immutable 8x8-cell chunks per layer.
  Each vertex stores world position, facet normal, normalized quad coordinates,
  all four wall-coverage weights and stable tile slot. Full-record deduplication,
  cache ordering and fetch compaction use the pinned meshoptimizer v1.3 subset;
  no simplification, quantization, degenerate removal or winding change occurs.
  Material, camera and source-order changes reuse geometry. Exact baked cap
  matches seed construction; `.grm` does not persist the chunk payload yet.
  `PreparedGroundChunkDraw` requires a complete, unique, ready chunk with exact
  keys and valid effective paint textures. It suppresses individual caps in
  main/sun-shadow lists, while retaining body models and logical selection.
  On-demand picking projects indexed triangles; old scenes own their generation
  and captured per-slot pickability. Main chunks cull using completed cap AABBs;
  invalid bounds fail open and sun caster records remain. Active point-shadow lights use the legacy
  path. Canonical gameplay opts in through `--ground-chunks` with the default rim settings or
  tuning; drafts and previews stay on the legacy path for this experiment.
  `VulkanGroundChunkCache` publishes only after its upload fence signals; stale
  generations remain until both upload and referencing frame fences finish.
  Budget is 8 MiB per generation / 32 MiB retained device-local buffers, with
  separately reported temporary staging bytes. Warm frames upload no geometry;
  dynamic SSBO entries carry per-tile paint/tint/grid state. Preserve draw-budget
  reserve for these entries and fallback caps while publication is pending.
  Preserve the requested immutable generation through temporary flat draw-budget
  fallback so its upload can finish and a fresh frame can adopt the rim chunks.
  `--disable-ground-meshoptimizer` retains chunks for lossless-pass comparisons.
- `BoardGroundGeometry` compiles authored static ground through `tileVisual`,
  manifest scales and shared exposure rules. Content staging writes versioned,
  bounded, checksummed `.grm` cap artifacts for every campaign puzzle and the
  fully composed overworld in normalized world coordinates, with package-index
  entries. Increment `processedGroundArtifactCompilerRevision` when topology,
  fracture, normals, coverage or geometry-key semantics change. The incremental
  stage verifies full artifact parsing and current semantic fingerprints before
  skipping; missing/corrupt/stale derived geometry must trigger a restage.
  `RuntimeGroundGeometryStore` checks the semantic fingerprint before publishing
  an owning immutable artifact. Main/preview stores are separate; stable source
  and boundary revision performs no I/O or allocation. Invalidate on canonical
  publication and manifest reload. A cached miss retries after invalidation or
  revision change, so new build output may require a board reload for adoption.
  Frames retain artifact ownership after store changes. Surface-cache import
  requires exact resolved model/origin/elevation/mask/profile keys; visibility,
  GPU readiness and draw-budget fallback remain authoritative. Drafts use the
  live compiler. Cached baked provenance may outlive the provider; active baked
  count, imports this preparation and total imports describe different things.
- The default-on **Smooth Ground Rim (prototype)** control, or `--ground-rim`,
  requests broad chipped facets with nominal tile-unit width/depth. It requires
  ground processing. Disable it with the control or `--disable-ground-rim`.
  `GroundRimGeometry` and `GroundRim.glsl` share the same
  triangulated height field. Integer hashes of world grid corners determine
  width and depth; exposed outer borders interpolate corner depths linearly
  so arbitrary authored body edge segments seal. Hidden cap borders share
  corner radii/ramps, and concave corner patches use the opposite diagonal.
  Irregular inner strip knots straddle the tile midpoint; their inset widths
  stay below the corner diagonals and 0.40 tiles to keep the central fan valid.
  CPU cap tessellation, body deformation and shadows must agree on that field.
  Rim patches carry per-vertex wall coverage: lowered border vertices are one,
  flat inner vertices are zero. Preserve coverage through preparation and
  triangle encoding. GroundSplat passData[2].xyz holds published wall
  albedo/normal/ORM handles; passData[3] holds the four coverage weights.
  materialOptions.x and textureOptions.w hold the source tile origin for
  wall UVs; passData[1].yz still holds the independent paint-region origin.
  Interpolate coverage on the same quad triangles, then smooth it in the
  fragment shader. Blend wall/paint albedo, ORM and world-space normals before
  lighting. Wall UV0 uses tile-local tangent and source height / 2.5, so the
  lowered outer border starts at V=0.4. Blend side projections at corners and
  preserve N/E versus S/W normal handedness. The cap uses an average sandstone
  tint; authored wall plates retain their individual factors and inherited
  per-tile UV seams. Missing/unpublished wall albedo disables the material
  blend; optional data maps have neutral fallbacks. Require all rim maps via
  GroundSplatTextures::sampledTextures and check publication without allocating
  a descriptor snapshot. Geometry, shadow silhouettes and draw counts stay
  unchanged by this material treatment.
  Compress only the upper body band; maximum varied depth (1.35 times nominal)
  must remain below that band to keep
  its deformation monotone. Preserve UVs and tangent handedness, transform
  normals with the inverse transpose Jacobian and tangents with the forward
  Jacobian.
  Logical square cells and full-cell picking remain intact; paint follows the
  visible cap. Resolve the treatment for the whole participating view only
  after every source mesh is resident and validated, and recheck after asset
  maintenance. Readiness changes must reprepare the cap scene and its shadows.
  `--evidence-ground-rim-fixture` requires a bounded `--evidence-output` run;
  compare defaults against `--disable-ground-rim` to inspect boundaries and cap/body seams.
  Main/preview/UI share the existing draw-instance budget. Check the prepared
  scene reserve before recording and flatten both rim cohorts if it does not
  fit; point-shadow batches use the same reserve and can fall back to pushes.
  Keep the fallback latched for that prepared-frame lease and report resolved
  rim tiles/fallback in evidence. Curved rims, arbitrary mesh unions and
  cross-layer terrain shaping remain
  outside this prototype. Ground-body counters omit the extra cap geometry;
  compare total triangles, draws, memory and timings before making cost claims.
- The scene target is floating-point linear light. Tonemapping writes linear
  values to the sRGB display attachment, which performs the only display encode.
  Player-facing UI is composed after tonemapping.
- Terrain companion textures use `<albedo manifest name>Normal` and `...Orm`.
  The twenty land and sixteen `GroundBed` layers from
  `tools/make_terrain_layers.py` follow it; add a new layer there rather than
  by hand.
  GroundSplatTextures resolves them for default, overworld and editor-assigned
  layers; sampledTextures is the residency list. Ground masks store four
  normalized material weights in RGBA, with alpha used as texture 3 coverage.
  Legacy grayscale masks convert to (1-gray,gray,0,0) before upload/BC7 and
  painting; RGBA saves preserve every layer. Ground passData[0] packs normal
  handles (0,2)/(1,3) in xy and ORM handles (0,2)/(1,3) in zw as exact 24-bit
  integers (two 12-bit handles). passData[2].w packs albedo handles 2/3;
  passData[1].x carries specular strength. The splat and model shaders share
  PbrLighting.glsl, retaining their distinct point-shadow tap counts. Terrain
  maps are linear repeat data and use the color layers' world UVs and weights.
  GroundRock model bodies use dedicated wall maps and UV0 tangents. Regenerate
  terrain maps before model variants; see docs/pbr-art-pass.md for coverage and
  remaining procedural-surface art gaps.
- Scene alpha stores the ambient-to-total-lit ratio for opaque pixels so SSAO
  attenuates ambient contribution without darkening direct or emissive light.
  Blended scene pipelines preserve the opaque mask behind them.
- The 3D sky draws once at the start of each initial opaque scene pass,
  including preview insets. Its three procedural cloud planes use fixed
  negative world Z heights and the shared effect animation clock for parallax
  and drift. It writes zero ambient-mask alpha and no depth, and is present
  in water refraction, atmosphere and world transitions. Thumbnail and animation
  preview studio frames disable `skyCloudsEnabled`. Shader colors are linear.
  The colours and the haze are tuned in `shaders/sky_clouds.frag.glsl`; the
  banks' heights, scales, drift, coverage and opacity and the cloud function
  itself are in `shaders/include/SkyCloudLayer.glsl`, which the cloud light
  map shares. Both support shader hot reload.
  Noise corners use integer coordinates and hashing so neighboring cells agree
  exactly; floating hashes can introduce seams through multiply-add contraction.
- `src/engine/render/SkyCloudLayer.hpp` is the CPU twin of
  `SkyCloudLayer.glsl`: the same banks and the same function without the
  slopes, for what has to know on the CPU where the clouds stand. Change
  one and change the other. `sky_cloud_layer` reads the shader's named
  constants out of its text and compares them, and fails on a constant the
  twin does not know; the offsets written into the function's body are not
  named and not compared, so `cloud_light` holds the twin's share of open
  sun on a sheet to the rendered one's at two times. A hot reload changes
  the sky and the light together but not the twin, so the motes and the
  wind's heading follow only after a rebuild.
- Set 0 contains scene/frame resources. Set 1 contains the variable-count
  sampled-texture heap and is the only binding in that set.
- Manifest textures own stable low descriptor indices. Discovered glTF textures
  own stable high indices. Appended manifest entries grow upward; newly
  discovered maps claim free high slots downward. Existing descriptors never
  move, and the two ranges must not overlap.
- Editor-appended models run the same material resolver and binding remapper as
  startup. Normal, metallic-roughness, emissive, and occlusion maps must work
  immediately without a restart.
- Descriptor updates are frame-local and occur only after the corresponding
  fence. Every allocated texture slot has a fallback descriptor. Evicted GPU
  resources remain alive until all submitted frames that reference them retire.
- Material-buffer entry zero is the fallback. Published model ranges remain
  stable while live and return to the allocator only after fence-owned
  retirement.
- Prepared skinned meshes retain their source payload when residency admission
  is deferred. Ownership moves only after admission succeeds, so retry does not
  require decoding again.
- Combined-image-sampler heap capacity is the minimum remaining capacity across
  per-stage and aggregate sampled-image and sampler limits after scene bindings.
  Every device-selection caller must provide all four descriptor requirements.
- A blocking asset wait retries retained CPU-ready payloads. It throws when
  queued work is blocked by retained data and no active operation can change
  admission; it must never poll that terminal state indefinitely.
- Resized painted textures publish transactionally. A failed replacement keeps
  the old handles and residency accounting live, and the paint revision remains
  pending until the renderer reports a successful update.
- Water depth contracts: `setWaterOffshoreDistances` (`RenderFrameParts.hpp`)
  gives each corner of a water cell its distance to the nearest solid block of
  its layer, up to `waterOffshoreLimitTiles`; call it after all of a frame's
  water is in. The distance rides on `w` of the quad's corners, over the
  world-space mark, and the strength (`WaterRendering::depthFade`) in bits 16
  to 23 of `textureOptions.w`. That float now uses all 24 exact bits, so
  decode it by rounding; adding a half breaks the lowest flag. The rings of
  exterior cells go on until the strips beyond them are at the limit, or a
  seam would show between the two.
- Projected water-ripple screen derivatives execute before the depth-dependent
  geometry branch. Conditional cellular searches may consume an analytically
  propagated footprint, but must not invoke implicit derivatives themselves.
- Water's static cell features are shared by the compute cache and procedural
  fallback in `WaterCellFeatures.glsl`. Binding 16 uses one buffer per frame in
  flight; update only after that frame's fence and preserve the compute-write
  to fragment-read barrier. Pipeline reloads invalidate both windows. Fragment
  specialization constant 1 enables the cache; `--disable-water-cell-cache`
  removes lookup work for a procedural performance control. Compare it using
  `tools/RunPerformanceSuites.ps1` on the same hardware and power state.
- One-shot command-buffer and fence lifetime belongs to
  `vulkanResources::beginOneShotCommands` and `submitOneShotCommands`. Preserve
  their cleanup behavior and diagnostic labels.
- A barrier that discards an image (`UNDEFINED` old layout) still names how the
  previous frame used that image as its source scope; an empty scope does not
  order it after that frame. The swapchain image's first barrier uses a stage
  the submit waits for the acquire semaphore on, and its last one names a
  destination stage so the render-finished signal covers it. A depth resolve
  target is written at `COLOR_ATTACHMENT_OUTPUT`, not at the fragment-test
  stages. A read-only depth attachment is stored with `STORE_OP_NONE`.
- A frame that runs out of draw-instance entries drops draws instead of
  failing. A single-instance draw may use the zeroed discard slot. A draw of
  several instances covers only `contiguousDrawInstances` of them, and a draw
  that needs all of its entries, such as a ground chunk, is skipped whole and
  counted with `recordDroppedDrawInstances`.
- A skinned glTF vertex may only carry weight on a joint of its skin; the
  loader rejects any other index. The index beside a zero weight is not
  checked.
- Animation key times are finite and never descend; `loadGltfAnimationClip`
  rejects a channel that breaks this, because the sampler bounds its search by
  the last key time. Equal neighbouring times are allowed.
- `collectRuntimeTextureCatalog` inspects its glTF documents on the shared
  task system and merges the results in manifest order. Its output and the
  failure it reports must not depend on thread timing: a failure is reported
  for the earliest step a sequential walk of the manifest would have failed.
  `inspectGltfAssetDependencies` and `resolveGltfMaterialTexturesUnder` are
  called concurrently and must stay free of shared mutable state.
- `VulkanSwapchainResources::beginOutput` ends drawing into the scene target
  once per frame, before bloom. Bloom and the tonemap both sample that target
  in place through binding 11. Neither refreshes the scene snapshot of
  binding 1, so a pass after bloom that samples binding 1 sees the last
  mid-frame copy, not the finished scene. Only the preview overlay does, and
  it wants the copy taken before the preview.
- A resize or a render-scale change keeps the pipelines. The two descriptor
  set layouts live in a shared `VulkanSceneDescriptorLayouts` that the next
  generation of descriptors adopts, and `createRenderResources` leaves the
  active pipelines in place when `VulkanPipelineFactory::builtFrom` says a
  new factory would be built from the same inputs. It compares every field
  of `VulkanPipelineFactory::CreateInfo`, and a pipeline must not start to
  depend on a render target's size.
- Whether a surface is one of the animated energy materials is asked of
  `isEnergyMaterial`, `isEnergyEffect` and `energyMaterialOrStandard` in
  `IsoScenePreparer.hpp`. A new energy effect is added there, not to the
  call sites.
- `SceneRecordingSession` records one frame, with a file for each topic
  (`SceneRecording*.cpp`); `VulkanSceneRecorder` keeps what lasts longer. A
  pass is a short function that names its steps and one member function per
  step.
- A pass of geometry starts with `beginGeometry`, which sets the viewport and
  the topology once. That holds only while the full-screen pipelines, which
  carry a static topology, are never bound inside one of those passes. Each
  step says the whole `DrawState` that it draws with (`setDrawState`), and
  only what differs from the last one is recorded, so no step has to put
  back what the next one expects.
- The pipelines are a table in `VulkanPipelineFactory.cpp`, one row for each
  `RenderPipeline`. Every one is valid once `create` has returned, so the
  recorder does not test them.
- Every one-shot command buffer goes through `beginOneShotCommands` and
  `submitOneShotCommands`. The UI image upload waits on its own fence, not
  on the whole queue.
- The draw-instance reserve that the rim guard and point-shadow batching
  share is in `DrawInstanceBudget.hpp`.
- A shader that samples after a per-fragment branch, early return or loop
  exit names its mip level with `textureLod`. An implicit level of detail is
  undefined there. The shadow maps, the atmosphere target and the cloud
  light map have one level, so the lookups in `DirectionalShadow.glsl`,
  `PointShadow.glsl`, `CloudLight.glsl`, `atmosphere.frag.glsl` and
  `atmosphere_composite.frag.glsl` ask for level zero.
- The island mist is a second, bounded medium that hangs below the board, so
  the sun has air to draw shafts in beside the island and under it.
  `RenderFrameData::Lighting::IslandMist` carries it and is off by default:
  a frame that builds its own lighting, such as a test or the thumbnail
  studio, has none, and `AnimationPreviewScene` turns it off.
  `PresentationSettings::renderLighting` fills it on every call from the
  tunables in `IslandMistConfig.hpp`, behind the Lighting panel's
  **Island Mist** switch. The recorder hangs its box under
  `framedBoardArea(frame)`, the rectangle the camera frames, so in the
  overworld the mist stays with the screen in view instead of filling the
  air under the whole map. `framedBoardArea` and the camera work the framed
  rectangle out in one place, `framedExtent`. The mist is recorded in the
  `AtmosphereVolumes` GPU phase before the fog of war. The box ends at the
  top height, and the composite leaves alone any surface the camera ray
  reaches before the box, so the mist never changes a pixel of the board
  above it. The `island_mist` regression
  (`sokoban_preview_rendering_tests --island-mist`, captures in
  `out/island-mist-evidence`) checks that, the island's shadow in the mist,
  and the smoothness described below. It sets its own mist values, so
  retuning the header does not move it.
- The volumetric pass carries a sun shadow on past the far end of the sun's
  depth range. `sunVisibility` in `atmosphere.frag.glsl` compares against the
  far plane there instead of calling the sample lit, which relies on the
  shadow map being cleared to one. `DirectionalShadow.glsl` still treats such
  a point as lit, because no surface lies there. On background pixels a
  bounded medium is marched through its whole box: only a surface ends the
  ray, since the camera's far plane sits about a tile behind the scene.
- A medium thins above its base height by `heightFalloff` and below it by the
  depth falloff in `volumeProfile.x`, the `textureOptions` lane at
  push-constant offset 240. `volumeProfile.y` measures a medium's thickness
  straight down instead of along the ray, so that it does not thicken toward
  the top of the screen or under a flatter camera. The island mist sets
  both; the atmosphere and the fog of war leave them zero.
  `atmosphereDensityAtHeight` is the CPU reference for the falloffs. A
  bounded medium's shape, noise and ambient share reach the shader through
  the recorder's `AtmosphereMedium`; the fog of war and the island mist
  each fill one.
- `atmosphere_composite.frag.glsl` reconstructs the quarter-resolution medium
  from a 3x3 texel neighbourhood with per-axis weights `(1 - f) / 2`, `1 / 2`
  and `f / 2`. Every parity of texel gets the same weight, which cancels the
  integration pass's dither; the bilinear weights used before left it
  visible as a weave in any medium dense enough to see. The dither,
  `marchDither` in `atmosphere.frag.glsl`, is two texels square: it deals
  the middles of a step's four quarters to the four parities, so the
  weights take all of it out. It was 4x4 once, and the differences within
  each parity stayed on the screen as a weave sixteen pixels across,
  plainest in the island's shadow through the mist. Do not lengthen it
  again without widening the weights to match. `atmosphereMarchDither` and
  `atmosphereReconstructionWeights` are the CPU references, and
  `atmosphereIntegrationRect` keeps two integration texels around a volume's
  scissor for that reach. Change the dither, the weights and the margin
  together. The island mist needs its 24 samples: at 12 the shafts' edges
  stair-step.
- A medium asks for the sun's shadow four times a step (`sunShadowTaps` in
  `sunVisibility`), the taps spread along the step: the map answers yes or
  no and a step of the mist is half a tile or more, so asked once a step a
  shadow's edge is as coarse as the steps. In the island mist the taps
  also stand off the ray, across the sun's rays, by
  `islandMistShadowSoftening` for each tile they lie under the mist's top:
  the island's shadow is crisp against its underside and soft far below.
  The value reaches the shader in `targetExtent.w`; a medium with no
  volume has none, and one above its base height none either.
- The cloud light breaks the sun up with the clouds the sky draws. The sun
  gets through where the picture shows a way through all three banks and is
  dimmed where a cloud stands behind, on surfaces and in the air, so the
  pools on the board and the shafts in the mist have the clouds' outlines,
  start in the gaps between them and drift as they do.
  `RenderFrameData::Lighting::CloudLight` carries it and is off by default,
  like the island mist: a frame that builds its own lighting has none, and
  `AnimationPreviewScene` turns it off.
  `PresentationSettings::renderLighting` fills its four values from the
  tunables in `CloudLightConfig.hpp`, behind the Lighting panel's **Cloud
  Light** switch. It has no shape, size or drift of its own to set: those
  are the clouds', in `SkyCloudLayer.glsl`.
- The clouds reach the light through the cloud light map, a 512 by 512
  `R8G8_UNORM` target that `VulkanPostTargets` owns. A texel stands for
  a place on height zero. Its red holds how much of the sky beyond the
  clouds the camera sees through that place: `cloud_light_map.frag.glsl`
  asks `skyCloudOpening`, which multiplies up what each bank leaves along
  that line of sight, with the function, the clock and the camera the sky
  is drawn with. So at height zero the light is the sky's own answer for
  the pixel behind. It leaves out the banks' finest erosion, which is
  smaller than a texel. Its green holds how close that line of sight
  passes to a cloud, from the height of the clump the cloud is cut from:
  one at the outline, zero where the clump ends, some way out into the
  open sky. The map is a thing of the view: when the camera moves, the
  clouds behind a place change and its light with them. That is what the
  owner asked for, the light and the picture of the clouds in step, and it
  cannot be had from clouds 26 units and more below the board without it.
- `recordFrameSetup` records the map on every frame, straight after the
  swapchain setup. The scene pipelines name it at set 0, binding 18,
  whether or not a draw reads it, so it must be shader-readable before any
  of them runs: with the cloud light off, in a flat view, or in a frame that
  draws no sky (`cloudLightDrawsClouds`), the pass still clears it to an
  open sun and publishes it. A frame without a sky has no clouds to cut its
  light with, whatever its lighting says. The map is drawn for the main
  view. A preview that brings its own frame gets no rectangle in its
  `SceneCamera` and so no cloud light; both views' descriptor sets name the
  one image.
- `cloudLightLanes` in `SceneDrawLanes.hpp` packs three lanes of
  `SceneFrameUniform`, and `shaders/include/CloudLight.glsl` reads them:
  the sun's slope with the view's effect clock, the rectangle the map
  covers, and the surfaces' strength with the air's share of open sky. All
  three are zero when the light is off, and the shaders test the strength.
  The wind's two lanes and the
  ground seams' two follow them and the block is 10448 bytes now. A lane
  added to it goes in three places: the struct, `SceneFrame.glsl`, and the
  member lists in `GpuAbiTests.cpp`, where `gpu_abi` compares the two.
- Every shader reads the map where the sun ray through its own position
  crosses height zero (`cloudLightCoordinate`, with a CPU reference of the
  same name), so a shaft in the air and the pool under it are one piece,
  and a surface above height zero wears its cloud's shadow a little
  down-sun of the cloud. The sun counts as no lower than
  `lowestCloudLightSunHeight` there. `cloudLightMapArea` chooses the
  rectangle: `framedBoardArea` from the floor to `cloudLightMapHeadroom`
  above the board and, with island mist, the air the mist reaches
  around and under it, each moved along the sun's slope by its height, plus
  the sixteenth at each edge that `cloudLightGap` fades to an open sun so
  that nothing beyond the map is streaked with its edge. Something that
  takes the sun from outside that box, taller or farther, needs the box
  grown. `scene_draw_lanes` checks that the box's corners land in the
  unfaded part. The clouds drift by the view's effect clock, which
  `VulkanSceneDescriptors::updateFrame` takes as its second to last
  argument. An evidence run freezes that clock, so its captures show the
  clouds where they start unless `--evidence-animate` is given.
- The cloud light dims the sun's direct term and nothing else.
  `triangle.frag.glsl` and `GroundSplatFragment.glsl` multiply their shadow
  factor by `cloudLightOnSurface`; ambient light, point lights and water,
  which has no sun term, are untouched. A surface is never brighter than
  under an open sun. A new lit shader that takes the sun should do the
  same. A medium calls `cloudLightInMedium` with its own strength and gain,
  which `cloudLightMedium` chooses and the recorder passes in
  `volumeProfile.z` and `.w`. The atmosphere and the island mist get the
  medium strength and the gain. They also keep a gap's full light only
  beside a cloud, by the map's green, and `mediumOpenSky` of it far out in
  open sky: three quarters and more of the sky is open, and an even glow
  in all of it hid the clouds behind it and showed no shaft, where the
  held-back one shows a shaft along each cloud's edge. Surfaces take a gap
  whole, and so does the CPU twin, which has no need of the green. The fog
  of war, whose
  `AtmosphereMedium` sets `readsAsSurface`, is lit as the ground under
  it is: the surface strength and no gain. It says so by passing
  `cloudLightGainOfASurface`, zero, where a real gain is never below one.
- `cloudLightGap(lanes, eye, coordinate)` in `SceneDrawLanes.hpp` is the CPU
  twin of the shader's lookup: it asks `SkyCloudLayer.hpp` what the map
  holds for a place, from the camera the frame is drawn from, with the
  same faded border. `isoCameraPosition` gives that camera before a scene
  is prepared; it does not depend on the size of the window. The
  `cloud_light` regression (`sokoban_preview_rendering_tests --cloud-light`,
  captures in `out/cloud-light-evidence`) checks that a cloud never
  brightens the island or, without gain, the mist; that part of each is
  dimmed and part keeps its full sun; that the light moves with time; that
  the gain lifts the gaps; that holding the open sky back dims the mist far
  from the clouds, keeps it beside them and leaves the island alone; that a
  frame without a sky is not dimmed; and,
  on a sheet lying on height zero, that the sun is whole where the sky
  behind a pixel is open and dimmed where a cloud is drawn there. The sheet
  has no height because the camera's fit follows the tiles: a slab would
  frame the board differently from the empty sky it is compared with. It
  sets its own strengths, so retuning the header does not move it.
- The fog of war takes no cast shadows. It reads as a cover, and a shadow
  inside it showed as a dark hole beside every cliff and tall object, so
  `AtmosphereMedium::constants` turns the shadow map off for a medium whose style
  sets `readsAsSurface`. The island mist and the atmosphere keep theirs.
- Ice and crystal are blurred solids: the translucent pass draws them and
  writes no depth. `drawBlurredSolidDepth` writes their depth, and no
  colour, at the end of the opaque pass, so the published scene depth holds
  them, and the fog of war, SSAO and water end at their surface instead of
  at the ground behind it. It draws them with the outline shaders at no
  width, which place a mesh where it stands and `outlineDepthMaskBias`
  behind its surface, so the solid's own colour still passes the depth test
  in the translucent pass. A new blurred solid needs only `blurBehind`.
- An outline hull is pushed outward on the screen. Under a camera that looks
  down, that carries the vertices around an object's foot below the floor,
  where the ground hid them. `outlineRestingOnFloor` in `Outline.glsl`
  slides such a vertex back along its line of sight until it rests on the
  plane of the object's own base, the height of its model transform, so the
  outline neither thins nor comes away along the bottom. A vertex that was
  below that plane before the push is left where it is. Hulls write no
  depth, so the fog of war still covers the part of an outline that lies
  outside its object.
- A blended scene shader must not write an alpha above one. The scene target
  is floating point and does not clamp, so the blend would subtract the
  background. `mirror_energy.frag.glsl` boosts alpha for its rim and pulse
  and clamps the product.
- The SSAO CPU time in the recorder telemetry covers the SSAO phase alone
  since 2026-11-25. Before that it also covered atmosphere recording and the
  mirror continuation, so earlier numbers are not comparable.
- A shader must not copy a whole `DrawInstance` into a local. It costs 256
  bytes per invocation, and glslang 14 gives the local an array type that the
  spirv-val of validation layers 1.4.363 rejects.
- `GameplayPresentation` keeps its world animation clock and its transition
  clock as `double` and hands them out as `float` wrapped at
  `clockWrapSeconds` (65,536 s). Everything driven by them may jump once at
  the wrap. A consumer must not store a reading and compare it with a later
  one without allowing for that; `AnimationController` ends a crossfade in
  progress when the transition clock wraps. The conveyor scroll offset is
  taken from the unwrapped clock and does not jump.
- Both bloom passes space their taps in texels of the half-resolution bloom
  target. The extract pass keeps nine discrete taps so that each lands on a
  target texel centre and no source column is skipped.
- The bloom has two scales. The extract and blur passes leave a tight core in
  the bloom target. `bloom_wide_horizontal.frag.glsl` then spreads that core
  across into the extract target, which is free again, and
  `bloom_wide_vertical.frag.glsl` spreads it down and lays it over the core
  with the atmosphere's blend, source + target * source alpha. Each of the
  two reads only the target the other writes, so they need separate shader
  files. `bloomMix` in `SceneDrawLanes.hpp` turns the two intensities in
  `BloomConfig.hpp` into the tonemap's multiplier and the shares that pass
  writes, and a skirt of no strength is not drawn. Only a frame whose
  `OutputTransform::bloomWideEnabled` is set gets the skirt, which
  `PresentationSettings::renderOutputTransform` does: a frame that builds
  its own output transform keeps the core alone, so the GPU regressions that
  measure where an effect lands are not washed by it. The skirt's taps may stand
  `bloomWideSpread` texels apart only because the core is already a Gaussian
  1.7 texels wide; past about twice that, a bright point breaks into dots. Its
  width is in texels, so it is narrower on a larger display.
- The wind sways whatever a model marks for it, today the grass of the tile
  decorations and, a little, the crowns of their moss. `RenderFrameData::Lighting::Wind` carries
  it and is off by default, like the cloud light. It blows the way the
  nearest cloud bank drifts, `skyClouds::windHeading`:
  `PresentationSettings::renderLighting` fills the rest from the tunables in
  `WindConfig.hpp`, behind the Lighting panel's **Wind** switch. `windLanes`
  in `SceneDrawLanes.hpp` packs it into two lanes of
  `SceneFrameUniform` and `shaders/include/WindSway.glsl` reads them. A gust
  is a wave that travels downwind by the view's effect clock; a vertex leans
  by the square of its weight, mostly downwind and a little across, and
  drops as it leans so a blade bends rather than stretches.
- A model marks its vertices with `_WIND`, one unnormalized float a vertex:
  zero at a root that stays put, one at a tip that moves the most.
  `GltfMesh.cpp` stores it negated in the vertex channel `_GROUND_DEBRIS`
  uses, attribute 11, so the sign says which a vertex is and a vertex cannot
  be both; `groundDebrisOffset` ignores a seed that is not positive, which
  is what lets the shaders that read the channel share it. Only the static
  loader reads it. Only `model.vert.glsl` applies it: the shadow and outline
  passes draw the rest pose, so a blade's shadow stays where it was planted,
  and a swaying vertex looks the sun's shadow up from where it rests, so it
  cannot lean into its own.
  Moving the shadow would take the world transform and the frame block into
  `model_shadow.vert.glsl`, which has neither. Culling does not know about
  the sway either, so a tip can lean out of its tile's bounds by the
  amplitude. An evidence run freezes the clock and shows one moment of the
  gust unless `--evidence-animate` is given.
- Underwater decorations (`TileDecorations::isUnderwater`) are tile
  decorations that dress a whole tile, so they have no edge layout: only a
  variation and a quarter turn. A brush of one painted on water goes down
  through it to the bed (`PuzzleEditor::resolveEditTarget`); on dry ground it
  behaves like any other. A piece must stay in its tile and under .8 high, or
  it breaks the surface of water one layer deep. All 72 share
  `assets/custom/pbr/underwater_decorations/`; the lava alone uses the
  emissive map. Change a shape in `tools/make_underwater_decorations.py` and
  rerun it for that style; `tile_decoration_assets` holds the results to
  their size, sway and triangle limits. A new style also needs its label, its
  color, search words and thumbnail in `ui/MakerDecorationPalette.hpp`, which
  has an entry for every style on land and under water, and its models in the
  manifest and in `tools/pbr_art_pass.json`.
- Scenery models (`Scenery<Biome><Name>`, 168 of them, 2026-12-22) are
  free-standing mesh decorations for the regular tiles around a board: trees,
  cottages, ruins, boats, balloons. They have no ground of their own and are
  not tile decorations, so they are in Decorations, Mesh Decorations, Browse
  Meshes; typing `scenery` or a biome (meadow, autumn, highland, snow,
  frozen, desert, canyon, volcanic, beach, bog, jungle, marble, anywhere)
  finds them. One unit is one tile and the origin is on the ground, at
  height 1.0 for a tile of the first layer. Fronts face the camera at turn 0.
  Five hang from their origin and belong just past the near edge of a tile:
  the icicle curtain, hanging vines, dangling roots, hanging anchor and
  chain. The shard ring and the lanterns hover. All share the one atlas in
  `assets/custom/pbr/scenery/`; only the 30 models with something lit bind
  its emissive map, and 45 sway through `_WIND`.
  - `tools/scenery/` holds a file of shapes per biome over `kit.py` (limbs,
    leaves, rock, cloth) and `parts.py` (roofs, doors, conifers, faces).
    Blender runs `tools/make_scenery_models.py -- <biome or model>` to export
    and with `--preview DIR` to only render. `tools/paint_scenery_atlas.py`
    paints the atlas, on the painter in `tools/paint_underwater_atlas.py`.
    `tools/register_scenery_models.py` lists whatever has been exported in
    the manifest and in `tools/pbr_art_pass.json`.
  - `tile_decoration_assets` holds them to one material, the shared atlas,
    32,000 triangles and their totals, so a new model changes its counts.
  - No campaign level uses them yet; placing them is the owner's to do.
- The 64 grass, pebble, moss and fallen leaf models are generated.
  `tools/make_tile_decorations.py` holds the authoring functions,
  `tools/update_tile_decorations.py` runs them in
  `assets/custom/source/tile_decorations.blend` and exports, and
  `tools/validate_tile_decorations.py` audits the result, wind weights
  included. `tile_decoration_assets` reads all 64 through the game's own
  loader and checks their footprints, heights and weights. Those models and
  the eight modular fence parts get their final painted maps and UVs in
  `tools/biome_details.py` via `tools/make_pbr_art_pass.py --biomes-only`.
  Their normals and `_WIND` weights are written by those scripts,
  so change a shape there and refresh rather than edit a mesh and export
  it. `assets/custom/source/tile_decorations/README.md` is the kit's
  contract.
- Ambient life is decoration that is no part of the game's state, today the
  motes in the air. `GameplayInput::ambientLife` and
  `EditorInput::ambientLife` in `RenderFrameBuilder` ask for it, and
  `appendAmbientLife` adds it to a finished frame. The frames someone
  watches set it: play, a Maker playtest, and both editors, so a puzzle
  opened from the Puzzle Editor's list has the air it has in play. A board
  preview stays still, and a test that counts an effect's particles counts
  only those. The Lighting panel's **Ambient Motes** switch gates it.
  `appendAmbientMotes` in `AmbientMotes.cpp` keeps no state: a mote is a
  function of the time and of its cell in a lattice that drifts with the
  wind, so the field can move or resize without a mote jumping, and each one
  fades at the faces of its box. It asks `cloudLightGap`, the CPU twin of the
  shader's function in `SceneDrawLanes.hpp`, how much sun reaches it, with
  the lanes and the camera the renderer will draw the frame with. Motes
  are ordinary particles: depth-tested, never on top, and covered by the fog
  of war like anything else drawn without depth. Their texture reaches the
  renderer through the frame's own requirements, and a mote sets
  `Particle::waitsForTexture`, which leaves a particle out while its texture
  streams in rather than drawing it with the fallback, as a white square. So
  on a board that loads that texture for nothing else the motes appear a few
  frames after the board does.
- The things that glow light what stands near them. `appendEffectLights`
  in `EffectLights.cpp` gives a frame a point light for each stretch of a
  turret's flame, each run of a beam, each portal and each closed energy
  gate, after the lights
  the board's decorations brought, which keep their places. It asks nothing
  of the code that draws them: it finds a flame in `frame.flameVolumes`, a
  beam by the ribbon among `frame.particles` that carries a `beamStream`,
  whose `lightLength` is how much of it is light on the board, a
  portal by the one `PortalEnergy` face of its doorway, whose normal points
  out of the portal's cell, and a gate by the first tile of its run of
  `GateEnergy` or `EnemyGateEnergy` tiles, the shell, whose alpha over
  `gateEnergyShellAlpha` or `enemyGateEnergyShellAlpha` is how far the gate
  has closed. The shell and twelve rails share the energy shader. Face size
  distinguishes the rails, and only the enemy gate's lid carries a skull.
  Change how one of
  those is drawn and `effect_lights`, which fills its frames with
  `appendGateEffect` and `appendPortalVisual`, says whether the light still
  finds it. A new glowing thing lights when it is added there. It has to
  run after everything that glows is in the frame, and the flames come
  last: `Application::addBoardEffects`, for the game and for the Maker's
  playtest, calls it after `turretFlames.appendRenderData` and the beams' own, and
  `RenderFrameBuilder::buildEditor` after the frame is built. The Lighting
  panel's **Effect Lights** switch gates it, and `EffectLightConfig.hpp`
  has each kind's brightness and reach and `effectLightsLimit`.
- A beam is drawn from the board, and nothing of it is kept between
  frames. `BeamEffectSystem` (`BeamEffects.cpp`) traces the state each
  frame, with every unit in the cell nearest to where it is drawn, so a
  beam is cut when the rock arrives and not when its push begins; `update`
  must be given the presentation for that. A run is one particle with a
  `beamStream` and no texture: `IsoScenePreparer` makes it a quad that
  turns about the run's own axis to face the camera, and
  `DrawMaterialMode::BeamStream` draws it with `beamStreamColor` in
  `BeamStream.glsl` (`DRAW_MODE_BEAM_STREAM` in `DrawMode.glsl` mirrors the
  mode, and `SceneRecordingSession::writeParticle` packs its lanes). The scene target is
  float and blended by alpha, so that shader keeps its alpha at or below
  one. The sparks, motes and clouds are ordinary textured particles placed
  by the system's clock alone, like the turret's flame, so a paused or
  replayed frame is the same frame; `RenderAssetRequirements` asks for
  their textures on a board with an emitter. The look is tuned in the
  **Beams** tuning section (`BeamConfig.hpp`).
- A beam must say which way it is going, in a still frame as well as a
  moving one; the owner asked for that after the first version, a bar of
  glow that could have been going either way. Four things say it, and a
  change to the look has to keep them. In `BeamStream.glsl`, streaks run
  down the ribbon away from the emitter, each with a bright bead at its
  head and a thin tail behind (`beamStreaks`), the middle lanes outrunning
  the outer ones; and out of an emitter the ribbon opens as from a nozzle,
  narrow and white at the lens. Their pace and strength are the tunables
  `beamFlowSpeed` and `beamStreakStrength`, carried in
  `BeamStream::flowSpeed` and `streakStrength` to `passData[2].yz`. The
  streaks need a body in the beam's own colour to show against, which is
  why its pale heart is narrow. In `BeamEffects.cpp`, the motes and the
  chips of the spray at the lens each draw a trail behind them
  (`appendTrail`); a trail points the way its sprite moves and is left out
  until it is longer than it is wide. The emitter's blank wooden top
  narrows toward its lens. Keep the bevel and taper visible from above
  and leave the top free of arrows. A glass window on each of the three
  other upright faces shows the color when the lens is hidden.
- The emitters, elevator platform, pistons, rotators, lock plate, turret,
  conveyor, handcar, rails and movable ice (`Glass`) have their own generators
  and maps. See [the art guide](docs/pbr-art-pass.md#painted-machinery-and-movable-ice)
  for regeneration and selective thumbnail baking. The turret's gas tank
  sits behind the stock. Keep its flame socket centered in the single nozzle.
  Only the conveyor's second material scrolls, one repeat per step.
  The handcar uses `PlateEnergy` so only the
  center lamp takes the link color. The ice texture controls how much of the
  Gaussian-blurred scene shows through. Check it with `ctest --preset dev -R ice_translucency`.
- The two mirrors are the models `Mirror` and `MagicMirror`, written by
  `tools/make_mirror_models.py`, and the owner asked for them to differ in
  two ways that a change must keep: the magic mirror's frame is the more
  ornate, and its glass the brighter. The plain one is a walnut frame with
  a round-arched head around flat pale glass that is lit only faintly from
  within; the magic one is a silver frame with a pointed head, horns, a
  crest and stones, on pale crystal, around glass whose embedded texture
  is both its color and its emission, so it reaches the bloom. Both are
  authored facing north (-y) at source scale, and every mirror is drawn
  with `mirrorModelRotationOffsetRadians` on top of its quarter turns,
  which is what sets the glass toward a corner. The pane leans back so the
  camera, looking steeply down, sees glass and not only the frame's top
  edge; it is placed so that the glass still crosses the middle of the
  cell at `beamElevation`, where a beam turns. A leg behind the pane and a
  board across its back mark the side that stops a beam. The plinth lies
  along the pane, not square to the cell, because the leaning pane's foot
  is off the cell's diagonal and overhangs a square one. The silver is
  barely metallic: the renderer has no surroundings for a metal to
  reflect, and a true one drew as dark blue. The mirrors' entries in the
  tile table are white because, like the emitters, they are drawn in their
  own materials; the old picture-frame mirror was tinted by its entry.
- A beam changes nothing about how terrain is drawn. The first version
  drew terrain a green beam lit as tinted glass, to show a hero inside it,
  and the owner had it taken out: cliffs must look as they always do. What
  shows that a beam is inside terrain is the beam: a stretch of a run
  inside terrain is drawn a second time over the scene, faintly
  (`beamInTerrainOpacity`), and so is the cloud of a unit touched there,
  which is all that marks a hero walking through a wall. Showing the hero
  itself would need a pass that draws a unit over what hides it. There is
  one now: `RenderFrameData::occludedPieces` outlines a piece that is at
  least three quarters hidden, in the game and the editors, and the debug
  view fills every hidden part with amber. See "Hidden pieces" in
  [docs/stylized-rendering.md](docs/stylized-rendering.md).
- An effect light casts no shadow, and that is on purpose: a point light
  that does takes the whole frame's ground off its chunks
  (`prepareGroundChunkDraws`) and renders a cube of shadow maps. So the
  light of a flame passes through a wall beside it. A frame has
  `pointLightCapacity`, eight, and the glowing things take what the
  decorations left of them, or fewer if `effectLightsLimit` is lowered:
  every lit fragment and every step through a medium tests each light, so
  that is the number to lower should they cost too much. With more glowing
  things than room, flames keep their lights first, then portals, then
  beams, then gates, the brightest of a kind first and then by place, so that a view at
  rest always chooses the same ones. Brightest means while burning
  steadily: a flame's flicker is kept out of the choice, or two fires would
  trade a light many times a second. Gate cells that touch and share a
  colour share one light. A jet of fire longer than three and a half tiles
  has two, as has a run of a beam that long, the second of which comes
  after every other thing's first, and
  over half a tile either side of that length the one becomes two by
  degrees, so a jet that grows or is cut short has no length at which its
  light jumps. A light fades as its place leaves `framedBoardArea` and is
  dark its own range outside it, so one that leaves the view does not go
  out at once. Nothing is kept between frames, though, so when there are
  more glowing things in and around the view than lights for them, the one
  that takes a freed slot arrives at its full strength. The shipped puzzle
  that could ask for the most is `puzzle32`: a turret's jet burns
  while something stands in its line, and its four turrets would take all
  eight were each firing a long one. The evidence point lights
  (`Application::appendEvidenceFixtures`) run after it and replace every light in
  the frame.
- The island casts a shadow on the sea of cloud: a soft dark patch on the
  sky's nearest bank, down-sun of the board. The sky is a picture drawn
  behind the board by `sky_clouds.frag.glsl` and knows nothing of the
  board, so the frame tells it. `islandShadowLanes` in `IslandShadow.cpp`
  fills a grid of 48 by 32 nodes with how much of the sun the island keeps
  from each and softens it; the lanes carry it in `SceneFrameUniform`
  (`islandShadowArea`, `islandShadowPlane` and `islandShadowGrid`, a byte
  to the node); `IslandShadow.glsl` reads it with a quadratic B-spline,
  and `islandShadowCover` and `islandShadowAlongRay` are its CPU twins.
  The grid lies over places on height zero, as the cloud light's map
  does: a point's place is where its sun ray comes down
  (`cloudLightProjection`), so a node is a sun ray, and a cliff's top
  casts further than its foot. The island is the tiles that stand still:
  no `renderableId`, no `animationInstanceId`, no `modelTransform`, and
  nothing the sun's shadow map leaves out either. Heroes and rocks are
  left out so that the grid is not filled again while they move:
  `IslandShadowCache`, one to a view in `VulkanSceneRecorder`, fills it
  only when the island, the sun, a setting or the grid's own place has
  changed. The grid covers what the view sees of the shadow's plane
  (`visiblePlaneArea`) and the soft edge round that. Its nodes are a tile
  across and stand on a lattice of their own size, so a pan changes none
  of them, and they double in size when a view sees more of the plane
  than 48 by 32 of them cover. The Lighting panel's **Island Shadow**
  switch gates it, and `IslandShadowConfig.hpp` has its strength, the
  share the banks and the air under the nearest take, its drop and its
  softness.
- The island's shadow is not drawn where the sun puts it, and that is on
  purpose. The nearest bank is 26 tiles under the board
  (`skyCloudBankHeight`) and the sun stands 52 degrees off the vertical,
  so the true shadow lies more than thirty tiles down-sun of the island.
  The game's cameras look down at the board from thirty degrees off the
  vertical and never have that in the picture: what they show of the bank
  beside the board is the cloud some fifteen tiles behind it. So the
  shadow is drawn as on a plane `islandShadowDrop` tiles under the board:
  the sky asks for the place of the point where its ray meets that plane,
  not the bank. That keeps the patch beside the island, and leaning the
  way the sun does from every side. What it costs is the parallax: under
  a moving camera the patch moves as something that near would, and the
  clouds it darkens as something 26 tiles down. Set the drop to 26 and
  the shadow is the true one. On a board that fills the view only the
  patch's edge shows, along the board's down-sun sides; a view with sky
  all round an island, as the `island_shadow_render` fixture has, shows
  the whole of it.
- Islands float below the board as scenery (`BackgroundIslands.hpp`,
  [docs/stylized-rendering.md](docs/stylized-rendering.md)).
  They stand in two layers, 30 to 46 and 62 to 86 tiles under the board.
  A puzzle's are baked into its file and `expandBackgroundIslands` draws
  what the file holds (next bullet). The overworld's are
  `placeBackgroundIslands`: a lattice fixed in the world in which a seed
  decides which cells hold an island and where in its cell it stands, of
  which it keeps the ten of each layer nearest the middle of what the view
  sees of that layer. An island keeps far enough from the sides of its cell
  that two of a layer cannot touch; nothing stops one passing in front of
  another as the overworld's camera moves. `RenderFrameData::backgroundIslandSource`
  says which of the two a frame uses. Either way an island's model, turn
  and size are the placement's, and its rise and fall, its rocks' drift and
  which of its tree places (`BackgroundIslandCatalog.hpp`, written by
  `tools/make_background_islands.py`) carry which tree follow from its key.
  The roots that hang down an island are its trees' own, modelled on each
  tree's +X side to turn down `rootReach` from the foot of its trunk, and
  the island's body has none. So `addTrees` does not stand a tree on the
  middle of its column: it picks one of the column's four sides, one the
  ground falls away along by `openDrop` or more if the anchor has any, and
  stands the tree `rootReach` times its scale back from that edge, facing
  it. A tree placed any other way has roots in the air or in the stone, and
  `stand_tree()` in the script must keep to the same rule for the far
  copies. The sky gets the first seven islands as spheres for the mist.
  A nearer island is its body, its loose rocks and a draw for each tree; a
  far one is a single merged model. `SceneRecordingSession::drawBackgroundIslands`
  draws them straight after the sky in the first opaque scene pass, through
  the frame's camera with a depth range fitted to them, and then clears
  depth: the board, ambient occlusion, outlines, fog and every pass that
  reads depth find the buffer as the pass began it. Nothing is drawn until
  all sixteen models are loaded, and `renderAssetRequirementsForFrame` asks
  for them when the islands are on, the sky is drawn and the frame has
  islands to draw: a baked level with none asks for no model and records no
  island pass. The world grid's seed is `RenderFrameData::backgroundIslandSeed`,
  or a mix of the board's width, height and depth when that is zero, which
  is all the overworld gives it today. The Lighting panel's **Background
  Islands** switch gates it, and `BackgroundIslandsConfig.hpp` has the
  world grid's densities, the trees' share, the rocks' drift, the haze and
  the mist.
- A puzzle's islands are derived data kept in its file: `@islands
  {"seed":N,"placed":[{"at":[x,y,z],"turn":degrees,"scale":s,"kind":k,"key":n,"far":true}]}`,
  at most twelve, written only for a Floating level that has been baked
  (`"placed":[]` is a baked level with room for none; no record is an
  unbaked one, which draws none). `bakeBackgroundIslands`
  (`BackgroundIslandBake.hpp`) builds the frame the level opens on with
  default presentation settings, lays its camera over a 16:9 picture, marks
  on a 192 by 108 `TerrainCoverMap` what the frame's tile boxes, water and
  opaque authored faces cover, and keeps of a seeded, jittered lattice of
  places in each layer those from which at least 40% of an island's
  sampled outline shows, ranked by that share, a random preference and
  nearness to the picture's edge. The best is kept, and then only places
  whose island overlaps none already kept: an island's
  `BackgroundIslandPictureBox` is the upright box round its rim with its
  rocks and trees, its peak and its keel as the picture shows them, and two
  boxes must have `gap` (3% of the picture's height) clear between them,
  whichever layers they are in. Places
  are stepped to sixteenths of a tile, sizes to sixty-fourths and turns to
  whole degrees so the text round-trips exactly. The seed is chosen once
  per document, survives undo, and is what makes a second bake of an
  unchanged board a no-op. `BakedBackgroundIslands::operator==` is always
  true: the islands never make two definitions differ, so baking marks
  nothing dirty and adds no undo step. `PuzzleEditor::bakedDocumentDefinition`
  is the one place a document is baked, through a baker its owner installs
  because the editor has no manifest: `MakerController::islandBaking` for
  Maker **Save** and **Test Play**, `Application` for the developer Puzzle
  Editor's save. The Maker also bakes the open puzzle for its own viewport
  whenever `editRevision` moves and no stroke is in progress
  (`MakerController::previewedIslands`). Shipped puzzles are baked by
  `sokoban --bake-background-islands` (developer builds, headless, source
  tree), which rewrites `campaign/puzzles/*.scr` only where the text
  changes; rebuild afterwards so the staged copy and `content.index`
  follow. Overworld screens are never baked. The bake judges the opening
  frame only, in a 16:9 picture: a camera the player turns, a board that
  changes shape in play and a window of another shape are not considered.
- A level is Floating or Grounded (`LevelType` in `LevelBackground.hpp`;
  `@level {"type":"grounded"}`, with no record meaning Floating so every
  older file is one). It is authored content: part of `Definition`'s
  equality, one undo step (`PuzzleEditor::setLevelType`), and the Maker's
  **Level > Level type** choice (`MakerCommand::SetLevelType`), which sits
  above the lighting controls. It is not part of `solution::puzzleDigest`,
  so changing it leaves recorded solutions valid. `applyLevelBackground` in
  `RenderFrameBuilder.cpp` is where it reaches a frame, for gameplay and
  for both editors: Grounded turns off `skyCloudsEnabled`, the background
  islands, the island mist, the cloud light and the island shadow, sets
  `backgroundColor` to `config::groundedBackgroundColor` (linear magenta,
  under the bloom threshold) and sets `flatBackground`, which the recorder
  passes to `atmosphere_composite.frag.glsl` as 2 in `targetExtent.z`
  beside the multisample bit so fog and atmosphere leave uncovered pixels
  untouched. The overworld takes the type from the active screen
  (`OverworldView::levelType`), like its lighting. A Grounded level keeps
  no `@islands` record and a Grounded save drops the one it had, seed and
  all: switched back after a reload, it is arranged afresh.
- A level's weather is its `BoardWeather` (`BoardWeather.hpp`, `@weather`):
  authored content like its lighting, one undo step
  (`PuzzleEditor::setWeather`, `MakerCommand::SetWeather`), no part of the
  overworld's saved positions. Frames carry it in `Lighting::Weather` with a
  `strength`, by which the overworld fades one screen's into the next's. See
  **Weather** in `docs/stylized-rendering.md`.
  - `WeatherLook.cpp` is all of its CPU side and takes nothing from the heap:
    the survey of the ground, the clock, the uniform (`WeatherUniform`, last
    in `SceneFrameUniform`, mirrored in `SceneFrame.glsl`) and the draws.
    Particles have no state: each is a function of its number and the time,
    in `WeatherParticle.glsl`. The wind's path is added up in `WeatherClock`,
    so changing the wind moves nothing that is already in the air.
  - The phase comes after mirrors and before the post chain
    (`SceneRecordingWeather.cpp`): the board's height from above, where each
    kind of ground is, the air at reduced size and its blur, the particles,
    then one composite. Without weather none of it is recorded.
  - The composite mixes in display color, as the mockups did, and goes back
    to scene light with the inverse of the tone curve (`sceneFromDisplay` in
    `Weather.glsl`). That inverse grows without end near white, so it is
    capped; without the cap, pale sand and fog bloom. It keeps the scene's
    alpha, which holds the ambient mask.
  - A board with weather draws its shadow casters once more, for the height
    map: `DrawInstanceBudget.cpp` counts them.
  - `weather_look`, `weather_render` and the `weather` case of
    `scene_preparation_allocations` cover it.
    `sokoban_preview_rendering_tests --weather <directory>` keeps a picture of
    each kind and of the Maker's panel.
- What a Floating level's islands look like is its `IslandBiome`
  (`LevelBackground.hpp`; `@level {"islands":"snow","type":"floating"}`, with
  no name meaning woodland so every older file has those). It is authored
  content like the level type: part of `Definition`'s equality, one undo step
  (`PuzzleEditor::setIslandBiome`, `MakerCommand::SetIslandBiome`), and not
  part of `solution::puzzleDigest` or of the overworld's saved positions. A
  Grounded level keeps the name for when it floats again. A new biome goes at
  the end of the enum, with its name, its model prefix (`modelPrefixes` in
  `BackgroundIslands.cpp`), its Maker label, its liquid and its models.
  - A biome's sixteen models have the kit's names behind a prefix
    (`SnowBackgroundIsland01`), and `applyLevelBackground` puts the active
    biome's in the frame. They stand on the woodland kit's columns, so
    `BackgroundIslandCatalog.hpp` serves every biome and no biome needs a
    bake; the biomes' script stops if a column differs. Assets are planned
    for the puzzle's own biome, or for those of the overworld's screens
    (`RenderAssetRequirements.cpp`).
  - In a biome the kit's two golden trees are its two small plants, and
    `addTrees` gives them 12% of the trees each (`smallPlantShare`). No
    column of the kit is golden, so woodland grows neither.
  - `backgroundIslandLiquid` says what a biome's pond holds. With `None`
    (snow, frozen, desert, canyon) the pond is still drawn, and nothing
    falls. The others reach the waterfall's shaders as a number in its
    draw's `part.w`; the `background_islands` test holds the enum to the
    constants in `BackgroundIslandWaterfall.glsl`.
- The island models are painted, and `MeshVertex` has no colour: the paint
  travels in the texture charts, `TEXCOORD_0` as red and green and
  `TEXCOORD_1` as blue and what the face is made of, written by
  `pack_paint` in the generator. Only `background_island.vert.glsl` reads
  them that way, and the models must never be drawn as ordinary tiles.
  The material is a number over eight, the same at every corner of a face:
  0 rock, 1 a bare stone top, 2 a grass top, 3 bark, 4 a root, 5 water,
  6 powder (snow, sand and ice), 7 glow (lava), 8 foliage
  (`KIND_*` in the generator, `backgroundIsland*` in
  `BackgroundIslandSurface.glsl`; `background_islands` reads both as text
  and fails if they differ). The models hold no grain: the fragment shader
  draws each material's over the paint from the point's place on its
  model, before the island is turned, scaled or its rocks drift, so the
  grain rides with the stone and is as large as the island. It fades each
  line that is thinner than a pixel and a whole material's grain before a
  pixel is as wide as one of its marks, so a change to a pattern's size
  needs its `grain` in `backgroundIslandSurfaceTone` changed with it.
  That function returns a colour to multiply the paint by, not a shade:
  everything is grey but the stone's bands (`backgroundIslandStoneTint`).
  `backgroundIslandsSurfaceDetail` scales all of it and reaches the shader
  in `skyTint.w`. Loose rocks carry the
  ground debris' `_GROUND_DEBRIS` seed and drift in that vertex shader.
  The draw's push constants fill `GpuDrawInstance`'s 256 bytes
  (`BackgroundIslandDraw.glsl`; `BackgroundIslandPush` in the recorder is
  its twin), and every float of them is now spoken for but an island
  draw's `part.w`, which is what falls in a waterfall's: the last floats of
  `sunRadiance`, `ambientRadiance` and `lightDirection` are the waterfalls'
  too. The mist is three sheets of the
  sky's cloud function between the banks (`BackgroundIslandMist.glsl`),
  skipped wherever no island is near: `sky_clouds.frag.glsl` lays them
  between its banks from push constants at offsets 128 and up, and
  `BackgroundIslandAir.glsl` lays the banks and sheets that stand above a
  point over that point, after the haze, for an island's fragments and a
  waterfall's particles alike. That file and `sky_clouds.frag.glsl` hold
  the banks' colours twice and must be kept alike by hand.
- A background island's waterfall pours from a pond, and neither is
  stored anywhere. Whether an island has them, and where, is worked out in
  `emit` each time the islands are placed, from the island's key, the
  places the catalogue gives its kind (`ponds`: an anchor and a side) and
  which way the view looks over the ground (`waterfallPlace` in
  `BackgroundIslands.cpp`): a place whose side faces the viewer by 0.45 or
  more, the squarer the likelier. An island none of whose places looks
  that way has neither. Nothing of it is in `@islands`, so a change to the
  rule moves ponds without any bake; and a view turned about the vertical
  moves a pond to another place, which the game's fixed camera never does.
  The pond is the kit's sixteenth model (`BackgroundPond`, the last of an
  island's draws), level and scaled by half the width of its column. No
  tree may hang over it: a near island leaves the tree off that column and
  any whose foot is within `pondClear` (0.9 of the island's tiles) of it,
  and the kit stands none of a far copy's trees on a pond's place or
  within 0.45 of one (`POND_CLEAR_FAR`; a far copy's trees are in its mesh
  and must suit whichever place the pond is on). The falling water has no
  model.
  `BackgroundIslandField::waterfalls` carries each fall as a matrix that
  places its own space (the origin where the pond model's water ends, past
  the edge and turned down by `pondLip` and `pondLipDrop`; +X out, +Y
  along the edge, +Z up), and `drawBackgroundIslands` draws them after
  the islands and before it clears their depth, with
  `RenderPipeline::BackgroundIslandWaterfalls`: a blended scene pipeline with no vertex
  input, depth-tested and writing none, six vertices to a particle.
  `background_island_waterfall.vert.glsl` makes each particle from its
  number and the effect clock alone: the sheet stays put and its water is
  drawn running through it by the fragment shader, and the streaks, drops
  and mist move. The count of particles is in `BackgroundIslands.hpp` and
  in `BackgroundIslandWaterfall.glsl`, and `background_islands` fails if
  the two differ. Each particle works the air out once, in the vertex
  shader, which is why nothing in `SkyCloudLayer.glsl` or
  `BackgroundIslandMist.glsl` may take a derivative or sample a texture.
  The sheet and the streaks lie flat to the wall so that it never cuts
  them; only drops and mist are turned to the camera. The pond's water is
  the island shader's seventh material (`Surface` 5), the only one that
  moves: `backgroundIslandSurfaceTone` takes the effect clock for it, and
  `background_island.frag.glsl` lights it by a normal straight up
  whatever its face.
- On painted ground the board's grid is drawn as the joints between
  flagstones instead of as lines: one stone to a cell, and between two of
  them a narrow crevice in the ground's own colour that wanders, chips at
  the corners and thins out in places. `RenderFrameData::GridOverlay::Seams`
  carries it and is off by default, so a frame that sets only a grid colour
  and width keeps plain lines everywhere, which is how the Maker keeps its
  editing grid. `PresentationSettings::renderGridOverlay` fills it from the
  tunables in `GroundSeamConfig.hpp`, behind the Tile Grid panel's **Ground
  Seams** switch, so play, the Puzzle Editor and the animation preview have
  it. `groundSeamLanes` in `SceneDrawLanes.hpp` packs it into the last two
  lanes of `SceneFrameUniform`, which `VulkanSceneDescriptors::updateFrame`
  writes from the view's own grid, and a width of zero there is what tells
  the shader to draw lines.
- `shaders/include/GroundSeams.glsl` is the whole of a joint, and only
  `GroundSplatFragment.glsl` calls it, for the ground-splat and the
  ground-chunk passes. `triangle.frag.glsl`, which draws a ground top that
  has no paint textures assigned, the assignment colours and every face
  that is not painted ground, keeps the lines, and so does the top-down
  board. A face shows seams exactly when it would show lines: the per-face
  grid colour and width still gate it, so a grid with no alpha or no width
  hides both. A joint is a function of the world position alone, built on
  integer hashes of the lattice, so it stays put under the camera, agrees
  from either side of a border and across rim subpatches, and does not
  depend on how a GPU rounds a float hash; a border wanders as one line that
  both neighbours follow, and each stone then stands back from it by its
  own margin. Changing a constant or a seed there moves every joint in
  every board, which changes no cell. A joint changes the ground's colour
  and nothing else: a crevice that multiplies the albedo, a pale rim on the
  edge that looks toward the sun and a faint shade on the one that looks
  away, both chosen from the sun's direction rather than lit. Leaning the
  normal instead was tried and is described at the top of that file. The
  seams fade with the rim's wall coverage, so a cliff's lip is not outlined,
  and rock scratches are drawn over them. The `ground_seams` regression
  (`sokoban_preview_rendering_tests --ground-seams`, captures in
  `out/ground-seams-evidence`) checks that a joint stays near its border
  and off the straight line, multiplies only the channels its tint names,
  brightens nothing without a worn rim, and is absent from a face that
  shows no grid. It sets its own seam values, so retuning the header does
  not move it.
- The GPU material table holds 4096 entries. A catalog-wide regression checks
  that every current slot fits, the fallback and attachments included.
- The Vulkan smoke and preview regressions use an isolated legacy-ground
  fixture for processing, rim and chunk checks, and the current staged native
  kit for authored-ground rendering checks.
- `sokoban_core` must remain Vulkan-free. Shared arithmetic belongs in an
  SDK-independent header; `tools/check_core_is_vulkan_free.sh` enforces the
  boundary in CI.

### Graphics quality contracts

- `GraphicsQuality` is Off, Low, Medium or High, and High is the game as authored: its
  frames are the ones of a build without the settings. The player's settings are in
  `UserSettings::Video`, the presets that set them together in `GraphicsPresets.cpp`. A
  profile stores the values only. The preset the menu shows is the one they match, or
  Custom. A new setting the GPU feels goes into the preset table, `graphicsPresetOf` and
  `sameGraphics`.
- Quality never changes an authored value. `PresentationSettings::quality` holds it beside
  them, and `renderLighting`, `renderWeather`, `renderWater` and `renderOutputTransform`
  apply it on the way to a frame. The fog of war stays at every quality, since it is part
  of the overworld's rules, and so do the lights of fireflies.

  | | Low | Medium | High |
  | --- | --- | --- | --- |
  | Shadow maps, sun and point light | 1024, 64 | 1536, 256 | 2048, 512 |
  | Shadows of point lights | no | yes | yes |
  | Weather: steps through the air, share of the particles | 12, 0.5 | 20, 0.75 | 30, 1 |
  | Shadows of weather particles | no | yes | yes |
  | Fog: share of the steps | 0.4 | 0.7 | 1 |

  Off leaves the pass out. The Maker's weather panel still previews a weather that is off.
- Shadow maps are made anew when their size changes, as a part of `RenderResourceSet`, so
  a frame in flight keeps the ones it was recorded with. The bloom target is not written
  while bloom is off: `tonemap.frag.glsl` must not read it then.
- On a first launch (`Application::chooseGraphics`) a computer without a discrete GPU
  starts at Low, a laptop or a screen of more than 2560 by 1440 at Medium and the others
  at High, all limited to 60 frames a second, the first two with power saving. The renderer is made with the choice, so
  nothing is built twice. `GraphicsTuner` then watches the GPU for about three minutes
  and goes one preset down when a typical frame takes more than 80% of its time for four
  windows of 90 frames in a row, but not below Low, which still has weather and shadows. It never
  goes up, and does not count frames drawn at rest, when the GPU lowers its clock. Any change of the player's to what the GPU feels ends this for good
  (`SettingsCoordinator::applyUserSettings`), as does the end of the watch.
  Smoke, evidence, performance, route, board and solution runs never choose, and never
  rest (`ApplicationOptions::ordinaryPlay`).
- The reason: without a limit the title screen, which draws a level, kept a laptop's RTX
  4060 at 100%, 37 to 57 W and 86 to 89 °C from the first launch on, at 2880 by 1800 with
  4x MSAA. The processor was idle.
- With power saving on the game draws 30 frames a second once nothing was pressed and no
  action ran for three seconds, on the title screen too, and after ten seconds on a board
  where a patrol or a belt never stops (`RestTimer`, `Application::restBetweenFrames`). Input ends the wait at once. It matters more than the presets: on
  that laptop Medium and Low both took about 37 W at 60 frames a second, since the GPU
  only chose another clock, and 22 W at 30.
- `FramePacer` waits for the next time of a schedule, not for a time after the last frame,
  so waking late once does not lower the rate.
- Evidence runs ignore the profile's quality and use High. `--evidence-shadows`,
  `--evidence-weather` and `--evidence-fog` take `off`, `low`, `medium` or `high`.

### Ground body contracts

A `Puzzle::GroundSplat` whose `body` is not `Classic` draws its ground and
cliff cells as a baked body instead of a kit model. A set is not a mesh: it
is four wrapping maps (`GroundBody<Set>`, `Normal`, `Orm`, `Height`), four
tiles of wall by two layers, made by `tools/make_ground_bodies.py`. Adding a
set takes a function there, a manifest entry for each map and an entry in
each list of `GroundBody.hpp`; the paint's reach is in
`shaders/include/GroundBody.glsl`.

- `processGroundBodyGeometry` runs after paint and before the kits. It takes
  the cell away from them (clears `groundModule` and `cliffWall`), so a kit
  cell beside a body closes its side against it. `RenderAssetRequirements`
  runs the same function, for the reason given above for the kits.
- A cell's faces are instanced grids without vertex buffers. All views
  share the 16-bit index buffer made by `VulkanGroundChunkCache::create`,
  even with ground chunks off. `groundBodyGridIndices` keeps the winding and
  diagonal of every square. Only these grids use the binding in `drawFaces`.
  `ground_body.vert.glsl` displaces them. Every displacement is a function
  of the point's place on the undisturbed board and the cell's eight
  neighbours, never of the face, or neighbouring faces would part.
  `BODY_FALLOFF` must stay below half a tile so at most one corner
  contributes to a vertex. The wall
  coordinate is `x + y`, which both faces of a corner share.
- Beside ground or cliff of another set or of the kit (`groundBodyMet`) the
  outline does not move, and it eases back to the baked shape within
  `BODY_FALLOFF` of such a corner (`bodyFreedom`). The mask travels above the
  low 16 bits of the height handle's lane. Ground beside a cliff of its own
  set is left as it was.
- A body that hangs right behind a block a layer lower (`groundBodyAbutted`)
  goes straight down on that side instead of ending ragged. The wall stands
  back from its cell, so from above the background would show in the gap.
  Movable blocks do not count, or the rock would change shape as they pass.
- `INSET` and `MEAN` in the script, `GroundBody.hpp` and `GroundBody.glsl`
  must agree. The albedo is neutral with a fixed mean; `rock` colours it.
- The height map is sampled in the vertex stage, so the texture array's
  descriptor binding and the uploader's barriers include that stage.
- Picking, painting and shadows use the flat cell. Shadow casters stand
  behind the deepest usual recess so the rock does not shade itself.
- A missing map leaves the body flat; a manifest without the set's albedo
  falls back to the kit. Assignment colours are shown on the kit.

## Decisions that require new evidence

Do not split `VulkanModelResources` merely to reduce file length. Its texture,
model, residency, publication, and retirement state has interleaved lifetimes;
extract a component only when the new owner makes a transition easier to prove.

Use a measured workload before adding a transfer queue, secondary command
buffers, update-after-bind descriptors, or a new task/allocator architecture.
Run the maintained performance suite and application evidence modes to establish
current CPU/GPU costs, synchronization waits and publication pressure.

Keep point-shadow sampling policy deliberate: the scene and ground select
different tap counts from `shaders/include/PointShadow.glsl` because their cost
scales differently. Validate changes with the point-light evidence modes.

Startup construction overlaps audio initialization and independent Vulkan
resource setup, applies the saved window mode before the first swapchain, and
emits first-frame plus Vulkan/audio subphase timings. The comprehensive
performance runner records matched cold/warm application launches. Collect a
fresh baseline when changing those paths.

Package validation, the manifest parse, the small startup files and runtime
texture discovery start before the platform window exists and run on
workers, one after another (`Application::contentRootStartup_` and the three futures after
it). Each worker logs its own phase; `content-wait`, `manifest-wait` and
`startup-assets-wait` are how long the main thread stood still for them,
which is the part that costs launch time. The later stages read the
worker's manifest and `assetManifest_` is a copy of it, so nothing may
change the manifest between that copy and renderer construction.

The small startup files are the font atlas, the animation catalog and the
input prompt regions (`StartupAssets`). They load before texture discovery
and not beside it, because discovery, when it has to scan, takes every task
worker for about half a second of a Debug launch and whatever parses beside
it takes many times as long as it does alone: the input prompts needed
12 ms by themselves and 90 to 300 ms on the main thread beside discovery. A load added to launch
belongs in that stage, or after discovery, and not on the main thread
between the window and the renderer. The whole chain now bounds a launch:
model resources cannot be built before discovery ends, and discovery
cannot start before validation and the manifest have finished.

Texture discovery keeps its catalog between launches in
`texture_catalog_cache.bin`, beside the pipeline cache in the save directory
(`RuntimeTextureCatalogCache`). A launch takes the kept catalog, and opens
no document, when it was built from the same manifest text and every
document it was built from still has the size and modification time it had
then; one size and one time are read per document. Anything else is the
ordinary scan followed by a new file, and the `Texture catalog cache:` log
line says which case it was: no file, another manifest, changed documents,
or a file that is damaged or was kept by another build. The file is
disposable and is never the reason a launch fails. The scan costs more than
its own length because it takes every task worker: on the owner's laptop
swapchain creation took one and a half times as long beside it and UI
resources nearly twice. A kept catalog is only as good as what it is
checked against, so:

- `runtimeTextureCatalogRevision` names how a catalog is made from a
  manifest and its documents. Change it with any change to
  `inspectGltfAssetDependencies`, `resolveGltfMaterialTexturesUnder`,
  `manifestTextureSourceIdentity`, `buildRuntimeTextureCatalog` or the
  assembly in `collectRuntimeTextureCatalog` that would give the same
  manifest and files a different catalog, or launches keep using the old
  one. `catalogRevisionNamesWhatTheScanMakes` in the catalog tests fails
  when a fixture's catalog changes under an unchanged revision, but it sees
  only what its fixture exercises.
- The manifest is named by `AssetManifest::textDigest` of the bytes that
  were parsed, which `startManifestLoad` takes in the same read. Hand a
  digest in only with the manifest parsed from that text. The renderer's
  later collections, which follow the editor's in-memory edits, pass no
  cache.
- Prepared sizes multiply by the sizes of engine types, and those differ
  between a debug and a release standard library, so the file records every
  such size (`runtimeTextureCatalogElementBytes`) and a build that disagrees
  scans and replaces it. The estimates in `GltfMesh.cpp` cannot count a type
  that is missing from `PreparedSizeElements`.
- No catalog is kept while any document was modified in the three seconds
  before the scan, or is dated ahead of the clock: such a file can be
  written again without its size or time changing. The log line counts them.
- A document is recognised by its size and modification time, so the cache
  helps only where those survive a restage, and a rebuild that relinks the
  content tool restages everything. `stageContent` copies with
  `std::filesystem::copy_file`. On Windows the copy keeps its source's time:
  on the owner's laptop the staged documents carried their sources' times
  after a restage. On Linux every copy is stamped with the time of the
  restage, so the first launch after one scans.

A fresh save directory measures a scan and a reused one a kept catalog, so
the performance runner's `cold-pipeline-cache` and `warm-pipeline-cache`
launches are cold and warm for both caches.

Device selection waits for discovery only when it has to. The texture heap
is sized from the device's limits and the configured ceiling, never from
the content; the content's texture count only decides whether a device is
admitted. A device whose heap reaches the ceiling holds whatever the
ceiling admits, so the count cannot change which such device is chosen.
`VulkanDeviceContext` therefore asks for the count, and blocks on it, only
for a device whose own limits bound the heap, and otherwise logs
`texture-requirement-wait=0 (deferred)`. The renderer's startup task joins
discovery just before model resources, the first thing to need the
catalog, and calls `admitTextureDescriptorRequirement` there.
`texture-catalog-wait` in the renderer's phase line is how long that task
waited; it costs launch time only if it outlasts the swapchain and
pipelines being built beside it. Content too large for the ceiling itself
fits no device, and now fails at that admission with an error naming the
counts instead of as unsupported hardware. Texture identities are
unaffected: they come from the catalog, which model resources still
receive whole. A renderer that is not handed a discovery future starts its
own, as the tests do.

The Vulkan instance is created on a worker (`startVulkanInstance`). `Window`
runs its `videoReady` callback as soon as SDL video is up and the
application starts the worker from it. The loader's first call of a
process reads the driver and layer manifests and loads the drivers, 86 ms
on the owner's laptop, and creating the instance took about 75 ms more;
together they are about as long as the gamepad start-up and window
creation that follow video, which they now overlap. `instance=` in the
device phase line is what the main thread still waited. The task makes no
SDL call. It cannot ask SDL which surface extension it will use, because
X11 only settles that once SDL has loaded the loader, so it enables every
window-system surface extension the loader offers
(`availableVulkanSurfaceInstanceExtensions`). `VulkanDeviceContext` checks
the instance against what SDL then asks for and creates another if one is
missing; add a new platform's extension to that list or it pays for two
instances. Do not start the worker before video: SDL declares the
process's DPI awareness there, Windows fixes it at the first call that
depends on it, and what a graphics driver does while it loads is not ours
to know. `Window` starts video, then gamepads, then the loader, then the
window, and reports each in `Window startup phases`. Gamepads go before
the loader on purpose: SDL's loader call waits for the worker while it is
inside the loader, and gamepad start-up is the time the worker needs.
Everything else in SDL and Vulkan
initialization stays on the main thread, and gamepad start-up has to: on
Windows it initializes COM on the calling thread for DirectInput and
Windows.Gaming.Input, and uses those objects from the main thread
afterwards. Window, instance, application first-frame and UI subphase logs
distinguish driver waits from asset work. Compare binaries under the same
complete executable path: vendor Vulkan layers can behave differently for
renamed diagnostic executables.

Asset requests have three priorities. `Visible` is what a frame draws, and
`drawFrame` asks for its own exact set every frame. `Upcoming`
(`VulkanRenderer::warmAssets`) is what the loaded world will need but may
not be drawing: a puzzle's full asset set, and the action clips and brief
effects of both worlds. `Prefetch` is speculative. Work starts and publishes
in that order. `applyPuzzle` warms rather than ensures, and the first frame
then asks for what it draws. A world change cancels queued upcoming work
together with prefetches; other prefetch refreshes cancel prefetches only.

A board's asset set names the native ground and cliff bodies the board draws,
not every body of the variants it uses: 8 to 79 models per shipped puzzle, where naming every body made it 27 to 265. Which body a cell draws
depends on which of its neighbours are drawn with it, so
`renderAssetRequirementsForPuzzle` builds the tiles those cells emit
(`tileVisual`, the authored rotation, the support below) and runs
`processCliffWallGeometry` and `processGroundTileGeometry` over them, the
functions frames use. Do not give the planner selection rules of its own;
they would drift from the frame's. Rock over a cell with no fixed support,
in a puzzle that has ice, gets both its regular and its bottom body, because
a block can arrive under it or leave. Anything else that lets play change
which ground is drawn has to be added there. A miss is never a wrong
picture, because the frame still asks for what it draws, but that body
streams in late and the board shows the loading overlay for it.
`ground_tile_geometry` checks every shipped puzzle and every
overworld view against the frame it produces. An editor changes bodies with
every stroke, so `Application::warmEditedModuleBodies` warms every body of
the variants an edited frame draws (`moduleBodyVariantsInFrame`,
`renderAssetRequirementsForModuleVariants`), for the developer editor and
for Maker edit frames; a hover preview is a tile of the frame and warms its
variant as soon as the brush shows it.

Do not queue the whole campaign or composed overworld at startup. After the
first draw, speculative work covers only the overworld screens one crossing
away and the selectable targets on the active overworld screen. Refresh after screen transitions and profile
changes. On the title, a saved puzzle warms its own assets, and a saved overworld warms the visible neighborhood of its
active screen (`renderAssetRequirementsForOverworldNeighborhood`) ahead of
that screen's selectable puzzles. The neighborhood is planned from the
composed board with a cell filter: a single overworld screen has no hero
start and cannot be loaded as an independent puzzle.

In the overworld a frame draws the active screen and the screens around it,
and a step across a seam makes a screen sharing an edge the active one.
`OverworldTransitionAssetPlanner` warms one such crossing ahead, at
`Prefetch` priority and before the selectable puzzles: the board content of
every screen around an edge neighbour, and the bodies of each set of
screens a crossing draws, which is both neighbourhoods while the view slides
and the destination's once it settles. Bodies are resolved per drawn set and
not per screen because the sets differ at their edges: the last drawn cell
of a run of rock is an end, and a square cohort follows what is drawn.
Resolving a set is one pass of the frame's ground selection over all of its
tiles, about 10 ms in a Debug build for the shipped map, and a first plan
has up to eight sets. `serviceUpcomingAssetPrefetch` therefore resolves one
set a frame, and the planner keeps resolved sets for the map's fingerprint,
so a crossing back, or a plan from a screen seen before, resolves nothing
again. The puzzles are queued once the planner has finished. A live manifest reload
discards what the planner resolved, because tile scales decide which ground
is native. The four screens two slots away on both axes are left out, since
no single crossing shows them. The active screen is whichever holds the
player, so anything that moves the player further than one screen streams
from its frames as before, and so does the whole-map overview.

Source-watcher scanning begins after the first draw. Hidden docked editor
tabs must not run content callbacks for ImGui's initial sizing: they can
synchronously load thumbnails and scan source assets. The decoration mesh
library walks the whole source asset tree, so it scans on first use
(`ApplicationTools::decorationMeshes`) and not at launch. The workspace's
ImGui regression covers lazy tabs, tab focus and floating windows.
Visible palette rows request thumbnails without decoding or uploading inline;
at most one pending thumbnail loads before each later UI frame. Missing files
remain cached, and invalidation clears both cached and queued work. The
`thumbnail_loading_budget` Vulkan regression checks the deferred upload budget,
deduplication, cached misses and progressive reloads.

Asset discovery reads only GLB JSON and KTX2 headers, mip indices and format
descriptors; actual background loads still read the full payload. Both metadata
paths preserve container validation, and KTX2 estimates include mip descriptors
so prepared-memory admission matches the loaded payload. Startup asset logs
include validation, manifest/catalog, font and prompt phases; the comprehensive
runner retains them in `AssetPhasesMicroseconds`.

A frame publishes assets until it reaches
`AssetLoadingBudget::maxPublicationsPerFrame` (64) or a time budget:
`visiblePublicationMicroseconds` (4 ms) while the presented frame is missing
assets it asked for, `backgroundPublicationMicroseconds` (2 ms) for
everything else. The time is checked after each publication, so the first
one of a frame always completes; zero removes a time limit. One publication
per frame, the previous rule, made a scene's load time its asset count in
frames. Three things make more than one safe, and the `asset_streaming`
Vulkan regression holds each:

- After the frame requests its visible assets, `advanceAssetDecoding` collects
  finished jobs and refills worker slots before the renderer waits for the
  frame fence. It runs again at publication, after the wait. Only the latter
  phase can publish. An empty queue can still have CPU-ready payloads
  awaiting admission or changed descriptors to publish.
  A result waiting to publish must not hold
  a worker slot. Decoded payloads waiting to publish are bounded by
  `preparedAssetBytes`.
- Assets the latest visible request named publish before anything else.
- An upload that does not fit the shared ring is postponed to a later frame
  and counted in `uploadRingDeferrals`; it used to throw and fail the asset
  for good. The blocking loader waits for the uploads in flight instead. A
  single upload larger than the whole ring still fails.

The application sets `maxConcurrentCpuJobs` from the worker count
(`assetCpuJobsForWorkers`: two workers stay free for the frame's parallel
loops, between two and eight jobs). Decode jobs share the task system's
queue with `parallelFor` helpers, which wait behind them; do not raise the
cap past the spare workers without giving decoding its own lane.

The loading overlay and `boardAssetsLoading()` count only what the presented
frame is missing (`visiblePendingAssets`), not warm or prefetched work. The
renderer logs `Visible assets ready` and `Asset queue drained` with asset,
publication and frame counts and milliseconds each time a stretch of
streaming ends; use them to judge a budget change on real hardware. The
Vulkan startup benchmark uses staged game assets and retires uploads between
bounded publications. The `--asset-publication-budget` mode checks the
renderer's count cap with both time limits off.

## Documentation rule

Update this file when an enduring contract, supported command, current limitation
or immediate next step changes. Keep maintained design documentation and examples
under `docs/`; write generated reports, captures and temporary probes under
ignored `out/` or the build directory. Completed history is available through Git.
Replace stale validation results instead of appending a chronological roadmap.

Call a level by the name the Maker shows, and add its number for a campaign level:
"Level 5 Screen 5 (puzzle 60)". The number alone says little to the owner.
