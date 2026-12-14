#pragma once

#include "engine/Math.hpp"

#include <cstdint>
#include <span>
#include <string_view>

namespace sokoban {

// Paths use em units, with Y pointing up and the text baseline at zero.
struct IconPathCommand {
    enum class Kind : uint8_t { Move, Line, Quadratic, Cubic, Close };
    Kind kind = Kind::Move;
    Vec2 points[3] {};
};

// Views into the immutable, build-generated path table. A white layer
// follows the UI tint, while an authored color keeps its own linear RGB.
struct SvgLayer {
    std::span<const IconPathCommand> path;
    Vec4 fill;
};

struct SvgIcon {
    std::string_view name;
    std::span<const SvgLayer> layers;
    float aspectRatio;
};

[[nodiscard]] std::span<const SvgIcon> svgIcons();
[[nodiscard]] const SvgIcon* findSvgIcon(std::string_view name);

} // namespace sokoban
