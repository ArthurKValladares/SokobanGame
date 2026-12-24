#include "engine/render/VulkanRenderer.hpp"

#if SOKOBAN_ENABLE_DEBUG_UI

#include "engine/PathText.hpp"
#include "engine/render/VulkanResourceUtils.hpp"
#include "engine/ui/UiConfig.hpp"

#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_vulkan.h>

#include <algorithm>
#include <stdexcept>

#endif

// The renderer's side of the developer workspace: ImGui's Vulkan backend, and
// the picture of the game it shows. A build without the workspace has the same
// functions, and they do nothing.
namespace sokoban {

#if SOKOBAN_ENABLE_DEBUG_UI

namespace {

[[nodiscard]] bool imGuiRendererReady()
{
    return ImGui::GetCurrentContext() && ImGui::GetIO().BackendRendererUserData;
}

} // namespace

void VulkanRenderer::initializeDebugUi()
{
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    try {
        ImGuiIO& io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard |
            ImGuiConfigFlags_DockingEnable;
        // A standalone renderer can use a minimal asset root without UI files.
        ImFontConfig fontConfig;
        fontConfig.Flags |= ImFontFlags_NoLoadError;
        const auto fontPath = pathText(assetRoot_ / config::uiFontPath);
        io.FontDefault = io.Fonts->AddFontFromFileTTF(fontPath.c_str(), 15.0f, &fontConfig);
        if (!io.FontDefault) io.FontDefault = io.Fonts->AddFontDefault();
        ImGui::StyleColorsDark();

        if (!ImGui_ImplSDL3_InitForVulkan(window_)) {
            throw std::runtime_error("ImGui_ImplSDL3_InitForVulkan failed");
        }

        const VkFormat colorAttachmentFormat =
            activeResources_.swapchain->colorFormat();
        ImGui_ImplVulkan_InitInfo initInfo {};
        initInfo.ApiVersion = VK_API_VERSION_1_3;
        initInfo.Instance = deviceContext_.instance();
        initInfo.PhysicalDevice = deviceContext_.physicalDevice();
        initInfo.Device = deviceContext_.device();
        initInfo.QueueFamily = deviceContext_.queueFamilies().graphics;
        initInfo.Queue = deviceContext_.graphicsQueue();
        // Every tile may be resident at once. Atlas textures and overlapping
        // viewport generations share this pool; samplers have a separate budget.
        initInfo.DescriptorPoolSize = static_cast<uint32_t>(tileTypeCount) +
            IMGUI_IMPL_VULKAN_MINIMUM_SAMPLED_IMAGE_POOL_SIZE + viewportTextureCapacity_;
        initInfo.MinImageCount = 2;
        initInfo.ImageCount = std::max(
            2U, activeResources_.swapchain->imageCount());
        initInfo.PipelineInfoMain.PipelineRenderingCreateInfo = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO_KHR,
            .colorAttachmentCount = 1,
            .pColorAttachmentFormats = &colorAttachmentFormat,
        };
        initInfo.UseDynamicRendering = true;
        initInfo.MinAllocationSize = VkDeviceSize { 1024 } * 1024;
        initInfo.CheckVkResultFn = [](VkResult result) {
            // In particular, AddTexture must stop before updating a descriptor
            // when vkAllocateDescriptorSets fails.
            vkCheck(result, "ImGui Vulkan operation failed");
        };

        if (!ImGui_ImplVulkan_Init(&initInfo)) {
            throw std::runtime_error("ImGui_ImplVulkan_Init failed");
        }
        registerGameViewportTexture(activeResources_);
    } catch (...) {
        shutdownDebugUi();
        throw;
    }
    // After the backend exists, which registering a thumbnail needs. Failure
    // here only costs the editor its thumbnails, so it is not fatal.
    thumbnailPass_.create(
        deviceContext_.memoryAllocator(),
        deviceContext_.device(),
        deviceContext_.commandPool(),
        deviceContext_.graphicsQueue(),
        assetRoot_);
}

void VulkanRenderer::shutdownDebugUi()
{
    // Thumbnail descriptor sets are allocated by the ImGui Vulkan backend.
    // Release them while its descriptor pool and backend state still exist.
    thumbnailPass_.destroy();

    if (ImGui::GetCurrentContext()) {
        releaseGameViewportTexture(activeResources_);
        for (RetiredRenderResources& retired : retiredResources_) {
            releaseGameViewportTexture(retired.resources);
        }
        if (ImGui::GetIO().BackendRendererUserData) {
            ImGui_ImplVulkan_Shutdown();
        }
        if (ImGui::GetIO().BackendPlatformUserData) {
            ImGui_ImplSDL3_Shutdown();
        }
        ImGui::DestroyContext();
    }
}

void VulkanRenderer::registerGameViewportTexture(RenderResourceSet& resources)
{
    if (resources.gameViewportTexture || !resources.swapchain || !imGuiRendererReady()) {
        return;
    }
    const auto viewportTextures = static_cast<uint32_t>(std::ranges::count_if(
        retiredResources_, [](const RetiredRenderResources& retired) {
            return retired.resources.gameViewportTexture != VK_NULL_HANDLE;
        })) + (activeResources_.gameViewportTexture ? 1U : 0U);
    if (viewportTextures >= viewportTextureCapacity_) {
        // Repeated out-of-date acquisitions can replace resources without
        // advancing the frame slot. Drain those retired generations before
        // they consume the viewport reserve indefinitely.
        vkCheck(vkDeviceWaitIdle(deviceContext_.device()),
            "vkDeviceWaitIdle failed while reclaiming viewport textures");
        for (uint32_t i = 0; i < maxFramesInFlight_; ++i) {
            completeFrame(i);
        }
        destroyCompletedRetirements();
    }
    resources.gameViewportTexture = ImGui_ImplVulkan_AddTexture(
        resources.swapchain->displayColorView(),
        VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if (!resources.gameViewportTexture) {
        throw std::runtime_error("ImGui viewport texture registration failed");
    }
}

void VulkanRenderer::releaseGameViewportTexture(RenderResourceSet& resources)
{
    if (resources.gameViewportTexture && imGuiRendererReady()) {
        ImGui_ImplVulkan_RemoveTexture(resources.gameViewportTexture);
    }
    resources.gameViewportTexture = VK_NULL_HANDLE;
}

uint64_t VulkanRenderer::gameViewportTexture() const
{
    return reinterpret_cast<uint64_t>(activeResources_.gameViewportTexture);
}

void VulkanRenderer::handleEvent(const SDL_Event& event)
{
    ImGui_ImplSDL3_ProcessEvent(&event);
}

void VulkanRenderer::beginDebugUiFrame()
{
    debugStats_.reset();
    // Palette requests made during the previous UI frame load progressively;
    // constructing a palette must never upload all of its thumbnails at once.
    thumbnailPass_.servicePendingThumbnails();
    ImGui_ImplVulkan_NewFrame();
    ImGui_ImplSDL3_NewFrame();
    ImGui::NewFrame();
}

void VulkanRenderer::finishDebugUiFrame()
{
    ImGui::Render();
}

void VulkanRenderer::discardDebugUiFrame()
{
    ImGui::EndFrame();
}

bool VulkanRenderer::wantsKeyboardCapture() const
{
    const bool gameViewportFocused = gameViewportDisplay_ && gameViewportDisplay_->focused;
    return ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureKeyboard &&
        !gameViewportFocused;
}

bool VulkanRenderer::wantsMouseCapture() const
{
    const bool gameViewportHovered = gameViewportDisplay_ && gameViewportDisplay_->hovered;
    return ImGui::GetCurrentContext() && ImGui::GetIO().WantCaptureMouse &&
        !gameViewportHovered;
}

bool VulkanRenderer::allowsViewportShortcuts() const
{
    return !ImGui::GetCurrentContext() ||
        (!wantsMouseCapture() && !ImGui::GetIO().WantTextInput &&
            !ImGui::IsAnyItemActive() &&
            !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup));
}

VkDescriptorSet VulkanRenderer::tileThumbnail(TileType tile)
{
    return thumbnailPass_.thumbnailFor(tile);
}

void VulkanRenderer::invalidateTileThumbnails()
{
    thumbnailPass_.invalidate();
    modelResources_.retireCompletedUploads();
    for (auto& entry : makerTileThumbnails_) {
        if (!entry) continue;
        if (entry->isNone()) entry.reset();
        else modelResources_.invalidateOptionalTexture(*entry);
    }
}

#else

void VulkanRenderer::initializeDebugUi() {}
void VulkanRenderer::shutdownDebugUi() {}
void VulkanRenderer::registerGameViewportTexture(RenderResourceSet&) {}
void VulkanRenderer::releaseGameViewportTexture(RenderResourceSet&) {}
uint64_t VulkanRenderer::gameViewportTexture() const { return 0; }
void VulkanRenderer::handleEvent(const SDL_Event&) {}
void VulkanRenderer::beginDebugUiFrame() {}
void VulkanRenderer::finishDebugUiFrame() {}
void VulkanRenderer::discardDebugUiFrame() {}
bool VulkanRenderer::wantsKeyboardCapture() const { return false; }
bool VulkanRenderer::wantsMouseCapture() const { return false; }
bool VulkanRenderer::allowsViewportShortcuts() const { return true; }
VkDescriptorSet VulkanRenderer::tileThumbnail(TileType) { return VK_NULL_HANDLE; }
void VulkanRenderer::invalidateTileThumbnails() {}

#endif

} // namespace sokoban
