#pragma once

#include "engine/EntityId.hpp"
#include "engine/FrameArena.hpp"
#include "engine/Math.hpp"
#include "engine/PresentationPolicy.hpp"
#include "engine/ProcessMemory.hpp"
#include "engine/TaskSystem.hpp"
#include "engine/render/GltfMesh.hpp"
#include "engine/render/FrameDescriptorSync.hpp"
#include "engine/render/FrameResourceTracker.hpp"
#include "engine/render/FrameTimeTelemetry.hpp"
#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/RendererReconfiguration.hpp"
#include "engine/render/RenderTypes.hpp"
#include "engine/render/ReusableScratchPool.hpp"
#include "engine/render/RuntimeTextureCatalog.hpp"
#include "engine/render/VulkanDeviceContext.hpp"
#include "engine/render/VulkanDiagnostics.hpp"
#include "engine/render/VulkanGpuProfiler.hpp"
#include "engine/render/VulkanOcclusionQueries.hpp"
#include "engine/render/VulkanGroundChunkCache.hpp"
#include "engine/render/VulkanModelResources.hpp"
#include "engine/render/VulkanPipelineCache.hpp"
#include "engine/render/VulkanPipelineFactory.hpp"
#include "engine/render/VulkanSceneRecorder.hpp"
#include "engine/render/VulkanWaterCellCache.hpp"
#include "engine/render/VulkanSceneDescriptors.hpp"
#include "engine/render/VulkanShadowPass.hpp"
#include "engine/render/VulkanWeatherResources.hpp"
#include "engine/render/VulkanPostTargets.hpp"
#include "engine/render/VulkanSwapchainResources.hpp"
#include "engine/render/VulkanThumbnailPass.hpp"
#include "engine/render/VulkanUiResources.hpp"
#include "engine/ui/Ui.hpp"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_video.h>
#include <vulkan/vulkan.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sokoban {

class AssetManifest;
class FontAtlas;

// One render-finished semaphore per swapchain image.
//
// A present carries no fence. The only things that prove the presentation
// engine has finished waiting on a semaphore are that its image came back
// out of vkAcquireNextImageKHR, or that the present queue went idle. Indexing
// these by frame-in-flight rather than by image therefore lets a submission
// re-signal a semaphore that a queued present is still waiting on, whenever
// the swapchain holds more images than there are frames in flight - which is
// the normal case, since the image count is minImageCount + 1.
//
// The set belongs to one swapchain generation and is retired with it, so the
// present-queue wait in destroyCompletedRetirements() is what makes
// destruction safe.
class SwapchainPresentSemaphores {
public:
    SwapchainPresentSemaphores() = default;
    SwapchainPresentSemaphores(VkDevice device, uint32_t imageCount);
    ~SwapchainPresentSemaphores();

    SwapchainPresentSemaphores(SwapchainPresentSemaphores&& other) noexcept;
    SwapchainPresentSemaphores& operator=(
        SwapchainPresentSemaphores&& other) noexcept;
    SwapchainPresentSemaphores(const SwapchainPresentSemaphores&) = delete;
    SwapchainPresentSemaphores& operator=(
        const SwapchainPresentSemaphores&) = delete;

    [[nodiscard]] VkSemaphore forImage(uint32_t imageIndex) const;
    [[nodiscard]] uint32_t size() const
    {
        return static_cast<uint32_t>(semaphores_.size());
    }

private:
    void destroy() noexcept;

    VkDevice device_ = VK_NULL_HANDLE;
    std::vector<VkSemaphore> semaphores_;
};

class VulkanRenderer {
private:
    struct PreparedFrameScratch;

public:
    struct GameViewportDisplay {
        Vec2 position {};
        Vec2 size {};
        bool hovered = false;
        bool focused = false;
    };

    struct PreparedFrame {
        uint32_t boardWidth = 0;
        uint32_t boardHeight = 0;
        // Published for Debug tools that need to detach from the currently
        // rendered camera without reaching into the renderer's frame scratch.
        Vec3 cameraPosition {};
        Vec3 cameraForward {};
        Vec3 cameraRight {};
        float cameraVerticalFovDegrees = 60.0f;
        bool cameraValid = false;

    private:
        friend class VulkanRenderer;
        std::shared_ptr<PreparedFrameScratch> scratch;
        uint64_t generation = 0;
    };

    // assetRoot is the staged runtime content directory containing shaders
    // and every manifest-relative asset. The manifest must outlive the
    // renderer.
    //
    // textureCatalogStartup lets the caller begin texture discovery before
    // the renderer exists; it must describe this assetRoot and a manifest
    // equal to `manifest`. Left empty, the renderer starts discovery itself.
    //
    // instanceStartup is a Vulkan instance the caller began creating with
    // startVulkanInstance, so that it overlaps window start-up. Left empty,
    // the renderer creates one.
    VulkanRenderer(
        SDL_Window* window,
        std::filesystem::path assetRoot,
        std::filesystem::path pipelineCachePath,
        const AssetManifest& manifest,
        const FontAtlas& uiFont,
        AntiAliasingMode antiAliasingMode = AntiAliasingMode::Msaa4x,
        int renderScalePercent = 100,
        PresentationPolicy presentationPolicy = {},
        AssetLoadingBudget assetLoadingBudget = {},
        bool parallelScenePreparationEnabled = true,
        bool pointShadowOptimizationsEnabled = true,
        bool recorderScratchReuseEnabled = true,
        bool showFailureDialogs = true,
        bool waterCellCacheEnabled = true,
        std::future<RuntimeTextureCatalog> textureCatalogStartup = {},
        std::future<std::unique_ptr<VulkanInstance>> instanceStartup = {},
        GraphicsQuality shadowQuality = GraphicsQuality::High);
    ~VulkanRenderer();

    VulkanRenderer(const VulkanRenderer&) = delete;
    VulkanRenderer& operator=(const VulkanRenderer&) = delete;

    [[nodiscard]] PreparedFrame prepareFrame(
        RenderFrameData frameData,
        std::optional<RenderFrameData> previewFrameData = std::nullopt);
    void drawFrame(
        const PreparedFrame& frame,
        const UiDrawData& uiDrawData,
        bool developerWorkspaceVisible = false,
        uint64_t applicationFrameId = 0);
    // Queues missing content and returns immediately. Ready assets are
    // published incrementally during drawFrame().
    void preloadAssets(const RenderAssetRequirements& requirements);
    // Cancels only prefetch jobs that have not started. Visible and upcoming
    // work and already-running preparation are preserved.
    void cancelQueuedAssetPrefetches();
    // Cancels queued warm requests too, keeping only what a frame asked for.
    // Call when the world changes, before warming the new one.
    void cancelQueuedBackgroundAssets();
    // Content the frame being drawn needs. drawFrame() asks for its own
    // exact set every frame, so callers outside the renderer rarely need
    // this; prefer warmAssets() for anything not on screen yet.
    void ensureAssets(const RenderAssetRequirements& requirements);
    // Content the loaded world will need but may not be drawing: first-use
    // clips and effects, alternate bodies. Loads behind visible work, ahead
    // of prefetches, and is not cancelled with them.
    void warmAssets(const RenderAssetRequirements& requirements);
    // Blocking tool path. Completes submitted rendering before residency can
    // evict assets referenced by an earlier frame.
    void waitForAssets(const RenderAssetRequirements& requirements);
    void handleEvent(const SDL_Event& event);
    void beginDebugUiFrame();
    void discardDebugUiFrame();
    [[nodiscard]] bool wantsKeyboardCapture() const;
    [[nodiscard]] bool wantsMouseCapture() const;
    // Palette focus alone should not swallow a brush shortcut before the
    // first viewport click. Active widgets and popups still own input.
    [[nodiscard]] bool allowsViewportShortcuts() const;
    // Picks answer for a pointer in window pixels, through the developer
    // workspace's picture of the game if that is showing. With a viewport,
    // the game fills that part of the window instead.
    [[nodiscard]] std::optional<GridPosition3> pickIsoGridCell(
        const PreparedFrame& frame, Vec2 pixel, std::optional<UiRect> viewport = {}) const;
    [[nodiscard]] std::optional<GridPosition3> pickIsoGridCellOnPlane(
        const PreparedFrame& frame, Vec2 pixel, UiRect viewport, int layer) const;
    // The Connect tool can click apertures on visible neighboring screens
    // without treating their other terrain as active-screen hit targets.
    [[nodiscard]] std::optional<GridPosition3> pickIsoPortalCell(
        const PreparedFrame& frame, Vec2 pixel, UiRect viewport) const;
    // Continuous world-tile position on splattable ground, for brush painting.
    // Z is the surface's world height, so overlays can sit on it.
    [[nodiscard]] std::optional<Vec3> pickIsoGroundPoint(
        const PreparedFrame& frame, Vec2 pixel, std::optional<UiRect> viewport = {}) const;
    // Selects editor decorations using their transformed mesh bounds.
    // The frame tags only editor decoration models, so gameplay models are
    // never accidentally selectable through this path.
    [[nodiscard]] std::optional<std::size_t> pickDecoration(
        const PreparedFrame& frame, Vec2 pixel, std::optional<UiRect> viewport = {}) const;
    // Uploads freshly painted pixels over a resident texture.
    bool updateTexture(RenderTexture texture, const ImageData& image);
    // Picks up textures appended to the manifest after startup.
    void syncManifestTextures();
    [[nodiscard]] uint32_t textureDescriptorCapacity() const;
    // Picks up static models appended by Debug decoration authoring.
    void syncManifestModels();
    // Reads the last submitted frame as RGBA. A region uses that frame's
    // render coordinates, including after the active swapchain changes.
    // Blocks until the readback is complete.
    [[nodiscard]] ImageData captureRenderedFrame(
        std::optional<VkRect2D> region = std::nullopt);
    // Zero until a render has been submitted.
    [[nodiscard]] VkExtent2D renderedFrameExtent() const;
    [[nodiscard]] VkExtent2D renderExtent() const;
    // ImGui descriptor for the latest completed game render. Zero in builds
    // without the developer workspace.
    [[nodiscard]] uint64_t gameViewportTexture() const;
    void setGameViewportDisplay(
        std::optional<GameViewportDisplay> display);
    [[nodiscard]] bool hasGameViewportDisplay() const;
    [[nodiscard]] Vec2 mapPointerToGameViewport(
        Vec2 pointer,
        Vec2 gameUiExtent) const;
    // Rendered preview of a tile type for the editor palette, or nullptr when
    // thumbnails are unavailable or the tile has no model of its own (the
    // caller should fall back to a swatch).
    [[nodiscard]] VkDescriptorSet tileThumbnail(TileType tile);
    // Native UI picture for the tile, or noTexture while loading/unavailable.
    [[nodiscard]] RenderTexture makerTileThumbnail(TileType tile);
    [[nodiscard]] RenderTexture makerRockThumbnail(GroundBodySet rock);
    // Drops loaded thumbnails so a re-bake is picked up without restarting.
    void invalidateTileThumbnails();
#ifdef SOKOBAN_ENABLE_TEST_HOOKS
    // Skips acquisition without signaling a semaphore or acquiring an image.
    static void failNextSwapchainAcquisitionForTesting();
#endif
    // World point -> pixel position, using the frame's own camera. Lets the
    // debug UI draw overlays that sit correctly on the 3D board (the brush
    // preview ring) without duplicating the projection.
    [[nodiscard]] std::optional<Vec2> projectToPixels(
        const PreparedFrame& frame,
        Vec3 worldPoint) const;
    [[nodiscard]] std::optional<Vec2> projectToPixels(
        const PreparedFrame& frame,
        Vec3 worldPoint,
        UiRect viewport) const;
    // Pixel bounds of the primary player tile as it appears in this prepared
    // frame, including its presentation position, scale and current camera.
    [[nodiscard]] std::optional<UiRect> primaryPlayerBoundsToPixels(
        const PreparedFrame& frame) const;
    // The same for any hero. Nothing when the frame does not draw it.
    [[nodiscard]] std::optional<UiRect> heroBoundsToPixels(
        const PreparedFrame& frame, EntityId hero) const;
    void waitIdle() const;
    [[nodiscard]] bool hasFatalFailure() const {
        return fatalFailure_.has_value();
    }
    [[nodiscard]] std::string_view fatalFailureMessage() const;
    [[nodiscard]] AntiAliasingMode antiAliasingMode() const;
    [[nodiscard]] RenderStats renderStats() const;
    // Cheap raw snapshot: CPU timings contain only available/samples/latest,
    // with no rolling summaries, GPU timestamps or memory sampling. Check the
    // submitted application ID to distinguish a skipped draw from a new one.
    [[nodiscard]] RenderStats lastFrameStats() const;
    [[nodiscard]] uint64_t submittedApplicationFrameId() const
    {
        return submittedApplicationFrameId_;
    }
    void setGpuFrameCaptureEnabled(bool enabled);
    [[nodiscard]] std::span<const GpuFrameSample> completedGpuFrames() const;
    void clearCompletedGpuFrames();
    // How long the GPU took for the frame it finished last. Nothing before
    // the first, or where it cannot say.
    [[nodiscard]] std::optional<double> latestGpuFrameMilliseconds() const;
    [[nodiscard]] uint64_t droppedGpuFrameSamples() const;
    // One explicit stop boundary: wait only for captured frame slots, then
    // collect late results. No extra synchronization occurs during capture.
    void finishGpuFrameCapture();
#if SOKOBAN_ENABLE_DEBUG_UI
    // Shared by diagnostics panels until the next beginDebugUiFrame().
    [[nodiscard]] const RenderStats& debugRenderStats() const;
#endif
    [[nodiscard]] VulkanModelResources::LoadingStats assetLoadingStats() const;
    [[nodiscard]] std::string_view physicalDeviceName() const;
    [[nodiscard]] uint32_t physicalDeviceDriverVersion() const;
    [[nodiscard]] uint32_t physicalDeviceApiVersion() const;
    [[nodiscard]] const char* physicalDeviceTypeName() const;
    [[nodiscard]] bool hasDiscreteGpu() const;
    [[nodiscard]] const char* presentModeName() const;
    void setAntiAliasingMode(AntiAliasingMode mode);
    [[nodiscard]] int renderScalePercent() const;
    void setRenderScalePercent(int percent);
    // The size of the shadow maps. Whether shadows are drawn is the frame's.
    void setShadowQuality(GraphicsQuality quality);
    void setPresentationPolicy(PresentationPolicy policy);
    [[nodiscard]] bool wireframeEnabled() const;
    void setWireframeEnabled(bool enabled);
    [[nodiscard]] bool wireframeSupported() const;
    // Rebuilds every pipeline from the shader modules now in the staged
    // asset tree at the next frame boundary, retiring the old pipelines
    // after the frames that use them. If creation fails, the old pipelines
    // stay active and shaderReloadError() describes why.
    void requestShaderReload();
    // Advances each time a requested reload has been applied, successfully
    // or not.
    [[nodiscard]] uint64_t appliedShaderRevision() const;
    [[nodiscard]] const std::string& shaderReloadError() const
    {
        return shaderReloadError_;
    }
    // Developer toggle for model back-face culling. Dynamic state, so it takes
    // effect on the next recorded frame with no pipeline rebuild.
    [[nodiscard]] bool modelBackfaceCullingEnabled() const;
    void setModelBackfaceCullingEnabled(bool enabled);
    // Developer toggle for the opaque face order. CPU-side, so it takes
    // effect on the next prepared frame with no pipeline rebuild.
    [[nodiscard]] bool opaqueFrontToBackSortEnabled() const;
    void setOpaqueFrontToBackSortEnabled(bool enabled);
    // Main color/depth frustum culling. The toggle exists for matched evidence
    // and developer A/B inspection; normal play leaves it enabled.
    [[nodiscard]] bool frustumCullingEnabled() const;
    void setFrustumCullingEnabled(bool enabled);
    [[nodiscard]] bool wideLinesSupported() const;
    [[nodiscard]] float wireframeLineWidth() const;
    [[nodiscard]] std::array<float, 2> wireframeLineWidthRange() const;
    void setWireframeLineWidth(float lineWidth);
    // Debug: applies an arbitrary clip to one selected skinned model
    // (nullptr restores ordinary frame animation). The clip must stay alive
    // while set; call every frame with the current preview time.
    void setAnimationPreview(
        RenderModel model,
        const GltfAnimationClip* clip,
        float timeSeconds);

private:
    struct MemoryStatsSample {
        VulkanMemoryStatistics gpu;
        VulkanGeometryArena::Statistics geometry;
        ProcessMemoryStatistics process;
        FrameArenaMemoryStats arenas;
    };

    [[nodiscard]] MemoryStatsSample sampleMemoryStats() const;
    [[nodiscard]] RenderStats collectFrameStats() const;
    static void populateMemoryStats(RenderStats& stats, const MemoryStatsSample& sample);
    void addWorkloadStats(RenderStats& stats, const PreparedFrameScratch& prepared) const;
    void addPresentationStats(RenderStats& stats) const;
    template <typename Read>
    void readCpuTimings(RenderStats& stats, Read read) const;

    struct FrameResources {
        VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
        VkSemaphore imageAvailable = VK_NULL_HANDLE;
        VkFence inFlight = VK_NULL_HANDLE;
    };

    // drawFrame's steps, in order.
    void drawPreparedFrame(
        PreparedFrameScratch& prepared, const UiDrawData& uiDrawData,
        bool developerWorkspaceVisible, uint64_t applicationFrameId);
    void requestFrameAssets(
        const PreparedFrameScratch& prepared, const UiDrawData& uiDrawData);
    // Retire, publish and re-sync the descriptor heap. Between the fence wait
    // and image acquisition; touches no swapchain state.
    void runAssetMaintenance(const PreparedFrameScratch& prepared);
    void updateGroundGeometry(PreparedFrameScratch& prepared, std::size_t uiDrawCount);
    [[nodiscard]] std::optional<uint32_t> acquireSwapchainImage(const FrameResources& frame);
    void recordFrame(
        const PreparedFrameScratch& prepared, const FrameResources& frame, uint32_t imageIndex,
        const UiDrawData& uiDrawData, bool developerWorkspaceVisible);
    // Logs how long each stretch of asset streaming took, once it ends.
    void trackAssetStreaming(
        const VulkanModelResources::LoadingStats& stats);
    // The submit and the present, with the semaphores that order them.
    void submitAndPresent(
        const FrameResources& frame, uint32_t imageIndex, uint64_t applicationFrameId);
    // renderFinished deliberately does not live here: it is indexed by
    // swapchain image, not by frame slot. See SwapchainPresentSemaphores.

    struct PreparedFrameScratch {
        // Fence-owned publication can change rim support after preparation.
        // The renderer updates caps/bodies together before recording, retaining
        // the lease/generation for picking that final rendered frame.
        RenderFrameData frameData;
        PreparedRenderScene scene;
        std::optional<RenderFrameData> previewFrameData;
        std::optional<PreparedRenderScene> previewScene;
        bool groundRimBudgetFallback = false;
        uint64_t generation = 0;
    };

    void prepareScenes(PreparedFrameScratch& prepared);
    void prepareMainScene(PreparedFrameScratch& prepared, TaskSystem* tasks = nullptr);
    void preparePreviewScene(PreparedFrameScratch& prepared);
    void applyGroundRimBudgetFallback(
        PreparedFrameScratch& prepared, std::size_t uiDrawCount);
    bool resolveGroundChunks(RenderFrameData& frame, bool publish = false);

    struct RenderResourceSet {
        std::shared_ptr<VulkanSwapchainResources> swapchain;
        // Sized by the swapchain's images. Retired after their presents finish.
        SwapchainPresentSemaphores presentSemaphores;
        VulkanPostTargets postTargets;
        // Shared with the next generation while its size stays the same.
        std::shared_ptr<VulkanShadowPass> shadowPass;
        std::unique_ptr<VulkanWaterCellCache> waterCellCache;
        std::unique_ptr<VulkanSceneDescriptors> sceneDescriptors;
        std::unique_ptr<VulkanPipelineFactory> pipelines;
        VkDescriptorSet gameViewportTexture = VK_NULL_HANDLE;
    };

    struct RetiredRenderResources {
        RenderResourceSet resources;
        uint32_t pendingFrameMask = 0;
    };

    struct SubmittedFrame {
        // Capture may outlive this generation's pipeline and descriptors.
        std::shared_ptr<const VulkanSwapchainResources> swapchain;
        VkImageLayout displayLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    };

    // Where a pointer is in the picture of the game, and the size that picture
    // has, in the same pixels. Nothing when the frame is not isometric, or the
    // pointer is not over it.
    struct PickPoint {
        Vec2 position {};
        Vec2 extent {};
    };
    [[nodiscard]] std::optional<PickPoint> pickPointFor(
        const PreparedFrameScratch& prepared, Vec2 pixel,
        const std::optional<UiRect>& viewport) const;

    [[nodiscard]] PreparedFrameScratch& resolvePreparedFrame(
        const PreparedFrame& frame) const;
    [[nodiscard]] VulkanSceneDescriptors::Resources descriptorResources(
        const RenderResourceSet& resources) const;
    // The returned set has no pipelines when the active ones still fit the
    // new resources; the caller moves them across. See the definition.
    [[nodiscard]] RenderResourceSet createRenderResources(
        const RendererSettingsSnapshot& settings,
        std::future<void>* startupPrerequisites = nullptr);
    [[nodiscard]] std::unique_ptr<VulkanPipelineFactory> createPipelines(
        const RenderResourceSet& resources,
        const RendererSettingsSnapshot& settings);
    // Everything createPipelines builds from. Also what an existing factory
    // is compared against to decide whether it can be kept.
    [[nodiscard]] VulkanPipelineFactory::CreateInfo pipelineCreateInfo(
        const RenderResourceSet& resources,
        const RendererSettingsSnapshot& settings) const;
    void applyPendingReconfiguration();
    void completeFrame(uint32_t frameIndex);
    void retireResources(
        RenderResourceSet resources,
        uint32_t pendingFrameMask);
    void destroyCompletedRetirements();
    [[nodiscard]] uint32_t pendingFrameMask() const;
    [[nodiscard]] uint32_t pendingFrameMaskForGeneration(
        uint64_t generation) const;
    void createFrameResources();
    void initializeDebugUi();
    void finishDebugUiFrame();
    void shutdownDebugUi();
    void registerGameViewportTexture(RenderResourceSet& resources);
    void releaseGameViewportTexture(RenderResourceSet& resources);
    // Takes the catalog from the task discovering it, waiting if it has not
    // finished, and returns its texture count. Construction calls this from
    // one thread at a time: from device selection, when a GPU's limits make
    // the count matter, and from the startup task that builds model
    // resources, which begins only after the device exists.
    std::size_t joinTextureCatalog();
    // In microseconds.
    struct StartupTimes {
        std::int64_t shadowResources = 0;
        std::int64_t uiResources = 0;
        std::int64_t textureCatalogWait = 0;
        std::int64_t modelResources = 0;
    };
    [[nodiscard]] StartupTimes createStartupResources(
        const AssetManifest& manifest, const FontAtlas& uiFont, AssetLoadingBudget assetLoadingBudget);
    void logRenderConfiguration() const;
    void reportFatalFailure(VulkanFailure failure) noexcept;
    [[nodiscard]] VkSampleCountFlagBits sampleCountForMode(AntiAliasingMode mode) const;
    [[nodiscard]] uint32_t sampleCountValue() const;

    SDL_Window* window_ = nullptr;
    std::filesystem::path assetRoot_;
    RuntimeTextureCatalog runtimeTextureCatalog_;
    // Declared after the catalog so exception unwinding joins discovery before
    // destroying the catalog or asset root its worker and join callback use.
    std::future<RuntimeTextureCatalog> catalogStartup_;
    VulkanDeviceContext deviceContext_;
    VulkanPipelineCache pipelineCache_;
    VulkanGpuProfiler gpuProfiler_;
    VulkanOcclusionQueries occlusionQueries_;

    VkFormat depthFormat_ = VK_FORMAT_D32_SFLOAT;
    VkFormat shadowFormat_ = VK_FORMAT_D32_SFLOAT;
    VulkanColorTarget cloudLightMap_;
    VulkanWeatherResources weather_;
    VulkanThumbnailPass thumbnailPass_;
    VulkanUiResources uiResources_;

    VulkanModelResources modelResources_;
    GroundChunkGeometryCache groundChunkGeometryCache_;
    VulkanGroundChunkCache groundChunkGpuCache_;
    VulkanSceneRecorder sceneRecorder_;
    RendererReconfigurationQueue reconfigurationQueue_;
    RenderResourceSet activeResources_;
    std::vector<RetiredRenderResources> retiredResources_;
    SubmittedFrame lastSubmittedFrame_;

    static constexpr uint32_t maxFramesInFlight_ = 2;
    static constexpr uint32_t viewportTextureCapacity_ = maxFramesInFlight_ + 2;
    // The skinning palette and the draw-instance buffer are sized for a fixed
    // number of frame slots and indexed by the frame this renderer is on, so
    // the two counts are one number wearing two names. Raising this alone
    // would not fail to build; it would throw out of beginAnimationFrame on
    // the first frame that used the new slot.
    static_assert(
        maxFramesInFlight_ == gpuSkinningFrameCount,
        "VulkanRenderer frame slots must match the GPU skinning frame count");
    static constexpr uint32_t preparedFrameSlotCount_ = 2;
    std::array<FrameResources, maxFramesInFlight_> frames_ {};
    FrameResourceTracker frameResourceTracker_ {
        maxFramesInFlight_ };
    ReusableScratchPool<PreparedFrameScratch, preparedFrameSlotCount_>
        preparedFrameScratch_;
    RenderAssetRequirements frameAssetRequirements_;
    RenderAssetRequirements previewAssetRequirements_;
    RenderAssetRequirements makerThumbnailRequirements_;
    [[nodiscard]] RenderTexture makerThumbnail(
        std::optional<RenderTexture>& entry, std::string_view name, const std::string& path);
    std::array<std::optional<RenderTexture>, tileTypeCount> makerTileThumbnails_ {};
    std::array<std::optional<RenderTexture>, groundBodySets.size()> makerRockThumbnails_ {};
    // Kept separate from asset loading: frame preparation waits for this
    // worker every frame and must not sit behind texture/model jobs.
    TaskSystem framePreparationTasks_ { 1 };
    IsoScenePreparer scenePreparer_;
    IsoScenePreparer previewScenePreparer_;
    FrameDescriptorSync descriptorSync_ { maxFramesInFlight_ };
    uint32_t currentFrame_ = 0;
    uint64_t nextPreparedFrameGeneration_ = 1;
    VkSampleCountFlagBits activeSampleCount_ = VK_SAMPLE_COUNT_1_BIT;
    float wireframeLineWidth_ = 1.0f;
    bool modelBackfaceCulling_ = true;
    uint64_t activeResourceGeneration_ = 1;
    bool swapchainRecreationRequested_ = false;
    std::optional<VulkanFailure> fatalFailure_;
    PresentationPolicy presentationPolicy_ {};
    RenderStats lastStats_ {};
    uint64_t submittedApplicationFrameId_ = 0;
    bool lastCpuFrameCompleted_ = false;
    bool assetPublishedInLastFrame_ = false;
#if SOKOBAN_ENABLE_DEBUG_UI
    mutable std::optional<RenderStats> debugStats_;
    mutable MemoryStatsSample debugMemoryStats_ {};
    mutable std::chrono::steady_clock::time_point debugMemorySampleDue_ {};
    mutable uint64_t debugMemorySampleIndex_ = 0;
#endif
    FrameTimeTelemetry scenePreparationTimeTelemetry_ {};
    FrameTimeTelemetry cpuFrameTimeTelemetry_ {};
    FrameTimeTelemetry assetSchedulingTimeTelemetry_ {};
    FrameTimeTelemetry frameFenceWaitTimeTelemetry_ {};
    FrameTimeTelemetry assetMaintenanceTimeTelemetry_ {};
    FrameTimeTelemetry imageAcquisitionTimeTelemetry_ {};
    FrameTimeTelemetry commandRecordingTimeTelemetry_ {};
    FrameTimeTelemetry submitPresentTimeTelemetry_ {};
    // Recorded only for frames that actually publish an asset, so the
    // startup/upload cost remains visible after the steady-state window.
    FrameTimeTelemetry assetPublicationEventTimeTelemetry_ {};
    uint64_t assetPublications_ = 0;
    uint64_t assetPublicationFrames_ = 0;
    VulkanModelResources::PublicationLimits assetPublicationLimits_ {};
    // One stretch of frames during which something was still loading. Two
    // are followed: what the presented frame was missing, which is what a
    // player sees, and all queued work including warming and prefetches.
    struct AssetStreamingEpisode {
        std::chrono::steady_clock::time_point started {};
        uint64_t startFrame = 0;
        uint64_t startPublications = 0;
        uint32_t peakAssets = 0;
        bool active = false;
    };
    AssetStreamingEpisode visibleAssetStreaming_ {};
    AssetStreamingEpisode queuedAssetStreaming_ {};
    uint64_t drawnFrames_ = 0;
    bool parallelScenePreparationEnabled_ = true;
    bool pointShadowOptimizationsEnabled_ = true;
    bool recorderScratchReuseEnabled_ = true;
    bool showFailureDialogs_ = true;
    bool waterCellCacheEnabled_ = true;
    uint64_t nextStatsFrameIndex_ = 1;
    std::optional<GameViewportDisplay> gameViewportDisplay_;
    uint64_t pipelineRebuilds_ = 0;
    std::string shaderReloadError_;
    uint64_t swapchainRecreations_ = 0;
    uint64_t swapchainRecreationDeferrals_ = 0;
    uint64_t renderResourceReconfigurations_ = 0;
    uint64_t presentQueueRetirementWaits_ = 0;
};

} // namespace sokoban
