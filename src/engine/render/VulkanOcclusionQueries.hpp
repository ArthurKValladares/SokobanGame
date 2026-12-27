#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <optional>
#include <vector>

namespace sokoban {

// Queries that count the samples a draw covers. Each frame in flight has its
// own, handed out in order from the start of the frame. The GPU copies the
// results to where a shader of the same frame reads them: nothing here waits
// for them, or brings them back.
class VulkanOcclusionQueries {
public:
    static constexpr uint32_t queriesPerFrame = 2048;

    VulkanOcclusionQueries() = default;
    ~VulkanOcclusionQueries();
    VulkanOcclusionQueries(const VulkanOcclusionQueries&) = delete;
    VulkanOcclusionQueries& operator=(const VulkanOcclusionQueries&) = delete;

    void create(VkDevice device, uint32_t frameCount);
    void destroy() noexcept;

    // Outside a render pass, before the frame's first query.
    void beginFrame(VkCommandBuffer commandBuffer, uint32_t frameIndex);
    // The first of `count` consecutive queries, or nothing: on a device that
    // cannot count, and once the frame has none left.
    [[nodiscard]] std::optional<uint32_t> take(uint32_t frameIndex, uint32_t count);
    [[nodiscard]] VkQueryPool pool() const { return pool_; }

private:
    VkDevice device_ = VK_NULL_HANDLE;
    VkQueryPool pool_ = VK_NULL_HANDLE;
    std::vector<uint32_t> taken_;
};

} // namespace sokoban
