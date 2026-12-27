#pragma once

#include <vulkan/vulkan.h>

#include <cstdint>
#include <span>
#include <string>
#include <string_view>

namespace sokoban {

// The release renderer requires Vulkan 1.3's dynamic-rendering and
// synchronization model, cube-map arrays for point shadows, and the dynamic
// states used by its ordinary draw paths. Wireframe and wide lines are
// developer conveniences: a release-capable device need not support either.
struct VulkanDeviceFeatureSupport {
    uint32_t apiVersion = 0;
    uint32_t maxPushConstantsSize = 0;
    uint32_t maxPerStageDescriptorSampledImages = 0;
    uint32_t maxDescriptorSetSampledImages = 0;
    uint32_t maxPerStageDescriptorSamplers = 0;
    uint32_t maxDescriptorSetSamplers = 0;
    bool dynamicRendering = false;
    bool synchronization2 = false;
    bool shaderDemoteToHelperInvocation = false;
    bool imageCubeArray = false;
    bool extendedDynamicState = false;
    bool runtimeDescriptorArray = false;
    bool descriptorBindingPartiallyBound = false;
    bool descriptorBindingVariableDescriptorCount = false;
    bool shaderSampledImageArrayNonUniformIndexing = false;
    bool fillModeNonSolid = false;
    bool wideLines = false;
    bool samplerAnisotropy = false;
    bool occlusionQueryPrecise = false;
};

enum class VulkanFeatureTierRejection : uint8_t {
    None,
    Vulkan13,
    PushConstantCapacity,
    PerStageSampledImageCapacity,
    DescriptorSetSampledImageCapacity,
    PerStageSamplerCapacity,
    DescriptorSetSamplerCapacity,
    DynamicRendering,
    Synchronization2,
    ShaderDemoteToHelperInvocation,
    ImageCubeArray,
    ExtendedDynamicState,
    RuntimeDescriptorArray,
    VariableDescriptorCount,
    SampledImageArrayNonUniformIndexing,
};

struct VulkanFeatureTier {
    bool releaseCompatible = false;
    bool wireframeSupported = false;
    bool wideLinesSupported = false;
    // Optional quality feature, like wireframe: a device without it renders
    // correctly, just with more blurring on obliquely viewed surfaces.
    bool anisotropicFilteringSupported = false;
    // Without it, a hidden piece shows its outline however little of it is
    // hidden.
    bool preciseOcclusionQueriesSupported = false;
    // The planned heap fills every allocated slot with a fallback descriptor,
    // so partially-bound access is useful capability information but is not a
    // release requirement and is not enabled by the current device chain.
    bool partiallyBoundDescriptorsSupported = false;
    VulkanFeatureTierRejection rejection = VulkanFeatureTierRejection::None;
};

struct VulkanTextureHeapCapacity {
    uint32_t required = 0;
    uint32_t editorReserve = 0;
    uint32_t importedReserve = 0;
    uint32_t available = 0;
    uint32_t capacity = 0;
    bool supported = false;
};

// Format support is deliberately represented independently of a live Vulkan
// device so the preference and fallback policy remains unit-testable. Scene
// depth is sampled by SSAO, water, and atmosphere after serving as the depth
// attachment, so both usages (and at least single-sample images) are required.
struct VulkanSceneDepthFormatCandidate {
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkFormatFeatureFlags optimalTilingFeatures = 0;
    VkSampleCountFlags sampleCounts = 0;
};

struct VulkanSceneDepthFormatSelection {
    VkFormat format = VK_FORMAT_UNDEFINED;
    VkSampleCountFlags sampleCounts = 0;

    [[nodiscard]] bool supported() const
    {
        return format != VK_FORMAT_UNDEFINED;
    }
};

[[nodiscard]] VulkanFeatureTier chooseVulkanFeatureTier(
    const VulkanDeviceFeatureSupport& support,
    uint32_t requiredPushConstantsSize,
    uint32_t requiredPerStageSampledImages,
    uint32_t requiredDescriptorSetSampledImages,
    uint32_t requiredPerStageSamplers,
    uint32_t requiredDescriptorSetSamplers);
[[nodiscard]] std::string_view vulkanFeatureTierRejectionMessage(
    VulkanFeatureTierRejection rejection);
[[nodiscard]] VulkanTextureHeapCapacity chooseVulkanTextureHeapCapacity(
    const VulkanDeviceFeatureSupport& support,
    uint32_t required,
    uint32_t editorReserve,
    uint32_t importedReserve,
    uint32_t configuredCeiling,
    uint32_t otherCombinedImageSamplers);
// The same decision for a heap whose size is already known: content needs
// its own descriptors and both reserves.
[[nodiscard]] VulkanTextureHeapCapacity admitVulkanTextureHeapRequirement(
    uint32_t available,
    uint32_t required,
    uint32_t editorReserve,
    uint32_t importedReserve);
// Whether judging a device needs the content's exact texture count. A heap
// as large as the configured ceiling is not bounded by the device at all:
// content the ceiling admits fits every such device and content it rejects
// fits none, so the count cannot change which of them is chosen. Selection
// can go ahead without it and admit the content once it is known.
[[nodiscard]] bool vulkanTextureHeapNeedsExactRequirement(
    const VulkanTextureHeapCapacity& capacity, uint32_t configuredCeiling);
[[nodiscard]] std::string vulkanTextureHeapCapacityFailureMessage(
    const VulkanTextureHeapCapacity& capacity);
[[nodiscard]] VulkanSceneDepthFormatSelection chooseVulkanSceneDepthFormat(
    std::span<const VulkanSceneDepthFormatCandidate> candidates,
    VkSampleCountFlags requiredSampleCounts = VK_SAMPLE_COUNT_1_BIT);
[[nodiscard]] const char* vulkanDepthFormatName(VkFormat format);
[[nodiscard]] uint32_t vulkanDepthFormatBits(VkFormat format);

// Scores devices only after the renderer has established that they support
// its required queues, extensions, surface formats, and Vulkan features.
[[nodiscard]] int vulkanDevicePreferenceScore(
    const VkPhysicalDeviceProperties& properties);
[[nodiscard]] const char* vulkanDeviceTypeName(VkPhysicalDeviceType type);

// Chooses values that are present in the surface capability masks for
// VkSwapchainCreateInfoKHR. Throws when the surface advertises no legal mode.
[[nodiscard]] VkSurfaceTransformFlagBitsKHR chooseSurfaceTransform(
    const VkSurfaceCapabilitiesKHR& capabilities);
[[nodiscard]] VkCompositeAlphaFlagBitsKHR chooseCompositeAlpha(
    const VkSurfaceCapabilitiesKHR& capabilities);

} // namespace sokoban
