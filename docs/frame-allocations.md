# Frame allocations

A frame takes nothing from the heap. The rule, and what to use instead, is in
[AGENTS.md](../AGENTS.md). This page is about finding what breaks it, and about
what is outside it.

## The arena types

- `FrameArena` hands out memory by moving a pointer, and takes it all back at
  `reset()`. It never falls back to the heap: with no room it returns null,
  logs once and reports `exhausted()`. No destructor runs, so what goes in it
  must be trivially destructible.
- `ArenaArray<T>` has a fixed capacity. A value past it is dropped and counted.
- `ArenaVector<T>` grows. It grows in place while nothing was allocated after
  it, and otherwise moves and leaves its old storage behind until the reset, so
  fill one list before starting the next where that is easy.
- `FrameArray<T>` is an owning vector, or an `ArenaArray` when it is given an
  arena. Copying one that is in an arena puts the copy on the heap; move it or
  take a reference.
- `trf`, `trn` and `joinText` with an arena first return a `std::string_view`
  (`ArenaText.hpp`).

Views into an arena are good until its reset: the next `beginFrame()` for the
UI's, the next update for a system that owns its own. Copy what must outlive
that. A function that tests and tools also call without an arena takes
`FrameArena* arena = nullptr` and uses `FrameArray`.

## Tests

`scene_preparation_allocations` and `maker_frame_allocations` replace the global
allocation operators, warm a path up, and fail if it allocates at all. The
first covers gameplay updates, building and preparing render frames, effects,
skinning, background islands, menus and the source watcher. The second drives
the Maker through its tools, panels and dialogs. `developer_windows` and
`puzzle_editor_debug_ui` do the same for the developer windows.

```powershell
ctest --preset dev -R allocations
```

MSVC's Debug library allocates for the iterator checks of an empty
`std::vector` or `std::string`. The first suite allows for that by name in the
cases that need it. Read the optimized build's numbers first.

## Finding one in the running game

Configure a build with `SOKOBAN_TRACK_ALLOCATIONS`. It is off by default and
compiles to nothing then.

```powershell
cmake --preset dev-fast -B out/alloc-audit -DSOKOBAN_TRACK_ALLOCATIONS=ON
cmake --build out/alloc-audit --target sokoban
$env:SOKOBAN_ALLOCATION_WARMUP = 400
$env:SOKOBAN_ALLOCATION_FRAMES = 1000
$env:SOKOBAN_ALLOCATION_REPORT = "out/allocations.txt"
.\out\alloc-audit\RelWithDebInfo\sokoban.exe --save-directory out\alloc-state --puzzle 6
```

- `SOKOBAN_ALLOCATION_WARMUP`: frames before the first one counted; 600 if unset.
- `SOKOBAN_ALLOCATION_FRAMES`: the frame at which the game stops by itself; no
  limit if unset. The warmup is part of it.
- `SOKOBAN_ALLOCATION_REPORT`: where the report goes; `frame-allocations.txt` in
  the working folder if unset. (Only Windows reads it.)

The report lists each call stack with the number of frames it allocated in, how
often and how many bytes, the frame thread's first. A name is the nearest public
symbol, so a function in an anonymous namespace shows as a neighbour of it.

`frames` tells the two kinds apart. A stack in every frame is a transient
allocation. One in a few frames belongs to an event.

## What still allocates

These are outside a steady frame, and allocate in the frame they happen in:

- **An action of the simulation.** Planning, committing and presenting a move,
  a robot's step, a ride or a volley copies `GameState`, whose lists are
  `std::vector`s, and builds the action's plan, reservations and sounds. So
  does working out the activation preview of a new state, once for each state.
  The overworld, with its patrolling robots, allocated in a tenth to a sixth of
  the frames measured.
- **A checkpoint or a save**, which copies the session and writes a profile.
- **The Maker's Problems panel**, when the board changes, and once a second on
  an overworld whose selectors name saved puzzles, to look at their files.
- **Recording or replaying a route** (`--record-route`), a developer's tool that
  writes a digest of the whole state as JSON every frame. Measure without it.
- **An edit**, opening a dialog, loading, and an asset arriving.
- **The log's queue and the scene preparer's buffers**, on their own threads,
  until they have grown to the size they keep.
