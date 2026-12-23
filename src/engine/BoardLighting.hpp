#pragma once

#include "engine/render/LightingConfig.hpp"

#include <algorithm>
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

// A mood's name, held in place. Lighting then owns no storage, so the Maker
// can put one in every row of a menu without allocating. It keeps one byte
// more than a name may have: a longer name stays too long to be valid.
class LightingMoodName {
public:
    static constexpr std::size_t maxBytes = 64;

    constexpr LightingMoodName() = default;
    constexpr LightingMoodName(std::string_view text)
        : size_(static_cast<uint8_t>(std::min(text.size(), bytes_.size())))
    {
        std::copy_n(text.data(), size_, bytes_.data());
    }
    constexpr LightingMoodName(const char* text)
        : LightingMoodName(std::string_view(text))
    {
    }
    LightingMoodName(const std::string& text)
        : LightingMoodName(std::string_view(text))
    {
    }

    [[nodiscard]] constexpr std::string_view view() const { return { bytes_.data(), size_ }; }
    constexpr operator std::string_view() const { return view(); }
    [[nodiscard]] constexpr bool operator==(const LightingMoodName& other) const
    {
        return view() == other.view();
    }

private:
    std::array<char, maxBytes + 1> bytes_ {};
    uint8_t size_ = 0;
};

struct NamedLightingMood {
    static constexpr std::size_t maxNameBytes = LightingMoodName::maxBytes;

    LightingMoodName name;
    LightingPalette palette;

    [[nodiscard]] static bool validName(std::string_view name);
    [[nodiscard]] bool valid() const { return validName(name) && palette.valid(); }
    bool operator==(const NamedLightingMood&) const = default;
};

struct BoardLighting {
    float sunAzimuthDegrees = config::sunAzimuthDegrees;
    // Signed tilt away from straight overhead, as in PresentationSettings.
    float sunTiltDegrees = config::sunTiltDegrees;
    LightingMood mood = LightingMood::Daylight;
    // The name links to a library mood. Its embedded palette travels with the board.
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

    bool operator==(const BoardLighting&) const = default;
};

// Update the portable fallback for an explicit save, preserving the board's sun position.
bool refreshBoardMood(std::optional<BoardLighting>& lighting, const MoodLibrary* library);

} // namespace sokoban
