#pragma once

#include "engine/render/UploadRingAllocator.hpp"
#include "engine/render/VulkanMemoryAllocator.hpp"

#include <vulkan/vulkan.h>

#include <cstddef>
#include <optional>

namespace sokoban {

// A shared host-visible transfer source buffer mapped for its whole lifetime.
// Upload ranges remain reserved until their submission fence completes, so the
// CPU never overwrites data still consumed by the GPU.
class VulkanUploadRing {
public:
    using Reservation = UploadRingAllocator::Reservation;
    // One copy out of the ring, with what has to live until it is done.
    struct Upload {
        Reservation staging {};
        VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        bool submitted = false;
    };

    VulkanUploadRing() = default;
    ~VulkanUploadRing();

    VulkanUploadRing(const VulkanUploadRing&) = delete;
    VulkanUploadRing& operator=(const VulkanUploadRing&) = delete;

    void create(
        VulkanMemoryAllocator& memoryAllocator,
        VkDevice device,
        VkDeviceSize capacity = 64ULL * 1024ULL * 1024ULL);
    void destroy();

    [[nodiscard]] std::optional<Reservation> reserve(
        VkDeviceSize size,
        VkDeviceSize alignment);
    // Whether reserve() would succeed now. In-flight uploads hold their
    // ranges until their fences signal, so a false answer is temporary unless
    // the request is larger than the whole ring.
    [[nodiscard]] bool canReserve(
        VkDeviceSize size,
        VkDeviceSize alignment) const
    {
        return allocator_.canReserve(size, alignment);
    }
    void write(
        Reservation reservation,
        VkDeviceSize destinationOffset,
        const void* source,
        std::size_t size);
    void commit(Reservation reservation);
    void complete(Reservation reservation);
    void abandon(Reservation reservation);
    // Whether the GPU is done with a submitted upload.
    [[nodiscard]] bool finished(const Upload& upload) const;
    // Frees what an upload holds. It must be finished or never submitted.
    void release(Upload& upload, VkCommandPool commandPool);

    [[nodiscard]] VkBuffer buffer() const { return buffer_; }
    [[nodiscard]] VkDeviceSize capacity() const { return allocator_.capacity(); }
    [[nodiscard]] VkDeviceSize usedBytes() const { return allocator_.usedBytes(); }

private:
    VulkanMemoryAllocator* memoryAllocator_ = nullptr;
    VkDevice device_ = VK_NULL_HANDLE;
    VkBuffer buffer_ = VK_NULL_HANDLE;
    VulkanAllocation allocation_ = nullptr;
    std::byte* mapped_ = nullptr;
    UploadRingAllocator allocator_;
};

} // namespace sokoban
