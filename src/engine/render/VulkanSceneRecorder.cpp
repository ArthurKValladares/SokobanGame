#include "engine/render/VulkanSceneRecorder.hpp"

#include "engine/FrameArena.hpp"
#include "engine/render/SceneRecordingSession.hpp"
#include "engine/ui/FontAtlas.hpp"

namespace sokoban {

VulkanSceneRecorder::VulkanSceneRecorder()
    : scratch_(std::make_unique<Scratch>())
    , recordingArena_(std::make_unique<FrameArena>(
          "scene recording", backgroundIslandFieldArenaBytes()))
{
}

VulkanSceneRecorder::~VulkanSceneRecorder() = default;

void VulkanSceneRecorder::setDebugLabelFont(const FontAtlas& font)
{
    // Retain only metrics and UVs; the uploaded font texture supplies pixels.
    // This also avoids borrowing the caller's FontAtlas lifetime.
    debugLabelFont_ = std::make_unique<DebugLabelFont>(DebugLabelFont {
        .glyphs = {},
        .pixelHeight = font.pixelHeight(),
        .ascent = font.ascent(),
        .lineHeight = font.lineHeight(),
    });
    char character = ' ';
    for (FontGlyph& glyph : debugLabelFont_->glyphs) {
        glyph = font.glyph(character++);
    }
}

RenderStats VulkanSceneRecorder::record(
    const Resources& resources,
    const FrameConfiguration& configuration,
    const FrameInputs& inputs)
{
    return SceneRecordingSession(resources, configuration, inputs, *this).record();
}

template <typename Read>
void VulkanSceneRecorder::readTimings(RenderStats& stats, Read&& read) const
{
    stats.recorderSetupTiming = read(setupTimeTelemetry_);
    stats.gameCommandRecordingTiming = read(gameTimeTelemetry_);
    stats.shadowCommandRecordingTiming = read(shadowTimeTelemetry_);
    stats.sceneCommandRecordingTiming = read(sceneTimeTelemetry_);
    stats.ssaoCommandRecordingTiming = read(ssaoTimeTelemetry_);
    stats.atmosphereCommandRecordingTiming = read(atmosphereTimeTelemetry_);
    stats.previewCommandRecordingTiming = read(previewTimeTelemetry_);
    stats.outputCommandRecordingTiming = read(outputTimeTelemetry_);
}

void VulkanSceneRecorder::populateTimingStats(RenderStats& stats) const
{
    readTimings(stats, [](const FrameTimeTelemetry& telemetry) {
        return renderPhaseTiming(telemetry.summary());
    });
}

void VulkanSceneRecorder::populateLatestTimingStats(RenderStats& stats) const
{
    readTimings(stats, latestPhaseTiming);
    // The last preview may have been recorded long before this frame.
    if (stats.scenePreparations <= 1) {
        stats.previewCommandRecordingTiming = {};
    }
}

} // namespace sokoban
