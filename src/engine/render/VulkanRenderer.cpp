#include "engine/render/VulkanRenderer.hpp"

#include "engine/Log.hpp"
#include "engine/Profiler.hpp"
#include "engine/Stopwatch.hpp"
#include "engine/TileThumbnailBake.hpp"
#include "engine/TileThumbnailPaths.hpp"
#include "engine/TileTypes.hpp"
#include "engine/render/ImageData.hpp"
#include "engine/render/DrawInstanceBudget.hpp"
#include "engine/render/GroundRimGeometry.hpp"
#include "engine/render/VulkanDebugUtils.hpp"
#include "engine/render/VulkanDeviceSelection.hpp"
#include "engine/render/VulkanFrameCapture.hpp"
#include "engine/render/VulkanResourceUtils.hpp"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

#ifdef SOKOBAN_ENABLE_TEST_HOOKS
#include <atomic>
#endif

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

#ifdef SOKOBAN_ENABLE_TEST_HOOKS
std::atomic_bool failNextSwapchainAcquisition = false;
#endif

// Resolve one recipe for all ground caps and bodies. Waiting for the complete
// participating cohort avoids mismatched bevel heights at shared tile edges.
// Recheck after asset maintenance, when publication or eviction can change it.
bool resolveGroundRims(RenderFrameData& frame, const VulkanModelResources& models,
    uint32_t frameIndex, bool allowRims = true)
{
    const float width = frame.requestedGroundRimWidth;
    const float depth = frame.requestedGroundRimDepth;
    bool supported = allowRims &&
        groundRimProfileValid({ .width = width, .depth = depth });
    if (supported) {
        for (const auto& tile : frame.tiles) {
            if (tile.groundGeometryEligible &&
                (!models.modelReady(tile.model) ||
                    !models.meshForTile(tile, frameIndex).groundGeometryVariant)) {
                supported = false;
                break;
            }
        }
    }
    bool changed = false;
    for (auto& tile : frame.tiles) {
        const bool boundary = tile.groundGeometryEligible &&
            (tile.groundRimSides != 0 || tile.groundRimConcaveCorners != 0);
        const float resolvedWidth = supported && boundary ? width : 0.0f;
        const float resolvedDepth = supported && boundary ? depth : 0.0f;
        changed |= tile.groundRimWidth != resolvedWidth || tile.groundRimDepth != resolvedDepth;
        tile.groundRimWidth = resolvedWidth;
        tile.groundRimDepth = resolvedDepth;
    }
    return changed;
}

template <typename BackgroundFn, typename ForegroundFn>
void runConcurrently(
    TaskSystem& tasks,
    BackgroundFn background,
    ForegroundFn foreground)
{
    // parallelFor reuses its bounded coordination slot; enqueue/future builds
    // an owning task and shared completion state on every preview frame.
    tasks.parallelFor(2, 1, [&](std::size_t begin, std::size_t end) {
        for (std::size_t index = begin; index < end; ++index) {
            if (index == 0) background();
            else foreground();
        }
    });
}

} // namespace

SwapchainPresentSemaphores::SwapchainPresentSemaphores(
    VkDevice device,
    uint32_t imageCount)
    : device_(device)
{
    const VkSemaphoreCreateInfo semaphoreInfo {
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
    };
    semaphores_.reserve(imageCount);
    try {
        for (uint32_t index = 0; index < imageCount; ++index) {
            VkSemaphore semaphore = VK_NULL_HANDLE;
            vkCheck(
                vkCreateSemaphore(
                    device_, &semaphoreInfo, nullptr, &semaphore),
                "vkCreateSemaphore render finished failed");
            semaphores_.push_back(semaphore);
            vulkanDebug::setObjectName(
                device_,
                VK_OBJECT_TYPE_SEMAPHORE,
                semaphore,
                "Swapchain image " + std::to_string(index) +
                    " render finished");
        }
    } catch (...) {
        destroy();
        throw;
    }
}

SwapchainPresentSemaphores::~SwapchainPresentSemaphores()
{
    destroy();
}

SwapchainPresentSemaphores::SwapchainPresentSemaphores(
    SwapchainPresentSemaphores&& other) noexcept
    : device_(other.device_)
    , semaphores_(std::move(other.semaphores_))
{
    other.device_ = VK_NULL_HANDLE;
    other.semaphores_.clear();
}

SwapchainPresentSemaphores& SwapchainPresentSemaphores::operator=(
    SwapchainPresentSemaphores&& other) noexcept
{
    if (this != &other) {
        destroy();
        device_ = other.device_;
        semaphores_ = std::move(other.semaphores_);
        other.device_ = VK_NULL_HANDLE;
        other.semaphores_.clear();
    }
    return *this;
}

VkSemaphore SwapchainPresentSemaphores::forImage(uint32_t imageIndex) const
{
    // The caller only ever passes an index vkAcquireNextImageKHR produced for
    // the swapchain this set was sized from, so an out-of-range index is a
    // programming error rather than a runtime condition.
    if (imageIndex >= semaphores_.size()) {
        throw std::runtime_error(
            "Swapchain image index has no render-finished semaphore");
    }
    return semaphores_[imageIndex];
}

void SwapchainPresentSemaphores::destroy() noexcept
{
    if (device_) {
        for (VkSemaphore semaphore : semaphores_) {
            if (semaphore) {
                vkDestroySemaphore(device_, semaphore, nullptr);
            }
        }
    }
    semaphores_.clear();
    device_ = VK_NULL_HANDLE;
}

VulkanRenderer::VulkanRenderer(
    SDL_Window* window,
    std::filesystem::path assetRoot,
    std::filesystem::path pipelineCachePath,
    const AssetManifest& manifest,
    const FontAtlas& uiFont,
    AntiAliasingMode antiAliasingMode,
    int renderScalePercent,
    PresentationPolicy presentationPolicy,
    AssetLoadingBudget assetLoadingBudget,
    bool parallelScenePreparationEnabled,
    bool pointShadowOptimizationsEnabled,
    bool recorderScratchReuseEnabled,
    bool showFailureDialogs,
    bool waterCellCacheEnabled,
    std::future<RuntimeTextureCatalog> textureCatalogStartup,
    std::future<std::unique_ptr<VulkanInstance>> instanceStartup,
    GraphicsQuality shadowQuality)
    : window_(window)
    , assetRoot_(std::move(assetRoot))
    , catalogStartup_(textureCatalogStartup.valid()
          ? std::move(textureCatalogStartup)
          : std::async(std::launch::async, [this, &manifest] {
                return collectTimedRuntimeTextureCatalog(assetRoot_, manifest);
            }))
    , deviceContext_(window, [this] {
          // Asked only when a candidate GPU's own limits could reject the
          // content. Otherwise the scan keeps running through device,
          // swapchain and UI setup, and the startup task below joins it.
          return joinTextureCatalog();
      }, std::move(instanceStartup))
    , reconfigurationQueue_({
          .antiAliasing = antiAliasingMode,
          .renderScalePercent = renderScalePercent,
          .shadowMaps = config::shadowMapSizesFor(shadowQuality),
          .wireframe = false,
      })
    , presentationPolicy_(presentationPolicy)
    , assetPublicationLimits_ {
          .maxPublications = assetLoadingBudget.maxPublicationsPerFrame,
          .visibleTime = std::chrono::microseconds(
              assetLoadingBudget.visiblePublicationMicroseconds),
          .backgroundTime = std::chrono::microseconds(
              assetLoadingBudget.backgroundPublicationMicroseconds),
      }
    , parallelScenePreparationEnabled_(parallelScenePreparationEnabled)
    , pointShadowOptimizationsEnabled_(pointShadowOptimizationsEnabled)
    , recorderScratchReuseEnabled_(recorderScratchReuseEnabled)
    , showFailureDialogs_(showFailureDialogs)
    , waterCellCacheEnabled_(waterCellCacheEnabled)
{
    PhaseStopwatch stopwatch;
    scenePreparer_.setPointShadowRangeCulling(
        pointShadowOptimizationsEnabled_);
    previewScenePreparer_.setPointShadowRangeCulling(
        pointShadowOptimizationsEnabled_);
    sceneRecorder_.setPointShadowCacheEnabled(
        pointShadowOptimizationsEnabled_);
    sceneRecorder_.setScratchReuseEnabled(recorderScratchReuseEnabled_);
    sceneRecorder_.setDebugLabelFont(uiFont);
    depthFormat_ = deviceContext_.sceneDepthFormat();
    pipelineCache_.create(
        deviceContext_.device(),
        deviceContext_.physicalDeviceProperties(),
        std::move(pipelineCachePath));
    const auto pipelineCacheMicroseconds = stopwatch.lap();
    wireframeLineWidth_ = std::clamp(
        wireframeLineWidth_,
        1.0f,
        deviceContext_.wireframeLineWidthRange()[1]);
    // The default MSAA mode is a request; drop to what the device supports.
    activeSampleCount_ = sampleCountForMode(antiAliasingMode);
    StartupTimes startup;
    std::future<void> startupPrerequisites = std::async(
        std::launch::async,
        [this, &manifest, &uiFont, assetLoadingBudget, &startup] {
            startup = createStartupResources(manifest, uiFont, assetLoadingBudget);
        });
    activeResources_ = createRenderResources(
        reconfigurationQueue_.active(), &startupPrerequisites);
    const auto renderResourcesMicroseconds = stopwatch.lap();
    descriptorSync_.markAllUpdated();
    logRenderConfiguration();
    if (deviceContext_.graphicsTimestampsSupported()) {
        gpuProfiler_.create(
            deviceContext_.device(),
            deviceContext_.timestampPeriodNanoseconds(),
            deviceContext_.graphicsTimestampValidBits(),
            maxFramesInFlight_);
    }
    if (deviceContext_.preciseOcclusionQueriesSupported()) {
        occlusionQueries_.create(deviceContext_.device(), maxFramesInFlight_);
    }
    const auto gpuProfilerMicroseconds = stopwatch.lap();
    createFrameResources();
    groundChunkGpuCache_.create(deviceContext_.memoryAllocator(), deviceContext_.device(),
        deviceContext_.commandPool(), deviceContext_.graphicsQueue());
    const auto frameResourcesMicroseconds = stopwatch.lap();
    initializeDebugUi();
    const auto debugUiMicroseconds = stopwatch.lap();
    log::info(log::Category::Rendering)
        << "Renderer startup phases (us): pipeline-cache="
        << pipelineCacheMicroseconds
        << " shadow-resources=" << startup.shadowResources
        << " ui-resources=" << startup.uiResources
        << " texture-catalog-wait=" << startup.textureCatalogWait
        << " model-resources=" << startup.modelResources
        << " render-resources=" << renderResourcesMicroseconds
        << " gpu-profiler=" << gpuProfilerMicroseconds
        << " frame-resources=" << frameResourcesMicroseconds
        << " debug-ui=" << debugUiMicroseconds
        << " total=" << stopwatch.total();
}

VulkanRenderer::StartupTimes VulkanRenderer::createStartupResources(
    const AssetManifest& manifest, const FontAtlas& uiFont, AssetLoadingBudget assetLoadingBudget)
{
    StartupTimes times;
    PhaseStopwatch stopwatch;
    cloudLightMap_.create(
        deviceContext_.memoryAllocator(),
        deviceContext_.device(),
        cloudLightMapFormat,
        cloudLightMapExtent,
        "Cloud light map");
    weather_.create(
        deviceContext_.memoryAllocator(),
        deviceContext_.device(),
        deviceContext_.commandPool(),
        deviceContext_.graphicsQueue(),
        shadowFormat_);
    times.shadowResources = stopwatch.lap();
    uiResources_.create(
        deviceContext_.memoryAllocator(),
        deviceContext_.device(),
        deviceContext_.commandPool(),
        deviceContext_.graphicsQueue(),
        uiFont);
    times.uiResources = stopwatch.lap();
    // Model resources are the first thing to need the catalog, and this task
    // reaches them last, which gives the scan the longest run. Device
    // selection has usually not waited for the count, so the content is
    // admitted here.
    deviceContext_.admitTextureDescriptorRequirement(joinTextureCatalog());
    times.textureCatalogWait = stopwatch.lap();
    modelResources_.create(
        deviceContext_.physicalDevice(),
        deviceContext_.memoryAllocator(),
        deviceContext_.device(),
        deviceContext_.commandPool(),
        deviceContext_.graphicsQueue(),
        assetRoot_, manifest, runtimeTextureCatalog_,
        deviceContext_.textureDescriptorCapacity(),
        deviceContext_.maxSamplerAnisotropy(),
        assetLoadingBudget);
    times.modelResources = stopwatch.lap();
    return times;
}

std::size_t VulkanRenderer::joinTextureCatalog()
{
    if (catalogStartup_.valid()) {
        runtimeTextureCatalog_ = catalogStartup_.get();
    }
    return runtimeTextureCatalog_.textures().size();
}

VulkanRenderer::~VulkanRenderer()
{
    deviceContext_.waitIdle();
    pipelineCache_.persist();

    shutdownDebugUi();

    for (auto& frame : frames_) {
        if (frame.imageAvailable) {
            vkDestroySemaphore(
                deviceContext_.device(),
                frame.imageAvailable,
                nullptr);
        }
        if (frame.inFlight) {
            vkDestroyFence(
                deviceContext_.device(),
                frame.inFlight,
                nullptr);
        }
    }

    lastSubmittedFrame_ = {};
    retiredResources_.clear();
    activeResources_ = {};
    groundChunkGpuCache_.destroy();
    modelResources_.destroy();
    uiResources_.destroy();

    cloudLightMap_.destroy();
    weather_.destroy();
    gpuProfiler_.destroy();
    occlusionQueries_.destroy();
    pipelineCache_.destroy();
}

VulkanRenderer::PreparedFrame VulkanRenderer::prepareFrame(
    RenderFrameData frameData,
    std::optional<RenderFrameData> previewFrameData)
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Prepare frame");
    std::shared_ptr<PreparedFrameScratch> scratch = preparedFrameScratch_.acquire();
    {
        const ScopedFrameTimer timer(scenePreparationTimeTelemetry_);
        scratch->frameData = std::move(frameData);
        scratch->previewFrameData = std::move(previewFrameData);
        scratch->generation = nextPreparedFrameGeneration_++;
        scratch->groundRimBudgetFallback = false;
        // Decided before anything looks for what the lights can see.
        if (RenderFrameData::Lighting& lighting = scratch->frameData.lighting; !lighting.shadows.pointLights) {
            for (RenderFrameData::PointLight& light : lighting.pointLights) light.castsShadows = false;
        }
        prepareScenes(*scratch);
        applyGroundRimBudgetFallback(*scratch, 0);
    }

    const IsoRenderLayout& layout = scratch->scene.isoLayout;
    PreparedFrame frame;
    frame.boardWidth = scratch->frameData.boardWidth;
    frame.boardHeight = scratch->frameData.boardHeight;
    frame.cameraPosition = layout.cameraPosition;
    frame.cameraForward = layout.cameraForward;
    frame.cameraRight = layout.cameraRight;
    frame.cameraVerticalFovDegrees = radiansToDegrees(
        2.0f * std::atan(1.0f / std::max(layout.focalLength * layout.fitScale, 0.001f)));
    frame.cameraValid = scratch->frameData.viewMode == RenderViewMode::Isometric3D &&
        lengthSquared(frame.cameraForward) > normalizeEpsilonSquared;
    frame.generation = scratch->generation;
    frame.scratch = std::move(scratch);
    return frame;
}

void VulkanRenderer::prepareScenes(PreparedFrameScratch& prepared)
{
    std::optional<RenderFrameData>& previewFrame = prepared.previewFrameData;
    const uint32_t pendingFrames = pendingFrameMask();
    modelResources_.bindPaintedGroundMasks(prepared.frameData, pendingFrames);
    if (previewFrame) {
        modelResources_.bindPaintedGroundMasks(*previewFrame, pendingFrames);
    }
    modelResources_.retireUnusedGroundMasks(pendingFrames);
    resolveGroundRims(prepared.frameData, modelResources_, currentFrame_);
    resolveGroundChunks(prepared.frameData);
    if (!previewFrame) {
        prepared.previewScene.reset();
        // With one scene, overlap its independent shadow/particle lists with
        // ordered main-scene projection, culling, and sorting.
        prepareMainScene(prepared,
            parallelScenePreparationEnabled_ ? &framePreparationTasks_ : nullptr);
        return;
    }
    resolveGroundRims(*previewFrame, modelResources_, currentFrame_);
    if (!prepared.previewScene) {
        prepared.previewScene.emplace();
    }
    if (parallelScenePreparationEnabled_) {
        // Whole-scene preparation is the coarsest useful split. The main and
        // preview preparers own separate retained caches and write separate
        // frame-scratch subobjects, so no ordering or cache synchronization is
        // required between them.
        runConcurrently(
            framePreparationTasks_,
            [&] { preparePreviewScene(prepared); },
            [&] { prepareMainScene(prepared); });
    } else {
        prepareMainScene(prepared);
        preparePreviewScene(prepared);
    }
}

void VulkanRenderer::prepareMainScene(PreparedFrameScratch& prepared, TaskSystem* tasks)
{
    scenePreparer_.prepare(prepared.frameData,
        toVec2(activeResources_.swapchain->renderExtent()), prepared.scene, tasks);
}

void VulkanRenderer::preparePreviewScene(PreparedFrameScratch& prepared)
{
    previewScenePreparer_.prepare(*prepared.previewFrameData,
        toVec2(activeResources_.swapchain->renderExtent()) * VulkanSceneRecorder::previewScale,
        *prepared.previewScene);
}

bool VulkanRenderer::resolveGroundChunks(RenderFrameData& frame, bool publish)
{
    const auto previous = frame.groundChunks;
    const bool wasReady = frame.groundChunksReady;
    bool allowed = frame.groundChunksRequested && frame.viewMode == RenderViewMode::Isometric3D;
    for (std::size_t i = 0; i < frame.lighting.pointLightCount &&
            i < RenderFrameData::pointLightCapacity; ++i) {
        const auto& light = frame.lighting.pointLights[i];
        if (light.castsShadows && light.intensity > 0 && light.range > 0) allowed = false;
    }
    frame.groundChunks = allowed ? groundChunkGeometryCache_.update(frame.tiles,
        frame.processedGroundArtifact.get(), frame.groundChunkMeshoptimizer) : nullptr;
    frame.groundChunksReady = publish
        ? groundChunkGpuCache_.update(frame.groundChunks, pendingFrameMask())
        : groundChunkGpuCache_.readyFor(frame.groundChunks.get());
    return previous != frame.groundChunks || wasReady != frame.groundChunksReady;
}

void VulkanRenderer::applyGroundRimBudgetFallback(
    PreparedFrameScratch& prepared, std::size_t uiDrawCount)
{
    if (prepared.groundRimBudgetFallback ||
        groundRimDrawInstanceBudgetFits(
            ordinarySceneDrawInstanceReserve(prepared.frameData, prepared.scene),
            prepared.previewFrameData && prepared.previewScene
                ? ordinarySceneDrawInstanceReserve(
                    *prepared.previewFrameData, *prepared.previewScene) : 0,
            uiDrawCount, drawInstanceDiscardSlot)) {
        return;
    }
    // Preserve the existing draw buffer and flat-ground capacity. Subdivided
    // caps must never make an otherwise drawable view lose tiles or UI.
    const bool mainChanged = resolveGroundRims(
        prepared.frameData, modelResources_, currentFrame_, false);
    const bool previewChanged = prepared.previewFrameData && resolveGroundRims(
        *prepared.previewFrameData, modelResources_, currentFrame_, false);
    if (!mainChanged && !previewChanged) return;
    prepared.groundRimBudgetFallback = true;
    if (mainChanged) {
        // Keep the requested immutable generation while this frame uses flat
        // caps. Replacing its key with fallback geometry would restart the rim
        // upload every frame on views too large for individual rim cap draws.
        prepared.frameData.groundChunksReady = false;
        prepareMainScene(prepared);
    }
    if (previewChanged) {
        preparePreviewScene(prepared);
    }
}

VulkanRenderer::PreparedFrameScratch&
VulkanRenderer::resolvePreparedFrame(const PreparedFrame& frame) const
{
    if (!frame.scratch || frame.generation == 0) {
        throw std::logic_error("Prepared frame was never initialized");
    }
    if (frame.scratch->generation != frame.generation) {
        throw std::logic_error(
            "Prepared frame scratch changed while it was leased");
    }
    return *frame.scratch;
}

// Between the fence wait and image acquisition: retire what the completed
// frame owned, publish whatever finished loading, and bring the descriptor
// heap up to date if that changed it. Nothing here touches the swapchain.
void VulkanRenderer::runAssetMaintenance(const PreparedFrameScratch& prepared)
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Asset maintenance");
    const ScopedFrameTimer timer(assetMaintenanceTimeTelemetry_);
    completeFrame(currentFrame_);
    gpuProfiler_.collectCompletedFrame(currentFrame_);
    modelResources_.retireCompletedUploads();
    const auto assetPublicationStart = std::chrono::steady_clock::now();
    const VulkanModelResources::PublicationResult publication =
        modelResources_.publishReadyAssets(
            assetPublicationLimits_, pendingFrameMask());
    assetPublishedInLastFrame_ = publication.publications != 0;
    if (assetPublishedInLastFrame_) {
        assetPublicationEventTimeTelemetry_.record(
            elapsedMilliseconds(assetPublicationStart));
        assetPublications_ += publication.publications;
        ++assetPublicationFrames_;
    }
    if (publication.descriptorsChanged) {
        descriptorSync_.resourcesChanged();
    }
    if (descriptorSync_.needsUpdate(currentFrame_)) {
        activeResources_.sceneDescriptors->update(
            currentFrame_,
            descriptorResources(activeResources_));
        descriptorSync_.markUpdated(currentFrame_);
    }
    modelResources_.beginAnimationFrame(currentFrame_);
    modelResources_.updateAnimations(prepared.frameData, currentFrame_);
    if (prepared.previewFrameData) {
        modelResources_.updateAnimations(
            *prepared.previewFrameData, currentFrame_);
    }
}

// Streaming used to be invisible in the log: startup phases were timed, and
// then the world filled in over an unrecorded number of frames. Each stretch
// now reports its own length when it ends, so a change to the loading budgets
// can be judged from a normal run on the machine that matters.
void VulkanRenderer::trackAssetStreaming(
    const VulkanModelResources::LoadingStats& stats)
{
    ++drawnFrames_;
    const auto follow = [this](
                            AssetStreamingEpisode& episode,
                            uint32_t pending,
                            uint32_t assets,
                            const char* label) {
        if (pending != 0) {
            if (!episode.active) {
                episode = {
                    .started = std::chrono::steady_clock::now(),
                    .startFrame = drawnFrames_,
                    .startPublications = assetPublications_,
                    .active = true,
                };
            }
            episode.peakAssets = std::max(episode.peakAssets, assets);
            return;
        }
        if (!episode.active) {
            return;
        }
        episode.active = false;
        log::info(log::Category::Assets)
            << label << ": " << episode.peakAssets << " assets, "
            << assetPublications_ - episode.startPublications
            << " publications, "
            << drawnFrames_ - episode.startFrame << " frames, "
            << microsecondsSince(episode.started) / 1000
            << " ms";
    };
    follow(
        visibleAssetStreaming_,
        stats.visiblePendingAssets,
        stats.visibleRequestedAssets,
        "Visible assets ready");
    // A submitted upload is as good as resident, so the queue counts as
    // drained once nothing is waiting to decode or publish.
    const uint32_t queued =
        stats.modelStages.queued + stats.modelStages.decoding +
        stats.modelStages.cpuReady + stats.textureStages.queued +
        stats.textureStages.decoding + stats.textureStages.cpuReady +
        stats.animationStages.queued + stats.animationStages.decoding +
        stats.animationStages.cpuReady;
    follow(
        queuedAssetStreaming_,
        queued,
        stats.requestedAssets,
        "Asset queue drained");
}

// The submit and the present, with the two semaphores that order them, and
// the telemetry that times the pair.
//
// The signal semaphore is per swapchain image rather than per frame slot,
// which is the subtlety this keeps in one place: the present that consumes it
// is bound to the image, and nothing here proves an earlier present on a
// different image has stopped waiting.
void VulkanRenderer::submitAndPresent(
    const FrameResources& frame, uint32_t imageIndex, uint64_t applicationFrameId)
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Submit and present");
    VkSemaphoreSubmitInfo waitSemaphore {
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
        .semaphore = frame.imageAvailable,
        // The shipping path first writes the acquired image during the
        // upscale blit, while the developer workspace first uses it as a
        // colour attachment. Gate both possible first accesses.
        .stageMask = VK_PIPELINE_STAGE_2_TRANSFER_BIT |
            VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
    };

    VkCommandBufferSubmitInfo commandBuffer {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
        .commandBuffer = frame.commandBuffer,
    };

    const VkSemaphore renderFinished =
        activeResources_.presentSemaphores.forImage(imageIndex);

    VkSemaphoreSubmitInfo signalSemaphore {
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
        .semaphore = renderFinished,
        // Every stage, not only the graphics ones: the shipping path also
        // writes the swapchain image with a blit, which is a transfer.
        .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
    };

    VkSubmitInfo2 submit {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .waitSemaphoreInfoCount = 1,
        .pWaitSemaphoreInfos = &waitSemaphore,
        .commandBufferInfoCount = 1,
        .pCommandBufferInfos = &commandBuffer,
        .signalSemaphoreInfoCount = 1,
        .pSignalSemaphoreInfos = &signalSemaphore,
    };

    const ScopedFrameTimer timer(submitPresentTimeTelemetry_);
    vkCheck(
        vkQueueSubmit2(
            deviceContext_.graphicsQueue(),
            1,
            &submit,
            frame.inFlight),
        "vkQueueSubmit2 failed");
    frameResourceTracker_.markSubmitted(
        currentFrame_, activeResourceGeneration_);
    gpuProfiler_.markSubmitted(currentFrame_, applicationFrameId);
    submittedApplicationFrameId_ = applicationFrameId;
    if (lastSubmittedFrame_.swapchain != activeResources_.swapchain) {
        lastSubmittedFrame_.swapchain = activeResources_.swapchain;
    }
    lastSubmittedFrame_.displayLayout = activeResources_.swapchain->displayColorLayout();

    const VkResult presented = activeResources_.swapchain->present(
        deviceContext_.presentQueue(),
        renderFinished,
        imageIndex);
    if (presented == VK_ERROR_OUT_OF_DATE_KHR || presented == VK_SUBOPTIMAL_KHR) {
        swapchainRecreationRequested_ = true;
    } else {
        vkCheck(presented, "vkQueuePresentKHR failed");
    }
}

void VulkanRenderer::drawFrame(
    const PreparedFrame& preparedFrame,
    const UiDrawData& uiDrawData,
    bool developerWorkspaceVisible,
    uint64_t applicationFrameId)
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Draw frame");
    if (fatalFailure_) {
        return;
    }
    lastCpuFrameCompleted_ = false;
    try {
        drawPreparedFrame(resolvePreparedFrame(preparedFrame),
            uiDrawData, developerWorkspaceVisible, applicationFrameId);
    } catch (const VulkanError& error) {
        const std::optional<VulkanFailure> failure = vulkanFailureForResult(error.result());
        if (!failure) {
            throw;
        }
        reportFatalFailure(*failure);
    }
}

void VulkanRenderer::drawPreparedFrame(
    PreparedFrameScratch& prepared,
    const UiDrawData& uiDrawData,
    bool developerWorkspaceVisible,
    uint64_t applicationFrameId)
{
    const auto cpuFrameStart = std::chrono::steady_clock::now();
    requestFrameAssets(prepared, uiDrawData);
    // Finish the ImGui frame even when swapchain acquisition is out of date
    // and this render frame has to be skipped during a window-mode change.
    finishDebugUiFrame();

    FrameResources& frame = frames_[currentFrame_];
    {
        SOKOBAN_PROFILE_SCOPE("Renderer.Wait frame fence");
        const ScopedFrameTimer timer(frameFenceWaitTimeTelemetry_);
        vkCheck(
            vkWaitForFences(
                deviceContext_.device(),
                1,
                &frame.inFlight,
                VK_TRUE,
                UINT64_MAX),
            "vkWaitForFences failed");
    }
    runAssetMaintenance(prepared);
    updateGroundGeometry(prepared, uiDrawData.commands.size());

    const std::optional<uint32_t> imageIndex = acquireSwapchainImage(frame);
    if (!imageIndex) {
        applyPendingReconfiguration();
        return;
    }
    recordFrame(prepared, frame, *imageIndex, uiDrawData, developerWorkspaceVisible);
    addWorkloadStats(lastStats_, prepared);
    submitAndPresent(frame, *imageIndex, applicationFrameId);

    cpuFrameTimeTelemetry_.record(elapsedMilliseconds(cpuFrameStart));
    lastCpuFrameCompleted_ = true;
    lastStats_.assetPublications = assetPublications_;
    lastStats_.assetPublicationFrames = assetPublicationFrames_;
    const VulkanModelResources::LoadingStats loadingStats =
        modelResources_.loadingStats();
    lastStats_.textureUploadSubmissions =
        loadingStats.textureUploadSubmissions;
    lastStats_.textureUploadCompletions =
        loadingStats.textureUploadCompletions;
    lastStats_.textureUploadsInFlight = loadingStats.uploadingTextures;
    trackAssetStreaming(loadingStats);

    currentFrame_ = (currentFrame_ + 1) % maxFramesInFlight_;
    applyPendingReconfiguration();
}

void VulkanRenderer::requestFrameAssets(
    const PreparedFrameScratch& prepared, const UiDrawData& uiDrawData)
{
    const ScopedFrameTimer timer(assetSchedulingTimeTelemetry_);
    renderAssetRequirementsForFrame(prepared.frameData, frameAssetRequirements_);
    if (prepared.previewFrameData) {
        renderAssetRequirementsForFrame(
            *prepared.previewFrameData, previewAssetRequirements_);
        frameAssetRequirements_.merge(previewAssetRequirements_);
    }
    for (const UiDrawCommand& command : uiDrawData.commands) {
        frameAssetRequirements_.requireTexture(command.texture);
    }
    frameAssetRequirements_.merge(makerThumbnailRequirements_);
    makerThumbnailRequirements_.clear();
    ensureAssets(frameAssetRequirements_);
    // Visible requests now have priority. Give their decodes the fence
    // wait too, while keeping publication behind the fence.
    modelResources_.advanceAssetDecoding();
}

// Asset maintenance can publish or evict what the ground caps are made of.
// The scenes that changes are prepared again, so that what is recorded has one
// recipe throughout.
void VulkanRenderer::updateGroundGeometry(
    PreparedFrameScratch& prepared, std::size_t uiDrawCount)
{
    const bool allowRims = !prepared.groundRimBudgetFallback;
    bool mainChanged = resolveGroundRims(
        prepared.frameData, modelResources_, currentFrame_, allowRims);
    if (allowRims) {
        mainChanged |= resolveGroundChunks(prepared.frameData, true);
    } else {
        // Publish the requested generation without applying it to this flat
        // fallback frame. A fresh frame can adopt it once its fence signals.
        groundChunkGpuCache_.update(prepared.frameData.groundChunks, pendingFrameMask());
    }
    if (mainChanged) {
        prepareMainScene(prepared);
    }
    if (prepared.previewFrameData && resolveGroundRims(
            *prepared.previewFrameData, modelResources_, currentFrame_, allowRims)) {
        preparePreviewScene(prepared);
    }
    applyGroundRimBudgetFallback(prepared, uiDrawCount);
}

// Nothing when the swapchain no longer fits its window, and has to be replaced
// before anything can be drawn.
std::optional<uint32_t> VulkanRenderer::acquireSwapchainImage(const FrameResources& frame)
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Acquire swapchain image");
    const ScopedFrameTimer timer(imageAcquisitionTimeTelemetry_);
#ifdef SOKOBAN_ENABLE_TEST_HOOKS
    if (failNextSwapchainAcquisition.exchange(false)) {
        swapchainRecreationRequested_ = true;
        return std::nullopt;
    }
#endif
    uint32_t imageIndex = 0;
    const VkResult acquired = activeResources_.swapchain->acquire(
        frame.imageAvailable, imageIndex);
    if (acquired == VK_ERROR_OUT_OF_DATE_KHR) {
        swapchainRecreationRequested_ = true;
        return std::nullopt;
    }
    if (acquired == VK_SUBOPTIMAL_KHR) {
        swapchainRecreationRequested_ = true;
    } else {
        vkCheck(acquired, "vkAcquireNextImageKHR failed");
    }
    return imageIndex;
}

void VulkanRenderer::recordFrame(
    const PreparedFrameScratch& prepared,
    const FrameResources& frame,
    uint32_t imageIndex,
    const UiDrawData& uiDrawData,
    bool developerWorkspaceVisible)
{
    const ScopedFrameTimer timer(commandRecordingTimeTelemetry_);
    vkCheck(
        vkResetFences(
            deviceContext_.device(), 1, &frame.inFlight),
        "vkResetFences failed");
    vkCheck(vkResetCommandBuffer(frame.commandBuffer, 0), "vkResetCommandBuffer failed");

    if (prepared.previewFrameData.has_value() !=
        prepared.previewScene.has_value()) {
        throw std::logic_error(
            "Prepared preview frame and scene must be published together");
    }
    std::optional<VulkanSceneRecorder::SceneInput> preview;
    if (prepared.previewFrameData) {
        preview.emplace(VulkanSceneRecorder::SceneInput {
            *prepared.previewFrameData, *prepared.previewScene });
    }
    lastStats_ = sceneRecorder_.record(
        {
            .device = deviceContext_.device(),
            .gpuProfiler = gpuProfiler_,
            .occlusionQueries = occlusionQueries_,
            .swapchain = *activeResources_.swapchain,
            .shadowPass = *activeResources_.shadowPass,
            .cloudLightMap = cloudLightMap_,
            .weather = weather_,
            .postTargets = activeResources_.postTargets,
            .waterCellCache = *activeResources_.waterCellCache,
            .sceneDescriptors =
                *activeResources_.sceneDescriptors,
            .pipelines = *activeResources_.pipelines,
            .modelResources = modelResources_,
            .groundChunkResources = groundChunkGpuCache_,
            .uiResources = uiResources_,
        },
        {
            .descriptorFrameIndex = currentFrame_,
            .activeSamples = sampleCountValue(),
            .wireframeEnabled =
                reconfigurationQueue_.active().wireframe,
            .modelBackfaceCulling = modelBackfaceCulling_,
            .wireframeLineWidth = wireframeLineWidth_,
            .statsFrameIndex = nextStatsFrameIndex_++,
            .pipelineRebuilds = pipelineRebuilds_,
            .swapchainRecreations = swapchainRecreations_,
            .swapchainRecreationDeferrals =
                swapchainRecreationDeferrals_,
            .renderResourceReconfigurations =
                renderResourceReconfigurations_,
            .presentQueueRetirementWaits =
                presentQueueRetirementWaits_,
            .retiredRenderResourceSets =
                static_cast<uint32_t>(retiredResources_.size()),
            .rendererReconfigurationPending =
                reconfigurationQueue_
                    .plan(swapchainRecreationRequested_)
                    .has_value(),
            .developerWorkspaceVisible = developerWorkspaceVisible,
        },
        {
            .commandBuffer = frame.commandBuffer,
            .imageIndex = imageIndex,
            .game = { prepared.frameData, prepared.scene },
            .preview = preview,
            .uiDrawData = uiDrawData,
        });
}

void VulkanRenderer::preloadAssets(const RenderAssetRequirements& requirements)
{
    modelResources_.requestAssets(requirements, AssetLoadPriority::Prefetch);
}

void VulkanRenderer::cancelQueuedAssetPrefetches()
{
    modelResources_.cancelQueuedPrefetches();
}

void VulkanRenderer::cancelQueuedBackgroundAssets()
{
    modelResources_.cancelQueuedBackgroundRequests();
}

void VulkanRenderer::ensureAssets(const RenderAssetRequirements& requirements)
{
    modelResources_.requestAssets(requirements, AssetLoadPriority::Visible);
}

void VulkanRenderer::warmAssets(const RenderAssetRequirements& requirements)
{
    modelResources_.requestAssets(requirements, AssetLoadPriority::Upcoming);
}

void VulkanRenderer::waitForAssets(const RenderAssetRequirements& requirements)
{
    // The blocking loader can free a residency victim immediately. Retire
    // every submitted frame first so the live painter can safely use it.
    for (uint32_t index = 0; index < maxFramesInFlight_; ++index) {
        if (!frameResourceTracker_.pending(index)) {
            continue;
        }
        vkCheck(vkWaitForFences(deviceContext_.device(), 1,
                    &frames_[index].inFlight, VK_TRUE, UINT64_MAX),
            "vkWaitForFences", "blocking asset load");
        completeFrame(index);
    }
    modelResources_.retireCompletedUploads();
    try {
        if (modelResources_.waitForAssets(requirements)) {
            descriptorSync_.resourcesChanged();
        }
    } catch (...) {
        // Earlier publications or evictions can succeed before a later
        // required asset fails.
        descriptorSync_.resourcesChanged();
        throw;
    }
}

RenderTexture VulkanRenderer::makerTileThumbnail(TileType tile)
{
    const auto index = static_cast<std::size_t>(tile);
    if (index >= makerTileThumbnails_.size() || !tileThumbnails::shouldBake(tile)) {
        return noTexture;
    }
    return makerThumbnail(makerTileThumbnails_[index], tileTypeName(tile), tileThumbnails::assetPathFor(tile));
}

RenderTexture VulkanRenderer::makerRockThumbnail(GroundBodySet rock)
{
    const auto index = static_cast<std::size_t>(rock);
    if (index >= makerRockThumbnails_.size() || rock == GroundBodySet::Classic) return noTexture;
    return makerThumbnail(makerRockThumbnails_[index], groundBodySetKey(rock), tileThumbnails::assetPathFor(rock));
}

RenderTexture VulkanRenderer::makerThumbnail(
    std::optional<RenderTexture>& entry, std::string_view name, const std::string& path)
{
    if (!entry) {
        entry = modelResources_.registerOptionalTexture({
            .name = std::string(name),
            .path = path,
            .filter = TextureFilter::Linear,
        });
    }
    if (modelResources_.textureReady(*entry)) {
        return *entry;
    }
    makerThumbnailRequirements_.requireTexture(*entry);
    return noTexture;
}

VkExtent2D VulkanRenderer::renderExtent() const
{
    return activeResources_.swapchain
        ? activeResources_.swapchain->renderExtent()
        : VkExtent2D { 0, 0 };
}

VkExtent2D VulkanRenderer::renderedFrameExtent() const
{
    return lastSubmittedFrame_.swapchain
        ? lastSubmittedFrame_.swapchain->renderExtent() : VkExtent2D {};
}

ImageData VulkanRenderer::captureRenderedFrame(std::optional<VkRect2D> region)
{
    const auto& swapchain = lastSubmittedFrame_.swapchain;
    if (!swapchain) {
        throw std::runtime_error("No rendered frame has been submitted for capture");
    }
    const VkExtent2D full = swapchain->renderExtent();
    const VkRect2D rect =
        region.value_or(VkRect2D { .offset = { 0, 0 }, .extent = full });
    if (rect.offset.x < 0 || rect.offset.y < 0 || !rect.extent.width || !rect.extent.height ||
        uint64_t(rect.offset.x) + rect.extent.width > full.width ||
        uint64_t(rect.offset.y) + rect.extent.height > full.height) {
        throw std::invalid_argument("Frame capture region lies outside the scene");
    }
    const VkExtent2D display = swapchain->displayExtent();
    const auto mapX = [&](uint32_t x) { return uint32_t(uint64_t(x) * display.width / full.width); };
    const auto mapY = [&](uint32_t y) { return uint32_t(uint64_t(y) * display.height / full.height); };
    const VkOffset2D offset { static_cast<int32_t>(mapX(static_cast<uint32_t>(rect.offset.x))),
        static_cast<int32_t>(mapY(static_cast<uint32_t>(rect.offset.y))) };
    const VkExtent2D captureExtent {
        mapX(static_cast<uint32_t>(rect.offset.x) + rect.extent.width) - static_cast<uint32_t>(offset.x),
        mapY(static_cast<uint32_t>(rect.offset.y) + rect.extent.height) - static_cast<uint32_t>(offset.y) };

    // Everything submitted must have landed before the copy reads the image.
    vkCheck(vkDeviceWaitIdle(deviceContext_.device()), "vkDeviceWaitIdle", "frame capture");
    return captureImageRegion(
        deviceContext_.memoryAllocator(),
        deviceContext_.device(),
        deviceContext_.commandPool(),
        deviceContext_.graphicsQueue(),
        // The display image, not the scene target: it is tonemapped and in a
        // format PngWriter understands.
        swapchain->displayColorImage(),
        swapchain->colorFormat(),
        // The workspace samples this image; the full-window path blits it.
        // Capture restores whichever layout the last frame actually left.
        lastSubmittedFrame_.displayLayout,
        offset,
        captureExtent,
        rect.extent);
}

void VulkanRenderer::syncManifestTextures()
{
    if (modelResources_.syncManifestTextures()) {
        // Reserved descriptor slots are padded with the fallback texture, so
        // the new slot already has something valid bound; the
        // rewrite is what points it at the real image once it publishes.
        descriptorSync_.resourcesChanged();
    }
}

uint32_t VulkanRenderer::textureDescriptorCapacity() const
{
    return deviceContext_.textureDescriptorCapacity();
}

void VulkanRenderer::syncManifestModels()
{
    (void)modelResources_.syncManifestModels();
}

bool VulkanRenderer::updateTexture(
    RenderTexture texture, const ImageData& image)
{
    const VulkanModelResources::TextureUpdate result =
        modelResources_.updateTexture(texture, image);
    // A same-size repaint reuses the image, view and sampler, so descriptors
    // stay valid. A resize recreates them, and every set pointing at the old
    // view has to be rewritten or the ground samples a destroyed image.
    if (result.descriptorsChanged) {
        descriptorSync_.resourcesChanged();
    }
    return result.updated;
}

void VulkanRenderer::waitIdle() const
{
    deviceContext_.waitIdle();
}

std::string_view VulkanRenderer::fatalFailureMessage() const
{
    return fatalFailure_
        ? vulkanFailureMessage(*fatalFailure_)
        : std::string_view {};
}

void VulkanRenderer::reportFatalFailure(VulkanFailure failure) noexcept
{
    if (fatalFailure_) {
        return;
    }
    fatalFailure_ = failure;
    log::error(log::Category::Rendering)
        << vulkanFailureTitle(failure) << ": "
        << vulkanFailureMessage(failure);
    if (showFailureDialogs_) {
        showVulkanFailureDialog(window_, failure);
    }
}

AntiAliasingMode VulkanRenderer::antiAliasingMode() const
{
    return reconfigurationQueue_.requested().antiAliasing;
}

void VulkanRenderer::setGpuFrameCaptureEnabled(bool enabled)
{
    gpuProfiler_.setFrameCaptureEnabled(enabled);
}

std::span<const GpuFrameSample> VulkanRenderer::completedGpuFrames() const
{
    return gpuProfiler_.completedFrames();
}

std::optional<double> VulkanRenderer::latestGpuFrameMilliseconds() const
{
    return gpuProfiler_.latestFrameMilliseconds();
}

void VulkanRenderer::clearCompletedGpuFrames()
{
    gpuProfiler_.clearCompletedFrames();
}

uint64_t VulkanRenderer::droppedGpuFrameSamples() const
{
    return gpuProfiler_.droppedFrameSamples();
}

void VulkanRenderer::finishGpuFrameCapture()
{
    gpuProfiler_.setFrameCaptureEnabled(false);
    for (uint32_t index = 0; index < frames_.size(); ++index) {
        if (!gpuProfiler_.hasCapturedFrame(index)) {
            continue;
        }
        vkCheck(vkWaitForFences(deviceContext_.device(), 1,
                    &frames_[index].inFlight, VK_TRUE, UINT64_MAX),
            "vkWaitForFences GPU capture completion failed");
        gpuProfiler_.collectCompletedFrame(index);
    }
}

VulkanModelResources::LoadingStats VulkanRenderer::assetLoadingStats() const
{
    return modelResources_.loadingStats();
}

std::string_view VulkanRenderer::physicalDeviceName() const
{
    return deviceContext_.physicalDeviceProperties().deviceName;
}

uint32_t VulkanRenderer::physicalDeviceDriverVersion() const
{
    return deviceContext_.physicalDeviceProperties().driverVersion;
}

uint32_t VulkanRenderer::physicalDeviceApiVersion() const
{
    return deviceContext_.physicalDeviceProperties().apiVersion;
}

const char* VulkanRenderer::physicalDeviceTypeName() const
{
    return vulkanDeviceTypeName(
        deviceContext_.physicalDeviceProperties().deviceType);
}

bool VulkanRenderer::hasDiscreteGpu() const
{
    return deviceContext_.physicalDeviceProperties().deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU;
}

const char* VulkanRenderer::presentModeName() const
{
    switch (activeResources_.swapchain->presentMode()) {
    case VK_PRESENT_MODE_IMMEDIATE_KHR: return "Immediate";
    case VK_PRESENT_MODE_MAILBOX_KHR: return "Mailbox";
    case VK_PRESENT_MODE_FIFO_KHR: return "FIFO";
    case VK_PRESENT_MODE_FIFO_RELAXED_KHR: return "FIFO relaxed";
    default: return "Other";
    }
}

bool VulkanRenderer::wireframeEnabled() const
{
    return reconfigurationQueue_.requested().wireframe;
}

void VulkanRenderer::setWireframeEnabled(bool enabled)
{
    reconfigurationQueue_.requestWireframe(
        enabled && deviceContext_.wireframeSupported());
}

void VulkanRenderer::requestShaderReload()
{
    reconfigurationQueue_.requestShaderReload();
}

uint64_t VulkanRenderer::appliedShaderRevision() const
{
    return reconfigurationQueue_.active().shaderRevision;
}

bool VulkanRenderer::wireframeSupported() const
{
    return deviceContext_.wireframeSupported();
}

bool VulkanRenderer::modelBackfaceCullingEnabled() const
{
    return modelBackfaceCulling_;
}

void VulkanRenderer::setModelBackfaceCullingEnabled(bool enabled)
{
    // Pure dynamic state: no pipeline rebuild, no resource replacement, so
    // this does not go through the reconfiguration queue the way wireframe
    // does. The next recorded frame picks it up.
    modelBackfaceCulling_ = enabled;
}

bool VulkanRenderer::opaqueFrontToBackSortEnabled() const
{
    return scenePreparer_.opaqueFrontToBackSort();
}

void VulkanRenderer::setOpaqueFrontToBackSortEnabled(bool enabled)
{
    // Read by prepareFrame, which runs on whichever thread builds the frame.
    // A torn read is not possible for a bool and the worst case is that one
    // frame sorts the old way, which is exactly what this toggle is for.
    scenePreparer_.setOpaqueFrontToBackSort(enabled);
}

bool VulkanRenderer::frustumCullingEnabled() const
{
    return scenePreparer_.frustumCulling();
}

void VulkanRenderer::setFrustumCullingEnabled(bool enabled)
{
    scenePreparer_.setFrustumCulling(enabled);
    previewScenePreparer_.setFrustumCulling(enabled);
}

bool VulkanRenderer::wideLinesSupported() const
{
    return deviceContext_.wideLinesSupported();
}

float VulkanRenderer::wireframeLineWidth() const
{
    return wireframeLineWidth_;
}

std::array<float, 2> VulkanRenderer::wireframeLineWidthRange() const
{
    return deviceContext_.wireframeLineWidthRange();
}

void VulkanRenderer::setWireframeLineWidth(float lineWidth)
{
    const float maxLineWidth = deviceContext_.wideLinesSupported()
        ? deviceContext_.wireframeLineWidthRange()[1]
        : 1.0f;
    wireframeLineWidth_ = std::clamp(lineWidth, 1.0f, maxLineWidth);
}

void VulkanRenderer::setAntiAliasingMode(AntiAliasingMode mode)
{
    reconfigurationQueue_.requestAntiAliasing(mode);
}

int VulkanRenderer::renderScalePercent() const
{
    return reconfigurationQueue_.requested().renderScalePercent;
}

void VulkanRenderer::setRenderScalePercent(int percent)
{
    reconfigurationQueue_.requestRenderScalePercent(percent);
}

void VulkanRenderer::setShadowQuality(GraphicsQuality quality)
{
    reconfigurationQueue_.requestShadowMaps(config::shadowMapSizesFor(quality));
}

void VulkanRenderer::setPresentationPolicy(PresentationPolicy policy)
{
    if (presentationPolicy_ == policy) {
        return;
    }
    presentationPolicy_ = policy;
    // Present modes are selected only while creating a swapchain. Queue a
    // normal fence-safe replacement instead of mutating a live swapchain.
    swapchainRecreationRequested_ = true;
}

VulkanSceneDescriptors::Resources VulkanRenderer::descriptorResources(
    const RenderResourceSet& resources) const
{
    const auto sampled = [](const VulkanColorTarget& target) {
        return VulkanSceneDescriptors::ImageBinding {
            .sampler = target.sampler(),
            .imageView = target.view(),
        };
    };
    return {
        .shadow = {
            .sampler = resources.shadowPass->sampler(),
            .imageView = resources.shadowPass->imageView(),
            .imageLayout = VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL,
        },
        .pointShadows = {
            .sampler = resources.shadowPass->pointSampler(),
            .imageView = resources.shadowPass->pointImageView(),
            .imageLayout = VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL,
        },
        .sceneColor = {
            .sampler = resources.swapchain->sceneColorSampler(),
            .imageView = resources.swapchain->sceneColorView(),
        },
        .previewSceneColor = {
            .sampler = resources.swapchain->sceneColorSampler(),
            .imageView = resources.swapchain->previewSceneColorView(),
        },
        // The scene target itself, for bloom and the tonemap pass. It is a
        // colour attachment for most of the frame; beginOutput is what puts
        // it in the shader-read layout this binding declares.
        .sceneHdrColor = {
            .sampler = resources.swapchain->sceneColorSampler(),
            .imageView = resources.swapchain->resolvedColorView(),
        },
        .sceneDepth = {
            .sampler = resources.shadowPass->sampler(),
            .imageView = resources.swapchain->sampledDepthView(),
            .imageLayout = VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL,
        },
        .ssao = sampled(resources.postTargets.ambientOcclusion),
        .atmosphere = sampled(resources.postTargets.atmosphere),
        .bloomExtract = sampled(resources.postTargets.bloomExtract),
        .bloom = sampled(resources.postTargets.bloom),
        .uiFont = {
            .sampler = uiResources_.sampler(),
            .imageView = uiResources_.fontImageView(),
        },
        .uiCurves = { .sampler = uiResources_.curveSampler(), .imageView = uiResources_.curveImageView() },
        .cloudLight = sampled(cloudLightMap_),
        .weatherGroundDepth = {
            .sampler = resources.shadowPass->sampler(),
            .imageView = weather_.groundDepthView(),
            .imageLayout = VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL,
        },
        .weatherGround = sampled(weather_.groundMap()),
        .weatherNoise = { .sampler = weather_.noiseSampler(), .imageView = weather_.noiseView() },
        .weatherAirMarch = sampled(resources.postTargets.weatherAirMarch),
        .weatherAir = sampled(resources.postTargets.weatherAir),
        .weatherParticles = sampled(resources.postTargets.weatherParticles),
        .modelTextures = modelResources_.textures(),
        .skinning = modelResources_.skinningBuffer(),
        .drawInstances = modelResources_.drawInstanceBuffer(),
        .materials = modelResources_.materialBuffer(),
        .waterCells = resources.waterCellCache->buffers(),
    };
}

void VulkanRenderer::setAnimationPreview(
    RenderModel model,
    const GltfAnimationClip* clip,
    float timeSeconds)
{
    modelResources_.setAnimationPreview(model, clip, timeSeconds);
}

VulkanRenderer::RenderResourceSet
VulkanRenderer::createRenderResources(
    const RendererSettingsSnapshot& settings,
    std::future<void>* startupPrerequisites)
{
    const bool initialCreation = pipelineRebuilds_ == 0;
    PhaseStopwatch stopwatch;
    RenderResourceSet resources;
    const VkSampleCountFlagBits sampleCount =
        sampleCountForMode(settings.antiAliasing);
    resources.swapchain =
        std::make_shared<VulkanSwapchainResources>();
    resources.swapchain->create(
        deviceContext_.physicalDevice(),
        deviceContext_.memoryAllocator(),
        deviceContext_.device(),
        deviceContext_.surface(),
        window_,
        {
            .graphics = deviceContext_.queueFamilies().graphics,
            .present = deviceContext_.queueFamilies().present,
        },
        sampleCount,
        settings.renderScalePercent,
        depthFormat_,
        presentationPolicy_,
        activeResources_.swapchain
            ? activeResources_.swapchain->handle()
            : VK_NULL_HANDLE);
    const auto swapchainMicroseconds = stopwatch.lap();
    // Must follow swapchain creation: the count comes from the images the
    // driver actually handed back, not from the requested minimum.
    resources.presentSemaphores = SwapchainPresentSemaphores(
        deviceContext_.device(), resources.swapchain->imageCount());
    resources.postTargets.create(
        deviceContext_.memoryAllocator(),
        deviceContext_.device(),
        resources.swapchain->renderExtent(),
        resources.swapchain->sceneColorFormat());
    const auto postTargetsMicroseconds = stopwatch.lap();
    if (startupPrerequisites) {
        startupPrerequisites->get();
    }
    const auto prerequisiteWaitMicroseconds = stopwatch.lap();
    if (activeResources_.shadowPass &&
        activeResources_.shadowPass->sizes() == settings.shadowMaps) {
        resources.shadowPass = activeResources_.shadowPass;
    } else {
        resources.shadowPass = std::make_shared<VulkanShadowPass>();
        resources.shadowPass->create(deviceContext_.memoryAllocator(),
            deviceContext_.device(), shadowFormat_, settings.shadowMaps);
    }
    resources.waterCellCache = std::make_unique<VulkanWaterCellCache>();
    resources.waterCellCache->create(deviceContext_.memoryAllocator(),
        maxFramesInFlight_, waterCellCacheEnabled_ && deviceContext_.graphicsQueueComputes());
    resources.sceneDescriptors =
        std::make_unique<VulkanSceneDescriptors>();
    // The layouts carry over from the active generation, so that pipelines
    // built against them can carry over too.
    resources.sceneDescriptors->create(
        deviceContext_.memoryAllocator(),
        deviceContext_.device(),
        descriptorResources(resources),
        maxFramesInFlight_,
        activeResources_.sceneDescriptors
            ? activeResources_.sceneDescriptors->layouts()
            : nullptr);
    const auto descriptorsMicroseconds = stopwatch.lap();
    // A resize or a render-scale change replaces every attachment and
    // descriptor set but nothing a pipeline is built from. The active
    // pipelines are then left for the caller to adopt; building all of them
    // again was most of the cost of each step of a window drag.
    const bool keepActivePipelines =
        activeResources_.pipelines &&
        settings.shaderRevision ==
            reconfigurationQueue_.active().shaderRevision &&
        activeResources_.pipelines->builtFrom(
            pipelineCreateInfo(resources, settings));
    if (!keepActivePipelines) {
        resources.pipelines = createPipelines(resources, settings);
    }
    const auto pipelinesMicroseconds = stopwatch.lap();
    if (initialCreation) {
        log::info(log::Category::Rendering)
            << "Render-resource startup phases (us): swapchain="
            << swapchainMicroseconds
            << " post-targets=" << postTargetsMicroseconds
            << " prerequisite-wait=" << prerequisiteWaitMicroseconds
            << " descriptors=" << descriptorsMicroseconds
            << " pipelines=" << pipelinesMicroseconds
            << " total=" << stopwatch.total();
    }
    return resources;
}

std::unique_ptr<VulkanPipelineFactory>
VulkanRenderer::createPipelines(
    const RenderResourceSet& resources,
    const RendererSettingsSnapshot& settings)
{
    auto pipelines = std::make_unique<VulkanPipelineFactory>();
    pipelines->create(pipelineCreateInfo(resources, settings));
    ++pipelineRebuilds_;
    return pipelines;
}

VulkanPipelineFactory::CreateInfo VulkanRenderer::pipelineCreateInfo(
    const RenderResourceSet& resources,
    const RendererSettingsSnapshot& settings) const
{
    return {
        .device = deviceContext_.device(),
        .pipelineCache = pipelineCache_.handle(),
        .assetRoot = assetRoot_,
        .descriptorLayouts = resources.sceneDescriptors->layouts(),
        .colorFormat = resources.swapchain->colorFormat(),
        .sceneColorFormat = resources.swapchain->sceneColorFormat(),
        .depthFormat = depthFormat_,
        .shadowFormat = shadowFormat_,
        .sampleCount =
            sampleCountForMode(settings.antiAliasing),
        .wireframe = settings.wireframe && deviceContext_.wireframeSupported(),
        .waterCellCacheEnabled = resources.waterCellCache->enabled(),
    };
}

uint32_t VulkanRenderer::pendingFrameMask() const
{
    return frameResourceTracker_.pendingMask();
}

uint32_t VulkanRenderer::pendingFrameMaskForGeneration(
    uint64_t generation) const
{
    return frameResourceTracker_.pendingMaskForGeneration(
        generation);
}

void VulkanRenderer::retireResources(
    RenderResourceSet resources,
    uint32_t pendingFrameMask)
{
    retiredResources_.push_back({
        .resources = std::move(resources),
        .pendingFrameMask = pendingFrameMask,
    });
    destroyCompletedRetirements();
}

void VulkanRenderer::destroyCompletedRetirements()
{
    const bool hasCompletedSwapchain =
        std::ranges::any_of(
            retiredResources_,
            [](const RetiredRenderResources& retired) {
                return retired.pendingFrameMask == 0 &&
                    retired.resources.swapchain != nullptr;
            });
    if (hasCompletedSwapchain) {
        // Render fences do not cover presentation completion. Wait only the
        // present queue once the old swapchain has no in-flight render users.
        vkCheck(
            vkQueueWaitIdle(deviceContext_.presentQueue()),
            "vkQueueWaitIdle failed while retiring swapchain");
        ++presentQueueRetirementWaits_;
    }
    std::erase_if(
        retiredResources_,
        [this](RetiredRenderResources& retired) {
            if (retired.pendingFrameMask != 0) {
                return false;
            }
            releaseGameViewportTexture(retired.resources);
            return true;
        });
}

void VulkanRenderer::completeFrame(uint32_t frameIndex)
{
    if (!frameResourceTracker_.complete(frameIndex)) {
        return;
    }
    modelResources_.completeFrame(frameIndex);
    groundChunkGpuCache_.completeFrame(frameIndex);
    const uint32_t completedBit = ~(1U << frameIndex);
    for (RetiredRenderResources& retired : retiredResources_) {
        retired.pendingFrameMask &= completedBit;
    }
    destroyCompletedRetirements();
}

void VulkanRenderer::applyPendingReconfiguration()
{
    const std::optional<RendererReconfigurationPlan> plan =
        reconfigurationQueue_.plan(
            swapchainRecreationRequested_);
    if (!plan) {
        return;
    }

    const uint64_t oldGeneration = activeResourceGeneration_;
    if (plan->rebuildRenderResources) {
        if (!activeResources_.swapchain->canRecreate()) {
            if (swapchainRecreationRequested_) {
                ++swapchainRecreationDeferrals_;
            }
            return;
        }

        const auto replacementStarted = std::chrono::steady_clock::now();
        RenderResourceSet replacement =
            createRenderResources(plan->settings);
        const auto replacementMicroseconds = microsecondsSince(replacementStarted);
        registerGameViewportTexture(replacement);
        RenderResourceSet retired = std::move(activeResources_);
        const bool pipelinesKept = !replacement.pipelines;
        if (pipelinesKept) {
            // createRenderResources found the active pipelines still fit.
            // Frames in flight keep using them; they are simply not retired.
            replacement.pipelines = std::move(retired.pipelines);
        }
        if (replacement.shadowPass != retired.shadowPass) {
            sceneRecorder_.invalidatePointShadows();
        }
        activeResources_ = std::move(replacement);
        activeSampleCount_ = sampleCountForMode(
            plan->settings.antiAliasing);
        ++activeResourceGeneration_;
        reconfigurationQueue_.commit(*plan);
        descriptorSync_.markAllUpdated();
        // Attachments and descriptors are shared across pipeline generations,
        // so the full replacement follows every currently submitted frame.
        retireResources(std::move(retired), pendingFrameMask());
        ++renderResourceReconfigurations_;
        if (swapchainRecreationRequested_) {
            ++swapchainRecreations_;
        }
        swapchainRecreationRequested_ = false;
        logRenderConfiguration();
        log::info(log::Category::Rendering)
            << "Render resources replaced in " << replacementMicroseconds
            << " us; pipelines " << (pipelinesKept ? "kept" : "rebuilt");
        return;
    }

    // A shader edited while the game runs can compile and still fail to
    // become a pipeline. That must not take the session down: keep drawing
    // with the pipelines already built and report why. Any other pipeline
    // rebuild failing is still fatal, as before.
    RendererSettingsSnapshot withoutShaderChange = plan->settings;
    withoutShaderChange.shaderRevision =
        reconfigurationQueue_.active().shaderRevision;
    const bool shaderReloadOnly =
        withoutShaderChange == reconfigurationQueue_.active();
    std::unique_ptr<VulkanPipelineFactory> replacement;
    try {
        replacement = createPipelines(activeResources_, plan->settings);
    } catch (const std::exception& error) {
        if (!shaderReloadOnly) {
            throw;
        }
        shaderReloadError_ = error.what();
        log::error(log::Category::Rendering)
            << "Shader reload failed; keeping the previous pipelines: "
            << shaderReloadError_;
        reconfigurationQueue_.commit(*plan);
        return;
    }
    if (plan->settings.shaderRevision !=
        reconfigurationQueue_.active().shaderRevision) {
        shaderReloadError_.clear();
    }
    RenderResourceSet retired;
    retired.pipelines = std::move(activeResources_.pipelines);
    activeResources_.pipelines = std::move(replacement);
    activeResources_.waterCellCache->invalidate();
    ++activeResourceGeneration_;
    reconfigurationQueue_.commit(*plan);
    retireResources(
        std::move(retired),
        pendingFrameMaskForGeneration(oldGeneration));
    ++renderResourceReconfigurations_;
}

void VulkanRenderer::createFrameResources()
{
    std::array<VkCommandBuffer, maxFramesInFlight_> commandBuffers {};
    VkCommandBufferAllocateInfo allocateInfo {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = deviceContext_.commandPool(),
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = static_cast<uint32_t>(commandBuffers.size()),
    };
    vkCheck(
        vkAllocateCommandBuffers(
            deviceContext_.device(),
            &allocateInfo,
            commandBuffers.data()),
        "vkAllocateCommandBuffers failed");

    VkSemaphoreCreateInfo semaphoreInfo {
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
    };
    VkFenceCreateInfo fenceInfo {
        .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
        .flags = VK_FENCE_CREATE_SIGNALED_BIT,
    };

    for (size_t i = 0; i < frames_.size(); ++i) {
        frames_[i].commandBuffer = commandBuffers[i];
        const std::string frameLabel = "Frame " + std::to_string(i);
        vulkanDebug::setObjectName(
            deviceContext_.device(),
            VK_OBJECT_TYPE_COMMAND_BUFFER,
            frames_[i].commandBuffer,
            frameLabel + " command buffer");
        vkCheck(
            vkCreateSemaphore(
                deviceContext_.device(),
                &semaphoreInfo,
                nullptr,
                &frames_[i].imageAvailable),
            "vkCreateSemaphore failed");
        vulkanDebug::setObjectName(
            deviceContext_.device(),
            VK_OBJECT_TYPE_SEMAPHORE,
            frames_[i].imageAvailable,
            frameLabel + " image available");
        vkCheck(
            vkCreateFence(
                deviceContext_.device(),
                &fenceInfo,
                nullptr,
                &frames_[i].inFlight),
            "vkCreateFence failed");
        vulkanDebug::setObjectName(
            deviceContext_.device(),
            VK_OBJECT_TYPE_FENCE,
            frames_[i].inFlight,
            frameLabel + " in flight fence");
    }
}

#ifdef SOKOBAN_ENABLE_TEST_HOOKS
void VulkanRenderer::failNextSwapchainAcquisitionForTesting()
{
    failNextSwapchainAcquisition.store(true);
}
#endif

void VulkanRenderer::logRenderConfiguration() const
{
    const VkExtent2D extent =
        activeResources_.swapchain->extent();
    const VkExtent2D renderExtent =
        activeResources_.swapchain->renderExtent();
    const uint64_t pixels =
        static_cast<uint64_t>(renderExtent.width) * renderExtent.height;
    const uint64_t samplePixels = pixels * sampleCountValue();
    log::info(log::Category::Rendering)
        << "Vulkan swapchain: " << extent.width << 'x' << extent.height
        << ", " << activeResources_.swapchain->imageCount()
        << " images, "
        << presentModeName() << ", " << sampleCountValue()
        << "x MSAA; scene " << renderExtent.width << 'x'
        << renderExtent.height << " at "
        << activeResources_.swapchain->renderScalePercent()
        << "% ("
        << static_cast<double>(samplePixels) / 1'000'000.0
        << " M sample-pixels), scene depth "
        << vulkanDepthFormatName(depthFormat_);
}

VkSampleCountFlagBits VulkanRenderer::sampleCountForMode(AntiAliasingMode mode) const
{
    VkSampleCountFlagBits requested = VK_SAMPLE_COUNT_1_BIT;
    switch (mode) {
    case AntiAliasingMode::None: break;
    case AntiAliasingMode::Msaa2x: requested = VK_SAMPLE_COUNT_2_BIT; break;
    case AntiAliasingMode::Msaa4x: requested = VK_SAMPLE_COUNT_4_BIT; break;
    case AntiAliasingMode::Msaa8x: requested = VK_SAMPLE_COUNT_8_BIT; break;
    }
    return deviceContext_.supportedSampleCount(requested);
}

uint32_t VulkanRenderer::sampleCountValue() const
{
    // Each sample-count flag has the value of the count it names.
    return static_cast<uint32_t>(activeSampleCount_);
}

} // namespace sokoban
