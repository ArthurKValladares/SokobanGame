#pragma once

#include "engine/AudioConfig.hpp"
#include "engine/InputBindings.hpp"
#include "engine/UserSettingsConfig.hpp"
#include "engine/render/Tonemap.hpp"

#include <string>

namespace sokoban {

struct UserSettings {
    struct Gameplay {
        float simulationSpeed = config::simulationSpeed;

        bool operator==(const Gameplay&) const = default;
    };

    struct Audio {
        float masterVolume = config::masterVolume;
        float musicVolume = config::musicVolume;
        float soundVolume = config::soundVolume;

        bool operator==(const Audio&) const = default;
    };

    struct Video {
        bool fullscreen = config::fullscreen;
        bool vsync = config::vsync;
        bool allowTearing = config::allowTearing;
        int frameRateLimit = config::frameRateLimit;
        int antiAliasingSamples = config::antiAliasingSamples;
        int renderScalePercent = config::renderScalePercent;
        bool customRenderScale = config::customRenderScale;
        int customRenderScalePercent = config::customRenderScalePercent;
        int uiScalePercent = config::uiScalePercent;
        int makerUiScalePercent = config::makerUiScalePercent;
        bool ambientOcclusion = config::ambientOcclusion;
        float ambientOcclusionStrength =
            config::userAmbientOcclusionStrength;
        float exposureEv = defaultExposureEv;
        int windowWidth = config::windowWidth;
        int windowHeight = config::windowHeight;
        bool windowMaximized = config::windowMaximized;

        [[nodiscard]] int effectiveRenderScalePercent() const;
        [[nodiscard]] float uiScale() const { return static_cast<float>(uiScalePercent) / 100.0f; }
        [[nodiscard]] float makerUiScale() const { return static_cast<float>(makerUiScalePercent) / 100.0f; }
        bool operator==(const Video&) const = default;
    };

    struct Locale {
        // BCP 47 tag of the language the player chose, such as "pt-BR".
        // Empty follows the system's preferred languages.
        std::string language;

        bool operator==(const Locale&) const = default;
    };

    Gameplay gameplay;
    Audio audio;
    Video video;
    Locale locale;
    InputBindings input = defaultInputBindings();

    void normalize();
    bool operator==(const UserSettings&) const = default;
};

} // namespace sokoban
