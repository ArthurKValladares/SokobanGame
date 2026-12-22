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

    static constexpr float defaultDepth = 0.6f;

    Vec3 color;
    float clarity = 0.0f;
    // How soon the light is gone on its way down: 0 keeps the bed as bright
    // as the land, 1 leaves open water dark.
    float depth = defaultDepth;

    [[nodiscard]] static BoardWater fromLook(Vec4 surface, float depthFade);
    [[nodiscard]] Vec4 surfaceColor() const { return { color.x, color.y, color.z, 1.0f - clarity }; }
    [[nodiscard]] bool valid() const noexcept;

    bool operator==(const BoardWater&) const = default;
};

} // namespace sokoban
