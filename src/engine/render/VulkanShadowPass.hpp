#pragma once

#include "engine/render/LightingConfig.hpp"
#include "engine/render/RenderTypes.hpp"
#include "engine/render/VulkanResourceUtils.hpp"

#include <vulkan/vulkan.h>

#include <array>

namespace sokoban {

// The depth maps the lights see the board in: one for the sun, and a cube of
// six faces for each point light.
class VulkanShadowPass {
public:
    VulkanShadowPass() = default;
    ~VulkanShadowPass();

    VulkanShadowPass(const VulkanShadowPass&) = delete;
    VulkanShadowPass& operator=(const VulkanShadowPass&) = delete;

    void create(
        VulkanMemoryAllocator& allocator,
        VkDevice device,
        VkFormat format,
        config::ShadowMapSizes sizes = {});
    void destroy();

    // Each map is cleared for the pass that begin opens. What is drawn in it,
    // and with which state, is the caller's.
    void begin(VkCommandBuffer commandBuffer, RenderStats& stats);
    void end(VkCommandBuffer commandBuffer, RenderStats& stats);
    void beginPointFace(
        VkCommandBuffer commandBuffer,
        uint32_t lightIndex,
        uint32_t cubeFace,
        RenderStats& stats);
    void endPointFace(VkCommandBuffer commandBuffer) const;
    // The scene shaders read the cubes even when no light drew one, so this
    // is called every frame.
    void finishPointShadows(
        VkCommandBuffer commandBuffer,
        RenderStats& stats);

    // Opens a pass that clears a square depth map and draws in it alone.
    static void beginMap(
        VkCommandBuffer commandBuffer,
        VkImageView view,
        uint32_t size,
        RenderStats& stats);

    [[nodiscard]] config::ShadowMapSizes sizes() const { return sizes_; }
    [[nodiscard]] VkFormat format() const { return format_; }
    [[nodiscard]] VkImageView imageView() const { return image_.view; }
    [[nodiscard]] VkSampler sampler() const { return sampler_; }
    [[nodiscard]] VkImageView pointImageView() const {
        return pointImage_.view;
    }
    [[nodiscard]] VkSampler pointSampler() const { return pointSampler_; }

private:
    static constexpr uint32_t pointLayerCount =
        static_cast<uint32_t>(RenderFrameData::pointLightCapacity * 6);

    void createPointImage();
    VkDevice device_ = VK_NULL_HANDLE;
    VulkanMemoryAllocator* allocator_ = nullptr;
    VkFormat format_ = VK_FORMAT_UNDEFINED;
    config::ShadowMapSizes sizes_ {};
    vulkanResources::OwnedImage image_ {};
    vulkanResources::OwnedImage pointImage_ {};
    std::array<VkImageView, pointLayerCount> pointLayerViews_ {};
    VkSampler sampler_ = VK_NULL_HANDLE;
    VkSampler pointSampler_ = VK_NULL_HANDLE;
    vulkanResources::ImageState state_ {};
    vulkanResources::ImageState pointState_ {};
};

} // namespace sokoban
