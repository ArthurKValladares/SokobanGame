#include "engine/render/VulkanWeatherResources.hpp"

#include "engine/render/VulkanDebugUtils.hpp"
#include "engine/render/VulkanMemoryAllocator.hpp"
#include "engine/render/VulkanShadowPass.hpp"
#include "engine/render/WeatherLook.hpp"

#include <cstring>
#include <utility>

namespace sokoban {

VulkanWeatherResources::~VulkanWeatherResources()
{
    destroy();
}

void VulkanWeatherResources::create(
    VulkanMemoryAllocator& allocator,
    VkDevice device,
    VkCommandPool commandPool,
    VkQueue graphicsQueue,
    VkFormat depthFormat)
{
    destroy();
    device_ = device;
    allocator_ = &allocator;
    try {
        createNoise(commandPool, graphicsQueue);
        groundDepth_ = vulkanResources::createImage(allocator, device_,
            vulkanResources::imageInfo2D(depthFormat, { groundMapSize, groundMapSize },
                VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT),
            VK_IMAGE_ASPECT_DEPTH_BIT, "Weather ground depth");
        groundMap_.create(allocator, device_, groundMapFormat,
            { groundMapSize, groundMapSize }, "Weather ground map");
    } catch (...) {
        destroy();
        throw;
    }
}

void VulkanWeatherResources::createNoise(VkCommandPool commandPool, VkQueue graphicsQueue)
{
    constexpr VkFormat format = VK_FORMAT_R8G8_UNORM;
    constexpr VkExtent3D extent { weatherNoiseSide, weatherNoiseSide, weatherNoiseSide };
    VkImageCreateInfo imageInfo = vulkanResources::imageInfo2D(format,
        { extent.width, extent.height }, VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);
    imageInfo.imageType = VK_IMAGE_TYPE_3D;
    imageInfo.extent = extent;
    allocator_->createDeviceImage(imageInfo, noise_.image, noise_.allocation, "Weather noise");
    vulkanDebug::setObjectName(device_, VK_OBJECT_TYPE_IMAGE, noise_.image, "Weather noise");
    const VkImageViewCreateInfo viewInfo {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = noise_.image,
        .viewType = VK_IMAGE_VIEW_TYPE_3D,
        .format = format,
        .subresourceRange = vulkanResources::subresourceRange(VK_IMAGE_ASPECT_COLOR_BIT),
    };
    vkCheck(vkCreateImageView(device_, &viewInfo, nullptr, &noise_.view),
        "vkCreateImageView weather noise failed");
    // It tiles, and so must its sampler.
    const VkSamplerCreateInfo samplerInfo {
        .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = VK_FILTER_LINEAR,
        .minFilter = VK_FILTER_LINEAR,
        .mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .addressModeV = VK_SAMPLER_ADDRESS_MODE_REPEAT,
        .addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT,
    };
    vkCheck(vkCreateSampler(device_, &samplerInfo, nullptr, &noiseSampler_),
        "vkCreateSampler weather noise failed");

    const std::vector<std::byte> texels = weatherNoise();
    const VkBufferCreateInfo bufferInfo {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = texels.size(),
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    VkBuffer staging = VK_NULL_HANDLE;
    VulkanAllocation allocation = nullptr;
    VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
    VkFence fence = VK_NULL_HANDLE;
    const auto release = [&] {
        vkDestroyFence(device_, fence, nullptr);
        if (commandBuffer) {
            vkFreeCommandBuffers(device_, commandPool, 1, &commandBuffer);
        }
        allocator_->destroyBuffer(staging, allocation);
    };
    try {
        void* mapped = nullptr;
        allocator_->createBuffer(bufferInfo, VulkanMemoryUsage::HostSequentialWrite,
            staging, allocation, &mapped, "Weather noise staging");
        std::memcpy(mapped, texels.data(), texels.size());
        commandBuffer = vulkanResources::beginOneShotCommands(
            device_, commandPool, "Weather noise upload");
        const auto range = vulkanResources::subresourceRange(VK_IMAGE_ASPECT_COLOR_BIT);
        vulkanResources::transitionImage(
            commandBuffer, noise_.image, range, {}, vulkanResources::transferWrite);
        const VkBufferImageCopy copy {
            .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 },
            .imageExtent = extent,
        };
        vkCmdCopyBufferToImage(commandBuffer, staging, noise_.image,
            VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
        vulkanResources::transitionImage(commandBuffer, noise_.image, range,
            vulkanResources::transferWrite, vulkanResources::shaderRead);
        fence = vulkanResources::submitOneShotCommands(
            device_, graphicsQueue, commandBuffer, "Weather noise upload");
        vkCheck(vkWaitForFences(device_, 1, &fence, VK_TRUE, UINT64_MAX),
            "vkWaitForFences weather noise upload failed");
    } catch (...) {
        release();
        throw;
    }
    release();
}

void VulkanWeatherResources::destroy()
{
    if (device_) {
        groundMap_.destroy();
        vulkanResources::destroyImage(*allocator_, device_, groundDepth_);
        vkDestroySampler(device_, noiseSampler_, nullptr);
        vulkanResources::destroyImage(*allocator_, device_, noise_);
    }
    noiseSampler_ = VK_NULL_HANDLE;
    groundDepthState_ = {};
    allocator_ = nullptr;
    device_ = VK_NULL_HANDLE;
}

void VulkanWeatherResources::beginGroundDepth(VkCommandBuffer commandBuffer, RenderStats& stats)
{
    vulkanResources::transitionImage(commandBuffer, groundDepth_.image, VK_IMAGE_ASPECT_DEPTH_BIT,
        std::exchange(groundDepthState_, vulkanResources::depthTest),
        vulkanResources::depthTest, stats);
    VulkanShadowPass::beginMap(commandBuffer, groundDepth_.view, groundMapSize, stats);
}

void VulkanWeatherResources::endGroundDepth(VkCommandBuffer commandBuffer, RenderStats& stats)
{
    vkCmdEndRendering(commandBuffer);
    vulkanResources::transitionImage(commandBuffer, groundDepth_.image, VK_IMAGE_ASPECT_DEPTH_BIT,
        std::exchange(groundDepthState_, vulkanResources::depthShaderRead),
        vulkanResources::depthShaderRead, stats);
}

} // namespace sokoban
