#pragma once

#include "engine/render/RenderTypes.hpp"
#include "engine/render/VulkanResourceUtils.hpp"

#include <vulkan/vulkan.h>

namespace sokoban {

// Owns the cloud light map: a small two-channel target that holds, for
// places on height zero around the board, how much of the sky beyond the
// clouds the camera sees through each and how close a cloud stands to that
// line of sight (cloud_light_map.frag.glsl). Every
// lit scene shader and every step of the volumetric pass reads it through
// CloudLight.glsl, so it is drawn once a frame, before the shadow maps.
//
// The scene pipelines name the map whether or not a draw reads it, so it
// has to be readable before any of them runs. record therefore clears it to
// an open sun and publishes it on every frame, and draws the clouds into it
// only when the frame has a cloud light.
class VulkanCloudLightPass {
public:
    // Two channels are all it holds, and every device filters this format
    // and renders to it.
    static constexpr VkFormat format = VK_FORMAT_R8G8_UNORM;
    // A texel is about an eighth of a tile on an ordinary board, which
    // keeps a cloud's edge soft on the ground. The size does not follow
    // the window: the map covers the board, not the screen.
    static constexpr uint32_t size = 512;

    VulkanCloudLightPass() = default;
    ~VulkanCloudLightPass();

    VulkanCloudLightPass(const VulkanCloudLightPass&) = delete;
    VulkanCloudLightPass& operator=(const VulkanCloudLightPass&) = delete;

    void create(VulkanMemoryAllocator& allocator, VkDevice device);
    void destroy();

    // `descriptorSet` is the view's scene set, whose frame block names the
    // rectangle the map covers and the clock the clouds drift by. With
    // `drawClouds` false, or without a pipeline, the map is left an open
    // sun.
    void record(
        VkCommandBuffer commandBuffer,
        VkPipeline pipeline,
        VkPipelineLayout pipelineLayout,
        VkDescriptorSet descriptorSet,
        bool drawClouds,
        RenderStats& stats);

    [[nodiscard]] bool valid() const;
    [[nodiscard]] VkImageView imageView() const { return image_.view; }
    [[nodiscard]] VkSampler sampler() const { return sampler_; }

private:
    VkDevice device_ = VK_NULL_HANDLE;
    VulkanMemoryAllocator* allocator_ = nullptr;
    vulkanResources::OwnedImage image_ {};
    VkSampler sampler_ = VK_NULL_HANDLE;
    bool readable_ = false;
};

} // namespace sokoban
