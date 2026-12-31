#pragma once

#include "engine/render/RenderTypes.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <optional>
#include <span>

namespace sokoban {

struct TileModule {
    std::size_t shapeIndex;
    uint32_t quarterTurns;
};

inline constexpr std::array<uint8_t, 6> tileModuleCanonicalMasks { 15, 11, 5, 3, 1, 0 };

[[nodiscard]] constexpr uint8_t rotateTileModuleMask(uint8_t mask, uint32_t turns)
{
    mask &= groundAllSides;
    turns &= 3;
    return static_cast<uint8_t>(((mask << turns) | (mask >> (4 - turns))) & groundAllSides);
}

// Six authored shapes cover every N/E/S/W exposure through cell-center rotation.
[[nodiscard]] constexpr TileModule tileModuleForMask(uint8_t mask)
{
    mask &= groundAllSides;
    for (std::size_t shape = 0; shape < tileModuleCanonicalMasks.size(); ++shape) {
        for (uint32_t turn = 0; turn < 4; ++turn) {
            const uint8_t rotated = rotateTileModuleMask(tileModuleCanonicalMasks[shape], turn);
            if (rotated == mask) return { shape, turn };
        }
    }
    return { 0, 0 };
}

// Resolve connectivity in the authored tile's local frame, then turn the
// selected body back into world space. Symmetric bodies retain the authored
// orientation while asymmetric bodies keep their seam faces at their joins.
[[nodiscard]] constexpr TileModule tileModuleForMask(uint8_t mask, uint32_t authoredQuarterTurns)
{
    const uint32_t authored = authoredQuarterTurns & 3;
    TileModule selected = tileModuleForMask(rotateTileModuleMask(mask, 4 - authored));
    selected.quarterTurns = (selected.quarterTurns + authored) & 3;
    return selected;
}

[[nodiscard]] inline bool tileModuleCellLess(GridPosition3 left, GridPosition3 right)
{
    return left.z != right.z ? left.z < right.z : left.y != right.y ? left.y < right.y : left.x < right.x;
}

[[nodiscard]] inline std::size_t tileModuleCellHash(GridPosition3 cell) noexcept
{
    // Unsigned arithmetic makes negative overworld origins as ordinary as
    // positive cells, and incorporates the layer before the final avalanche.
    uint64_t hash = static_cast<uint32_t>(cell.x) * 0x9e3779b185ebca87ULL;
    hash ^= static_cast<uint32_t>(cell.y) * 0xc2b2ae3d27d4eb4fULL;
    hash ^= static_cast<uint32_t>(cell.z) * 0x165667b19e3779f9ULL;
    hash ^= hash >> 33;
    hash *= 0xff51afd7ed558ccdULL;
    hash ^= hash >> 33;
    return static_cast<std::size_t>(hash);
}

// The cell that far from one, or none past the end of the grid's numbers.
[[nodiscard]] constexpr std::optional<GridPosition3> offsetCell(GridPosition3 cell, GridPosition offset, int layers = 0)
{
    const auto safe = [](int value, int change) {
        return change < 0 ? value > std::numeric_limits<int>::min()
            : change > 0  ? value < std::numeric_limits<int>::max()
                          : true;
    };
    if (!safe(cell.x, offset.x) || !safe(cell.y, offset.y) || !safe(cell.z, layers)) return std::nullopt;
    return GridPosition3 { cell.x + offset.x, cell.y + offset.y, cell.z + layers };
}

// Whether a tile fills its own cell exactly, which is what joins it to the
// cells beside it. A hover preview may float a little above its cell.
[[nodiscard]] inline bool tileFillsCell(const RenderFrameData::Tile& tile)
{
    return !tile.pickOnly && !tile.blurBehind && !tile.modelTransform &&
        tile.size == Vec2 { 1.0f, 1.0f } && tile.height == 1.0f && tile.position == toVec2(tile.cell) &&
        (tile.isEditorPreview || tile.baseElevation == static_cast<float>(tile.cell.z));
}

[[nodiscard]] inline bool tileModuleHasNeighbor(GridPosition3 cell, GridPosition offset,
    std::span<const GridPosition3> sortedOccupied)
{
    const auto neighbor = offsetCell(cell, offset);
    return neighbor && std::ranges::binary_search(sortedOccupied, *neighbor, tileModuleCellLess);
}

// Occupancy comes from emitted cells, so filtered layers/screens leave their
// exposed boundary intact. A hover cell queries this list without joining it.
[[nodiscard]] inline uint8_t tileModuleExposedSides(
    GridPosition3 cell, std::span<const GridPosition3> sortedOccupied)
{
    uint8_t exposed = groundAllSides;
    for (std::size_t side = 0; side < sideOffsets.size(); ++side) {
        if (tileModuleHasNeighbor(cell, sideOffsets[side], sortedOccupied)) {
            exposed &= static_cast<uint8_t>(~(1U << side));
        }
    }
    return exposed;
}

// NW/NE/SE/SW corner bits identify holes whose two incident cardinal cells
// exist but whose diagonal does not. Only ground caps use these corner wedges.
[[nodiscard]] inline uint8_t tileModuleConcaveCorners(GridPosition3 cell, uint8_t exposedSides,
    std::span<const GridPosition3> sortedOccupied)
{
    constexpr std::array<uint8_t, 4> incidentSides { 9, 3, 6, 12 };
    uint8_t corners = 0;
    for (std::size_t corner = 0; corner < cornerOffsets.size(); ++corner) {
        if ((exposedSides & incidentSides[corner]) == 0 &&
            !tileModuleHasNeighbor(cell, cornerOffsets[corner], sortedOccupied)) {
            corners |= static_cast<uint8_t>(1U << corner);
        }
    }
    return corners;
}

} // namespace sokoban
