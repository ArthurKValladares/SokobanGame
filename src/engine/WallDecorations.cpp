#include "engine/WallDecorations.hpp"

#include "engine/Lookup.hpp"
#include "engine/Math.hpp"
#include "engine/TileDecorations.hpp"
#include "engine/TileTypes.hpp"

#include <array>
#include <cmath>

namespace sokoban {
namespace {

uint8_t quarterTurnsOf(float degrees)
{
    const long turns = std::lround(degrees / 90.0f) % 4;
    return static_cast<uint8_t>(turns < 0 ? turns + 4 : turns);
}

// The sides of `cell` that a decoration stands along, a bit for each in the
// order of sideOffsets.
uint8_t sidesOf(const Puzzle::Decoration& decoration, const TileDecorations::Entry& entry, GridPosition3 cell)
{
    if (!TileDecorations::isSectionStyle(entry.style)) {
        return TileDecorations::edgeMask({ .style = entry.style, .layout = entry.layout,
            .quarterTurns = quarterTurnsOf(decoration.rotationDegrees.z) });
    }
    // A section of a fence stands on the line itself.
    const float x = decoration.position.x - static_cast<float>(cell.x);
    const float y = decoration.position.y - static_cast<float>(cell.y);
    const std::array distances { y, 1.0f - x, 1.0f - y, x };
    std::size_t nearest = 0;
    for (std::size_t side = 1; side < distances.size(); ++side) {
        if (distances[side] < distances[nearest]) nearest = side;
    }
    return static_cast<uint8_t>(1U << nearest);
}

// The tile of a cell, where the water that fills a layer counts as well.
TileType tileOf(const Puzzle::Definition& definition, GridPosition3 cell)
{
    const TileType tile = Puzzle::authoredTile(definition.layers, cell);
    const bool filled = tile == TileType::Air && definition.waterLayer && cell.z == static_cast<int>(*definition.waterLayer);
    return filled ? TileType::Water : tile;
}

bool isBlock(TileType tile) { return tileTypeIsWall(tile) || tileTypeIsGround(tile); }

// Whether a hero who comes into `cell` is on floor, there or after a fall. A
// hero survives a fall from any height, but neither water nor the void.
bool landsOnFloor(const Puzzle::Definition& definition, GridPosition3 cell)
{
    if (isBlock(tileOf(definition, cell))) return false;
    for (--cell.z; cell.z >= 0; --cell.z) {
        const TileType below = tileOf(definition, cell);
        if (below != TileType::Air) return !tileTypeIsWater(below);
    }
    return false;
}

bool standsOnFloor(const Puzzle::Definition& definition, GridPosition3 cell)
{
    return tileOf(definition, { cell.x, cell.y, cell.z - 1 }) != TileType::Air && landsOnFloor(definition, cell);
}

bool hasFence(const Puzzle::Definition& definition, GridPosition3 cell, std::size_t side)
{
    constexpr std::array tiles { TileType::FenceNorth, TileType::FenceEast, TileType::FenceSouth, TileType::FenceWest };
    const auto edge = Puzzle::Fence { .cell = cell, .tile = tiles[side] }.edgeKey();
    return contains(definition.fences, edge, &Puzzle::Fence::edgeKey);
}

// Whether the level goes on where the water beyond this side ends. What sinks in
// it can be walked on, so this is no edge of the level.
bool isChannel(const Puzzle::Definition& definition, GridPosition3 cell, GridPosition offset)
{
    const GridPosition3 water { cell.x + offset.x, cell.y + offset.y, cell.z - 1 };
    if (!tileTypeIsWater(tileOf(definition, water))) return false;
    for (cell = cell + offset; tileTypeIsWater(tileOf(definition, { cell.x, cell.y, cell.z - 1 })); cell = cell + offset) {
        const auto& rows = definition.layers[static_cast<std::size_t>(cell.z - 1)];
        if (cell.x < 0 || cell.y < 0 || cell.y >= static_cast<int>(rows.size()) ||
            cell.x >= static_cast<int>(rows[static_cast<std::size_t>(cell.y)].size())) return false;
    }
    return isBlock(tileOf(definition, cell)) || landsOnFloor(definition, cell);
}

// Whether a hero at the height of `from`, or on a ledge above it, can walk over to
// `to` or drop down there.
bool canWalk(const Puzzle::Definition& definition, GridPosition3 from, GridPosition offset)
{
    const GridPosition3 to = from + offset;
    if (standsOnFloor(definition, from)) return landsOnFloor(definition, to) || isChannel(definition, from, offset);
    if (!landsOnFloor(definition, to)) return false;
    // The top of ground is a ledge. Nobody walks on the top of a wall.
    for (int z = from.z + 1; z <= static_cast<int>(definition.layers.size()); ++z) {
        if (isBlock(tileOf(definition, { to.x, to.y, z }))) return false;
        if (tileTypeIsGround(tileOf(definition, { from.x, from.y, z - 1 })) &&
            standsOnFloor(definition, { from.x, from.y, z })) return true;
    }
    return false;
}

bool canCross(const Puzzle::Definition& definition, GridPosition3 cell, std::size_t side)
{
    const GridPosition offset = sideOffsets[side];
    return !hasFence(definition, cell, side) &&
        (canWalk(definition, cell, offset) || canWalk(definition, cell + offset, sideOffsets[(side + 2) % 4]));
}

} // namespace

std::vector<LooseWallDecoration> looseWallDecorations(const Puzzle::Definition& definition)
{
    std::vector<LooseWallDecoration> loose;
    for (std::size_t index = 0; index < definition.decorations.size(); ++index) {
        const Puzzle::Decoration& decoration = definition.decorations[index];
        const auto* entry = findIn(TileDecorations::catalog, decoration.model, &TileDecorations::Entry::model);
        if (!entry || !TileDecorations::looksLikeWall(entry->style)) continue;
        // One that was sunk a little still stands on the same floor.
        const GridPosition3 cell { static_cast<int>(std::floor(decoration.position.x)),
            static_cast<int>(std::floor(decoration.position.y)),
            static_cast<int>(std::floor(decoration.position.z + 0.25f)) };
        const uint8_t sides = sidesOf(decoration, *entry, cell);
        for (std::size_t side = 0; side < sideOffsets.size(); ++side) {
            if ((sides & (1U << side)) == 0 || !canCross(definition, cell, side)) continue;
            loose.push_back({ .decoration = index, .cell = cell, .beyond = cell + sideOffsets[side] });
            break;
        }
    }
    return loose;
}

} // namespace sokoban
