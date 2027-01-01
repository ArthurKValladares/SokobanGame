# Sokoban 3D

Sokoban 3D is a C++20, SDL3, and Vulkan 1.3 puzzle game and small game-engine
codebase. It supports layered puzzles, animated 3D presentation, persistent save
slots and settings, keyboard/gamepad remapping, a manifest-driven content
pipeline, and a headless editor model exposed through ImGui developer tools.

## Current Features

- Layered Sokoban movement with rocks, trees, pressure-plate gates, pulse buttons, persistent levers, rotator
  plates, lock plates, pistons, elevators, minecarts and rail gates, goals, undo, restart,
  independent puzzles, and completion tracking.
- Paladin, Ranger, Knight, Thief, Druid, Witch, Bard, Cleric and Engineer heroes with distinct movement abilities,
  switchable hero control, and pushable magic mirrors that create hero copies.
- Ice, ladders, conveyors, floating lily pads, directional water streams,
  falling, configurable water layers, and two kinds of pushable mirror in four
  directions each: the Magic Mirror reflects organic units (characters,
  crystals and turrets) when it is activated, and the front of either kind
  turns light, turret fire, the Witch's sight and magic reflections.
- Falls that take time: what goes over an edge comes down layer by layer while
  the heroes can still act.
- Running, faster time and running in slow time while a key is held.
- Four color-paired edge portals transport heroes and movable units from
  their front, rotating movement and sightlines to the exit orientation while
  preserving slide or conveyor momentum. Swirling sparks mark the front.
- Beams of light from pushable emitters, along the board or straight up. A beam
  passes through terrain and organic units, is turned by mirrors of either kind
  and stopped by everything else, and everything organic standing in one gains
  its power: heroes, enemies, crystals and turrets. Green lets them through
  terrain and fences when both ends of the step are lit. Each orange beam
  doubles their step distance. Pink-purple beams teleport them toward their
  endpoints.
- Animated enemies that track adjacent players, attack them, each other and
  turrets, participate in physical movement rules, and support skeleton-driven
  held-item attachments.
- Animated mirror beams, destination ghosts, sound, and particle effects.
- Pushed and pulled rocks leave uneven ground scratches that deepen with
  repeated passes and fade over five minutes. Undoing a move, restarting, or loading another board clears the trails.
- Round rocks skip across water with expanding impact rings, collect lily pads
  as slower rides, and send nearby pads drifting away with their wake.
- Pixel-blur world transitions when entering a puzzle from the overworld and
  returning after completion.
- Stylized procedural water with cellular ripples, two-tone shading,
  shorelines, tile borders, and submerged-entity rendering.
- Floating-island sky with three procedural cloud layers, independent gentle
  drift and world-space camera parallax beneath puzzles and the overworld.
  The sun is cut by those same clouds: pools of light on the board and shafts
  in the mist under it take the outlines of the clouds behind them and drift
  with them.
- Unequal floating-island debris rocks with varied three-dimensional placement
  and subtle independent bobbing, including matching animated shadows.
- Vulkan shadows, SSAO, MSAA, internal render scaling, deferred renderer
  reconfiguration, FIFO-by-default VSync, optional tearing/frame caps,
  GLTF models, skeletal animation, and real-font UI.
- Main menu, save-slot selection, options, remappable SDL3 keyboard/gamepad
  input, and animated top-down camera pitch.
- A language setting. English is built in; other languages are files, and a
  draft Brazilian Portuguese covers the game, the Maker and the shipped
  campaign's lecterns. See [Languages](#languages).
- Shaped Unicode text with hinted small-size coverage, scalable analytic
  outlines, and inline vector/texture icons. See [text rendering](docs/text-rendering.md).
- Versioned profiles with atomic writes, backups, corrupt-save recovery,
  puzzle checkpoints, exact entity state, and undo-stack persistence.
- Manifest-driven lazy asset loading with task-system CPU preparation and
  background prefetching for overworld screens one crossing away and nearby
  puzzles at selectable flags.
- A transactional puzzle editor whose document and filesystem logic do not
  depend on ImGui, SDL, or Vulkan.
- Set camera tilt, rotation and zoom for each puzzle, and tilt and rotation for
  each overworld screen, in the editor, with live preview and undo/redo.
- Manifest-backed mesh decorations with free translation, Euler rotation, and
  non-uniform scale; they render without participating in gameplay or camera
  framing.
- Tile Decorations palette with grass, pebbles, moss and fallen leaves, four edge layouts, four
  variations per layout, and quarter-turn rotation for tile-sized placement.
  The grass sways in the wind, and the moss gives a little.
- Eighteen underwater decorations, from kelp and coral to lava vents and sunken
  columns, and sixteen ground textures for the bottom of lakes, rivers and seas.
- A board grid that is part of the terrain: on painted ground the borders
  between cells are jagged joints between flagstones, in the ground's own
  colour, instead of ruled lines. The Maker keeps a plain editing grid.
- Action feedback: dust where a stone is shoved off its spot, where a stone
  or a hero lands from a drop and at a walking hero's foot as it comes down,
  found in each frame from the pose the hero is drawn in, and a shove at
  whatever will not move when a hero walks into it, which leaves the hero
  facing it.
- Colored point lights attachable to mesh decorations, with per-light local
  offset, intensity, range, and omnidirectional shadows that add to the sun.
- Lights that light: a turret's flame, a portal and a closed energy gate
  each light the ground, the walls, the heroes and the air near them in
  their own colour.
- The island's shadow on the sea of cloud: a soft dark patch on the clouds
  down-sun of the board.

## Cleric

The Cleric cannot push blocks or enemies and is immune to enemy and turret
attacks. While an enemy beside, above or below can hit it, or a turret has a clear shot
at it, the Cleric also ignores gravity and can cross water or air. Allies in the four
immediately adjacent cells on the same layer always share its attack immunity.
An attack on any of them activates gravity immunity for the Cleric and its
adjacent allies together, with golden rings and sparks on each protected hero.
Like any hero, the Cleric can be shoved by a hero with push power, on solid
terrain or over a gap.
A hero does not walk into water or the void but stays
where they are, so a shore and an edge are a wall to them. A shove, a pull or a
bard still takes them over, and then a hero that nothing protects drowns or
falls. Gravity immunity keeps protected heroes afloat, and they can walk out
over water and gaps.
The effect does not extend diagonally or relay through allies.
Gravity immunity ends immediately when its attack or adjacency ends; unsupported
heroes then fall normally. It is judged on every layer of a fall, so an attack
from a lower layer catches a Cleric who comes down past it. A golden ring and rising sparks mark actively
protected heroes. Choose **Cleric** or **Wardrobe > Cleric** in the editor.

Cleric tiles are saved as `@cleric {"cell":[x,y,z],"wardrobe":false}`
metadata over a `C` grid cell (`true` over a `0` cell for a wardrobe), keeping
existing grid symbols intact. `@character cleric` also works for legacy
generic player starts. See `docs/examples/cleric.scr` for a small test scene.

## Enemy Gates

Enemy Gates have a magenta frame and a single skull on the dark top face. Paint
**Enemy Gate** in the editor, then select it under **Gates** to change **Start Open**.
A default enemy gate stays closed while any enemy or turret on the board is alive
and opens when all are defeated. Start Open reverses this behavior. Water deaths,
enemy attacks, and crystallization count as defeat; restoring an enemy from a
crystal makes it count as alive again. A board with no enemies is already cleared.
A gate that is open but can shut again keeps a thin frame in its color, so
that its place can be seen. A gate that stays open for good, such as one
unlocked by red light, leaves nothing.

Enemy gates use the regular gates' support, obstruction and crushing rules and
do not use pressure-plate links. Undo and restart restore their state automatically.

Board files use a `G` grid cell and an `@gate` record with `"enemyGate":true`,
`"plates":[]`, the gate's `"cell"` and `"color"`, and optional `"startOpen":true`.
An optional `"enemyArea":[left,top,right,bottom]` makes the gate count only the
enemies and turrets inside those columns and rows, corners included, on every
layer, so each room can have a gate of its own. Maker keeps this setting but does not
offer it.
See `docs/examples/enemy-gates.scr` for both starting states beside a regular gate.

## Pistons

Choose **Mechanisms > Piston** in Maker, rotate it to the direction it pushes,
and connect it to pressure plates, buttons or levers using the usual link tools.
The fixed base extends a solid head one cell while every linked source is active.
It pushes heroes, mirrors and other movable units, including chains and their
riders, using the ordinary movement, portal, ice and hazard rules. Obstructions,
fences and enabled lock plates stop a stroke; the piston waits retracted and
tries again after the board changes. It never crushes a blocked chain.
Releasing its sources retracts the head without pulling anything back. Units
resting on the head then fall normally. A piston without links stays retracted.
Undo, restart and checkpoints retain its actual extended or retracted state.
Complete extend-and-retract strokes within one action are animated and undo
replays their recorded movement in reverse.

Board files use a `D` placeholder and an
`@piston {"cell":[2,3,1],"plates":[[1,1,1]],"color":[0.95,0.55,0.16],"direction":"east"}`
record before `@layer 0`. Direction is `north`, `east`, `south`, `west` or `up`.
Open [pistons.scr](docs/examples/pistons.scr) for a plate-driven sliding ice block
and a lever-driven mirror and stone chain.

A **Piston Up** goes up instead of to a side, and has no direction to turn to.
Units stand on its base. A stroke raises all that stands there by one layer, and
that comes down again with the head. Without room above, or with a locked unit
in the stack, the piston waits. Beams act on what it raises:
in orange light the unit goes up two layers. Its record has `"direction":"up"`.
In [upward_piston.scr](docs/examples/upward_piston.scr), press **Activate** on
each lever and walk right: the second piston throws the hero over the grate, and
the locked gate at the end opens under the hero's feet.

## Default Controls

| Action | Keyboard | Gamepad |
| --- | --- | --- |
| Move | `W`, `A`, `S`, `D` | D-pad or left stick |
| Undo | `Z` | West button |
| Restart | `R` | North button |
| Cycle active hero | `Q` | Left shoulder |
| Hold top-down view | `T` | Remappable |
| Whole overworld map | `Tab` | Left trigger |
| Preview puzzle | `B` | Right shoulder |
| Pick up / place gem (Engineer) | `V` | Right trigger |
| Confirm / interact (mirrors, buttons and levers) | `Space` | South button |
| Run (hold) | `Shift` | Right stick click |
| Speed up time (hold) | `Alt` | Left trigger |
| Run in slow time (hold) | `Ctrl` | Left stick click |
| Menu back/options | `Escape` | Start button |

While **Confirm** would do something, its key stands above the active hero. In a level
with several heroes a small key above one of them shows who is next when you cycle.
When the active hero dies, the next one takes over at once. The others can go on, and
Undo and Restart always work, but the level needs all of its heroes alive to be solved.

**Run** makes the hero take their own steps in half the time and leaves everything
else at its usual speed. **Speed up time** makes the whole simulation go three
times as fast. **Run in slow time** slows it to an eighth and lets the hero keep
running in it, which gives them time to act before something that is falling
has landed. The factors are under **Tuning > Falling and time**. While a puzzle is
being played, Ctrl, Shift and Alt no longer turn a movement key into an editor
shortcut, so `Ctrl+S` walks down.

**Options → UI Scale** adjusts menus, lecterns, and gameplay prompts (default 125%).
In Maker, use **Options → Maker UI Scale** on the toolbar to resize the editor
and its playtest toolbar separately (default 100%). The editor previews changes
as you drag and saves the scale on release. If the window is too small, the
popup shows the largest scale that fits and keeps your preferred setting.
Both settings range from 75% to 175% and apply across campaigns.
Existing profiles start with their previous scale for both settings.

Click **?** beside **Tiles** in Maker to show tile descriptions and placement hints.
Click it again to give that space back to the tile list.

Bindings can be changed from Options > Controls and are persisted in the
shared settings profile. A keyboard binding may be a chord: hold Ctrl, Shift
or Alt while pressing the key during capture. When several bindings on one key
match the held modifiers, only the one needing the most modifiers fires, so in
the editors `Ctrl+S` does not also move down.

Options > Graphics has a **Graphics quality** preset (Lowest, Low, Medium or High) and, under it,
a setting for each thing that costs the graphics card much: the frame rate limit,
anti-aliasing, render scale, shadows, weather and fog (each Off, Low, Medium or High),
water reflections, bloom, background islands and ambient occlusion. A mix of your own
shows as Custom. **Save power while idle** draws 30 frames a second while you press nothing
for a few seconds, which keeps a laptop cooler and quieter; laptops start with it on. On the first launch the game picks a preset that suits the computer
and limits itself to 60 frames a second, and for the first minutes it goes one preset
lower if the graphics card has too little rest. It stops as soon as you change a graphics setting.

The ImGui workspace's top row provides a persistent 0x-10x Simulation Speed
slider. Ctrl-clicking the slider accepts an arbitrary non-negative
value, including values above 10x. Rendering and editor input stay at normal
speed while gameplay, animation, transitions, timers, and particle effects
advance from the same scaled simulation clock.

Profile format 46 stores settings, including the chosen language and Maker UI scale,
per-puzzle progress and checkpoints. Formats 41–45 migrate on load. Older versions are renamed to `<name>.obsolete-format-<N>-<stamp>`
in the save directory and the game starts fresh.

Keyboard and Controller tabs show and remap their
respective bindings independently. Binding rows and contextual gameplay
prompts use scalable Kenney SVG icons. SDL3 identifies the active controller
and supplies its physical face-button labels, so Xbox, PlayStation, Nintendo
Switch, GameCube, and Steam Deck controls use their matching symbols; unknown
controllers fall back to the generic glyph set.

## Lecterns and Activate

Lecterns are fixed blocks that open a reading box when a hero walks into them.
In Maker, choose **Objects → Lectern** in a puzzle or **Overworld → Lectern**
on an overworld map. Press `R` or click **Rotate** to choose its facing before
placing it. Right-click the stand and choose **Edit Text**. In the ImGui editor,
select the stand in the **Lecterns** section. Repainting a lectern in another
direction preserves its message and supports undo/redo.
The eyedropper and Recent tiles retain the direction.
Text supports line breaks, wraps to the box, and uses pages when needed.
Use the page buttons to change pages. Walk
away from the lectern to close the box, or use Activate or Back (Escape by
default). Blocked moves keep the text open. Gameplay pauses while reading
without movement input, and opening the book does not spend a move. After using
Activate or Back, release movement before opening the same book again.

Board grids use `t`, `j`, `T`, and `l` for lecterns facing North, East, South,
and West, with text stored before the layers as
`@lectern {"cell":[2,1,1],"text":"First paragraph.\n\nSecond paragraph."}`.
Existing `T` tiles preserve their original south-facing orientation. Files
saved with a `direction` metadata field also load with their chosen facing.
Lecterns can be read from any side.
An example ready to open in the editor is `docs/examples/lectern.scr`.

Embed current binding icons with tags such as `<!Move Up!>`, `<!Undo!>`,
`<!Activate!>`, or `<!Menu Back!>`. Action names ignore case, spaces, hyphens,
and underscores; internal names such as `moveUp` also work. Icons follow
rebinding and switch between keyboard and controller prompts automatically.
Modifier chords show all required keys. Unknown actions, unbound actions,
and malformed tags show an inline error in red. Keys without a matching icon
fall back to their binding label.

Action identifiers, saved names, controls-menu labels, tutorial aliases, input
contexts, and default keys are defined together in `src/engine/InputActions.def`.
Add or change an action there; controls rows and lectern names are derived from
that registry. Runtime input and prompts use the player's current `InputBindings`,
including saved rebindings. Any controls-menu binding label also works in a lectern tag.

All lecterns share optional **Minimum Font Size** and **Maximum Font Size**
settings under **Tuning > Lecterns**, measured in screen pixels. Set either to
`0` to leave that limit disabled. Changes apply immediately; **Save to header**
stores them in `src/engine/ui/LecternConfig.hpp` for future builds. If the
minimum exceeds the maximum, the minimum takes precedence.

Space is Activate: it pulses every button and toggles every lever occupied by a living hero, and
activates all eligible magic mirrors together, across all characters and copies.
A hero who stands on an elevator rides it with the same key.
Buttons use `b`, `y`, `z`, and `~` for north, east, south, and west edge
placements in board grids, and share the pressure plates' link colors. Each
rectangular button sits in an iron frame on a raised wooden pedestal facing the center of its tile.
Choose its edge in the Button palette submenu, like other directional tiles.
Existing `b` buttons and the `Button` plate name use the north placement.
A pulse triggers linked rotators and minecarts once per press. Gates receive input through the next
game step and then close, using their normal obstruction and crushing rules. What
such a gate lets fall comes down within the pulse.

Levers use `%`, `&`, `[`, and `]` for north, east, south, and west edge
placements. Their long housing and handle travel run parallel to the chosen
tile edge. A thick wooden shaft extends into the base slot between two shallow,
matte steel supports shaped from the top quarter of a circle. A chunky top grip
uses the assigned link color. Choose their edge in the Lever palette submenu.
They start off; Activate switches an occupied lever on, and another Activate
switches it off.
An on lever keeps supplying its linked devices after the hero moves away and
across later game steps. Pressure plates, buttons and levers can share one
link color; a device reacts when all its linked sources are active. Lever
state participates in undo, restart,
saved checkpoints and solution replay.

## Requirements

- CMake 3.25+
- Python 3.9+ to [compile SVG icons](docs/text-rendering.md#svg-icons) at build time (standard library only)
- Visual Studio 2022 or another C++20 compiler
- Vulkan SDK 1.3+ with `glslc` available for the game and renderer tests
- A Vulkan-capable GPU and driver to run the game

SDL3, miniaudio, nlohmann/json, stb, ImGui, cgltf, VMA, and bc7enc16 are
vendored. FreeType, HarfBuzz (including its GPU encoder), SheenBidi and
libunibreak build from pinned local archives. The game includes Outfit 450 and
550 with Noto and DejaVu Serif fallbacks. Configuration runs offline.
See [text dependencies](third_party/text/README.md) for versions and licenses.
Texture decoding uses stb_image.

## Build And Run

For day-to-day work, use the `dev` preset. It is a Debug build with the editor
and developer tools, generated for Ninja so every source file compiles in
parallel. Open the folder in Visual Studio (it picks up `CMakePresets.json`),
or run these from a Developer PowerShell for VS 2022:

```powershell
cmake --preset dev
cmake --build --preset dev        # the game and its content only
.\out\dev\Debug\sokoban.exe
```

`cmake --build --preset dev-all` also builds the tests, and
`ctest --preset dev` runs them.

For faster puzzle authoring and playtesting, use `dev-fast`. It builds
RelWithDebInfo with optimization and debugger symbols, retaining the full editor,
profiler, live tuning, source-content discovery, and automatic solution recording.
Vulkan validation is off, and optimized debugging may skip or reorder source
lines. Use `dev` when investigating validation errors or stepping through code
without optimization.

```powershell
cmake --preset dev-fast
cmake --build --preset dev-fast
.\out\dev-fast\RelWithDebInfo\sokoban.exe
```

`dev-fast-all` builds every target, and `ctest --preset dev-fast` runs its tests.
The `release` preset builds the optimized game without editor tools in
`out/release` (`release` and `release-all` build presets, `release` test preset).
Visual Studio's dropdown includes game-only and game-with-tests entries for
Debug, Optimized editor, and Release. "Headless tests (no Vulkan)" builds no
game, and the "Shipping" entries produce player packages.

The `dev`, `dev-fast`, and `release` presets enable warnings-as-errors, matching
Windows CI. To configure, build every target (including the performance runner),
and run the current tests in one command, use a Developer PowerShell:

```powershell
cmake --workflow --preset dev-check
cmake --workflow --preset dev-fast-check
cmake --workflow --preset release-check
```

`ctest` by itself runs existing executables; it does not rebuild changed
sources. Use these workflows when checking a change before pushing.

`dev-asan` is the Debug build with Sokoban's own code instrumented by MSVC
AddressSanitizer, in `out/dev-asan`. It needs the "C++ AddressSanitizer"
component from the Visual Studio Installer, and the tests need the ASan
runtime DLL on `PATH`, which a Developer PowerShell and Visual Studio both
provide:

```powershell
cmake --workflow --preset dev-asan-check
```

It finds heap, stack and global overruns and use-after-free. MSVC has no
UndefinedBehaviorSanitizer and its ASan does not detect leaks, so the Linux
`ci-sanitize` job remains the fuller check.

The Visual Studio solution generator still works and is what CI uses on
Windows:

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Debug
.\build\Debug\sokoban.exe
```

Building `ALL_BUILD` there also builds every test runner. Build the `sokoban`
target, or set it as the startup project, when you only want to run the game.

`SOKOBAN_ENABLE_VALIDATION` defaults to `ON`. Headless tests are built by
default and can be disabled with `-DSOKOBAN_BUILD_TESTS=OFF`.

To build and run every Vulkan-independent test on a machine without the Vulkan
SDK or `glslc`, install Ninja and use the shared CMake headless preset:

```powershell
cmake --preset headless-tests
cmake --build --preset headless-tests
ctest --preset headless-tests
```

`SOKOBAN_HEADLESS_TESTS_ONLY=ON` omits the game, content staging, renderer, and
SDK-dependent tests: `vulkan_smoke`, `text_rendering`,
`application_validation_teardown`, `vulkan_device_selection`,
`vulkan_diagnostics`, `frame_descriptor_sync`,
`gpu_abi`, and `texture_upload_plan`. All other test declarations and their
production libraries are the same CMake targets used by full builds.

Debug and RelWithDebInfo include the ImGui developer tools when
`SOKOBAN_ENABLE_DEVELOPER_TOOLS=ON` (the default), and can mirror edited source
puzzles into staged runtime content. Set that option to `OFF` to omit the tools
from either configuration. Release and MinSizeRel use only packaged,
executable-relative assets. Shipping and headless presets force the tools off.
Vulkan validation remains controlled separately by `SOKOBAN_ENABLE_VALIDATION`
and is compiled in only for Debug.

Sokoban's own libraries and the game compile with a precompiled header of
common standard headers plus `Math.hpp` (and `<vulkan/vulkan.h>` for the
renderer and the game). Configure with `-DSOKOBAN_PRECOMPILED_HEADERS=OFF` to
turn it off, for example when checking that a file includes what it uses.
clang-tidy builds turn it off automatically, and the shared test runners do
not use it (see the comment above `sokoban_enable_precompiled_headers` in
`CMakeLists.txt`).

## Tests

CTest suites cover rules, puzzle parsing,
campaign and gameplay sessions, persistence, input routing,
player UI, renderer state, scene preparation and picking, editor transactions,
assets, animation, particles, tasks, logging, text rendering, and content
packaging. Use `ctest --preset dev --show-only` to list the current registry;
availability depends on platform and configuration.

```powershell
cmake --build build --config Debug
ctest --test-dir build -C Debug --output-on-failure --no-tests=error
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure --no-tests=error
```

Most suites share runner executables: `sokoban_vulkan_tests` for suites that
need the renderer and `sokoban_tests` for the others. `player_profile`,
`scene_preparation_allocations`, and `text_rendering` have standalone
executables for their allocation hooks or GPU fixture. CMake also registers
the application teardown and Windows packaging gates separately.
To run one suite directly, pass its CTest name: `sokoban_tests rules`
(`sokoban_tests --list` prints them). Sanitizer builds default to one
executable per suite (`SOKOBAN_TEST_RUNNERS=OFF`); see `sokoban_add_test` in
`CMakeLists.txt` for why.

The `Required Tests` GitHub Actions workflow performs clean Debug, optimized
editor, and Release builds on Linux and Windows for every push and pull request.
Linux runs the complete registered CTest matrix, including the hidden-window Vulkan device
smoke, and Debug additionally renders 240 frames under validation. Hosted
Windows runners have no Vulkan ICD, so they omit device execution while still
building the renderer and running the remaining tests and package gate. The
workflow separately gates AddressSanitizer/UBSan, clang-tidy's static analyzer,
a bounded player-profile fuzz run, and the Vulkan-free headless preset without
downloading the SDK. Repository branch protection should require every workflow
check before merging to `main`.

Clang-tidy builds require CMake 3.27 or newer and check the first-party
adapters and headers. ImGui, miniaudio,
VMA, cgltf, and stb implementation files skip linting, and vendor headers are
system includes. Linux CI uses SDL's X11 backend under Xvfb, so its presets
disable unused Wayland protocol generation. Automated smoke/evidence runs
start windowed to avoid fullscreen requests that need a window manager.
Both Vulkan sanitizer tests use `tests/lsan.supp` for known SDL/X11 and Vulkan
loader allocations; leak detection remains enabled for other allocations.

The Linux jobs use the same `ci-debug`, `ci-dev-fast`, `ci-release`, `ci-sanitize`,
`ci-tidy`, and `ci-fuzz` presets available locally. These select GCC 13 or
Clang/clang-tidy 18 explicitly and use separate directories in `out/`.
On Ubuntu 24.04, including a WSL installation, install the dependencies
listed in `.github/workflows/required-tests.yml` and expose its pinned
Vulkan SDK. Run these from the repository root:

```sh
python -m pip install -r tools/requirements-python-tests.txt
bash tools/check_ci.sh                         # Python checks + seven Linux configurations
bash tools/check_ci.sh ci-release ci-tidy       # Python checks + selected configurations
bash tools/check_ci.sh python                  # Python checks only; also works in Git Bash
```

This preflight checks the toolchain dependencies and SDK header version,
selects lavapipe and validation layers using the CI helper, and runs the
builds, CTest suites, bounded fuzz run, Vulkan-free core check, and Debug
240-frame validation smoke. Independent configurations continue after a
failure, and Ninja uses `-k 0` to report all available compile failures.
The C++ configurations require a real Linux environment. The `python` selector
runs the asset regression fixtures, PBR audit and current ground audit without
a C++ toolchain, Vulkan SDK or Blender. Set `PYTHON` to select an interpreter.
Required CI runs those Python checks separately on Ubuntu and Windows with
Python 3.12 and pinned NumPy/Pillow dependencies. CMake also registers
`python_regressions` with CTest when Python 3.11 or newer and the dependencies
are available; otherwise configuration prints installation instructions.
After installing them, reconfigure to register the test. To run the fixtures
directly, use `python tools/run_python_tests.py`.

The Windows workflows cover the MSVC build and CTest suites. Linux adds GCC
and Clang diagnostics, platform-specific type and library behavior,
ASan/UBSan, and static analysis; passing Windows tests does not establish that
those checks pass. A 64-bit `uint64_t`, for example, aliases `unsigned long`
on Linux and `unsigned long long` on Windows, which matters for templated
types such as `std::future<T>`. CI also renders frames under lavapipe Vulkan
validation and checks Vulkan-free core dependencies and committed line
endings. The preflight covers the build and runtime gates; the committed
line-ending check remains an explicit step in the workflow.

As an additional Windows check, a portable GCC 13 toolchain can compile every
configured first-party file from the Release compilation database:

```powershell
cmake --preset release
python tools/check_compiler_warnings.py --database out/release/compile_commands.json --compiler C:/path/to/g++.exe
```

This audit produces real optimized `-O3 -Werror` object files, preserving the
configuration's macros and include paths while omitting PCH and vendored
implementation units. A syntax-only scan cannot find warnings that depend on
optimization. The script checks all files even after failures and saves logs
and `failures.json` under `out/compiler-warnings`. For a full clang-tidy policy
scan using that GCC toolchain's standard-library headers, use a complete
LLVM 18 distribution. Configure a separate Debug database with tests disabled,
matching `ci-tidy`'s feature macros (from a Developer PowerShell):

```powershell
cmake -S . -B out/lint-audit -G Ninja -DCMAKE_BUILD_TYPE=Debug -DSOKOBAN_BUILD_TESTS=OFF -DSOKOBAN_PRECOMPILED_HEADERS=OFF -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
python tools/check_compiler_warnings.py --database out/lint-audit/compile_commands.json --compiler C:/path/to/g++.exe --tidy C:/path/to/clang-tidy.exe --sources-only --output out/compiler-tidy
```

These host audits supplement native builds. They still use Windows types,
platform branches, SDK, and drivers, so they do not establish that Linux CI
passes. Report each checked configuration separately; passing CTest alone
does not verify Release compiler warnings or the complete lint policy.

Production code is compiled once into `sokoban_core`, `sokoban_ui`, and
`sokoban_render_vulkan`; tests link those libraries rather than recompiling
engine implementation files.

### Performance suites

To record an ordinary gameplay session on this machine, use an optimized build:

```powershell
.\out\dev-fast\RelWithDebInfo\sokoban.exe --performance-session out\profiling
```

Each run creates a unique session folder with `summary.md`, `manifest.json`,
`frames.jsonl`, and `events.jsonl`. Quit normally to finish the report and collect
the remaining GPU measurements. Developer builds also provide **Record gameplay
session** in the Profiler tab; **F8** starts/stops recording and **F9** adds a
marker. These controls work independently of CPU trace pause/clear. Without a
CLI destination, recordings go under `profiling/sessions` in the save directory.
See [performance session recording](docs/performance-sessions.md) for the schema,
timing definitions, integrity indicators and agent workflow.

For hitch investigations, analyze an exact session folder:

```powershell
python tools/analyze_performance_outliers.py --session out\profiling\session-RUN --output out\outliers
```

The report calculates exact p95/p99 and the mean of the slowest 5% and 1% of
frames, then joins slow frames to CPU/GPU costs, neighboring frames, streaming
events and effect counts. Sessions retain bounded CPU trace windows for severe
application, interval, GPU, particle and effect-scope outliers in
`outliers.trace.json`; `outliers.json` describes trace coverage and missing data.
Flame and particle measurements help locate expensive effects without treating
shared GPU particle time as a flame-only measurement. Comparisons also accept
`--statistic tail5_mean` or `--statistic tail1_mean`.

For repeatable gameplay measurements, open **Session → Performance Routes...**
in a developer build. Create a named route, select individual puzzles with available solutions, order them, and save. **Run saved
route** closes the current editor session and plays every selected solution in
an isolated profiling session. Save or discard unsaved editor documents first.
Definitions live in `profiling/routes`; agents can run one on each build:

```powershell
.\out\dev-fast\RelWithDebInfo\sokoban.exe --solution-route profiling\routes\campaign.json --performance-session out\route-before
# Rebuild the candidate, then run the same definition and solution files.
.\out\dev-fast\RelWithDebInfo\sokoban.exe --solution-route profiling\routes\campaign.json --performance-session out\route-after
```

Playback verifies each rendered frame against preflight and requires all chosen
puzzles to finish. Missing or stale solutions fail the run. See
[solution routes](docs/performance-sessions.md#solution-performance-routes)
for timing policies, settings, save isolation and comparison proof.

For a custom workload involving overworld travel or manual play, raw input
recording remains available:

```powershell
.\out\dev-fast\RelWithDebInfo\sokoban.exe --record-route out\routes\walk.route.json --save-directory out\route-record-state
.\out\dev-fast\RelWithDebInfo\sokoban.exe --replay-route out\routes\walk.route.json --performance-session out\route-before
# Rebuild the candidate, then replay the same file into a separate output root.
.\out\dev-fast\RelWithDebInfo\sokoban.exe --replay-route out\routes\walk.route.json --performance-session out\route-after
```

F10 or window close finishes recording; replay exits at its final verified
frame. Recording uses and updates its selected save normally; replay restores
the route's profile into new scratch saves. The example records into disposable
save data. Routes preserve recorded simulation deltas and check state on every
frame. See [gameplay routes](docs/performance-sessions.md#recording-and-replaying-gameplay-routes)
for bounded/scripted captures, supported controls, content identity and limits.

To collect repeated before/after measurements automatically, supply both built
executables and a saved route:

```powershell
python tools/run_performance_benchmarks.py --before-exe out\before\sokoban.exe --after-exe out\after\sokoban.exe --solution-route profiling\routes\campaign.json --solutions-directory solutions --runs 3 --warmup-runs 1 --output out\benchmarks\campaign-change
```

The runner alternates sequential before/after pairs, excludes discarded warmup
launches, verifies the route and build inputs, and writes `benchmark.md`, a
durable manifest/journal, per-run captures/logs, and a comparison showing
individual run values, ranges and MAD. Failed or interrupted runs retain their
evidence and stop the experiment. See [repeated benchmark runs](docs/performance-sessions.md#repeating-benchmarks-automatically)
for options, exit codes, cache policy and variability limits.

Compare two recorded sessions without launching the game:

```powershell
python tools/compare_performance_sessions.py --before out\profiling\session-BEFORE --after out\profiling\session-AFTER --output out\comparison
```

This writes `comparison.md` and `comparison.json`, with raw timing deltas,
per-scene/settings checks, workload and memory counters, and repeated-run
variation. Repeat `--before` and `--after` for independent captures. Incomplete or
mismatched captures produce an explicit inconclusive report; see the recording
guide for selection, thresholds and exit codes.

Performance measurements are kept out of CTest because absolute timings are
hardware, thermal, and power-state dependent. Build and run the dedicated
suite in an optimized configuration instead:

```powershell
cmake --build build --config Release --target sokoban_performance_tests
.\build\Release\sokoban_performance_tests.exe --full --output build\performance-results\Release

# Shorter iteration while changing a suspected hot path:
cmake --build build --config Release --target performance

# Full CPU, Vulkan startup/streaming, and GPU evidence A/B matrix:
.\tools\RunPerformanceSuites.ps1 -BuildDirectory build -Configuration Release
# Equivalent build target after configuration:
cmake --build build --config Release --target performance-comprehensive
```

The suite covers profiler overhead, process-memory sampling, frame-time
statistics, frame-arena versus heap allocation, opaque draw sorting and
batching, task dispatch and parallel scaling, and cold/warm plus
serial/parallel scene preparation at multiple scene sizes. Production effect
fixtures also measure mirror/witch swaps, turret muzzle/ribbon/impact bursts,
portal particles, blurred ice, gate/mirror energy, and linked-object auras,
both individually and under combined emitter pressure. Every case uses the
engine's bounded telemetry and CPU scopes, including worker-chunk scopes for
parallel workloads. It writes `performance-report.md`,
machine-readable `performance-results.json`, and a `cpu-trace.json` that opens
in Chrome tracing or Perfetto. The report ranks relative optimization
candidates such as task crossover points, cache value, and materially costly
nonlinear scene scaling; compare numeric results only on the same machine
and power state. Use `--filter scene-preparation` to isolate a group and
`--quick` for a 12-sample run. `RunPerformanceSuites.ps1 -Quick` also runs a
matched cold/warm application-startup pair plus baseline, point-light stress,
serial-scene, puzzles 39 and 60, and all six effect GPU fixtures. Debug runs
select the Puzzle Editor in the developer workspace on puzzle/effect cases and add hidden
workspace and disabled CPU-profiler controls. The startup report records construction,
first-frame, and process wall time, while its logs break out Vulkan instance,
device, swapchain, render-resource, pipeline, audio, and renderer phases. Its
`Asset startup phase (us)` logs also measure content validation, manifest and
animation catalog loading, font preparation, and runtime texture discovery.
The startup JSON retains these in `AssetPhasesMicroseconds`.
Validation, the manifest, font atlas, animation catalog and texture
discovery run on workers while SDL starts and the
window is created, so `content-wait`, `manifest-wait` and
`startup-assets-wait` report how long the main thread actually waited for
them. The Vulkan instance is created on a worker during gamepad start-up
and window creation, the loader's first call included, and device
selection does not wait for texture discovery on a GPU whose
limits exceed the texture heap ceiling; `instance` and
`texture-requirement-wait` in the device line, and `texture-catalog-wait`
in the renderer line, report what was waited for. `Window startup phases`
separates `sdl-video`, `sdl-gamepad`, `vulkan-loader` and window creation.
Discovery reads GLB JSON and compressed-texture metadata without loading mesh
or mip payloads. It keeps its catalog in `texture_catalog_cache.bin` in the
save directory and reuses it, opening no GLB, while the manifest text and
every GLB's size and modification time are unchanged; the
`Texture catalog cache:` log line says whether a launch reused it or why it
scanned. A launch with a fresh save directory always scans. The Vulkan
startup benchmark separately measures CPU decoding and upload through the
point where all requested assets are resident. Its
full mode adds render-scale, AO, translucency, frustum-culling, point-shadow,
and command-recorder A/B captures, puzzles 15, 22, 30, 39, 49, 60 and 72, and puzzle 60
water/reflections, render-scale, and 1x/8x MSAA controls. Repeated baselines
expose thermal or power-state drift. Every evidence report uses the same
ranked analyzer as the live profiler.

Puzzle captures use a fixed 1/60 s simulation step. Brief effects are retained
at a seeded visible phase so they remain present throughout warm-up and the
final 120 measured frames. Reports include complete application frame time,
frame intervals and pacing, update/UI/build costs, particle draw counts,
special-shader coverage, and a separate GPU particle phase. Screenshot
readback and encoding are excluded from the timing window. Debug evidence
also exports the application CPU trace. To measure a Debug build and its
developer-workspace controls:

```powershell
.\tools\RunPerformanceSuites.ps1 -BuildDirectory out\dev -Configuration Debug
```

The CPU suite also measures repeated editor document classification and puzzle
browser scans, plus repeated reads from the retained browser snapshot.
The browser refreshes external changes within half a second and invalidates
immediately after saves and project mutations. If `nvidia-smi` is available,
GPU cases archive clocks,
temperature, power, and throttling reasons before and after the run. Use those
snapshots and the repeated baselines to identify hardware drift.

Water rendering caches static cell features. Use `--disable-water-cell-cache`
for the procedural control;
the full performance matrix includes this comparison on puzzle 60.

Every quick and full GPU matrix also records a `vsync-disabled` control. Its
report names the presentation mode the driver actually selected, allowing a
large FIFO frame-fence wait to be separated from GPU backpressure or an
actionable synchronization stall. For an isolated comparison, pass
`--evidence-disable-vsync` with an ordinary `--evidence-output` capture.

`scene_preparation_allocations` is a standalone deterministic CTest regression:
after warm-up, serial scene preparation, parallel scene preparation, and
`TaskSystem::parallelFor` coordination must complete 64 representative runs
with zero C++ general-heap allocations. It also checks warmed gameplay,
editor, UI, input and profiler paths. Their exact allocation counts and bytes
must match independently measured standard-library bookkeeping: MSVC Debug
can allocate iterator proxies for empty vectors and short strings. These
baselines are zero in optimized builds, and additional payload allocations
fail the checks. Empty `FrameArray` collections acquire their owning storage
on first write, so unused render collections need no heap bookkeeping.
The parallel scene path uses
`TaskSystem::scopedTask`, whose callable and completion state stay on the
waiting stack instead of allocating `packaged_task`/`future` shared state;
`parallelFor` keeps its join-before-return coordination state there too.

## Shipping Package

The Windows `shipping` preset produces an optimized, editor-free x64 build.
It disables validation, tests, the ImGui workspace, and all content
editing source files; enables MSVC LTO; and emits the optimized executable's
PDB into a separate Symbols ZIP rather than the player-facing Runtime ZIP.

Before publishing a build, follow
[`packaging/ReleaseValidation.md`](packaging/ReleaseValidation.md). Its
PowerShell package gate verifies the final ZIP from a fresh extraction and
runs a bounded 240-frame smoke test with isolated diagnostics; the accompanying
Windows and GPU-driver matrix is the required human acceptance record.

For a shareable validation report from each test machine, run
`packaging/CollectReleaseValidationEvidence.ps1`; it packages the package-gate
result, GPU/driver/monitor details, Vulkan and DirectX diagnostics, hashes,
log tail, and your manual-checklist answers into one ZIP.

```powershell
cmake --preset shipping
cmake --build --preset shipping
cpack --preset shipping
```

The two ZIPs must be published together with matching version/build metadata:
give players only the `-Runtime.zip` archive and retain the `-Symbols.zip`
archive for crash-dump symbolication. The shipping preset is intentionally
MSVC-only because PDB separation is part of its output contract.

To give people a selection of levels to try and collect their opinions, make a
demo instead: `tools/build_demo.ps1`. See [docs/demo.md](docs/demo.md).

Windows builds embed a version resource, a per-monitor-DPI manifest, and the
temporary navy-and-gold `S` application icon from `resources/Sokoban.ico`.
The icon has a checked-in generator (`tools/GenerateWindowsIcon.ps1`) and SVG
source so it can be replaced deliberately rather than being a machine-local
asset. Update `SOKOBAN_APP_PUBLISHER` before publishing under a real company
or legal identity.

To create the normal per-user Windows installer, install Inno Setup 6 and run:

```powershell
cmake --preset shipping-installer
cmake --build --preset shipping-installer
```

This produces `out/shipping-installer/installer/Sokoban3D-<version>-Windows-x64-Setup.exe`.
It stages CMake's `Runtime` component first, deliberately excluding the PDB
symbols package. The installer supports upgrades and uninstalls without
administrator privileges.

The exact installer validation and evidence-collection commands are documented
in [`packaging/ReleaseValidation.md`](packaging/ReleaseValidation.md#installer-workflow).

For a public release, use a code-signing certificate in the current user's
Windows certificate store. Keep its SHA-1 thumbprint in the release environment
instead of source control; Inno Setup 6 and the Windows SDK's `signtool.exe`
must be installed:

```powershell
$env:SOKOBAN_SIGNING_CERTIFICATE_THUMBPRINT = "YOUR_CERTIFICATE_THUMBPRINT"
cmake --preset shipping-signed
cmake --build --preset shipping-signed
```

The signed preset signs and verifies the game executable before staging, then
signs and verifies the final installer with SHA-256 and an RFC 3161 timestamp.
It fails rather than emitting an unsigned artifact when the certificate or
signing tools are unavailable.

## Languages

**Options → Language** lists "System default", English and every language
the package ships. System default follows the operating system's preferred
languages and falls back to English. The choice is saved with the other
settings.

Text the game shows is registered in `src/engine/text/*.def`:

```cpp
SOKOBAN_TEXT(SlotEmpty, "Empty")
SOKOBAN_TEXT(SlotDeleteQuestion, "Delete slot {slot}?")
SOKOBAN_TEXT_PLURAL(SlotPuzzlesSolved, "{count} puzzle solved", "{count} puzzles solved")
```

and read where it is drawn:

```cpp
tr(ShellText::SlotEmpty)
trf(ShellText::SlotDeleteQuestion, { { "slot", slot + 1 } })
trn(ShellText::SlotPuzzlesSolved, solved)
```

A label rebuilt every frame formats into a `TextBuffer` instead of `trf`,
because the menus may not allocate. Control, hero and tile names are not
repeated in a `.def` file: they come from `InputActions.def`, the hero
roster and the tile table. `HANDOFF.md` has the rules.

A language is one file, `assets/localization/<tag>.json`:

```json
{
  "format": 1,
  "language": "pt-BR",
  "name": "Português (Brasil)",
  "strings": {
    "Shell": {
      "SlotEmpty": "Vazio",
      "SlotDeleteQuestion": "Excluir o espaço {slot}?",
      "SlotPuzzlesSolved": { "one": "{count} puzzle resolvido", "other": "{count} puzzles resolvidos" }
    }
  },
  "campaign": {
    "You can move into a rock to push them.": "Você pode andar contra uma pedra para empurrá-la."
  }
}
```

`strings` holds registered text by domain and key. `campaign` is optional
and holds lectern text, which is authored in the Maker and has no key: each
entry maps the text exactly as written to its translation. A lectern whose
text is not listed reads as written.

To add one:

1. Write every key with its English to start from:
   `sokoban_content_tool --language-template en.json`.
2. Translate it, keep each `{placeholder}` and `<!action!>` tag as written,
   and save it as `assets/localization/<tag>.json`. An entry you leave out
   shows in English.
3. Add the tag to `config::shippedLanguages` in
   `src/engine/LocalizationConfig.hpp`.
4. If the script is not Latin, Greek, Cyrillic, Arabic, Hebrew or
   Devanagari, add a licensed font for it to the UI fallback fonts.

Content staging checks every shipped language against the registry and fails
the build on a key that no longer exists or a placeholder that does not
match. The `localization` test does the same for the files in the source
tree.

Developer builds add a pseudo-language to the list: accented English, padded
by a third, in brackets. Anything on screen without brackets is text that
has not been converted, and anything cut off needs more room.

The Maker's text is registered the same way, in `Maker.def`, `MakerHelp.def`
(the help overlay) and `MakerGuide.def` (the tile guide). A sentence with a
name or a number in it is one row with placeholders, never pieces joined in
code, so a translator can put the words in their own order.

## Crash and Log Diagnostics

At startup, the game opens its diagnostic log next to the player profile
directory. `log.txt` is capped at 2 MiB and retains the five newest prior
sessions as `log.txt.1` through `log.txt.5`, preventing a long-lived install
from consuming unbounded disk space. Each session begins with the game version.

On Windows, both unhandled crashes and fatal exceptions caught during startup
or the game loop produce a local minidump in `crashes/`. The fatal dialog names
the available log and dump paths and asks players to include them in a support
report. The dump is intentionally kept out of the install folder; its matching
PDB belongs in the separately retained Symbols ZIP.

## Puzzle Format

Each campaign puzzle lives in `campaign/puzzles/puzzle<ID>.scr`. A sibling
`puzzle<ID>.json` can give it a display name and soundtrack. Overworld screens live in
`campaign/overworld/`. Both kinds of board use text `.scr` files containing
sequential `@layer N` sections.
`@character` selects the hero for generic player starts (`C`) and defaults
to Paladin. Its values are `lorekeeper`, `paladin`, `knight`, `thief`,
`witch`, `bard`, `cleric`, `ranger`, `druid`, and `engineer`. The reader
also accepts `rogue` for Paladin and `crystal-druid` for Druid.
In older boards that used `@character druid` for the pulling
Thief, change that line to `@character thief`. The board format has no
version marker to distinguish the old spelling from today's Druid.
An `@ranger {"cell":[x,y,z]}` record turns a `C` tile
into an explicit Ranger start. Add `"wardrobe":true` to target a wardrobe
placeholder (`0`) at that cell. Use `@druid` with the same fields for Druid.
An optional `@water N` directive makes Air on that layer resolve to Water and
extends the water beyond the authored board without expanding camera bounds.
An optional `@waterlook {"clarity":0.6,"color":[0.1,0.42,0.4],"depth":0.8}`
directive gives the board's water its own look. Clarity ranges from 0.05 to
0.95 and is how much of the bed shows through; color is the surface's red,
green and blue, each from 0 to 1. Depth is how soon the light is gone on its
way down, from 0 to 1, and may be left out for the usual 0.6. Boards without it use the game's own water. Change it under
**Level → Water** in Maker, which appears once the board has water.
An optional `@weather {"clear":0.35,"direction":20,"intensity":0.45,"kind":"rain","wind":0.2}`
record gives the board its weather. The kind is `rain`, `storm`, `sun shower`,
`snow`, `blizzard`, `aurora`, `leaves`, `petals`, `gusts`, `sandstorm`, `heat`,
`ash`, `fog`, `fireflies`, or `sun breaks`, and is the only field that must be
there; the others have a usual value for each kind. Boards without the record
have clear weather. Change it under **Level → Weather** in Maker; see
[Weather](docs/stylized-rendering.md#weather).
An optional `@camera {"pitch":45,"yaw":90}` directive sets the board's camera
angles in degrees. Pitch ranges from 0 (straight down) to 89, and yaw from
-180 to 180, rotating the +Y viewpoint toward +X. Boards without it use the
default 30-degree pitch and zero yaw. The puzzle editor's **Camera** panel
provides **Tilt**, **Rotation**, and **Reset Camera To Default** controls; changes
preview immediately and are saved with the board. Gameplay, draft play, and
puzzle previews use the authored angles, and the top-down control temporarily
sets pitch to zero before returning to the authored tilt.
An optional `@zoom {"cell":[3,3,1],"size":[9,5,2]}` directive fixes the size a
puzzle is framed at. The camera fits that box of cells, given by its first cell
and its width, height and depth, whatever else is on the board, so ground,
walls and scenery can surround the puzzle without zooming it out. An optional
`"scale"` from 0.1 to 10 grows the framed width and height around the middle of
the box. Boards without the directive are framed automatically: the camera fits
everything on the board except air and water. The overworld has its own camera
and ignores it. In Maker, see [Zoom size](#zoom-size-in-maker); in the puzzle
editor, use **Fixed Zoom** and **Zoom Size** in the **Camera** panel.
An optional `@level {"islands":"snow","type":"floating"}` record says what is
behind a board. Its type is `floating`, in the sky, or `grounded`, over one flat
color. Its islands are the biome of the islands that float in that sky:
`woodland`, `meadow`, `autumn`, `highland`, `snow`, `frozen`, `desert`,
`canyon`, `volcanic`, `beach`, `jungle`, `bog`, or `marble`. Boards without the
record are floating among woodland islands. Change both under **Level → Level
type** and **Level → Islands** in Maker; see
[Level types](docs/stylized-rendering.md#level-types) and
[Island biomes](docs/stylized-rendering.md#island-biomes).
An optional `@lighting {"azimuth":-122.5,"tilt":52,"mood":"golden-hour"}`
record sets the sun direction and lighting mood for a puzzle or overworld screen. Azimuth ranges
from -180 to 180 degrees around the board. Tilt ranges from -90 to 90 degrees,
with zero directly overhead. Mood accepts `daylight`, `golden-hour`, `overcast`,
or `moonlight`. Open **Level → Lighting** in Maker or **Lighting**
in the ImGui puzzle editor to preview changes on the board. Reset the lighting
to remove the record and use the current presentation lighting again.

Both editors let you start from a preset or saved mood and adjust the sun and
ambient colors and intensities, atmosphere color, sky tint, and ground fog.
**Ground fog** ranges from clear at zero to dense haze at maximum. It has its
own RGB color and catches light and shadows near the board. Moods saved before
the fog color control use their atmosphere color as the starting tint.
Saving applies the named mood to the current board and adds it to
your local mood library.
Updating a saved mood changes the palette on every board using that name,
including boards saved before the update. Each keeps its own sun
azimuth and tilt. Each board also carries a fallback palette in its
`@lighting` record for use when its named mood is absent from the local library.

Any number of `@decoration` directives may reference manifest model names and
provide authored transforms. Each Gate tile has an accompanying `@gate`
directive that identifies its cell, the pressure plates, buttons or levers that drive it, and its
RGB color. Each Rotator tile likewise has an `@rotator` directive with the
same fields. Each Elevator has an `@elevator` record with its starting
`cell`, two `levels` and an optional display `color`. A `@plate` directive records
a plate authored beneath something already standing on it, a gate or water (see Plates below).
A `@objectlink {"cell":[x,y,z],"color":[r,g,b]}` directive gives a rock,
ice block, or turret a linked-object color. Movable objects of the same color
repeat one another's successful moves when their own destination is available.
On the start of a hero it joins heroes instead: those of one color, who must all be of
the same kind, take every step together from the start, as copies from a magic mirror do. Each
stays where it is when its own way is blocked, and two that meet on a tile become one.
A group holds either heroes or objects. In the Maker, heroes are joined with the Connect tool.
Portals come in four edge types: North (`O`), East (`o`), South (`p`),
and West (`q`). Each uses `@portal {"cell":[x,y,z],"color":[r,g,b]}` metadata.
Exactly two entrances with the same 8-bit RGB color on one board form a pair;
other group sizes stay inactive. An upright elongated oval marks the tile's
cardinal edge, with animated light rings around a dark cool-purple center.
A soft horizontal glow fades into the owning tile, carrying tiny scattered
points of light that are densest near the center. The rings and glow use the
pair's color. Seen from the back, which leads nowhere, a portal is an empty
hoop in a duller tint of that color, and the board shows through it.
Units can stand on or enter that tile normally.
Only moving outward through its portal edge transports a unit, emerging into
the paired portal's owning tile from its edge. Crossing from the back is an
ordinary move. Direction rotates to point away from the exit edge, preserving
incoming slide or conveyor momentum. The exit tile must be free.
Portals can connect different layers and transport pushed units; turret,
mirror and witch rays follow the same front-edge geometry. Their colors are
independent of linked-object and pressure-plate groups of the same color.
Units can be authored on a portal with `@plate` metadata. The portal brush
uses the active Link Color and the existing color tools in every orientation.
A playable example is [portals.scr](docs/examples/portals.scr).

The **Fence** brush places a two-way barrier along one edge of a cell.
An `@fence {"cell":[2,2,1],"edge":"east"}` record before `@layer 0`
blocks the crossing between (2,2,1) and (3,2,1). Use `north`, `east`,
`south` or `west` on the character's layer. Several edges can share the
same cell, including one with a start, an End or a pressure plate. Record
a shared edge only once. A hero, an enemy, a crystal or a turret can go through
a fence, by itself or pushed, when green light reaches the cells on both sides.
Rocks and other objects cannot. Beams, mirror reflections and teleportation pass through. In
[edge_fences.scr](docs/examples/edge_fences.scr), step west through the
green-lit fence onto the goal, or activate the mirror and step north
through the fence on the reflected beam.

Choose **Terrain → Crumbling Floor** in Maker and paint on the ground layer.
The platform holds until a hero, enemy, or movable object leaves it.
It breaks even if something takes its place in the same step. Push a rock
off the platform and your hero can fall through the gap. Undo the step or
restart to restore the platform. In [crumbling_floor.scr](docs/examples/crumbling_floor.scr),
walk right five times to cross the bridge and reach the goal. Each platform
uses a `.` in the floor grid and a record such as
`@crumble {"cell":[2,1,0]}` before `@layer 0`.

An optional `@tilerotation {"cell":[x,y,z],"quarterTurns":1}` directive
stores a tile's additional clockwise appearance rotation before `@layer 0`.
Use 1, 2 or 3 quarter turns; omit zero. Directional devices retain their
existing grid symbols for gameplay direction. Rotation applies to the
occupant when a cell also has a covered plate. Connected ground and cliffs
constrain the visible rotation to orientations that preserve their joins.

A `@linkcolor {"cell":[x,y,z],"color":[r,g,b]}` directive lets the editor
save the color of a pressure plate, button or lever that drives nothing yet (see Link
Colors under Puzzle Editor). Gameplay ignores it and reads links only from the
explicit `plates` arrays. Metadata must appear before `@layer 0`.

```text
@character paladin
@water 0
@gate {"cell":[4,1,1],"plates":[[1,1,1],[2,1,1]],"color":[1.0,0.72,0.12]}
@rotator {"cell":[3,1,1],"plates":[[2,1,1]],"color":[0.24,0.62,0.92]}
@elevator {"cell":[5,2,1],"color":[0.38,0.8,0.44],"levels":[1,3]}
@objectlink {"cell":[2,2,1],"color":[0.2,0.4,1.0]}
@plate {"cell":[3,1,1],"tile":"Rotator Clockwise"}
@decoration {"model":"Tree","position":[4.5,2.5,1.0],"rotation":[0.0,0.0,30.0],"scale":[1.0,1.0,1.25]}
@decoration {"light":{"castsShadows":true,"color":[1.0,0.55,0.2],"intensity":3.0,"offset":[0.0,0.0,1.2],"range":6.0,"shadowBias":0.004,"shadowOpacity":0.9},"model":"Lantern","position":[2.5,1.5,1.0],"rotation":[0.0,0.0,0.0],"scale":[1.0,1.0,1.0]}

@layer 0
......
......
......

@layer 1
######
#PP1G#
#CR  #
```

Common tile symbols:

| Symbol | Tile | Symbol | Tile |
| --- | --- | --- | --- |
| space | Air | `.` | Ground |
| `A F S V X Y Z a c` | Ground rock versions 02–10 | | |
| `u` | Cliff Wall (style 01) | `x` | Cliff Wall (style 02) |
| `#` | Wall | `C` | Player |
| `Q K U H B` | Paladin / Knight / Thief / Witch / Bard starts | | |
| `R` | Rock | `P` | Pressure plate |
| `\` | Round rock | | |
| `b y z ~` | Pulse buttons at north/east/south/west edges | `J` | Lock plate |
| `% & [ ]` | Toggle levers at north/east/south/west edges | | |
| `G` | Gate | `E` | End |
| `)` | Rotator (clockwise) | `(` | Rotator (counter-clockwise) |
| `=` | Elevator platform | | |
| `I` | Ice | `L` | Ladder |
| `W` | Legacy explicit water | | |
| `$` | Lily pad | `' " ,` and backtick | Water streams (up, right, down, left) |
| `^ v > <` | Conveyors | `1 2 3 4` | Magic mirror orientations; a plain or vertical mirror adds an `@mirror` record |
| `N` | Enemy | `D` | Placeholder for the `@piston` or `@powerup` record of its cell |
| `t j T l` | Lecterns facing north/east/south/west | `M` | Minecart |
| `g` | Minecart gate | `! _` | Rail stops (north/south, east/west) |
| `O o p q` | Portals (north, east, south, west) | | |
| `n e s w` | Turrets facing north/east/south/west | | |
| `{ } : ;` | Robots initially moving north/east/south/west | | |

`D` used to be a decorative block, which the camera did not frame. A `D` without
a record of its own is read as ground, and the board gets a `@zoom` that keeps
the framing it had. New water layouts should use `@water N`; `W` remains
supported for older boards.

The ImGui puzzle editor's **Water Tiles** palette contains **Lily Pad** and
**Water Stream** brushes. Click existing water to place either: streams paint
the water cell and lily pads float directly above it. Placement previews and
clicks reject land, dry air, and obstructed pad positions. Drag to paint a
stream, and press `R` to rotate its exit direction. With a locked layer,
streams require the water layer and pads require the layer immediately above.

Lily pads float level with the shore. Heroes step onto and off them, and push
things onto, across and off them. Nobody pushes the pad itself: currents, wakes
and stones that land on it move it, with everything on it, and it never leaves
the water. In the editor, place what stands on a pad on the layer above it; it
comes down onto the pad when the level starts. Paint
**Water Stream** on the water layer and press `R` to rotate its exit direction.
Streams automatically curve when a neighboring stream feeds in from either
side, supporting all four corners in both directions. At junctions with
multiple incoming directions the stream keeps its authored straight exit.
Streams carry floating pads at 0.8 seconds a tile, stop when the pad
or a rider is blocked, and leave ordinary water's sinking rules intact.
A pushed or drifting pad caught by a stream follows the current from that tile.
The current's moving foam strokes and wavelets blend into the surrounding water shader;
pad leaves and their riders gently bob together. Undo and checkpoints retain
the pad and rider state through the normal movement system.
Open [water-streams.scr](docs/examples/water-streams.scr) for a ride between
two docks and examples of all four stream directions. The reproducible leaf
model is generated by `tools/make_lily_pad_model.py`.
The [curved-stream gallery](docs/examples/water-stream-curves.scr) shows all
four clockwise and counterclockwise corners.

A **Tree** is a living block that nothing moves. A hero can stand on it, it needs
nothing under it, light passes through it, and pink light does not take it anywhere. A
tree with no ground right under it sends roots down to the ground, through grates and
around whoever stands there. Roots close the four sides of every cell they go through as
fences do: nobody and nothing gets in or out there, no blow lands across them, and light and sight
still pass. Up and down stay open. They are there for as long as the tree is. A Druid
who walks against roots, from inside or outside, turns the tree above into a crystal. A
Druid turns a tree into a crystal, and a crystal that was never a unit into a
tree. The Druid changes only what is right in front, on the same level, so a crystal
that is falling can be changed as it comes past, and the tree stays there in the air as a step. The board has a `D` in its
cell and a record `@tree {"cell":[x,y,z]}`.

A crystal that fills water is a raft for a Bard: when the Bard moves, it floats on
to the next water tile with everything that stands on it. See
[Heroes](#heroes).

Choose **Round Rock** from the editor's **Paint** palette to place a rounded,
irregular boulder. On ground it moves like an ordinary rock. Pushing one onto
open water starts a straight skip that continues until it reaches land or an
obstacle. It stops on the first land tile; if blocked over water, it sinks in
its last free water tile and becomes a stepping stone. Small impact rings
expand and fade behind each skip.
Sunken rocks sit mostly below the continuous water surface, leaving a small
cap visible. Heroes can still walk across them at the usual ground height, and
whatever comes down onto one, from a ledge or because it stood on it, comes to
rest at that height too.
Shoreline waves gather around exposed object edges with the same animated
foam used along land borders.

A round rock that meets a lily pad boards it and carries the pad along in the
same direction at 0.8 seconds a tile. The pad stops in the last
water tile before shore or when blocked, with the rock staying aboard.
A skipping rock also pushes a pad in an
adjacent tile sideways, away from the rock's path. The pad drifts perpendicular
to the skip at the same slow pad speed, stopping before shore or an obstacle. The
[round-rock gallery](docs/examples/round-rock.scr) has four rocks arranged
from top to bottom for shore landing, blocked sinking, a lily pad ride, and a
sideways wake. Push each east from the left bank; Undo and Restart let you
repeat an experiment.

A closed Gate is a solid block that fills its whole tile: it blocks every
entity and sightline, and units can stand on top of it, so a Gate on a floor
layer works as a bridge or trapdoor. It normally opens while every source listed
in its `plates` array is active: pressure plates respond to living players,
movable objects or enemies, buttons supply pulses, and levers supply their
persistent on state. A Gate with no linked sources stays closed unless it is
painted red and unlocked by a hero in red light. An optional
`"startOpen":true` in its `@gate` record inverts it: open while its plates are
not all active, closed while they are (an unlinked start-open Gate is always
open). Set it with the Start Open checkbox under Gates in the puzzle editor's
Tiles palette, where such gates are drawn faded. An open Gate is empty space:
units pass through it and fall through it. An open Gate with water beside it,
directly or through neighbouring Gates, fills with that water: heroes drown in
it, and a rock that sinks there makes a way across until the Gate closes. When a Gate opens, the column of
units resting on top of it drops at once (bottom first), and can land on
further plates, or fall out of the board where there is nothing below. A Gate that closes destroys whatever is in its cell: a hero, an
enemy, or any object, including one that sank into its water. Nothing but the
extended head of a piston holds a Gate open. With `"lifts":true` in its record,
or **When It Closes > Lifts What Is In It** in Maker, a Gate comes up out of the floor instead: it
raises what is in its cell, and all that stands on that, onto its top. Pink light
that shone into the open Gate takes what it raises along, as it does on an elevator. Without
room above it destroys as any other Gate does.

A Gate can cover an End, which needs a `@plate` record for the End under the
Gate. Heroes get to it only while the Gate is open, so no corridor is needed in front of a
goal. A Gate that shuts on a hero there is no win: the heroes have to be on their Ends and stay there
alive once everything that moves has come to rest. On a board that never rests, such as one with
a robot, the game looks 30 seconds ahead (`GameplayLoop::wins`).
The level tool draws both with two marks for one cell, see
[the level tools](docs/level-tools.md).
The gate and its linked plates share
the configured color in the game. Links are authored with link colors in the
puzzle editor (see Link Colors under Puzzle Editor).

Linked rocks, ice blocks, and turrets use their 8-bit RGB link color as a
group identity. Whenever one moves for any reason, each other object of that
color attempts the same one-cell direction; a partner whose destination is
blocked simply stays put and does not cancel the original move. Adjacent
partners are resolved front-to-back so a whole row can advance. Each linked
object is surrounded by a translucent, animated smoky aura made from a
slightly enlarged copy of its own model and tinted with the group color.
Identical colors in separately authored overworld screens remain separate
groups after those screens are composed.

A Rotator is a cogwheel floor plate that units can stand on. Each time every
source in its `plates` array becomes active (the same rule as a
Gate), it turns the living unit standing on it a quarter turn: clockwise for
`)`, counter-clockwise for `(`. It fires once per press; staying on the plate
does nothing more, and a plate already pressed when a step begins does not
fire it. Heroes, rocks, ice blocks, turrets and enemies can all be turned. A
turned turret fires along its new direction, immediately shooting any hero,
enemy or turret already standing in that line. A turned enemy keeps
that turn only until the board next changes, then goes back to facing the
nearest hero. A Rotator with no linked
sources never turns. The plate, its icon (a darker shade of the same color) and
its linked sources share the configured color; a pressure plate linked
to both a Gate and a Rotator shows the Gate's color. The plate models are
generated by `tools/make_rotator_models.py`.

A Lock Plate (`J`) holds any living unit standing on it in place, including
heroes, rocks, ice, mirrors, turrets and enemies. Units may enter it or start
on it using `@plate` stacking. It prevents walking, slides, pushes, pulls,
linked movement and teleportation while enabled. The editor links it to all
pressure plates, buttons and levers of its color and provides a **Start Enabled** toggle. With
the toggle off, activating every linked source enables the lock; with it on,
activating them disables the lock. Without links it keeps its start state.
Its board record is `@lockplate` with `cell`, `plates`, `color`, and optional
`startEnabled: true`. The rounded-square plate and padlock model is generated by
`tools/make_lock_plate_model.py`; disabled locks appear dimmed in gameplay.

An **Elevator** connects two stops in the same column. Stand on the platform and
press **Activate** to ride to the other stop. A hero who walks into the stop that
the platform has left calls it: the platform comes first, and the hero steps on in the
same move. To pass through a shaft on a floor or over the platform is an ordinary step.
The lift carries the whole stack of riders. A blocked shaft prevents travel.
Buttons, levers and pressure plates do not control elevators.

In [automatic_elevator.scr](docs/examples/automatic_elevator.scr), walk
east to call the platform down and step on it, press **Activate** to ride up, then
walk east to the goal.

In Maker, paint **Elevator** on the layer where the hero stands, just like
a pressure plate. The platform can sit on a floor or over an open shaft.
Right-click the platform to open **Tile Properties**. Use **−** or **+** under
**Other stop** to change its destination, or choose **Set Other Stop**,
click a layer on the shaft or side view and choose **Apply**. The starting
stop stays on the painted layer. Maker counts layers from 1. The puzzle file
counts from 0. The two distinct heights in `levels` must include the starting
layer.

Maker converts older switch-operated lifts when loading a draft. Extra
destinations become separate two-stop lifts near the original shaft.
The old switches stay on the board. Saving writes the converted layout.

Pressure plates, elevators, buttons, levers, rotators, lock plates, portals, rail stops and Ends use
the Plate tile property (`TileProperty::Plate`) to support authored occupants.
A board can start with something already on a plate. The layer grid holds the
occupant and a `@plate {"cell":[x,y,z],"tile":"<plate name>"}` line records the
plate beneath it. Use the display name from `src/engine/TileTypes.hpp`, such as
`Pressure`, `End`, `Button North`, `Button East`, `Button South`, `Button West`,
`Lever North`, `Lever East`, `Lever South`, `Lever West`,
`Lock Plate`, `Rotator Clockwise`, `Portal North`
or `Rail Stop East-West`. In the example above, a mirror starts on the
Rotator. A `Pressure` plate can also lie under water, where whatever sinks onto
it presses it. In the editor, painting a unit or mirror onto a plate, or a plate under
a unit or mirror, stacks the two; erasing lifts the occupant off and leaves the
plate; any other tile replaces the whole stack. Units and mirrors can also be
moved onto an unoccupied plate.

Minecart Gates use `g` in board grids. Paint one onto any rail piece to keep
the track underneath, or paint the rail beneath an existing gate. The editor
saves that rail in an `@plate` record. The striped horizontal barrier aligns
with the track and lifts as a cart passes, closing once it clears. A cart can
pass in either direction whatever it carries, or empty; nothing gets through on
foot or by being pushed.
A cart parked inside a gate holds it open until it departs. Gates need no
pressure links, and removing one leaves its rail in place.

There are two kinds of mirror. Both are pushable units facing one corner of
their cell, both turn a beam of light between the two sides they face, both
are turned by a Rotator, and both press a pressure plate while standing on
it. The front of either also turns the fire of a turret, the sight of a Witch and
the reflection of another mirror. They differ in what Activate does. The **Magic Mirror**, in an ornate
silver frame around glass that glows in bands of color, reflects organic
units when a hero activates it. The plain **Mirror** has a wooden frame around flat pale glass, and
Activate does nothing to it. The back of a mirror of either kind is in the way
like a rock. A mirror that sinks still turns the light that shines through the water,
and a Magic Mirror there still reflects what lies in the water with it. A mirror only takes what
it sees: whoever stands on top of that stays behind and falls. A level mirror, one that
looks to two sides, never holds a hero: it breaks under them, and they come down in its place. In water
they drown there, which is the one death that a hero can walk to, and an enemy breaks it there too. On land
enemies stand on it. A vertical mirror, see below, holds heroes and enemies, on land and in water. Crystals
and rocks stand on any mirror on land, and break any that lies in water.

The **Crystal Magic Mirror** has a frame of orange crystal and is a magic mirror
that is organic as well. Other magic mirrors reflect it when they see its back, and turn
it as its image. Into its glass they see nobody, so two that face each other do nothing.
Light has its power on it when it ends at its back: orange doubles its
step and green lets it into the rock behind it. Light that its glass turns does nothing to
it. The Bard moves it too.

Each kind also comes as a **vertical mirror**, an open cube with a slanted
pane: Mirror Up, Mirror Down, Magic Mirror Up and Magic Mirror Down. One of its
faces looks to a side and the other straight up or straight down, and in all
else it is a mirror of its kind. Rotate chooses the side. A magic reflection up
or down needs a way through the floors between, which only a **Grate Floor**
or a hole gives: ground, crumbling floor and elevator platforms stop it. A unit that
arrives where there is no floor falls to whatever is below. That can be the
top of the mirror, which holds them.
What stands on a unit that a mirror takes away stays behind and falls. The ghost shows
where the mirror puts a unit and how it lies there, before it falls. The unit comes out the
same way, on its side, and then gets up. It can be told to walk meanwhile.

A grate is a thin sheet of bars at the top of its cell. Units walk on it as on ground,
and one unit has room in the cell below the bars: it walks or is pushed in from the
side, falls through the open bottom, or arrives there out of a mirror. The bars stop
everything that moves up or down, whatever moves it: falls (also long ones in orange
light), gates that lift, pistons and elevators. No blow lands through them, and what
stands on them is not carried by the unit below. Light, reflections and roots pass, and
green light along the way lets a unit through as it does through ground. In
[vertical_mirrors.scr](docs/examples/vertical_mirrors.scr), step right once,
activate the mirror to arrive on the grate above it, and walk right to the goal.

Characters (heroes and enemies), Crystal, Skipping Crystal, Crystal Beam Emitters,
Crystal Magic Mirrors and turrets are organic;
organic-only effects share this classification: magic mirrors, beam powers and
turret fire. Magic mirrors
reflect only organic units from their current position. Other objects can block their
rays. Every magic mirror that sees a unit reflects it, so with two mirrors one crystal
becomes two, and a hero gets a copy for each. Of the units on its two sides a
mirror takes the nearest. Two that are equally near conflict, and nothing is
reflected. A reflection that meets the front of another mirror goes on round the corner. A gate
lets one through only when it is open before the swap, and not when the swap itself would open it. Images of
one unit that meet in a cell are one unit. A turret is turned as its image is,
and so is a hero's facing. Red rays mark conflicts and other invalid reflections,
including blocked sightlines and destinations. A mirror on a Rotator is turned
by it, changing the corners it reflects between. A mirror presses a pressure
plate while standing on it. Pushing a mirror off an
End exposes it for a hero, and that End counts towards completion.

A puzzle is complete when every living hero stands on an End and every End
holds a hero. Pressure plates control devices. A puzzle
with more Ends than heroes therefore needs mirror copies of a hero to finish;
a rock on an End does not count.
An End placed on top of a movable block travels with that block, including
when a piston pushes it. An End underneath a block stays on the floor.

Beam emitters are pushable movables that cast a beam of light along their
facing, on the layer they stand on. Like a turret, an emitter is turned by a
Rotator and carried by elevators and minecarts, and its beam follows at once:
a beam is never stored, only traced from the board as it stands. The wooden
housing narrows toward the lens. Sparks spray from that end and streaks
and motes travel away from it. Small glass windows show the beam color
from the sides and back. What a beam meets decides what happens to it:

- Terrain (ground, walls and cliffs), trees and organic units (heroes, enemies,
  crystals and turrets) do not stop it.
- A mirror, plain or magic, turns a beam that enters one of the two sides it
  faces out through the other, and stops one that hits its back. A beam and
  Activate's reflection use the same two sides of a magic mirror. A vertical
  mirror sends the beam up or down through the layers.
- A portal's front carries it to the paired portal, as it carries a turret's
  fire.
- Every other unit (rocks, ice, robots, lily pads and other emitters)
  and every other solid thing (a closed gate, a minecart or its gate, a
  lectern) stops it at its near face. Light passes over elevator platforms, and
  one stops light that comes from straight above or below.

A Crystal Beam Emitter has an amber crystal rim and bezel. It is organic. The
Bard moves it, magic mirrors reflect it and turn it as its image, other beams pass
through it, and their light acts on it. Its own light never does: a beam that comes
back to its emitter ends there. In everything else it is a crystal that shines. A
Druid turns it into a tree, which is dark, and back into the same emitter.

All beams on a board share gem-receiver power. They are on while the board has
at least one Gem Receiver and every one holds a Gem, and switch off as soon as
any receiver is empty. Without a receiver they stay off. Only a living gem in the
receiver's own cell activates it; characters, rocks and organic crystals do
not. Gems are pushable, non-organic blue gemstones. They stop beams and turret
sightlines, cannot be reflected by magic mirrors, and are not broken by Yellow
power. Receivers are walkable surface tiles and can be authored under gems or
other occupants. Push a gem out to switch the beams off again; undo restores
the previous power state. A playable example is
[gem_beams.scr](docs/examples/gem_beams.scr).

The Engineer has zero pushing power and can walk through gems. While standing
on a gem, press **Pick up / place gem** (`V` or right trigger by default) to
pick it up. The Engineer can carry any number of gems. Stand on an empty Gem
Receiver and press the same button to place the most recently collected gem.
Carried gems do not power receivers or block beams. Pickup and placement are
separate from Activate, and can be rebound under Options > Controls. **Preview puzzle**
defaults to `B` to leave `V` for gem handling.

The Engineer changes facing only by walking in the new direction. A movement
attempt against a wall or an immovable block leaves its facing unchanged.
Choose **Engineer** or **Wardrobe > Engineer** in either editor, or use
`@character engineer` for a generic player start. See
[engineer.scr](docs/examples/engineer.scr) for two gems and two empty receivers.

Every character can collect multiple powerups by walking over them.
**Activate** (`Space` or the controller's south button by default) uses all
of a hero's powerups together. Each uses the board as it was when you pressed
the button. A blocked push doesn't prevent a rotation, and undo reverses the
whole activation in one step.

**Rotator** turns every emitter whose beam reaches the hero to face the
direction the hero is facing. This works for every beam color, including
light redirected through mirrors and portals. The emitter and everything
stacked on it turn together. A beam that crosses itself still turns its
emitter only once.

**Prism** changes the color of the emitter on the tile in front of the hero: red
to green, green to yellow, yellow to orange and orange to red. Blue and pink-purple
ones stay as they are.

**Force Push** launches the adjacent movable or hero that the hero faces. The hero
stays in place, and the target jumps forward to the first cell where it can land,
passing over walls and other invalid cells. If another movable or hero occupies that
landing cell, it is Force Pushed first, so a line of blocks can jump together.
What stands on the target stays where it is and falls. An enemy is in the way.
A push with no valid destination leaves the entire chain unchanged.

Heroes keep their powerups through wardrobe changes and mirror copies for
the rest of the puzzle. Undoing a pickup puts it back on the floor. Restart
restores the original pickups. Choose **Rotator**, **Force Push** or **Prism** in the
Maker's Powerups palette, or place `@powerup {"cell":[x,y,z],"type":"rotator"}`,
or the same with `"force-push"` or `"prism"`, over a `D` grid cell or
under a hero or object.

In [rotator.scr](docs/examples/rotator.scr), walk right three times, down
once, then right into the crossing beams. Press **Activate** to launch the
blue emitter over the wall and turn both emitters to the right.
Follow the cleared passage down to the green beam and walk through the wall.
[force_push.scr](docs/examples/force_push.scr) shows a two-rock chain.

Everything organic standing in a beam has that color's power: heroes, enemies,
Crystals, Skipping Crystals, Crystal Magic Mirrors and turrets, including a unit a Druid turned into a
crystal. It has it whether it moves itself or something moves it: a push, a
pull, a bard's pulse, a robot, a piston, a linked object or a Force Push. Rocks,
ice, mirrors, gems and every other object move the same in any light. What a
lit unit carries goes where it goes, and uses no light of its own on the way.
Slides, belts and falls use green, orange and pink light only. A lamp that shines straight
up lights every unit above it, through floors and all.

In a green beam a hero may walk through terrain and fences as long as each
step starts and ends in green light. This works along a direct beam, along
a stretch a mirror has turned, or across to another green beam where two
cross. A beam changes nothing about how terrain is drawn: it shows
faintly over the rock it is inside, and a hero in there is hidden by the
rock, marked by the cloud the light raises round it. A crystal,
an enemy, a turret or another hero that is pushed goes into the wall in the
same way; a rock still meets it. A Witch standing in there can swap places with
a rock or any other object, which is then stuck: nothing moves it out of the
terrain again, with or without the light, and it stops the beam like any rock.
If the light leaves terrain while an organic unit is inside it (a rock pushed across the beam, an emitter or a
mirror moved or turned), the unit lives and is stuck there: nothing moves it until
green light shines on it again. A gate that closes on a unit still kills it.

Each orange beam lighting a hero doubles that hero's step distance: one
beam gives two tiles, two give four, three give eight, and so on. A step
checks only its origin and destination, ignoring terrain, units, hazards
and devices between them. The ordinary destination rules still apply,
including pushing a rock there when the hero has enough pushing power.
A leap may end over water, and orange light holds heroes, enemies, crystals and turrets up
there for as long as it shines. It does not hold anything over a gap or a hole. Leaving the
orange light restores the ordinary one-tile step. Orange and
green powers combine when both colors light the hero.

A crystal, an enemy, a turret or a shoved hero goes twice as far for each
orange beam lighting it every time it moves, whatever moves it, including a
slide, a belt and each hop of a Skipping Crystal over water. Its distance is
read where it stands, not where the hero stands, and only its destination
matters: it leaps what is between, and does not move at all when that
destination is blocked. A Thief therefore only pulls a lit unit with a step at
least as long. Pushing a line of units takes the one standing where the lit
unit lands.

Longer steps appear as a teleport, with a brief orange electric poof at both
endpoints. Carried riders jump with the unit; any fall after
arrival is still shown normally. Undo reverses the jump without replaying its
particles.

In a pink-purple beam, walking along the light teleports the hero to its true
endpoint, following that same beam through every mirror turn and portal.
Walking with its local direction targets the last illuminated tile before
its final obstruction; walking against it targets the first lit tile next
to its emitter. Crossing beams do not change which path is followed.
A beam that loops without an endpoint blocks forward teleporting.
An invalid destination, or an endpoint the hero already occupies, blocks the
move without a shorter fallback. Walking perpendicular to the beam is an
ordinary step out of it. The way back ends beside the emitter even when a mirror
stands there, which then blocks it.
An open end beyond the board, up and down as well, leads into the void. A hero who walks
along the light toward it dies, a protected Cleric too, and so does anything else that is
moved toward it. A floor or a ceiling on the way does not help, as light goes through both.
Something has to stop the light. When it stops over a gap inside the board, a hero who
walks along it falls into the gap. Over water they stay where they are. Pink takes priority over orange step
distance and the Witch's swap; green can still admit a lit terrain endpoint.
The destination must be empty: a teleport cannot push, swap or
pull another unit, regardless of the hero's powers. A unit already at the
endpoint blocks the teleport even if it moves away in the same world step.
Only a Druid reaches through the light: they stay where they are, and change what
is at the endpoint as if it stood beside them.
Carried riders travel with the hero. Pink jumps use the same electric endpoint
poofs, colored pink-purple.
A crystal, an enemy, a turret or another hero moved along the light it stands
in teleports by the same rules: to the endpoint, never pushing what is there,
and into the void at an open end. Moved across the light, it takes an ordinary
step.
Blocked pink attempts lean briefly in the requested direction and return,
with a red rejection burst marking the destination.

Light has its powers on a fall and on what an elevator or a piston raises as
well, in each tile that it lights and whichever way it goes. The lowest floor
of a board holds in every light but pink.

- **Green:** a unit in the light falls through a floor that is lit as well, one
  it stands on when the light arrives included, down to the lowest floor or
  whatever else holds it. An elevator or a piston can raise the top of a stack
  into a lit ceiling.
- **Orange:** a unit that is falling drops two layers at once from a tile that
  is lit, four in two beams, over a floor or a unit between. It falls one layer
  at a time again where there is no light, so a level beam acts once, in the
  tile where the fall crosses it. Standing on something is not falling. When
  the place it would come to is taken, it lands on the first thing below it.
  Going up is the same: a piston sends the unit two layers up, and an elevator
  twice as far as it goes itself when the light is on all the way, over a
  ceiling between, and it falls from there. Without room for that it rides as
  usual.
- **Pink-purple:** what a vertical magic mirror moves comes out lying down and falls to its
  feet, even on a floor. That short fall counts: a beam that goes up or down there takes it
  along to its end, if there is room. Whoever walks onto a mirror in
  such a light goes the same way. A fall down a beam that leaves the
  board goes through every floor, the lowest one too, and into the void, unless something stops the
  light. Whoever steps onto a floor or a grate in such a beam goes the same way, drop or not. An
  elevator or a piston that raises a unit in a beam that goes up or down sends
  it to the end that lies that way, and a fall in one sends it to the other. It
  falls on from there. In a beam that goes up, a fall ends where the beam
  starts. It also takes a unit that stands on terrain it goes through, up or down.
  With anything at that end the way is blocked, as it is for a step
  along a level beam: a falling unit stops in mid-air, and an elevator or a
  piston stays where it is. The unit can still leave the light sideways, and it
  goes on as soon as the end is free or the light is gone. What a unit carries
  goes along with it.
- **Blue:** adds to how much a hero can carry, as it does in level light.
- **Yellow:** only an effort uses it, and a fall is none.
- **Red:** a unit in the light that stands on a locked red gate unlocks it, and
  falls through.

What a unit carries goes along when there is room for it. In
[vertical_beams.scr](docs/examples/vertical_beams.scr), keep walking right: the
lift throws the hero over the floor above, and green light drops it through the
other end of that floor.

Each cyan-blue beam lighting a hero adds one point of pushing power. The
bonus is added to the hero's existing power, so a hero with one point can
push two units in one blue beam, three in two, and so on. A hero with no
pushing power gains one point per beam; the Knight keeps unlimited power.
Leaving the blue light removes its bonus. Blue light on a unit in a pushed line
adds to that push from there on: a hero with one point can push a crystal in one
blue beam together with the unit ahead of it. Blue beams follow the same paths,
mirrors, portals and blockers as the other colors, and combine with their
powers.

A hero standing in yellow light first tries to push a rock or crystal using
their usual pushing power. If the push fails, the directly targeted stone
shatters while the hero stays in place. Entering the cleared tile requires
another step; units the stone supported fall normally. This includes ordinary
and round rocks, Crystal and Skipping Crystal. A lit unit that is pushed against
a stone it cannot move breaks that stone in the same way, and everything stays
in place. In a line of units the farthest one the push reaches acts first, and
the hero last. Automatic movement does not break stones, and pink
teleports still require an empty endpoint.

A hero standing in red light can unlock a closed regular gate painted red by
trying to walk toward it. Unlocking finishes that attempt in place: entering
the gate's cell takes another input. The unlocked gate stays open after the
hero leaves the beam, until the action is undone or the puzzle is restarted.
Pushing a unit that stands in red light against such a gate unlocks it too.
Other gate colors and enemy gates keep their normal activation rules.

Because a beam reaches as far as a pressure plate's signal does, an action
that changes what any beam lights runs alone, like one that changes a plate.

### Falls

Whatever has nothing under it falls, one layer after another, and what stands on it comes
down with it. A layer takes 0.075 seconds (**Tuning > Falling and time > Fall Seconds Per
Layer**). Heroes can act meanwhile, and on every layer gates, turrets and enemies
react as they do to a step. The first layer never waits. After it a key that is pressed
goes before the next layer, so it can act on what is passing by; a direction that is
only held waits for the fall. A pressed direction that can do nothing yet waits too and is
tried again on every layer, so a Witch who looks at an empty cell swaps with what falls into
it. Nobody reaches up or down: what is falling can be used only while it is on the hero's
own level. Nothing that is in the air is shoved, pulled or walked any
further before it has come down.
A hero in the air cannot walk, but can still use its power: a Witch swaps and a Druid
crystallizes. Everything else that falls waits for a swap in the air, so what falls
together stays level. Undo takes back the action together with the fall that it
began. A checkpoint in the middle of a fall keeps it.

### Catching what slides

A Thief can drag a rock, an ice block or anything else out of its slide. Press the key while it
is on its way into the tile behind the Thief: the key waits until it is there, and then the Thief
drags it along. Pressed much earlier or later, or only held, the key usually moves the Thief alone. Slow
time makes the moment longer. Whatever else was sliding goes on. Undo takes back the Thief's step
first and leaves the stone where it was caught; the next one takes back the push.

A push does nothing when another hero steps off the pushed thing in the same moment.

A block or a unit that falls onto a hero, an enemy or a turret kills it. Over open water
it sinks. Below the lowest layer it leaves the board.

### Turrets and enemies

Turrets are pushable organic movables. They shoot only characters (heroes and
enemies) and other turrets. Walls and every other object, crystals and beam
emitters among them, block their sight without drawing fire. The front of a mirror of either
kind turns the line of fire, and a portal carries it on. A turret fires at whatever comes
into its line, or stands there once the way is clear, also when a hero got there by
**Activate**, through a mirror or on an elevator.

Enemies attack the four cells beside them on their own level: heroes, other
enemies and turrets. They also hit a hero who stands right on top of them or hangs right
under them, so an enemy at the bottom of a hole holds a Cleric in the air above it. A fence or the
roots of a tree between the two keep them apart. All blows of a moment land together, so two enemies that
come to stand beside each other both die. A turret beside an enemy is destroyed.
If it points at the enemy, it fires in the same moment and both die. From further
away a turret shoots first, and an enemy that dies like this strikes nothing.
An enemy strikes at once, but not while it is falling.
Enemies and turrets that start a level beside each other fight before the first move.
A hero, enemy or turret that starts in the line of a turret starts dead, unless something
protects it, and the Maker lists such a hero as a problem. A hero that starts beside an
enemy is safe until one of the two moves.

### Heroes

Paladin and Ranger have one point of push power. Lorekeeper uses the same
push rules in the overworld. The Knight can push any-length contiguous chains containing rocks,
ice blocks, turrets, enemies, and other heroes, provided the entire chain has a
valid place to move. Another hero counts against push power like any other
unit, whichever hero is under control: one point shoves one hero that has room
behind it, and a second unit in the line is too many. Heroes with no push
power, such as the Cleric and the Thief, shove nobody. A shoved hero falls or
drowns; heroes do not walk to such a death themselves.

A Thief compulsively pulls what is directly behind them, a movable unit or another
hero, into every cell they vacate.

When a Witch moves toward the nearest unit in a cardinal line, the two swap
places instead, other heroes included. The front of a mirror turns her line of sight, and from
behind a mirror is a unit like any other. Walls, trees and closed gates block it. What is
swapped to a place over water or a gap sinks or falls.

A Druid has zero push power. Bumping a living hero, enemy or turret transforms it in
place into a crystal rock. A Ranger becomes a round crystal rock that skips
across water when pushed. Bumping that crystal again restores the original
unit where the crystal is now. Any other crystal becomes a tree, and a tree a crystal. The Druid
stays on the original tile, and changes only what is right in front on the same level.

A Bard is surrounded by a musical aura of 5x5 tiles that reaches two layers
above and below. Whenever the Bard moves, every hero, enemy and block in that area
tries to move one tile in the same direction. The aura is judged where the Bard stands before the
step. Mirrors, beam emitters that are not of crystal, gems and trees stay where they are. The aura pushes nothing: a unit
whose way is blocked stays, unless what blocks it moves as well. A turret that it moves turns
to face the way it goes; a shove does not turn one. What it moves
over a gap or water falls or sinks, and a crystal that has sunk is a raft that the
Bard still moves through the water, with everyone on it.
The area is drawn as a pink carpet with a bright, rounded border, where rings of
sound go out from the Bard. A staff with a treble clef and notes moves along the border.

A Bard sings only while the player controls her. Under another hero there is no area and no
song, and a Bard that slides or rides a belt then takes nothing along. Heroes and enemies in
the area dance on the beat, the Bard too, and go on dancing while they walk. The objects that
the song would move bob a little up and down.

Rocks, ice blocks, turrets, crystals and enemies are movable for these abilities,
pressure plates, conveyors, and ice momentum, organic or not. Hazards and enemy
attacks resolve normally after forced movement.

Each player combines their character's base abilities with grants in
`GameState::Player::abilityGrants`. A mechanic can increase push power or
grant abilities such as Thief's pull, personal attack immunity, or Cleric's
protection aura. Grants follow the player through wardrobe changes and are
tracked in undo, checkpoints, and solution replay.

### Mesh decorations

Mesh decoration positions are world-space tile coordinates, rotations are XYZ
Euler degrees, and scales must be positive. Their `model` names must exist in
the `models` section of `assets/manifest.json`. Decorations are non-pickable
during gameplay and do not alter board bounds, rules, support, or camera fit.
An optional `light` object attaches a point light in the decoration's local
space, so its offset follows the mesh's scale and XYZ rotation. Up to eight
visible point lights are active in one rendered view; each has independent
color, intensity, range, shadow bias, and shadow opacity. The lights of
flames, portals and gates take what the decorations leave of the eight and
cast no shadows. Point-light shadow bias is measured in world units and is
automatically increased at grazing surface angles to suppress shadow acne
without erasing distant shadows.

## Campaigns in Maker

A fresh install starts on the first overworld screen of the Official Campaign.
Later launches resume the active campaign and save slot directly in gameplay.
Press the menu Back binding (Escape by default) to open or close the start menu.
Choose **Campaigns** there to select a campaign, then use **New game** or
**Continue**. Each campaign has three play slots and shares the same settings.
In developer builds, **Options → Develope Menu → Wipe off saves** clears play
progress across campaigns and restarts the Official Campaign in slot 1.

1. Open **Maker → Campaigns → Create Campaign**. Enter a name and choose the
   width and height of each overworld screen in tiles. The default is 5 × 3.
   Each dimension can range from 1 to 64. New neighboring screens use the same
   size, and puzzles have their own dimensions. Choose **Open Campaign** to
   edit an existing campaign, including the Official Campaign. To start from
   a standalone overworld, open it and choose **Create from This Overworld**.
   Maker keeps its screen dimensions and includes the saved puzzles its flags use.
2. In **Puzzle**, use **New Draft** or **Load** and save your puzzle by name.
   In **Overworld**, right-click a **Puzzle Selector** and choose **Choose Puzzle**
   to assign a saved puzzle.
   **Default Puzzles** lists puzzles used by the default campaign.
   **Saved Puzzles** lists the rest of the shared library.
   A puzzle of the default campaign shows its number in small print below its
   name. **Puzzle 60** is `campaign/puzzles/puzzle60.scr`.
   In **Load**, double-click a puzzle to open it or select it and choose **Load**.
   In **Load** or **Choose Puzzle**, open **Filter by tiles**, select one or
   more tiles, and choose **Apply**. **All tiles (And)** finds puzzles that use every
   selected tile, and **Any tile (Or)** those that use at least one. You can
   still search by puzzle name. **Load** keeps its search, tile filter and scroll
   position until the game closes. Rotations and
   terrain styles count together. Beam colors are separate. To remove the
   filter, open it again and choose **Clear** then **Apply**.
   Several selectors or campaigns can use the same draft. Choose **Detach puzzle**
   on a selector to clear its link. The draft stays in the library.
   Use **Order** to connect prerequisite flags and
   **Test Play** to try the route. A selector with no prerequisite links is
   immediately playable. Solving a puzzle returns you to the same overworld flag.
   **Show Full Overworld** is on by default. Paint across all screens or
   turn it off to focus on the active screen. **Show Screen Boundaries**
   outlines each visible screen. **Tile Usage** opens a graph of the tiles that
   the puzzles linked to this overworld use. A tile is bigger the more puzzles
   have it, and the line between two is thicker the more puzzles have both. Point
   at a tile or a line for the count and the puzzles' names, or click it to list
   them, choose one, and load it. **Only With** and **Without** then keep the
   puzzles that have or lack that tile; click a filter at the top to remove it.
   The row above the graph shows or hides kinds of tiles, and **Basics** (ground,
   walls and ends) start hidden. **List** ranks tiles and combinations by count.
   **Fewest First** starts with the combinations that no puzzle has. In
   **Puzzles**, point at a puzzle to see its own tiles in the graph. On narrow
   windows, find Show Screen Boundaries and Tile Usage in **More**.
3. **Save** keeps working drafts. **Campaigns → Save Campaign for Play**
   updates that campaign's playable copy with the latest saved versions of
   the puzzles its selectors use. Other campaigns pick up shared edits when
   you next save them for play. If a map or puzzle fails validation, the previous
   playable copy stays available. **Save Campaign for Play** keeps the Official
   Campaign's playable revision under the game's save directory.
4. In a developer build (`dev` or `dev-fast`), open the **Official Campaign**
   and choose **Campaigns → Publish to Repository** to ship your edits. Confirm
   to write the campaign name, overworld, and linked puzzles into the checkout's
   `campaign/` directory and update the development build's copy. Publishing
   archives removed puzzles and overworld screens. If Maker and the checkout
   changed the same file differently, Maker identifies the file so you can
   resolve it and publish again. Review the resulting Git diff and commit the
   campaign changes you want in the next build. If you already have a local
   playable revision, use **Save Campaign for Play** to update that copy too.
   For new puzzles or changes to puzzle mechanics, update the
   [recorded solutions](#solutions) before merging.

Progress is keyed by stable puzzle IDs. Adding, removing, or reordering selectors preserves other puzzles' completion records.

To recover a deleted puzzle, open **Load → Archived Puzzles** in Puzzle Maker,
select a draft, and choose **Restore**. It returns to the shared library with
the same ID, so existing selectors can use it again. **Delete Forever** asks
for confirmation. Drafts deleted by older Maker versions can only be recovered
if another copy of the board exists.

To recover an overworld screen, open **Map → Recover Screen**, choose the
screen, then click an empty slot. Use **Undo** to reverse the placement and
**Save** to keep it. Each overworld keeps its own screen archive. If the map
has changed, Maker reports adjustments to the player start, water layer, or
links. Deleting a screen clears incoming prerequisites and unpairs portals on
other screens. Use **Order** and **Connect** to reattach those links after recovery.

When editing the Official Campaign in a developer checkout, **Archived
Puzzles → Repository** also lists puzzles archived by the previous editor.
Restore a puzzle, attach it to a selector and use **Publish to Repository** to
ship it again. **Recover Screen** also lists the checkout's archived overworld
screens. Restoring a repository item edits your working draft. Confirming
**Delete Forever** in the Repository tab removes the archived puzzle from the
checkout immediately.

Maker brings saved puzzle drafts from older campaign workspaces into the shared
library when you open it. If two drafts have the same name, each keeps its own
entry and campaign flags keep their original targets.

Choose **Rename** beside a campaign in the start menu's **Campaigns** list, or
open it in Maker and choose **Campaigns → Rename Campaign**. The new name appears
immediately. The campaign keeps its puzzles, working drafts, and play saves. You
can also rename the Official Campaign on this device and use **Restore** to
restore its original name and shipped content.

To delete a custom campaign, use **Delete** beside its name in the start menu's
**Campaigns** list, or open it in Maker and choose **Campaigns → Delete Campaign**.
Confirming removes its playable copies, overworld workspace, and all its play saves
from this device. Deleting the active campaign switches play to the Official
Campaign. For the Official Campaign, **Restore Shipped Campaign** discards local
edits and keeps its play saves.

**Online sharing is a stub.** **Submit Campaign** shows the local submission
status. The **Online catalog** section of the browser is reserved for future
downloads. Both await a campaign server. Campaign creation, selection, and play
work offline today.

## Zoom size in Maker

Players see the whole board unless you fix its zoom. Select **Camera** in the
toolbar to open the camera panel, which shows the board as players will see it.
Drag **Zoom Size**, which also stops between whole tiles, or use **-** and
**+** to go to the whole tile below or above, and choose **Apply**. **Fixed**
keeps the size the board has now, and **Automatic** goes back to fitting
everything on it.

A fixed zoom keeps its size and place while you add ground, walls and scenery
around the puzzle. To frame one part of a board, choose it with **Select Area**
first, then open **Camera** and choose **Fit to Selection**. **Frame Board**
returns to the zoom that is set; with an automatic zoom it fits the full board
and a cell of space around it.

## Board size in Maker

Select **Resize Board** in the toolbar to change how many tiles wide and high
the board is. Under each size, choose the side that changes: **Left** or
**Right** for the width, **Top** or **Bottom** for the height. **Both** adds or
removes a tile on each side at once, so the size goes up and down by two.

The board shows added cells in blue and cells that will be removed in red
before you choose **Resize**, and Maker asks first when tiles would be cut off.
Pieces, links, scenery, painted ground and a fixed zoom all stay on the tiles
they were on. One **Undo** puts the board back.

## Level and tile properties in Maker

Select **Level** at the bottom of the sidebar to open **Level Properties**.
Choose a lighting mood and adjust the sun's azimuth and tilt for the whole board:
drag a slider, or use **-** and **+** for small steps. A board with water also
has a **Water** section here, with sliders for its clarity and for the red,
green and blue of its color. **Use default water** returns to the game's own.

Right-click a placed tile to open **Tile Properties**. While this panel is
open, left-click another tile to inspect it. When several pieces share a cell,
use the buttons at the top to switch between them. You can edit a plate under
a rock without moving the rock.

Choose a model for a wall or ground tile, change a beam's color or
direction, or adjust the starting state of a gate. **Rotate** or `R` turns
the selected piece. These changes support undo and keep your current brush.

**Connections** lists the selected piece's links and highlights them on the
board. Choose **Edit Connections** to continue in the connection tool with
that piece selected. Puzzle selectors show both prerequisites and the puzzles
they unlock.

In **Connect**, the starting piece stays selected while you add links. Select a
button, then click each piston to drive several pistons from that button. Click
an already connected piece to select it for editing. **Disconnect** removes all
links from the selected piece: selecting the button disconnects it from every
piston, while selecting one piston disconnects only that piston. **Deselect**
clears the selection and keeps the existing links.

## Ground Paint in Maker

In the **Terrain** palette, choose **Ground Paint**. You can also open it from
**Tile Properties** on a ground or cliff tile.

- To blend the existing ground, choose **Paint Blend Mask**, select one of the
  four textures, and drag over a ground or cliff top. **Brush** paints,
  **Smooth** evens out the blend under the brush, and **Fill** replaces the
  texture you click over its whole patch, soft edges included.
- Start from **Soft round**, **Hard round**, **Square**, **Rough**,
  **Splatter** or **Dry brush**; the strip below them shows a sample stroke.
  **Radius** is measured in tiles, **Hardness** controls the edge, **Opacity**
  sets how strongly one stroke adds the texture, and **Flow** under 1 builds
  paint up where a stroke overlaps itself. Select a value to type it.
- **Brush options** has spacing, scatter, size and angle variation, grain,
  **Stroke smoothing** for steadier lines, and **Protect textures**, which
  keeps a texture where it is while you paint the others.
- While painting a blend mask, these keys belong to the brush. They can be
  rebound like the other editor controls:

  | Key | Action |
  | --- | --- |
  | `[` / `]` | Smaller / larger brush |
  | `Shift+[` / `Shift+]` | Softer / harder brush |
  | `1`-`4` | Choose the texture |
  | `X` | Go back to the texture used before |
  | Hold `Alt` + click | Pick the strongest texture under the pointer |
  | Hold `Shift` + click | Draw a line from the end of the last stroke |
  | Hold `Shift` while dragging | Keep the stroke level or upright |
  | Hold `D` + drag | Paint the first texture back |
  | `R` | Turn the brush by 15 degrees |
  | `Tab`, or `B` / `G` | Next paint tool, or Brush / Fill |

- To give different tiles their own materials, choose **Add Splat Map** and
  set its four textures under **Map settings**. Adding a map turns on **Paint
  Tile Assignments** so you can drag it onto individual surfaces. **Show
  Assignment Colors** displays the map on each tile. Painting with the first
  map restores a tile's default assignment.
- **Choose Blend Mask** starts with an installed texture. **New Blend Mask**
  starts with the first channel at full weight. On an overworld, blend
  strokes cross into adjoining screens with matching materials. Turn on
  **Show Full Overworld** to see the stroke on both sides.

Each drag is one undo step, including strokes that cross screen edges.
**Save Draft** keeps the paint with the puzzle or overworld. Use **Save
Campaign for Play** to update the playable campaign.

## Maker Decorations

For free-standing props, open **Maker → Decorations → Mesh Decorations** in
either workspace. Choose **Browse Meshes**, search for a model, and click a
surface to place it. Use **Stop Placing** when finished. Select a mesh on
the board or in **Placed meshes** to move, rotate, scale, duplicate, or delete
it. Drag an axis or rotation ring, or select an axis value to type it exactly.
Each drag is one undo step.

Choose **Attach Point Light** on a selected mesh to set the light's color,
intensity, range, and local offset. The offset follows the mesh as it moves,
rotates, and scales. **Cast Shadows** enables shadow bias and opacity controls.
Saving the puzzle or overworld keeps the mesh and its light together, including
in playable campaign revisions.

The mesh browser lists installed models. In developer builds it also lists
unregistered glTF and GLB files under the source asset directory. Selecting
an **(add to manifest)** entry registers the mesh and its dependencies.

Choose **Maker** from the start menu. Tiles and decorations with variations have
a small dot at the bottom right of their palette entry. Click the dot to open
the variation menu, then choose a mesh thumbnail or **Random**. Ground, stone
walls and cliff walls offer Random mesh selection, keeping the brush's rotation.
Random places the mesh shown in the preview, then chooses the next mesh after a
successful placement.
Beam emitters use color swatches. **Rotate** (`R` by default) changes direction;
tiles whose only alternatives are rotations have no variation menu. Back closes
the menu.

In a puzzle, choose **Objects → Wardrobe** and use its variation dot to pick
the character inside. You can also search for a specific wardrobe by name,
such as **Wardrobe Engineer**. A wardrobe leads one way: from left to right, or
from top to bottom after **Rotate**. Its carpet and the arrows on it show which,
and **Direction** in the tile's settings changes it later. A hero who walks
through it that way, in either direction, swaps characters with it on stepping
out at the other end. The miniature on the beam between the arches shows who
you'll become. Going in and back out changes nothing. The two sides
along the edges of the carpet are closed to heroes, also when
something pushes or carries them. Rocks and other objects, and enemies, still
pass there. In a board file the way is the tile's
`@tilerotation`: an odd number of quarter turns leads from top to bottom.

Choose **Terrain → Fence** on the character's layer (usually layer 1).
Use **Rotate** (`R` by default) to pick a side, then click or drag to place it.
Rotate and paint again on the same tile to make a corner. To remove one
edge, keep the Fence brush selected, rotate to that side and use **Erase**.
The other sides and the contents of the cell stay in place.

Expand **Decorations** and choose **Grass**, **Pebbles**, **Moss**, **Fallen Leaves**,
or **Wooden Fence**. The palette search finds them too. Their variation menus show
one tile-edge icon for each of the four layouts, plus four mesh versions and
**Random**. Changing layouts keeps the current rotation. Use **Rotate** to turn
the brush before placement. Click a surface or drag across cells to paint.

Wooden fences attach to exposed stone or cliff wall faces. Their layout is one edge.
Their variation menu contains mesh choices only. Rotate the brush to choose its
side. Neighboring sections join and share posts automatically. With a decoration
brush selected, use **Erase** or hold the delete
binding while painting to remove decorations. Each drag is one undo step.
Decorations remain in saved drafts and Test Play without changing puzzle rules.

To edit an individual piece, choose **Decorations → Edit Placed Decorations**
in the puzzle or overworld editor. Click the foliage, fence section, or post
on the board, or select it from the list for the current board. You can also
right-click a piece while using a foliage or fence brush.

Use **Move**, **Rotate**, or **Scale** to drag a handle or enter an exact axis
value. **Duplicate** selects the new copy. **Attach Point Light** gives the
selected piece its own light. Each gizmo drag is one undo step.

To vary pieces already on the board, choose **Randomize Ground** or
**Randomize Walls** in **Terrain**, or **Randomize Fences** in **Decorations**.
Each command affects every layer of the current puzzle or overworld screen,
even with the layer lock on. Ground and walls get new mesh and rotation choices
while preserving paint, terrain joins, and stone or cliff wall families. Fence
posts and slats keep their positions, rotations, scales, and attached lights.
One **Undo** restores the previous variations.

In either Maker editor, open **Layers → Show Debug View** to inspect the
current board. Every hidden part of a piece is filled with amber. Without the
debug view, a piece shows a light outline once three quarters of it are hidden.
Colored links show
which mechanisms are connected. Lines show turret sightlines, arrows show
travel directions, and circles mark stops. Configurable objects show their grid
coordinates. **Show Only This Layer** narrows the view to the active layer.
Use **Hide Debug View** to return to the normal editing view.

## Puzzle Editor

Developer builds expose the headless `PuzzleEditor` through ImGui. The UI invokes
editor commands but does not own document or filesystem policy.

Choose **Resume Campaign** at the top of the Puzzle Editor or in the **Session**
menu to return to the campaign. Press `F11` to toggle the full-window game view.
Heroes, objects and plates that are at least three quarters hidden show a light
outline through whatever stands in front of them, as they do in the game. Enable
**Show Debug View** to fill every hidden part with amber instead.

- **Terrain tiles:** open **Tiles > Terrain** for the **Ground** and **Cliff
  Wall** groups. **Randomize Ground** and **Randomize Walls** sit directly
  below these groups.
- **Ground rock versions:** click **Ground** in Terrain to open the
  thumbnail submenu, then choose **Rock 01–10**. Press `R` or click **Rotate**
  to rotate any tile brush clockwise in 90-degree steps before placing it.
  Saved boards, the eyedropper, moving tiles and undo/redo preserve the chosen
  rotation. Joined terrain keeps its connections when using **Rotate** or
  **Randomize**: isolated tiles allow four orientations, strips allow two,
  and asymmetric connection shapes constrain the effective rotation.
  Each version uses an editable Blender rock body with three or four large
  fractured plates per side, gently curved edges, rounded bevels, and warm
  sandstone grain. Each style has six native GLB shapes: standalone, end,
  strip, corner, edge and interior. Placement automatically selects and rotates
  the body shape for all sixteen cardinal neighbor configurations. Their broad
  chamfers and exposed sides are authored in
  `assets/custom/source/ground_modules.blend`; the game neither deforms these
  meshes nor trims their indices. Diagonal gaps select authored concave caps
  so L-shaped joints stay closed. Supported, fully surrounded tiles draw only
  a flat top; floating interiors retain their underside.
  Mixed styles share exact corner ramps, and their separate paintable caps
  retain authored splats across both the center and chamfer. Gameplay keeps the
  same square solid cell.
  Existing `.` tiles use Rock 01; the other nine brushes save as the symbols
  above. Eyedropper, recent brushes, undo/redo, and moving a painted tile retain
  its chosen version and material assignment.
  **Randomize Ground** assigns a random version and quarter-turn rotation to
  every ground tile on every layer of the edited board. The whole action is
  one undo/redo step and keeps each tile's splat assignment.
- **Cliff walls:** click **Cliff Wall** to choose between two rock styles.
  The body automatically selects and rotates the matching module for all
  sixteen neighboring cliff patterns, including corners and filled interiors.
  Their flat tops use **Ground Paint** for assigned splat maps and blend-mask
  painting. **Randomize Walls** chooses a random variation and quarter-turn
  rotation, keeps each tile's stone or cliff family and preserves its paint
  assignment.
- Conveyors, mirrors, turrets, robots, portals, buttons, levers and lecterns have one
  palette entry per family. Rail Straight, Rail Corner and Rail Stop each
  have one entry. Select a family and use **Rotate** or `R` to change its
  direction. Art variations, wardrobe characters and rotator behavior still
  have their own choices. Changing placement preserves link colors
  and covered occupants; undo/redo, the eyedropper and Recent tiles retain the
  chosen placement. Levers keep their on/off state during play until activated
  again, while buttons switch on and off within one Activate action. A button
  makes a connected piston extend and retract without requiring the hero to
  step away; a pressure plate holds it extended while occupied, and a lever
  holds it extended until toggled off.
  During play, lever handles swing between positions and button caps press
  down and spring back. Pressure plates lower under an occupying unit and
  remain pressed until it leaves. These motions also follow undo and restart.
- **Robots:** choose **Robot**, then use **Rotate** or `R` to select the patrol
  axis and initial heading. By default, each motor beat takes 0.5 seconds per
  tile, then pauses for 0.5 seconds so heroes can step on or off. Adjust
  **Seconds Per Tile** and **Pause Seconds** under **Tuning > Robots**;
  **Save to header** makes the edited values the defaults of the next build.
  A blocked robot
  reverses in place and tries the other direction on its next beat. Its motor
  avoids water and drops, and can push one unit, including a hero; two units
  in a row stop it. Heroes can push robots like other blocks and stand on top
  to ride them. Riders and supported stacks travel together, with overhead
  obstructions stopping the move. The flat top's arrows show the patrol axis;
  warm gold and dim ember lanterns distinguish its current front and back.
  Riveted bronze, copper pipes, iron tracks and a weathered wooden deck give
  the robot a rustic mechanical appearance. Track links circulate and gears
  turn with distance travelled, stopping when the robot stops and running
  backward during backward pushes and undo. Pushing a robot
  can move it off a ledge like an ordinary block. See
  [the robot example](docs/examples/robot.scr), which starts a hero riding one
  robot and places another behind a rock near water.
- Link Colors: in the editor, every pressure plate, button, lever and device has a link
  color, and a device is driven by exactly the sources of its color.
  Rocks, ice blocks, and turrets can also be painted into a color group; they
  repeat the moves of the other movable objects in that group. To link a plate
  to two gates, give all three the same color; to make a rotator need two
  plates, give it and both plates one color. Colors match as the 8-bit RGB the
  picker shows. Newly painted plates and devices take the Link Color chosen in
  the Tiles palette; painting a linkable tile over itself recolors it to that
  color. Holding `Alt` turns
  the cursor into an eyedropper: clicking picks up the tile and, from a plate
  or device, its link color. Holding `Ctrl` turns it into a brush dipped in
  the Link Color: clicking or dragging gives every plate, device, or movable
  object it
  touches that color, the whole drag as one undo step. While either key is
  held, that tool is all a click does, in any editor tool: nothing is
  placed, deleted, moved or painted onto the ground, and the tile preview is
  hidden. The Links list shows each color group with its
  members, warns about devices with no sources, and can recolor a whole group
  (choosing another group's color merges them). Colors are only an authoring
  aid for plates and devices: saving writes each device's explicit `plates`
  list. Movable-object colors remain gameplay metadata in `@objectlink`
  records. Boards authored before link colors open with their links
  intact, giving devices that shared a color but not their plates distinct
  colors; links that colors cannot express at all are regrouped and the
  editor says so.
- Click normally paints above the selected cell.
- Hold `Q` while clicking to replace on the resolved layer.
- Press `R` to rotate the active tile brush clockwise by 90 degrees. The
  shortcut works over the game view immediately after choosing a palette
  control; active text fields and open menus retain keyboard input.
- Hold `M` and click a tile object, then its destination, to move it as one
  undoable edit. The move tool is independent of the active palette: ordinary
  tiles, mirrors, pressure plates, ends, and overworld selector flags all use
  the same workflow. Flags retain their IDs and target puzzles. Both the
  source and destination previews are dithered; releasing `M` cancels a pending
  move.
- Hold `D` while clicking to delete; the target is shown with a dithered
  preview while invisible pick geometry keeps hover selection stable.
- Hold the button and drag to paint (or, with `D`, delete, or with `Q`,
  replace) every cell the pointer crosses. Each board column is edited at
  most once per drag, and the whole drag is one undo step. Hold `Shift` to
  keep the drag on its starting row or column. A drag only extends the board
  from its first cell.
- Press `Z` to undo editor changes and `Y` (or `Ctrl+Shift+Z`) to redo them.
  Like undo history, redo history travels with a document's unsaved draft.
  All open and cached documents share a limit of 128 retained undo/redo steps or 64 MiB of
  estimated snapshot storage. Older steps expire without discarding draft
  contents. An edit larger than the budget still applies, but clears that
  document's history so undo cannot skip over it.
- More editor shortcuts, active while the game view has keyboard focus
  (click it after using a panel). These are the defaults:

  | Key | Action |
  | --- | --- |
  | `Ctrl+S` | Save the document and, when painting a blend mask, that mask |
  | `F5` | Play the draft; `F5` again returns to the editor without the confirmation dialog |
  | `Shift+F5` | Play a puzzle draft with its first hero moved to the cell under the pointer; the document is unchanged |
  | Hold `Alt` + click | Eyedropper: pick up the tile under the pointer, and its link color |
  | Hold `Ctrl` + click or drag | Link-color brush: give each pressure plate, button, lever, device, or movable object touched the Link Color |
  | `1`-`9` | Choose from the recent-tiles strip at the top of the Tiles palette |
  | `R` | Rotate the active tile or tile-decoration brush clockwise by 90 degrees |
  | `PageUp` / `PageDown` | Change the active layer |
  | `L` | Lock edits to the active layer |
  | `Tab` | Cycle Tiles, Mesh Decorations, Tile Decorations and (overworld) Puzzle Selectors |
  | `T` / `R` / `S` | Decoration gizmo: move / rotate / scale |

- Every editor control above can be rebound under **Options > Controls >
  Editor Controls** (developer builds, Keyboard tab), which groups them as
  Editing, Playtest and Recent Tiles. The Puzzle Editor panel lists the
  current bindings. Editor-only bindings may reuse gameplay keys; Undo, Back
  and Play/Stop Draft are live in both and so conflict with both.
- `+ Layer Below` and `+ Layer Above` insert undoable Air layers and preserve
  water-layer numbering.
- **Lock Edits To Current Layer** also filters mesh and tile decorations by
  their pivot height. Decorations on other layers are hidden and cannot be
  selected or edited. Placement uses the active layer, and transforms stay
  within it while the lock is enabled.
- Painting one cell beyond an edge expands every layer transactionally.
- **Ground Paint** supports any number of splat maps for each puzzle or overworld screen. **Add Splat
  Map** creates a board-sized blend mask and registers it in the asset manifest.
  Choose each map's name, **Texture 0 (R)** through **Texture 3 (A)**, **Blend Mask**,
  and unique **Assignment Color** from the panel. Texture selectors use the
  manifest's registered textures; add other textures through the Asset Manifest
  editor. The first map is the default for unassigned ground and cliff tops.
  Enable **Paint Tile Assignments**, select a map's color, and click or drag
  across ground or cliff tops. Each drag is one document undo step; assignments remain
  independent on different layers. **Show Assignment Colors** displays the
  assignment palette; turn it off to see the textured result.
  **Paint Blend Mask** edits four material weights stored in the mask's red,
  green, blue, and alpha channels. Choose a texture layer to paint; its weight
  increases while the other weights decrease proportionally. Alpha controls
  texture 3 rather than transparency. The brushes, tools, options and keys are
  those of [Ground Paint in Maker](#ground-paint-in-maker), except that a straight
  stroke starts from the last one only, and that `D`, `B` and `G` have no use
  here. Undo and redo work on whole strokes. It remains available while painting
  tile assignments; clicking it switches to blend-mask painting. **New Blend
  Mask** creates and registers a fresh blank PNG for the selected map and opens
  it for painting, keeping the previous mask file. Masks cover the board once at 32
  texels per tile and should use linear color space with clamped sampling.
  Composed-overworld blend painting follows the layout grid: a brush crossing
  an edge or corner spills into neighboring screens, including during a drag.
  Maps connect when all four textures match; the same map name is
  preferred, otherwise the material set must identify a single map. Shared
  fallback masks are copied into independent screen masks, preserving existing
  paint. One undo restores the whole stroke across all touched screens, and
  **Save Map** saves every changed mask. Enable **Show Neighboring Screens** to
  see spillover while painting.
  Save the document to keep map definitions and tile assignments; **Save Map**
  saves the blend-mask image. `Ctrl+S` saves both. Existing boards retain their
  original grass/rock blend masks: grayscale maps load as red = 1 - gray,
  green = gray, blue = alpha = 0, and save as RGBA after painting.
  New maps offer `GroundGrass`, `GroundRock`, `GroundAutumnGrass`, and
  `GroundAutumnRock`; the autumn set adds golden-orange turf and pale warm
  limestone. Legacy documents without definitions keep the fallback ground map.
  Every ground and cliff tile chooses its own rock: the classic sandstone kit,
  or one of four sets that run on unbroken across tiles, round corners and
  between layers (`ledges`, `crags`, `boulders`, `earth`). Those take a tint, so
  one set can suit any biome, and the paint hangs over their edges. In Maker,
  click the square beside **Ground** or **Cliff Wall**, choose a **Rock type**
  and a **Rock tint** (**+** mixes your own), then paint. **Use on all placed**
  gives that rock to every tile of the kind on the board, and picking a placed
  tile copies its rock. The level editor has the same choice under the selected
  tile, and its **Rock** in a splat map sets what tiles that never chose show.
  Board files store definitions as `@groundsplat` JSON records with `name`,
  `base` (texture 0), `detail` (texture 1), optional `texture2` and `texture3`,
  `mask`, RGB `color`, and optional `body` and `rock`, and tile choices as `@groundpaint`
  records with `cell: [x,y,z]` and `splat` (the map name), `body` and `rock` (the
  tile's own rock and tint), or both, before `@layer 0`.
- The Mesh Decorations tool scans source `assets/` for `.gltf` and `.glb`
  files in developer builds. Any discovered mesh can be selected: an unregistered
  mesh is automatically added to the source and staged manifests, along with
  its external glTF buffer/image dependencies. A glTF using one external
  base-color atlas automatically reuses or registers that texture and binds it
  to the model. Imported decorations set `preserveSourceScale`, so scale
  `[1,1,1]` retains the mesh's exported units and origin instead of fitting
  its bounds into one tile. Meshes can be placed on the top surface under the
  cursor, selected, translated, rotated, non-uniformly scaled, duplicated,
  deleted, and undone. A selected decoration can attach or detach a point
  light and edit all of its lighting and shadow settings in place.
- **Tile Decorations**, next to Mesh Decorations, offers the Blender-authored
  **Pebbles**, **Grass**, **Moss** and **Wooden Fence** sets. Pebbles are a dotted line of
  small grey stones, grass is a loose trail of short slim leaves, and moss is a
  few rounded green lumps. Choose one edge, two adjacent edges, two
  opposite edges, or three edges, then one of four variations or **Random**.
  Random places the variation shown in the hover preview, then chooses a
  different variation for the next placement. **Rotate Left**, **Rotate Right**,
  and `R` while placing turn the brush by 90 degrees; `R` follows the remappable
  editor rotate binding. Over the viewport, rotation works immediately after
  choosing a palette control. Active text fields and open menus retain their
  keyboard input. The diagram shows the
  decorated edges in world directions. Click a tile to place the decoration
  on its top surface. Placement leaves selection unchanged; click a placed
  decoration or its list entry to select it for editing.
  **Cancel Placement** (or Back, `Escape` by default) stops
  the brush; **Place Selected** resumes it. Right-click deselects a placed item.
  Placed tile decorations have their own list and share the mesh transform
  gizmos, duplicate/delete, undo/redo, and document saving. The ground decoration models retain
  their authored tile dimensions and embedded palettes, with each layout
  touching its decorated tile edges. The opposite-edge layout has separate
  bands on both borders and leaves the tile center clear. A complete gallery is
  available in `docs/examples/tile-decorations.scr`.
  **Wooden Fence** places sections of four weathered wooden slats against exposed stone or
  cliff wall faces. Its four variations are intact, crooked, missing slats,
  and broken; **Random** advances to a different variation after each successful
  placement. **Randomize Fences** changes the variations of existing fence parts
  across the document in one undoable edit, preserving their positions and joins.
  Choose the edges and rotate the brush as above, then click a wall.
  Sections follow the wall's slope and corner bevels. Posts and slats are separate
  meshes, with a post at each section end; neighboring sections share posts, so
  any run keeps the pattern **Post - Slats - Post - Slats - Post**. A single click
  adds all needed parts as one undoable edit. With the layer locked, fences belong
  to the supporting wall's layer. Saved fences retain their chosen variations.
  `docs/examples/fences.scr` shows all four variations in continuous runs on
  stone and cliff walls. Editable source is in
  `assets/custom/source/fences/modular_fence_kit.blend`; regenerate the kit with
  `blender --background --python tools/make_fence_models.py`.
- Source saves, runtime mirroring, independent puzzle creation and renaming,
  soft deletion, restore, and guarded permanent deletion are handled by the
  tested editor/project APIs.

## Developer Iteration Tools

To make a level from a terminal, use `sokoban_level_tool` and the game's
`--board` option. They turn a small text drawing into a board, check it, play
moves on it, solve it, take pictures of it and add it to the Maker.
See [docs/level-tools.md](docs/level-tools.md).

The current ground kit and cliff walls share the six-shape neighbor resolver.
Only same-height, opaque, unit-scale tiles in their own terrain family join.
The native ground library contains 240 body GLBs and 310 authored top
surfaces. Three broad shallow chamfer panels per side replace the narrow
toothed edge. A literal lookup serialized from the Blender tops supplies
rendering, shadows and blend-mask picking; world-space paint coordinates
survive rotations. Supported interior ground skips the body draw and uses one
square cap when no diagonal gap requires a concave wedge. Content staging packages
the native meshes and shared PBR
maps without generating ground rim artifacts for boards that use only native ground meshes.
Ground touching another ground cell one layer above, including steps,
diagonal corners and direct stacks, uses square-top variants across its
same-layer connected group. Their full-height rock bodies and flat tops
close gaps between layers while keeping shared edges aligned. Isolated
terrain retains the chamfered profile. Gameplay, editor placement and hover
previews resolve these profiles automatically.
Regular bodies use closed faceted boulders with a square overall outline.
Their recessed backing and original flat Z=0 base retain square contacts for
neighboring and stacked tiles; regular interiors keep only the two base
triangles. Both regular and floating bodies now have closed rock shoulders
that continue directly into the authored beveled or square cap. The earlier
vertical collar above Z=0.78 is removed; horizontal lip seals, cap geometry,
accepted boulder outlines and floating fragments retain their shapes and UVs.
Editable `ShoulderRockNN` groups isolate the new shoulders, which start at
Z=0.4 and finish just beneath the cap lip. Regular bodies are revision 3,
floating bottoms revision 5, with `ShoulderTransitionRevision=1` on both.
`RegularReliefRevision=1` adds sparse, shallow unevenness inside broad regular
`BoulderMassNN` and `ShoulderRockNN` faces. Original vertices and rock edges
stay fixed, preserving the square outline, cap contacts, backing and base.
Triangle interiors receive small inward facets, with sampled depths of
0.0036..0.006 tile units, additionally limited by face width and a 0.0072
hard maximum. Faces close to overlapping rocks are left alone. The twenty
regular interior bodies retain their original two base triangles; floating
bottoms are unchanged by this detail pass.
Unsupported ground selects a floating-island body with a recessed core
derived from the original fractured walls. Unequal closed faceted boulders
embed into the core, forming overlapping side clusters, deep creases and an
irregular rocky underside with varied detached rocks. The authored caps and
shared PBR maps stay intact. All six
connection shapes and ten styles have both top profiles. Hidden connection
planes retain the unit footprint and meet at Z=-0.34 across rotations and
mixed styles. A small lateral compression brings the accepted rock shapes
closer to the tile borders while preserving their facets, UVs and heights.
Below Z=0.78, rocks may overhang by at most 0.04 tile units on exposed sides
only. The new bottom shoulders taper that margin toward zero at their roof;
connected sides retain the unit footprint. Regular shoulders remain inside
the unit footprint. Maximum bottom depth remains one tile, down to Z=-1.
Only the lowest unsupported ground in a stack receives the underside. Static
ground, walls, cliffs and live ice directly below provide
support, including hidden editor layers. Air, water, thin plates and moving platforms
leave the underside exposed. Drawing, shadows, camera framing and thumbnails
include its visual overhang and depth; gameplay cells and editor picking keep
their unit bounds.
Export the 120 current regular bodies with
`tools/sculpt_regular_ground_relief.py` in Blender, then finalize those GLBs
with `tools/finalize_cliff_gltf.py`. Normal export preserves native edits and
leaves bottom exports alone. The explicit `-- --remodel-regular-relief`
option rebuilds the subtle face detail from frozen accepted revision 2
regular bodies in `GroundRegularReliefConstructionSources`, replacing later
regular mesh edits. `tools/validate_current_ground.py` audits the current meshes
and seams using tracked, source-bound evidence, and runs in a clean checkout.
After editing the native source, refresh that evidence with
`tools/snapshot_current_ground.py` in Blender and rerun the current audit.
`tools/validate_regular_relief.py` retains the historical migration proof
against its ignored accepted snapshots. `tools/sculpt_ground_shoulders.py` can still export all 240
native bodies without remodeling. Its explicit shoulder rebuild, earlier
regular/bottom rebuilds and their validators describe historical revisions.
See [the ground source contract](assets/custom/source/ground_modules/README.md)
for Blender editing and export requirements.

### Legacy ground experiments

The **Legacy** geometry controls below apply only to the original ground
source paths and existing experimental fixtures. Native terrain uses its
authored shapes regardless of these settings.

Legacy ground geometry processing removes shared rock sides between adjacent,
opaque, unit-scale ground tiles. It preserves painted tops, bottoms, gameplay
cells and editor picking. Validated source meshes share vertex data across
exposure masks; main rendering and shadows use the same selected indices.
Only the old `custom/pbr/models/GroundRock01–10.glb` source family participates.
Native ground modules, custom models,
scaled or transformed ground, animated objects and isolated editor previews
retain their complete geometry. A shared side remains visible until the
neighbor's actual mesh is resident and validated.

The current rendered view supplies a cached boundary description with exposed
sides, diagonal neighbors and convex/concave corners. Gameplay, the editor and
puzzle previews keep separate caches. Changes to eligible ground cells, model
assignments, layer visibility or overworld screen visibility rebuild it;
tile ordering, paint colors and unrelated actors reuse it. Edits and move/delete
previews therefore update boundaries automatically. Cache storage is retained
across frames. Content builds save processed rim caps automatically; edited or
newly exposed boundaries regenerate when their exact geometry inputs differ
from the bake.

Scene preparation also caches the completed rim surfaces: world-space vertices,
facet normals and wall-blend weights. Main rendering, ground picking and shadows
consume the same geometry. Terrain, model, resolved boundary/profile and elevation
changes update the affected surfaces; tile ordering, camera movement and painting
reuse them while projection and material bindings still refresh each frame.
Gameplay and puzzle previews keep separate surface caches. Capacity is retained
across updates, and renderer statistics/evidence report reused/generated surfaces,
cache hits/rebuilds and retained bytes. Canonical gameplay and puzzle previews
can seed these caches from validated build artifacts. Statistics also distinguish
active baked surfaces, imports this preparation and cumulative imports.

**Ground Chunks (experiment)** assembles eligible ground tops and rims into
8x8-cell chunks per layer when resolved geometry changes, then uploads each
immutable generation once to device-local vertex/index buffers. The geometry
uses exact matching baked caps where available. Paint, tint and grid bindings
remain per tile and refresh every frame. Main rendering and sun shadows draw
the chunks directly; picking projects their indexed triangles on demand.
Main chunk draws use their completed cap bounds for frustum culling; offscreen
chunks still participate in sun shadows.
The rock bodies continue using the shared exposure-mask index variants.

Chunks are off by default. Enable them with **Smooth Ground Rim** and ground
processing, or launch with `--ground-chunks` using the default rim settings. meshoptimizer v1.3
performs exact full-attribute vertex deduplication, vertex-cache ordering and
vertex-fetch compaction. It preserves triangle winding, normals, wall fade,
material seams and degenerates; it does not simplify geometry. Compare with
`--disable-ground-meshoptimizer` while retaining chunks, then omit
`--ground-chunks` for the individual-cap control. Evidence includes payload
bytes, vertex counts, a 16-entry cache-model ACMR, GPU/staging residency, upload
counts and main chunk draws. ACMR is a model comparison, not a GPU measurement.

This experiment applies to canonical isometric gameplay. Editor drafts and
puzzle previews retain individual caps, and active point-shadow lights select
the existing path for the entire view. Unready uploads, stale keys, ambiguous
cells and invalid materials also retain individual caps. GPU uploads are bounded
to 8 MiB per generation and 32 MiB of retained device buffers, plus transient
staging storage. Replaced buffers retire after upload and referencing frame
fences finish. Chunks are assembled in memory; `.grm` remains the cap artifact
format. Uses meshoptimizer. Copyright (c) 2016-2026, Arseny Kapoulkine; its MIT
license and pinned source notice are packaged under `licenses/`.

The first experiment reduces cap preparation/recording work and chunk payload
size. It remains opt-in: GPU cost increases in the measured overworld view,
and point-shadow support and persisted chunk payloads are follow-up work.

`sokoban_content` compiles the default 0.12/0.10 rim profile into
`geometry/ground/puzzles/puzzleN.grm` and one `geometry/ground/overworld.grm` for
the fully composed overworld. Artifacts contain owning cap vertices, normals and
wall-blend weights; rock body index variants and shader deformation still use
the existing runtime path. The artifact loader checks format/compiler versions,
size bounds, checksum, geometry and a semantic source fingerprint. Unavailable,
stale or invalid artifacts use live generation. Different rim settings, changed
visibility boundaries and editor drafts also retain live generation. Source
puzzle files remain editable, and no manual processing command is required.

Compare it live with **Tuning > Tile Geometry > Process Legacy Ground Geometry**, or
launch a matched evidence capture with `--disable-ground-geometry`.
Render statistics and evidence reports show ground triangles before/after
processing and avoided shadow triangles. Index variants retain the vertex
buffers, add shared index-buffer memory and can split instance batches;
measure memory and draw calls alongside GPU time. Both comparison modes load
the variants; disabling processing restores the complete draw indices.

**Smooth Ground Rim (prototype)** is on by default in the same Tile Geometry
section. Adjust **Rim Width** and **Rim Depth** in tile units. Disable the control
or launch with `--disable-ground-rim` for flat caps; `--ground-rim` explicitly
enables smoothing. It requires ground processing. The defaults are 0.12 tiles wide
and 0.10 tiles deep. These are nominal dimensions: broad, uneven facets vary
the inward width and corner height to match the rock walls' chipped character.
The pattern is anchored to world grid corners, so adjacent model variants join
and the shape stays stable while painting or moving the camera. Exposed outer
borders remain straight between their corner heights, sealing the existing
wall segments; the inner edge has irregular widths and facet breaks. The upper
rock body deforms to meet the painted cap. Paint coordinates and gameplay's
square solid cells remain intact.
Across the rim, the wall's sandstone texture fades into the painted ground,
including its normal and roughness maps. The fade follows the irregular facets
and retains the wall's tile-local texture mapping at the outer border. Flat
ground keeps its existing paint. Missing or unpublished wall textures leave
the painted material in place.
The treatment waits until every participating ground mesh in that view is
resident and validated, keeping neighboring cap and body heights consistent.
Custom meshes and preview tiles remain untreated; continuous curved rims,
arbitrary mesh unions and cross-layer terrain shaping are not implemented.

Use the boundary fixture to inspect isolated tiles, adjacent variants, holes,
convex/concave corners, water and point-light shadows:

```powershell
.\out\dev-fast\RelWithDebInfo\sokoban.exe --smoke-frames 240 --evidence-output out\ground-rim-review --save-directory out\ground-rim-review-save --evidence-ground-rim-fixture --ground-rim
```

Use `--disable-ground-rim` for the flat-cap control. Evidence reports record requested
settings, resolved rim tiles, draw-budget fallback, and boundary-cache hits,
rebuilds and retained bytes. Large views that exceed the shared draw budget
fall back to flat ground as a whole before recording. The prototype
adds cap geometry, so compare total triangles, draw calls and timings alongside
the ground-body triangle counters.

### Build tools

The `dev` and `dev-fast` builds add these to the workspace:

- **Live profiler.** The Profiler tab charts total CPU, renderer CPU, and GPU
  frame time against an adjustable budget; shows a thread-aware CPU flame
  chart and exclusive/inclusive hot-path table; breaks CPU command recording
  and Vulkan timestamp queries down by render phase; and tracks process
  memory, CPU frame-arena reservations, model geometry payload and buffer
  capacity, VMA allocations, peaks, churn,
  fragmentation, and per-heap budget
  pressure. Its ranked optimization candidates use those same measurements
  to call out CPU/GPU budget overruns, synchronization, dominant passes,
  submission granularity, cache reuse, jitter, and memory pressure. Capture
  can be paused or cleared, and **Export Chrome trace**
  writes the bounded 240-frame history to `profiling/cpu-trace.json` for
  Chrome or Perfetto. Add `SOKOBAN_PROFILE_SCOPE("Name")` to any engine scope
  that needs to appear in the timeline; task-system work is collected by
  thread and scopes that cross frame boundaries are retained.
- **Shader hot reload.** Saving a file under `shaders/` recompiles it with the
  build's `glslc` and flags, writes the new SPIR-V into the staged asset
  tree, and rebuilds the renderer's pipelines at the next frame boundary.
  Editing a file in `shaders/include/` recompiles every shader. F6 or
  **Shaders > Recompile All** forces a full pass. A compile error leaves the
  last good shaders running and shows the compiler's message over the game
  and in the Shaders tab.
- **Tuning tab.** Values declared with `SOKOBAN_TUNABLE_*` in a
  `*Config.hpp` header (see `src/engine/Tuning.hpp`; fog of war, the island
  mist, the cloud light, the wind, the ambient motes and bloom use it today) can be edited while the game runs. **Save to header** writes the
  edited literals back into that header, so the next build compiles them as
  the new defaults. Builds without developer tools compile the same
  declarations as plain `constexpr` constants.
- **Lighting panel.** Tune warm sun and cool ambient fill, plus live
  **Diffuse Softness**, **Normal Detail**, and **Roughness Floor** sliders.
  Defaults live in `src/engine/render/LightingConfig.hpp`; these controls
  are separate from the Tuning tab's **Save to header** registry. The
  **Island Mist**, **Cloud Light**, **Wind** and **Ambient Motes** switches
  are here too; their own values are in the Tuning tab. Water has
  its own `WaterConfig.hpp`, and sky colors live in its shader. See
  [stylized rendering](docs/stylized-rendering.md) for tuning and limits.
- **Source watcher.** Every half second the game checks the source
  `campaign/` tree, `assets/manifest.json`, `assets/animation_catalog.json`
  and every texture the manifest names, and applies edits made outside the
  game:
  - A campaign board (`.scr`) or metadata file (`.json`) is mirrored into the staged tree. The editor
    reloads it if it is the open document and has no unsaved changes (it
    keeps an unsaved draft and says so in the Log). If you edit the layout of the puzzle you are playing, it restarts with your changes.
  - A texture is re-read and replaces the GPU copy in place.
  - A manifest edit that only changes tile scales or sound and music
    volumes applies live. Anything structural (a model, texture, animation,
    role or tile model) shows "needs a restart" in the Asset Manifest tab.
  - The animation catalog is reloaded unless the Animation tab has unsaved
    edits.
  - Models are not reloaded; restart for those.
- **Editor setup.** Launching the last editor document with `--edit` can
  restore its tool and layer from `dev-session.json`. Toggle this in the
  **Session** menu.

Launch options for jumping straight to what you are working on:

| Option | Effect |
| --- | --- |
| `--continue` | Explicitly request the default gameplay launch. |
| `--title` | Launch with the start menu open over the campaign. |
| `--puzzle <id>` | Continue, then enter the puzzle with that ID. Developer builds only (`dev` and `dev-fast`). |
| `--edit <path>` | Continue, then open a puzzle document in the editor, e.g. `--edit campaign/puzzles/puzzle17.scr`. Developer builds only (`dev` and `dev-fast`). |

In Visual Studio's Open Folder mode, add arguments with the startup item's
**Debug and Launch Settings** (`launch.vs.json`, kept under `.vs/`).

## Solutions

In a developer build, solve a puzzle from its authored starting positions to
record a solution for CI.

1. In Maker, choose **Test Play** on a puzzle draft, or start **Test Play** on
   its overworld and enter the linked **Puzzle Selector**. Both routes start
   the puzzle at its authored hero positions. A fresh attempt in campaign
   play, a `--puzzle <id>` launch, and **Play Draft** in the developer Puzzle
   Editor also support recording.

   ```powershell
   .\out\dev\Debug\sokoban.exe --puzzle 17
   ```

2. Solve the puzzle. The developer build captures controls and simulation
   timing through the first winning frame. A worker replays the run and
   keeps the shortest passing recording, even on boards with continuous
   movement. Check the Log or **Puzzle Editor > Solutions** for the result.
3. Review the recorded file in `solutions/` and run the coverage audit before
   merging.

   ```powershell
   cmake --build --preset dev --target sokoban_tests
   ctest --preset dev -R '^solution_replay$' --output-on-failure
   ```

If the puzzle's gameplay digest matches a puzzle already in the repository
campaign, its verified recording goes straight to `solutions/puzzle<ID>.solution`.
Otherwise it stays in `solutions/drafts/<digest>.solution`, which Git ignores.
To bring a new Maker layout and its recording into CI, attach the saved puzzle
to the Official Campaign and choose **Campaigns → Publish to Repository**.
After publication, the store promotes the matching draft recording to the
published puzzle ID. **Save** and **Save Campaign for Play** keep Maker changes
local. Saving a matching layout to the repository from the developer Puzzle
Editor also promotes its recording. Shipping builds use **Test Play** to try
drafts and keep the repository solution store untouched.

In a developer build, **Play Solution** beside **Test Play** in Maker plays the
recorded solution of the open puzzle. It leaves out what was undone, started over
or walked in vain. The timeline below the board has a cell for each move: click
one, or drag along them, to see the board after that move. The buttons under it,
from left to right, go to the start, step back, play or pause, step forward and go
to the end. The left and right arrows and the move keys step too, and repeat while
held, **Undo** steps back, **Confirm** plays or pauses, and **Restart** plays it
from the start. If the layout has no
recording of its own, it tries the ones made under the same draft name, and says
so when none of them solves the puzzle. A board that never comes to rest, such as
one with a current that goes round, is shown exactly as it was recorded, and
stands still while it is paused.

When a new recording takes the filename of an older layout,
the older recording moves to `drafts/` and can return if the layout is
restored. Smoke and evidence runs leave the store untouched.

The `solution_replay` audit is read-only and runs in the required CI test
configurations. It fails for missing, stale, malformed, or failing recordings.
Format 6 records the draft or campaign mode, the controls and elapsed
simulation time for each frame, and the input count and full mechanical state on
the first winning frame. The time is what passed in the simulation, so fast and slow time
are already in it, and `q` marks a frame in which the hero runs. The verifier plays the frames through the gameplay loop
and checks the winner's state, active hero controller and automatic-motion setting.

Each recording has a gameplay digest covering the puzzle layout, characters,
devices and their links. Camera and decoration edits preserve the digest.
See [the first campaign recording](solutions/puzzle0.solution) for a
complete example.
Play through the puzzle again to replace a recording invalidated by a
gameplay change.

## Content Pipeline

The current model material pass, its coverage and regeneration commands are
documented in [PBR art pass](docs/pbr-art-pass.md), including terrain maps,
ground material blending, and the remaining procedural-surface art gaps.

`assets/manifest.json` is the strict, versioned source of runtime models,
textures, animations, sounds, music, tile visuals, and material behavior. A
normal build runs `sokoban_content`, validates all reachable content, compiles
shaders and ground rim artifacts, and stages the required files beside the
executable. Generated geometry is included in the package's `content.index`.

The Developer Tools `Asset Manifest` tab's `Sounds` section supports
native file selection through `Browse` and `+ File`. Files outside `assets/`
are copied into `assets/custom/audio/` with unique names. `Play` auditions the
selected file immediately through the game's audio engine, using the sound
set, sound-effects, and master volumes; `Stop Preview` ends the audition.
Selections can be previewed before saving. `Save` also copies selected sounds
into staged runtime assets. New sound sets start empty, and empty sets or
missing sound files do not block builds; staging warns and skips missing sound
files. Other required assets and sound path containment remain validated.

Gameplay sounds include portal travel, gates opening/closing, minecart gate opening, rotator turns,
pressure plate press/release, button pulses, directional lever toggles, lock
engagement/release, goal entry/exit, and mirror activation. Carts and elevators
have departure/arrival accents, cart gates close as the rear clears, robots
acknowledge blocked reversals, ladder climbing has timed rung contacts, and
successful Bard aura displacement has its own cue while the Bard is controlled.
Combat adds turret flame bursts, enemy hit accents, hero death, void falls,
enemy/turret destruction, and protected-hit responses. Landings distinguish
heroes, stone/crystal, metal, wood and ice; splashes distinguish light and heavy
units, and skipping stones sound at their water contacts. Water rings and sounds
share the same contact calculation. Witch exchanges, crystal formation/release,
wardrobe changes and Cleric gravity-protection changes have distinct cues.
`minecart-travel` and `elevator-moving` loop only
while their platforms visibly move, with short start/stop fades. Robot travel,
ice sliding and lily-pad drift have separate movement beds, excluding carried,
airborne, deferred, reversed and restart motion. One-shot
mechanic cues are transient and do not replay from undo or saved history.
They carry their source position, entity identity when applicable, material,
and intensity through scheduling and playback. Each sound set has eight
independent playback voices sharing decoded sample data; a full pool replaces
its oldest request. Loop playback uses separate cursors. Accepted undo and restart
cancel active and delayed one-shots, then play a single acknowledgement. Holding
a key without an accepted operation stays quiet. Blocked steps use the visual
bump's existing repeat throttle; hero switches, book opening/closing and page
turns acknowledge actual changes. World entry, return and first discovery have
distinct accents. World replacement cancels world effects while allowing
completion rewards and transition accents to finish.
Completion sounds play on a new forward solve, and the campaign reward plays
when the last outstanding target is completed. Loading a solved checkpoint and
reversing a solve do not replay rewards. Restart uses a transient silent-reset
flag, so restoring the initial board does not imitate new gameplay outcomes.

Footsteps follow the same rendered foot contacts as walking dust, independently
of whether dust is enabled. A grounded movement cadence remains available while
a hero's skeleton or animation data is unavailable. Carried, sliding, airborne
and reversed movement does not generate footsteps. Stone dragging follows actual
stone and crystal motion in contact with ground, including movement caused by
mechanisms; other pushed objects, ice, water and platform rides do not use the
stone scrape. Options > Audio exposes separate master, music and sound-effects
volume controls, saved in the shared settings profile.

The original WAV effects in `assets/custom/audio/` can be regenerated with
`python tools/generate_mechanic_audio.py` (NumPy required); both movement loops
use periodic synthesis for seamless playback.
Combat, impact, spell and completion effects are generated separately with
`python tools/generate_gameplay_audio.py`; `--check` verifies their deterministic
PCM without writing files.
Interaction, UI and movement-bed effects are generated with
`python tools/generate_feedback_audio.py`; its `--check` also verifies exact PCM.

Title, Options and Maker emit semantic navigation, confirmation, back,
adjustment, binding acceptance and error sounds through the sound-effects
volume. Hover, disabled controls and unchanged values stay quiet; pointer
slider drags sound once on their first value change, and Maker brush strokes
sound once when a changed stroke commits.

Portals and conveyor belts also have atmospheric loops (`portal-ambience` and
`conveyor-ambience`). They follow the controlled hero's animated position,
including height: silent at or beyond two tiles, half volume at one tile,
and the sound set's full volume on its tile. All matching tiles share one loop
at the nearest tile's volume, so long belts and nearby parallel belts do not
stack voices or become louder. Brief fades smooth entering/leaving range and
hero switches. Menus, world transitions, editor mode and suspension stop these
loops; loading another board or draft rebuilds the emitter positions.

In the Asset Manifest sound editor, enable `Atmospheric loop` and choose its
`Tile source`, `Audible distance (tiles)`, `Full-volume distance (tiles)`, and
`Falloff exponent`. An exponent of 1 gives linear falloff; higher values fade
faster. These settings and the set volume take effect after `Save` without
restarting. In JSON they live in the sound entry's optional `atmosphere`
object (`source`: `portal` or `conveyor`, `audibleDistanceTiles`,
`fullVolumeDistanceTiles`, `falloffExponent`). The full-volume distance must be
non-negative and less than the audible distance, and the exponent positive.
Atmospheric sounds still use the global sound-effects and master volume.

Selecting a bard replaces the puzzle soundtrack with `Alpha Dance.ogg`, using a
0.6-second crossfade in both directions. Switching to another hero restores
the puzzle soundtrack. Every shipped puzzle has an assigned track. Title and
Maker editing use the default soundtrack. A shipped puzzle keeps its assigned track when attached to another campaign. Playtests honor the active character.
Unmapped puzzles or unreadable tracks fall back to puzzle 0, then the lowest
loaded general puzzle track; only an entirely unavailable general soundtrack
fades to silence. Repeated
requests and rapid switches keep playing tracks' positions and fade levels.
Character music is declared with `"character": "bard"` instead of `"puzzle"`
in a manifest music entry. The Music editor's `Character soundtrack` option
exposes the selector and track volume; playback uses the music and master
volume controls. Character tracks also apply to editor draft playback.

`assets/animation_catalog.json` is the source of truth for animation usage,
playback tuning, and animation ordering. Each manifest animation records its
validated source duration and a global speed. Every code-declared semantic use
such as `player.idle` or `enemy.attack` selects a clip, contributes its own
speed multiplier, and may own normalized timeline events. A use may declare a
`startAfter` gate naming an event on another use. The shipped catalog places
`attack-connected` at 90% of `enemy.attack` and gates `player.death` on it;
drowning and other deaths without a concrete attacking enemy still begin
immediately.

Developer builds expose all of this in the Developer Tools `Animation` tab. The
Timeline Events section first presents a selected semantic use and its named
event list. `Edit` and `Add New Event` open a focused editor with preview
visibility, playback/frame-step controls, and one scrubber showing both source
seconds and normalized percentage. `Add at Cursor` commits the entered name at
that position. Its clip, cursor, and playback state are independent from the
free-form Animation Preview below it. That browser can
select a skinned manifest model and any source glTF/GLB animation, render that
pairing on an isolated 3x3 stage, and provide play/pause, looping, speed,
frame-step, and exact timeline scrubbing controls. The content build rejects
missing, duplicate, cyclic, or stale uses, gates, source durations, and clips.
`Save Animation Catalog` atomically writes the source catalog and mirrors it
into the running Visual Studio build's staged assets, so tuning survives an
immediate restart without requiring a rebuild.

Models default to normalized unit-tile geometry. Set
`"preserveSourceScale": true` on free-form scenery that should retain its
authored dimensions and origin. Automatic decoration import currently binds
single external base-color atlases; multi-atlas or embedded-image GLTF/GLB
materials still require explicit manifest material entries.

```powershell
cmake --build build --config Debug --target sokoban_content
```

Outside the shipping presets, staging is incremental
(`SOKOBAN_INCREMENTAL_CONTENT`). The tool still collects and validates the
inventory on every build, but it leaves the staged tree alone when a record
beside it (`assets.stage-record`) shows that no source file, the tool, and the
staged `content.index` have changed. A skip also validates package coverage and
sizes, parses every ground artifact and compares its semantic fingerprint with
the current source ground. Missing, corrupt or stale derived geometry triggers
a clean restage, including ground edits that preserve file size and timestamp.
When a stage does run, BC7 textures come
from a per-configuration cache in the build tree (`content-cache/<config>/`),
keyed by the bytes of every file a texture reads, so only changed textures are
re-encoded. Deleting the cache is always safe. The shipping presets turn both
off and stage from scratch.

The game loads from the staged `assets/` tree. Runtime asset requests are lazy;
CPU decoding uses the task system, while uploads and publication are bounded
per frame by a time budget, larger while the frame on screen is missing
assets. The renderer requests the assets in the visible frame, including
only the visible overworld neighborhood, and those load first. A world also
warms what it will need but is not drawing yet, such as action clips, behind
the visible set. A puzzle requests the ground and cliff bodies its board
draws, not for every body of each variant; the editors warm every body of
the variants on the board, because an edit changes the bodies around it.
Speculative prefetch begins after the first draw. In the overworld it covers
what one step across a screen seam would bring into view, then the
selectable puzzles on the active overworld screen. The title warms its saved puzzle, or the overworld screens
around the saved one, without loading the whole campaign. The log reports
`Visible assets ready` and `Asset queue drained` with frame counts and
milliseconds when streaming ends.
Editor thumbnails are requested only for visible palette rows and load one
per later frame, using a swatch while pending. Hidden editor tabs stay lazy.
Decoration model references
participate in the same requirement collection, validation, staging, and
prefetch path as gameplay models.

## Architecture

- `src/engine/Rules.*`: pure gameplay rules over `Puzzle` and `GameState`.
- `src/engine/Solution.*`, `SolutionStore.*`, and `SolutionCoverage.*`:
  deterministic playback and capture, recording placement by gameplay
  digest, and the campaign coverage audit.
- `src/engine/GameplaySession.*`: commands, timing, state, and undo history;
  committed actions retain a semantic presentation timeline so undo can replay
  movement and actor animations in their exact reverse order.
- `src/engine/GameplayPresentation.*`: interpolation, visual animation, and
  forward/reverse evaluation of recorded action timelines.
- `src/engine/AnimationCatalog.*`: strict semantic animation bindings plus
  source durations, timeline events, start gates, global/per-use playback
  speeds, and atomic JSON persistence.
- `src/engine/AnimationEventSequencer.*`: Vulkan-free, actor-instance-aware
  timeline event evaluation.
- `src/engine/AnimationCatalogEditor.*`: headless dirty/reload/save workflow
  that keeps source and staged runtime catalogs synchronized.
- `src/engine/AnimationPreviewScene.*`: Vulkan-free construction of the
  isolated 3x3 animation-authoring stage.
- `src/engine/PuzzleEditor.*`: headless document, history, validation, and
  transactional project filesystem operations.
- `src/engine/DecorationMeshCatalog.*`: Developer-authoring discovery of source
  GLTF/GLB files and their manifest-registration state.
- `src/engine/DecorationAssetRegistry.*`: headless automatic manifest
  registration and staged dependency mirroring for selected decoration meshes.
- `src/engine/Application.*`: composition, SDL event loop, and lifecycle.
- `src/engine/ui/`: reusable player-facing UI and pure menu reduction.
- `src/engine/ui/FontAtlas.*` and `TextLayout.*`: UTF-8
  shaping, font fallback, text measurement, glyph caching and analytic icons.
- `src/engine/render/`: Vulkan-free scene preparation plus decomposed Vulkan
  device, swapchain, pass, descriptor, model, pipeline, and recorder owners.
- `src/engine/TaskSystem.*`, `AsyncSaveStore.*`, and `LogQueue.*`: background
  work for assets, persistence, and bounded asynchronous logging.
- `shaders/`: GLSL compiled to SPIR-V by CMake.
- `tests/`: SDK-independent regression suites, Vulkan fixtures, allocation
  checks and the dedicated performance runner.

Source assets and their licenses, authored `campaign/`, recorded `solutions/`,
maintained `docs/` and examples, build/CI configuration, and tools belong in
source control. Keep generated reports, screenshots, test output and temporary
probes under ignored `out/` or a build directory. Dated reviews and completed
implementation history remain available through Git history.

See [HANDOFF.md](HANDOFF.md) for implementation invariants, current limitations
and guidance for continuing development.

Crystal authoring: Crystal and Skipping Crystal appear beside the rock brushes
in the puzzle editor. They share Rock and Round Rock movement respectively;
only the crystal variants can be reflected by mirrors. Since printable grid
symbols are exhausted, board files keep `R` or `\` in the grid and add an
`@crystal {"cell":[x,y,z],"skipping":false}` record before the layers
(`true` for Skipping Crystal). Existing `b` buttons and `g` minecart gates
retain their meanings. The editor writes these records automatically.

Beam emitter authoring: Green Beam Emitter, Orange Beam Emitter, Pink Beam
Emitter, Blue Beam Emitter, Yellow Beam Emitter and Red Beam Emitter are
separate brushes in both editors, and Rotate chooses the way it casts.
In a board file an emitter is the turret that faces the same way
(`n`, `e`, `s` or `w`) plus a
`@beam {"cell":[x,y,z],"color":"green"}` (or `"orange"`, `"pink"`, `"blue"`,
`"yellow"` or `"red"`) record before the layers; the color names the beam
and its power. The editor writes these records automatically. **Beam Emitter Up** and **Beam
Emitter Down** are one brush each, for a lamp that shines straight up or down. Their
records add `"facing":"up"` or `"facing":"down"`. The **Crystal Beam Emitter** brushes have the
same colors and directions but down, and their records add `"crystal":true`.
In Maker, Connect a regular gate to a red beam emitter in either order to
color that gate red. The gate keeps its existing pressure-plate connections;
the emitter supplies the color without becoming a signal source.
Run `python tools/make_beam_emitter_model.py` to rebuild the brass and crystal
emitters, including the unpowered versions.

Gem authoring: Maker includes Gem in Objects and Gem Receiver in Mechanisms.
Board files write `@gem {"cell":[x,y,z]}` over a rock symbol (`R`) and
`@gemreceiver {"cell":[x,y,z]}` over a pressure-plate symbol (`P`). A covered
receiver uses `@plate {"cell":[x,y,z],"tile":"Gem Receiver"}` instead.
These receivers power all beam colors directly and do not use signal links.

Mirror authoring: Mirror and Magic Mirror are two brushes in both editors,
and Rotate chooses the corner each faces. In a board file `1`, `2`, `3` and
`4` are magic mirrors facing north-west, north-east, south-west and
south-east, as they always were. A plain mirror is the same symbol plus an
`@mirror {"cell":[x,y,z],"kind":"plain"}` record before the layers. The editor
writes these records automatically. In saves, recorded solutions and
`assets/manifest.json` a magic mirror keeps the name it had before there were
two kinds, `Mirror North-West` and so on, and a plain one is
`Plain Mirror North-West`; the editors show them as Magic Mirror and Mirror.
A Crystal Magic Mirror is the same symbol with `"kind":"crystal"` in that record.
A vertical mirror of either kind has a record too:
`@mirror {"cell":[x,y,z],"facing":"up","kind":"magic"}`, with `"down"` and
`"plain"` for the others. Its symbol gives the side it looks to: `1` north, `2`
east, `4` south and `3` west. A grate is a `.` with a `@grate {"cell":[x,y,z]}`
record. With a unit, a plate or a conveyor below the bars, the cell has the symbol and the
records of that, and the `@grate` record beside them. A drawing writes `under grate` after
them: `key a  rock on plate under grate`. In the Maker, lock the layer of the grate and
paint in its cell. Their models come from `tools/make_vertical_mirror_models.py` and
`tools/make_grate_model.py`.
The models of the others are generated by `tools/make_mirror_models.py`: the pane leans
back on a plinth with a leg behind it, so the back, which stops a beam, can
be told from the glass at any angle.
