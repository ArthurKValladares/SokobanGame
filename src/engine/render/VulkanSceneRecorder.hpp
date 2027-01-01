#pragma once

#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/FrameTimeTelemetry.hpp"
#include "engine/render/IslandShadow.hpp"
#include "engine/render/PointShadowFaceCache.hpp"
#include "engine/render/RenderTypes.hpp"
#include "engine/render/WeatherLook.hpp"
#include "engine/ui/Ui.hpp"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <memory>
#include <optional>

namespace sokoban {

class VulkanModelResources;
class VulkanGroundChunkCache;
class VulkanUiResources;
class VulkanGpuProfiler;
class VulkanOcclusionQueries;
class VulkanPipelineFactory;
class VulkanSceneDescriptors;
class VulkanShadowPass;
class VulkanColorTarget;
class VulkanWeatherResources;
struct VulkanPostTargets;
class VulkanWaterCellCache;
class VulkanSwapchainResources;
class SceneRecordingSession;

// Owns Vulkan command encoding for one prepared frame. It does not own any
// Vulkan handles; the renderer supplies the resources whose lifetimes bracket
// each record() call.
class VulkanSceneRecorder {
public:
    // How much of the main view's width and height a preview covers, in its
    // middle.
    static constexpr float previewScale = 0.75f;

    VulkanSceneRecorder();
    ~VulkanSceneRecorder();

    VulkanSceneRecorder(const VulkanSceneRecorder&) = delete;
    VulkanSceneRecorder& operator=(const VulkanSceneRecorder&) = delete;

    void setDebugLabelFont(const FontAtlas& font);

    struct Resources {
        VkDevice device = VK_NULL_HANDLE;
        VulkanGpuProfiler& gpuProfiler;
        VulkanOcclusionQueries& occlusionQueries;
        VulkanSwapchainResources& swapchain;
        VulkanShadowPass& shadowPass;
        VulkanColorTarget& cloudLightMap;
        VulkanWeatherResources& weather;
        VulkanPostTargets& postTargets;
        VulkanWaterCellCache& waterCellCache;
        VulkanSceneDescriptors& sceneDescriptors;
        const VulkanPipelineFactory& pipelines;
        VulkanModelResources& modelResources;
        VulkanGroundChunkCache& groundChunkResources;
        VulkanUiResources& uiResources;
    };

    struct FrameConfiguration {
        uint32_t descriptorFrameIndex = 0;
        uint32_t activeSamples = 1;
        bool wireframeEnabled = false;
        // Back-face culling for glTF model draws. Tile quads are excluded:
        // they are already rejected on the CPU by IsoScenePreparer and their
        // winding after CPU projection is not guaranteed. Exposed as a
        // developer toggle because a model authored with inverted winding
        // disappears rather than degrading, and that is worth being able to
        // A/B in one click rather than by editing code.
        bool modelBackfaceCulling = true;
        float wireframeLineWidth = 1.0f;
        uint64_t statsFrameIndex = 0;
        uint64_t pipelineRebuilds = 0;
        uint64_t swapchainRecreations = 0;
        uint64_t swapchainRecreationDeferrals = 0;
        uint64_t renderResourceReconfigurations = 0;
        uint64_t presentQueueRetirementWaits = 0;
        uint32_t retiredRenderResourceSets = 0;
        bool rendererReconfigurationPending = false;
        bool developerWorkspaceVisible = false;
    };

    struct SceneInput {
        const RenderFrameData& frameData;
        const PreparedRenderScene& prepared;
    };

    // All values are borrowed for the duration of record(). Keeping the
    // optional preview as one scene prevents callers from supplying frame
    // data without the prepared draw lists that belong to it (or vice versa).
    struct FrameInputs {
        VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
        uint32_t imageIndex = 0;
        SceneInput game;
        std::optional<SceneInput> preview;
        const UiDrawData& uiDrawData;
    };

    [[nodiscard]] RenderStats record(
        const Resources& resources,
        const FrameConfiguration& configuration,
        const FrameInputs& inputs);

    // Summaries sort the fixed timing histories. Keep that diagnostic work
    // out of the recording hot path and perform it only for a stats consumer.
    void populateTimingStats(RenderStats& stats) const;
    // Only .available, .samples and .latestMilliseconds are populated.
    void populateLatestTimingStats(RenderStats& stats) const;

    void setPointShadowCacheEnabled(bool enabled)
    {
        pointShadowCacheEnabled_ = enabled;
        if (!enabled) invalidatePointShadows();
    }

    // For when the maps themselves were replaced.
    void invalidatePointShadows()
    {
        for (std::size_t lightIndex = 0;
             lightIndex < RenderFrameData::pointLightCapacity;
             ++lightIndex) {
            pointShadowFaceCache_.invalidate(lightIndex);
        }
    }

    void setScratchReuseEnabled(bool enabled)
    {
        scratchReuseEnabled_ = enabled;
    }

private:
    friend class SceneRecordingSession;
    struct Scratch;
    struct DebugLabelFont;
    // Gives each phase of the statistics what `read` makes of its history.
    template <typename Read>
    void readTimings(RenderStats& stats, Read&& read) const;

    std::unique_ptr<DebugLabelFont> debugLabelFont_;

    bool pointShadowCacheEnabled_ = true;
    bool scratchReuseEnabled_ = true;
    PointShadowFaceCache pointShadowFaceCache_;
    // The island's shadow on the clouds, for the main view and for a
    // preview that brings its own frame.
    IslandShadowCache islandShadow_;
    IslandShadowCache previewIslandShadow_;
    // The board as the main view's weather meets it, and how far its wind has
    // blown.
    WeatherGround weatherGround_;
    WeatherClock weatherClock_;
    std::array<std::vector<PointShadowModelState>,
        RenderFrameData::pointLightCapacity> pointShadowModelStateScratch_;
    std::unique_ptr<Scratch> scratch_;
    // What recording one frame needs for that frame only.
    std::unique_ptr<FrameArena> recordingArena_;
    FrameTimeTelemetry setupTimeTelemetry_ {};
    FrameTimeTelemetry gameTimeTelemetry_ {};
    FrameTimeTelemetry shadowTimeTelemetry_ {};
    FrameTimeTelemetry sceneTimeTelemetry_ {};
    FrameTimeTelemetry ssaoTimeTelemetry_ {};
    FrameTimeTelemetry atmosphereTimeTelemetry_ {};
    FrameTimeTelemetry previewTimeTelemetry_ {};
    FrameTimeTelemetry outputTimeTelemetry_ {};
};

} // namespace sokoban
