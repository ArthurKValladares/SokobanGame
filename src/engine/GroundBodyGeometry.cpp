#include "engine/GroundBodyGeometry.hpp"

#include "engine/FrameArena.hpp"

#include <algorithm>
#include <limits>
#include <optional>
#include <tuple>
#include <vector>

namespace sokoban {
namespace {

struct BodyCell {
    GridPosition3 cell {};
    uint32_t kind = 0;
};

// Cells of one kind join sideways: the same set, ground with ground and
// cliff with cliff.
uint32_t bodyKind(const RenderFrameData::Tile& tile)
{
    return static_cast<uint32_t>(tile.groundSplat->body) * 2U + (tile.groundBodyCliff ? 1U : 0U);
}

// Kept apart from every set: a block no body joins, though one may hang
// right behind it.
constexpr uint32_t otherBlock = std::numeric_limits<uint32_t>::max();
// Ground or cliff of the modelled kit, which a body meets without a gap.
constexpr uint32_t kitBlock = otherBlock - 1U;

// Anything that fills its cell for good. What moves is left out, or an
// underside would change shape as a crate passes below it.
bool isOtherBlock(const RenderFrameData::Tile& tile)
{
    return !tile.groundBody && tile.renderableId == 0 && !tile.pickOnly && !tile.blurBehind &&
        !tile.isEditorPreview && !tile.isResizePreview && tile.effect != RenderSurfaceEffect::MirrorEnergy &&
        tile.effect != RenderSurfaceEffect::GateEnergy &&
        tile.color.w >= 1.0f && tile.size == Vec2 { 1.0f, 1.0f } && tile.height >= 1.0f &&
        tile.baseElevation == static_cast<float>(tile.cell.z);
}

auto cellKey(const BodyCell& entry)
{
    return std::tuple { entry.cell.z, entry.cell.y, entry.cell.x, entry.kind };
}

bool usesBody(const RenderFrameData::Tile& tile)
{
    return (tile.groundModule || tile.cliffWall || tile.groundBody) &&
        tile.effect == RenderSurfaceEffect::GroundSplat && tile.groundSplat &&
        tile.groundSplat->hasBody() && !tile.pickOnly && !tile.blurBehind &&
        !tile.isResizePreview && !tile.modelTransform &&
        tile.size == Vec2 { 1.0f, 1.0f } && tile.height == 1.0f &&
        tile.position == Vec2 { static_cast<float>(tile.cell.x), static_cast<float>(tile.cell.y) } &&
        (tile.isEditorPreview || tile.baseElevation == static_cast<float>(tile.cell.z));
}

} // namespace

void processGroundBodyGeometry(std::span<RenderFrameData::Tile> tiles, FrameArena* arena)
{
    std::size_t count = 0;
    for (auto& tile : tiles) {
        if (!usesBody(tile)) continue;
        if (!tile.groundBody) {
            tile.groundBody = true;
            tile.groundBodyCliff = tile.cliffWall;
            tile.groundModule = false;
            tile.cliffWall = false;
            tile.groundGeometryEligible = false;
            tile.groundRimWidth = tile.groundRimDepth = 0.0f;
            tile.model = cubeModel;
            tile.modelRotationQuarterTurns = 0;
        }
    }
    if (std::ranges::none_of(tiles, &RenderFrameData::Tile::groundBody)) return;
    for (const auto& tile : tiles) {
        if ((tile.groundBody && !tile.isEditorPreview) || isOtherBlock(tile)) ++count;
    }
    std::optional<std::vector<BodyCell>> owned;
    BodyCell* storage = count == 0 ? nullptr
        : arena                    ? arena->allocateUninitialized<BodyCell>(count)
                                   : nullptr;
    // An exhausted arena costs an allocation, not the board's outline.
    if (count != 0 && !storage) storage = owned.emplace(count).data();
    std::size_t next = 0;
    for (const auto& tile : tiles) {
        if (tile.groundBody && !tile.isEditorPreview) storage[next++] = { tile.cell, bodyKind(tile) };
        else if (isOtherBlock(tile)) {
            storage[next++] = { tile.cell, tile.groundModule || tile.cliffWall ? kitBlock : otherBlock };
        }
    }
    const std::span cells(storage, next);
    std::ranges::sort(cells, {}, cellKey);
    const auto has = [&](GridPosition3 cell, uint32_t kind) {
        return std::ranges::binary_search(cells, cellKey({ cell, kind }), {}, cellKey);
    };
    const auto hasAny = [&](GridPosition3 cell) {
        const auto found = std::ranges::lower_bound(cells, cellKey({ cell, 0 }), {}, cellKey);
        return found != cells.end() && found->cell == cell && found->kind < kitBlock;
    };
    // Ground or cliff of another set: the two do not join, but close up.
    const auto hasOtherRock = [&](GridPosition3 cell, uint32_t kind) {
        const auto found = std::ranges::lower_bound(cells, cellKey({ cell, 0 }), {}, cellKey);
        return found != cells.end() && found->cell == cell && found->kind != otherBlock &&
            found->kind / 2U != kind / 2U;
    };
    const auto hasBlock = [&](GridPosition3 cell) {
        const auto found = std::ranges::lower_bound(cells, cellKey({ cell, 0 }), {}, cellKey);
        return found != cells.end() && found->cell == cell;
    };
    const auto shifted = [](GridPosition3 cell, int x, int y, int z) -> std::optional<GridPosition3> {
        const auto safe = [](int value, int offset) {
            return offset < 0 ? value > std::numeric_limits<int>::min()
                : offset > 0  ? value < std::numeric_limits<int>::max()
                              : true;
        };
        if (!safe(cell.x, x) || !safe(cell.y, y) || !safe(cell.z, z)) return std::nullopt;
        return GridPosition3 { cell.x + x, cell.y + y, cell.z + z };
    };
    for (auto& tile : tiles) {
        if (!tile.groundBody) continue;
        const uint32_t kind = bodyKind(tile);
        uint8_t neighbors = 0;
        uint8_t met = 0;
        for (std::size_t bit = 0; bit < groundBodyNeighborOffsets.size(); ++bit) {
            const auto offset = groundBodyNeighborOffsets[bit];
            const auto cell = shifted(tile.cell, offset.x, offset.y, 0);
            if (cell && has(*cell, kind)) neighbors |= static_cast<uint8_t>(1U << bit);
            else if (cell && hasOtherRock(*cell, kind)) met |= static_cast<uint8_t>(1U << bit);
        }
        const auto above = shifted(tile.cell, 0, 0, 1);
        const auto below = shifted(tile.cell, 0, 0, -1);
        tile.groundBodyNeighbors = neighbors;
        tile.groundBodyMet = met;
        tile.groundBodyCapped = !(above && hasAny(*above));
        // Flipping the kind's low bit selects the other form of this set.
        // Ease its shading into our base, keeping each tile's own tint.
        tile.groundBodyBlendBelow = below && has(*below, kind ^ 1U);
        // A cliff stands on something by design, as the modelled one does.
        tile.groundModuleBottom = !tile.groundBodyCliff && !tile.groundModuleSupported &&
            !(below && hasAny(*below));
        tile.groundBodyAbutted = 0;
        for (std::size_t side = 0; tile.groundModuleBottom && side < 4; ++side) {
            const auto offset = groundBodyNeighborOffsets[side];
            const auto cell = shifted(tile.cell, offset.x, offset.y, -1);
            if (cell && hasBlock(*cell)) tile.groundBodyAbutted |= static_cast<uint8_t>(1U << side);
        }
        tile.groundModuleSideMask = static_cast<uint8_t>(~neighbors & groundAllSides);
    }
}

} // namespace sokoban
