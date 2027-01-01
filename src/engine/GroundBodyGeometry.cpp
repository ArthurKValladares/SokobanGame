#include "engine/GroundBodyGeometry.hpp"

#include "engine/FrameArena.hpp"
#include "engine/TileModuleGeometry.hpp"

#include <algorithm>
#include <bit>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

namespace sokoban {
namespace {

// What stands in one cell: a bit for each kind.
struct BodyCell {
    uint32_t tileIndex = 0;
    uint32_t kinds = 0;
};

// Cells of one kind join sideways: the same set, ground with ground and
// cliff with cliff.
uint32_t bodyKind(const RenderFrameData::Tile& tile)
{
    return static_cast<uint32_t>(tile.groundSplat->body) * 2U + (tile.groundBodyCliff ? 1U : 0U);
}

// Ground or cliff of the modelled kit, which a body meets without a gap.
constexpr uint32_t kitBlock = 30;
// A block no body joins, though one may hang right behind it.
constexpr uint32_t otherBlock = 31;
static_assert(groundBodySets.size() * 2 <= kitBlock);

// A block of ground or a wall that is no body itself. Whatever else stands in
// a cell, from a lever to a fern, leaves room to see past it, and what moves
// would change the shape of an underside as it passes below.
bool isOtherBlock(const RenderFrameData::Tile& tile)
{
    return !tile.groundBody && tile.terrain && tile.renderableId == 0 && !tile.pickOnly && !tile.blurBehind &&
        !tile.isEditorPreview && !tile.isResizePreview && tile.effect != RenderSurfaceEffect::MirrorEnergy &&
        tile.effect != RenderSurfaceEffect::GateEnergy &&
        tile.color.w >= 1.0f && tile.size == Vec2 { 1.0f, 1.0f } && tile.height >= 1.0f &&
        tile.baseElevation == static_cast<float>(tile.cell.z);
}

bool usesBody(const RenderFrameData::Tile& tile)
{
    return (tile.groundModule || tile.cliffWall || tile.groundBody) &&
        tile.effect == RenderSurfaceEffect::GroundSplat && tile.groundSplat &&
        tile.groundSplat->hasBody() && !tile.isResizePreview && tileFillsCell(tile);
}

} // namespace

void processGroundBodyGeometry(std::span<RenderFrameData::Tile> tiles, FrameArena* arena)
{
    for (auto& tile : tiles) {
        if (tile.groundBody || !usesBody(tile)) continue;
        tile.groundBody = true;
        tile.groundBodyCliff = tile.cliffWall;
        tile.groundModule = false;
        tile.cliffWall = false;
        tile.groundGeometryEligible = false;
        tile.groundRimWidth = tile.groundRimDepth = 0.0f;
        tile.model = cubeModel;
        tile.modelRotationQuarterTurns = 0;
    }
    if (std::ranges::none_of(tiles, &RenderFrameData::Tile::groundBody)) return;

    const auto standsIn = [](const RenderFrameData::Tile& tile) {
        return (tile.groundBody && !tile.isEditorPreview) || isOtherBlock(tile);
    };
    const auto kindBit = [](const RenderFrameData::Tile& tile) {
        const uint32_t kind = tile.groundBody ? bodyKind(tile)
            : tile.groundModule || tile.cliffWall ? kitBlock : otherBlock;
        return 1U << kind;
    };
    // Each body asks about up to fourteen neighbours. Index the emitted
    // cells once, with an empty mask marking a free slot. At most half full,
    // this takes 256 KiB at frame capacity, independent of the board's span.
    const auto count = static_cast<std::size_t>(std::ranges::count_if(tiles, standsIn));
    const std::size_t capacity = std::bit_ceil(count * 2);
    std::optional<std::vector<BodyCell>> owned;
    BodyCell* cells = nullptr;
    if (count != 0 && tiles.size() <= std::numeric_limits<uint32_t>::max()) {
        if (arena) {
            cells = arena->allocateUninitialized<BodyCell>(capacity);
            if (cells) std::uninitialized_fill_n(cells, capacity, BodyCell {});
        } else {
            cells = owned.emplace(capacity).data();
        }
    }
    const auto slotFor = [&](GridPosition3 cell) -> BodyCell& {
        std::size_t slot = tileModuleCellHash(cell) & (capacity - 1);
        while (cells[slot].kinds != 0 && tiles[cells[slot].tileIndex].cell != cell) {
            slot = (slot + 1) & (capacity - 1);
        }
        return cells[slot];
    };
    if (cells) {
        for (std::size_t i = 0; i < tiles.size(); ++i) {
            const auto& tile = tiles[i];
            if (!standsIn(tile)) continue;
            auto& slot = slotFor(tile.cell);
            slot.tileIndex = static_cast<uint32_t>(i);
            slot.kinds |= kindBit(tile);
        }
    }
    const auto kindsAt = [&](GridPosition3 origin, GridPosition offset, int layers) {
        const auto cell = offsetCell(origin, offset, layers);
        if (!cell || count == 0) return 0U;
        if (cells) return slotFor(*cell).kinds;
        // Preserve the outline even if the frame has no scratch left.
        uint32_t kinds = 0;
        for (const auto& tile : tiles) {
            if (tile.cell == *cell && standsIn(tile)) kinds |= kindBit(tile);
        }
        return kinds;
    };
    constexpr uint32_t anyBody = (1U << kitBlock) - 1U;

    for (auto& tile : tiles) {
        if (!tile.groundBody) continue;
        const uint32_t kind = bodyKind(tile);
        uint8_t neighbors = 0;
        uint8_t met = 0;
        for (std::size_t bit = 0; bit < groundBodyNeighborOffsets.size(); ++bit) {
            const uint32_t beside = kindsAt(tile.cell, groundBodyNeighborOffsets[bit], 0);
            // Ground or cliff of another set: the two do not join, but close up.
            const auto rock = static_cast<uint32_t>(std::countr_zero(beside));
            if (beside & (1U << kind)) neighbors |= static_cast<uint8_t>(1U << bit);
            else if (rock <= kitBlock && rock / 2U != kind / 2U) met |= static_cast<uint8_t>(1U << bit);
        }
        const uint32_t below = kindsAt(tile.cell, {}, -1);
        tile.groundBodyNeighbors = neighbors;
        tile.groundBodyMet = met;
        tile.groundBodyCapped = !(kindsAt(tile.cell, {}, 1) & anyBody);
        // Flipping the kind's low bit selects the other form of this set.
        // Ease its shading into our base, keeping each tile's own tint.
        tile.groundBodyBlendBelow = (below & (1U << (kind ^ 1U))) != 0;
        // A cliff stands on something by design, as the modelled one does.
        tile.groundModuleBottom = !tile.groundBodyCliff && !tile.groundModuleSupported && !(below & anyBody);
        tile.groundBodyAbutted = 0;
        for (std::size_t side = 0; tile.groundModuleBottom && side < sideOffsets.size(); ++side) {
            if (kindsAt(tile.cell, sideOffsets[side], -1)) tile.groundBodyAbutted |= static_cast<uint8_t>(1U << side);
        }
        tile.groundModuleSideMask = static_cast<uint8_t>(~neighbors & groundAllSides);
    }
}

} // namespace sokoban
