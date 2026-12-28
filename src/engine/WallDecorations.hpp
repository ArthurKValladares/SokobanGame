#pragma once

#include "engine/Puzzle.hpp"

#include <vector>

namespace sokoban {

// A decoration that looks like a wall, a fence or a bank of rubble where a hero
// can walk through it, also down from a ledge. Nothing stops there, though it
// looks as if it would.
struct LooseWallDecoration {
    std::size_t decoration = 0;
    // The two cells that it seems to divide.
    GridPosition3 cell {};
    GridPosition3 beyond {};

    bool operator==(const LooseWallDecoration&) const = default;
};

// Those of `definition`, in the order of its decorations. A wall decoration
// belongs right beside a static block or at an edge of the level
// (docs/level-decorating.md).
[[nodiscard]] std::vector<LooseWallDecoration> looseWallDecorations(const Puzzle::Definition& definition);

} // namespace sokoban
