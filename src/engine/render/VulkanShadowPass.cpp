#include "engine/render/VulkanShadowPass.hpp"

#include "engine/render/LightingConfig.hpp"
#include "engine/render/VulkanDebugUtils.hpp"
#include "engine/render/VulkanMemoryAllocator.hpp"

#include <stdexcept>
#include <utility>

namespace sokoban {
namespace {

constexpr VkImageUsageFlags shadowMapUsage =
    VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;

} // namespace

VulkanShadowPass::~VulkanShadowPass()
{
    destroy();
}

void VulkanShadowPass::create(
    VulkanMemoryAllocator& allocator,
    VkDevice device,
    VkFormat format)
{
    destroy();
    device_ = device;
    allocator_ = &allocator;
    format_ = format;

    try {
        image_ = vulkanResources::createImage(allocator, device_,
            vulkanResources::imageInfo2D(
                format_, { config::shadowMapSize, config::shadowMapSize }, shadowMapUsage),
            VK_IMAGE_ASPECT_DEPTH_BIT,
            "Directional shadow map");
        sampler_ = vulkanResources::createClampedSampler(
            device_, VK_FILTER_NEAREST, "Directional shadow map");
        createPointImage();
        pointSampler_ = vulkanResources::createClampedSampler(
            device_, VK_FILTER_NEAREST, "Point shadow map");
    } catch (...) {
        destroy();
        throw;
    }
}

// One image for the cubes of every light: read as an array of cubes, and
// drawn through a view of each face.
void VulkanShadowPass::createPointImage()
{
    VkImageCreateInfo imageInfo = vulkanResources::imageInfo2D(
        format_, { config::pointShadowMapSize, config::pointShadowMapSize }, shadowMapUsage);
    imageInfo.flags = VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    imageInfo.arrayLayers = pointLayerCount;
    allocator_->createDeviceImage(
        imageInfo,
        pointImage_.image,
        pointImage_.allocation,
        "Point shadow cube array");
    vulkanDebug::setObjectName(
        device_, VK_OBJECT_TYPE_IMAGE, pointImage_.image,
        "Point shadow cube array");

    VkImageViewCreateInfo viewInfo {
        .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
        .image = pointImage_.image,
        .viewType = VK_IMAGE_VIEW_TYPE_CUBE_ARRAY,
        .format = format_,
        .subresourceRange = {
            .aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT,
            .baseMipLevel = 0,
            .levelCount = 1,
            .baseArrayLayer = 0,
            .layerCount = pointLayerCount,
        },
    };
    vkCheck(vkCreateImageView(device_, &viewInfo, nullptr, &pointImage_.view),
        "vkCreateImageView point shadow cube array failed");
    vulkanDebug::setObjectName(
        device_, VK_OBJECT_TYPE_IMAGE_VIEW, pointImage_.view,
        "Point shadow cube array view");
    viewInfo.viewType = VK_IMAGE_VIEW_TYPE_2D;
    viewInfo.subresourceRange.layerCount = 1;
    for (uint32_t layer = 0; layer < pointLayerCount; ++layer) {
        viewInfo.subresourceRange.baseArrayLayer = layer;
        vkCheck(vkCreateImageView(device_, &viewInfo, nullptr, &pointLayerViews_[layer]),
            "vkCreateImageView point shadow face failed");
    }
}

void VulkanShadowPass::destroy()
{
    if (device_) {
        vkDestroySampler(device_, pointSampler_, nullptr);
        for (VkImageView& view : pointLayerViews_) {
            vkDestroyImageView(device_, std::exchange(view, VK_NULL_HANDLE), nullptr);
        }
        vulkanResources::destroyImage(*allocator_, device_, pointImage_);
        vkDestroySampler(device_, sampler_, nullptr);
        vulkanResources::destroyImage(*allocator_, device_, image_);
    }
    sampler_ = VK_NULL_HANDLE;
    pointSampler_ = VK_NULL_HANDLE;
    state_ = {};
    pointState_ = {};
    format_ = VK_FORMAT_UNDEFINED;
    device_ = VK_NULL_HANDLE;
    allocator_ = nullptr;
}

void VulkanShadowPass::begin(
    VkCommandBuffer commandBuffer,
    RenderStats& stats)
{
    vulkanResources::transitionImage(commandBuffer, image_.image, VK_IMAGE_ASPECT_DEPTH_BIT,
        std::exchange(state_, vulkanResources::depthTest), vulkanResources::depthTest, stats);
    beginMap(commandBuffer, image_.view, config::shadowMapSize, stats);
}

void VulkanShadowPass::end(VkCommandBuffer commandBuffer, RenderStats& stats)
{
    vkCmdEndRendering(commandBuffer);
    vulkanResources::transitionImage(commandBuffer, image_.image, VK_IMAGE_ASPECT_DEPTH_BIT,
        std::exchange(state_, vulkanResources::depthShaderRead),
        vulkanResources::depthShaderRead, stats);
}

void VulkanShadowPass::beginPointFace(
    VkCommandBuffer commandBuffer,
    uint32_t lightIndex,
    uint32_t cubeFace,
    RenderStats& stats)
{
    if (lightIndex >= RenderFrameData::pointLightCapacity || cubeFace >= 6) {
        throw std::out_of_range("There is no such point-shadow face");
    }
    // The first face of a frame takes the whole array back from the shaders.
    if (pointState_.layout != vulkanResources::depthTest.layout) {
        vulkanResources::transitionImage(commandBuffer, pointImage_.image,
            VK_IMAGE_ASPECT_DEPTH_BIT, std::exchange(pointState_, vulkanResources::depthTest),
            vulkanResources::depthTest, stats);
    }
    beginMap(commandBuffer, pointLayerViews_[lightIndex * 6 + cubeFace],
        config::pointShadowMapSize, stats);
}

void VulkanShadowPass::endPointFace(VkCommandBuffer commandBuffer) const
{
    vkCmdEndRendering(commandBuffer);
}

void VulkanShadowPass::finishPointShadows(
    VkCommandBuffer commandBuffer,
    RenderStats& stats)
{
    if (pointState_.layout != vulkanResources::depthShaderRead.layout) {
        vulkanResources::transitionImage(commandBuffer, pointImage_.image,
            VK_IMAGE_ASPECT_DEPTH_BIT,
            std::exchange(pointState_, vulkanResources::depthShaderRead),
            vulkanResources::depthShaderRead, stats);
    }
}

void VulkanShadowPass::beginMap(
    VkCommandBuffer commandBuffer,
    VkImageView view,
    uint32_t size,
    RenderStats& stats)
{
    const VkRenderingAttachmentInfo depthAttachment {
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = view,
        .imageLayout = VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
        .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = { .depthStencil = { .depth = 1.0f, .stencil = 0 } },
    };
    const VkRenderingInfo renderingInfo {
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = { .offset = {}, .extent = { size, size } },
        .layerCount = 1,
        .pDepthAttachment = &depthAttachment,
    };
    vkCmdBeginRendering(commandBuffer, &renderingInfo);
    ++stats.renderPasses;
}

} // namespace sokoban
