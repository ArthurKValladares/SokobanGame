#include "engine/BoardWater.hpp"

#include <algorithm>

namespace sokoban {

BoardWater BoardWater::fromLook(Vec4 surface, float depthFade)
{
    const auto unit = [](float value) { return std::clamp(value, 0.0f, 1.0f); };
    return { .color = { unit(surface.x), unit(surface.y), unit(surface.z) },
        .clarity = std::clamp(1.0f - surface.w, minimumClarity, maximumClarity),
        .depth = unit(depthFade) };
}

bool BoardWater::valid() const noexcept
{
    // Comparisons with NaN are false, so a value that is not a number fails.
    const auto unit = [](float value) { return value >= 0.0f && value <= 1.0f; };
    return unit(color.x) && unit(color.y) && unit(color.z) && unit(depth) &&
        clarity >= minimumClarity && clarity <= maximumClarity;
}

} // namespace sokoban
