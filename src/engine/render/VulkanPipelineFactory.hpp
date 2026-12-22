#pragma once

#include <vulkan/vulkan.h>

#include <filesystem>
#include <cstdint>
#include <memory>

namespace sokoban {

class VulkanSceneDescriptorLayouts;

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
        // What everything that draws into the scene targets. Separate from
        // colorFormat since F2a; a pipeline created against the wrong one is
        // a dynamic-rendering format mismatch, not a subtle shading bug.
        VkFormat sceneColorFormat = VK_FORMAT_UNDEFINED;
        VkFormat depthFormat = VK_FORMAT_UNDEFINED;
        VkFormat shadowFormat = VK_FORMAT_UNDEFINED;
        VkSampleCountFlagBits sampleCount = VK_SAMPLE_COUNT_1_BIT;
        bool wireframe = false;
        bool waterCellCacheEnabled = true;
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
    [[nodiscard]] bool builtFrom(const CreateInfo& other) const;

    [[nodiscard]] VkPipelineLayout layout() const { return layout_; }
    // Blended variants. The opaque pass uses the *Opaque() accessors below;
    // these remain for the translucent pass, for UI, and for the handful of
    // opaque-pass surfaces that still carry a sub-1.0 alpha (editor previews).
    [[nodiscard]] VkPipeline scene() const { return scene_; }
    [[nodiscard]] VkPipeline water() const { return water_; }
    [[nodiscard]] VkPipeline waterCells() const { return waterCells_; }
    [[nodiscard]] VkPipelineLayout waterCellsLayout() const { return waterCellsLayout_; }
    [[nodiscard]] VkPipeline mirrorEnergy() const { return mirrorEnergy_; }
    [[nodiscard]] VkPipeline portalEnergy() const { return portalEnergy_; }
    [[nodiscard]] VkPipeline groundSplat() const { return groundSplat_; }
    [[nodiscard]] VkPipeline ui() const { return ui_; }
    [[nodiscard]] VkPipeline model() const { return model_; }
    [[nodiscard]] VkPipeline mirrorEnergyModel() const {
        return mirrorEnergyModel_;
    }
    [[nodiscard]] VkPipeline skinnedModel() const { return skinnedModel_; }
    [[nodiscard]] VkPipeline skinnedMirrorEnergyModel() const {
        return skinnedMirrorEnergyModel_;
    }
    // Colour-write-only twins of scene/groundSplat/model/skinnedModel with
    // blending disabled. Opaque geometry has no business reading the colour
    // attachment back: the blend unit costs read-modify-write bandwidth on
    // every covered sample, which at 4x-8x MSAA is the dominant cost of an
    // otherwise trivial fragment.
    [[nodiscard]] VkPipeline sceneOpaque() const { return sceneOpaque_; }
    [[nodiscard]] VkPipeline skyClouds() const { return skyClouds_; }
    [[nodiscard]] VkPipeline backgroundIslands() const { return backgroundIslands_; }
    // The islands' waterfalls: particles with no vertex buffers, blended
    // over the islands in the same pass.
    [[nodiscard]] VkPipeline backgroundIslandWaterfalls() const
    {
        return backgroundIslandWaterfalls_;
    }
    [[nodiscard]] VkPipeline cloudLightMap() const { return cloudLightMap_; }
    [[nodiscard]] VkPipeline groundBody() const { return groundBody_; }
    [[nodiscard]] VkPipeline groundBodyOpaque() const { return groundBodyOpaque_; }
    [[nodiscard]] VkPipeline groundSplatOpaque() const
    {
        return groundSplatOpaque_;
    }
    [[nodiscard]] VkPipeline groundChunkOpaque() const { return groundChunkOpaque_; }
    [[nodiscard]] VkPipeline modelOpaque() const { return modelOpaque_; }
    [[nodiscard]] VkPipeline skinnedModelOpaque() const
    {
        return skinnedModelOpaque_;
    }

    [[nodiscard]] VkPipeline shadow() const { return shadow_; }
    [[nodiscard]] VkPipeline modelShadow() const { return modelShadow_; }
    [[nodiscard]] VkPipeline groundChunkShadow() const { return groundChunkShadow_; }
    [[nodiscard]] VkPipeline skinnedModelShadow() const {
        return skinnedModelShadow_;
    }
    [[nodiscard]] VkPipeline ssao() const { return ssao_; }
    // One pipeline for both the composite and its debug visualization: they
    // are the same shader, the same format and, since the composite stopped
    // blending, the same state. params.w picks which one the draw is.
    [[nodiscard]] VkPipeline ssaoComposite() const { return ssaoComposite_; }
    [[nodiscard]] VkPipeline atmosphere() const { return atmosphere_; }
    [[nodiscard]] VkPipeline atmosphereComposite() const
    {
        return atmosphereComposite_;
    }
    [[nodiscard]] VkPipeline atmosphereCompositeMultisample() const
    {
        return atmosphereCompositeMultisample_;
    }
    [[nodiscard]] VkPipeline bloomExtract() const { return bloomExtract_; }
    [[nodiscard]] VkPipeline bloomBlur() const { return bloomBlur_; }
    [[nodiscard]] VkPipeline bloomWideHorizontal() const { return bloomWideHorizontal_; }
    [[nodiscard]] VkPipeline bloomWideVertical() const { return bloomWideVertical_; }
    [[nodiscard]] VkPipeline worldTransition() const { return worldTransition_; }
    // Scene target -> display image. The one place a scene colour becomes a
    // presentable one, which is why the range and encode decisions live in
    // its shader rather than scattered through the scene shaders.
    [[nodiscard]] VkPipeline tonemap() const { return tonemap_; }
    [[nodiscard]] VkPipeline outline() const { return outline_; }
    [[nodiscard]] VkPipeline outlineSkinned() const { return outlineSkinned_; }
    [[nodiscard]] VkPipeline outlineBox() const { return outlineBox_; }
    [[nodiscard]] VkPipeline debugLink() const { return debugLink_; }

private:
    enum class VertexLayout : uint8_t {
        None,
        Mesh,
        MeshPosition,
        GroundChunk,
        GroundChunkPosition,
        SkinnedMesh,
        SkinnedMeshPosition,
        MeshOutline,
        SkinnedMeshOutline,
    };

    // The bindings and attributes one layout needs. Shared by the scene and
    // shadow pipeline creators, which each described half the layouts.
    [[nodiscard]] static VkPipelineVertexInputStateCreateInfo vertexInputFor(
        VertexLayout layout);

    [[nodiscard]] VkShaderModule createShaderModule(const std::filesystem::path& path) const;

    // What a pipeline draws into, which decides three things together because
    // they are not independent: whether it blends, what its alpha channel
    // means, and whether the fragment shader is specialized to produce that
    // alpha.
    //
    // The scene target's alpha is not an opacity. It carries the share of
    // each pixel's light that came from the ambient term, which is what the
    // SSAO composite scales its effect by, so that occlusion stops darkening
    // direct sunlight. Opaque scene draws write it; blended scene draws must
    // leave it untouched, so a translucent surface inherits the mask of the
    // geometry behind it rather than blending garbage over it. Only a draw
    // targeting a display image still writes a real alpha.
    enum class Target : uint8_t {
        SceneBlended,
        SceneOpaque,
        Display,
    };

    enum class PostProcessBlend : uint8_t {
        Replace,
        Atmosphere,
    };

    [[nodiscard]] VkPipeline createScenePipeline(
        VkShaderModule vertexShader,
        VkShaderModule fragmentShader,
        VertexLayout vertexLayout,
        VkSampleCountFlagBits sampleCount,
        VkFormat depthFormat,
        VkFormat colorFormat,
        bool wireframe,
        Target target = Target::SceneBlended,
        bool waterCellCacheEnabled = true) const;
    [[nodiscard]] VkPipeline createShadowPipeline(
        VkShaderModule vertexShader,
        VertexLayout vertexLayout) const;
    // Fullscreen passes normally replace their target. Atmosphere is the one
    // exception: fixed-function blending applies scattering + transmittance
    // directly to the existing scene without first copying that scene.
    [[nodiscard]] VkPipeline createPostProcessPipeline(
        VkShaderModule vertexShader,
        VkShaderModule fragmentShader,
        VkFormat colorFormat,
        VkSampleCountFlagBits sampleCount = VK_SAMPLE_COUNT_1_BIT,
        PostProcessBlend blend = PostProcessBlend::Replace) const;

    VkDevice device_ = VK_NULL_HANDLE;
    // Empty until create succeeds. Holds the descriptor layouts alive.
    CreateInfo createdFrom_;
    VkPipelineCache pipelineCache_ = VK_NULL_HANDLE;
    VkFormat shadowFormat_ = VK_FORMAT_UNDEFINED;
    VkPipelineLayout layout_ = VK_NULL_HANDLE;
    VkPipeline scene_ = VK_NULL_HANDLE;
    VkPipeline sceneOpaque_ = VK_NULL_HANDLE;
    VkPipeline skyClouds_ = VK_NULL_HANDLE;
    VkPipeline backgroundIslands_ = VK_NULL_HANDLE;
    VkPipeline backgroundIslandWaterfalls_ = VK_NULL_HANDLE;
    VkPipeline cloudLightMap_ = VK_NULL_HANDLE;
    VkPipeline groundSplatOpaque_ = VK_NULL_HANDLE;
    VkPipeline groundChunkOpaque_ = VK_NULL_HANDLE;
    VkPipeline modelOpaque_ = VK_NULL_HANDLE;
    VkPipeline skinnedModelOpaque_ = VK_NULL_HANDLE;
    VkPipeline water_ = VK_NULL_HANDLE;
    VkPipeline waterCells_ = VK_NULL_HANDLE;
    VkPipelineLayout waterCellsLayout_ = VK_NULL_HANDLE;
    VkPipeline mirrorEnergy_ = VK_NULL_HANDLE;
    VkPipeline portalEnergy_ = VK_NULL_HANDLE;
    VkPipeline groundSplat_ = VK_NULL_HANDLE;
    VkPipeline groundBody_ = VK_NULL_HANDLE;
    VkPipeline groundBodyOpaque_ = VK_NULL_HANDLE;
    VkPipeline ui_ = VK_NULL_HANDLE;
    VkPipeline model_ = VK_NULL_HANDLE;
    VkPipeline mirrorEnergyModel_ = VK_NULL_HANDLE;
    VkPipeline skinnedModel_ = VK_NULL_HANDLE;
    VkPipeline skinnedMirrorEnergyModel_ = VK_NULL_HANDLE;
    VkPipeline shadow_ = VK_NULL_HANDLE;
    VkPipeline modelShadow_ = VK_NULL_HANDLE;
    VkPipeline groundChunkShadow_ = VK_NULL_HANDLE;
    VkPipeline skinnedModelShadow_ = VK_NULL_HANDLE;
    VkPipeline ssao_ = VK_NULL_HANDLE;
    VkPipeline ssaoComposite_ = VK_NULL_HANDLE;
    VkPipeline atmosphere_ = VK_NULL_HANDLE;
    VkPipeline atmosphereComposite_ = VK_NULL_HANDLE;
    VkPipeline atmosphereCompositeMultisample_ = VK_NULL_HANDLE;
    VkPipeline bloomExtract_ = VK_NULL_HANDLE;
    VkPipeline bloomBlur_ = VK_NULL_HANDLE;
    VkPipeline bloomWideHorizontal_ = VK_NULL_HANDLE;
    VkPipeline bloomWideVertical_ = VK_NULL_HANDLE;
    VkPipeline worldTransition_ = VK_NULL_HANDLE;
    VkPipeline tonemap_ = VK_NULL_HANDLE;
    VkPipeline outline_ = VK_NULL_HANDLE;
    VkPipeline outlineSkinned_ = VK_NULL_HANDLE;
    VkPipeline outlineBox_ = VK_NULL_HANDLE;
    VkPipeline debugLink_ = VK_NULL_HANDLE;
};

} // namespace sokoban
