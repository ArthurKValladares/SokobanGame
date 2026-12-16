#pragma once

#include "engine/Math.hpp"
#include "engine/render/RenderTypes.hpp"

namespace sokoban {

namespace config {

// A shallow surface on the walker's layer, like a pressure plate.
inline constexpr float elevatorPlatformHeight = 0.08f;
// A light tint preserves the platform texture.
inline constexpr float elevatorTintStrength = 0.45f;
// Platform brightness while unoccupied.
inline constexpr float elevatorIdleBrightness = 0.85f;
// Travel time per layer, as a fraction of one world step. A platform sets
// off once the step that called or boarded it has played out, so a long ride
// lengthens that action rather than being squeezed into one step.
inline constexpr float elevatorSecondsPerLayerPerStep = 0.6f;

} // namespace config

[[nodiscard]] inline Vec4 elevatorPlatformColor(Vec3 linkColor, float brightness)
{
    const auto tint = [&](float component) {
        return (1.0f + (component - 1.0f) * config::elevatorTintStrength) *
            brightness;
    };
    return { tint(linkColor.x), tint(linkColor.y), tint(linkColor.z), 1.0f };
}

// The platform drawn for a platform cell at `position` (cell coordinates,
// fractional while it travels). `cell` is the grid cell it is attributed to
// for picking and visibility.
[[nodiscard]] inline RenderFrameData::Tile elevatorPlatformTile(
    GridPosition3 cell,
    Vec3 position,
    Vec4 color,
    RenderModel model)
{
    return {
        .cell = cell,
        .position = { position.x, position.y },
        .size = { 1.0f, 1.0f },
        .color = color,
        .baseElevation = position.z,
        .height = config::elevatorPlatformHeight,
        .interactionOutline = true,
        .model = model,
    };
}

} // namespace sokoban
