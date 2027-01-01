#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>

namespace sokoban {

// How much of the GPU one expensive feature may take. High is the game as it
// is authored; Off leaves the feature out.
enum class GraphicsQuality : uint8_t { Off, Low, Medium, High };

// In the order of GraphicsQuality, as a profile stores them.
inline constexpr std::array<std::string_view, 4> graphicsQualityNames { "off", "low", "medium", "high" };

[[nodiscard]] constexpr std::string_view graphicsQualityName(GraphicsQuality quality)
{
    return graphicsQualityNames[static_cast<std::size_t>(quality)];
}

[[nodiscard]] constexpr std::optional<GraphicsQuality> graphicsQualityFromName(std::string_view name)
{
    const auto found = std::ranges::find(graphicsQualityNames, name);
    if (found == graphicsQualityNames.end()) return std::nullopt;
    return static_cast<GraphicsQuality>(found - graphicsQualityNames.begin());
}

} // namespace sokoban
