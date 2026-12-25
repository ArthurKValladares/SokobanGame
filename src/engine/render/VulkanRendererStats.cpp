#include "engine/render/VulkanRenderer.hpp"

#include "engine/FrameArena.hpp"
#include "engine/ProcessMemory.hpp"
#include "engine/Profiler.hpp"
#include "engine/render/VulkanDeviceSelection.hpp"

#include <algorithm>
#include <array>
#include <chrono>

// What the renderer reports about the frames it draws.
namespace sokoban {
namespace {

struct GpuPhaseTiming {
    RenderPhaseTiming RenderStats::* timing;
    VulkanGpuPhase phase;
};
constexpr std::array gpuPhaseTimings {
    GpuPhaseTiming { &RenderStats::gpuShadowTiming, VulkanGpuPhase::Shadows },
    GpuPhaseTiming { &RenderStats::gpuSceneTiming, VulkanGpuPhase::Scene },
    GpuPhaseTiming { &RenderStats::gpuSceneRasterTiming, VulkanGpuPhase::SceneRaster },
    GpuPhaseTiming { &RenderStats::gpuSceneFacesTiming, VulkanGpuPhase::SceneFaces },
    GpuPhaseTiming { &RenderStats::gpuSceneModelsTiming, VulkanGpuPhase::SceneModels },
    GpuPhaseTiming { &RenderStats::gpuSceneDepthPublishTiming, VulkanGpuPhase::SceneDepthPublish },
    GpuPhaseTiming { &RenderStats::gpuSceneTranslucencyTiming, VulkanGpuPhase::SceneTranslucency },
    GpuPhaseTiming { &RenderStats::gpuParticleTiming, VulkanGpuPhase::SceneParticles },
    GpuPhaseTiming { &RenderStats::gpuSceneMirrorContinuationTiming, VulkanGpuPhase::SceneMirrorContinuation },
    GpuPhaseTiming { &RenderStats::gpuSsaoTiming, VulkanGpuPhase::Ssao },
    GpuPhaseTiming { &RenderStats::gpuSsaoSnapshotTiming, VulkanGpuPhase::SsaoSnapshot },
    GpuPhaseTiming { &RenderStats::gpuSsaoOcclusionTiming, VulkanGpuPhase::SsaoOcclusion },
    GpuPhaseTiming { &RenderStats::gpuSsaoCompositeTiming, VulkanGpuPhase::SsaoComposite },
    GpuPhaseTiming { &RenderStats::gpuAtmosphereTiming, VulkanGpuPhase::Atmosphere },
    GpuPhaseTiming { &RenderStats::gpuAtmosphereGlobalTiming, VulkanGpuPhase::AtmosphereGlobal },
    GpuPhaseTiming { &RenderStats::gpuAtmosphereGlobalIntegrationTiming, VulkanGpuPhase::AtmosphereGlobalIntegration },
    GpuPhaseTiming { &RenderStats::gpuAtmosphereGlobalCompositeTiming, VulkanGpuPhase::AtmosphereGlobalComposite },
    GpuPhaseTiming { &RenderStats::gpuAtmosphereVolumesTiming, VulkanGpuPhase::AtmosphereVolumes },
    GpuPhaseTiming { &RenderStats::gpuWeatherTiming, VulkanGpuPhase::Weather },
    GpuPhaseTiming { &RenderStats::gpuOutputTiming, VulkanGpuPhase::Output },
};
static_assert(gpuPhaseTimings.size() == static_cast<std::size_t>(VulkanGpuPhase::Count));

// Each scene keeps its own surfaces, so a frame's numbers are their sum.
void addGroundRimStats(RenderStats& stats, const RenderFrameData& frame, const PreparedRenderScene& scene)
{
    stats.resolvedGroundRimTiles += static_cast<uint32_t>(std::ranges::count_if(
        frame.tiles, [](const RenderFrameData::Tile& tile) {
            return tile.groundGeometryEligible && tile.groundRimWidth > 0.0f;
        }));
    stats.reusedGroundRimSurfaces += scene.reusedGroundRimSurfaces;
    stats.generatedGroundRimSurfaces += scene.generatedGroundRimSurfaces;
    stats.groundRimSurfaceCacheHits += scene.groundRimSurfaceCacheHits;
    stats.groundRimSurfaceCacheRebuilds += scene.groundRimSurfaceCacheRebuilds;
    stats.groundRimSurfaceCacheBytes += scene.groundRimSurfaceCacheBytes;
    stats.bakedGroundRimSurfaces += scene.bakedGroundRimSurfaces;
    stats.importedGroundRimSurfaces += scene.importedGroundRimSurfaces;
    stats.groundRimArtifactImports += scene.groundRimArtifactImports;
}

void addGroundChunkGeometryStats(RenderStats& stats, const GroundChunkGeometry& geometry)
{
    stats.groundChunkGeometryBytes = geometry.geometryBytes;
    stats.groundChunkOriginalBytes = geometry.originalBytes;
    double inputMisses = 0.0;
    double outputMisses = 0.0;
    double triangles = 0.0;
    for (const GroundChunk& chunk : geometry.chunks) {
        stats.groundChunkInputVertices += chunk.inputVertexCount;
        stats.groundChunkOutputVertices += chunk.vertices.size();
        const std::size_t chunkTriangles = chunk.indices.size() / 3;
        const auto count = static_cast<double>(chunkTriangles);
        triangles += count;
        inputMisses += chunk.inputAcmr * count;
        outputMisses += chunk.outputAcmr * count;
    }
    if (triangles > 0.0) {
        stats.groundChunkInputAcmr = static_cast<float>(inputMisses / triangles);
        stats.groundChunkOutputAcmr = static_cast<float>(outputMisses / triangles);
    }
}

} // namespace

// Completes what the recorder counted for the frame about to be submitted.
void VulkanRenderer::addWorkloadStats(RenderStats& stats, const PreparedFrameScratch& prepared) const
{
    const RenderFrameData& frame = prepared.frameData;
    stats.groundRimBudgetFallback = prepared.groundRimBudgetFallback;
    addGroundRimStats(stats, frame, prepared.scene);
    if (prepared.previewFrameData && prepared.previewScene) {
        addGroundRimStats(stats, *prepared.previewFrameData, *prepared.previewScene);
    }
    stats.groundChunksRequested = frame.groundChunksRequested;
    stats.groundChunkMeshoptimizer = frame.groundChunkMeshoptimizer;
    stats.groundChunkResidentBytes = groundChunkGpuCache_.residentBytes();
    stats.groundChunkStagingBytes = groundChunkGpuCache_.stagingBytes();
    stats.groundChunkUploads = groundChunkGpuCache_.uploadCount();
    stats.groundChunkCacheHits = groundChunkGeometryCache_.hitCount();
    stats.groundChunkCacheRebuilds = groundChunkGeometryCache_.rebuildCount();
    if (frame.groundChunks) {
        addGroundChunkGeometryStats(stats, *frame.groundChunks);
    }
    stats.gpuTimestampsSupported = gpuProfiler_.supported();
    stats.parallelScenePreparationEnabled = parallelScenePreparationEnabled_;
    stats.pointShadowOptimizationsEnabled = pointShadowOptimizationsEnabled_;
    stats.recorderScratchReuseEnabled = recorderScratchReuseEnabled_;
    stats.waterCellCacheEnabled = activeResources_.waterCellCache->enabled();
    stats.waterCellCacheRebuilds = activeResources_.waterCellCache->rebuilds();
    stats.waterCellCacheBytes = activeResources_.waterCellCache->bytes();
    addPresentationStats(stats);
}

void VulkanRenderer::addPresentationStats(RenderStats& stats) const
{
    const VkPresentModeKHR mode = activeResources_.swapchain->presentMode();
    stats.fifoPresentationEnabled = mode == VK_PRESENT_MODE_FIFO_KHR ||
        mode == VK_PRESENT_MODE_FIFO_RELAXED_KHR;
    stats.sceneDepthBits = vulkanDepthFormatBits(depthFormat_);
}

RenderStats VulkanRenderer::renderStats() const
{
    RenderStats stats = collectFrameStats();
    populateMemoryStats(stats, sampleMemoryStats());
    return stats;
}

template <typename Read>
void VulkanRenderer::readCpuTimings(RenderStats& stats, Read read) const
{
    stats.scenePreparationTiming = read(scenePreparationTimeTelemetry_);
    stats.cpuFrameTiming = read(cpuFrameTimeTelemetry_);
    stats.assetSchedulingTiming = read(assetSchedulingTimeTelemetry_);
    stats.frameFenceWaitTiming = read(frameFenceWaitTimeTelemetry_);
    stats.assetMaintenanceTiming = read(assetMaintenanceTimeTelemetry_);
    stats.imageAcquisitionTiming = read(imageAcquisitionTimeTelemetry_);
    stats.commandRecordingTiming = read(commandRecordingTimeTelemetry_);
    stats.submitPresentTiming = read(submitPresentTimeTelemetry_);
    stats.assetPublicationEventTiming = read(assetPublicationEventTimeTelemetry_);
}

RenderStats VulkanRenderer::lastFrameStats() const
{
    RenderStats stats = lastStats_;
    // Submission can succeed before present reports a fatal error. Preserve
    // this frame's workload counters, but do not attach older completed CPU
    // telemetry to its newly submitted application ID.
    if (!lastCpuFrameCompleted_) {
        return stats;
    }
    readCpuTimings(stats, latestPhaseTiming);
    if (!assetPublishedInLastFrame_) {
        stats.assetPublicationEventTiming = {};
    }
    sceneRecorder_.populateLatestTimingStats(stats);
    return stats;
}

RenderStats VulkanRenderer::collectFrameStats() const
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Collect frame statistics");
    RenderStats stats = lastStats_;
    addPresentationStats(stats);
    readCpuTimings(stats, [](const FrameTimeTelemetry& telemetry) {
        return renderPhaseTiming(telemetry.summary());
    });
    stats.gpuFrameTiming = renderPhaseTiming(gpuProfiler_.frameTimeSummary());
    for (const GpuPhaseTiming& entry : gpuPhaseTimings) {
        stats.*entry.timing = renderPhaseTiming(gpuProfiler_.phaseTimeSummary(entry.phase));
    }
    sceneRecorder_.populateTimingStats(stats);
    return stats;
}

#if SOKOBAN_ENABLE_DEBUG_UI
const RenderStats& VulkanRenderer::debugRenderStats() const
{
    if (!debugStats_) {
        RenderStats stats = collectFrameStats();
        const auto now = std::chrono::steady_clock::now();
        if (debugMemorySampleIndex_ == 0 || now >= debugMemorySampleDue_) {
            debugMemoryStats_ = sampleMemoryStats();
            debugMemorySampleDue_ = now + std::chrono::milliseconds { 250 };
            ++debugMemorySampleIndex_;
        }
        populateMemoryStats(stats, debugMemoryStats_);
        stats.memorySampleIndex = debugMemorySampleIndex_;
        debugStats_ = stats;
    }
    return *debugStats_;
}
#endif

VulkanRenderer::MemoryStatsSample VulkanRenderer::sampleMemoryStats() const
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Sample memory statistics");
    return {
        .gpu = deviceContext_.memoryAllocator().statistics(),
        .geometry = modelResources_.geometryStatistics(),
        .process = processMemoryStatistics(),
        .arenas = frameArenaMemoryStats(),
    };
}

void VulkanRenderer::populateMemoryStats(RenderStats& stats, const MemoryStatsSample& sample)
{
    const VulkanMemoryStatistics& memory = sample.gpu;
    stats.gpuMemoryBlockCount = memory.blockCount;
    stats.gpuMemoryAllocationCount = memory.allocationCount;
    stats.gpuImageAllocationCount = memory.imageCount;
    stats.gpuBufferAllocationCount = memory.bufferCount;
    stats.gpuMemoryBlockBytes = memory.blockBytes;
    stats.gpuMemoryAllocationBytes = memory.allocationBytes;
    stats.gpuMemoryPeakAllocationBytes = memory.peakAllocationBytes;
    stats.gpuMemoryTotalAllocatedBytes = memory.totalAllocatedBytes;
    stats.gpuMemoryTotalFreedBytes = memory.totalFreedBytes;
    stats.gpuImageBytes = memory.imageBytes;
    stats.gpuBufferBytes = memory.bufferBytes;
    const VulkanGeometryArena::Statistics& geometry = sample.geometry;
    stats.geometryArenaUsedBytes = geometry.usedBytes();
    stats.geometryArenaReservedBytes = geometry.reservedBytes();
    stats.geometryArenaBlockCount = geometry.blockCount();
    stats.gpuDeviceLocalBytes = memory.deviceLocalBytes;
    stats.gpuHostVisibleBytes = memory.hostVisibleBytes;
    stats.gpuLifetimeAllocations = memory.lifetimeAllocations;
    stats.gpuLifetimeFrees = memory.lifetimeFrees;
    stats.gpuMemoryHeapCount = memory.heapCount;
    for (uint32_t index = 0; index < memory.heapCount; ++index) {
        const VulkanMemoryHeapStatistics& heap = memory.heaps[index];
        stats.gpuMemoryHeaps[index] = {
            .deviceLocal = heap.deviceLocal,
            .blockBytes = heap.blockBytes,
            .allocationBytes = heap.allocationBytes,
            .usageBytes = heap.usageBytes,
            .budgetBytes = heap.budgetBytes,
        };
    }
    const ProcessMemoryStatistics& process = sample.process;
    stats.processMemoryAvailable = process.available;
    stats.processResidentBytes = process.residentBytes;
    stats.processPeakResidentBytes = process.peakResidentBytes;
    stats.processPrivateBytes = process.privateBytes;
    const FrameArenaMemoryStats& arenas = sample.arenas;
    stats.frameArenaCount = static_cast<uint64_t>(arenas.arenaCount);
    stats.frameArenaReservedBytes = static_cast<uint64_t>(arenas.reservedBytes);
    stats.frameArenaPeakReservedBytes = static_cast<uint64_t>(arenas.peakReservedBytes);
}

} // namespace sokoban
