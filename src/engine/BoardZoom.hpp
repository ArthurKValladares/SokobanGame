#pragma once

#include "engine/Math.hpp"

#include <cstdint>

namespace sokoban {

// The size a board is framed at: the `@zoom` record. The camera fits this box
// of cells instead of everything on the board, so tiles may be added around
// the edges without moving it. A board without one is framed automatically
// (Puzzle::automaticZoom).
struct BoardZoom {
    static constexpr float minimumScale = 0.1f;
    static constexpr float maximumScale = 10.0f;

    // The box's first cell. It may start or end outside the board, which the
    // author can shrink later.
    GridPosition3 cell {};
    uint32_t width = 1;
    uint32_t height = 1;
    uint32_t depth = 1;
    // Grows the framed width and height around the middle of the box, so the
    // zoom can be set finer than one tile without losing the box itself.
    float scale = 1.0f;

    // Stretches the box over `added` as well.
    void include(GridPosition3 added);

    // The framed size along the longer side, which is what the editors'
    // sliders set. Setting it keeps the shape and the middle of the box, and
    // stops at tenths of a tile so that it can return to the size it started
    // at.
    [[nodiscard]] float framedTiles() const;
    void setFramedTiles(float tiles);
    // The next whole size up and down, from between two of them as well.
    [[nodiscard]] float nextWholeTile() const;
    [[nodiscard]] float previousWholeTile() const;
    // The sizes to offer for this zoom on a board that would be framed at
    // `automatic`. The camera stands back in proportion to the size, so a
    // much smaller one would put it in among the board's outer tiles.
    struct TileRange {
        float least = 0.0f;
        float most = 0.0f;
    };
    [[nodiscard]] TileRange tileRange(const BoardZoom& automatic) const;

    [[nodiscard]] float framedWidth() const { return static_cast<float>(width) * scale; }
    [[nodiscard]] float framedHeight() const { return static_cast<float>(height) * scale; }
    [[nodiscard]] bool valid() const noexcept;

    bool operator==(const BoardZoom&) const = default;
};

} // namespace sokoban
