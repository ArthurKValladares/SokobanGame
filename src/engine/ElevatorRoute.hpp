#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace sokoban {

// A complete round trip must fit in the gameplay state's 8-bit phase.
inline constexpr std::size_t maximumElevatorStops = 64;

// Stops and startLayer use the caller's numbering (Maker displays layers from 1).
inline std::string elevatorRouteError(
    std::span<const int> stops, int startLayer, int firstLayer, uint32_t layerCount)
{
    if (stops.empty()) return "Enter at least one elevator stop.";
    if (stops.size() > maximumElevatorStops)
        return "An elevator can have up to " + std::to_string(maximumElevatorStops) + " stops.";
    const auto lastLayer = static_cast<int64_t>(firstLayer) + layerCount - 1;
    for (auto it = stops.begin(); it != stops.end(); ++it) {
        if (*it < firstLayer || *it > lastLayer)
            return "Choose a layer from " + std::to_string(firstLayer) + " to " + std::to_string(lastLayer) + ".";
        if (std::find(stops.begin(), it, *it) != it)
            return "Layer " + std::to_string(*it) + " appears more than once.";
    }
    if (std::ranges::find(stops, startLayer) == stops.end())
        return "Include layer " + std::to_string(startLayer) + ", where the elevator starts.";
    return {};
}

} // namespace sokoban
