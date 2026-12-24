#include "engine/BoardLayout.hpp"

#include <algorithm>

namespace sokoban {

BoardPixelLayout calculateBoardPixelLayout(Vec2 viewportSizePixels, uint32_t boardWidth, uint32_t boardHeight)
{
    if (viewportSizePixels.x <= 0.0f || viewportSizePixels.y <= 0.0f || boardWidth == 0 || boardHeight == 0) {
        return {};
    }

    const float tileSize = std::min(
        viewportSizePixels.x / static_cast<float>(boardWidth),
        viewportSizePixels.y / static_cast<float>(boardHeight));
    const Vec2 boardSize {
        tileSize * static_cast<float>(boardWidth),
        tileSize * static_cast<float>(boardHeight),
    };

    return {
        .bottomLeft = {
            (viewportSizePixels.x - boardSize.x) * 0.5f,
            (viewportSizePixels.y + boardSize.y) * 0.5f,
        },
        .size = boardSize,
        .tileSize = tileSize,
    };
}

} // namespace sokoban
