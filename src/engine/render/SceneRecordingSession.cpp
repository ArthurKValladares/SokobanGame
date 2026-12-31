#include "engine/render/SceneRecordingSession.hpp"

#include "engine/GroundBody.hpp"
#include "engine/Profiler.hpp"
#include "engine/render/DrawInstanceBudget.hpp"
#include "engine/render/FrameTimeTelemetry.hpp"
#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/SceneDrawLanes.hpp"
#include "engine/render/VulkanDebugUtils.hpp"
#include "engine/render/VulkanGroundChunkCache.hpp"
#include "engine/render/VulkanResourceUtils.hpp"
#include "engine/render/VulkanSceneDescriptors.hpp"
#include "engine/render/VulkanUiResources.hpp"
#include "engine/render/VulkanWaterCellCache.hpp"

#include <algorithm>
#include <span>

namespace sokoban {
namespace {

[[nodiscard]] FrameArena& startedAfresh(FrameArena& arena)
{
    arena.reset();
    return arena;
}

template <typename... Lists>
[[nodiscard]] uint32_t countOf(const Lists&... lists)
{
    return static_cast<uint32_t>((lists.size() + ...));
}

[[nodiscard]] bool hasMirrorPreview(const RenderFrameData& frame)
{
    const auto mirrorPreview = [](const auto& shape) {
        return !shape.isResizePreview && shape.effect == RenderSurfaceEffect::MirrorEnergy;
    };
    return std::ranges::any_of(frame.tiles, mirrorPreview) ||
        std::ranges::any_of(frame.isoFaces, mirrorPreview);
}

// The camera a whole view renders through. Built here rather than in the
// descriptor class so that nothing below the recorder has to know what an
// isometric layout is.
[[nodiscard]] SceneCamera cameraFor(
    const VulkanSceneRecorder::SceneInput& scene,
    std::optional<CloudLightMapArea> cloudLightMap,
    IslandShadowCache& islandShadow)
{
    const IsoRenderLayout& layout = scene.prepared.isoLayout;
    // The island's shadow covers what this view sees of the plane it is drawn
    // on, as far as the board's shadow can reach.
    const std::optional<FramedBoardArea> plane = visiblePlaneArea(layout,
        scene.prepared.renderExtent, islandShadowPlaneHeight(scene.frameData.lighting));
    std::optional<IslandShadowView> seen;
    if (plane) {
        seen = { .minimum = plane->minimum, .maximum = plane->maximum };
    }
    const FramedBoardArea board = framedBoardArea(scene.frameData);
    return {
        .clipFromWorld = isoClipFromWorld(layout, scene.prepared.renderExtent),
        .shadowFromWorld = shadowClipFromWorld(scene.prepared.shadowLayout),
        .position = layout.cameraPosition,
        .nearPlane = std::max(layout.nearestDepth, 0.001f),
        .cloudLightMap = cloudLightMap,
        .islandShadow = islandShadow.lanes(
            scene.frameData, islandShadowView(board.minimum, board.maximum, seen)),
    };
}

} // namespace

SceneRecordingSession::Label::Label(
    const SceneRecordingSession& session, const char* name, std::array<float, 4> color)
    : session_(session)
{
    vulkanDebug::beginLabel(session.device_, session.commandBuffer_, name, color);
}

SceneRecordingSession::Label::~Label()
{
    vulkanDebug::endLabel(session_.device_, session_.commandBuffer_);
}

SceneRecordingSession::GpuPhase::GpuPhase(
    const SceneRecordingSession& session, VulkanGpuPhase phase, bool enabled)
    : session_(session)
    , phase_(phase)
    , enabled_(enabled)
{
    if (enabled_) {
        session_.gpuProfiler_.beginPhase(session_.commandBuffer_, session_.frameIndex_, phase_);
    }
}

SceneRecordingSession::GpuPhase::~GpuPhase()
{
    if (enabled_) {
        session_.gpuProfiler_.endPhase(session_.commandBuffer_, session_.frameIndex_, phase_);
    }
}

void SceneRecordingSession::QuadRun::add(uint32_t instance)
{
    if (instance != first_ + count_) {
        flush();
    }
    if (count_ == 0) {
        first_ = instance;
    }
    ++count_;
}

void SceneRecordingSession::QuadRun::flush()
{
    if (count_ != 0) {
        const RenderPipeline pipeline = session_.boundPipeline_;
        if (pipeline == RenderPipeline::GroundBody || pipeline == RenderPipeline::GroundBodyOpaque) {
            // Within drawFaces only the displaced grids use indices. Plain
            // quads between grids leave this binding intact. Each later
            // mesh draw binds its own 32-bit indices through bindMesh.
            if (!gridBound_) {
                vkCmdBindIndexBuffer(session_.commandBuffer_, session_.groundChunks_.bodyGridIndices(),
                    0, VK_INDEX_TYPE_UINT16);
                gridBound_ = true;
            }
            vkCmdDrawIndexed(session_.commandBuffer_, groundBodyVertexCount, count_, 0, 0, first_);
        } else {
            vkCmdDraw(session_.commandBuffer_, 6, count_, 0, first_);
        }
        ++session_.stats_.drawCalls;
        count_ = 0;
    }
}

SceneRecordingSession::SceneRecordingSession(
    const VulkanSceneRecorder::Resources& resources,
    const VulkanSceneRecorder::FrameConfiguration& configuration,
    const VulkanSceneRecorder::FrameInputs& inputs,
    VulkanSceneRecorder& recorder)
    : configuration_(configuration)
    , inputs_(inputs)
    , recorder_(recorder)
    , commandBuffer_(inputs.commandBuffer)
    , frameIndex_(configuration.descriptorFrameIndex)
    , device_(resources.device)
    , gpuProfiler_(resources.gpuProfiler)
    , occlusionQueries_(resources.occlusionQueries)
    , swapchain_(resources.swapchain)
    , shadowPass_(resources.shadowPass)
    , cloudLightMap_(resources.cloudLightMap)
    , weather_(resources.weather)
    , postTargets_(resources.postTargets)
    , waterCellCache_(resources.waterCellCache)
    , descriptors_(resources.sceneDescriptors)
    , pipelines_(resources.pipelines)
    , models_(resources.modelResources)
    , groundChunks_(resources.groundChunkResources)
    , uiResources_(resources.uiResources)
    , islands_(startedAfresh(*recorder.recordingArena_))
{
}

RenderStats SceneRecordingSession::record()
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Command recording");
    const RenderFrameData& frame = inputs_.game.frameData;
    beginFrameStats();
    recordFrameSetup();

    stats_.mainSceneHasTranslucency = hasTranslucency(inputs_.game);
    stats_.ssaoColorSnapshotCopied = ambientOcclusionReadsScene(frame);
    sceneDepthPublished_ = stats_.mainSceneHasTranslucency ||
        stats_.ssaoColorSnapshotCopied || atmosphereReadsDepth(frame) || weatherDrawn(frame);
    mirrorPreviewOverFog_ = !frame.overworldFogVolumes.empty() && hasMirrorPreview(frame) &&
        frame.lighting.ambientOcclusion.debug == Lighting::AmbientOcclusion::Debug::Off;
    {
        const ScopedFrameTimer timer(recorder_.gameTimeTelemetry_);
        const Label label(*this, "Game rendering", { 0.2f, 0.9f, 0.4f, 1.0f });
        recordGameRendering();
    }
    recordAmbientPasses();
    if (inputs_.preview) {
        const ScopedFrameTimer timer(recorder_.previewTimeTelemetry_);
        const Label label(*this, "Preview rendering", { 1.0f, 0.7f, 0.2f, 1.0f });
        recordPreviewRendering(*inputs_.preview);
    }
    recordOutput();
    return stats_;
}

// Starts stats_ over for this frame: what the renderer was configured with,
// what was prepared, and how many draw instances the point shadows may borrow.
void SceneRecordingSession::beginFrameStats()
{
    const VkExtent2D extent = swapchain_.extent();
    const VkExtent2D renderExtent = swapchain_.renderExtent();
    const VkExtent2D ssaoExtent = postTargets_.ambientOcclusion.extent();
    const VkExtent2D atmosphereExtent = postTargets_.atmosphere.extent();
    const PreparedRenderScene& main = inputs_.game.prepared;
    stats_ = {
        .frameIndex = configuration_.statsFrameIndex,
        .pointShadowFaceCandidates = main.pointShadowFaceCandidates,
        .pointShadowFacesInRange = main.pointShadowFacesInRange,
        .pointShadowFacesCulled = main.pointShadowFacesCulled,
        .swapchainWidth = extent.width,
        .swapchainHeight = extent.height,
        .swapchainImages = swapchain_.imageCount(),
        .renderWidth = renderExtent.width,
        .renderHeight = renderExtent.height,
        .ssaoWidth = ssaoExtent.width,
        .ssaoHeight = ssaoExtent.height,
        .atmosphereWidth = atmosphereExtent.width,
        .atmosphereHeight = atmosphereExtent.height,
        .renderScalePercent = static_cast<uint32_t>(swapchain_.renderScalePercent()),
        .activeSamples = configuration_.activeSamples,
        .wireframeLineWidth = configuration_.wireframeLineWidth,
        .pipelineRebuilds = configuration_.pipelineRebuilds,
        .swapchainRecreations = configuration_.swapchainRecreations,
        .swapchainRecreationDeferrals = configuration_.swapchainRecreationDeferrals,
        .renderResourceReconfigurations = configuration_.renderResourceReconfigurations,
        .presentQueueRetirementWaits = configuration_.presentQueueRetirementWaits,
        .retiredRenderResourceSets = configuration_.retiredRenderResourceSets,
        .frustumCullingEnabled = true,
        .wireframeEnabled = configuration_.wireframeEnabled,
        .rendererReconfigurationPending = configuration_.rendererReconfigurationPending,
    };
    const auto addView = [this](const SceneInput& scene) {
        const RenderFrameData& frame = scene.frameData;
        const PreparedRenderScene& prepared = scene.prepared;
        ++stats_.scenePreparations;
        stats_.totalTiles += countOf(frame.tiles, frame.waterSurfaces);
        stats_.preparedIsoFaces += countOf(prepared.isoFaces);
        stats_.preparedShadowFaces += countOf(prepared.shadowFaces);
        stats_.preparedModels +=
            countOf(prepared.opaqueModelIndices, prepared.translucentModelIndices);
        stats_.preparedParticles += countOf(prepared.particles);
        stats_.persistentRenderables += countOf(prepared.renderables);
        stats_.reusedRenderableBounds += prepared.reusedRenderableBounds;
        stats_.rebuiltRenderableBounds += prepared.rebuiltRenderableBounds;
        stats_.visibleRenderables += prepared.visibleRenderables;
        stats_.culledRenderables += prepared.culledRenderables;
        stats_.frustumCullingEnabled =
            stats_.frustumCullingEnabled && prepared.frustumCullingEnabled;
        const auto unavailable = [&](std::size_t index) {
            return !models_.tileReadyForDraw(frame.tiles[index], frameIndex_);
        };
        stats_.unavailableModels += static_cast<uint32_t>(
            std::ranges::count_if(prepared.opaqueModelIndices, unavailable) +
            std::ranges::count_if(prepared.translucentModelIndices, unavailable));
        // Flame targets have one additional opaque silhouette replay.
        pointShadowDrawInstanceReserve_ += static_cast<uint64_t>(
            std::ranges::count(frame.tiles, true, &Tile::flameForeground));
    };
    // Point-shadow quad batching borrows the ordinary draw-instance buffer.
    // Reserve a conservative upper bound for all later users so a shadow-heavy
    // frame cannot make visible scene or UI draws overflow. If a light's batch
    // does not fit beside this reserve, it retains the capacity-independent
    // push-constant path.
    const auto reserveFor = [](const SceneInput& scene) {
        return ordinarySceneDrawInstanceReserve(scene.frameData, scene.prepared);
    };
    pointShadowDrawInstanceReserve_ = ordinaryFrameDrawInstanceReserve(
        reserveFor(inputs_.game), inputs_.preview ? reserveFor(*inputs_.preview) : 0,
        inputs_.uiDrawData.commands.size());
    addView(inputs_.game);
    if (inputs_.preview) {
        addView(*inputs_.preview);
    }

    for (const PreparedIsoFace& face : main.isoFaces) {
        stats_.preparedWaterFaces += face.material == PreparedSurfaceMaterial::Water ? 1U : 0U;
        stats_.preparedEnergyFaces += isEnergyMaterial(face.material) ? 1U : 0U;
    }
    for (const std::size_t index : main.translucentModelIndices) {
        const Tile& tile = inputs_.game.frameData.tiles[index];
        stats_.preparedBlurModels += tile.blurBehind ? 1U : 0U;
        stats_.preparedEnergyModels += tile.effect == RenderSurfaceEffect::MirrorEnergy ||
            tile.effect == RenderSurfaceEffect::LinkedObjectAura ? 1U : 0U;
    }
}

// Begins the command buffer and records what must precede every pass: the
// uniforms of the views, font atlas updates, the water cell cache, the
// frame-start transitions of the render targets and the cloud light map.
void SceneRecordingSession::recordFrameSetup()
{
    const ScopedFrameTimer timer(recorder_.setupTimeTelemetry_);
    writeViewUniforms();
    const VkCommandBufferBeginInfo beginInfo {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
    };
    vkCheck(vkBeginCommandBuffer(commandBuffer_, &beginInfo), "vkBeginCommandBuffer failed");
    uiResources_.recordFontUpdates(commandBuffer_, frameIndex_);
    vulkanDebug::beginLabel(
        device_, commandBuffer_, "Sokoban frame", { 0.1f, 0.4f, 1.0f, 1.0f });
    gpuProfiler_.beginFrame(commandBuffer_, frameIndex_);
    occlusionQueries_.beginFrame(commandBuffer_, frameIndex_);
    const RenderFrameData& mainFrame = inputs_.game.frameData;
    waterCellCache_.record(commandBuffer_, frameIndex_,
        pipelines_.waterCells(), pipelines_.waterCellsLayout(), descriptors_.set(frameIndex_),
        mainFrame.waterSurfaces.empty() && inputs_.preview
            ? inputs_.preview->frameData : mainFrame);
    {
        const Label label(*this, "Swapchain setup", { 0.3f, 0.7f, 1.0f, 1.0f });
        swapchain_.beginFrame(commandBuffer_, stats_);
    }
    bindView(false);
    recordCloudLightMap();
}

void SceneRecordingSession::writeViewUniforms()
{
    const auto write = [this](const SceneInput& scene, bool preview,
                           std::optional<CloudLightMapArea> cloudLightMap,
                           IslandShadowCache& islandShadow,
                           const WeatherUniform* weather) {
        const RenderFrameData& frame = scene.frameData;
        SceneCamera camera = cameraFor(scene, cloudLightMap, islandShadow);
        camera.weather = weather;
        descriptors_.updateFrame(
            frameIndex_,
            frame.lighting,
            camera,
            preview,
            std::span(frame.waterRipples).first(
                std::min<std::size_t>(frame.waterRippleCount, frame.waterRipples.size())),
            std::span(frame.rockScratches).first(
                std::min(frame.rockScratchCount, frame.rockScratches.size())),
            frame.tiles,
            frame.waterSurfaces,
            frame.effectAnimationTimeSeconds,
            frame.gridOverlay);
    };
    // The cloud light map is drawn for the main view, over the board that view
    // frames and the air the island mist hangs in around it. A preview is
    // another view of another scene: the map does not cover it, and it has no
    // cloud light.
    const RenderFrameData& frame = inputs_.game.frameData;
    const FramedBoardArea board = framedBoardArea(frame);
    std::optional<WeatherUniform> weather;
    if (weatherDrawn(frame)) {
        weather = weatherFor(inputs_.game);
    }
    write(inputs_.game, false,
        cloudLightMapArea(frame.lighting, board.minimum, board.maximum,
            static_cast<float>(frame.boardDepth)),
        recorder_.islandShadow_, weather ? &*weather : nullptr);
    if (inputs_.preview) {
        write(*inputs_.preview, true, std::nullopt, recorder_.previewIslandShadow_, nullptr);
    }
}

// The weather is the main view's alone.
WeatherUniform SceneRecordingSession::weatherFor(const SceneInput& scene)
{
    const RenderFrameData& frame = scene.frameData;
    WeatherGround& ground = recorder_.weatherGround_;
    surveyWeatherGround(frame, ground);
    recorder_.weatherClock_.advance(
        frame.effectAnimationTimeSeconds, *frame.lighting.weather.board);
    WeatherUniform uniform = weatherUniform(frame, ground, recorder_.weatherClock_);
    uniform.worldFromClip = inverse(
        isoClipFromWorld(scene.prepared.isoLayout, scene.prepared.renderExtent));
    const Vec2 air = toVec2(postTargets_.weatherAir.extent());
    const Vec2 full = toVec2(swapchain_.renderExtent());
    uniform.targetSizes = { air.x, air.y, full.x, full.y };
    return uniform;
}

bool SceneRecordingSession::hasTranslucency(const SceneInput& scene) const
{
    return scene.prepared.hasTranslucentContent ||
        std::ranges::any_of(scene.prepared.opaqueModelIndices, [&](std::size_t index) {
            return models_.materialForModel(scene.frameData.tiles[index].model).policy.hasBlend;
        });
}

void SceneRecordingSession::recordGameRendering()
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Record game scene");
    {
        const ScopedFrameTimer timer(recorder_.shadowTimeTelemetry_);
        const GpuPhase phase(*this, VulkanGpuPhase::Shadows);
        recordShadowMaps(inputs_.game);
    }
    const ScopedFrameTimer timer(recorder_.sceneTimeTelemetry_);
    const GpuPhase phase(*this, VulkanGpuPhase::Scene);
    ScenePass pass {
        .scene = inputs_.game,
        .area = wholeArea(swapchain_.renderExtent()),
        .opaque = true,
        .content = mirrorPreviewOverFog_
            ? SceneContent::WithoutMirrorPreview : SceneContent::Full,
        .continued = stats_.mainSceneHasTranslucency,
        .timed = true,
    };
    {
        const GpuPhase raster(*this, VulkanGpuPhase::SceneRaster);
        recordScenePass(pass);
    }
    {
        // Publish the single-sample resolve itself. SSAO and translucent water
        // can read it directly; recordAmbientPasses restores attachment state
        // after those consumers finish.
        const GpuPhase publish(*this, VulkanGpuPhase::SceneDepthPublish);
        if (sceneDepthPublished_) {
            swapchain_.publishSceneDepth(commandBuffer_, stats_);
        }
    }
    const GpuPhase translucency(*this, VulkanGpuPhase::SceneTranslucency);
    if (stats_.mainSceneHasTranslucency) {
        recordTranslucentPasses(pass);
    }
}

// Ambient occlusion, the atmosphere, the mirror preview that is drawn over fog
// and the weather. All of them read the depth the main scene published, which is handed back
// to the rasterizer at the end.
void SceneRecordingSession::recordAmbientPasses()
{
    {
        const ScopedFrameTimer timer(recorder_.ssaoTimeTelemetry_);
        const GpuPhase phase(*this, VulkanGpuPhase::Ssao);
        const Label label(*this, "SSAO", { 0.8f, 0.4f, 1.0f, 1.0f });
        recordAmbientOcclusion();
    }
    {
        const ScopedFrameTimer timer(recorder_.atmosphereTimeTelemetry_);
        const GpuPhase phase(*this, VulkanGpuPhase::Atmosphere);
        const Label label(*this, "Volumetric atmosphere", { 0.45f, 0.70f, 1.0f, 1.0f });
        recordAtmosphere(inputs_.game, mirrorPreviewOverFog_);
    }
    {
        const GpuPhase phase(*this, VulkanGpuPhase::SceneMirrorContinuation);
        if (mirrorPreviewOverFog_) {
            const Label label(*this, "Mirror preview over fog", { 0.35f, 0.85f, 1.0f, 1.0f });
            recordScenePass({
                .scene = inputs_.game,
                .area = wholeArea(swapchain_.renderExtent()),
                .content = SceneContent::MirrorPreviewOnly,
            });
        }
    }
    {
        const GpuPhase phase(*this, VulkanGpuPhase::Weather);
        recordWeather();
    }
    if (sceneDepthPublished_) {
        swapchain_.prepareSceneDepthAttachment(commandBuffer_, stats_);
    }
}

// A second scene, inset into the finished main view.
void SceneRecordingSession::recordPreviewRendering(const SceneInput& preview)
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Record preview");
    // Preserve the completed main view before the preview replaces the inset.
    // PuzzlePreviewOverlay samples this copy to feather the main view back
    // over the preview at its perimeter.
    swapchain_.copyResolvedSceneColor(commandBuffer_, stats_);
    bindView(true);
    const VkExtent2D full = swapchain_.renderExtent();
    const auto scaled = [](uint32_t length) {
        return std::max(1U, static_cast<uint32_t>(
            static_cast<float>(length) * VulkanSceneRecorder::previewScale));
    };
    const VkExtent2D extent { scaled(full.width), scaled(full.height) };
    const bool translucency = hasTranslucency(preview);
    const bool groundFog = groundFogReadsDepth(preview.frameData);
    const ScenePass pass {
        .scene = preview,
        .area = {
            .offset = {
                static_cast<int32_t>((full.width - extent.width) / 2U),
                static_cast<int32_t>((full.height - extent.height) / 2U),
            },
            .extent = extent,
        },
        .opaque = true,
        .continued = translucency,
    };
    recordShadowMaps(preview);
    recordScenePass(pass);
    if (!translucency && !groundFog) {
        return;
    }
    swapchain_.publishSceneDepth(commandBuffer_, stats_);
    if (translucency) {
        recordTranslucentPasses(pass);
    }
    if (groundFog) {
        recordPreviewGroundFog(preview, pass.area);
    }
    swapchain_.prepareSceneDepthAttachment(commandBuffer_, stats_);
}

// What is drawn over the opaque pass of a view. Refracting water and blurred
// surfaces sample a copy of what that pass left; a preview has a copy of its
// own, so that the main view's is still there for the inset's edge.
void SceneRecordingSession::recordTranslucentPasses(ScenePass pass)
{
    swapchain_.copyResolvedSceneColor(commandBuffer_, stats_, std::nullopt, previewView_);
    const bool outlines = hasFacetedOutlines(pass.scene.frameData) ||
        showsOccludedPieces(pass.scene.frameData);
    const bool mirrorPreviewFollows = pass.content == SceneContent::WithoutMirrorPreview;
    pass.opaque = false;
    pass.continued = outlines || mirrorPreviewFollows;
    recordScenePass(pass);
    if (outlines) {
        pass.continued = mirrorPreviewFollows;
        recordLastOutlines(pass);
    }
}

void SceneRecordingSession::recordScenePass(const ScenePass& pass)
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Record scene pass");
    if (pass.opaque) {
        // Scene fragment pipelines statically reference the sampled scene
        // color binding, blur and refraction branches included. It must
        // therefore be readable even for draws that never take those branches.
        swapchain_.ensureSceneColorReadable(commandBuffer_, stats_, previewView_);
    }
    beginScenePass(pass);
    if (pass.outlineDepth) {
        const bool occluded = showsOccludedPieces(pass.scene.frameData);
        if (occluded) {
            drawPortalOpenings(pass, PortalDrawMode::OpeningDepth);
        }
        if (hasFacetedOutlines(pass.scene.frameData)) {
            drawInteractionOutlines(pass, OutlinePass::FacetedDepthMask);
            drawInteractionOutlines(pass, OutlinePass::FacetedContour);
        }
        if (occluded) {
            drawPortalOpenings(pass, PortalDrawMode::OccludedOpening);
            drawOccludedPieces(pass);
        }
    } else if (!pass.isometric()) {
        drawTopDownTiles(pass);
    } else {
        // In the order its blending needs: the faces, the models, the
        // interaction outlines over both, and last the particles.
        if (pass.opaque && pass.scene.frameData.skyCloudsEnabled) {
            drawBackground(pass);
        }
        drawFaces(pass);
        drawModels(pass);
        if (pass.opaque) {
            drawInteractionOutlines(pass, OutlinePass::OpaqueBoxes);
            drawBlurredSolidDepth(pass);
        } else if (pass.content != SceneContent::MirrorPreviewOnly) {
            drawInteractionOutlines(pass, OutlinePass::Translucent);
            if (!pass.scene.prepared.particles.empty()) {
                drawParticles(pass);
                drawFlameForegroundModels(pass);
            }
            drawDebugView(pass);
        }
    }
    vkCmdEndRendering(commandBuffer_);
}

// Which attachments load, clear, store and resolve follows from the pass.
void SceneRecordingSession::beginScenePass(const ScenePass& pass)
{
    // Alpha is the ambient mask, not an opacity: a pixel no geometry covered
    // has no ambient term to occlude, so it clears to zero and the SSAO
    // composite leaves it alone. That matters beyond the background - the 2D
    // board's opaque pass runs on the *blended* pipeline, which writes no
    // alpha at all, so the clear is the only value those pixels ever get.
    const Vec3 background = pass.scene.frameData.backgroundColor;
    const VkImageView resolveColor =
        pass.counts ? VK_NULL_HANDLE : swapchain_.resolveColorView();
    const VkRenderingAttachmentInfo color {
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = swapchain_.renderColorView(),
        .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .resolveMode = resolveColor ? VK_RESOLVE_MODE_AVERAGE_BIT : VK_RESOLVE_MODE_NONE,
        .resolveImageView = resolveColor,
        .resolveImageLayout = resolveColor
            ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
        .loadOp = pass.opaque ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD,
        .storeOp = pass.continued || !resolveColor
            ? VK_ATTACHMENT_STORE_OP_STORE : VK_ATTACHMENT_STORE_OP_DONT_CARE,
        .clearValue = { .color = { { background.x, background.y, background.z, 0.0f } } },
    };
    const VkImageView resolveDepth = pass.opaque ? swapchain_.resolveDepthView() : VK_NULL_HANDLE;
    // Without multisampling the shaders sample the attachment itself.
    const bool sampled = !pass.opaque && !pass.outlineDepth && !swapchain_.resolveDepthView();
    const VkRenderingAttachmentInfo depth {
        .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
        .imageView = pass.outlineDepth ? pass.outlineDepth : swapchain_.depthView(),
        .imageLayout = sampled ? VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL
                               : VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
        .resolveMode = resolveDepth ? VK_RESOLVE_MODE_SAMPLE_ZERO_BIT : VK_RESOLVE_MODE_NONE,
        .resolveImageView = resolveDepth,
        .resolveImageLayout = resolveDepth
            ? VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL : VK_IMAGE_LAYOUT_UNDEFINED,
        .loadOp = pass.opaque ? VK_ATTACHMENT_LOAD_OP_CLEAR : VK_ATTACHMENT_LOAD_OP_LOAD,
        // A read-only attachment is stored with NONE. STORE declares a write,
        // and this pass samples the same image.
        .storeOp = pass.counts ? VK_ATTACHMENT_STORE_OP_STORE
            : pass.outlineDepth ? VK_ATTACHMENT_STORE_OP_DONT_CARE
            : sampled ? VK_ATTACHMENT_STORE_OP_NONE : VK_ATTACHMENT_STORE_OP_STORE,
        .clearValue = { .depthStencil = { .depth = 1.0f, .stencil = 0 } },
    };
    const VkRenderingInfo rendering {
        .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
        .renderArea = pass.area,
        .layerCount = 1,
        .colorAttachmentCount = 1,
        .pColorAttachments = &color,
        .pDepthAttachment = &depth,
    };
    vkCmdBeginRendering(commandBuffer_, &rendering);
    ++stats_.renderPasses;
    beginGeometry(viewportOver(pass.area), pass.area, { .depthWrite = pass.opaque });
    vkCmdSetLineWidth(commandBuffer_,
        configuration_.wireframeEnabled ? configuration_.wireframeLineWidth : 1.0f);
}

// Everything after the scene is complete: the world transition, bloom, the
// tonemap into the display image, the UI over it, and the hand-over to
// presentation. Ends the command buffer.
void SceneRecordingSession::recordOutput()
{
    const ScopedFrameTimer timer(recorder_.outputTimeTelemetry_);
    {
        const GpuPhase phase(*this, VulkanGpuPhase::Output);
        recordWorldTransition();
        // The scene is complete. Bloom, the tonemap, the blit, the game
        // viewport and the capture all assume the scene target is readable and
        // the display image is a color attachment from here on.
        swapchain_.beginOutput(commandBuffer_, stats_);
        recordBloom();
        recordTonemap();
        {
            const Label label(*this, "UI composition", { 0.9f, 0.9f, 0.2f, 1.0f });
            // The passes above may use the preview's snapshot, but the inset's
            // UI feather must sample the main view preserved before it.
            bindView(false);
            const uint32_t image = inputs_.imageIndex;
            const OverlayTarget swapchainImage {
                .image = swapchain_.image(image),
                .view = swapchain_.imageView(image),
                .extent = swapchain_.extent(),
                .fresh = configuration_.developerWorkspaceVisible,
            };
            if (configuration_.developerWorkspaceVisible) {
                // Compose the game's own UI onto the tonemapped display image,
                // then publish that image for ImGui's dockable Game Viewport.
                // The swapchain is reserved for the docking workspace itself.
                //
                // The UI belongs on this side of the tonemap in both paths: it
                // is authored in display colors and would otherwise be graded
                // along with the scene.
                recordOverlay({
                    .image = swapchain_.displayColorImage(),
                    .view = swapchain_.displayColorView(),
                    .extent = swapchain_.displayExtent(),
                }, true, false);
                swapchain_.publishDisplayColor(commandBuffer_, stats_);
                swapchain_.prepareSwapchainForUi(commandBuffer_, image, stats_);
                recordOverlay(swapchainImage, false, true);
            } else {
                swapchain_.upscaleSceneToSwapchain(commandBuffer_, image, stats_,
                    sceneDestination(inputs_.uiDrawData, swapchain_.extent()));
                recordOverlay(swapchainImage, true, true);
            }
        }
        const Label label(*this, "Present transition", { 0.3f, 0.7f, 1.0f, 1.0f });
        swapchain_.endFrame(commandBuffer_, inputs_.imageIndex, stats_);
    }
    gpuProfiler_.endFrame(commandBuffer_, frameIndex_);
    vulkanDebug::endLabel(device_, commandBuffer_);
    vkCheck(vkEndCommandBuffer(commandBuffer_), "vkEndCommandBuffer failed");
}

void SceneRecordingSession::bindView(bool preview)
{
    previewView_ = preview;
    const std::array<VkDescriptorSet, 2> sets {
        descriptors_.set(frameIndex_, preview),
        descriptors_.textureSet(frameIndex_),
    };
    vkCmdBindDescriptorSets(commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS,
        pipelines_.layout(), 0, static_cast<uint32_t>(sets.size()), sets.data(), 0, nullptr);
}

void SceneRecordingSession::bindPipeline(RenderPipeline pipeline)
{
    if (pipeline != boundPipeline_) {
        vkCmdBindPipeline(
            commandBuffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_[pipeline]);
        ++stats_.pipelineBinds;
        boundPipeline_ = pipeline;
    }
}

void SceneRecordingSession::beginGeometry(
    const VkViewport& viewport, const VkRect2D& area, DrawState state)
{
    vkCmdSetViewport(commandBuffer_, 0, 1, &viewport);
    vkCmdSetScissor(commandBuffer_, 0, 1, &area);
    // Every pipeline of geometry keeps its topology dynamic, and all of them
    // draw triangles. The full-screen pipelines have a static one, and each of
    // those runs in a pass of its own, so once for a pass is enough.
    vkCmdSetPrimitiveTopology(commandBuffer_, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
    vkCmdSetLineWidth(commandBuffer_, 1.0f);
    drawState_.reset();
    setDrawState(state);
}

void SceneRecordingSession::setDrawState(DrawState state)
{
    const auto changed = [&](auto DrawState::* member) {
        return !drawState_ || (*drawState_).*member != state.*member;
    };
    if (changed(&DrawState::cullMode)) {
        vkCmdSetCullMode(commandBuffer_, state.cullMode);
    }
    if (changed(&DrawState::frontFace)) {
        vkCmdSetFrontFace(commandBuffer_, state.frontFace);
    }
    if (changed(&DrawState::depthTest)) {
        vkCmdSetDepthTestEnable(commandBuffer_, state.depthTest ? VK_TRUE : VK_FALSE);
    }
    if (changed(&DrawState::depthWrite)) {
        vkCmdSetDepthWriteEnable(commandBuffer_, state.depthWrite ? VK_TRUE : VK_FALSE);
    }
    if (changed(&DrawState::depthCompare)) {
        vkCmdSetDepthCompareOp(commandBuffer_, state.depthCompare);
    }
    drawState_ = state;
}

void SceneRecordingSession::pushConstants(
    const void* data, std::size_t bytes, std::size_t offset) const
{
    vkCmdPushConstants(commandBuffer_, pipelines_.layout(),
        VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
        static_cast<uint32_t>(offset), static_cast<uint32_t>(bytes), data);
}

void SceneRecordingSession::bindMesh(VkBuffer vertices, VkDeviceSize vertexOffset,
    VkBuffer indices, VkDeviceSize indexOffset) const
{
    vkCmdBindVertexBuffers(commandBuffer_, 0, 1, &vertices, &vertexOffset);
    vkCmdBindIndexBuffer(commandBuffer_, indices, indexOffset, VK_INDEX_TYPE_UINT32);
}

} // namespace sokoban
