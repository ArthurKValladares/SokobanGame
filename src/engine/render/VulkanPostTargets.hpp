#pragma once

#include "engine/render/RenderTypes.hpp"
#include "engine/render/VulkanResourceUtils.hpp"

#include <vulkan/vulkan.h>

#include <string_view>

namespace sokoban {

// A color image that one pass draws and later passes sample, with the
// sampler they read it through: linear, and never past the edge.
class VulkanColorTarget {
public:
    VulkanColorTarget() = default;
    ~VulkanColorTarget();

    VulkanColorTarget(VulkanColorTarget&& other) noexcept;
    VulkanColorTarget& operator=(VulkanColorTarget&& other) noexcept;

    void create(
        VulkanMemoryAllocator& allocator,
        VkDevice device,
        VkFormat format,
        VkExtent2D extent,
        std::string_view name);
    void destroy();

    // Makes the image an attachment. It keeps what it holds, so that a pass
    // may load it and blend over what an earlier one left there.
    void beginDrawing(VkCommandBuffer commandBuffer, RenderStats& stats);
    // Hands the image to the fragment shaders of the passes that follow.
    void publish(VkCommandBuffer commandBuffer, RenderStats& stats);

    [[nodiscard]] VkImageView view() const { return image_.view; }
    [[nodiscard]] VkSampler sampler() const { return sampler_; }
    [[nodiscard]] VkExtent2D extent() const { return extent_; }

private:
    void transition(
        VkCommandBuffer commandBuffer,
        vulkanResources::ImageState to,
        RenderStats& stats);

    VkDevice device_ = VK_NULL_HANDLE;
    VulkanMemoryAllocator* allocator_ = nullptr;
    VkExtent2D extent_ {};
    vulkanResources::OwnedImage image_ {};
    VkSampler sampler_ = VK_NULL_HANDLE;
    vulkanResources::ImageState state_ {};
};

// The targets of the full-screen passes that follow the size of the scene.
// They are built and retired together with the swapchain's own.
struct VulkanPostTargets {
    static constexpr VkFormat ambientOcclusionFormat = VK_FORMAT_R8_UNORM;

    void create(
        VulkanMemoryAllocator& allocator,
        VkDevice device,
        VkExtent2D renderExtent,
        VkFormat sceneColorFormat);

    // How much of the ambient light reaches each half-resolution pixel.
    VulkanColorTarget ambientOcclusion;
    // The scattering and transmittance of one medium. The march that works
    // them out is expensive, so this is much smaller than the scene; the
    // composite that lays them over the scene runs at full size.
    VulkanColorTarget atmosphere;
    // The bright parts of the scene, blurred across, and then blurred down
    // as well. The tonemap adds the second to the scene.
    VulkanColorTarget bloomExtract;
    VulkanColorTarget bloom;
    // The air of the weather, as it is marched and then evened out, and at
    // the full size what flies through it. The particles are premultiplied
    // display color; see weather_compose.frag.glsl.
    VulkanColorTarget weatherAirMarch;
    VulkanColorTarget weatherAir;
    VulkanColorTarget weatherParticles;
};

// The part of the atmosphere target that a view of this size is marched in.
[[nodiscard]] VkExtent2D atmosphereIntegrationExtent(VkExtent2D viewExtent);

// The cloud light map holds, for places on height zero around the board, how
// much of the sky beyond the clouds the camera sees through each and how
// close a cloud stands to that line of sight (cloud_light_map.frag.glsl).
// Every lit scene shader and every step of the volumetric pass reads it
// through CloudLight.glsl, which fades it out before its border.
//
// Two channels are all it holds, and every device filters this format and
// renders to it. A texel is about an eighth of a tile on an ordinary board,
// which keeps a cloud's edge soft on the ground. The size does not follow
// the window: the map covers the board, not the screen.
inline constexpr VkFormat cloudLightMapFormat = VK_FORMAT_R8G8_UNORM;
inline constexpr VkExtent2D cloudLightMapExtent { 512, 512 };

} // namespace sokoban
