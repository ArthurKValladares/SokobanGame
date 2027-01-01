#include "TestHarness.hpp"

#include "engine/SettingsCoordinator.hpp"

#include <iostream>

namespace {

void testInitializationProducesAllStartupEffects()
{
    sokoban::PlayerProfile profile;
    profile.settings.video.fullscreen = true;
    profile.settings.audio.masterVolume = 0.7f;
    profile.settings.video.ambientOcclusion = false;
    profile.settings.video.ambientOcclusionStrength = 0.35f;
    profile.settings.video.exposureEv = 1.25f;
    sokoban::PresentationSettings presentation;
    sokoban::SettingsCoordinator coordinator(profile, presentation);

    const sokoban::SettingsEffects effects = coordinator.initialize();

    CHECK(effects.window.has_value());
    CHECK(effects.window->fullscreen);
    CHECK(effects.window->maximized);
    CHECK(effects.audio.has_value());
    CHECK(effects.audio->masterVolume == 0.7f);
    CHECK(effects.input.has_value());
    CHECK(!effects.antiAliasingSamples.has_value());
    CHECK(!effects.renderScalePercent.has_value());
    CHECK(effects.presentation.has_value());
    CHECK(effects.presentation->vsync == profile.settings.video.vsync);
    CHECK(effects.frameRateLimit == profile.settings.video.frameRateLimit);
    CHECK(!effects.saveProgress);
    CHECK(!effects.saveSettings);
    CHECK(!presentation.lighting.ambientOcclusionEnabled);
    CHECK(presentation.lighting.ambientOcclusionStrength == 0.35f);
    CHECK(presentation.outputTransform.exposureEv == 1.25f);
    CHECK(presentation.outputTransform.curve ==
        sokoban::TonemapCurve::PbrNeutral);
}

void testMenuProjectionAndChangePlan()
{
    sokoban::PlayerProfile profile;
    sokoban::PresentationSettings presentation;
    sokoban::SettingsCoordinator coordinator(profile, presentation);
    (void)coordinator.initialize();

    sokoban::UserSettings settings = coordinator.userSettings();
    settings.video.antiAliasingSamples = 2;
    settings.video.customRenderScale = true;
    settings.video.customRenderScalePercent = 50;
    settings.video.ambientOcclusion =
        !settings.video.ambientOcclusion;
    settings.video.ambientOcclusionStrength = 0.8f;
    settings.video.exposureEv = -1.5f;
    settings.video.windowWidth = 1600;
    settings.video.windowHeight = 900;
    settings.video.fullscreen = false;
    settings.video.windowMaximized = false;
    settings.audio.masterVolume = 0.4f;
    settings.input.forAction(sokoban::InputAction::Undo) = {
        sokoban::KeyboardBinding { "Backspace" },
    };

    const sokoban::SettingsEffects effects =
        coordinator.applyUserSettings(settings);

    CHECK(effects.antiAliasingSamples == 2);
    CHECK(effects.renderScalePercent == 50);
    CHECK(effects.window.has_value());
    CHECK(!effects.window->fullscreen);
    CHECK(effects.window->width == 1600);
    CHECK(effects.window->height == 900);
    CHECK(!effects.window->maximized);
    CHECK(effects.audio.has_value());
    CHECK(effects.input.has_value());
    CHECK(effects.saveProgress);
    CHECK(effects.saveSettings);
    CHECK(!effects.immediatePersistence);
    CHECK(
        profile.settings.video.effectiveRenderScalePercent() == 50);
    CHECK(presentation.lighting.ambientOcclusionEnabled ==
        settings.video.ambientOcclusion);
    CHECK(presentation.lighting.ambientOcclusionStrength == 0.8f);
    CHECK(presentation.outputTransform.exposureEv == -1.5f);
    settings.video.automaticGraphics = false; // The player chose.
    CHECK(coordinator.userSettings() == settings);
}

void testUnchangedDomainsDoNotProduceRuntimeEffects()
{
    sokoban::PlayerProfile profile;
    sokoban::PresentationSettings presentation;
    sokoban::SettingsCoordinator coordinator(profile, presentation);
    (void)coordinator.initialize();

    sokoban::UserSettings settings = coordinator.userSettings();
    settings.video.ambientOcclusion =
        !settings.video.ambientOcclusion;
    settings.video.ambientOcclusionStrength = 0.25f;
    settings.video.exposureEv = 0.75f;
    const sokoban::SettingsEffects effects =
        coordinator.applyUserSettings(settings);

    CHECK(!effects.window.has_value());
    CHECK(!effects.antiAliasingSamples.has_value());
    CHECK(!effects.renderScalePercent.has_value());
    CHECK(!effects.presentation.has_value());
    CHECK(!effects.frameRateLimit.has_value());
    CHECK(!effects.audio.has_value());
    CHECK(!effects.input.has_value());
    CHECK(effects.saveProgress);
    CHECK(effects.saveSettings);
    CHECK(presentation.lighting.ambientOcclusionEnabled ==
        settings.video.ambientOcclusion);
    CHECK(presentation.lighting.ambientOcclusionStrength == 0.25f);
    CHECK(presentation.outputTransform.exposureEv == 0.75f);
}

void testQualityAndWhoChoseIt()
{
    using namespace sokoban;
    PlayerProfile profile;
    PresentationSettings presentation;
    SettingsCoordinator coordinator(profile, presentation);
    (void)coordinator.initialize();
    CHECK(presentation.quality.weather == GraphicsQuality::High);

    // What the game chooses leaves it free to choose again.
    auto video = coordinator.userSettings().video;
    video.antiAliasingSamples = 2;
    video.shadowQuality = GraphicsQuality::Medium;
    auto effects = coordinator.applyAutomaticGraphics(video, false);
    CHECK(effects.antiAliasingSamples == 2 && effects.shadowQuality == GraphicsQuality::Medium);
    CHECK(effects.saveSettings && !effects.saveProgress);
    CHECK(coordinator.userSettings().video.automaticGraphics);

    // So does a setting that the GPU does not feel.
    auto settings = coordinator.userSettings();
    settings.video.uiScalePercent = 150;
    settings.audio.musicVolume = 0.1f;
    (void)coordinator.applyUserSettings(settings);
    CHECK(coordinator.userSettings().video.automaticGraphics);

    settings = coordinator.userSettings();
    settings.video.weatherQuality = GraphicsQuality::Off;
    settings.video.bloom = false;
    effects = coordinator.applyUserSettings(settings);
    CHECK(!effects.shadowQuality && !effects.antiAliasingSamples);
    CHECK(presentation.quality.weather == GraphicsQuality::Off && !presentation.quality.bloom);
    CHECK(presentation.quality.shadows == GraphicsQuality::Medium);
    CHECK(!coordinator.userSettings().video.automaticGraphics);
    CHECK(!coordinator.applyAutomaticGraphics(coordinator.userSettings().video, true).shadowQuality);
    CHECK(!coordinator.userSettings().video.automaticGraphics);
}

void testPresentationAndPacingProduceTargetedEffects()
{
    sokoban::PlayerProfile profile;
    sokoban::PresentationSettings presentation;
    sokoban::SettingsCoordinator coordinator(profile, presentation);
    (void)coordinator.initialize();

    sokoban::UserSettings settings = coordinator.userSettings();
    settings.video.vsync = false;
    settings.video.allowTearing = true;
    settings.video.frameRateLimit = 120;
    const sokoban::SettingsEffects effects =
        coordinator.applyUserSettings(settings);

    CHECK(effects.presentation.has_value());
    CHECK(!effects.presentation->vsync);
    CHECK(effects.presentation->allowTearing);
    CHECK(effects.frameRateLimit == 120);
    CHECK(!effects.window.has_value());
    CHECK(!effects.antiAliasingSamples.has_value());
}

void testUiScaleChangesPersistIndependentlyOfRendering()
{
    sokoban::PlayerProfile profile;
    sokoban::PresentationSettings presentation;
    sokoban::SettingsCoordinator coordinator(profile, presentation);
    (void)coordinator.initialize();

    auto settings = coordinator.userSettings();
    settings.video.uiScalePercent = 150;
    const auto effects = coordinator.applyUserSettings(settings);

    CHECK(coordinator.userSettings().video.uiScalePercent == 150);
    CHECK(effects.saveSettings);
    CHECK(!effects.window && !effects.renderScalePercent && !effects.antiAliasingSamples);
    CHECK(!effects.presentation && !effects.frameRateLimit);
    CHECK(!effects.audio && !effects.input);
}

void testAudioPersistencePolicy()
{
    sokoban::PlayerProfile profile;
    sokoban::PresentationSettings presentation;
    sokoban::SettingsCoordinator coordinator(profile, presentation);

    sokoban::PlayerProfile::AudioSettings audio =
        profile.settings.audio;
    audio.soundVolume = 0.25f;
    sokoban::SettingsEffects effects =
        coordinator.applyAudioSettings(audio, false);
    CHECK(effects.audio.has_value());
    CHECK(!effects.saveProgress);
    CHECK(!effects.saveSettings);

    effects = coordinator.applyAudioSettings(audio, true);
    CHECK(effects.saveProgress);
    CHECK(effects.saveSettings);
    CHECK(effects.immediatePersistence);
}

void testSimulationSpeedUpdatesLiveAndPersistsOnCommit()
{
    sokoban::PlayerProfile profile;
    sokoban::PresentationSettings presentation;
    sokoban::SettingsCoordinator coordinator(profile, presentation);

    sokoban::SettingsEffects effects =
        coordinator.applySimulationSpeed(2.75f, false);
    CHECK(coordinator.userSettings().gameplay.simulationSpeed == 2.75f);
    CHECK(!effects.saveProgress);
    CHECK(!effects.saveSettings);

    effects = coordinator.applySimulationSpeed(12.5f, true);
    CHECK(coordinator.userSettings().gameplay.simulationSpeed == 12.5f);
    CHECK(effects.saveProgress);
    CHECK(effects.saveSettings);
    CHECK(effects.immediatePersistence);
}

} // namespace

int main()
{
    testInitializationProducesAllStartupEffects();
    testMenuProjectionAndChangePlan();
    testUnchangedDomainsDoNotProduceRuntimeEffects();
    testQualityAndWhoChoseIt();
    testPresentationAndPacingProduceTargetedEffects();
    testUiScaleChangesPersistIndependentlyOfRendering();
    testAudioPersistencePolicy();
    testSimulationSpeedUpdatesLiveAndPersistsOnCommit();

    if (failures == 0) {
        std::cout << "SettingsCoordinatorTests: " << checks
                  << " checks passed\n";
        return 0;
    }
    std::cerr << "SettingsCoordinatorTests: " << failures << " of "
              << checks << " checks failed\n";
    return 1;
}
