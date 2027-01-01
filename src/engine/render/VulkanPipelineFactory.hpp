#pragma once

#include <vulkan/vulkan.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>

namespace sokoban {

class VulkanSceneDescriptorLayouts;

// Every graphics pipeline. What each is made of stands in one table in
// VulkanPipelineFactory.cpp, in this order.
//
// A name with an Opaque twin is the blended one. The opaque pass draws with
// the twins: opaque geometry has no business reading the color attachment
// back, and the blend unit costs read-modify-write bandwidth on every covered
// sample, which at 4x-8x MSAA is the dominant cost of an otherwise trivial
// fragment. The blended ones are for the translucent pass and for the handful
// of opaque-pass surfaces that still carry an alpha below one (editor
// previews).
enum class RenderPipeline : uint8_t {
    Scene,
    SceneOpaque,
    GroundSplat,
    GroundSplatOpaque,
    GroundBody,
    GroundBodyOpaque,
    GroundChunkOpaque,
    Water,
    MirrorEnergy,
    PortalEnergy,
    SongArea,
    // In the order the opaque pass draws them.
    ModelOpaque,
    SkinnedModelOpaque,
    Model,
    SkinnedModel,
    MirrorEnergyModel,
    SkinnedMirrorEnergyModel,
    SkyClouds,
    BackgroundIslands,
    // The islands' waterfalls: particles with no vertex buffers, blended over
    // the islands in the same pass.
    BackgroundIslandWaterfalls,
    Outline,
    OutlineSkinned,
    OutlineBox,
    DebugLink,
    Shadow,
    ModelShadow,
    SkinnedModelShadow,
    GroundChunkShadow,
    CloudLightMap,
    Ssao,
    // The composite and its debug visualization: they are the same shader, the
    // same format and the same state. params.w picks which one a draw is.
    SsaoComposite,
    Atmosphere,
    AtmosphereComposite,
    AtmosphereCompositeMultisample,
    BloomExtract,
    BloomBlur,
    BloomWideHorizontal,
    BloomWideVertical,
    WorldTransition,
    WeatherGround,
    WeatherAir,
    WeatherAirSoften,
    WeatherParticles,
    WeatherCompose,
    // Scene target -> display image. The one place a scene color becomes a
    // presentable one, which is why the range and encode decisions live in its
    // shader rather than scattered through the scene shaders.
    Tonemap,
    Ui,
    Count,
};

class VulkanPipelineFactory {
public:
    struct CreateInfo {
        VkDevice device = VK_NULL_HANDLE;
        VkPipelineCache pipelineCache = VK_NULL_HANDLE;
        std::filesystem::path assetRoot;
        // Shared with the scene descriptors, and kept by the factory for as
        // long as its pipeline layout exists.
        std::shared_ptr<const VulkanSceneDescriptorLayouts> descriptorLayouts;
        // The surface's format. Only the two pipelines that draw a display
        // image use it: the tonemap pass and the UI.
        VkFormat colorFormat = VK_FORMAT_UNDEFINED;
        // What everything that draws into the scene targets. A pipeline
        // created against the wrong one of the two is a dynamic-rendering
        // format mismatch, not a subtle shading bug.
        VkFormat sceneColorFormat = VK_FORMAT_UNDEFINED;
        VkFormat depthFormat = VK_FORMAT_UNDEFINED;
        VkFormat shadowFormat = VK_FORMAT_UNDEFINED;
        VkSampleCountFlagBits sampleCount = VK_SAMPLE_COUNT_1_BIT;
        bool wireframe = false;
        bool waterCellCacheEnabled = true;

        bool operator==(const CreateInfo&) const = default;
    };

    VulkanPipelineFactory() = default;
    ~VulkanPipelineFactory();

    VulkanPipelineFactory(const VulkanPipelineFactory&) = delete;
    VulkanPipelineFactory& operator=(const VulkanPipelineFactory&) = delete;

    void create(CreateInfo createInfo);
    void destroy();
    // True when create(other) would build the same pipelines again: the same
    // device, layouts, formats, sample count and switches. Nothing a pipeline
    // is built from depends on a render target's size, so a factory survives
    // a swapchain or render-scale change for which this holds. Shader files
    // are not compared; a caller that knows they changed must rebuild.
    [[nodiscard]] bool builtFrom(const CreateInfo& other) const
    {
        return created_ && createdFrom_ == other;
    }

    // Every handle is valid once create has returned.
    [[nodiscard]] VkPipeline operator[](RenderPipeline pipeline) const
    {
        return pipelines_[static_cast<std::size_t>(pipeline)];
    }
    // The layout all of them share.
    [[nodiscard]] VkPipelineLayout layout() const { return layout_; }
    // The one compute pipeline, which fills the cache the water shader reads.
    [[nodiscard]] VkPipeline waterCells() const { return waterCells_; }
    [[nodiscard]] VkPipelineLayout waterCellsLayout() const { return waterCellsLayout_; }

private:
    void createLayouts();

    // What the pipelines are built from. Holds the descriptor layouts alive.
    CreateInfo createdFrom_;
    bool created_ = false;
    std::array<VkPipeline, static_cast<std::size_t>(RenderPipeline::Count)> pipelines_ {};
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline waterCells_ = VK_NULL_HANDLE;
    VkPipelineLayout waterCellsLayout_ = VK_NULL_HANDLE;
};

} // namespace sokoban
