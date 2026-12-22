#pragma once

#include "engine/Math.hpp"

namespace sokoban {

// How one board's water looks: the `@waterlook` record. A board without one
// has the game's own water (WaterConfig.hpp).
struct BoardWater {
    // How much of what lies under the surface shows through it. The renderer
    // needs a trace of tint for a surface to be there at all, and water that
    // hides everything would hide a puzzle's lowest layer.
    static constexpr float minimumClarity = 0.05f;
    static constexpr float maximumClarity = 0.95f;

    Vec3 color;
    float clarity = 0.0f;

    [[nodiscard]] static BoardWater fromSurfaceColor(Vec4 surface);
    [[nodiscard]] Vec4 surfaceColor() const { return { color.x, color.y, color.z, 1.0f - clarity }; }
    [[nodiscard]] bool valid() const noexcept;

    bool operator==(const BoardWater&) const = default;
};

} // namespace sokoban
