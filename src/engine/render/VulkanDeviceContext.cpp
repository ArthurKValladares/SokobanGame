#include "engine/render/VulkanDeviceContext.hpp"

#include "engine/render/RendererConfig.hpp"
#include "engine/Log.hpp"
#include "engine/render/VulkanDebugUtils.hpp"
#include "engine/render/VulkanDiagnostics.hpp"
#include "engine/render/VulkanDeviceSelection.hpp"
#include "engine/render/VulkanRenderConstants.hpp"
#include "engine/render/VulkanResourceUtils.hpp"

#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <future>
#include <limits>
#include <memory>
#include <ranges>
#include <set>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#ifndef SOKOBAN_ENABLE_DEBUG_UI
// Deliberately fatal rather than defaulting to 0. This flag decides whether
// Application and DebugUi declare some of their members, so a translation unit
// that quietly assumed a value would disagree with the rest of the program
// about those class layouts - and link anyway. CMake defines it PUBLIC on
// sokoban_core, so anything linking a Sokoban library already has it.
#error "SOKOBAN_ENABLE_DEBUG_UI must be defined by the build (see CMakeLists.txt)"
#endif

namespace sokoban {
namespace {

constexpr std::array<const char*, 1> requiredDeviceExtensions {
    VK_KHR_SWAPCHAIN_EXTENSION_NAME,
};

std::vector<const char*> validationLayers()
{
#if SOKOBAN_ENABLE_VALIDATION
    return { "VK_LAYER_KHRONOS_validation" };
#else
    return {};
#endif
}

bool supportsValidationLayer()
{
    uint32_t layerCount = 0;
    vkCheck(
        vkEnumerateInstanceLayerProperties(&layerCount, nullptr),
        "vkEnumerateInstanceLayerProperties failed");

    std::vector<VkLayerProperties> layers(layerCount);
    vkCheck(
        vkEnumerateInstanceLayerProperties(&layerCount, layers.data()),
        "vkEnumerateInstanceLayerProperties failed");

    return std::ranges::any_of(
        layers,
        [](const VkLayerProperties& layer) {
            return std::string_view(layer.layerName) ==
                "VK_LAYER_KHRONOS_validation";
        });
}

[[nodiscard]] uint32_t checkedTextureDescriptorRequirement(std::size_t required)
{
    if (required > std::numeric_limits<uint32_t>::max()) {
        throw std::runtime_error(
            "Texture descriptor requirement is outside the supported range");
    }
    // Content with no textures still needs a heap to bind.
    return std::max(static_cast<uint32_t>(required), 1U);
}

} // namespace

VulkanInstance::VulkanInstance(std::span<const char* const> surfaceExtensions)
{
    auto phaseStarted = std::chrono::steady_clock::now();
    const auto finishPhase = [&phaseStarted]() {
        const auto now = std::chrono::steady_clock::now();
        const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
            now - phaseStarted).count();
        phaseStarted = now;
        return elapsed;
    };
    const VkApplicationInfo appInfo {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = "Sokoban 3D",
        .applicationVersion = VK_MAKE_API_VERSION(0, 0, 1, 0),
        .pEngineName = "Sokoban Engine",
        .engineVersion = VK_MAKE_API_VERSION(0, 0, 1, 0),
        .apiVersion = VK_API_VERSION_1_3,
    };

    std::vector<const char*> extensions(
        surfaceExtensions.begin(), surfaceExtensions.end());
    enabledExtensions_.assign(
        surfaceExtensions.begin(), surfaceExtensions.end());
    std::vector<const char*> layers = validationLayers();
    if (!layers.empty() && !supportsValidationLayer()) {
        log::warning(log::Category::Rendering)
            << "VK_LAYER_KHRONOS_validation is unavailable; Vulkan validation is disabled";
        layers.clear();
    }
    const bool enableDebugUtils =
        !layers.empty() && vulkanDebug::debugUtilsExtensionAvailable();
    if (!layers.empty() && !enableDebugUtils) {
        log::warning(log::Category::Rendering)
            << "VK_EXT_debug_utils is unavailable; Vulkan validation messages will not be captured";
    }
    if (enableDebugUtils) {
        extensions.push_back(VK_EXT_DEBUG_UTILS_EXTENSION_NAME);
    }
    const VkDebugUtilsMessengerCreateInfoEXT debugCreateInfo =
        vulkanDebug::validationMessengerCreateInfo();
    const auto validationProbesMicroseconds = finishPhase();

    const VkInstanceCreateInfo createInfo {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pNext = enableDebugUtils ? &debugCreateInfo : nullptr,
        .pApplicationInfo = &appInfo,
        .enabledLayerCount = static_cast<uint32_t>(layers.size()),
        .ppEnabledLayerNames = layers.data(),
        .enabledExtensionCount = static_cast<uint32_t>(extensions.size()),
        .ppEnabledExtensionNames = extensions.data(),
    };
    vkCheck(
        vkCreateInstance(&createInfo, nullptr, &instance_),
        "vkCreateInstance failed");
    const auto instanceMicroseconds = finishPhase();
    if (enableDebugUtils) {
        const VkResult messengerResult = vulkanDebug::createValidationMessenger(
            instance_, debugCreateInfo, validationMessenger_);
        if (messengerResult != VK_SUCCESS) {
            destroy();
            vkCheck(messengerResult, "vkCreateDebugUtilsMessengerEXT failed");
        }
        vulkanDebug::initializeObjectNaming(instance_);
    }
    const auto validationMessengerMicroseconds = finishPhase();
    log::info(log::Category::Rendering)
        << "Vulkan instance startup phases (us): validation-probes="
        << validationProbesMicroseconds
        << " vk-create-instance=" << instanceMicroseconds
        << " validation-messenger=" << validationMessengerMicroseconds;
}

VulkanInstance::~VulkanInstance()
{
    destroy();
}

void VulkanInstance::destroy() noexcept
{
    if (!instance_) {
        return;
    }
    vulkanDebug::shutdownObjectNaming();
#ifdef SOKOBAN_ENABLE_TEST_HOOKS
    // Keep the hook at the end of device teardown, before an enabled
    // validation messenger is destroyed. The application integration test
    // uses it to prove that main observes errors emitted during destruction.
    vulkanDebug::injectTeardownValidationErrorIfRequestedForTesting();
#endif
    vulkanDebug::destroyValidationMessenger(instance_, validationMessenger_);
    validationMessenger_ = VK_NULL_HANDLE;
    vkDestroyInstance(instance_, nullptr);
    instance_ = VK_NULL_HANDLE;
}

bool VulkanInstance::enables(std::span<const char* const> extensions) const
{
    return std::ranges::all_of(extensions, [this](const char* extension) {
        return std::ranges::any_of(enabledExtensions_,
            [extension](const std::string& enabled) {
                return enabled == extension;
            });
    });
}

std::vector<const char*> availableVulkanSurfaceInstanceExtensions()
{
    // Every surface extension SDL's video drivers ask for. Naming one the
    // loader does not offer costs nothing; missing one that SDL goes on to
    // ask for only means the device context creates the instance again.
    static constexpr std::array<const char*, 8> surfaceExtensions {
        VK_KHR_SURFACE_EXTENSION_NAME,
        "VK_KHR_win32_surface",
        "VK_KHR_xlib_surface",
        "VK_KHR_xcb_surface",
        "VK_KHR_wayland_surface",
        "VK_EXT_metal_surface",
        "VK_MVK_macos_surface",
        "VK_KHR_android_surface",
    };
    // The loader's first call of a process. It reads the driver and layer
    // manifests and loads the drivers, which is most of what makes a first
    // instance slow, so it belongs on the thread creating the instance.
    uint32_t count = 0;
    vkCheck(
        vkEnumerateInstanceExtensionProperties(nullptr, &count, nullptr),
        "vkEnumerateInstanceExtensionProperties failed");
    std::vector<VkExtensionProperties> offered(count);
    // The set can change between the two calls; a short read is still valid.
    const VkResult listed = vkEnumerateInstanceExtensionProperties(
        nullptr, &count, offered.data());
    if (listed != VK_INCOMPLETE) {
        vkCheck(listed, "vkEnumerateInstanceExtensionProperties failed");
    }
    offered.resize(count);

    std::vector<const char*> available;
    for (const char* extension : surfaceExtensions) {
        if (std::ranges::any_of(offered,
                [extension](const VkExtensionProperties& properties) {
                    return std::string_view(properties.extensionName) ==
                        extension;
                })) {
            available.push_back(extension);
        }
    }
    return available;
}

std::vector<const char*> vulkanSurfaceInstanceExtensions()
{
    uint32_t count = 0;
    const char* const* extensions = SDL_Vulkan_GetInstanceExtensions(&count);
    if (!extensions) {
        throw std::runtime_error(
            std::string("SDL_Vulkan_GetInstanceExtensions failed: ") +
            SDL_GetError());
    }
    return { extensions, extensions + count };
}

std::future<std::unique_ptr<VulkanInstance>> startVulkanInstance()
{
    return std::async(std::launch::async, [] {
        return std::make_unique<VulkanInstance>(
            availableVulkanSurfaceInstanceExtensions());
    });
}

VulkanDeviceContext::VulkanDeviceContext(
    SDL_Window* window,
    std::size_t requiredTextureDescriptors)
    : window_(window)
    , requiredTextureDescriptors_(
          checkedTextureDescriptorRequirement(requiredTextureDescriptors))
{
    initialize(nullptr, {});
}

VulkanDeviceContext::VulkanDeviceContext(
    SDL_Window* window,
    const std::function<std::size_t()>& resolveTextureDescriptorRequirement,
    std::future<std::unique_ptr<VulkanInstance>> instanceStartup)
    : window_(window)
{
    initialize(
        &resolveTextureDescriptorRequirement, std::move(instanceStartup));
}

void VulkanDeviceContext::initialize(
    const std::function<std::size_t()>* resolveTextureDescriptorRequirement,
    std::future<std::unique_ptr<VulkanInstance>> instanceStartup)
{
    resolveTextureDescriptorRequirement_ = resolveTextureDescriptorRequirement;
    try {
        using StartupClock = std::chrono::steady_clock;
        const StartupClock::time_point started = StartupClock::now();
        auto phaseStarted = started;
        const auto finishPhase = [&phaseStarted]() {
            const auto now = StartupClock::now();
            const auto elapsed =
                std::chrono::duration_cast<std::chrono::microseconds>(
                    now - phaseStarted).count();
            phaseStarted = now;
            return elapsed;
        };
        // What this thread spends on the instance: the whole creation, or
        // only the wait for one that was started earlier.
        if (instanceStartup.valid()) {
            instance_ = instanceStartup.get();
        }
        // An instance started ahead of SDL enabled every surface extension
        // it knew of. SDL has a window by now and says which it needs.
        const std::vector<const char*> surfaceExtensions =
            vulkanSurfaceInstanceExtensions();
        if (instance_ && !instance_->enables(surfaceExtensions)) {
            log::warning(log::Category::Rendering)
                << "The Vulkan instance started early lacks a surface "
                   "extension SDL needs; creating another";
            instance_.reset();
        }
        if (!instance_) {
            instance_ = std::make_unique<VulkanInstance>(surfaceExtensions);
        }
        const auto instanceMicroseconds = finishPhase();
        createSurface();
        const auto surfaceMicroseconds = finishPhase();
        pickPhysicalDevice();
        // Selection waits for the content's texture count only when a
        // device's limits make it matter; that wait is reported apart.
        const auto physicalDeviceMicroseconds =
            finishPhase() - textureRequirementWaitMicroseconds_;
        createDevice();
        const auto logicalDeviceMicroseconds = finishPhase();
        memoryAllocator_.create(instance_->handle(), physicalDevice_, device_);
        const auto allocatorMicroseconds = finishPhase();
        createCommandPool();
        const auto commandPoolMicroseconds = finishPhase();
        const auto totalMicroseconds =
            std::chrono::duration_cast<std::chrono::microseconds>(
                StartupClock::now() - started).count();
        log::info(log::Category::Rendering)
            << "Vulkan device startup phases (us): instance="
            << instanceMicroseconds
            << " surface=" << surfaceMicroseconds
            << " texture-requirement-wait="
            << textureRequirementWaitMicroseconds_
            << (requiredTextureDescriptors_ ? "" : " (deferred)")
            << " physical-device=" << physicalDeviceMicroseconds
            << " logical-device=" << logicalDeviceMicroseconds
            << " allocator=" << allocatorMicroseconds
            << " command-pool=" << commandPoolMicroseconds
            << " total=" << totalMicroseconds;
    } catch (...) {
        resolveTextureDescriptorRequirement_ = nullptr;
        destroy();
        throw;
    }
    resolveTextureDescriptorRequirement_ = nullptr;
}

VulkanDeviceContext::~VulkanDeviceContext()
{
    waitIdle();
    destroy();
}

VkInstance VulkanDeviceContext::instance() const
{
    return instance_ ? instance_->handle() : VK_NULL_HANDLE;
}

VkSurfaceKHR VulkanDeviceContext::surface() const
{
    return surface_;
}

VkPhysicalDevice VulkanDeviceContext::physicalDevice() const
{
    return physicalDevice_;
}

const VkPhysicalDeviceProperties&
VulkanDeviceContext::physicalDeviceProperties() const
{
    return physicalDeviceProperties_;
}

VkDevice VulkanDeviceContext::device() const
{
    return device_;
}

const VulkanQueueFamilyIndices& VulkanDeviceContext::queueFamilies() const
{
    return queueFamilies_;
}

VkQueue VulkanDeviceContext::graphicsQueue() const
{
    return graphicsQueue_;
}

VkQueue VulkanDeviceContext::presentQueue() const
{
    return presentQueue_;
}

VkCommandPool VulkanDeviceContext::commandPool() const
{
    return commandPool_;
}

VulkanMemoryAllocator& VulkanDeviceContext::memoryAllocator()
{
    return memoryAllocator_;
}

const VulkanMemoryAllocator& VulkanDeviceContext::memoryAllocator() const
{
    return memoryAllocator_;
}

bool VulkanDeviceContext::wireframeSupported() const
{
    return featureTier_.wireframeSupported;
}

bool VulkanDeviceContext::wideLinesSupported() const
{
    return wideLinesSupported_;
}

float VulkanDeviceContext::maxSamplerAnisotropy() const
{
    // 1.0 is the "disabled" value every sampler accepts, so callers can pass
    // this straight through without branching on support.
    return featureTier_.anisotropicFilteringSupported
        ? std::max(physicalDeviceProperties_.limits.maxSamplerAnisotropy, 1.0f)
        : 1.0f;
}

uint32_t VulkanDeviceContext::textureDescriptorCapacity() const
{
    return textureDescriptorCapacity_;
}

bool VulkanDeviceContext::graphicsTimestampsSupported() const
{
    return graphicsTimestampValidBits_ != 0 &&
        physicalDeviceProperties_.limits.timestampComputeAndGraphics == VK_TRUE;
}

float VulkanDeviceContext::timestampPeriodNanoseconds() const
{
    return physicalDeviceProperties_.limits.timestampPeriod;
}

uint32_t VulkanDeviceContext::graphicsTimestampValidBits() const
{
    return graphicsTimestampValidBits_;
}

std::array<float, 2>
VulkanDeviceContext::wireframeLineWidthRange() const
{
    return wireframeLineWidthRange_;
}

VkFormat VulkanDeviceContext::sceneDepthFormat() const
{
    return sceneDepthFormat_;
}

VkSampleCountFlagBits VulkanDeviceContext::supportedSampleCount(
    VkSampleCountFlagBits requested) const
{
    if (requested == VK_SAMPLE_COUNT_1_BIT) {
        return requested;
    }

    const VkSampleCountFlags supported =
        physicalDeviceProperties_.limits.framebufferColorSampleCounts &
        physicalDeviceProperties_.limits.framebufferDepthSampleCounts &
        sceneDepthSampleCounts_;
    if (supported & requested) {
        return requested;
    }
    if (requested >= VK_SAMPLE_COUNT_8_BIT &&
        (supported & VK_SAMPLE_COUNT_4_BIT)) {
        return VK_SAMPLE_COUNT_4_BIT;
    }
    if (requested >= VK_SAMPLE_COUNT_4_BIT &&
        (supported & VK_SAMPLE_COUNT_2_BIT)) {
        return VK_SAMPLE_COUNT_2_BIT;
    }
    return VK_SAMPLE_COUNT_1_BIT;
}

void VulkanDeviceContext::waitIdle() const
{
    if (device_) {
        // Discarded, not checked, and that is forced: ~VulkanRenderer calls
        // this, so a throw here would leave a destructor by exception and
        // terminate. A lost device has already made every later call
        // meaningless anyway - the failure is reported by whatever submits
        // next, which can throw. The explicit cast says the result was
        // considered rather than forgotten, which is the convention the two
        // waits in VulkanModelResources' catch blocks already follow.
        (void)vkDeviceWaitIdle(device_);
    }
}

void VulkanDeviceContext::createSurface()
{
    if (!SDL_Vulkan_CreateSurface(
            window_, instance_->handle(), nullptr, &surface_)) {
        throw std::runtime_error(
            std::string("SDL_Vulkan_CreateSurface failed: ") +
            SDL_GetError());
    }
}

void VulkanDeviceContext::pickPhysicalDevice()
{
    uint32_t deviceCount = 0;
    vkCheck(
        vkEnumeratePhysicalDevices(
            instance_->handle(), &deviceCount, nullptr),
        "vkEnumeratePhysicalDevices failed");
    if (deviceCount == 0) {
        showVulkanFailureDialog(window_, VulkanFailure::UnsupportedHardware);
        throw std::runtime_error(std::string(vulkanFailureMessage(
            VulkanFailure::UnsupportedHardware)));
    }

    std::vector<VkPhysicalDevice> devices(deviceCount);
    vkCheck(
        vkEnumeratePhysicalDevices(
            instance_->handle(), &deviceCount, devices.data()),
        "vkEnumeratePhysicalDevices failed");

    int bestScore = std::numeric_limits<int>::min();
    for (VkPhysicalDevice device : devices) {
        if (!isDeviceSuitable(device)) {
            continue;
        }
        VkPhysicalDeviceProperties properties {};
        vkGetPhysicalDeviceProperties(device, &properties);
        const int score = vulkanDevicePreferenceScore(properties);
        if (!physicalDevice_ || score > bestScore) {
            physicalDevice_ = device;
            bestScore = score;
        }
    }

    if (!physicalDevice_) {
        showVulkanFailureDialog(window_, VulkanFailure::UnsupportedHardware);
        throw std::runtime_error(std::string(vulkanFailureMessage(
            VulkanFailure::UnsupportedHardware)));
    }

    queueFamilies_ = findQueueFamilies(physicalDevice_);
    vkGetPhysicalDeviceProperties(
        physicalDevice_, &physicalDeviceProperties_);
    uint32_t queueFamilyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(
        physicalDevice_, &queueFamilyCount, nullptr);
    std::vector<VkQueueFamilyProperties> queueFamilyProperties(queueFamilyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(
        physicalDevice_, &queueFamilyCount, queueFamilyProperties.data());
    graphicsTimestampValidBits_ =
        queueFamilyProperties[queueFamilies_.graphics].timestampValidBits;
    const VulkanDeviceFeatureSupport support =
        queryFeatureSupport(physicalDevice_);
    const VulkanSceneDepthFormatSelection sceneDepth =
        querySceneDepthFormat(physicalDevice_);
    sceneDepthFormat_ = sceneDepth.format;
    sceneDepthSampleCounts_ = sceneDepth.sampleCounts;
    const VulkanTextureHeapCapacity textureHeap =
        chooseVulkanTextureHeapCapacity(
            support,
            requiredTextureDescriptors_.value_or(1U),
            config::editorTextureDescriptorReserve,
            config::importedTextureDescriptorReserve,
            config::textureDescriptorCapacityCeiling,
            sceneSingleImageBindings);
    // A device judged before another one made the count known was judged
    // without it. Hold the choice to the count now that there is one.
    if (!textureHeap.supported) {
        log::warning(log::Category::Rendering)
            << "Rejecting Vulkan GPU " << physicalDeviceProperties_.deviceName
            << ": " << vulkanTextureHeapCapacityFailureMessage(textureHeap);
        showVulkanFailureDialog(window_, VulkanFailure::UnsupportedHardware);
        throw std::runtime_error(std::string(vulkanFailureMessage(
            VulkanFailure::UnsupportedHardware)));
    }
    textureDescriptorCapacity_ = textureHeap.capacity;
    featureTier_ = chooseVulkanFeatureTier(
        support,
        sizeof(GpuDrawInstance),
        textureDescriptorCapacity_ + sceneSingleImageBindings,
        textureDescriptorCapacity_ + sceneSingleImageBindings,
        textureDescriptorCapacity_ + sceneSingleImageBindings,
        textureDescriptorCapacity_ + sceneSingleImageBindings);
    log::info(log::Category::Rendering) << "Vulkan GPU: "
        << physicalDeviceProperties_.deviceName << " ("
        << vulkanDeviceTypeName(physicalDeviceProperties_.deviceType)
        << ")" << (featureTier_.wireframeSupported
            ? " with debug wireframe support"
            : " without debug wireframe support")
        << "; texture descriptor capacity " << textureDescriptorCapacity_
        << "; scene depth " << vulkanDepthFormatName(sceneDepthFormat_);
}

void VulkanDeviceContext::createDevice()
{
    const std::set<uint32_t> uniqueQueueFamilies {
        queueFamilies_.graphics,
        queueFamilies_.present,
    };
    std::vector<VkDeviceQueueCreateInfo> queueInfos;
    queueInfos.reserve(uniqueQueueFamilies.size());
    const float queuePriority = 1.0f;
    for (uint32_t queueFamily : uniqueQueueFamilies) {
        queueInfos.push_back({
            .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
            .queueFamilyIndex = queueFamily,
            .queueCount = 1,
            .pQueuePriorities = &queuePriority,
        });
    }

    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT extendedDynamicState {
        .sType =
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT,
        .extendedDynamicState = VK_TRUE,
    };
    VkPhysicalDeviceVulkan13Features vulkan13 {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
        .pNext = &extendedDynamicState,
        // glslc can lower GLSL discard to OpDemoteToHelperInvocation for the
        // Vulkan 1.3 target. Supported features must also be enabled here.
        .shaderDemoteToHelperInvocation = VK_TRUE,
        .synchronization2 = VK_TRUE,
        .dynamicRendering = VK_TRUE,
    };
    VkPhysicalDeviceVulkan12Features vulkan12 {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
        .pNext = &vulkan13,
    };
    vulkan12.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
    vulkan12.descriptorBindingVariableDescriptorCount = VK_TRUE;
    vulkan12.runtimeDescriptorArray = VK_TRUE;

    wideLinesSupported_ = featureTier_.wideLinesSupported;
    const float minLineWidth = std::max(
        physicalDeviceProperties_.limits.lineWidthRange[0], 1.0f);
    const float maxPracticalLineWidth = std::max(
        minLineWidth,
        std::min(
            physicalDeviceProperties_.limits.lineWidthRange[1],
            config::maxWireframeLineWidth));
    wireframeLineWidthRange_ = wideLinesSupported_
        ? std::array<float, 2> {
              minLineWidth, maxPracticalLineWidth }
        : std::array<float, 2> { 1.0f, 1.0f };

    const VkPhysicalDeviceFeatures enabledFeatures {
        .imageCubeArray = VK_TRUE,
        .fillModeNonSolid = featureTier_.wireframeSupported ? VK_TRUE : VK_FALSE,
        .wideLines = wideLinesSupported_ ? VK_TRUE : VK_FALSE,
        .samplerAnisotropy =
            featureTier_.anisotropicFilteringSupported ? VK_TRUE : VK_FALSE,
    };
    const VkDeviceCreateInfo createInfo {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .pNext = &vulkan12,
        .queueCreateInfoCount =
            static_cast<uint32_t>(queueInfos.size()),
        .pQueueCreateInfos = queueInfos.data(),
        .enabledExtensionCount =
            static_cast<uint32_t>(requiredDeviceExtensions.size()),
        .ppEnabledExtensionNames = requiredDeviceExtensions.data(),
        .pEnabledFeatures = &enabledFeatures,
    };
    vkCheck(
        vkCreateDevice(
            physicalDevice_, &createInfo, nullptr, &device_),
        "vkCreateDevice failed");
    vulkanDebug::setObjectName(
        device_, VK_OBJECT_TYPE_DEVICE, device_, "Sokoban logical device");

    vkGetDeviceQueue(
        device_, queueFamilies_.graphics, 0, &graphicsQueue_);
    vkGetDeviceQueue(
        device_, queueFamilies_.present, 0, &presentQueue_);
}

void VulkanDeviceContext::createCommandPool()
{
    const VkCommandPoolCreateInfo createInfo {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = queueFamilies_.graphics,
    };
    vkCheck(
        vkCreateCommandPool(device_, &createInfo, nullptr, &commandPool_),
        "vkCreateCommandPool failed");
    vulkanDebug::setObjectName(
        device_, VK_OBJECT_TYPE_COMMAND_POOL, commandPool_,
        "Sokoban graphics command pool");
}

void VulkanDeviceContext::destroy() noexcept
{
    if (commandPool_) {
        vkDestroyCommandPool(device_, commandPool_, nullptr);
        commandPool_ = VK_NULL_HANDLE;
    }
    memoryAllocator_.destroy();
    if (device_) {
        vkDestroyDevice(device_, nullptr);
        device_ = VK_NULL_HANDLE;
    }
    if (surface_) {
        SDL_Vulkan_DestroySurface(instance_->handle(), surface_, nullptr);
        surface_ = VK_NULL_HANDLE;
    }
    // After everything made from it; this also ends validation capture.
    instance_.reset();
}

VulkanQueueFamilyIndices VulkanDeviceContext::findQueueFamilies(
    VkPhysicalDevice device) const
{
    VulkanQueueFamilyIndices indices;
    uint32_t queueFamilyCount = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(
        device, &queueFamilyCount, nullptr);
    std::vector<VkQueueFamilyProperties> queueFamilies(queueFamilyCount);
    vkGetPhysicalDeviceQueueFamilyProperties(
        device, &queueFamilyCount, queueFamilies.data());

    for (uint32_t i = 0; i < queueFamilyCount; ++i) {
        if (queueFamilies[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) {
            indices.graphics = i;
        }
        VkBool32 presentSupport = VK_FALSE;
        vkCheck(
            vkGetPhysicalDeviceSurfaceSupportKHR(
                device, i, surface_, &presentSupport),
            "vkGetPhysicalDeviceSurfaceSupportKHR failed");
        if (presentSupport) {
            indices.present = i;
        }
        if (indices.complete()) {
            break;
        }
    }
    return indices;
}

uint32_t VulkanDeviceContext::textureDescriptorRequirementFor(
    const VulkanDeviceFeatureSupport& support)
{
    if (requiredTextureDescriptors_) {
        return *requiredTextureDescriptors_;
    }
    constexpr uint32_t smallestRequirement = 1;
    if (!resolveTextureDescriptorRequirement_ ||
        !vulkanTextureHeapNeedsExactRequirement(
            chooseVulkanTextureHeapCapacity(
                support,
                smallestRequirement,
                config::editorTextureDescriptorReserve,
                config::importedTextureDescriptorReserve,
                config::textureDescriptorCapacityCeiling,
                sceneSingleImageBindings),
            config::textureDescriptorCapacityCeiling)) {
        // Left to admitTextureDescriptorRequirement.
        return smallestRequirement;
    }
    const auto started = std::chrono::steady_clock::now();
    requiredTextureDescriptors_ = checkedTextureDescriptorRequirement(
        (*resolveTextureDescriptorRequirement_)());
    textureRequirementWaitMicroseconds_ +=
        std::chrono::duration_cast<std::chrono::microseconds>(
            std::chrono::steady_clock::now() - started).count();
    return *requiredTextureDescriptors_;
}

void VulkanDeviceContext::admitTextureDescriptorRequirement(
    std::size_t required) const
{
    const VulkanTextureHeapCapacity textureHeap =
        admitVulkanTextureHeapRequirement(
            textureDescriptorCapacity_,
            checkedTextureDescriptorRequirement(required),
            config::editorTextureDescriptorReserve,
            config::importedTextureDescriptorReserve);
    if (!textureHeap.supported) {
        throw std::runtime_error(
            std::string("Vulkan GPU ") + physicalDeviceProperties_.deviceName +
            " cannot hold this content: " +
            vulkanTextureHeapCapacityFailureMessage(textureHeap));
    }
}

bool VulkanDeviceContext::isDeviceSuitable(VkPhysicalDevice device)
{
    const VulkanDeviceFeatureSupport support = queryFeatureSupport(device);
    const VulkanTextureHeapCapacity textureHeap =
        chooseVulkanTextureHeapCapacity(
            support,
            textureDescriptorRequirementFor(support),
            config::editorTextureDescriptorReserve,
            config::importedTextureDescriptorReserve,
            config::textureDescriptorCapacityCeiling,
            sceneSingleImageBindings);
    VkPhysicalDeviceProperties properties {};
    vkGetPhysicalDeviceProperties(device, &properties);
    if (!textureHeap.supported) {
        log::warning(log::Category::Rendering)
            << "Rejecting Vulkan GPU " << properties.deviceName << ": "
            << vulkanTextureHeapCapacityFailureMessage(textureHeap);
        return false;
    }
    const VulkanFeatureTier tier = chooseVulkanFeatureTier(
        support,
        sizeof(GpuDrawInstance),
        textureHeap.capacity + sceneSingleImageBindings,
        textureHeap.capacity + sceneSingleImageBindings,
        textureHeap.capacity + sceneSingleImageBindings,
        textureHeap.capacity + sceneSingleImageBindings);
    if (!tier.releaseCompatible) {
        log::warning(log::Category::Rendering)
            << "Rejecting Vulkan GPU " << properties.deviceName << ": "
            << vulkanFeatureTierRejectionMessage(tier.rejection);
        return false;
    }

    if (!querySceneDepthFormat(device).supported()) {
        log::warning(log::Category::Rendering)
            << "Rejecting Vulkan GPU " << properties.deviceName
            << ": no sampled depth-attachment format is available";
        return false;
    }

    const VulkanQueueFamilyIndices indices = findQueueFamilies(device);
    if (!indices.complete()) {
        return false;
    }

    uint32_t extensionCount = 0;
    vkCheck(
        vkEnumerateDeviceExtensionProperties(
            device, nullptr, &extensionCount, nullptr),
        "vkEnumerateDeviceExtensionProperties failed");
    std::vector<VkExtensionProperties> extensions(extensionCount);
    vkCheck(
        vkEnumerateDeviceExtensionProperties(
            device, nullptr, &extensionCount, extensions.data()),
        "vkEnumerateDeviceExtensionProperties failed");
    std::set<std::string> missing(
        requiredDeviceExtensions.begin(),
        requiredDeviceExtensions.end());
    for (const VkExtensionProperties& extension : extensions) {
        missing.erase(extension.extensionName);
    }
    if (!missing.empty()) {
        return false;
    }

    uint32_t formatCount = 0;
    uint32_t presentModeCount = 0;
    vkGetPhysicalDeviceSurfaceFormatsKHR(
        device, surface_, &formatCount, nullptr);
    vkGetPhysicalDeviceSurfacePresentModesKHR(
        device, surface_, &presentModeCount, nullptr);
    if (formatCount == 0 || presentModeCount == 0) {
        return false;
    }

    return true;
}

VulkanDeviceFeatureSupport VulkanDeviceContext::queryFeatureSupport(
    VkPhysicalDevice device) const
{
    VkPhysicalDeviceProperties properties {};
    vkGetPhysicalDeviceProperties(device, &properties);
    VkPhysicalDeviceExtendedDynamicStateFeaturesEXT extendedDynamicState {
        .sType =
            VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_EXTENDED_DYNAMIC_STATE_FEATURES_EXT,
    };
    VkPhysicalDeviceVulkan13Features vulkan13 {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
        .pNext = &extendedDynamicState,
    };
    VkPhysicalDeviceVulkan12Features vulkan12 {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES,
        .pNext = &vulkan13,
    };
    VkPhysicalDeviceFeatures2 features {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
        .pNext = &vulkan12,
    };
    vkGetPhysicalDeviceFeatures2(device, &features);

    return {
        .apiVersion = properties.apiVersion,
        .maxPushConstantsSize = properties.limits.maxPushConstantsSize,
        .maxPerStageDescriptorSampledImages =
            properties.limits.maxPerStageDescriptorSampledImages,
        .maxDescriptorSetSampledImages =
            properties.limits.maxDescriptorSetSampledImages,
        .maxPerStageDescriptorSamplers =
            properties.limits.maxPerStageDescriptorSamplers,
        .maxDescriptorSetSamplers =
            properties.limits.maxDescriptorSetSamplers,
        .dynamicRendering = vulkan13.dynamicRendering == VK_TRUE,
        .synchronization2 = vulkan13.synchronization2 == VK_TRUE,
        .shaderDemoteToHelperInvocation =
            vulkan13.shaderDemoteToHelperInvocation == VK_TRUE,
        .imageCubeArray = features.features.imageCubeArray == VK_TRUE,
        .extendedDynamicState =
            extendedDynamicState.extendedDynamicState == VK_TRUE,
        .runtimeDescriptorArray = vulkan12.runtimeDescriptorArray == VK_TRUE,
        .descriptorBindingPartiallyBound =
            vulkan12.descriptorBindingPartiallyBound == VK_TRUE,
        .descriptorBindingVariableDescriptorCount =
            vulkan12.descriptorBindingVariableDescriptorCount == VK_TRUE,
        .shaderSampledImageArrayNonUniformIndexing =
            vulkan12.shaderSampledImageArrayNonUniformIndexing == VK_TRUE,
        .fillModeNonSolid = features.features.fillModeNonSolid == VK_TRUE,
        .wideLines = features.features.wideLines == VK_TRUE,
        .samplerAnisotropy = features.features.samplerAnisotropy == VK_TRUE,
    };
}

VulkanSceneDepthFormatSelection VulkanDeviceContext::querySceneDepthFormat(
    VkPhysicalDevice device) const
{
    // The detached camera keeps a close near plane while viewing distant
    // floors and markers. D16 quantizes those surfaces to the same depth,
    // causing diagonal seams and disappearing markers. Prefer D32 for the
    // scene; retain D16 only for devices without sampled D32 support.
    constexpr std::array<VkFormat, 2> preferredFormats {
        VK_FORMAT_D32_SFLOAT,
        VK_FORMAT_D16_UNORM,
    };
    std::array<VulkanSceneDepthFormatCandidate, preferredFormats.size()>
        candidates {};
    for (std::size_t index = 0; index < preferredFormats.size(); ++index) {
        VkFormatProperties formatProperties {};
        vkGetPhysicalDeviceFormatProperties(
            device, preferredFormats[index], &formatProperties);
        VkImageFormatProperties imageProperties {};
        const VkResult imageResult = vkGetPhysicalDeviceImageFormatProperties(
            device,
            preferredFormats[index],
            VK_IMAGE_TYPE_2D,
            VK_IMAGE_TILING_OPTIMAL,
            VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT |
                VK_IMAGE_USAGE_SAMPLED_BIT,
            0,
            &imageProperties);
        candidates[index] = {
            .format = preferredFormats[index],
            .optimalTilingFeatures = formatProperties.optimalTilingFeatures,
            .sampleCounts = imageResult == VK_SUCCESS
                ? imageProperties.sampleCounts
                : 0,
        };
    }
    // Preserve the MSAA modes supported by D32. The renderer exposes modes
    // only through 8x, so higher hardware-only counts do not affect selection.
    constexpr VkSampleCountFlags rendererSampleCounts =
        VK_SAMPLE_COUNT_1_BIT | VK_SAMPLE_COUNT_2_BIT |
        VK_SAMPLE_COUNT_4_BIT | VK_SAMPLE_COUNT_8_BIT;
    const VkSampleCountFlags preservedSampleCounts =
        candidates.front().sampleCounts & rendererSampleCounts;
    return chooseVulkanSceneDepthFormat(
        candidates,
        preservedSampleCounts != 0
            ? preservedSampleCounts
            : VkSampleCountFlags { VK_SAMPLE_COUNT_1_BIT });
}

} // namespace sokoban
