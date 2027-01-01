#include "engine/Application.hpp"

#include "engine/Log.hpp"
#include "engine/PerformanceAnalysis.hpp"
#include "engine/PerformanceFixtures.hpp"
#include "engine/Profiler.hpp"
#include "engine/RenderFrameParts.hpp"
#include "engine/render/PngWriter.hpp"
#include "engine/render/RenderPhases.hpp"
#include "engine/render/WaterGeometry.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <ostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

// Smoke and evidence runs: the fixtures they put in a frame, the images they
// capture, and the report that goes beside them.

namespace sokoban {
namespace {

// A strip of water over the board's edge.
void appendWaterFixture(RenderFrameData& frame)
{
    if (frame.boardWidth == 0 || frame.boardHeight == 0) {
        return;
    }

    // Cross the board edge so one stable draw exercises water over both opaque
    // geometry and the clear background. Lift this evidence-only surface above
    // the ground; authored water sits below the surrounding lip and would be
    // depth-occluded if it were placed directly over an ordinary floor.
    const RenderFrameData::CameraExtent extent =
        frame.cameraExtent.value_or(RenderFrameData::CameraExtent {
            .width = frame.boardWidth,
            .height = frame.boardHeight,
            .depth = frame.boardDepth,
        });
    constexpr uint32_t shorelineMask =
        waterShorelineBit(WaterShorelineEdge::PositiveX) |
        waterShorelineBit(WaterShorelineCorner::PositiveXNegativeY) |
        waterShorelineBit(WaterShorelineCorner::PositiveXPositiveY);
    frame.waterSurfaces.push_back({
        .cell = { -1, extent.originY, 0 },
        .position = { -1.0f, static_cast<float>(extent.originY) },
        .size = { 2.0f, std::max(static_cast<float>(extent.height), 1.0f) },
        .color = frame.waterRendering.surfaceColor,
        .elevation = 1.0f + config::waterDepthBelowGround,
        .shorelineMask = shorelineMask,
        .pickable = false,
    });
}

// One light, with the first animated unit as its emitter.
void appendPointLightFixture(RenderFrameData& frame)
{
    const auto caster = std::ranges::find_if(frame.tiles,
        [](const RenderFrameData::Tile& tile) { return tile.animationInstanceId != 0; });
    frame.lighting.pointLightCount = 1;
    frame.lighting.pointLights[0] = {
        .position = {
            static_cast<float>(frame.boardWidth) * 0.42f,
            static_cast<float>(frame.boardHeight) * 0.45f,
            2.25f,
        },
        .color = { 1.0f, 0.72f, 0.48f },
        .intensity = 7.0f,
        .range = 3.5f,
        .castsShadows = true,
        .shadowBias = 0.012f,
        .shadowOpacity = 0.85f,
        .emitterTileIndex = caster == frame.tiles.end() ? std::nullopt
            : std::optional { static_cast<std::size_t>(caster - frame.tiles.begin()) },
    };
}

// As many lights as a frame carries, around the edge of the board.
void appendPointLightStressFixture(RenderFrameData& frame)
{
    struct StressLight {
        Vec2 position;
        Vec3 color;
    };
    constexpr std::array<StressLight, RenderFrameData::pointLightCapacity> lights { {
        { { 0.18f, 0.18f }, { 1.0f, 0.42f, 0.30f } },
        { { 0.50f, 0.15f }, { 0.35f, 0.62f, 1.0f } },
        { { 0.82f, 0.18f }, { 0.45f, 1.0f, 0.52f } },
        { { 0.85f, 0.50f }, { 1.0f, 0.82f, 0.34f } },
        { { 0.82f, 0.82f }, { 0.90f, 0.38f, 1.0f } },
        { { 0.50f, 0.85f }, { 0.30f, 1.0f, 0.92f } },
        { { 0.18f, 0.82f }, { 1.0f, 0.56f, 0.74f } },
        { { 0.15f, 0.50f }, { 0.72f, 0.76f, 1.0f } },
    } };
    const float width = static_cast<float>(frame.boardWidth);
    const float height = static_cast<float>(frame.boardHeight);
    const float range = std::max(width, height) * 1.35f;
    frame.lighting.pointLightCount = RenderFrameData::pointLightCapacity;
    for (std::size_t index = 0; index < lights.size(); ++index) {
        frame.lighting.pointLights[index] = {
            .position = {
                width * lights[index].position.x,
                height * lights[index].position.y,
                2.1f + 0.15f * static_cast<float>(index % 3),
            },
            .color = lights[index].color,
            .intensity = 3.5f,
            .range = range,
            .castsShadows = true,
            .shadowBias = 0.012f,
            .shadowOpacity = 0.72f,
        };
    }
}

// Three islands of ground with every shape of rim: a ring, a block, a row and
// a single tile.
RenderFrameData groundRimBoard(const AssetManifest& manifest, const PresentationSettings& settings,
    GroundGeometryCache& groundCache, FrameArena& arena)
{
    RenderFrameData frame(arena);
    frame.viewMode = RenderViewMode::Isometric3D;
    frame.boardWidth = 10;
    frame.boardHeight = 7;
    frame.cameraExtent = RenderFrameData::CameraExtent { 0, 0, 0, 10, 7, 1 };
    frame.cameraPitchDegrees = 40.0f;
    frame.cameraYawDegrees = -35.0f;
    frame.lighting = settings.renderLighting();
    frame.gridOverlay = settings.renderGridOverlay();
    frame.outputTransform = settings.renderOutputTransform();
    frame.waterRendering = settings.water;
    frame.waterGridBounds = { 0, 0, 10, 7 };
    frame.groundSplat = renderFrameParts::groundSplatTextures(manifest, std::nullopt);
    const auto append = [&](int x, int y) {
        auto tile = tileVisual(TileType::Ground, { x, y, 0 }, manifest, settings);
        constexpr std::array<std::string_view, 10> names {
            "GroundRock01", "GroundRock02", "GroundRock03", "GroundRock04", "GroundRock05",
            "GroundRock06", "GroundRock07", "GroundRock08", "GroundRock09", "GroundRock10",
        };
        if (auto model = manifest.findModelIdByName(names[(x + y * 3) % 10])) {
            tile.model = *model;
            tile.groundRockVariant = static_cast<uint32_t>((x + y * 3) % 10);
        }
        frame.tiles.push_back(tile);
    };
    for (int y = 1; y <= 3; ++y) for (int x = 1; x <= 3; ++x) {
        if (x != 2 || y != 2) append(x, y);
    }
    for (int y = 1; y <= 2; ++y) for (int x = 6; x <= 7; ++x) append(x, y);
    for (int x = 5; x <= 8; ++x) append(x, 5);
    append(1, 5);
    frame.waterSurfaces.push_back({ .cell = { 0, 1, 0 }, .position = { 0, 1 },
        .size = { 1, 1 }, .color = { 0.2f, 0.4f, 0.7f, 1.0f }, .elevation = 0.85f });
    frame.lighting.pointLights[0] = { .position = { 4, 3, 4 },
        .color = { 1.0f, 0.82f, 0.65f }, .intensity = 5.0f, .range = 10.0f };
    frame.lighting.pointLightCount = 1;
    renderFrameParts::processFrameGround(frame, manifest, settings, &arena, &groundCache);
    return frame;
}

constexpr std::string_view enabled(bool value)
{
    return value ? "enabled" : "disabled";
}

double mebibytes(uint64_t bytes)
{
    return static_cast<double>(bytes) / (1024.0 * 1024.0);
}

void writeTargets(std::ostream& report, const RenderStats& stats)
{
    report << "- Scene target: " << stats.renderWidth << 'x' << stats.renderHeight << "\n"
           << "- SSAO target: " << stats.ssaoWidth << 'x' << stats.ssaoHeight << "\n"
           << "- Atmosphere target: " << stats.atmosphereWidth << 'x' << stats.atmosphereHeight << "\n";
    if (stats.atmosphereUnscissoredPixels != 0) {
        const double coverage = 100.0 * static_cast<double>(stats.atmosphereCompositePixels) /
            static_cast<double>(stats.atmosphereUnscissoredPixels);
        report << "- Atmosphere coverage: " << stats.atmosphereMediaCount << " media, "
               << stats.atmosphereCompositePixels << " / " << stats.atmosphereUnscissoredPixels
               << " full-resolution pixels (" << std::setprecision(1) << coverage
               << "% after scissoring)" << std::setprecision(3) << "\n";
    }
}

void writeGround(std::ostream& report, const RenderStats& stats,
    const PresentationSettings& settings, const GroundGeometryCache& cache, bool rimFixture)
{
    const auto& geometry = settings.geometry;
    const auto& processed = cache.processed();
    report << "- Process ground geometry: " << enabled(geometry.processGroundGeometry) << "\n"
           << "- Ground rim requested: " << enabled(geometry.smoothGroundRim)
           << "; width " << geometry.groundRimWidth
           << ", depth " << geometry.groundRimDepth << " tiles\n"
           << "- Resolved ground rim tiles: " << stats.resolvedGroundRimTiles
           << "; draw-budget fallback "
           << (stats.groundRimBudgetFallback ? "active" : "inactive") << "\n"
           << "- Ground rim fixture: " << enabled(rimFixture) << "\n"
           << "- Ground boundary cache: " << cache.hitCount() << " hits, "
           << cache.rebuildCount() << " builds; " << processed.cells.size() << " cells, "
           << processed.exposedSideCount << " exposed sides, "
           << processed.concaveCornerCount << " concave corners; "
           << cache.capacityBytes() << " bytes retained\n"
           << "- Ground model triangles: " << stats.groundTrianglesAfterProcessing << " / "
           << stats.groundTrianglesBeforeProcessing << " original submitted triangles\n"
           << "- Ground shadow triangles removed: " << stats.groundShadowTrianglesRemoved << "\n";
}

void writeSceneWork(std::ostream& report, const RenderStats& stats)
{
    report << "- Prepared particles: " << stats.preparedParticles << "\n"
           << "- Particle draw calls: " << stats.particleDrawCalls << "\n"
           << "- Special-surface coverage: " << stats.preparedWaterFaces << " water faces, "
           << stats.preparedEnergyFaces << " energy faces, "
           << stats.preparedEnergyModels << " energy models, "
           << stats.preparedBlurModels << " blurred ice models\n"
           << "- Render passes: " << stats.renderPasses << "\n"
           << "- Point-shadow faces: " << stats.pointShadowFacesInRange << " / "
           << stats.pointShadowFaceCandidates << " in range; "
           << stats.pointShadowFacesCulled << " culled ("
           << stats.pointShadowFacesCulled * 6U << " face draws avoided)\n"
           << "- Point-shadow cube faces: " << stats.pointShadowCubeFacesRendered << " rendered, "
           << stats.pointShadowCubeFacesReused << " reused\n"
           << "- Point-shadow quad submissions: " << stats.pointShadowQuadDrawCalls << " draws for "
           << stats.pointShadowQuadInstances << " instances\n"
           << "- Point-shadow models: " << stats.pointShadowModelsInRange << " / "
           << stats.pointShadowModelCandidates << " in range; "
           << stats.pointShadowModelsCulled << " culled\n"
           << "- Persistent renderables: " << stats.persistentRenderables << " (visible "
           << stats.visibleRenderables << ", culled " << stats.culledRenderables
           << "; bounds reused " << stats.reusedRenderableBounds << ", rebuilt "
           << stats.rebuiltRenderableBounds << ")\n"
           << "- Main-scene frustum culling: " << enabled(stats.frustumCullingEnabled) << "\n"
           << "- Parallel scene preparation: "
           << enabled(stats.parallelScenePreparationEnabled) << "\n"
           << "- Point-shadow range/cache optimizations: "
           << enabled(stats.pointShadowOptimizationsEnabled) << "\n";
}

void writeCaches(std::ostream& report, const RenderStats& stats)
{
    report << "- Water cell cache: " << enabled(stats.waterCellCacheEnabled) << "; "
           << stats.waterCellCacheBytes << " bytes; " << stats.waterCellCacheRebuilds << " rebuilds\n"
           << "- Ground rim surface cache: " << stats.reusedGroundRimSurfaces << " reused, "
           << stats.generatedGroundRimSurfaces << " generated this preparation; "
           << stats.groundRimSurfaceCacheHits << " hits, "
           << stats.groundRimSurfaceCacheRebuilds << " rebuilds; "
           << stats.groundRimSurfaceCacheBytes << " retained bytes\n"
           << "- Baked ground rim surfaces: " << stats.bakedGroundRimSurfaces
           << " cached from build output; " << stats.importedGroundRimSurfaces
           << " imported this preparation; " << stats.groundRimArtifactImports << " imports total\n"
           << "- Ground GPU chunks: " << (stats.groundChunksRequested ? "requested" : "disabled")
           << "; meshoptimizer " << enabled(stats.groundChunkMeshoptimizer) << "; "
           << stats.groundChunkDraws << " main draws, " << stats.groundChunkTiles << " visible tiles\n"
           << "- Ground chunk payload: " << stats.groundChunkOriginalBytes << " original bytes -> "
           << stats.groundChunkGeometryBytes << " bytes; " << stats.groundChunkInputVertices
           << " -> " << stats.groundChunkOutputVertices << " vertices\n"
           << "- Ground chunk cache model (16-entry ACMR): " << stats.groundChunkInputAcmr
           << " -> " << stats.groundChunkOutputAcmr << "\n"
           << "- Ground chunk residency: " << stats.groundChunkResidentBytes << " device bytes, "
           << stats.groundChunkStagingBytes << " staging bytes; " << stats.groundChunkUploads
           << " uploads; " << stats.groundChunkCacheHits << " cache hits, "
           << stats.groundChunkCacheRebuilds << " rebuilds\n"
           << "- Recorder scratch reuse: " << enabled(stats.recorderScratchReuseEnabled) << "; "
           << stats.recorderScratchGrowths << " capacity growths this frame; "
           << stats.recorderScratchCapacityBytes << " bytes of model-recording capacity\n";
}

template<class Timing>
void writeTiming(std::ostream& report, const Timing& timing, uint32_t samples)
{
    report << "average " << timing.averageMilliseconds << " ms, p95 " << timing.p95Milliseconds
           << " ms, maximum " << timing.maximumMilliseconds << " ms (" << samples << " samples)\n";
}

void writeRenderPhase(std::ostream& report, std::string_view label, const RenderPhaseTiming& timing)
{
    report << "- " << label << ": ";
    if (timing.available) writeTiming(report, timing, timing.samples);
    else report << "unavailable\n";
}

void writeMemory(std::ostream& report, const RenderStats& stats)
{
    report << "- Process resident memory: " << mebibytes(stats.processResidentBytes)
           << " MiB (peak " << mebibytes(stats.processPeakResidentBytes) << " MiB)\n"
           << "- CPU arena reserved payload: " << mebibytes(stats.frameArenaReservedBytes)
           << " MiB in " << stats.frameArenaCount << " arenas; process-lifetime peak aggregate "
           << mebibytes(stats.frameArenaPeakReservedBytes)
           << " MiB (excludes heap overhead; included in process memory)\n"
           << "- GPU allocation memory: " << mebibytes(stats.gpuMemoryAllocationBytes)
           << " MiB in " << stats.gpuMemoryAllocationCount << " allocations; "
           << mebibytes(stats.gpuMemoryBlockBytes) << " MiB reserved in blocks\n"
           << "- Model geometry arena: " << mebibytes(stats.geometryArenaUsedBytes)
           << " MiB slice payload / " << mebibytes(stats.geometryArenaReservedBytes)
           << " MiB VkBuffer capacity in " << stats.geometryArenaBlockCount
           << " buffers (payload excludes alignment gaps; includes uploading and retiring slices; "
              "capacity is included in GPU allocations and excludes VMA heap overhead)\n";
}

// How texture and model residency stood at the end. A headless run never draws
// the debug panel that shows these.
void logAssetResidency(const VulkanModelResources::LoadingStats& assetStats)
{
    log::info(log::Category::Rendering)
        << "Texture residency "
        << assetStats.textureResidencyBytes << " / "
        << assetStats.textureResidencyBudgetBytes
        << " bytes; mip levels "
        << assetStats.residentTextureMipLevels << " / "
        << assetStats.availableTextureMipLevels << "; "
        << assetStats.mipDegradedTextures
        << " reduced textures omitted "
        << assetStats.mipOmittedBytes << " bytes.";
    log::info(log::Category::Rendering)
        << "Residency evictions " << assetStats.residencyEvictions
        << "; capacity blocks " << assetStats.residencyBudgetBlocks
        << " (" << assetStats.residencyOversizedBlocks
        << " larger than the budget, "
        << assetStats.residencyMipPlanBlocks
        << " no mip tail fits, "
        << assetStats.residencyNoVictimBlocks
        << " nothing evictable)"
        << "; dropped draws " << assetStats.droppedDrawInstances
        << ", dropped skinned poses "
        << assetStats.droppedSkinningInstances
        << "; model residency " << assetStats.modelResidencyBytes
        << " / " << assetStats.modelResidencyBudgetBytes
        << " bytes (peak " << assetStats.modelResidencyPeakBytes
        << ").";
    log::info(log::Category::Rendering)
        << "Asset transient memory " << assetStats.transientAssetBytes
        << " bytes (peak " << assetStats.transientAssetPeakBytes
        << "); prepared payload " << assetStats.preparedAssetBytes
        << " + " << assetStats.activeDecodeReservationBytes
        << " decoding bytes / "
        << assetStats.preparedAssetBudgetBytes
        << " budget; prepared-budget deferrals "
        << assetStats.preparedBudgetDeferrals
        << ", oversized starts " << assetStats.oversizedAssetStarts
        << "; skinned packing " << assetStats.skinnedPackingPasses
        << " passes, " << assetStats.skinnedPackingAllocations
        << " allocations, " << assetStats.skinnedPackingTemporaryBytes
        << " cumulative temporary bytes (peak "
        << assetStats.skinnedPackingPeakBytes << "), "
        << assetStats.skinnedUploadBytes << " upload bytes"
        << "; queued source bytes "
        << assetStats.modelStages.queuedSourceBytes << " models, "
        << assetStats.textureStages.queuedSourceBytes << " textures, "
        << assetStats.animationStages.queuedSourceBytes << " animations"
        << "; decoding source bytes "
        << assetStats.modelStages.decodingSourceBytes << " models, "
        << assetStats.textureStages.decodingSourceBytes << " textures, "
        << assetStats.animationStages.decodingSourceBytes << " animations"
        << "; residency deferrals "
        << assetStats.modelStages.residencyDeferrals << " models over "
        << assetStats.modelStages.residencyDeferredMicroseconds
        << " us, " << assetStats.textureStages.residencyDeferrals
        << " textures over "
        << assetStats.textureStages.residencyDeferredMicroseconds
        << " us.";
}

} // namespace

RenderFrameData Application::buildEvidenceBoard(FrameArena& arena)
{
    if (options_.evidenceGroundRimFixture && options_.evidenceEffects != "rock-scratches") {
        return groundRimBoard(assetManifest_, presentationSettings_, played_.groundGeometry, arena);
    }
    if (!evidenceRockScratchFixture_) {
        evidenceRockScratchFixture_ = std::make_unique<RockScratchEvidenceFixture>(&animationCatalog_);
    }
    return evidenceRockScratchFixture_->build(
        assetManifest_, presentationSettings_, played_.groundGeometry, arena);
}

// Only a capture run turns any of these on, and none has anything to say about
// an ordinary frame.
void Application::appendEvidenceFixtures(RenderFrameData& frame)
{
    if (options_.evidenceWaterEnabled) {
        appendWaterFixture(frame);
    }
    if (options_.evidencePointLightEnabled) {
        appendPointLightFixture(frame);
    } else if (options_.evidencePointLightStressEnabled) {
        appendPointLightStressFixture(frame);
    }
    appendEvidenceEffects(frame);
    if (options_.evidenceWaterDisabled) {
        frame.waterSurfaces.clear();
    }
    if (options_.evidenceWaterReflectionsDisabled) {
        frame.waterRendering.reflectionStrength = 0.0f;
    }
}

void Application::appendEvidenceEffects(RenderFrameData& frame)
{
    if (options_.evidenceEffects.empty()) {
        return;
    }
    if (!evidenceEffectSnapshot_) {
        evidenceEffectSnapshot_.emplace();
        evidenceEffectSnapshot_->boardWidth = frame.boardWidth;
        evidenceEffectSnapshot_->boardHeight = frame.boardHeight;
        PerformanceEffectFixture fixture(assetManifest_);
        fixture.append(*evidenceEffectSnapshot_, assetManifest_, options_.evidenceEffects,
            options_.evidenceEffects == "mixed-stress" ? 32U : 8U);
        if (evidenceEffectSnapshot_->particles.empty()) {
            throw std::runtime_error("Evidence effect fixture emitted no particles");
        }
    }
    const auto appendAll = [](auto& destination, const auto& source) {
        for (const auto& item : source) {
            if (!destination.push_back(item)) {
                throw std::runtime_error("Evidence effects exceeded the frame's capacity");
            }
        }
    };
    appendAll(frame.particles, evidenceEffectSnapshot_->particles);
    appendAll(frame.tiles, evidenceEffectSnapshot_->tiles);
    appendAll(frame.isoFaces, evidenceEffectSnapshot_->isoFaces);
}

// What an evidence file's name says about how it was rendered.
std::string Application::evidenceSuffix() const
{
    return "scale-" + std::to_string(evidenceStats_.renderScalePercent) +
        "-msaa-" + std::to_string(evidenceStats_.activeSamples) +
        (options_.evidenceWaterEnabled ? "-water" : "") +
        (options_.evidenceAmbientOcclusionEnabled ? "" : "-ao-off");
}

void Application::captureEvidenceScene()
{
    std::error_code error;
    std::filesystem::create_directories(options_.evidenceOutputDirectory, error);
    if (error) {
        throw std::runtime_error(
            "Could not create evidence directory '" +
            options_.evidenceOutputDirectory.string() + "': " + error.message());
    }

    evidenceStats_ = renderer_.renderStats();
    if (evidenceEffectSnapshot_ &&
        evidenceStats_.preparedParticles < evidenceEffectSnapshot_->particles.size()) {
        throw std::runtime_error("Evidence particle fixture did not reach scene preparation");
    }
    if (evidenceEffectSnapshot_ && evidenceStats_.particleDrawCalls == 0) {
        throw std::runtime_error("Evidence particles were prepared but not drawn");
    }
    if ((options_.evidenceEffects == "portals" || options_.evidenceEffects == "mixed-stress") &&
        (evidenceStats_.preparedEnergyFaces == 0 ||
            !evidenceStats_.mainSceneHasTranslucency)) {
        throw std::runtime_error("Evidence portals did not reach the translucent energy path");
    }
    if ((options_.evidenceEffects == "special-blocks" || options_.evidenceEffects == "mixed-stress") &&
        (evidenceStats_.preparedEnergyFaces == 0 || evidenceStats_.preparedEnergyModels == 0 ||
            evidenceStats_.preparedBlurModels == 0 || evidenceStats_.unavailableModels != 0)) {
        throw std::runtime_error("Evidence special shaders did not reach the loaded scene path");
    }
    // A three-frame image capture takes its normal image before the first
    // in-flight frame is reused and its queries collected. Performance runs
    // must collect timestamps, while the existing minimal image path stays valid.
    if (options_.smokeFrames > 3 && evidenceStats_.gpuTimestampsSupported &&
        !evidenceStats_.gpuFrameTiming.available) {
        throw std::runtime_error("Evidence GPU timestamps were not collected");
    }
    if (options_.evidenceWaterEnabled &&
        !evidenceStats_.mainSceneHasTranslucency) {
        throw std::runtime_error(
            "Evidence water fixture did not reach the translucent scene path");
    }
    if (options_.evidenceWaterEnabled && options_.evidenceAmbientOcclusionEnabled &&
        !evidenceStats_.ssaoColorSnapshotCopied) {
        throw std::runtime_error(
            "Evidence water fixture did not exercise the SSAO color snapshot");
    }
    writeRgbaPng(
        options_.evidenceOutputDirectory / ("scene-" + evidenceSuffix() + ".png"),
        renderer_.captureRenderedFrame());
    evidenceSceneCaptured_ = true;

    // The next and final smoke frame keeps every scene input fixed and changes
    // only the composite's output selector.
    if (options_.evidenceAmbientOcclusionEnabled) {
        presentationSettings_.lighting.ambientOcclusionDebug =
            RenderFrameData::Lighting::AmbientOcclusion::Debug::Occlusion;
    }
}

void Application::finishEvidenceCapture()
{
    if (!evidenceSceneCaptured_) {
        throw std::logic_error(
            "Evidence capture reached its final frame without a scene image");
    }
    const std::string suffix = evidenceSuffix();
    const std::string occlusionName = "occlusion-" + suffix + ".png";
    if (options_.evidenceAmbientOcclusionEnabled) {
        writeRgbaPng(
            options_.evidenceOutputDirectory / occlusionName,
            renderer_.captureRenderedFrame());
    }

    const std::filesystem::path reportPath =
        options_.evidenceOutputDirectory / ("metrics-" + suffix + ".md");
    std::ofstream report(reportPath, std::ios::trunc);
    if (!report) {
        throw std::runtime_error(
            "Could not write evidence report '" + reportPath.string() + "'");
    }
    writeEvidenceReport(report);
    report << "- Scene image: `scene-" << suffix << ".png`\n";
    if (options_.evidenceAmbientOcclusionEnabled) {
        report << "- Filtered SSAO image: `" << occlusionName << "`\n";
    }
    report << "\nSimulation: " << (options_.evidenceAnimate ? "fixed 1/60 s steps" : "frozen")
           << (options_.evidenceAmbientOcclusionEnabled
                      ? ". The final two images share the same simulation state "
                        "and differ by the SSAO composite debug selector.\n"
                      : ". Ambient occlusion was disabled for the complete timing window.\n");
    writePerformanceAnalysisMarkdown(
        report,
        analyzePerformance(
            evidenceStats_, CpuProfiler::instance().latestFrame()));
    if (CpuProfiler::instance().enabled()) {
        std::string error;
        if (!CpuProfiler::instance().exportChromeTrace(
                options_.evidenceOutputDirectory / "cpu-trace.json", &error)) {
            throw std::runtime_error("Could not export evidence CPU trace: " + error);
        }
    }
    if (!report) {
        throw std::runtime_error(
            "Could not finish evidence report '" + reportPath.string() + "'");
    }
    log::info(log::Category::Rendering)
        << "Archived render evidence at "
        << options_.evidenceOutputDirectory.string();
}

void Application::writeEvidenceReport(std::ostream& report) const
{
    const RenderStats& stats = evidenceStats_;
    report << std::fixed << std::setprecision(3)
           << "# Render evidence — " << stats.renderScalePercent << "% scale, "
           << stats.activeSamples << "x MSAA\n\n"
           << "- Device: " << renderer_.physicalDeviceName()
           << " (" << renderer_.physicalDeviceTypeName() << ")\n"
           << "- Evidence location: ";
    if (options_.evidencePuzzle >= 0) {
        report << "puzzle " << options_.evidencePuzzle;
    } else {
        report << "overworld";
    }
    report << "\n- Developer workspace: "
           << (options_.evidenceDebugUi ? "visible (Puzzle Editor)" : "hidden")
           << "\n- CPU profiler: " << enabled(CpuProfiler::instance().enabled())
           << "\n- Effect fixture: " << (options_.evidenceEffects.empty() ? "none" : options_.evidenceEffects)
           << "; " << (evidenceEffectSnapshot_ ? evidenceEffectSnapshot_->particles.size() : 0)
           << " retained particles\n";
    if (options_.evidenceEffects == "rock-scratches") {
        report << "- Scratch fixture: four real pushes around a corner; oldest contact "
                  "3.3 s ago, newest contact 0.4 s ago; water surrounds the ground\n";
    }
    report << "- Authored water: " << enabled(!options_.evidenceWaterDisabled)
           << "\n- Water reflections: " << enabled(!options_.evidenceWaterReflectionsDisabled)
           << "\n- Shadow quality: " << graphicsQualityName(options_.evidenceShadowQuality)
           << "\n- Weather quality: " << graphicsQualityName(options_.evidenceWeatherQuality)
           << "\n- Fog quality: " << graphicsQualityName(options_.evidenceFogQuality)
           << "\n- Swapchain: " << stats.swapchainWidth << 'x' << stats.swapchainHeight
           << "\n- Present mode: " << renderer_.presentModeName() << "\n";
    writeTargets(report, stats);
    report << "- Ambient occlusion: " << enabled(options_.evidenceAmbientOcclusionEnabled)
           << "\n- Evidence water fixture: " << enabled(options_.evidenceWaterEnabled)
           << "\n- Main-scene translucency: " << (stats.mainSceneHasTranslucency ? "present" : "absent")
           << "\n- SSAO color snapshot: " << (stats.ssaoColorSnapshotCopied ? "exercised" : "skipped")
           << "\n- MSAA samples: " << stats.activeSamples
           << "\n- Scene depth: " << stats.sceneDepthBits << " bits"
           << "\n- Draw calls: " << stats.drawCalls
           << "\n- Triangles: " << stats.triangles << "\n";
    writeGround(report, stats, presentationSettings_, played_.groundGeometry, options_.evidenceGroundRimFixture);
    writeSceneWork(report, stats);
    writeCaches(report, stats);
    for (const RenderPhase& phase : renderPhases) {
        writeRenderPhase(report, phase.label, stats.*phase.timing);
    }
    report << "- Asset publications: " << stats.assetPublications << " across "
           << stats.assetPublicationFrames << " frames\n"
           << "- Texture uploads: " << stats.textureUploadSubmissions << " submitted, "
           << stats.textureUploadCompletions << " completed, "
           << stats.textureUploadsInFlight << " in flight\n";
    writeRenderPhase(report, "Scene preparation", stats.scenePreparationTiming);
    const auto writeApplicationPhase = [&report](
        std::string_view label, const FrameTimeTelemetry& telemetry) {
        const FrameTimeSummary timing = telemetry.summary();
        report << "- " << label << ": ";
        writeTiming(report, timing, timing.sampleCount);
    };
    writeApplicationPhase("Application frame (including profiler, excluding frame cap)",
        applicationFrameTelemetry_);
    writeApplicationPhase("Frame interval (including pacing)", applicationIntervalTelemetry_);
    writeApplicationPhase("Frame pacing", applicationPacingTelemetry_);
    writeApplicationPhase("Application update", applicationUpdateTelemetry_);
    writeApplicationPhase("Application UI", applicationUiTelemetry_);
    writeApplicationPhase("Application frame build/prepare", applicationBuildTelemetry_);
    report << "- CPU frame: ";
    writeTiming(report, stats.cpuFrameTiming, stats.cpuFrameTiming.samples);
    report << "- GPU frame: ";
    if (stats.gpuFrameTiming.available) {
        writeTiming(report, stats.gpuFrameTiming, stats.gpuFrameTiming.samples);
    } else {
        report << "unavailable (timestamp support: "
               << (stats.gpuTimestampsSupported ? "yes" : "no") << ")\n";
    }
    writeMemory(report, stats);
}

// The end of a smoke run: the evidence capture one frame early, the capture
// finish, the residency report, and the stop.
void Application::finishSmokeRunIfDue(std::uint64_t renderedFrames)
{
    if (boardPictures_) {
        takeBoardPictureIfDue();
        return;
    }
    if (!options_.evidenceOutputDirectory.empty() &&
        renderedFrames + 1 == options_.smokeFrames) {
        captureEvidenceScene();
    }
    if (options_.smokeFrames == 0 || renderedFrames < options_.smokeFrames) {
        return;
    }
    if (!options_.evidenceOutputDirectory.empty()) {
        finishEvidenceCapture();
    }
    logAssetResidency(renderer_.assetLoadingStats());
    log::info(log::Category::Application)
        << "Smoke run finished after " << renderedFrames
        << " frames.";
    running_ = false;
}

} // namespace sokoban
