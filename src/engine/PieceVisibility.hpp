#pragma once

#include "engine/Puzzle.hpp"

#include <vector>

namespace sokoban {

// How much of a piece the player sees when a level begins, from where the
// game's camera stands. Worked out from boxes instead of the models, so it is
// a close estimate that needs neither assets nor a window.
struct PieceView {
    GridPosition3 cell {};
    TileType tile = TileType::Air;
    // Of the sides that face the camera, from 0 to 1.
    float visible = 1.0f;
    // The same if everything that can move were gone.
    float visiblePastUnits = 1.0f;

    // The game outlines a piece through what is in front of it once this
    // little of it shows (render/OutlineConfig.hpp), as nobody finds it
    // otherwise.
    static constexpr float hardToSee = 0.25f;
    [[nodiscard]] bool hidden() const { return visible <= hardToSee; }
};

// Every piece that a level is played with, by layer, row and column. What
// stands on a plate does not count as hiding it.
[[nodiscard]] std::vector<PieceView> pieceViews(const Puzzle::Definition& definition);

} // namespace sokoban
