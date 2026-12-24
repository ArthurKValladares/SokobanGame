#include "engine/RenderStatsDebugUi.hpp"

#include "engine/DebugUiWidgets.hpp"
#include "engine/render/RenderPhases.hpp"
#include "engine/render/VulkanRenderer.hpp"

namespace sokoban {
namespace {

using debugUi::count;
using debugUi::mebibytes;
using LoadingStats = VulkanModelResources::LoadingStats;

const char* onOff(bool enabled)
{
    return enabled ? "on" : "off";
}

double megapixels(uint32_t width, uint32_t height)
{
    return static_cast<double>(width) * static_cast<double>(height) / 1'000'000.0;
}

void drawFrameTiming(const char* label, const RenderPhaseTiming& timing, const char* unavailable)
{
    if (!timing.available) {
        ImGui::TextUnformatted(unavailable);
        return;
    }
    ImGui::Text("%s frame %.3f ms (avg %.3f, p95 %.3f, worst %.3f; %u samples)", label, timing.latestMilliseconds,
        timing.averageMilliseconds, timing.p95Milliseconds, timing.maximumMilliseconds, timing.samples);
}

void drawPhaseTiming(const char* label, const RenderPhaseTiming& timing)
{
    if (!timing.available) {
        ImGui::Text("%s timing pending", label);
        return;
    }
    ImGui::Text("%s %.3f ms avg (p95 %.3f, max %.3f; %u samples)", label, timing.averageMilliseconds,
        timing.p95Milliseconds, timing.maximumMilliseconds, timing.samples);
}

void drawTargetStats(const VulkanRenderer& renderer, const RenderStats& stats)
{
    ImGui::Text("Recorded frame %llu", count(stats.frameIndex));
    ImGui::Text("GPU %s (%s)", renderer.physicalDeviceName().data(), renderer.physicalDeviceTypeName());
    ImGui::Text("Swapchain %u x %u, %u images", stats.swapchainWidth, stats.swapchainHeight,
        stats.swapchainImages);
    ImGui::Text("Scene %u x %u (%u%%), UI native", stats.renderWidth, stats.renderHeight,
        stats.renderScalePercent);
    ImGui::Text("SSAO %u x %u (half scene resolution)", stats.ssaoWidth, stats.ssaoHeight);
    ImGui::Text("Present %s, %.2f output MP", renderer.presentModeName(),
        megapixels(stats.swapchainWidth, stats.swapchainHeight));
    ImGui::Text("Scene workload %.1f M MSAA sample-pixels",
        megapixels(stats.renderWidth, stats.renderHeight) * stats.activeSamples);
    ImGui::Text("Active samples %ux", stats.activeSamples);
    ImGui::Text("Scene depth %u-bit", stats.sceneDepthBits);
    ImGui::Text("Wireframe %s", onOff(stats.wireframeEnabled));
    ImGui::Text("Wireframe line width %.1f", stats.wireframeLineWidth);
}

void drawSceneStats(const RenderStats& stats)
{
    ImGui::Text("Render tiles %u", stats.totalTiles);
    ImGui::Text("Scene preparations %u (iso %u, shadow %u, models %u/%u ready, particles %u)",
        stats.scenePreparations, stats.preparedIsoFaces, stats.preparedShadowFaces,
        stats.preparedModels - stats.unavailableModels, stats.preparedModels, stats.preparedParticles);
    ImGui::Text("Point-shadow faces %u/%u in range (%u culled; %u draw submissions avoided)",
        stats.pointShadowFacesInRange, stats.pointShadowFaceCandidates, stats.pointShadowFacesCulled,
        stats.pointShadowFacesCulled * 6U);
    ImGui::Text("Point-shadow cube faces %u rendered, %u reused", stats.pointShadowCubeFacesRendered,
        stats.pointShadowCubeFacesReused);
    ImGui::Text("Point-shadow quads %u draw calls, %u instances", stats.pointShadowQuadDrawCalls,
        stats.pointShadowQuadInstances);
    ImGui::Text("Point-shadow models %u/%u in range (%u culled)", stats.pointShadowModelsInRange,
        stats.pointShadowModelCandidates, stats.pointShadowModelsCulled);
    ImGui::Text("Visible faces %u", stats.visibleFaces);
    ImGui::Text("Persistent renderables %u (%u visible, %u culled; bounds %u reused, %u rebuilt)",
        stats.persistentRenderables, stats.visibleRenderables, stats.culledRenderables,
        stats.reusedRenderableBounds, stats.rebuiltRenderableBounds);
    ImGui::Text("Main-scene frustum culling %s", onOff(stats.frustumCullingEnabled));
    ImGui::Text("Parallel scene preparation %s", onOff(stats.parallelScenePreparationEnabled));
    ImGui::Text("Point-shadow range/cache optimizations %s", onOff(stats.pointShadowOptimizationsEnabled));
    ImGui::Text("Recorder scratch reuse %s (%u growths, %llu capacity bytes)",
        onOff(stats.recorderScratchReuseEnabled), stats.recorderScratchGrowths,
        count(stats.recorderScratchCapacityBytes));
    ImGui::Text("Water cell cache %s (%llu bytes, %llu rebuilds)", onOff(stats.waterCellCacheEnabled),
        count(stats.waterCellCacheBytes), count(stats.waterCellCacheRebuilds));
}

void drawGroundStats(const RenderStats& stats)
{
    ImGui::Text("Ground rim surfaces %u reused / %u generated (%llu bytes; %llu hits / %llu rebuilds)",
        stats.reusedGroundRimSurfaces, stats.generatedGroundRimSurfaces,
        count(stats.groundRimSurfaceCacheBytes), count(stats.groundRimSurfaceCacheHits),
        count(stats.groundRimSurfaceCacheRebuilds));
    ImGui::Text("Baked ground rim surfaces %u (%u imported; %llu total imports)",
        stats.bakedGroundRimSurfaces, stats.importedGroundRimSurfaces, count(stats.groundRimArtifactImports));
    ImGui::Text("Ground chunks %s: %u draws / %u tiles; meshoptimizer %s",
        stats.groundChunksRequested ? "requested" : "off", stats.groundChunkDraws, stats.groundChunkTiles,
        onOff(stats.groundChunkMeshoptimizer));
    ImGui::Text("Chunk payload %llu -> %llu bytes; GPU %llu + staging %llu; %llu uploads",
        count(stats.groundChunkOriginalBytes), count(stats.groundChunkGeometryBytes),
        count(stats.groundChunkResidentBytes), count(stats.groundChunkStagingBytes),
        count(stats.groundChunkUploads));
    ImGui::Text("Chunk cache (16-entry ACMR) %.3f -> %.3f; %llu hits / %llu rebuilds",
        stats.groundChunkInputAcmr, stats.groundChunkOutputAcmr, count(stats.groundChunkCacheHits),
        count(stats.groundChunkCacheRebuilds));
}

void drawDrawTotals(const RenderStats& stats)
{
    ImGui::Text("Draw calls %u", stats.drawCalls);
    ImGui::Text("Triangles %u", stats.triangles);
    ImGui::Text("Ground triangles %llu / %llu original", count(stats.groundTrianglesAfterProcessing),
        count(stats.groundTrianglesBeforeProcessing));
    ImGui::Text("Ground shadow triangles removed %llu", count(stats.groundShadowTrianglesRemoved));
    ImGui::Text("Resolved rim tiles %u; draw-budget fallback %s", stats.resolvedGroundRimTiles,
        stats.groundRimBudgetFallback ? "active" : "inactive");
    ImGui::Text("Vertices %u", stats.vertices);
    ImGui::Text("Pipelines bound %u", stats.pipelineBinds);
    ImGui::Text("Render passes %u", stats.renderPasses);
    ImGui::Text("Image barriers %u", stats.imageBarriers);
}

void drawAssetStages(const char* label, const VulkanModelResources::AssetStageStats& stages)
{
    ImGui::Text("%s stages: %u queued (%.1f MiB source), %u decoding (%.1f MiB source), %u CPU-ready (%.1f MiB), "
        "%u uploading (%.1f MiB), %u resident (%.1f MiB), %u failed",
        label, stages.queued, mebibytes(stages.queuedSourceBytes), stages.decoding,
        mebibytes(stages.decodingSourceBytes), stages.cpuReady, mebibytes(stages.cpuReadyBytes),
        stages.uploading, mebibytes(stages.uploadInFlightBytes), stages.resident,
        mebibytes(stages.residentBytes), stages.failed);
    if (stages.residencyDeferrals != 0) {
        ImGui::Text("  %llu residency deferrals; %u active, %.1f ms total", count(stages.residencyDeferrals),
            stages.residencyDeferredAssets,
            static_cast<double>(stages.residencyDeferredMicroseconds) / 1000.0);
    }
}

// Publications, uploads in flight, residency against its budget, the eviction
// ladder's counters, and the mip-residency summary.
void drawAssetStats(const LoadingStats& assets)
{
    ImGui::Text("Models %u/%u loaded, %u pending", assets.loadedModels, assets.totalModels,
        assets.pendingModels);
    ImGui::Text("Textures %u/%u loaded, %u pending", assets.loadedTextures, assets.totalTextures,
        assets.pendingTextures);
    ImGui::Text("GPU texture uploads %u in flight, %llu submitted, %llu retired", assets.uploadingTextures,
        count(assets.textureUploadSubmissions), count(assets.textureUploadCompletions));
    ImGui::Text("Animations %u/%u loaded, %u pending", assets.loadedAnimations, assets.totalAnimations,
        assets.pendingAnimations);
    ImGui::Text("Streaming %u requested, %u ready, %u queued, %u CPU jobs", assets.requestedAssets,
        assets.readyRequestedAssets, assets.queuedAssets, assets.activeCpuJobs);
    ImGui::Text("Visible frame %u requested, %u pending; %llu uploads postponed by a full staging ring",
        assets.visibleRequestedAssets, assets.visiblePendingAssets, count(assets.uploadRingDeferrals));
    ImGui::Text("Prepared payload %.1f MiB + %.1f MiB decoding / %.1f MiB; "
        "%llu budget deferrals, %llu oversized starts",
        mebibytes(assets.preparedAssetBytes), mebibytes(assets.activeDecodeReservationBytes),
        mebibytes(assets.preparedAssetBudgetBytes), count(assets.preparedBudgetDeferrals),
        count(assets.oversizedAssetStarts));
    ImGui::Text("Skinned packing %llu passes / %llu allocations; "
        "%.1f MiB temporary total (%.1f MiB peak), %.1f MiB uploaded",
        count(assets.skinnedPackingPasses), count(assets.skinnedPackingAllocations),
        mebibytes(assets.skinnedPackingTemporaryBytes), mebibytes(assets.skinnedPackingPeakBytes),
        mebibytes(assets.skinnedUploadBytes));
    drawAssetStages("Model", assets.modelStages);
    drawAssetStages("Texture", assets.textureStages);
    drawAssetStages("Animation", assets.animationStages);
    ImGui::Text("Transient asset payload %.1f MiB, peak %.1f MiB", mebibytes(assets.transientAssetBytes),
        mebibytes(assets.transientAssetPeakBytes));
    ImGui::Text("Cancelled stale prefetches %llu", count(assets.cancelledPrefetches));
    ImGui::Text("Asset residency %.1f / %.1f MiB meshes (peak %.1f), %.1f / %.1f MiB textures (peak %.1f)",
        mebibytes(assets.modelResidencyBytes), mebibytes(assets.modelResidencyBudgetBytes),
        mebibytes(assets.modelResidencyPeakBytes), mebibytes(assets.textureResidencyBytes),
        mebibytes(assets.textureResidencyBudgetBytes), mebibytes(assets.textureResidencyPeakBytes));
    ImGui::Text("Residency evictions %llu, capacity blocks %llu "
        "(%llu oversized, %llu no mip tail, %llu nothing evictable)%s",
        count(assets.residencyEvictions), count(assets.residencyBudgetBlocks),
        count(assets.residencyOversizedBlocks), count(assets.residencyMipPlanBlocks),
        count(assets.residencyNoVictimBlocks), assets.residencyBudgetBlocked ? ", capacity blocked" : "");
    ImGui::Text("Fence retirement %u meshes (%.1f MiB), %u textures (%.1f MiB)", assets.retiringModels,
        mebibytes(assets.retiringModelBytes), assets.retiringTextures,
        mebibytes(assets.retiringTextureBytes));
    ImGui::Text("Texture mip residency %u/%u levels, %u reduced (%.1f MiB omitted)",
        assets.residentTextureMipLevels, assets.availableTextureMipLevels, assets.mipDegradedTextures,
        mebibytes(assets.mipOmittedBytes));
    if (assets.failedAssets > 0) {
        ImGui::Text("Asset load failures %u", assets.failedAssets);
    }
}

void drawResourceLifetimeStats(const RenderStats& stats)
{
    ImGui::Text("Pipeline rebuilds %llu", count(stats.pipelineRebuilds));
    ImGui::Text("Resource reconfigurations %llu, retired %u%s", count(stats.renderResourceReconfigurations),
        stats.retiredRenderResourceSets, stats.rendererReconfigurationPending ? ", pending" : "");
    ImGui::Text("Swapchain recreations %llu", count(stats.swapchainRecreations));
    ImGui::Text("Zero-extent recreation deferrals %llu", count(stats.swapchainRecreationDeferrals));
    ImGui::Text("Present-queue retirement waits %llu", count(stats.presentQueueRetirementWaits));
}

} // namespace

void drawRenderStats(const VulkanRenderer& renderer)
{
    const RenderStats& stats = renderer.debugRenderStats();
    const ImGuiIO& io = ImGui::GetIO();
    ImGui::Text("Frame %.3f ms (%.1f FPS)", io.DeltaTime * 1000.0f, io.Framerate);
    drawFrameTiming("CPU", stats.cpuFrameTiming, "CPU frame timing pending");
    drawFrameTiming("GPU", stats.gpuFrameTiming,
        stats.gpuTimestampsSupported ? "GPU frame timing pending" : "GPU timestamps unavailable");
    drawTargetStats(renderer, stats);
    drawSceneStats(stats);
    drawGroundStats(stats);
    for (const RenderPhase& phase : renderPhases) drawPhaseTiming(phase.label.data(), stats.*phase.timing);
    ImGui::Text("Asset publications %llu across %llu frames; texture uploads %llu/%llu complete (%u in flight)",
        count(stats.assetPublications), count(stats.assetPublicationFrames),
        count(stats.textureUploadCompletions), count(stats.textureUploadSubmissions),
        stats.textureUploadsInFlight);
    if (stats.scenePreparationTiming.available) drawPhaseTiming("Scene preparation", stats.scenePreparationTiming);
    drawDrawTotals(stats);
    drawAssetStats(renderer.assetLoadingStats());
    drawResourceLifetimeStats(stats);
}

} // namespace sokoban
