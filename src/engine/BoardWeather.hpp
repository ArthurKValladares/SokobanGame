#pragma once

#include "engine/Lookup.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

namespace sokoban {

enum class WeatherKind : uint8_t {
    Rain,
    Storm,
    SunShower,
    Snow,
    Blizzard,
    Aurora,
    Leaves,
    Petals,
    Gusts,
    Sandstorm,
    Heat,
    Ash,
    Fog,
    Fireflies,
    SunBreaks,
};

// The weather of one board: the `@weather` record. A board without one has
// still, clear air. Weather is only to look at, and changes no rule. What
// each kind draws stands in render/WeatherLook.hpp.
struct BoardWeather {
    // Weaker than this nobody would see it.
    static constexpr float minimumIntensity = 0.05f;
    static constexpr float maximumDirectionDegrees = 360.0f;

    WeatherKind kind = WeatherKind::Rain;
    // How much of it there is, up to 1.
    float intensity = 0.45f;
    // How hard it blows, 0 to 1, and the way it blows toward: degrees from
    // the board's right, turning toward the camera.
    float wind = 0.2f;
    float directionDegrees = 20.0f;
    // How far the weather holds back over the board, 0 to 1, so that the
    // puzzle stays easy to read while the air around it keeps its weather.
    float clear = 0.35f;

    // The weather of a kind as it is first chosen.
    [[nodiscard]] static constexpr BoardWeather standard(WeatherKind kind);
    [[nodiscard]] constexpr bool valid() const noexcept
    {
        // Comparisons with NaN are false, so a value that is no number fails.
        return static_cast<std::size_t>(kind) <= static_cast<std::size_t>(WeatherKind::SunBreaks) &&
            intensity >= minimumIntensity && intensity <= 1.0f && wind >= 0.0f && wind <= 1.0f &&
            directionDegrees >= 0.0f && directionDegrees <= maximumDirectionDegrees &&
            clear >= 0.0f && clear <= 1.0f;
    }

    bool operator==(const BoardWeather&) const = default;
};

// Each kind in the order above: the name a level's file has for it, and how
// strong it is and how hard it blows when it is first chosen.
struct WeatherKindInfo {
    WeatherKind kind;
    std::string_view name;
    float intensity;
    float wind;
};
inline constexpr std::array<WeatherKindInfo, 15> weatherKinds { {
    { WeatherKind::Rain, "rain", 0.45f, 0.20f },
    { WeatherKind::Storm, "storm", 0.50f, 0.60f },
    { WeatherKind::SunShower, "sun shower", 0.45f, 0.15f },
    { WeatherKind::Snow, "snow", 0.45f, 0.20f },
    { WeatherKind::Blizzard, "blizzard", 0.50f, 0.85f },
    { WeatherKind::Aurora, "aurora", 0.50f, 0.10f },
    { WeatherKind::Leaves, "leaves", 0.45f, 0.40f },
    { WeatherKind::Petals, "petals", 0.45f, 0.25f },
    { WeatherKind::Gusts, "gusts", 0.45f, 0.50f },
    { WeatherKind::Sandstorm, "sandstorm", 0.45f, 0.80f },
    { WeatherKind::Heat, "heat", 0.50f, 0.15f },
    { WeatherKind::Ash, "ash", 0.45f, 0.20f },
    { WeatherKind::Fog, "fog", 0.50f, 0.25f },
    { WeatherKind::Fireflies, "fireflies", 0.50f, 0.05f },
    { WeatherKind::SunBreaks, "sun breaks", 0.50f, 0.25f },
} };

constexpr BoardWeather BoardWeather::standard(WeatherKind kind)
{
    const WeatherKindInfo& info = weatherKinds[static_cast<std::size_t>(kind)];
    return { .kind = kind, .intensity = info.intensity, .wind = info.wind };
}

[[nodiscard]] constexpr std::string_view weatherKindName(WeatherKind kind)
{
    return weatherKinds[static_cast<std::size_t>(kind)].name;
}

[[nodiscard]] constexpr std::optional<WeatherKind> weatherKindFromName(std::string_view name)
{
    const auto* info = findIn(weatherKinds, name, &WeatherKindInfo::name);
    return info ? std::optional(info->kind) : std::nullopt;
}

} // namespace sokoban
