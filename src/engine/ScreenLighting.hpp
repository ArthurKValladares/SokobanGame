#pragma once

#include "engine/render/LightingConfig.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace sokoban {

class MoodLibrary;

enum class LightingMood : uint8_t { Daylight, GoldenHour, Overcast, Moonlight };

inline constexpr std::array lightingMoods {
    LightingMood::Daylight, LightingMood::GoldenHour,
    LightingMood::Overcast, LightingMood::Moonlight,
};

[[nodiscard]] constexpr std::string_view lightingMoodName(LightingMood mood)
{
    switch (mood) {
    case LightingMood::Daylight: return "Daylight";
    case LightingMood::GoldenHour: return "Golden hour";
    case LightingMood::Overcast: return "Overcast";
    case LightingMood::Moonlight: return "Moonlight";
    }
    return {};
}

struct LightingPalette {
    static constexpr float maximumSkyTint = 2.0f;

    Vec3 sunColor = config::sunColor;
    float sunIntensity = config::sunIntensity;
    Vec3 ambientColor = config::ambientLightColor;
    float ambientIntensity = config::ambientLightIntensity;
    Vec3 atmosphereColor = config::atmosphereColor;
    Vec3 skyTint { 1.0f, 1.0f, 1.0f };
    float groundFog = 0.0f; // Normalized strength of fog along the board.
    Vec3 groundFogColor = atmosphereColor;

    [[nodiscard]] bool valid() const noexcept;
    bool operator==(const LightingPalette&) const = default;
};

[[nodiscard]] LightingPalette paletteFor(LightingMood mood);
[[nodiscard]] bool sameLightingMoodName(std::string_view left, std::string_view right);

struct NamedLightingMood {
    static constexpr std::size_t maxNameBytes = 64;

    std::string name;
    LightingPalette palette;

    [[nodiscard]] static bool validName(std::string_view name);
    [[nodiscard]] bool valid() const { return validName(name) && palette.valid(); }
    bool operator==(const NamedLightingMood&) const = default;
};

struct ScreenLighting {
    float sunAzimuthDegrees = config::sunAzimuthDegrees;
    // Signed tilt away from straight overhead, as in PresentationSettings.
    float sunTiltDegrees = config::sunTiltDegrees;
    LightingMood mood = LightingMood::Daylight;
    // The name links to a library mood. Its embedded palette travels with the screen.
    std::optional<NamedLightingMood> customMood;

    [[nodiscard]] std::string_view moodName() const
    {
        return customMood ? std::string_view(customMood->name) : lightingMoodName(mood);
    }

    [[nodiscard]] LightingPalette palette() const
    {
        return customMood ? customMood->palette : paletteFor(mood);
    }

    [[nodiscard]] bool valid() const
    {
        return std::isfinite(sunAzimuthDegrees) && std::isfinite(sunTiltDegrees) &&
            sunAzimuthDegrees >= config::minimumSunAzimuthDegrees &&
            sunAzimuthDegrees <= config::maximumSunAzimuthDegrees &&
            sunTiltDegrees >= config::minimumSunTiltDegrees &&
            sunTiltDegrees <= config::maximumSunTiltDegrees &&
            !lightingMoodName(mood).empty() && (!customMood || customMood->valid());
    }

    bool operator==(const ScreenLighting&) const = default;
};

// Update the portable fallback for an explicit save, preserving this screen's sun position.
bool refreshScreenMood(std::optional<ScreenLighting>& lighting, const MoodLibrary* library);

} // namespace sokoban
