# Working on this project

Read [HANDOFF.md](HANDOFF.md) first. It holds the contracts, commands and known
limits, and says where the rest of the documentation is.

## No transient allocations

Code that runs every frame takes nothing from the heap. That covers the game,
the engine, the renderer, the menus, the Maker and the developer tools, on the
main thread and on the workers. "Transient" means storage made for one frame, or
for less, and then thrown away: a local `std::vector`, `std::string`,
`std::map` or `std::function` with a large capture, a container returned by
value, a string joined for a label, a `std::filesystem::path` made to compare
with.

Do not add one, and do not leave one you find. Use, in this order:

1. No storage at all: a `std::span` or `std::string_view` of what exists, a
   visitor, a `constexpr` table, a `std::array` with a known bound.
2. The frame's arena, for what lives until the frame ends:

   | Need | Use |
   | --- | --- |
   | A list with a known bound | `ArenaArray<T>` |
   | A list whose length is not known | `ArenaVector<T>` |
   | A list that is sometimes owned, such as in `RenderFrameData` | `FrameArray<T>` |
   | Text | `trf(arena, ...)`, `trn(arena, ...)`, `joinText(arena, { ... })` |

   Pass the arena down as a parameter. The UI's is `UiContext::frameArena()`;
   building a render frame is given one. A system that is updated outside both
   owns a `FrameArena` and resets it at the start of its update.
3. Storage that is kept and reused, for what must outlive the frame: a member
   that is cleared and filled again, or a cached result worked out again only
   when what it depends on changes.

Allocating is fine for what is not per frame: loading, saving, an edit, opening
a dialog, and a member growing to a size it then keeps. If an event can happen
in many frames of ordinary play, treat it as per frame in new code.

Check it before calling the work done:

- `ctest --preset dev -R allocations` runs `scene_preparation_allocations` and
  `maker_frame_allocations`, which fail on any allocation in a steady frame. Add
  a case there for a new per-frame path.
- `SOKOBAN_TRACK_ALLOCATIONS` builds report the call stack of every allocation
  the running game makes in a frame.

[docs/frame-allocations.md](docs/frame-allocations.md) has the details, and what
still allocates.
