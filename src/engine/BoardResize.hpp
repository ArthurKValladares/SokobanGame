#pragma once

#include "engine/Math.hpp"

#include <cstdint>

namespace sokoban {

// Where a resize adds cells to a board or takes them from it, along one axis:
// at its first column or row (left, top), its last (right, bottom), or both.
enum class BoardResizeSide : uint8_t { Start, Both, End };

// A board's new bounds, in the cells it had before. The first cell is negative
// when columns or rows are added on the left or at the top.
struct BoardResize {
    GridPosition origin {};
    GridPosition size {};

    // Both sides change by the same number of cells, so `Both` needs a length
    // that differs from the old one by an even number (see reachableLength).
    [[nodiscard]] static constexpr int originFor(int before, int after, BoardResizeSide side)
    {
        const int removed = before - after;
        return side == BoardResizeSide::Start ? removed : side == BoardResizeSide::Both ? removed / 2 : 0;
    }

    // `length`, or the next length further from `before` that the chosen side
    // can reach. It comes back toward `before` only at the limits.
    [[nodiscard]] static constexpr uint32_t reachableLength(
        uint32_t before, uint32_t length, BoardResizeSide side, uint32_t least, uint32_t most)
    {
        if (side != BoardResizeSide::Both || (before % 2) == (length % 2)) return length;
        const bool grows = length > before;
        if (grows ? length < most : length <= least) return length + 1;
        return length - 1;
    }

    [[nodiscard]] constexpr bool contains(GridPosition3 cell) const
    {
        return cell.x >= origin.x && cell.y >= origin.y &&
            cell.x < origin.x + size.x && cell.y < origin.y + size.y;
    }

    bool operator==(const BoardResize&) const = default;
};

} // namespace sokoban
