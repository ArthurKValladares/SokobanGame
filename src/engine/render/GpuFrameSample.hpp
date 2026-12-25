#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

namespace sokoban {

struct GpuFramePhaseMetadata {
    std::string_view name;
    // -1 denotes a top-level phase. Child intervals overlap their parents.
    int parentIndex = -1;
};

inline constexpr std::array gpuFramePhases {
    GpuFramePhaseMetadata { "shadows", -1 },
    GpuFramePhaseMetadata { "scene", -1 },
    GpuFramePhaseMetadata { "scene_raster", 1 },
    GpuFramePhaseMetadata { "scene_faces", 2 },
    GpuFramePhaseMetadata { "scene_models", 2 },
    GpuFramePhaseMetadata { "scene_depth_publish", 1 },
    GpuFramePhaseMetadata { "scene_translucency", 1 },
    GpuFramePhaseMetadata { "scene_particles", 6 },
    GpuFramePhaseMetadata { "scene_mirror_continuation", -1 },
    GpuFramePhaseMetadata { "ssao", -1 },
    GpuFramePhaseMetadata { "ssao_snapshot", 9 },
    GpuFramePhaseMetadata { "ssao_occlusion", 9 },
    GpuFramePhaseMetadata { "ssao_composite", 9 },
    GpuFramePhaseMetadata { "atmosphere", -1 },
    GpuFramePhaseMetadata { "atmosphere_global", 13 },
    GpuFramePhaseMetadata { "atmosphere_global_integration", 14 },
    GpuFramePhaseMetadata { "atmosphere_global_composite", 14 },
    GpuFramePhaseMetadata { "atmosphere_volumes", 13 },
    GpuFramePhaseMetadata { "weather", -1 },
    GpuFramePhaseMetadata { "output", -1 },
};
inline constexpr std::size_t gpuFramePhaseCount = gpuFramePhases.size();

// Emitted when an existing frame fence completes. frameId is the application's
// original submitted ID, never the newer frame that collects these timestamps.
struct GpuFrameSample {
    uint64_t frameId = 0;
    bool available = false;
    double frameMilliseconds = 0.0;
    std::array<double, gpuFramePhaseCount> phaseMilliseconds {};
    // A skipped pass has no executed bit. A recorded but missing query has an
    // executed bit without an available bit; neither is a measured zero.
    uint64_t executedPhaseMask = 0;
    uint64_t availablePhaseMask = 0;
};

} // namespace sokoban
