#pragma once

#include "engine/render/VulkanDeviceSelection.hpp"
#include "engine/render/VulkanMemoryAllocator.hpp"

#include <SDL3/SDL_video.h>
#include <vulkan/vulkan.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <future>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace sokoban {

struct VulkanQueueFamilyIndices {
    uint32_t graphics = UINT32_MAX;
    uint32_t present = UINT32_MAX;

    [[nodiscard]] bool complete() const
    {
        return graphics != UINT32_MAX && present != UINT32_MAX;
    }
};

// Owns the Vulkan instance and its validation messenger.
//
// An instance needs no window and nothing of SDL, and bringing one up is
// among the slower pieces of a launch: the loader's first call reads every
// driver and layer manifest and loads the drivers, and creation then loads
// the validation layer of a validating build. startVulkanInstance does all
// of it on another thread, so a launch can begin it as soon as SDL's video
// subsystem is up and have it overlap gamepad start-up and the window.
class VulkanInstance {
public:
    // Enables `surfaceExtensions`, and debug utilities when validating.
    explicit VulkanInstance(std::span<const char* const> surfaceExtensions);
    ~VulkanInstance();

    VulkanInstance(const VulkanInstance&) = delete;
    VulkanInstance& operator=(const VulkanInstance&) = delete;

    [[nodiscard]] VkInstance handle() const { return instance_; }
    // Whether every one of `extensions` was enabled at creation.
    [[nodiscard]] bool enables(std::span<const char* const> extensions) const;

private:
    void destroy() noexcept;

    VkInstance instance_ = VK_NULL_HANDLE;
    VkDebugUtilsMessengerEXT validationMessenger_ = VK_NULL_HANDLE;
    std::vector<std::string> enabledExtensions_;
};

// The instance extensions SDL's surfaces need. Main thread only, and only
// once SDL has loaded the Vulkan loader, which SDL_Vulkan_LoadLibrary or a
// Vulkan window does: X11 settles its surface type at that point, and names
// a different extension before it.
[[nodiscard]] std::vector<const char*> vulkanSurfaceInstanceExtensions();
// VK_KHR_surface and every window-system surface extension the loader
// offers. SDL will ask for one of them, but only says which once it has a
// video driver; an instance created with all of them does not have to wait
// for that. Makes no SDL call. Any thread.
[[nodiscard]] std::vector<const char*> availableVulkanSurfaceInstanceExtensions();
// Begins creating an instance with those extensions on another thread.
// Needs nothing of SDL, so it does not have to wait for a window.
[[nodiscard]] std::future<std::unique_ptr<VulkanInstance>> startVulkanInstance();

// Owns the Vulkan objects whose lifetime defines a logical device context.
// Resources created from these handles must be destroyed before this object.
class VulkanDeviceContext {
public:
    VulkanDeviceContext(
        SDL_Window* window,
        std::size_t requiredTextureDescriptors = 1);
    // For content whose texture count is still being worked out on another
    // thread. `resolveTextureDescriptorRequirement` blocks until it is
    // known, and is called only if a candidate device's own limits could
    // reject the content. A device whose texture heap is as large as the
    // configured ceiling holds whatever the ceiling admits, so the count
    // cannot change which device is chosen: selection does not wait for it,
    // and the owner must call admitTextureDescriptorRequirement once it has
    // the count. Every Vulkan and SDL operation here still runs on the
    // calling thread. `instanceStartup`, when valid, is an instance already
    // being created by startVulkanInstance; one that turns out to lack an
    // extension SDL's surface needs is replaced.
    VulkanDeviceContext(
        SDL_Window* window,
        const std::function<std::size_t()>& resolveTextureDescriptorRequirement,
        std::future<std::unique_ptr<VulkanInstance>> instanceStartup = {});
    ~VulkanDeviceContext();

    VulkanDeviceContext(const VulkanDeviceContext&) = delete;
    VulkanDeviceContext& operator=(const VulkanDeviceContext&) = delete;

    [[nodiscard]] VkInstance instance() const;
    [[nodiscard]] VkSurfaceKHR surface() const;
    [[nodiscard]] VkPhysicalDevice physicalDevice() const;
    [[nodiscard]] const VkPhysicalDeviceProperties& physicalDeviceProperties() const;
    [[nodiscard]] VkDevice device() const;
    [[nodiscard]] const VulkanQueueFamilyIndices& queueFamilies() const;
    [[nodiscard]] VkQueue graphicsQueue() const;
    [[nodiscard]] VkQueue presentQueue() const;
    [[nodiscard]] VkCommandPool commandPool() const;
    [[nodiscard]] VulkanMemoryAllocator& memoryAllocator();
    [[nodiscard]] const VulkanMemoryAllocator& memoryAllocator() const;

    [[nodiscard]] bool wireframeSupported() const;
    [[nodiscard]] bool wideLinesSupported() const;
    [[nodiscard]] bool preciseOcclusionQueriesSupported() const;
    // Highest anisotropy the device allows, or 1.0 when unsupported - which is
    // the value a sampler uses to mean "off", so callers need no branch.
    [[nodiscard]] float maxSamplerAnisotropy() const;
    [[nodiscard]] uint32_t textureDescriptorCapacity() const;
    // Throws unless the chosen device's texture heap holds `required` content
    // textures and the reserves. Reads only what construction fixed, so the
    // thread that learns the count may call it.
    void admitTextureDescriptorRequirement(std::size_t required) const;
    [[nodiscard]] bool graphicsTimestampsSupported() const;
    [[nodiscard]] float timestampPeriodNanoseconds() const;
    [[nodiscard]] uint32_t graphicsTimestampValidBits() const;
    [[nodiscard]] bool graphicsQueueComputes() const { return graphicsQueueComputes_; }
    [[nodiscard]] std::array<float, 2> wireframeLineWidthRange() const;
    [[nodiscard]] VkFormat sceneDepthFormat() const;
    [[nodiscard]] VkSampleCountFlagBits supportedSampleCount(
        VkSampleCountFlagBits requested) const;
    void waitIdle() const;

private:
    void initialize(
        const std::function<std::size_t()>* resolveTextureDescriptorRequirement,
        std::future<std::unique_ptr<VulkanInstance>> instanceStartup);
    void createSurface();
    void pickPhysicalDevice();
    void createDevice();
    void createCommandPool();
    void destroy() noexcept;

    [[nodiscard]] VulkanQueueFamilyIndices findQueueFamilies(
        VkPhysicalDevice device) const;
    [[nodiscard]] bool isDeviceSuitable(VkPhysicalDevice device);
    // The content requirement to judge a device with these limits by: the
    // exact one where it is known or the limits make it matter, and
    // otherwise the smallest valid one.
    [[nodiscard]] uint32_t textureDescriptorRequirementFor(
        const VulkanDeviceFeatureSupport& support);
    [[nodiscard]] VulkanDeviceFeatureSupport queryFeatureSupport(
        VkPhysicalDevice device) const;
    [[nodiscard]] VulkanSceneDepthFormatSelection querySceneDepthFormat(
        VkPhysicalDevice device) const;

    SDL_Window* window_ = nullptr;
    std::unique_ptr<VulkanInstance> instance_;
    VkSurfaceKHR surface_ = VK_NULL_HANDLE;
    VkPhysicalDevice physicalDevice_ = VK_NULL_HANDLE;
    VkPhysicalDeviceProperties physicalDeviceProperties_ {};
    VkDevice device_ = VK_NULL_HANDLE;
    VulkanMemoryAllocator memoryAllocator_;
    VulkanQueueFamilyIndices queueFamilies_ {};
    VkQueue graphicsQueue_ = VK_NULL_HANDLE;
    VkQueue presentQueue_ = VK_NULL_HANDLE;
    VkCommandPool commandPool_ = VK_NULL_HANDLE;
    VulkanFeatureTier featureTier_ {};
    // Unset while device selection has not needed the exact count.
    std::optional<uint32_t> requiredTextureDescriptors_;
    // Valid during construction only.
    const std::function<std::size_t()>* resolveTextureDescriptorRequirement_ =
        nullptr;
    std::int64_t textureRequirementWaitMicroseconds_ = 0;
    uint32_t textureDescriptorCapacity_ = 0;
    bool wideLinesSupported_ = false;
    uint32_t graphicsTimestampValidBits_ = 0;
    bool graphicsQueueComputes_ = false;
    VkFormat sceneDepthFormat_ = VK_FORMAT_D32_SFLOAT;
    VkSampleCountFlags sceneDepthSampleCounts_ = VK_SAMPLE_COUNT_1_BIT;
    std::array<float, 2> wireframeLineWidthRange_ { 1.0f, 1.0f };
};

} // namespace sokoban
