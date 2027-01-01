#include "engine/SettingsCoordinator.hpp"

#include "engine/GraphicsPresets.hpp"

namespace sokoban {

SettingsCoordinator::SettingsCoordinator(
    PlayerProfile& profile,
    PresentationSettings& presentationSettings)
    : profile_(profile)
    , presentationSettings_(presentationSettings)
{
}

SettingsEffects SettingsCoordinator::initialize()
{
    profile_.normalize();
    updatePresentationSettings();

    SettingsEffects effects;
    effects.window = SettingsEffects::WindowState {
        .fullscreen = profile_.settings.video.fullscreen,
        .width = profile_.settings.video.windowWidth,
        .height = profile_.settings.video.windowHeight,
        .maximized = profile_.settings.video.windowMaximized,
    };
    effects.audio = profile_.settings.audio;
    effects.input = profile_.settings.input;
    effects.language = profile_.settings.locale.language;
    effects.presentation = PresentationPolicy {
        .vsync = profile_.settings.video.vsync,
        .allowTearing = profile_.settings.video.allowTearing,
    };
    effects.frameRateLimit = profile_.settings.video.frameRateLimit;
    return effects;
}

const UserSettings& SettingsCoordinator::userSettings() const
{
    return profile_.settings;
}

SettingsEffects SettingsCoordinator::applyUserSettings(
    const UserSettings& settings)
{
    const UserSettings oldSettings = profile_.settings;
    profile_.settings = settings;
    profile_.normalize();
    if (!sameGraphics(oldSettings.video, profile_.settings.video)) {
        profile_.settings.video.automaticGraphics = false;
    }
    updatePresentationSettings();

    SettingsEffects effects;
    if (oldSettings.video.antiAliasingSamples !=
        profile_.settings.video.antiAliasingSamples) {
        effects.antiAliasingSamples =
            profile_.settings.video.antiAliasingSamples;
    }
    if (oldSettings.video.effectiveRenderScalePercent() !=
        profile_.settings.video.effectiveRenderScalePercent()) {
        effects.renderScalePercent =
            profile_.settings.video.effectiveRenderScalePercent();
    }
    if (oldSettings.video.shadowQuality !=
        profile_.settings.video.shadowQuality) {
        effects.shadowQuality = profile_.settings.video.shadowQuality;
    }
    if (oldSettings.video.vsync != profile_.settings.video.vsync ||
        oldSettings.video.allowTearing !=
            profile_.settings.video.allowTearing) {
        effects.presentation = PresentationPolicy {
            .vsync = profile_.settings.video.vsync,
            .allowTearing = profile_.settings.video.allowTearing,
        };
    }
    if (oldSettings.video.frameRateLimit !=
        profile_.settings.video.frameRateLimit) {
        effects.frameRateLimit = profile_.settings.video.frameRateLimit;
    }
    if (oldSettings.video.fullscreen !=
            profile_.settings.video.fullscreen ||
        (!profile_.settings.video.fullscreen &&
            (oldSettings.video.windowWidth !=
                    profile_.settings.video.windowWidth ||
                oldSettings.video.windowHeight !=
                    profile_.settings.video.windowHeight ||
                oldSettings.video.windowMaximized !=
                    profile_.settings.video.windowMaximized))) {
        effects.window = SettingsEffects::WindowState {
            .fullscreen = profile_.settings.video.fullscreen,
            .width = profile_.settings.video.windowWidth,
            .height = profile_.settings.video.windowHeight,
            .maximized = profile_.settings.video.windowMaximized,
        };
    }
    if (!(oldSettings.audio == profile_.settings.audio)) {
        effects.audio = profile_.settings.audio;
    }
    if (!(oldSettings.input == profile_.settings.input)) {
        effects.input = profile_.settings.input;
    }
    if (!(oldSettings.locale == profile_.settings.locale)) {
        effects.language = profile_.settings.locale.language;
    }
    effects.saveProgress = true;
    effects.saveSettings = true;
    return effects;
}

SettingsEffects SettingsCoordinator::applyAutomaticGraphics(
    const UserSettings::Video& video,
    bool finished)
{
    UserSettings settings = profile_.settings;
    settings.video = video;
    SettingsEffects effects = applyUserSettings(settings);
    profile_.settings.video.automaticGraphics = !finished;
    effects.saveProgress = false;
    return effects;
}

SettingsEffects SettingsCoordinator::applyAudioSettings(
    const PlayerProfile::AudioSettings& settings,
    bool persist)
{
    profile_.settings.audio = settings;
    profile_.normalize();

    SettingsEffects effects;
    effects.audio = profile_.settings.audio;
    effects.saveProgress = persist;
    effects.saveSettings = persist;
    effects.immediatePersistence = persist;
    return effects;
}

SettingsEffects SettingsCoordinator::applySimulationSpeed(
    float speed,
    bool persist)
{
    profile_.settings.gameplay.simulationSpeed = speed;
    profile_.normalize();

    SettingsEffects effects;
    effects.saveProgress = persist;
    effects.saveSettings = persist;
    effects.immediatePersistence = persist;
    return effects;
}

void SettingsCoordinator::updatePresentationSettings()
{
    presentationSettings_.lighting.ambientOcclusionEnabled =
        profile_.settings.video.ambientOcclusion;
    presentationSettings_.lighting.ambientOcclusionStrength =
        profile_.settings.video.ambientOcclusionStrength;
    const UserSettings::Video& video = profile_.settings.video;
    presentationSettings_.quality = {
        .shadows = video.shadowQuality,
        .weather = video.weatherQuality,
        .fog = video.fogQuality,
        .waterReflections = video.waterReflections,
        .bloom = video.bloom,
        .backgroundIslands = video.backgroundIslands,
    };
    presentationSettings_.outputTransform.exposureEv =
        profile_.settings.video.exposureEv;
    presentationSettings_.normalize();
}

} // namespace sokoban
