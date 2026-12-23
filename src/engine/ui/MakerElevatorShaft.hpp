#pragma once

#include "engine/ArenaArray.hpp"
#include "engine/ElevatorVisuals.hpp"
#include "engine/Geometry.hpp"
#include "engine/ui/Ui.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace sokoban {

// One point for each layer, in the arena; none where the layer is out of view.
// The platform sits on the rider's layer. Coordinates are local to the
// puzzle or active overworld screen, just as they are in the editor frame.
template<class Project>
[[nodiscard]] std::span<const std::optional<Vec2>> projectMakerElevatorShaft(
    FrameArena& arena, GridPosition3 cell, std::uint32_t layerCount, UiRect scene, Project project,
    std::optional<Plane> nearPlane = {})
{
    ArenaArray<std::optional<Vec2>> layers(arena, layerCount);
    for (std::uint32_t layer = 0; layer < layerCount; ++layer) {
        if (!layers.push_back(std::nullopt)) break;
        const Vec3 top {
            static_cast<float>(cell.x) + 0.5f, static_cast<float>(cell.y) + 0.5f,
            static_cast<float>(layer) + config::elevatorPlatformHeight,
        };
        if (nearPlane && signedDistance(*nearPlane, top) < 0.0f) continue;
        const auto point = project(top);
        if (point && UiContext::contains(scene, *point)) layers[layer] = *point;
    }
    return layers;
}

// A projected straight shaft has its markers in layer order. Switch to the
// side elevation if any layer is invisible or too close to the next to pick.
[[nodiscard]] inline bool makerElevatorShaftNeedsElevation(
    std::span<const std::optional<Vec2>> layers, float scale)
{
    const float spacing = 18.0f * scale;
    std::optional<Vec2> previous;
    for (const auto& point : layers) {
        if (!point || (previous && lengthSquared(*point - *previous) < spacing * spacing))
            return true;
        previous = point;
    }
    return layers.empty();
}

[[nodiscard]] inline std::optional<int> pickMakerElevatorLayer(
    std::span<const std::optional<Vec2>> layers, UiRect scene, Vec2 pointer, float scale)
{
    if (!UiContext::contains(scene, pointer)) return std::nullopt;
    const float radius = 10.0f * scale;
    float closestSquared = radius * radius;
    std::optional<int> closest;
    for (std::size_t layer = 0; layer < layers.size(); ++layer) {
        if (!layers[layer]) continue;
        const float distanceSquared = lengthSquared(pointer - *layers[layer]);
        if (distanceSquared <= closestSquared) {
            if (closest && distanceSquared == closestSquared) continue;
            closest = static_cast<int>(layer);
            closestSquared = distanceSquared;
        }
    }
    return closest;
}

} // namespace sokoban
