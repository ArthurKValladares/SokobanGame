#include "engine/BoardZoom.hpp"

#include <algorithm>
#include <cmath>

namespace sokoban {

void BoardZoom::include(GridPosition3 added)
{
    const auto stretch = [](int& origin, uint32_t& size, int value) {
        const int end = std::max(origin + static_cast<int>(size), value + 1);
        origin = std::min(origin, value);
        size = static_cast<uint32_t>(end - origin);
    };
    stretch(cell.x, width, added.x);
    stretch(cell.y, height, added.y);
    stretch(cell.z, depth, added.z);
}

float BoardZoom::framedTiles() const
{
    return std::max(framedWidth(), framedHeight());
}

void BoardZoom::setFramedTiles(float tiles)
{
    const float side = static_cast<float>(std::max(width, height));
    tiles = std::round(tiles * 10.0f) / 10.0f;
    scale = tiles == side ? 1.0f : std::clamp(tiles / side, minimumScale, maximumScale);
}

namespace {

// Less than the smallest step, and more than a size loses on its way through
// the scale: a whole size must count as itself.
constexpr float wholeTileTolerance = 0.01f;

} // namespace

float BoardZoom::nextWholeTile() const
{
    return std::floor(framedTiles() + wholeTileTolerance) + 1.0f;
}

float BoardZoom::previousWholeTile() const
{
    return std::ceil(framedTiles() - wholeTileTolerance) - 1.0f;
}

BoardZoom::TileRange BoardZoom::tileRange(const BoardZoom& automatic) const
{
    const float side = static_cast<float>(std::max(width, height));
    const float board = static_cast<float>(std::max(automatic.width, automatic.height));
    // The current size stays on offer even when it is unusual for the board.
    return {
        .least = std::min(framedTiles(), std::max({ 3.0f, board * 0.25f, side * minimumScale })),
        .most = std::max(framedTiles(), std::min(std::max(40.0f, board * 2.0f), side * maximumScale)),
    };
}

bool BoardZoom::valid() const noexcept
{
    // Far more than a board can hold, and little enough for exact floats.
    constexpr int limit = 4096;
    const auto position = [](int value) { return value >= -limit && value <= limit; };
    const auto size = [](uint32_t value) { return value >= 1 && value <= static_cast<uint32_t>(limit); };
    // Comparisons with NaN are false, so a scale that is not a number fails.
    return position(cell.x) && position(cell.y) && position(cell.z) &&
        size(width) && size(height) && size(depth) &&
        scale >= minimumScale && scale <= maximumScale;
}

} // namespace sokoban
