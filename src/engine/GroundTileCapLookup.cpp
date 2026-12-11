#include "engine/GroundTileCapTypes.hpp"
#include "engine/GroundTileCapData.hpp"
#include "engine/GroundTileSquareCapData.hpp"

#include <limits>

namespace sokoban {

const GroundTileCapSurface& groundTileCanonicalTopSurface(
    std::size_t shapeIndex, uint32_t variant, uint8_t concaveCorners, bool square) noexcept
{
    const std::size_t variantIndex = variant % groundTileNativeCapIndices.size();
    const auto& shapes = groundTileNativeCapIndices[variantIndex];
    shapeIndex %= shapes.size();
    if (square) return groundTileSquareCaps[variantIndex][shapeIndex];

    const auto& cornerMasks = shapes[shapeIndex];
    uint16_t index = cornerMasks[concaveCorners % cornerMasks.size()];
    if (index == std::numeric_limits<uint16_t>::max()) index = cornerMasks[0];
    return groundTileNativeCaps[index].surface;
}

} // namespace sokoban
