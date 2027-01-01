#pragma once

#include "engine/PlayerProfile.hpp"
#include "engine/PresentationPolicy.hpp"
#include "engine/PresentationSettings.hpp"
#include "engine/SettingsTypes.hpp"

#include <optional>
#include <string>

namespace sokoban {

// A data-only plan of runtime effects. Application executes these against the
// platform and renderer, keeping SettingsCoordinator headless and testable.
struct SettingsEffects {
    struct WindowState {
        bool fullscreen = false;
        int width = 1280;
        int height = 720;
        bool maximized = false;
    };

    std::optional<WindowState> window;
    std::optional<int> antiAliasingSamples;
    std::optional<int> renderScalePercent;
    std::optional<GraphicsQuality> shadowQuality;
    std::optional<PresentationPolicy> presentation;
    std::optional<int> frameRateLimit;
    std::optional<PlayerProfile::AudioSettings> audio;
    std::optional<InputBindings> input;
    // The saved language choice; empty follows the system.
    std::optional<std::string> language;
    bool saveProgress = false;
    bool saveSettings = false;
    bool immediatePersistence = false;
};

// Owns projection, normalization, change detection, and persistence policy for
// user settings. It deliberately has no Window, Vulkan, audio, or SaveStore
// dependencies; those effects are described by SettingsEffects.
class SettingsCoordinator {
public:
    SettingsCoordinator(
        PlayerProfile& profile,
        PresentationSettings& presentationSettings);

    [[nodiscard]] SettingsEffects initialize();
    [[nodiscard]] const UserSettings& userSettings() const;
    [[nodiscard]] SettingsEffects applyUserSettings(
        const UserSettings& settings);
    // What the game itself chose for the computer. Unlike a player's choice it
    // leaves the game free to choose again, until `finished`.
    [[nodiscard]] SettingsEffects applyAutomaticGraphics(
        const UserSettings::Video& video,
        bool finished);
    [[nodiscard]] SettingsEffects applyAudioSettings(
        const PlayerProfile::AudioSettings& settings,
        bool persist);
    [[nodiscard]] SettingsEffects applySimulationSpeed(
        float speed,
        bool persist);

private:
    void updatePresentationSettings();

    PlayerProfile& profile_;
    PresentationSettings& presentationSettings_;
};

} // namespace sokoban
