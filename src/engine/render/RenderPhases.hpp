#pragma once

#include "engine/render/RenderTypes.hpp"

#include <algorithm>
#include <array>
#include <span>
#include <string_view>

namespace sokoban {

struct RenderPhase {
    // Indented under the phase it is part of.
    std::string_view label;
    RenderPhaseTiming RenderStats::* timing;
};

// Every phase the renderer times, CPU and GPU, in the order they happen.
inline constexpr std::array renderPhases {
    RenderPhase { "Asset scheduling", &RenderStats::assetSchedulingTiming },
    RenderPhase { "Frame-fence wait", &RenderStats::frameFenceWaitTiming },
    RenderPhase { "Asset maintenance", &RenderStats::assetMaintenanceTiming },
    RenderPhase { "Image acquisition", &RenderStats::imageAcquisitionTiming },
    RenderPhase { "Command recording", &RenderStats::commandRecordingTiming },
    RenderPhase { "Submit/present", &RenderStats::submitPresentTiming },
    RenderPhase { "  Recorder setup", &RenderStats::recorderSetupTiming },
    RenderPhase { "  Game command recording", &RenderStats::gameCommandRecordingTiming },
    RenderPhase { "    Shadow command recording", &RenderStats::shadowCommandRecordingTiming },
    RenderPhase { "    Scene command recording", &RenderStats::sceneCommandRecordingTiming },
    RenderPhase { "  SSAO command recording", &RenderStats::ssaoCommandRecordingTiming },
    RenderPhase { "  Atmosphere command recording", &RenderStats::atmosphereCommandRecordingTiming },
    RenderPhase { "  Preview command recording", &RenderStats::previewCommandRecordingTiming },
    RenderPhase { "  Output/UI command recording", &RenderStats::outputCommandRecordingTiming },
    RenderPhase { "Asset publication events", &RenderStats::assetPublicationEventTiming },
    RenderPhase { "GPU shadows", &RenderStats::gpuShadowTiming },
    RenderPhase { "GPU scene color/depth", &RenderStats::gpuSceneTiming },
    RenderPhase { "  GPU scene raster/resolve", &RenderStats::gpuSceneRasterTiming },
    RenderPhase { "    GPU scene surfaces", &RenderStats::gpuSceneFacesTiming },
    RenderPhase { "    GPU scene models", &RenderStats::gpuSceneModelsTiming },
    RenderPhase { "  GPU scene depth publish", &RenderStats::gpuSceneDepthPublishTiming },
    RenderPhase { "  GPU scene translucency", &RenderStats::gpuSceneTranslucencyTiming },
    RenderPhase { "    GPU particles", &RenderStats::gpuParticleTiming },
    RenderPhase { "  GPU mirror continuation", &RenderStats::gpuSceneMirrorContinuationTiming },
    RenderPhase { "GPU SSAO", &RenderStats::gpuSsaoTiming },
    RenderPhase { "  GPU SSAO scene snapshot", &RenderStats::gpuSsaoSnapshotTiming },
    RenderPhase { "  GPU SSAO occlusion", &RenderStats::gpuSsaoOcclusionTiming },
    RenderPhase { "  GPU SSAO composite", &RenderStats::gpuSsaoCompositeTiming },
    RenderPhase { "GPU volumetric atmosphere", &RenderStats::gpuAtmosphereTiming },
    RenderPhase { "  GPU global atmosphere", &RenderStats::gpuAtmosphereGlobalTiming },
    RenderPhase { "    GPU ray integration", &RenderStats::gpuAtmosphereGlobalIntegrationTiming },
    RenderPhase { "    GPU depth-aware composite", &RenderStats::gpuAtmosphereGlobalCompositeTiming },
    RenderPhase { "  GPU bounded fog volumes", &RenderStats::gpuAtmosphereVolumesTiming },
    RenderPhase { "GPU weather", &RenderStats::gpuWeatherTiming },
    RenderPhase { "GPU output/UI", &RenderStats::gpuOutputTiming },
};

inline constexpr auto firstGpuRenderPhase = static_cast<std::size_t>(
    std::ranges::find(renderPhases, "GPU shadows", &RenderPhase::label) - renderPhases.begin());
inline constexpr std::span cpuRenderPhases = std::span(renderPhases).first<firstGpuRenderPhase>();
inline constexpr std::span gpuRenderPhases = std::span(renderPhases).subspan<firstGpuRenderPhase>();

} // namespace sokoban
