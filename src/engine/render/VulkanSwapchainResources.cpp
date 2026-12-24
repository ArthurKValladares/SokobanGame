#include "engine/render/VulkanSwapchainResources.hpp"

#include "engine/Log.hpp"
#include "engine/Lookup.hpp"
#include "engine/Stopwatch.hpp"
#include "engine/render/RenderResolution.hpp"
#include "engine/render/VulkanDebugUtils.hpp"
#include "engine/render/VulkanDeviceSelection.hpp"
#include "engine/render/VulkanResourceUtils.hpp"

#include <SDL3/SDL_video.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <utility>

namespace sokoban {

using vulkanResources::ImageState;
using vulkanResources::colorBlend;
using vulkanResources::colorWrite;
using vulkanResources::depthShaderRead;
using vulkanResources::depthTest;
using vulkanResources::imageBarrier;
using vulkanResources::shaderRead;
using vulkanResources::transferRead;
using vulkanResources::transferWrite;
using vulkanResources::transitionImage;

namespace {

constexpr auto colorAspect = VK_IMAGE_ASPECT_COLOR_BIT;
constexpr auto depthAspect = VK_IMAGE_ASPECT_DEPTH_BIT;
constexpr VkImageSubresourceRange colorRange = vulkanResources::subresourceRange(colorAspect);
constexpr VkImageSubresourceRange depthRange = vulkanResources::subresourceRange(depthAspect);

// A frame-start transition discards an image's contents, but it still has to
// wait for whatever the previous frame did with the image last. That frame is
// a different command buffer on the same queue, and nothing orders the two
// unless the barrier names the earlier accesses: an empty source scope lets
// the transition race the frame before it. Each scope below is the union of
// every way a frame uses that image, so the barrier stays correct whichever
// pass happened to touch it last.
constexpr ImageState previousSceneColorUse {
    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT |
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
        VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT,
    VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT |
        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT |
        VK_ACCESS_2_SHADER_SAMPLED_READ_BIT |
        VK_ACCESS_2_TRANSFER_READ_BIT,
    VK_IMAGE_LAYOUT_UNDEFINED,
};
constexpr ImageState previousMultisampleColorUse = vulkanResources::discarded(colorBlend);
constexpr ImageState previousDepthUse {
    VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
        VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT |
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
        VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT |
        VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
    VK_IMAGE_LAYOUT_UNDEFINED,
};
constexpr ImageState previousResolvedDepthUse {
    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT |
        VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT |
        VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
    VK_IMAGE_LAYOUT_UNDEFINED,
};

// The image scene depth is published from, while passes still render to it.
//
// With MSAA that is the resolve target, and a depth resolve is specified as a
// colour-attachment operation: it writes at COLOR_ATTACHMENT_OUTPUT with
// COLOR_ATTACHMENT_WRITE, never at the fragment-test stages. Naming the test
// stages here left every resolve unsynchronised with the barriers around it.
// Without MSAA the published image is the depth attachment itself.
[[nodiscard]] constexpr ImageState sceneDepthTargetState(bool resolved)
{
    return resolved
        ? ImageState {
              VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
              VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
              VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
          }
        : depthTest;
}

// The same image once shaders sample it. Without MSAA it also stays bound as
// the translucent pass's read-only depth attachment, so the depth test reads
// it as well and the scope has to admit that read.
[[nodiscard]] constexpr ImageState sceneDepthPublishedState(bool resolved)
{
    return resolved
        ? depthShaderRead
        : ImageState {
              VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
                  VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
                  VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
              VK_ACCESS_2_SHADER_SAMPLED_READ_BIT |
                  VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT,
              VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL,
          };
}

// The part of a copy or blit that says which layer of the image it means.
[[nodiscard]] constexpr VkImageSubresourceLayers onlyLayer(VkImageAspectFlags aspect)
{
    return { .aspectMask = aspect, .mipLevel = 0, .baseArrayLayer = 0, .layerCount = 1 };
}

// A copy between two images of one size, at the same place in both.
[[nodiscard]] constexpr VkImageCopy sameAreaCopy(VkImageAspectFlags aspect, VkRect2D area)
{
    const VkOffset3D offset { area.offset.x, area.offset.y, 0 };
    return {
        .srcSubresource = onlyLayer(aspect),
        .srcOffset = offset,
        .dstSubresource = onlyLayer(aspect),
        .dstOffset = offset,
        .extent = { area.extent.width, area.extent.height, 1 },
    };
}
} // namespace

VulkanSwapchainResources::~VulkanSwapchainResources()
{
    destroy();
}

void VulkanSwapchainResources::create(
    VkPhysicalDevice physicalDevice,
    VulkanMemoryAllocator& allocator,
    VkDevice device,
    VkSurfaceKHR surface,
    SDL_Window* window,
    QueueFamilies queueFamilies,
    VkSampleCountFlagBits sampleCount,
    int renderScalePercent,
    VkFormat depthFormat,
    PresentationPolicy presentationPolicy,
    VkSwapchainKHR oldSwapchain)
{
    destroy();
    physicalDevice_ = physicalDevice;
    device_ = device;
    allocator_ = &allocator;
    surface_ = surface;
    window_ = window;
    queueFamilies_ = queueFamilies;
    sampleCount_ = sampleCount;
    renderScalePercent_ = normalizedRenderScalePercent(renderScalePercent);
    depthFormat_ = depthFormat;
    presentationPolicy_ = presentationPolicy;

    try {
        const auto swapchainStarted = std::chrono::steady_clock::now();
        createSwapchain(oldSwapchain);
        const auto attachmentsStarted = std::chrono::steady_clock::now();
        createAttachments();
        const auto finished = std::chrono::steady_clock::now();
        if (!oldSwapchain) {
            log::info(log::Category::Rendering)
                << "Swapchain startup phases (us): create="
                << microsecondsBetween(swapchainStarted, attachmentsStarted)
                << " attachments="
                << microsecondsBetween(attachmentsStarted, finished);
        }
    } catch (...) {
        destroy();
        throw;
    }
}

void VulkanSwapchainResources::destroy()
{
    if (device_) {
        destroyAttachments();
        for (SwapchainImage& image : images_) {
            vkDestroyImageView(device_, image.view, nullptr);
        }
        vkDestroySwapchainKHR(device_, swapchain_, nullptr);
    }
    images_.clear();
    swapchain_ = VK_NULL_HANDLE;
    extent_ = {};
    renderExtent_ = {};
    presentMode_ = VK_PRESENT_MODE_FIFO_KHR;
    colorFormat_ = VK_FORMAT_UNDEFINED;
    sceneColorFormat_ = VK_FORMAT_UNDEFINED;
    depthFormat_ = VK_FORMAT_D32_SFLOAT;
    sampleCount_ = VK_SAMPLE_COUNT_1_BIT;
    renderScalePercent_ = 100;
    queueFamilies_ = {};
    window_ = nullptr;
    surface_ = VK_NULL_HANDLE;
    device_ = VK_NULL_HANDLE;
    allocator_ = nullptr;
    physicalDevice_ = VK_NULL_HANDLE;
}

bool VulkanSwapchainResources::canRecreate() const
{
    if (!window_ || !physicalDevice_ || !surface_) {
        return false;
    }
    int width = 0;
    int height = 0;
    SDL_GetWindowSizeInPixels(window_, &width, &height);
    if (width <= 0 || height <= 0) {
        return false;
    }

    VkSurfaceCapabilitiesKHR capabilities {};
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(
            physicalDevice_, surface_, &capabilities) != VK_SUCCESS) {
        return false;
    }
    return capabilities.currentExtent.width != 0 &&
        capabilities.currentExtent.height != 0;
}

VkResult VulkanSwapchainResources::acquire(VkSemaphore available, uint32_t& imageIndex) const
{
    return vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX, available, VK_NULL_HANDLE, &imageIndex);
}

VkResult VulkanSwapchainResources::present(
    VkQueue presentQueue,
    VkSemaphore finished,
    uint32_t imageIndex) const
{
    VkPresentInfoKHR presentInfo {
        .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
        .waitSemaphoreCount = 1,
        .pWaitSemaphores = &finished,
        .swapchainCount = 1,
        .pSwapchains = &swapchain_,
        .pImageIndices = &imageIndex,
    };
    return vkQueuePresentKHR(presentQueue, &presentInfo);
}

void VulkanSwapchainResources::beginFrame(VkCommandBuffer commandBuffer, RenderStats& stats)
{
    const auto begin = [&](VkImage target, VkImageAspectFlags aspect,
                           ImageState lastUse, ImageState use) {
        if (target) transitionImage(commandBuffer, target, aspect, lastUse, use, stats);
    };
    begin(resolvedColorImage_.image, colorAspect, previousSceneColorUse, colorWrite);
    begin(msaaColorImage_.image, colorAspect, previousMultisampleColorUse, colorWrite);
    begin(depthImage_.image, depthAspect, previousDepthUse, depthTest);
    begin(resolveDepthImage_.image, depthAspect, previousResolvedDepthUse,
        sceneDepthTargetState(true));
}

void VulkanSwapchainResources::endFrame(
    VkCommandBuffer commandBuffer,
    uint32_t imageIndex,
    RenderStats& stats) const
{
    // The destination names a stage, with no access, so the transition falls
    // inside what the render-finished semaphore signals for. With no stage at
    // all, nothing ties the present to this layout change.
    transitionImage(commandBuffer, image(imageIndex), colorAspect, colorWrite,
        { VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_NONE,
            VK_IMAGE_LAYOUT_PRESENT_SRC_KHR },
        stats);
}

void VulkanSwapchainResources::ensureSceneColorReadable(
    VkCommandBuffer commandBuffer,
    RenderStats& stats,
    bool preview)
{
    SampledImage& copy = sceneColorCopy(preview);
    if (copy.image.image && copy.state.layout == VK_IMAGE_LAYOUT_UNDEFINED) {
        transitionImage(commandBuffer, copy.image.image, colorAspect,
            std::exchange(copy.state, shaderRead), shaderRead, stats);
    }
}

void VulkanSwapchainResources::beginOutput(
    VkCommandBuffer commandBuffer,
    RenderStats& stats)
{
    const std::array barriers {
        // The scene target stops being written and starts being read. Nothing
        // draws into it again this frame; beginFrame discards it from UNDEFINED
        // next frame, so no transition back is needed here.
        imageBarrier(resolvedColorImage_.image, colorRange, colorWrite, shaderRead),
        // The pass overwrites every pixel, so the old contents are worth
        // nothing, but the read of them is not: it was the blit's in the
        // shipping path or ImGui's in the developer workspace, and this write
        // waits for whichever it was.
        imageBarrier(displayColor_.image.image, colorRange,
            std::exchange(displayColor_.state, colorWrite), colorWrite),
    };
    vulkanResources::transitionImages(commandBuffer, barriers);
    stats.imageBarriers += static_cast<uint32_t>(barriers.size());
}

void VulkanSwapchainResources::publishDisplayColor(
    VkCommandBuffer commandBuffer,
    RenderStats& stats)
{
    transitionImage(commandBuffer, displayColor_.image.image, colorAspect,
        std::exchange(displayColor_.state, shaderRead), shaderRead, stats);
}

void VulkanSwapchainResources::synchronizeAtmosphereComposite(
    VkCommandBuffer commandBuffer,
    bool multisampled,
    RenderStats& stats) const
{
    const std::array barriers {
        imageBarrier(resolvedColorImage_.image, colorRange, colorBlend, colorBlend),
        imageBarrier(msaaColorImage_.image, colorRange, colorBlend, colorBlend),
    };
    const uint32_t count = multisampled ? 2U : 1U;
    vulkanResources::transitionImages(commandBuffer, std::span(barriers).first(count));
    stats.imageBarriers += count;
}

void VulkanSwapchainResources::copyResolvedSceneColor(
    VkCommandBuffer commandBuffer,
    RenderStats& stats,
    std::optional<VkRect2D> region,
    bool preview)
{
    const VkRect2D area = region.value_or(VkRect2D { {}, renderExtent_ });
    if (area.offset.x < 0 || area.offset.y < 0 ||
        area.extent.width == 0 || area.extent.height == 0 ||
        static_cast<uint64_t>(area.offset.x) + area.extent.width > renderExtent_.width ||
        static_cast<uint64_t>(area.offset.y) + area.extent.height > renderExtent_.height) {
        throw std::out_of_range(
            "Resolved scene color copy region is outside the render target");
    }
    const VkImage source = resolvedColorImage_.image;
    SampledImage& copy = sceneColorCopy(preview);
    const VkImage destination = copy.image.image;
    const std::array toTransfer {
        imageBarrier(source, colorRange, colorWrite, transferRead),
        imageBarrier(destination, colorRange,
            std::exchange(copy.state, shaderRead), transferWrite),
    };
    vulkanResources::transitionImages(commandBuffer, toTransfer);
    const VkImageCopy copyRegion = sameAreaCopy(colorAspect, area);
    vkCmdCopyImage(commandBuffer, source, transferRead.layout,
        destination, transferWrite.layout, 1, &copyRegion);
    const std::array fromTransfer {
        imageBarrier(source, colorRange, transferRead, colorBlend),
        imageBarrier(destination, colorRange, transferWrite, shaderRead),
    };
    vulkanResources::transitionImages(commandBuffer, fromTransfer);
    stats.imageBarriers += static_cast<uint32_t>(toTransfer.size() + fromTransfer.size());
}

void VulkanSwapchainResources::prepareSwapchainForUi(
    VkCommandBuffer commandBuffer,
    uint32_t imageIndex,
    RenderStats& stats) const
{
    // The developer workspace owns the whole swapchain image. Discard its
    // previous presentation contents; ImGui will clear and redraw it below.
    //
    // The source stage is one the submit waits for the acquire semaphore on
    // (see submitAndPresent). That chains this transition to the acquire; an
    // empty source scope would let it run before the image is ours.
    transitionImage(commandBuffer, image(imageIndex), colorAspect,
        { VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_NONE,
            VK_IMAGE_LAYOUT_UNDEFINED },
        colorBlend, stats);
}

void VulkanSwapchainResources::publishSceneDepth(
    VkCommandBuffer commandBuffer,
    RenderStats& stats)
{
    const bool resolved = resolveDepthImage_.image != VK_NULL_HANDLE;
    transitionImage(commandBuffer, depthSourceImage(), depthAspect,
        sceneDepthTargetState(resolved), sceneDepthPublishedState(resolved), stats);
}

void VulkanSwapchainResources::prepareSceneDepthAttachment(
    VkCommandBuffer commandBuffer,
    RenderStats& stats)
{
    const bool resolved = resolveDepthImage_.image != VK_NULL_HANDLE;
    transitionImage(commandBuffer, depthSourceImage(), depthAspect,
        sceneDepthPublishedState(resolved), sceneDepthTargetState(resolved), stats);
}

VkImageView VulkanSwapchainResources::copyDepthForOutline(
    VkCommandBuffer commandBuffer, VkRect2D area, RenderStats& stats)
{
    if (!outlineDepthImage_.image) {
        outlineDepthImage_ = createTarget("Outline depth", depthFormat_, renderExtent_,
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
            sampleCount_);
    }

    // Keep the crystal masks out of the scene depth sampled by later effects.
    const ImageState sceneDepth = msaaEnabled() ? depthTest : sceneDepthPublishedState(false);
    const std::array beforeCopy {
        imageBarrier(depthImage_.image, depthRange, sceneDepth, transferRead),
        imageBarrier(outlineDepthImage_.image, depthRange,
            vulkanResources::discarded(depthTest), transferWrite),
    };
    vulkanResources::transitionImages(commandBuffer, beforeCopy);
    const VkImageCopy region = sameAreaCopy(depthAspect, area);
    vkCmdCopyImage(commandBuffer, depthImage_.image, transferRead.layout,
        outlineDepthImage_.image, transferWrite.layout, 1, &region);
    const std::array afterCopy {
        imageBarrier(depthImage_.image, depthRange, transferRead, sceneDepth),
        imageBarrier(outlineDepthImage_.image, depthRange, transferWrite, depthTest),
    };
    vulkanResources::transitionImages(commandBuffer, afterCopy);
    stats.imageBarriers += static_cast<uint32_t>(beforeCopy.size() + afterCopy.size());
    return outlineDepthImage_.view;
}

// Scales the tonemapped display image onto the swapchain. The source is the
// display image rather than the scene target: the scene target may hold
// values and a format the surface cannot present, and a blit would have no
// way to convert them.
void VulkanSwapchainResources::upscaleSceneToSwapchain(
    VkCommandBuffer commandBuffer,
    uint32_t imageIndex,
    RenderStats& stats,
    std::optional<VkRect2D> destination)
{
    const VkImage output = image(imageIndex);
    const std::array toTransfer {
        // Left in this state deliberately: captureRenderedFrame reads the
        // display image in this layout, and the next frame's tonemap waits on
        // this read.
        imageBarrier(displayColor_.image.image, colorRange,
            std::exchange(displayColor_.state, transferRead), transferRead),
        // Source stage as in prepareSwapchainForUi: one the submit waits for
        // the acquire semaphore on, so the transition follows the acquire.
        imageBarrier(output, colorRange,
            { VK_PIPELINE_STAGE_2_TRANSFER_BIT, VK_ACCESS_2_NONE,
                VK_IMAGE_LAYOUT_UNDEFINED },
            transferWrite),
    };
    vulkanResources::transitionImages(commandBuffer, toTransfer);
    stats.imageBarriers += static_cast<uint32_t>(toTransfer.size());

    const VkRect2D area = destination.value_or(VkRect2D { {}, extent_ });
    const bool drawScene = area.extent.width > 0 && area.extent.height > 0;
    if (destination) {
        constexpr VkClearColorValue backdrop { .float32 = { 0.012f, 0.015f, 0.019f, 1.0f } };
        vkCmdClearColorImage(commandBuffer, output, transferWrite.layout,
            &backdrop, 1, &colorRange);
        if (drawScene) {
            // The blit overwrites part of the clear in the same image layout.
            transitionImage(commandBuffer, output, colorAspect,
                transferWrite, transferWrite, stats);
        }
    }
    if (drawScene) {
        const VkImageBlit2 region {
            .sType = VK_STRUCTURE_TYPE_IMAGE_BLIT_2,
            .srcSubresource = onlyLayer(colorAspect),
            .srcOffsets = {
                VkOffset3D { 0, 0, 0 },
                VkOffset3D {
                    static_cast<int32_t>(displayExtent().width),
                    static_cast<int32_t>(displayExtent().height),
                    1,
                },
            },
            .dstSubresource = onlyLayer(colorAspect),
            .dstOffsets = {
                VkOffset3D { area.offset.x, area.offset.y, 0 },
                VkOffset3D {
                    area.offset.x + static_cast<int32_t>(area.extent.width),
                    area.offset.y + static_cast<int32_t>(area.extent.height),
                    1,
                },
            },
        };
        const VkBlitImageInfo2 blitInfo {
            .sType = VK_STRUCTURE_TYPE_BLIT_IMAGE_INFO_2,
            .srcImage = displayColor_.image.image,
            .srcImageLayout = transferRead.layout,
            .dstImage = output,
            .dstImageLayout = transferWrite.layout,
            .regionCount = 1,
            .pRegions = &region,
            .filter = VK_FILTER_LINEAR,
        };
        vkCmdBlitImage2(commandBuffer, &blitInfo);
    }
    transitionImage(commandBuffer, output, colorAspect, transferWrite, colorBlend, stats);
}

VkImage VulkanSwapchainResources::image(uint32_t index) const
{
    return images_.at(index).image;
}

VkImageView VulkanSwapchainResources::imageView(uint32_t index) const
{
    return images_.at(index).view;
}

VkImageView VulkanSwapchainResources::sampledDepthView() const
{
    return resolveDepthImage_.view ? resolveDepthImage_.view : depthImage_.view;
}

VkImage VulkanSwapchainResources::depthSourceImage() const
{
    return resolveDepthImage_.image ? resolveDepthImage_.image : depthImage_.image;
}

VkImageView VulkanSwapchainResources::renderColorView() const
{
    return msaaEnabled() ? msaaColorImage_.view : resolvedColorImage_.view;
}

VkImageView VulkanSwapchainResources::resolveColorView() const
{
    return msaaEnabled() ? resolvedColorImage_.view : VK_NULL_HANDLE;
}

void VulkanSwapchainResources::createSwapchain(
    VkSwapchainKHR oldSwapchain)
{
    VkSurfaceCapabilitiesKHR capabilities {};
    vkCheck(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physicalDevice_, surface_, &capabilities),
        "vkGetPhysicalDeviceSurfaceCapabilitiesKHR failed");

    const auto formats = vulkanList<VkSurfaceFormatKHR>(
        "vkGetPhysicalDeviceSurfaceFormatsKHR failed",
        [&](uint32_t* count, VkSurfaceFormatKHR* items) {
            return vkGetPhysicalDeviceSurfaceFormatsKHR(
                physicalDevice_, surface_, count, items);
        });
    const auto presentModes = vulkanList<VkPresentModeKHR>(
        "vkGetPhysicalDeviceSurfacePresentModesKHR failed",
        [&](uint32_t* count, VkPresentModeKHR* items) {
            return vkGetPhysicalDeviceSurfacePresentModesKHR(
                physicalDevice_, surface_, count, items);
        });

    const VkSurfaceFormatKHR surfaceFormat = chooseSurfaceFormat(formats);
    if ((capabilities.supportedUsageFlags & VK_IMAGE_USAGE_TRANSFER_DST_BIT) == 0) {
        throw std::runtime_error(
            "Swapchain images do not support transfer destination usage required for render scaling");
    }

    uint32_t imageCount = capabilities.minImageCount + 1;
    if (capabilities.maxImageCount > 0 && imageCount > capabilities.maxImageCount) {
        imageCount = capabilities.maxImageCount;
    }
    std::array familyIndices { queueFamilies_.graphics, queueFamilies_.present };
    const bool sharedQueues = queueFamilies_.graphics != queueFamilies_.present;
    extent_ = chooseExtent(capabilities);
    colorFormat_ = surfaceFormat.format;
    presentMode_ = choosePresentMode(presentModes);
    const VkSurfaceTransformFlagBitsKHR surfaceTransform =
        chooseSurfaceTransform(capabilities);
    const VkCompositeAlphaFlagBitsKHR compositeAlpha =
        chooseCompositeAlpha(capabilities);

    VkSwapchainCreateInfoKHR createInfo {
        .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
        .surface = surface_,
        .minImageCount = imageCount,
        .imageFormat = surfaceFormat.format,
        .imageColorSpace = surfaceFormat.colorSpace,
        .imageExtent = extent_,
        .imageArrayLayers = 1,
        .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
        .imageSharingMode = sharedQueues ? VK_SHARING_MODE_CONCURRENT : VK_SHARING_MODE_EXCLUSIVE,
        .queueFamilyIndexCount = sharedQueues ? static_cast<uint32_t>(familyIndices.size()) : 0U,
        .pQueueFamilyIndices = sharedQueues ? familyIndices.data() : nullptr,
        .preTransform = surfaceTransform,
        .compositeAlpha = compositeAlpha,
        .presentMode = presentMode_,
        .clipped = VK_TRUE,
        .oldSwapchain = oldSwapchain,
    };
    vkCheck(vkCreateSwapchainKHR(device_, &createInfo, nullptr, &swapchain_),
        "vkCreateSwapchainKHR failed");
    vulkanDebug::setObjectName(
        device_, VK_OBJECT_TYPE_SWAPCHAIN_KHR, swapchain_, "Main swapchain");

    const auto rawImages = vulkanList<VkImage>(
        "vkGetSwapchainImagesKHR failed",
        [&](uint32_t* count, VkImage* items) {
            return vkGetSwapchainImagesKHR(device_, swapchain_, count, items);
        });
    images_.resize(rawImages.size());
    for (std::size_t i = 0; i < rawImages.size(); ++i) {
        images_[i].image = rawImages[i];
        const std::string imageName = "Swapchain image " + std::to_string(i);
        vulkanDebug::setObjectName(
            device_, VK_OBJECT_TYPE_IMAGE, images_[i].image, imageName);
        images_[i].view = vulkanResources::createImageView(
            device_,
            rawImages[i],
            colorFormat_,
            VK_IMAGE_ASPECT_COLOR_BIT,
            imageName + " view");
    }
}

void VulkanSwapchainResources::createAttachments()
{
    const PixelExtent scaled = scaledRenderExtent(
        { extent_.width, extent_.height },
        renderScalePercent_);
    renderExtent_ = { scaled.width, scaled.height };
    // Decided once here, before anything that renders into the scene is
    // created, because every scene attachment and every pipeline that targets
    // one has to agree on it.
    sceneColorFormat_ = chooseSceneColorFormat();
    if (renderExtent_.width == 0 || renderExtent_.height == 0) {
        return;
    }

    // SAMPLED because the tonemap pass reads this image directly rather than
    // a copy of it. TRANSFER_SRC is for copyResolvedSceneColor, which feeds
    // the shaders that need a readable snapshot of the scene mid-pass.
    resolvedColorImage_ = createTarget("Resolved scene color", sceneColorFormat_, renderExtent_,
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
            VK_IMAGE_USAGE_SAMPLED_BIT);
    constexpr VkImageUsageFlags sampledDepth =
        VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    depthImage_ = createTarget("Scene depth", depthFormat_, renderExtent_,
        sampledDepth | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, sampleCount_);
    if (msaaEnabled()) {
        msaaColorImage_ = createTarget("MSAA scene color", sceneColorFormat_, renderExtent_,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, sampleCount_);
        resolveDepthImage_ = createTarget("Resolved scene depth", depthFormat_, renderExtent_,
            sampledDepth);
    }

    // Deliberately not color attachments. Scene pipelines statically reference
    // these sampled copies, so making one a render target would permit an
    // invalid attachment/read feedback path to return.
    constexpr VkImageUsageFlags sampledCopy =
        VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    sceneColorCopy_.image = createTarget(
        "Sampled scene color", sceneColorFormat_, renderExtent_, sampledCopy);
    previewSceneColorCopy_.image = createTarget(
        "Sampled preview scene color", sceneColorFormat_, renderExtent_, sampledCopy);
    sceneColorSampler_ = vulkanResources::createClampedSampler(
        device_, VK_FILTER_LINEAR, "Sampled scene color");

    // What the tonemap pass writes: the scene in the surface's format, at
    // least at native window resolution. The docked UI is composed here so
    // scene render scaling cannot lower its resolution. Full-window UI remains
    // a later swapchain overlay. Offline captures resample to scene
    // coordinates.
    displayColor_.image = createTarget("Display color", colorFormat_, displayExtent(),
        VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
            VK_IMAGE_USAGE_SAMPLED_BIT);
}

vulkanResources::OwnedImage VulkanSwapchainResources::createTarget(
    std::string_view name,
    VkFormat format,
    VkExtent2D extent,
    VkImageUsageFlags usage,
    VkSampleCountFlagBits samples) const
{
    const bool depth = (usage & VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT) != 0;
    return vulkanResources::createImage(*allocator_, device_,
        vulkanResources::imageInfo2D(format, extent, usage, samples),
        depth ? depthAspect : colorAspect, name);
}

// The scene target's format.
//
// Lighting has always been computed in linear space here and the sRGB
// attachment encoded it correctly on write, so gamma was never the problem.
// Range was: an 8-bit target has nothing above 1.0, so a bright surface
// clipped and the sun-intensity slider saturated instead of brightening.
// Half float is the smallest format with real headroom, and the tonemap pass
// is what brings it back down to something the surface can present.
//
// The fallback is not ceremony. Every feature asked for here is one this
// class then relies on - the scene blends into this image, the tonemap pass
// samples it, and copyResolvedSceneColor copies it - and a driver missing any
// of them would otherwise fail somewhere much further from the cause.
VkFormat VulkanSwapchainResources::chooseSceneColorFormat() const
{
    constexpr VkFormat preferred = VK_FORMAT_R16G16B16A16_SFLOAT;
    constexpr VkFormatFeatureFlags required =
        VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT |
        VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT |
        VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
        VK_FORMAT_FEATURE_TRANSFER_SRC_BIT |
        VK_FORMAT_FEATURE_TRANSFER_DST_BIT;

    VkFormatProperties properties {};
    vkGetPhysicalDeviceFormatProperties(
        physicalDevice_, preferred, &properties);
    if ((properties.optimalTilingFeatures & required) == required) {
        return preferred;
    }
    log::warning(log::Category::Rendering)
        << "R16G16B16A16_SFLOAT is not usable as a scene render target on "
           "this device; falling back to the surface format, which clips "
           "above 1.0";
    return colorFormat_;
}

void VulkanSwapchainResources::destroyAttachments()
{
    vkDestroySampler(device_, sceneColorSampler_, nullptr);
    sceneColorSampler_ = VK_NULL_HANDLE;
    for (SampledImage* sampled : { &displayColor_, &sceneColorCopy_, &previewSceneColorCopy_ }) {
        vulkanResources::destroyImage(*allocator_, device_, sampled->image);
        sampled->state = {};
    }
    for (vulkanResources::OwnedImage* target : { &resolveDepthImage_, &outlineDepthImage_,
             &depthImage_, &msaaColorImage_, &resolvedColorImage_ }) {
        vulkanResources::destroyImage(*allocator_, device_, *target);
    }
}

VkSurfaceFormatKHR VulkanSwapchainResources::chooseSurfaceFormat(
    const std::vector<VkSurfaceFormatKHR>& formats) const
{
    for (const VkSurfaceFormatKHR& format : formats) {
        if (format.format == VK_FORMAT_B8G8R8A8_SRGB &&
            format.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
            return format;
        }
    }
    return formats.front();
}

VkPresentModeKHR VulkanSwapchainResources::choosePresentMode(
    const std::vector<VkPresentModeKHR>& modes) const
{
    const auto has = [&modes](VkPresentModeKHR candidate) {
        return contains(modes, candidate);
    };
    switch (choosePresentationMode({
                .fifo = true,
                .mailbox = has(VK_PRESENT_MODE_MAILBOX_KHR),
                .immediate = has(VK_PRESENT_MODE_IMMEDIATE_KHR),
            }, presentationPolicy_)) {
    case PresentationMode::Mailbox:
        return VK_PRESENT_MODE_MAILBOX_KHR;
    case PresentationMode::Immediate:
        return VK_PRESENT_MODE_IMMEDIATE_KHR;
    case PresentationMode::Fifo:
        return VK_PRESENT_MODE_FIFO_KHR;
    }
    // Keeps compilers happy if PresentationMode grows before this mapping.
    return VK_PRESENT_MODE_FIFO_KHR;
}

VkExtent2D VulkanSwapchainResources::chooseExtent(
    const VkSurfaceCapabilitiesKHR& capabilities) const
{
    if (capabilities.currentExtent.width != std::numeric_limits<uint32_t>::max()) {
        return capabilities.currentExtent;
    }
    int width = 0;
    int height = 0;
    SDL_GetWindowSizeInPixels(window_, &width, &height);
    return {
        .width = std::clamp(
            static_cast<uint32_t>(std::max(width, 0)),
            capabilities.minImageExtent.width,
            capabilities.maxImageExtent.width),
        .height = std::clamp(
            static_cast<uint32_t>(std::max(height, 0)),
            capabilities.minImageExtent.height,
            capabilities.maxImageExtent.height),
    };
}

} // namespace sokoban
