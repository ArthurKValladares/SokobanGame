#pragma once

#include "engine/Math.hpp"

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

struct VmaAllocation_T;

namespace sokoban {

class VulkanMemoryAllocator;
struct RenderStats;

[[nodiscard]] constexpr Vec2 toVec2(VkExtent2D extent)
{
    return { static_cast<float>(extent.width), static_cast<float>(extent.height) };
}

class VulkanError final : public std::runtime_error {
public:
    VulkanError(VkResult result, const std::string& message)
        : std::runtime_error(message)
        , result_(result)
    {
    }

    [[nodiscard]] VkResult result() const { return result_; }

private:
    VkResult result_ = VK_SUCCESS;
};

void vkCheck(VkResult result, const char* message);

// The same check, for a message assembled from a call name and a caller's
// label: "<call> <label> failed". Composing on the success path would cost an
// allocation per upload, so the string is only built when it throws.
void vkCheck(VkResult result, const char* call, std::string_view label);

// A list that Vulkan gives in two calls: its length, then its items.
// `read(count, items)` makes either call. The list can change between them,
// when a display is plugged in or another program installs a layer, and both
// calls can then answer VK_INCOMPLETE: the list is read again.
template <typename Item, typename Read>
[[nodiscard]] std::vector<Item> vulkanList(const char* failure, const Read& read)
{
    constexpr int attempts = 8;
    std::vector<Item> items;
    VkResult result = VK_INCOMPLETE;
    for (int i = 0; i < attempts && result == VK_INCOMPLETE; ++i) {
        uint32_t count = 0;
        result = read(&count, nullptr);
        items.resize(count);
        if (result == VK_SUCCESS && count != 0) {
            result = read(&count, items.data());
            items.resize(count);
        }
    }
    vkCheck(result, failure);
    return items;
}

namespace vulkanResources {

// ------------------------------------------------------- one-shot submits
//
// Six places record a single command buffer, submit it once and throw it
// away: geometry upload, texture upload, compressed texture upload, frame
// capture, tile thumbnails and UI image upload. They open and close it with
// the same twenty-odd lines, and every one of them already spelled its
// diagnostics "<vkFunction> <label> failed" - so `label` reproduces the
// existing text exactly rather than approximating it. Pass "geometry upload"
// and a failed allocation still says "vkAllocateCommandBuffers geometry
// upload failed".
//
// What the recorded command stream contains stays with the caller; only the
// prologue and the epilogue live here.

// Allocates a primary command buffer from `pool`, names it when `debugName`
// is given, and begins it with ONE_TIME_SUBMIT. Nothing is left allocated if
// either call fails - the caller cannot free a handle it was never given, so
// this frees it before rethrowing.
[[nodiscard]] VkCommandBuffer beginOneShotCommands(
    VkDevice device,
    VkCommandPool pool,
    std::string_view label,
    const char* debugName = nullptr);

// Ends `commandBuffer`, creates a fence, names it when `debugFenceName` is
// given, and submits against that fence. The fence is returned and belongs to
// the caller: wait on it here, or keep it and poll it later. As above,
// nothing survives a throw - a failed submit destroys the fence it just
// created rather than handing back a handle the caller never received.
[[nodiscard]] VkFence submitOneShotCommands(
    VkDevice device,
    VkQueue queue,
    VkCommandBuffer commandBuffer,
    std::string_view label,
    const char* debugFenceName = nullptr);

struct ImageState {
    VkPipelineStageFlags2 stageMask = VK_PIPELINE_STAGE_2_NONE;
    VkAccessFlags2 accessMask = VK_ACCESS_2_NONE;
    VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
};

// What an image is most often used for, in the form a barrier wants.
inline constexpr ImageState shaderRead {
    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
    VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
};
inline constexpr ImageState colorWrite {
    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
};
// Loading a color attachment, or blending into it, reads it as well.
inline constexpr ImageState colorBlend {
    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
    VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT |
        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
};
inline constexpr ImageState depthTest {
    VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
        VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
        VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
    VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
};
inline constexpr ImageState depthShaderRead {
    VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
    VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL,
};
inline constexpr ImageState transferRead {
    VK_PIPELINE_STAGE_2_TRANSFER_BIT,
    VK_ACCESS_2_TRANSFER_READ_BIT,
    VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
};
inline constexpr ImageState transferWrite {
    VK_PIPELINE_STAGE_2_TRANSFER_BIT,
    VK_ACCESS_2_TRANSFER_WRITE_BIT,
    VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
};

// The use an image was last put to, for a barrier that throws away what the
// image holds: it still has to wait for that use to end.
[[nodiscard]] constexpr ImageState discarded(ImageState lastUse)
{
    lastUse.layout = VK_IMAGE_LAYOUT_UNDEFINED;
    return lastUse;
}

[[nodiscard]] constexpr VkImageSubresourceRange subresourceRange(
    VkImageAspectFlags aspectMask)
{
    return {
        .aspectMask = aspectMask,
        .baseMipLevel = 0,
        .levelCount = 1,
        .baseArrayLayer = 0,
        .layerCount = 1,
    };
}

[[nodiscard]] VkImageMemoryBarrier2 imageBarrier(
    VkImage image,
    VkImageSubresourceRange range,
    ImageState from,
    ImageState to);
void transitionImages(
    VkCommandBuffer commandBuffer,
    std::span<const VkImageMemoryBarrier2> barriers,
    VkDependencyFlags dependencyFlags = 0);
void transitionImage(
    VkCommandBuffer commandBuffer,
    VkImage image,
    VkImageSubresourceRange range,
    ImageState from,
    ImageState to,
    VkDependencyFlags dependencyFlags = 0);

// Every level and layer of one image, as part of recording a frame: the
// barrier is counted in the frame's statistics.
void transitionImage(
    VkCommandBuffer commandBuffer,
    VkImage image,
    VkImageAspectFlags aspectMask,
    ImageState from,
    ImageState to,
    RenderStats& stats,
    VkDependencyFlags dependencyFlags = 0);

// A plain two-dimensional image: one level, one layer, and device-local
// contents that nobody has written yet.
[[nodiscard]] constexpr VkImageCreateInfo imageInfo2D(
    VkFormat format,
    VkExtent2D extent,
    VkImageUsageFlags usage,
    VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT)
{
    return {
        .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
        .imageType = VK_IMAGE_TYPE_2D,
        .format = format,
        .extent = { .width = extent.width, .height = extent.height, .depth = 1 },
        .mipLevels = 1,
        .arrayLayers = 1,
        .samples = samples,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
        .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED,
    };
}

struct OwnedImage {
    VkImage image = VK_NULL_HANDLE;
    ::VmaAllocation_T* allocation = nullptr;
    VkImageView view = VK_NULL_HANDLE;
};
[[nodiscard]] VkImageView createImageView(
    VkDevice device,
    VkImage image,
    VkFormat format,
    VkImageAspectFlags aspectMask,
    std::string_view debugName = {});
[[nodiscard]] OwnedImage createImage(
    VulkanMemoryAllocator& allocator,
    VkDevice device,
    const VkImageCreateInfo& imageInfo,
    VkImageAspectFlags aspectMask,
    std::string_view debugName = {});
void destroyImage(
    VulkanMemoryAllocator& allocator,
    VkDevice device,
    OwnedImage& image);

// A sampler for an image of one level that is read where it lies: it never
// wraps round to the far edge. `name` is the image's.
[[nodiscard]] VkSampler createClampedSampler(
    VkDevice device,
    VkFilter filter,
    std::string_view name);

} // namespace vulkanResources
} // namespace sokoban
