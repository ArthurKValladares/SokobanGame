#include "engine/render/VulkanOcclusionQueries.hpp"

#include "engine/render/VulkanDebugUtils.hpp"
#include "engine/render/VulkanResourceUtils.hpp"

namespace sokoban {

VulkanOcclusionQueries::~VulkanOcclusionQueries()
{
    destroy();
}

void VulkanOcclusionQueries::create(VkDevice device, uint32_t frameCount)
{
    destroy();
    const VkQueryPoolCreateInfo createInfo {
        .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
        .queryType = VK_QUERY_TYPE_OCCLUSION,
        .queryCount = frameCount * queriesPerFrame,
    };
    vkCheck(vkCreateQueryPool(device, &createInfo, nullptr, &pool_),
        "vkCreateQueryPool occlusion queries failed");
    device_ = device;
    taken_.assign(frameCount, 0);
    vulkanDebug::setObjectName(
        device_, VK_OBJECT_TYPE_QUERY_POOL, pool_, "Occlusion queries");
}

void VulkanOcclusionQueries::destroy() noexcept
{
    if (pool_) {
        vkDestroyQueryPool(device_, pool_, nullptr);
    }
    device_ = VK_NULL_HANDLE;
    pool_ = VK_NULL_HANDLE;
    taken_.clear();
}

void VulkanOcclusionQueries::beginFrame(VkCommandBuffer commandBuffer, uint32_t frameIndex)
{
    if (pool_) {
        vkCmdResetQueryPool(
            commandBuffer, pool_, frameIndex * queriesPerFrame, queriesPerFrame);
        taken_[frameIndex] = 0;
    }
}

std::optional<uint32_t> VulkanOcclusionQueries::take(uint32_t frameIndex, uint32_t count)
{
    if (!pool_ || count > queriesPerFrame - taken_[frameIndex]) {
        return std::nullopt;
    }
    const uint32_t first = frameIndex * queriesPerFrame + taken_[frameIndex];
    taken_[frameIndex] += count;
    return first;
}

} // namespace sokoban
