#pragma once

#include "engine/Puzzle.hpp"
#include "engine/TileDecorations.hpp"

#include <vector>

// Decorative fences are laid as sections between posts. These give the pieces
// a brush adds to those already placed: sections where an edge has none, and
// posts where nothing stands yet, so that runs which meet share one.
namespace sokoban::fencePlacement {

// A rustic fence just inside each edge of the tile that the brush covers.
[[nodiscard]] std::vector<Puzzle::Decoration> onGround(
    const std::vector<Puzzle::Decoration>& placed,
    const TileDecorations::Brush& brush, GridPosition3 cell);

// The wooden fence on each exposed face of a stone or cliff wall that the
// brush covers. Nothing where there is no wall or no such face.
[[nodiscard]] std::vector<Puzzle::Decoration> onWall(
    const std::vector<Puzzle::Decoration>& placed,
    const TileDecorations::Brush& brush, GridPosition3 wall, const Puzzle::LayerRows& layers);

} // namespace sokoban::fencePlacement
