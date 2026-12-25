#pragma once

#include "engine/render/RenderTypes.hpp"
#include "engine/render/VulkanPostTargets.hpp"
#include "engine/render/VulkanResourceUtils.hpp"

#include <vulkan/vulkan.h>

namespace sokoban {

// What the weather needs whatever the size of the window: the tiling noise
// its media are made of, and the board as it is seen from straight above,
// which tells what is in the air where it lands. The targets that follow the
// scene's size are in VulkanPostTargets.
class VulkanWeatherResources {
public:
    // Eight texels or more to a cell, whatever the size of the board.
    static constexpr uint32_t groundMapSize = 512;
    static constexpr VkFormat groundMapFormat = VK_FORMAT_R16G16B16A16_SFLOAT;

    VulkanWeatherResources() = default;
    ~VulkanWeatherResources();

    VulkanWeatherResources(const VulkanWeatherResources&) = delete;
    VulkanWeatherResources& operator=(const VulkanWeatherResources&) = delete;

    void create(
        VulkanMemoryAllocator& allocator,
        VkDevice device,
        VkCommandPool commandPool,
        VkQueue graphicsQueue,
        VkFormat depthFormat);
    void destroy();

    // The depth of the board from above, drawn as a shadow map is.
    void beginGroundDepth(VkCommandBuffer commandBuffer, RenderStats& stats);
    void endGroundDepth(VkCommandBuffer commandBuffer, RenderStats& stats);
    // What weather_ground.frag.glsl makes of that depth.
    [[nodiscard]] VulkanColorTarget& groundMap() { return groundMap_; }
    [[nodiscard]] const VulkanColorTarget& groundMap() const { return groundMap_; }

    [[nodiscard]] VkImageView groundDepthView() const { return groundDepth_.view; }
    [[nodiscard]] VkImageView noiseView() const { return noise_.view; }
    [[nodiscard]] VkSampler noiseSampler() const { return noiseSampler_; }

private:
    void createNoise(VkCommandPool commandPool, VkQueue graphicsQueue);

    VkDevice device_ = VK_NULL_HANDLE;
    VulkanMemoryAllocator* allocator_ = nullptr;
    vulkanResources::OwnedImage noise_ {};
    VkSampler noiseSampler_ = VK_NULL_HANDLE;
    vulkanResources::OwnedImage groundDepth_ {};
    vulkanResources::ImageState groundDepthState_ {};
    VulkanColorTarget groundMap_;
};

} // namespace sokoban
