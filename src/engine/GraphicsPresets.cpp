#include "engine/GraphicsPresets.hpp"

#include <algorithm>

namespace sokoban {
namespace {

using Quality = GraphicsQuality;
using Video = UserSettings::Video;

[[nodiscard]] Video presetValues(GraphicsPreset preset)
{
    Video video;
    video.customRenderScale = false;
    switch (preset) {
    case GraphicsPreset::Lowest:
        video.antiAliasingSamples = 1;
        video.renderScalePercent = 50;
        video.shadowQuality = video.weatherQuality = video.fogQuality = Quality::Off;
        video.waterReflections = video.bloom = video.backgroundIslands = video.ambientOcclusion = false;
        break;
    case GraphicsPreset::Low:
        video.antiAliasingSamples = 1;
        video.renderScalePercent = 67;
        video.shadowQuality = video.weatherQuality = video.fogQuality = Quality::Low;
        video.waterReflections = video.ambientOcclusion = false;
        video.bloom = video.backgroundIslands = true;
        break;
    case GraphicsPreset::Medium:
        video.antiAliasingSamples = 2;
        video.renderScalePercent = 75;
        video.shadowQuality = video.weatherQuality = video.fogQuality = Quality::Medium;
        video.waterReflections = video.bloom = video.backgroundIslands = video.ambientOcclusion = true;
        break;
    case GraphicsPreset::High:
        video.antiAliasingSamples = 4;
        video.renderScalePercent = 100;
        video.shadowQuality = video.weatherQuality = video.fogQuality = Quality::High;
        video.waterReflections = video.bloom = video.backgroundIslands = video.ambientOcclusion = true;
        break;
    }
    return video;
}

// Everything a preset decides. The one list of it.
void copyPresetValues(const Video& from, Video& to)
{
    to.antiAliasingSamples = from.antiAliasingSamples;
    to.renderScalePercent = from.renderScalePercent;
    to.customRenderScale = from.customRenderScale;
    to.shadowQuality = from.shadowQuality;
    to.weatherQuality = from.weatherQuality;
    to.fogQuality = from.fogQuality;
    to.waterReflections = from.waterReflections;
    to.bloom = from.bloom;
    to.backgroundIslands = from.backgroundIslands;
    to.ambientOcclusion = from.ambientOcclusion;
}

} // namespace

void applyGraphicsPreset(Video& video, GraphicsPreset preset)
{
    copyPresetValues(presetValues(preset), video);
}

std::optional<GraphicsPreset> graphicsPresetOf(const Video& video)
{
    for (std::size_t index = 0; index < graphicsPresetCount; ++index) {
        const auto preset = static_cast<GraphicsPreset>(index);
        Video set = video;
        applyGraphicsPreset(set, preset);
        if (set == video) return preset;
    }
    return std::nullopt;
}

bool sameGraphics(const Video& a, const Video& b)
{
    Video merged = a;
    copyPresetValues(b, merged);
    // The percentage only counts while it is used.
    if (b.customRenderScale) merged.customRenderScalePercent = b.customRenderScalePercent;
    merged.frameRateLimit = b.frameRateLimit;
    merged.vsync = b.vsync;
    merged.allowTearing = b.allowTearing;
    return merged == a;
}

GraphicsPreset suggestedGraphicsPreset(const GraphicsHardware& hardware)
{
    if (hardware.integratedGpu) return GraphicsPreset::Low;
    // A laptop's fans are what the player hears. Past 2560 x 1440 every pixel
    // of High is too much for an ordinary card as well.
    constexpr std::uint64_t manyPixels = 2560ULL * 1440ULL;
    return hardware.laptop || hardware.screenPixels > manyPixels ? GraphicsPreset::Medium
                                                                : GraphicsPreset::High;
}

bool chooseFirstGraphics(Video& video, const GraphicsHardware& hardware)
{
    if (!video.automaticGraphics || !sameGraphics(video, Video {})) return false;
    applyGraphicsPreset(video, suggestedGraphicsPreset(hardware));
    video.frameRateLimit = config::firstLaunchFrameRateLimit;
    video.powerSaving = hardware.laptop || hardware.integratedGpu;
    return true;
}

void GraphicsTuner::start()
{
    watching_ = true;
    watched_ = 0;
    slow_ = 0;
    disturb();
}

void GraphicsTuner::disturb()
{
    settling_ = settlingFrames;
    count_ = 0;
}

GraphicsTuner::Advice GraphicsTuner::observe(double gpuMilliseconds, double frameBudgetMilliseconds)
{
    if (!watching_) return Advice::None;
    ++watched_;
    if (settling_ > 0) {
        --settling_;
        return Advice::None;
    }
    window_[count_++] = gpuMilliseconds;
    if (count_ < window_.size()) return Advice::None;
    count_ = 0;
    const auto middle = window_.begin() + static_cast<std::ptrdiff_t>(window_.size() / 2);
    std::nth_element(window_.begin(), middle, window_.end());
    if (*middle > frameBudgetMilliseconds * busiestShare) {
        if (++slow_ < slowWindows) return Advice::None;
        slow_ = 0;
        disturb();
        return Advice::Lower;
    }
    slow_ = 0;
    if (watched_ < watchedFrames) return Advice::None;
    watching_ = false;
    return Advice::Finished;
}

} // namespace sokoban
