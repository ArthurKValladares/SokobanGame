#include "engine/SettingsTypes.hpp"

#include "engine/AudioConfig.hpp"
#include "engine/UserSettingsConfig.hpp"
#include "engine/render/RenderResolution.hpp"

#include <algorithm>
#include <cmath>

namespace sokoban {

int UserSettings::Video::effectiveRenderScalePercent() const
{
    return customRenderScale
        ? normalizedRenderScalePercent(customRenderScalePercent)
        : normalizedRenderScalePresetPercent(renderScalePercent);
}

void UserSettings::normalize()
{
    if (!std::isfinite(gameplay.simulationSpeed) ||
        gameplay.simulationSpeed < 0.0f) {
        gameplay.simulationSpeed = config::simulationSpeed;
    }
    audio.masterVolume = std::clamp(
        audio.masterVolume, config::minimumVolume, config::maximumVolume);
    audio.musicVolume = std::clamp(
        audio.musicVolume, config::minimumVolume, config::maximumVolume);
    audio.soundVolume = std::clamp(
        audio.soundVolume, config::minimumVolume, config::maximumVolume);
    if (std::find(
            config::antiAliasingSampleOptions.begin(),
            config::antiAliasingSampleOptions.end(),
            video.antiAliasingSamples) ==
        config::antiAliasingSampleOptions.end()) {
        video.antiAliasingSamples = config::antiAliasingSamples;
    }
    if (std::find(
            config::frameRateLimitOptions.begin(),
            config::frameRateLimitOptions.end(),
            video.frameRateLimit) == config::frameRateLimitOptions.end()) {
        video.frameRateLimit = config::frameRateLimit;
    }
    // Tearing is an explicit opt-in only; while VSync is enabled it has no
    // useful meaning and keeping it false makes persisted state unambiguous.
    if (video.vsync) {
        video.allowTearing = false;
    }
    video.renderScalePercent = normalizedRenderScalePresetPercent(
        video.renderScalePercent);
    video.customRenderScalePercent = normalizedRenderScalePercent(
        video.customRenderScalePercent);
    video.uiScalePercent = std::clamp(video.uiScalePercent,
        config::minimumUiScalePercent, config::maximumUiScalePercent);
    video.makerUiScalePercent = std::clamp(video.makerUiScalePercent,
        config::minimumUiScalePercent, config::maximumUiScalePercent);
    video.ambientOcclusionStrength = std::clamp(
        video.ambientOcclusionStrength,
        config::minimumUserAmbientOcclusionStrength,
        config::maximumUserAmbientOcclusionStrength);
    video.exposureEv = normalizedExposureEv(video.exposureEv);
    video.windowWidth = std::clamp(
        video.windowWidth,
        config::minimumWindowWidth,
        config::maximumWindowWidth);
    video.windowHeight = std::clamp(
        video.windowHeight,
        config::minimumWindowHeight,
        config::maximumWindowHeight);
    // A tag is letters, digits and hyphens. Anything else was not written
    // by the options menu, and following the system is the safe reading.
    const bool wellFormed = locale.language.size() <= 35 &&
        std::all_of(locale.language.begin(), locale.language.end(), [](char character) {
            return (character >= 'a' && character <= 'z') ||
                (character >= 'A' && character <= 'Z') ||
                (character >= '0' && character <= '9') || character == '-';
        });
    if (!wellFormed) {
        locale.language.clear();
    }
}

} // namespace sokoban
