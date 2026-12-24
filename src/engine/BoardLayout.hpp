#pragma once

#include "engine/Math.hpp"

#include <cstdint>

namespace sokoban {

struct BoardPixelLayout {
    Vec2 bottomLeft {};
    Vec2 size {};
    float tileSize = 0.0f;
};

[[nodiscard]] BoardPixelLayout calculateBoardPixelLayout(Vec2 viewportSizePixels, uint32_t boardWidth, uint32_t boardHeight);

} // namespace sokoban
