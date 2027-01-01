#include "TestHarness.hpp"

#include "engine/GraphicsPresets.hpp"
#include "engine/PresentationSettings.hpp"

#include <iostream>

namespace {

using namespace sokoban;
using Video = UserSettings::Video;

void testPresetsAreRecognizedByTheirValues()
{
    for (const auto preset : { GraphicsPreset::Lowest, GraphicsPreset::Low, GraphicsPreset::Medium,
             GraphicsPreset::High }) {
        Video video;
        video.windowWidth = 1600;
        video.exposureEv = 0.5f;
        video.frameRateLimit = 120;
        applyGraphicsPreset(video, preset);
        CHECK(graphicsPresetOf(video) == preset);
        // What a preset does not decide stays.
        CHECK(video.windowWidth == 1600 && video.exposureEv == 0.5f && video.frameRateLimit == 120);
        video.weatherQuality = video.weatherQuality == GraphicsQuality::Off ? GraphicsQuality::High
                                                                          : GraphicsQuality::Off;
        CHECK(!graphicsPresetOf(video));
    }
    // The defaults are the game as authored.
    CHECK(graphicsPresetOf(Video {}) == GraphicsPreset::High);
}

void testSameGraphicsIgnoresWhatTheGpuDoesNotFeel()
{
    Video a;
    Video b;
    b.windowWidth = 800;
    b.uiScalePercent = 75;
    b.automaticGraphics = false;
    b.customRenderScalePercent = 40; // Not in use.
    CHECK(sameGraphics(a, b) && sameGraphics(b, a));
    b.frameRateLimit = 60;
    CHECK(!sameGraphics(a, b));
    b = a;
    b.customRenderScale = true;
    CHECK(!sameGraphics(a, b) && !sameGraphics(b, a));
    b = a;
    b.fogQuality = GraphicsQuality::Low;
    CHECK(!sameGraphics(a, b));
}

void testFirstLaunchSuitsTheComputer()
{
    constexpr std::uint64_t fullHd = 1920ULL * 1080ULL;
    CHECK(suggestedGraphicsPreset({ .screenPixels = fullHd }) == GraphicsPreset::High);
    CHECK(suggestedGraphicsPreset({ .screenPixels = 3840ULL * 2160ULL }) == GraphicsPreset::Medium);
    CHECK(suggestedGraphicsPreset({ .laptop = true, .screenPixels = fullHd }) == GraphicsPreset::Medium);
    CHECK(suggestedGraphicsPreset({ .integratedGpu = true, .screenPixels = fullHd }) == GraphicsPreset::Low);

    Video video;
    CHECK(chooseFirstGraphics(video, { .laptop = true, .screenPixels = fullHd }));
    CHECK(graphicsPresetOf(video) == GraphicsPreset::Medium && video.frameRateLimit == 60);
    CHECK(video.automaticGraphics && video.powerSaving);
    // Once is enough: the second launch goes on from there.
    CHECK(!chooseFirstGraphics(video, { .integratedGpu = true }));

    Video desktop;
    CHECK(chooseFirstGraphics(desktop, { .screenPixels = fullHd }) && !desktop.powerSaving);

    // A choice of the player's is never touched.
    Video chosen;
    chosen.antiAliasingSamples = 8;
    const Video before = chosen;
    CHECK(!chooseFirstGraphics(chosen, { .integratedGpu = true }) && chosen == before);
    chosen = {};
    chosen.automaticGraphics = false;
    CHECK(!chooseFirstGraphics(chosen, { .integratedGpu = true }));
}

void testTunerLowersOnlyWhatIsTooMuch()
{
    using Advice = GraphicsTuner::Advice;
    constexpr double budget = 1000.0 / 60.0;
    GraphicsTuner tuner;
    CHECK(tuner.observe(100.0, budget) == Advice::None); // Not started.
    tuner.start();
    for (std::uint32_t i = 0; i < GraphicsTuner::settlingFrames; ++i)
        CHECK(tuner.observe(100.0, budget) == Advice::None);
    // A few slow frames among many are not a slow GPU.
    for (std::size_t i = 0; i < GraphicsTuner::windowFrames; ++i)
        CHECK(tuner.observe(i % 3 == 0 ? 100.0 : 5.0, budget) == Advice::None);
    // Neither is a while in which another program has the GPU, even with a
    // pause in between.
    constexpr auto slowFrames = GraphicsTuner::windowFrames * GraphicsTuner::slowWindows;
    for (std::size_t i = 0; i < slowFrames - GraphicsTuner::windowFrames; ++i)
        CHECK(tuner.observe(15.0, budget) == Advice::None);
    for (std::size_t i = 0; i < GraphicsTuner::windowFrames; ++i)
        CHECK(tuner.observe(5.0, budget) == Advice::None);
    Advice advice = Advice::None;
    for (std::size_t i = 0; i < slowFrames; ++i) {
        CHECK(advice == Advice::None);
        advice = tuner.observe(15.0, budget);
    }
    CHECK(advice == Advice::Lower);
    // The change is given time before it is judged.
    std::uint32_t frames = 0;
    do {
        advice = tuner.observe(15.0, budget);
        ++frames;
    } while (advice == Advice::None);
    CHECK(advice == Advice::Lower && frames == GraphicsTuner::settlingFrames + slowFrames);

    tuner.start();
    frames = 0;
    do {
        advice = tuner.observe(5.0, budget);
        ++frames;
    } while (advice == Advice::None);
    CHECK(advice == Advice::Finished && !tuner.watching() && frames >= GraphicsTuner::watchedFrames);
}

void testQualityReachesTheFrame()
{
    PresentationSettings settings;
    const auto weather = std::optional(BoardWeather::standard(WeatherKind::Rain));
    auto lighting = settings.renderLighting();
    CHECK(lighting.shadows.enabled && lighting.shadows.pointLights && lighting.fogDetail == 1.0f);
    const auto full = settings.renderWeather(weather);
    CHECK(full.board == weather && full.particleShare == 1.0f && full.particleShadows);

    settings.quality.weather = GraphicsQuality::Low;
    const auto low = settings.renderWeather(weather);
    CHECK(low.board == weather && low.airSteps < full.airSteps && low.particleShare < 1.0f);
    settings.quality.weather = GraphicsQuality::Off;
    CHECK(!settings.renderWeather(weather).board);

    settings.quality.shadows = GraphicsQuality::Low;
    lighting = settings.renderLighting();
    CHECK(lighting.shadows.enabled && !lighting.shadows.pointLights);
    settings.quality.shadows = GraphicsQuality::Off;
    CHECK(!settings.renderLighting().shadows.enabled);

    settings.quality.fog = GraphicsQuality::Medium;
    lighting = settings.renderLighting();
    CHECK(lighting.fogDetail < 1.0f && lighting.atmosphere.enabled && lighting.islandMist.enabled);
    settings.quality.fog = GraphicsQuality::Off;
    lighting = settings.renderLighting();
    CHECK(!lighting.atmosphere.enabled && !lighting.islandMist.enabled && lighting.groundFog == 0.0f);

    CHECK(settings.renderWater().reflectionStrength > 0.0f && settings.renderOutputTransform().bloomEnabled);
    settings.quality.waterReflections = settings.quality.bloom = settings.quality.backgroundIslands = false;
    CHECK(settings.renderWater().reflectionStrength == 0.0f && !settings.renderOutputTransform().bloomEnabled);
    CHECK(!settings.renderLighting().backgroundIslands.enabled);
}

} // namespace

int main()
{
    testPresetsAreRecognizedByTheirValues();
    testSameGraphicsIgnoresWhatTheGpuDoesNotFeel();
    testFirstLaunchSuitsTheComputer();
    testTunerLowersOnlyWhatIsTooMuch();
    testQualityReachesTheFrame();
    if (failures == 0) {
        std::cout << "GraphicsPresetsTests: " << checks << " checks passed\n";
        return 0;
    }
    std::cerr << "GraphicsPresetsTests: " << failures << " of " << checks << " checks failed\n";
    return 1;
}
