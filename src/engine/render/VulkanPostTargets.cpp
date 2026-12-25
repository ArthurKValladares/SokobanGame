#include "engine/render/VulkanPostTargets.hpp"

#include "engine/render/BloomConfig.hpp"
#include "engine/render/LightingConfig.hpp"
#include "engine/render/SsaoMath.hpp"

#include <algorithm>
#include <utility>

namespace sokoban {
namespace {

// Rounded up, so that every full-resolution edge pixel has a texel.
[[nodiscard]] constexpr VkExtent2D dividedExtent(VkExtent2D extent, uint32_t divisor)
{
    return {
        .width = (extent.width + divisor - 1U) / divisor,
        .height = (extent.height + divisor - 1U) / divisor,
    };
}

} // namespace

VulkanColorTarget::~VulkanColorTarget()
{
    destroy();
}

VulkanColorTarget::VulkanColorTarget(VulkanColorTarget&& other) noexcept
{
    *this = std::move(other);
}

VulkanColorTarget& VulkanColorTarget::operator=(VulkanColorTarget&& other) noexcept
{
    if (this != &other) {
        destroy();
        device_ = std::exchange(other.device_, VK_NULL_HANDLE);
        allocator_ = std::exchange(other.allocator_, nullptr);
        extent_ = std::exchange(other.extent_, {});
        image_ = std::exchange(other.image_, {});
        sampler_ = std::exchange(other.sampler_, VK_NULL_HANDLE);
        state_ = std::exchange(other.state_, {});
    }
    return *this;
}

void VulkanColorTarget::create(
    VulkanMemoryAllocator& allocator,
    VkDevice device,
    VkFormat format,
    VkExtent2D extent,
    std::string_view name)
{
    destroy();
    device_ = device;
    allocator_ = &allocator;
    extent_ = extent;
    try {
        image_ = vulkanResources::createImage(
            allocator,
            device_,
            vulkanResources::imageInfo2D(format, extent,
                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT),
            VK_IMAGE_ASPECT_COLOR_BIT,
            name);
        sampler_ = vulkanResources::createClampedSampler(device_, VK_FILTER_LINEAR, name);
    } catch (...) {
        destroy();
        throw;
    }
}

void VulkanColorTarget::destroy()
{
    if (device_) {
        vulkanResources::destroyImage(*allocator_, device_, image_);
        vkDestroySampler(device_, sampler_, nullptr);
    }
    sampler_ = VK_NULL_HANDLE;
    state_ = {};
    extent_ = {};
    allocator_ = nullptr;
    device_ = VK_NULL_HANDLE;
}

void VulkanColorTarget::beginDrawing(VkCommandBuffer commandBuffer, RenderStats& stats)
{
    transition(commandBuffer, vulkanResources::colorBlend, stats);
}

void VulkanColorTarget::publish(VkCommandBuffer commandBuffer, RenderStats& stats)
{
    transition(commandBuffer, vulkanResources::shaderRead, stats);
}

void VulkanColorTarget::transition(
    VkCommandBuffer commandBuffer,
    vulkanResources::ImageState to,
    RenderStats& stats)
{
    vulkanResources::transitionImage(commandBuffer, image_.image,
        VK_IMAGE_ASPECT_COLOR_BIT, std::exchange(state_, to), to, stats);
}

void VulkanPostTargets::create(
    VulkanMemoryAllocator& allocator,
    VkDevice device,
    VkExtent2D renderExtent,
    VkFormat sceneColorFormat)
{
    const PixelExtent occlusion = ssaoBufferExtent({ renderExtent.width, renderExtent.height });
    ambientOcclusion.create(allocator, device, ambientOcclusionFormat,
        { occlusion.width, occlusion.height }, "Half-resolution SSAO buffer");
    atmosphere.create(allocator, device, sceneColorFormat,
        atmosphereIntegrationExtent(renderExtent), "Reduced-resolution atmosphere integration");
    const VkExtent2D blurred = dividedExtent(renderExtent, config::bloomResolutionDivisor);
    bloomExtract.create(allocator, device, sceneColorFormat, blurred,
        "Bloom extract and horizontal blur");
    bloom.create(allocator, device, sceneColorFormat, blurred, "Bloom vertical blur");
    // Half the size, and never much more than a thousand pixels across: the
    // air is soft, and each pixel of it is a march.
    constexpr uint32_t airWidth = 960;
    const VkExtent2D air = dividedExtent(
        renderExtent, std::max(2U, (renderExtent.width + airWidth - 1U) / airWidth));
    weatherAirMarch.create(allocator, device, sceneColorFormat, air, "Weather air march");
    weatherAir.create(allocator, device, sceneColorFormat, air, "Weather air");
    weatherParticles.create(allocator, device, sceneColorFormat, renderExtent, "Weather particles");
}

VkExtent2D atmosphereIntegrationExtent(VkExtent2D viewExtent)
{
    return dividedExtent(viewExtent, config::atmosphereResolutionDivisor);
}

} // namespace sokoban
