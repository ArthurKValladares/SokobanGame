#include "engine/render/VulkanSceneRecorder.hpp"
#include "engine/render/VulkanUiResources.hpp"
#include "engine/render/VulkanWaterCellCache.hpp"

#include "engine/Profiler.hpp"
#include "engine/render/AtmosphereMath.hpp"
#include "engine/render/BackgroundIslandBake.hpp"
#include "engine/render/BackgroundIslands.hpp"
#include "engine/render/BloomConfig.hpp"
#include "engine/render/VulkanDebugUtils.hpp"
#include "engine/render/VulkanAtmospherePass.hpp"
#include "engine/render/VulkanCloudLightPass.hpp"
#include "engine/render/VulkanBloomPass.hpp"
#include "engine/render/VulkanGpuProfiler.hpp"
#include "engine/render/MirrorConfig.hpp"
#include "engine/render/LightingConfig.hpp"
#include "engine/render/FogOfWarConfig.hpp"
#include "engine/render/OpaqueDrawSorter.hpp"
#include "engine/render/OutlineConfig.hpp"
#include "engine/render/DrawInstanceBudget.hpp"
#include "engine/render/GroundRimGeometry.hpp"
#include "engine/render/GroundDebris.hpp"
#include "engine/render/SceneConfig.hpp"
#include "engine/render/SceneDrawLanes.hpp"
#include "engine/render/RendererConfig.hpp"
#include "engine/render/WaterConfig.hpp"
#include "engine/render/VulkanModelResources.hpp"
#include "engine/render/VulkanGroundChunkCache.hpp"
#include "engine/render/VulkanPipelineFactory.hpp"
#include "engine/render/VulkanRenderConstants.hpp"
#include "engine/render/VulkanResourceUtils.hpp"
#include "engine/render/VulkanSceneDescriptors.hpp"
#include "engine/render/VulkanShadowPass.hpp"
#include "engine/render/VulkanSsaoPass.hpp"
#include "engine/render/VulkanSwapchainResources.hpp"
#include "engine/ui/FontAtlas.hpp"

#if SOKOBAN_ENABLE_DEBUG_UI
#include <imgui.h>
#include <imgui_impl_vulkan.h>
#endif

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <optional>
#include <vector>
#include <cstdint>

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

static_assert(config::textureDescriptorCapacityCeiling <= groundTextureHandleMask);

// A model draw passes its authored material mode straight through, so the
// first three DrawMaterialMode values have to keep agreeing with the manifest
// enum. Nothing else forces that: they are declared in different headers for
// different reasons.
static_assert(static_cast<uint32_t>(DrawMaterialMode::Untextured)
    == static_cast<uint32_t>(ModelMaterialMode::Untextured));
static_assert(static_cast<uint32_t>(DrawMaterialMode::ManifestTexture)
    == static_cast<uint32_t>(ModelMaterialMode::SingleTexture));
static_assert(static_cast<uint32_t>(DrawMaterialMode::GltfMaterial)
    == static_cast<uint32_t>(ModelMaterialMode::PrimitiveMaterials));

// Keep this switch exhaustive so each new UI command has an explicit shading path.
[[nodiscard]] constexpr DrawMaterialMode uiDrawMaterialMode(const UiDrawCommand& command)
{
    switch (command.kind) {
    case UiDrawKind::FontGlyph:
        return DrawMaterialMode::FontGlyph;
    case UiDrawKind::SceneImage:
        return DrawMaterialMode::SceneImage;
    case UiDrawKind::TextureImage:
        return DrawMaterialMode::TextureImage;
    case UiDrawKind::PanelPaper:
        return DrawMaterialMode::PanelArtwork;
    case UiDrawKind::ColorGradient:
        return DrawMaterialMode::UiColorGradient;
    case UiDrawKind::LatticeSurface:
        return DrawMaterialMode::UiLatticeSurface;
    case UiDrawKind::Solid:
        return command.paper == UiPaper::Flat ?
            DrawMaterialMode::Untextured : DrawMaterialMode::UiLatticeSurface;
    case UiDrawKind::Line:
        break;
    }
    return DrawMaterialMode::Untextured;
}

// Include the shadow in the same quad as its face. Keep the UI's layout,
// clipping and interaction coordinates independent of the material.
[[nodiscard]] constexpr float paperPadding(const UiDrawCommand& command)
{
    switch (command.paper) {
    case UiPaper::Sheet: return 30.0f * command.paperScale;
    case UiPaper::Focused:
    case UiPaper::Hovered:
    case UiPaper::Raised: return 9.0f * command.paperScale;
    case UiPaper::Handle:
    case UiPaper::Strip:
    case UiPaper::Swatch: return 6.0f * command.paperScale;
    default: return 0.0f;
    }
}

[[nodiscard]] VkRect2D uiScissor(UiRect clip, Vec2 viewport, VkExtent2D target)
{
    // The UI pipeline is single sampled. Keep pixels whose centers fall
    // inside the logical, half-open clip, even when the target is scaled.
    const auto pixelEdge = [](float edge, float logicalExtent, uint32_t targetExtent) {
        const double extent = static_cast<double>(targetExtent);
        const double scaled = static_cast<double>(edge) / logicalExtent * extent;
        return static_cast<int32_t>(std::ceil(std::clamp(scaled, 0.0, extent) - 0.5));
    };
    const int32_t left = pixelEdge(clip.position.x, viewport.x, target.width);
    const int32_t top = pixelEdge(clip.position.y, viewport.y, target.height);
    const int32_t right = pixelEdge(clip.position.x + clip.size.x, viewport.x, target.width);
    const int32_t bottom = pixelEdge(clip.position.y + clip.size.y, viewport.y, target.height);
    return {
        .offset = { left, top },
        .extent = {
            static_cast<uint32_t>(std::max(0, right - left)),
            static_cast<uint32_t>(std::max(0, bottom - top)),
        },
    };
}

[[nodiscard]] std::optional<VkRect2D> sceneDestination(const UiDrawData& ui, VkExtent2D target)
{
    if (!ui.sceneViewport) return std::nullopt;
    if (ui.viewportSize.x <= 0.0f || ui.viewportSize.y <= 0.0f) return VkRect2D {};
    return uiScissor(*ui.sceneViewport, ui.viewportSize, target);
}

double elapsedMilliseconds(std::chrono::steady_clock::time_point start)
{
    return std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - start).count();
}

RenderPhaseTiming renderPhaseTiming(const FrameTimeSummary& summary)
{
    return {
        .available = summary.available(),
        .samples = summary.sampleCount,
        .latestMilliseconds = summary.latestMilliseconds,
        .averageMilliseconds = summary.averageMilliseconds,
        .minimumMilliseconds = summary.minimumMilliseconds,
        .medianMilliseconds = summary.medianMilliseconds,
        .p95Milliseconds = summary.p95Milliseconds,
        .p99Milliseconds = summary.p99Milliseconds,
        .maximumMilliseconds = summary.maximumMilliseconds,
        .standardDeviationMilliseconds =
            summary.standardDeviationMilliseconds,
    };
}

std::array<Vec4, 4> matrixColumns(const Mat4& matrix)
{
    return {
        Vec4 { at(matrix, 0, 0), at(matrix, 1, 0),
            at(matrix, 2, 0), at(matrix, 3, 0) },
        Vec4 { at(matrix, 0, 1), at(matrix, 1, 1),
            at(matrix, 2, 1), at(matrix, 3, 1) },
        Vec4 { at(matrix, 0, 2), at(matrix, 1, 2),
            at(matrix, 2, 2), at(matrix, 3, 2) },
        Vec4 { at(matrix, 0, 3), at(matrix, 1, 3),
            at(matrix, 2, 3), at(matrix, 3, 3) },
    };
}

bool baseAtmosphereSamplesSceneDepth(
    const RenderFrameData::Lighting::Atmosphere& atmosphere)
{
    return atmosphere.enabled &&
        atmosphere.density > 0.0f &&
        atmosphere.maxDistance > 0.0f &&
        atmosphere.scatteringStrength > 0.0f;
}

// The mist needs a board to hang under as well as a medium worth marching.
bool islandMistSamplesSceneDepth(const RenderFrameData& frameData)
{
    const RenderFrameData::Lighting::IslandMist& mist =
        frameData.lighting.islandMist;
    return mist.enabled &&
        mist.density > 0.0f &&
        mist.depth > 0.0f &&
        mist.scatteringStrength > 0.0f &&
        mist.sampleCount > 0 &&
        frameData.boardWidth > 0 &&
        frameData.boardHeight > 0;
}

bool groundFogSamplesSceneDepth(const RenderFrameData& frameData)
{
    return frameData.lighting.groundFog > 0.0f &&
        frameData.viewMode == RenderViewMode::Isometric3D && frameData.boardWidth && frameData.boardHeight;
}

bool atmosphereSamplesSceneDepth(const RenderFrameData& frameData)
{
    return baseAtmosphereSamplesSceneDepth(frameData.lighting.atmosphere) ||
        groundFogSamplesSceneDepth(frameData) ||
        islandMistSamplesSceneDepth(frameData) ||
        !frameData.overworldFogVolumes.empty();
}

// How a bounded medium is shaped and animated. The fog of war and the island
// mist each fill one in; the medium that fills the view has none.
struct AtmosphereVolumeStyle {
    // Density fades to nothing over this distance inside the box's sides.
    float edgeFadeDistance = 0.0f;
    // Thinning per world unit below the medium's base height.
    float depthFalloff = 0.0f;
    // The share of the frame's ambient light the medium scatters.
    float ambientScale = 1.0f;
    // At one the medium's thickness is measured straight down: a ray that
    // crosses it at a slant gathers no more of it than a vertical one. At
    // zero it is measured along the ray, as a real medium's is.
    float verticalThickness = 0.0f;
    // How far the sun's shadow spreads in the medium for each world unit
    // under its base height. See sunVisibility in atmosphere.frag.glsl.
    float shadowSoftening = 0.0f;
    // A medium dense enough to be read as a surface takes the cloud light as
    // a surface does: at the surfaces' strength, and without the rays.
    bool readsAsSurface = false;
    float noiseScale = 0.0f;
    float noiseStrength = 0.0f;
    // Noise drift so far: the effect clock times the field's speed.
    float noiseOffset = 0.0f;
    float colorNoiseScale = 0.0f;
    float colorNoiseStrength = 0.0f;
    float colorNoiseOffset = 0.0f;
};

VkRect2D atmosphereIntegrationRect(
    VkRect2D fullResolutionRect,
    VkExtent2D fullExtent,
    VkExtent2D integrationExtent)
{
    const uint64_t sourceRight =
        static_cast<uint64_t>(fullResolutionRect.offset.x) +
        fullResolutionRect.extent.width;
    const uint64_t sourceBottom =
        static_cast<uint64_t>(fullResolutionRect.offset.y) +
        fullResolutionRect.extent.height;
    uint32_t left = static_cast<uint32_t>(
        static_cast<uint64_t>(fullResolutionRect.offset.x) *
        integrationExtent.width / fullExtent.width);
    uint32_t top = static_cast<uint32_t>(
        static_cast<uint64_t>(fullResolutionRect.offset.y) *
        integrationExtent.height / fullExtent.height);
    uint32_t right = static_cast<uint32_t>(
        (sourceRight * integrationExtent.width + fullExtent.width - 1U) /
        fullExtent.width);
    uint32_t bottom = static_cast<uint32_t>(
        (sourceBottom * integrationExtent.height + fullExtent.height - 1U) /
        fullExtent.height);
    // The full-resolution composite gathers a 3x3 neighborhood centred on
    // each pixel, which reaches one integration texel to either side.
    // Retain two around the projected silhouette so that every gathered
    // sample has been refreshed for this medium: one for that reach, and
    // one because the two extents are not an exact ratio of each other.
    constexpr uint32_t margin = 2;
    left = left > margin ? left - margin : 0U;
    top = top > margin ? top - margin : 0U;
    right = std::min(right + margin, integrationExtent.width);
    bottom = std::min(bottom + margin, integrationExtent.height);
    return {
        .offset = {
            static_cast<int32_t>(left),
            static_cast<int32_t>(top),
        },
        .extent = {
            right - left,
            bottom - top,
        },
    };
}

bool hasMirrorPreview(const RenderFrameData& frameData)
{
    return std::ranges::any_of(frameData.tiles, [](const auto& tile) {
        return !tile.isResizePreview && tile.effect == RenderSurfaceEffect::MirrorEnergy;
    }) || std::ranges::any_of(frameData.isoFaces, [](const auto& face) {
        return !face.isResizePreview && face.effect == RenderSurfaceEffect::MirrorEnergy;
    });
}

std::array<Vec4, 4> affineTransformColumns(
    Vec4 origin,
    Vec4 xPoint,
    Vec4 yPoint,
    Vec4 zPoint)
{
    return {
        subtract(xPoint, origin),
        subtract(yPoint, origin),
        subtract(zPoint, origin),
        origin,
    };
}

Vec4 projectPointShadow(
    const RenderFrameData::PointLight& light,
    uint32_t cubeFace,
    Vec3 point)
{
    static constexpr std::array<Vec3, 6> forward {
        Vec3 { 1.0f, 0.0f, 0.0f }, Vec3 { -1.0f, 0.0f, 0.0f },
        Vec3 { 0.0f, 1.0f, 0.0f }, Vec3 { 0.0f, -1.0f, 0.0f },
        Vec3 { 0.0f, 0.0f, 1.0f }, Vec3 { 0.0f, 0.0f, -1.0f },
    };
    static constexpr std::array<Vec3, 6> right {
        Vec3 { 0.0f, 0.0f, -1.0f }, Vec3 { 0.0f, 0.0f, 1.0f },
        Vec3 { 1.0f, 0.0f, 0.0f }, Vec3 { 1.0f, 0.0f, 0.0f },
        Vec3 { 1.0f, 0.0f, 0.0f }, Vec3 { -1.0f, 0.0f, 0.0f },
    };
    static constexpr std::array<Vec3, 6> up {
        Vec3 { 0.0f, -1.0f, 0.0f }, Vec3 { 0.0f, -1.0f, 0.0f },
        Vec3 { 0.0f, 0.0f, 1.0f }, Vec3 { 0.0f, 0.0f, -1.0f },
        Vec3 { 0.0f, -1.0f, 0.0f }, Vec3 { 0.0f, -1.0f, 0.0f },
    };
    const Vec3 relative {
        point.x - light.position.x,
        point.y - light.position.y,
        point.z - light.position.z,
    };
    const auto dot3 = [](Vec3 a, Vec3 b) {
        return a.x * b.x + a.y * b.y + a.z * b.z;
    };
    const float depth = dot3(relative, forward[cubeFace]);
    const float nearPlane = config::pointShadowNearPlane;
    const float farPlane = std::max(light.range, nearPlane + 0.001f);
    const float denominator = farPlane - nearPlane;
    return {
        dot3(relative, right[cubeFace]),
        dot3(relative, up[cubeFace]),
        farPlane / denominator * depth -
            farPlane * nearPlane / denominator,
        depth,
    };
}

Vec3 transformModelPoint(
    const ModelTransformPoints& transform,
    Vec3 point)
{
    const Vec3 xAxis = subtract(transform.xPoint, transform.origin);
    const Vec3 yAxis = subtract(transform.yPoint, transform.origin);
    const Vec3 zAxis = subtract(transform.zPoint, transform.origin);
    return add(
        transform.origin,
        add(
            multiply(xAxis, point.x),
            add(
                multiply(yAxis, point.y),
                multiply(zAxis, point.z))));
}

Aabb modelWorldBounds(const RenderFrameData::Tile& tile, const Aabb& bounds)
{
    if (!bounds.valid()) {
        return {};
    }
    const ModelTransformPoints transform =
        IsoScenePreparer::modelTransformPoints(tile);
    Aabb result;
    Aabb visualBounds = bounds;
    if (hasAnimatedGroundDebris(tile)) {
        const Vec3 margin { groundDebrisHorizontalAmplitude,
            groundDebrisHorizontalAmplitude, groundDebrisVerticalAmplitude };
        visualBounds.minimum = visualBounds.minimum - margin;
        visualBounds.maximum = visualBounds.maximum + margin;
    }
    for (Vec3 corner : corners(visualBounds)) {
        result = expand(result, transformModelPoint(transform, corner));
    }
    return result;
}

struct RecorderModelCandidate {
    std::size_t tileIndex = 0;
    MaterialAlphaSelection alphaSelection = MaterialAlphaSelection::All;
    float depth = 0.0f;
    std::size_t sourceOrder = 0;
};

struct RecorderModelDraw {
    const RenderFrameData::Tile* tile = nullptr;
    VulkanModelResources::MeshView mesh {};
    GpuDrawInstance constants {};
    ModelMaterialPolicy materialPolicy {};
    VkPipeline pipeline = VK_NULL_HANDLE;
    uint32_t pipelineRank = 0;
    std::array<uint32_t, 29> batchState {};
    bool mirrorGhost = false;
    bool skinned = false;
};

} // namespace

struct VulkanSceneRecorder::Scratch {
    std::vector<RecorderModelCandidate> modelCandidates;
    std::vector<RecorderModelDraw> modelDraws;
    std::vector<OpaqueDrawSortItem> orderedModelDraws;
    std::vector<OpaqueDrawBatch> modelBatches;

    [[nodiscard]] uint64_t capacityBytes() const
    {
        return modelCandidates.capacity() * sizeof(RecorderModelCandidate) +
            modelDraws.capacity() * sizeof(RecorderModelDraw) +
            orderedModelDraws.capacity() * sizeof(OpaqueDrawSortItem) +
            modelBatches.capacity() * sizeof(OpaqueDrawBatch);
    }
};

struct VulkanSceneRecorder::DebugLabelFont {
    std::array<FontGlyph, 95> glyphs;
    float pixelHeight = 0.0f;
    float ascent = 0.0f;
    float lineHeight = 0.0f;
};

void VulkanSceneRecorder::setDebugLabelFont(const FontAtlas& font)
{
    // Retain only metrics and UVs; the uploaded font texture supplies pixels.
    // This also avoids borrowing the constructor caller's FontAtlas lifetime.
    debugLabelFont_ = std::make_unique<DebugLabelFont>();
    for (std::size_t index = 0; index < debugLabelFont_->glyphs.size(); ++index) {
        debugLabelFont_->glyphs[index] = font.glyph(static_cast<char>(index + 32));
    }
    debugLabelFont_->pixelHeight = font.pixelHeight();
    debugLabelFont_->ascent = font.ascent();
    debugLabelFont_->lineHeight = font.lineHeight();
}

VulkanSceneRecorder::VulkanSceneRecorder()
    : scratch_(std::make_unique<Scratch>())
    , recordingArena_(std::make_unique<FrameArena>(
          "scene recording", backgroundIslandFieldArenaBytes()))
{
}

VulkanSceneRecorder::~VulkanSceneRecorder() = default;

namespace {

void renderDebugUi(VkCommandBuffer commandBuffer)
{
#if SOKOBAN_ENABLE_DEBUG_UI
    ImGui_ImplVulkan_RenderDrawData(
        ImGui::GetDrawData(), commandBuffer);
#else
    (void)commandBuffer;
#endif
}

} // namespace

class SceneRecordingSession {
    static FrameArena& freshArena(FrameArena& arena)
    {
        arena.reset();
        return arena;
    }

public:
    SceneRecordingSession(
        VulkanSceneRecorder::Resources resources,
        const VulkanSceneRecorder::FrameConfiguration& configuration,
        const VulkanSceneRecorder& recorder)
        : device_(resources.device)
        , gpuProfiler_(resources.gpuProfiler)
        , swapchain_(resources.swapchain)
        , shadowPass_(resources.shadowPass)
        , cloudLightPass_(resources.cloudLightPass)
        , ssaoPass_(resources.ssaoPass)
        , atmospherePass_(resources.atmospherePass)
        , bloomPass_(resources.bloomPass)
        , waterCellCache_(resources.waterCellCache)
        , descriptors_(resources.sceneDescriptors)
        , pipelines_(resources.pipelines)
        , models_(resources.modelResources)
        , groundChunks_(resources.groundChunkResources)
        , uiResources_(resources.uiResources)
        , debugLabelFont_(recorder.debugLabelFont_.get())
        , configuration_(configuration)
        , pointShadowFaceCache_(recorder.pointShadowFaceCache_)
        , islandShadow_(recorder.islandShadow_)
        , previewIslandShadow_(recorder.previewIslandShadow_)
        , pointShadowModelStateScratch_(
              recorder.pointShadowModelStateScratch_)
        , pointShadowCacheEnabled_(recorder.pointShadowCacheEnabled_)
        , scratch_(*recorder.scratch_)
        , scratchReuseEnabled_(recorder.scratchReuseEnabled_)
        , setupTimeTelemetry_(recorder.setupTimeTelemetry_)
        , gameTimeTelemetry_(recorder.gameTimeTelemetry_)
        , shadowTimeTelemetry_(recorder.shadowTimeTelemetry_)
        , sceneTimeTelemetry_(recorder.sceneTimeTelemetry_)
        , ssaoTimeTelemetry_(recorder.ssaoTimeTelemetry_)
        , atmosphereTimeTelemetry_(recorder.atmosphereTimeTelemetry_)
        , previewTimeTelemetry_(recorder.previewTimeTelemetry_)
        , outputTimeTelemetry_(recorder.outputTimeTelemetry_)
        , backgroundIslandField_(freshArena(*recorder.recordingArena_))
    {
    }

    // One frame, start to finish. Each stage below records into the same
    // command buffer and adds to stats_.
    RenderStats record(const VulkanSceneRecorder::FrameInputs& inputs)
    {
        SOKOBAN_PROFILE_SCOPE("Renderer.Command recording");
        const VkCommandBuffer commandBuffer = inputs.commandBuffer;
        const RenderFrameData& frameData = inputs.game.frameData;
        const PreparedRenderScene& scene = inputs.game.prepared;
        const auto* const preview =
            inputs.preview ? &*inputs.preview : nullptr;
        const RenderFrameData* const previewFrameData =
            preview ? &preview->frameData : nullptr;
        const PreparedRenderScene* const previewScene =
            preview ? &preview->prepared : nullptr;
        beginFrameStats(inputs);
        recordFrameSetup(inputs);

        const auto gameStart = std::chrono::steady_clock::now();
        const bool mainHasTranslucency =
            scene.hasTranslucentContent ||
            hasAuthoredBlendMaterials(frameData, scene);
        const bool mirrorPreviewOverFog =
            !frameData.overworldFogVolumes.empty() &&
            hasMirrorPreview(frameData) &&
            frameData.lighting.ambientOcclusion.debug ==
                RenderFrameData::Lighting::AmbientOcclusion::Debug::Off;
        const bool mainDepthPublished =
            VulkanSsaoPass::samplesSceneDepth(
                frameData.lighting.ambientOcclusion) ||
            atmosphereSamplesSceneDepth(frameData) ||
            mainHasTranslucency;
        const bool ssaoColorSnapshotCopied =
            VulkanSsaoPass::samplesSceneDepth(
                frameData.lighting.ambientOcclusion);
        stats_.mainSceneHasTranslucency = mainHasTranslucency;
        stats_.ssaoColorSnapshotCopied = ssaoColorSnapshotCopied;
        vulkanDebug::beginLabel(
            device_, commandBuffer, "Game rendering", { 0.2f, 0.9f, 0.4f, 1.0f });
        recordGameRendering(
            commandBuffer,
            swapchain_.renderColorView(),
            swapchain_.resolveColorView(),
            frameData,
            scene,
            mirrorPreviewOverFog);
        vulkanDebug::endLabel(device_, commandBuffer);
        gameTimeTelemetry_.record(elapsedMilliseconds(gameStart));

        recordAmbientPasses(
            commandBuffer, frameData, scene, mirrorPreviewOverFog,
            mainDepthPublished, ssaoColorSnapshotCopied);
        if (previewFrameData && previewScene) {
            // Preserve the completed main view before the preview replaces
            // the inset. PuzzlePreviewOverlay samples this copy to feather
            // the main view back over the preview at its perimeter.
            const auto previewStart = std::chrono::steady_clock::now();
            vulkanDebug::beginLabel(
                device_, commandBuffer, "Preview rendering", { 1.0f, 0.7f, 0.2f, 1.0f });
            swapchain_.copyResolvedSceneColor(commandBuffer, stats_);
            recordPreviewRendering(
                commandBuffer,
                swapchain_.renderColorView(),
                swapchain_.resolveColorView(),
                *previewFrameData,
                *previewScene);
            vulkanDebug::endLabel(device_, commandBuffer);
            previewTimeTelemetry_.record(
                elapsedMilliseconds(previewStart));
        }
        recordOutput(inputs);
        return stats_;
    }

    // Starts stats_ over for this frame: what the renderer was configured
    // with, what was prepared, and how many draw instances the point shadows
    // may borrow.
    void beginFrameStats(const VulkanSceneRecorder::FrameInputs& inputs)
    {
        const RenderFrameData& frameData = inputs.game.frameData;
        const PreparedRenderScene& scene = inputs.game.prepared;
        const auto* const preview =
            inputs.preview ? &*inputs.preview : nullptr;
        const RenderFrameData* const previewFrameData =
            preview ? &preview->frameData : nullptr;
        const PreparedRenderScene* const previewScene =
            preview ? &preview->prepared : nullptr;
        const UiDrawData& uiDrawData = inputs.uiDrawData;
        const VkExtent2D extent = swapchain_.extent();
        const VkExtent2D renderExtent = swapchain_.renderExtent();
        const VkExtent2D ssaoExtent = ssaoPass_.aoExtent();
        const VkExtent2D atmosphereExtent = atmospherePass_.extent();
        const auto unavailableModelCount = [this](
                                               const RenderFrameData& data,
                                               const PreparedRenderScene& prepared) {
            uint32_t result = 0;
            const auto countUnavailable = [&](std::size_t tileIndex) {
                if (!models_.tileReadyForDraw(
                        data.tiles[tileIndex],
                        configuration_.descriptorFrameIndex)) {
                    ++result;
                }
            };
            for (std::size_t tileIndex : prepared.opaqueModelIndices) {
                countUnavailable(tileIndex);
            }
            for (std::size_t tileIndex : prepared.translucentModelIndices) {
                countUnavailable(tileIndex);
            }
            return result;
        };
        stats_ = {
            .frameIndex = configuration_.statsFrameIndex,
            .totalTiles = static_cast<uint32_t>(
                frameData.tiles.size() + frameData.waterSurfaces.size() +
                (previewFrameData
                    ? previewFrameData->tiles.size() +
                        previewFrameData->waterSurfaces.size()
                    : 0)),
            .scenePreparations = previewFrameData ? 2U : 1U,
            .preparedIsoFaces =
                static_cast<uint32_t>(scene.isoFaces.size() +
                    (previewScene ? previewScene->isoFaces.size() : 0)),
            .preparedShadowFaces =
                static_cast<uint32_t>(scene.shadowFaces.size() +
                    (previewScene ? previewScene->shadowFaces.size() : 0)),
            .pointShadowFaceCandidates = scene.pointShadowFaceCandidates,
            .pointShadowFacesInRange = scene.pointShadowFacesInRange,
            .pointShadowFacesCulled = scene.pointShadowFacesCulled,
            .preparedModels = static_cast<uint32_t>(
                scene.opaqueModelIndices.size() +
                scene.translucentModelIndices.size() +
                (previewScene
                    ? previewScene->opaqueModelIndices.size() +
                        previewScene->translucentModelIndices.size()
                    : 0)),
            .unavailableModels = unavailableModelCount(frameData, scene) +
                (previewFrameData && previewScene
                    ? unavailableModelCount(*previewFrameData, *previewScene)
                    : 0),
            .preparedParticles =
                static_cast<uint32_t>(scene.particles.size() +
                    (previewScene ? previewScene->particles.size() : 0)),
            .persistentRenderables = static_cast<uint32_t>(
                scene.renderables.size() +
                (previewScene ? previewScene->renderables.size() : 0)),
            .reusedRenderableBounds = scene.reusedRenderableBounds +
                (previewScene ? previewScene->reusedRenderableBounds : 0),
            .rebuiltRenderableBounds = scene.rebuiltRenderableBounds +
                (previewScene ? previewScene->rebuiltRenderableBounds : 0),
            .visibleRenderables = scene.visibleRenderables +
                (previewScene ? previewScene->visibleRenderables : 0),
            .culledRenderables = scene.culledRenderables +
                (previewScene ? previewScene->culledRenderables : 0),
            .swapchainWidth = extent.width,
            .swapchainHeight = extent.height,
            .swapchainImages = swapchain_.imageCount(),
            .renderWidth = renderExtent.width,
            .renderHeight = renderExtent.height,
            .ssaoWidth = ssaoExtent.width,
            .ssaoHeight = ssaoExtent.height,
            .atmosphereWidth = atmosphereExtent.width,
            .atmosphereHeight = atmosphereExtent.height,
            .renderScalePercent = static_cast<uint32_t>(
                swapchain_.renderScalePercent()),
            .activeSamples = configuration_.activeSamples,
            .wireframeLineWidth =
                configuration_.wireframeLineWidth,
            .pipelineRebuilds =
                configuration_.pipelineRebuilds,
            .swapchainRecreations =
                configuration_.swapchainRecreations,
            .swapchainRecreationDeferrals =
                configuration_.swapchainRecreationDeferrals,
            .renderResourceReconfigurations =
                configuration_.renderResourceReconfigurations,
            .presentQueueRetirementWaits =
                configuration_.presentQueueRetirementWaits,
            .retiredRenderResourceSets =
                configuration_.retiredRenderResourceSets,
            .frustumCullingEnabled = scene.frustumCullingEnabled &&
                (!previewScene || previewScene->frustumCullingEnabled),
            .wireframeEnabled =
                configuration_.wireframeEnabled,
            .rendererReconfigurationPending =
                configuration_.rendererReconfigurationPending,
        };

        stats_.preparedWaterFaces = static_cast<uint32_t>(std::ranges::count_if(
            scene.isoFaces, [](const auto& face) {
                return face.material == PreparedSurfaceMaterial::Water;
            }));
        stats_.preparedEnergyFaces = static_cast<uint32_t>(std::ranges::count_if(
            scene.isoFaces, [](const auto& face) {
                return isEnergyMaterial(face.material);
            }));
        for (const auto index : scene.translucentModelIndices) {
            const auto& tile = frameData.tiles[index];
            stats_.preparedBlurModels += tile.blurBehind ? 1U : 0U;
            stats_.preparedEnergyModels +=
                tile.effect == RenderSurfaceEffect::MirrorEnergy ||
                tile.effect == RenderSurfaceEffect::LinkedObjectAura ? 1U : 0U;
        }
        // Point-shadow quad batching borrows the ordinary draw-instance
        // buffer. Reserve a conservative upper bound for all later users so
        // a shadow-heavy frame cannot make visible scene or UI draws overflow.
        // If a light's batch does not fit beside this reserve, it retains the
        // capacity-independent push-constant path.
        pointShadowDrawInstanceReserve_ = ordinaryFrameDrawInstanceReserve(
            ordinarySceneDrawInstanceReserve(frameData, scene),
            previewFrameData && previewScene
                ? ordinarySceneDrawInstanceReserve(*previewFrameData, *previewScene) : 0,
            uiDrawData.commands.size());
        // Flame targets have one additional opaque silhouette replay. Keep
        // its entries available when point shadows borrow the instance buffer.
        pointShadowDrawInstanceReserve_ += static_cast<uint64_t>(std::ranges::count(
            frameData.tiles, true, &RenderFrameData::Tile::flameForeground));
        if (previewFrameData) {
            pointShadowDrawInstanceReserve_ += static_cast<uint64_t>(std::ranges::count(
                previewFrameData->tiles, true, &RenderFrameData::Tile::flameForeground));
        }
    }

    // Writes the per-view uniforms, begins the command buffer and records
    // what must precede every pass: font atlas updates, the water cell
    // cache and the frame-start transitions of the render targets.
    void recordFrameSetup(const VulkanSceneRecorder::FrameInputs& inputs)
    {
        const VkCommandBuffer commandBuffer = inputs.commandBuffer;
        const uint32_t imageIndex = inputs.imageIndex;
        const RenderFrameData& frameData = inputs.game.frameData;
        const PreparedRenderScene& scene = inputs.game.prepared;
        const auto* const preview =
            inputs.preview ? &*inputs.preview : nullptr;
        const RenderFrameData* const previewFrameData =
            preview ? &preview->frameData : nullptr;
        const PreparedRenderScene* const previewScene =
            preview ? &preview->prepared : nullptr;
        const auto setupStart = std::chrono::steady_clock::now();
        // The camera the whole frame renders through. Built here rather than
        // in the descriptor class so that nothing below the recorder has to
        // know what an isometric layout is.
        const auto cameraFor = [](
            const RenderFrameData& sourceFrame,
            const PreparedRenderScene& source,
            std::optional<CloudLightMapArea> cloudLightMap,
            IslandShadowCache& islandShadow) {
            // The island's shadow covers what this view sees of the plane
            // it is drawn on, as far as the board's shadow can reach.
            const std::optional<FramedBoardArea> shadowPlane = visiblePlaneArea(
                source.isoLayout, source.renderExtent,
                islandShadowPlaneHeight(sourceFrame.lighting));
            const FramedBoardArea board = framedBoardArea(sourceFrame);
            return SceneCamera {
                .clipFromWorld =
                    isoClipFromWorld(source.isoLayout, source.renderExtent),
                .shadowFromWorld = shadowClipFromWorld(source.shadowLayout),
                .position = source.isoLayout.cameraPosition,
                .nearPlane = std::max(source.isoLayout.nearestDepth, 0.001f),
                .cloudLightMap = cloudLightMap,
                .islandShadow = islandShadow.lanes(sourceFrame,
                    islandShadowView(board.minimum, board.maximum,
                        shadowPlane
                            ? std::optional<IslandShadowView> { {
                                .minimum = shadowPlane->minimum,
                                .maximum = shadowPlane->maximum,
                            } }
                            : std::nullopt)),
            };
        };
        // The cloud light map is drawn for the main view, over the board
        // that view frames and the air the island mist hangs in around it.
        // A preview that brings its own frame is another view of another
        // scene: the map does not cover it, and it has no cloud light.
        const FramedBoardArea framedBoard = framedBoardArea(frameData);
        const CloudLightMapArea cloudLightMap = cloudLightMapArea(
            frameData.lighting,
            framedBoard.minimum,
            framedBoard.maximum,
            static_cast<float>(frameData.boardDepth));
        const auto ripplesFor = [](const RenderFrameData& source) {
            return std::span<const RenderFrameData::WaterRipple>(
                source.waterRipples.data(),
                std::min<std::size_t>(source.waterRippleCount,
                    source.waterRipples.size()));
        };
        const auto scratchesFor = [](const RenderFrameData& source) {
            return std::span<const RenderFrameData::RockScratch>(
                source.rockScratches.data(),
                std::min(source.rockScratchCount, source.rockScratches.size()));
        };
        descriptors_.updateFrame(
            configuration_.descriptorFrameIndex,
            frameData.lighting,
            cameraFor(frameData, scene, cloudLightMap, islandShadow_),
            false,
            ripplesFor(frameData),
            scratchesFor(frameData),
            frameData.tiles,
            frameData.waterSurfaces,
            frameData.effectAnimationTimeSeconds,
            frameData.gridOverlay);
        descriptors_.updateFrame(
            configuration_.descriptorFrameIndex,
            previewFrameData ? previewFrameData->lighting : frameData.lighting,
            previewScene
                ? cameraFor(*previewFrameData, *previewScene, std::nullopt,
                    previewIslandShadow_)
                : cameraFor(frameData, scene, cloudLightMap, islandShadow_),
            true,
            ripplesFor(previewFrameData ? *previewFrameData : frameData),
            scratchesFor(previewFrameData ? *previewFrameData : frameData),
            (previewFrameData ? *previewFrameData : frameData).tiles,
            (previewFrameData ? *previewFrameData : frameData).waterSurfaces,
            (previewFrameData ? *previewFrameData : frameData)
                .effectAnimationTimeSeconds,
            (previewFrameData ? *previewFrameData : frameData).gridOverlay);

        const VkCommandBufferBeginInfo beginInfo {
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        };
        vkCheck(
            vkBeginCommandBuffer(commandBuffer, &beginInfo),
            "vkBeginCommandBuffer failed");
        uiResources_.recordFontUpdates(commandBuffer, configuration_.descriptorFrameIndex);
        vulkanDebug::beginLabel(
            device_, commandBuffer, "Sokoban frame", { 0.1f, 0.4f, 1.0f, 1.0f });
        gpuProfiler_.beginFrame(commandBuffer, configuration_.descriptorFrameIndex);
        const RenderFrameData& waterFrame = frameData.waterSurfaces.empty() && previewFrameData
            ? *previewFrameData : frameData;
        waterCellCache_.record(commandBuffer, configuration_.descriptorFrameIndex,
            pipelines_.waterCells(), pipelines_.waterCellsLayout(),
            descriptors_.set(configuration_.descriptorFrameIndex), waterFrame);
        vulkanDebug::beginLabel(
            device_, commandBuffer, "Swapchain setup", { 0.3f, 0.7f, 1.0f, 1.0f });
        swapchain_.beginFrame(commandBuffer, imageIndex, stats_);
        vulkanDebug::endLabel(device_, commandBuffer);
        // The scene pipelines name the cloud light map whether or not a
        // draw reads it, so it is published here, on every frame and
        // before any of them can run. Its clouds are the sky's: a frame
        // that draws no sky has an open sun.
        vulkanDebug::beginLabel(
            device_, commandBuffer, "Cloud light map", { 1.0f, 0.8f, 0.5f, 1.0f });
        cloudLightPass_.record(
            commandBuffer,
            pipelines_.cloudLightMap(),
            pipelines_.layout(),
            descriptors_.set(configuration_.descriptorFrameIndex),
            cloudLightDrawsClouds(frameData),
            stats_);
        vulkanDebug::endLabel(device_, commandBuffer);
        setupTimeTelemetry_.record(elapsedMilliseconds(setupStart));
    }

    // Ambient occlusion, the atmosphere and the mirror preview that is drawn
    // over fog. All three read the depth the main scene published, which is
    // handed back to the rasterizer at the end.
    void recordAmbientPasses(
        VkCommandBuffer commandBuffer,
        const RenderFrameData& frameData,
        const PreparedRenderScene& scene,
        bool mirrorPreviewOverFog,
        bool mainDepthPublished,
        bool ssaoColorSnapshotCopied)
    {
        const auto ssaoStart = std::chrono::steady_clock::now();
        gpuProfiler_.beginPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::Ssao);
        vulkanDebug::beginLabel(
            device_, commandBuffer, "SSAO", { 0.8f, 0.4f, 1.0f, 1.0f });
        // The composite reads the scene and writes it back, which it cannot
        // do to the attachment it is bound to. With ambient occlusion off,
        // this color snapshot and both SSAO draws stay empty.
        gpuProfiler_.beginPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::SsaoSnapshot);
        if (ssaoColorSnapshotCopied) {
            swapchain_.copyResolvedSceneColor(commandBuffer, stats_);
        }
        gpuProfiler_.endPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::SsaoSnapshot);
        ssaoPass_.record(
            commandBuffer,
            swapchain_.resolvedColorView(),
            frameData.lighting.ambientOcclusion,
            isoClipFromView(scene.isoLayout, scene.renderExtent),
            descriptorSet(),
            pipelines_.layout(),
            {
                .occlusion = pipelines_.ssao(),
                .composite = pipelines_.ssaoComposite(),
            },
            gpuProfiler_,
            configuration_.descriptorFrameIndex,
            stats_);
        vulkanDebug::endLabel(device_, commandBuffer);
        gpuProfiler_.endPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::Ssao);
        ssaoTimeTelemetry_.record(elapsedMilliseconds(ssaoStart));
        const auto atmosphereStart = std::chrono::steady_clock::now();
        gpuProfiler_.beginPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::Atmosphere);
        vulkanDebug::beginLabel(
            device_, commandBuffer, "Volumetric atmosphere",
            { 0.45f, 0.70f, 1.0f, 1.0f });
        recordAtmosphere(
            commandBuffer,
            frameData,
            isoClipFromWorld(scene.isoLayout, scene.renderExtent),
            mirrorPreviewOverFog);
        vulkanDebug::endLabel(device_, commandBuffer);
        gpuProfiler_.endPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::Atmosphere);
        atmosphereTimeTelemetry_.record(
            elapsedMilliseconds(atmosphereStart));
        gpuProfiler_.beginPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::SceneMirrorContinuation);
        if (mirrorPreviewOverFog) {
            vulkanDebug::beginLabel(
                device_, commandBuffer, "Mirror preview over fog",
                { 0.35f, 0.85f, 1.0f, 1.0f });
            recordScenePass(
                commandBuffer,
                swapchain_.renderColorView(),
                swapchain_.resolveColorView(),
                frameData,
                scene,
                ScenePassOptions {
                    .translucent = true,
                    .loadColor = true,
                    .storeColor = !swapchain_.resolveColorView(),
                    .loadDepth = true,
                    .writeDepth = false,
                    .content = SceneContent::MirrorPreviewOnly,
                },
                { .offset = { 0, 0 }, .extent = swapchain_.renderExtent() });
            vulkanDebug::endLabel(device_, commandBuffer);
        }
        gpuProfiler_.endPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::SceneMirrorContinuation);
        if (mainDepthPublished) {
            swapchain_.prepareSceneDepthAttachment(commandBuffer, stats_);
        }
    }

    // Everything after the scene is complete: the world transition, bloom,
    // the tonemap into the display image, the UI over it, and the hand-over
    // to presentation. Ends the command buffer.
    void recordOutput(const VulkanSceneRecorder::FrameInputs& inputs)
    {
        const VkCommandBuffer commandBuffer = inputs.commandBuffer;
        const uint32_t imageIndex = inputs.imageIndex;
        const RenderFrameData& frameData = inputs.game.frameData;
        const UiDrawData& uiDrawData = inputs.uiDrawData;
        const VkExtent2D extent = swapchain_.extent();
        const auto outputStart = std::chrono::steady_clock::now();
        gpuProfiler_.beginPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::Output);
        vulkanDebug::beginLabel(
            device_, commandBuffer, "Puzzle transition", { 1.0f, 0.4f, 0.2f, 1.0f });
        recordWorldTransition(
            commandBuffer, frameData.worldTransitionAmount);
        vulkanDebug::endLabel(device_, commandBuffer);
        // The scene is complete. Unconditionally, and before either output
        // pass can bail out on a missing pipeline: bloom, the tonemap, the
        // blit, the game viewport and the capture all assume the scene target
        // is readable and the display image is a colour attachment from here
        // on. Skipping the transition would make a missing pipeline present
        // as a layout error somewhere else entirely.
        swapchain_.beginOutput(commandBuffer, stats_);
        vulkanDebug::beginLabel(
            device_, commandBuffer, "Bloom", { 1.0f, 0.65f, 0.15f, 1.0f });
        recordBloom(commandBuffer, frameData.outputTransform);
        vulkanDebug::endLabel(device_, commandBuffer);
        vulkanDebug::beginLabel(
            device_, commandBuffer, "Tonemap", { 0.6f, 0.5f, 1.0f, 1.0f });
        recordTonemap(commandBuffer, frameData.outputTransform);
        vulkanDebug::endLabel(device_, commandBuffer);
        vulkanDebug::beginLabel(
            device_, commandBuffer, "UI composition", { 0.9f, 0.9f, 0.2f, 1.0f });
        // Postprocessing can reuse the preview snapshot, but the inset's
        // UI feather must sample the main view preserved before the preview.
        previewDescriptor_ = false;
        if (configuration_.developerWorkspaceVisible) {
            // Compose the game's own UI onto the tonemapped display image,
            // then publish that image for ImGui's dockable Game Viewport. The
            // swapchain is reserved for the docking workspace itself.
            //
            // The UI belongs on this side of the tonemap in both paths: it is
            // authored in display colours and would otherwise be graded along
            // with the scene.
            recordOverlayRendering(
                commandBuffer,
                swapchain_.displayColorImage(),
                swapchain_.displayColorView(),
                swapchain_.displayExtent(),
                uiDrawData,
                true,
                false,
                false,
                &inputs.game);
            swapchain_.publishDisplayColor(commandBuffer, stats_);
            swapchain_.prepareSwapchainForUi(
                commandBuffer, imageIndex, stats_);
            recordOverlayRendering(
                commandBuffer,
                swapchain_.image(imageIndex),
                swapchain_.imageView(imageIndex),
                extent,
                uiDrawData,
                false,
                true,
                true);
        } else {
            swapchain_.upscaleSceneToSwapchain(
                commandBuffer, imageIndex, stats_, sceneDestination(uiDrawData, extent));
            recordOverlayRendering(
                commandBuffer,
                swapchain_.image(imageIndex),
                swapchain_.imageView(imageIndex),
                extent,
                uiDrawData,
                true,
                true,
                false,
                &inputs.game);
        }
        vulkanDebug::endLabel(device_, commandBuffer);
        vulkanDebug::beginLabel(
            device_, commandBuffer, "Present transition", { 0.3f, 0.7f, 1.0f, 1.0f });
        swapchain_.endFrame(commandBuffer, imageIndex, stats_);
        vulkanDebug::endLabel(device_, commandBuffer);
        gpuProfiler_.endPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::Output);
        gpuProfiler_.endFrame(commandBuffer, configuration_.descriptorFrameIndex);
        vulkanDebug::endLabel(device_, commandBuffer);
        vkCheck(
            vkEndCommandBuffer(commandBuffer),
            "vkEndCommandBuffer failed");
        outputTimeTelemetry_.record(elapsedMilliseconds(outputStart));
    }

private:
    VkDescriptorSet descriptorSet() const
    {
        return descriptors_.set(
            configuration_.descriptorFrameIndex,
            previewDescriptor_);
    }

    // The flat tile shader in either blend mode. Same shaders and same
    // dynamic state, so switching between them costs one pipeline bind.
    [[nodiscard]] VkPipeline flatScenePipeline(bool opaque) const
    {
        return opaque ? pipelines_.sceneOpaque() : pipelines_.scene();
    }

    // Draws a run of quads that were written to consecutive draw-instance
    // entries. This is where T1's throughput actually comes from: the whole
    // point of moving per-draw parameters into a buffer was that neighbouring
    // faces sharing a pipeline stop needing a draw call each.
    void drawQuadRun(
        VkCommandBuffer commandBuffer,
        uint32_t firstInstance,
        uint32_t instanceCount,
        uint32_t vertexCount = 6)
    {
        if (instanceCount == 0) {
            return;
        }
        vkCmdDraw(commandBuffer, vertexCount, instanceCount, 0, firstInstance);
        ++stats_.drawCalls;
    }

    // Records one draw's parameters and returns the index a shader reads
    // them back at. Scene pipelines take everything per-draw this way now;
    // only the shadow pipelines still push it.
    [[nodiscard]] uint32_t writeDrawInstance(const GpuDrawInstance& instance)
    {
        return models_.writeDrawInstance(
            configuration_.descriptorFrameIndex, instance);
    }

    // Only the skinned-model pipeline reads this: its gl_InstanceIndex is
    // already spoken for by the skinning palette, so it cannot carry the
    // draw-instance index the way every other pipeline does.
    void pushDrawInstanceIndex(
        VkCommandBuffer commandBuffer, uint32_t drawInstance) const
    {
        const DrawInstanceIndexPushConstants indexConstants {
            .drawInstance = drawInstance,
        };
        vkCmdPushConstants(
            commandBuffer,
            pipelines_.layout(),
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(indexConstants),
            &indexConstants);
    }

    void bindDescriptorSet(VkCommandBuffer commandBuffer) const
    {
        const std::array<VkDescriptorSet, 2> sets {
            descriptorSet(),
            descriptors_.textureSet(configuration_.descriptorFrameIndex),
        };
        if (sets[0] && sets[1]) {
            vkCmdBindDescriptorSets(
                commandBuffer,
                VK_PIPELINE_BIND_POINT_GRAPHICS,
                pipelines_.layout(),
                0,
                static_cast<uint32_t>(sets.size()),
                sets.data(),
                0,
                nullptr);
        }
    }

    void recordShadowMapRendering(
        VkCommandBuffer commandBuffer,
        const RenderFrameData& frameData,
        const PreparedRenderScene& scene)
    {
        SOKOBAN_PROFILE_SCOPE("Renderer.Record shadows");
        recordDirectionalShadowMap(commandBuffer, frameData, scene);

        const std::size_t pointLightCount = std::min(
            frameData.lighting.pointLightCount,
            RenderFrameData::pointLightCapacity);
        for (std::size_t lightIndex = 0;
             lightIndex < pointLightCount;
             ++lightIndex) {
            recordPointLightShadow(commandBuffer, frameData, scene, lightIndex);
        }
        // The descriptor exposes the complete cube array. Even when no point
        // light rendered this frame, every layer must be in its declared
        // shader-read layout before any scene draw can access the descriptor.
        shadowPass_.finishPointShadows(commandBuffer, stats_);
    }

    void recordDirectionalShadowMap(
        VkCommandBuffer commandBuffer,
        const RenderFrameData& frameData,
        const PreparedRenderScene& scene)
    {
        shadowPass_.begin(
            commandBuffer, pipelines_.shadow(), stats_);
        drawShadowFaces(commandBuffer, scene.shadowLayout, scene.shadowFaces);
        drawGroundChunkShadows(commandBuffer, scene);
        VkPipeline boundModelPipeline = VK_NULL_HANDLE;
        for (std::size_t tileIndex : scene.shadowModelIndices) {
            const RenderFrameData::Tile& tile = frameData.tiles[tileIndex];
            if (!models_.tileReadyForDraw(
                    tile, configuration_.descriptorFrameIndex)) {
                continue;
            }
            const VkPipeline modelPipeline =
                models_.modelUsesGpuSkinning(tile.model)
                ? pipelines_.skinnedModelShadow()
                : pipelines_.modelShadow();
            if (boundModelPipeline != modelPipeline) {
                shadowPass_.bindModelPipeline(
                    commandBuffer,
                    modelPipeline,
                    stats_);
                bindDescriptorSet(commandBuffer);
                boundModelPipeline = modelPipeline;
            }
            drawModelShadow(
                commandBuffer,
                scene.shadowLayout,
                tile,
                frameData.effectAnimationTimeSeconds);
        }
        shadowPass_.end(commandBuffer, stats_);
    }

    // Renders the six cube faces of one point light, or keeps the cached
    // faces when nothing that casts into them changed.
    void recordPointLightShadow(
        VkCommandBuffer commandBuffer,
        const RenderFrameData& frameData,
        const PreparedRenderScene& scene,
        std::size_t lightIndex)
    {
        const RenderFrameData::PointLight& light =
            frameData.lighting.pointLights[lightIndex];
        if (!light.castsShadows || light.intensity <= 0.0f ||
            light.range <= config::pointShadowNearPlane) {
            return;
        }
        const PreparedPointShadowCasters& casters =
            scene.pointShadowCasters[lightIndex];
        std::vector<PointShadowModelState>& modelStates =
            pointShadowModelStateScratch_[lightIndex];
        const bool hasSkinnedCaster = collectPointShadowModelStates(
            frameData, light, casters, modelStates);
        if (pointShadowCacheEnabled_ && !hasSkinnedCaster &&
            pointShadowFaceCache_.reusable(
                lightIndex,
                light,
                scene.shadowFaces,
                casters.faceIndices,
                modelStates)) {
            stats_.pointShadowCubeFacesReused += 6;
            return;
        }
        drawPointShadowCubeFaces(
            commandBuffer, frameData, scene, lightIndex, light, casters, modelStates);
        stats_.pointShadowCubeFacesRendered += 6;
        if (pointShadowCacheEnabled_ && !hasSkinnedCaster) {
            pointShadowFaceCache_.markRendered(
                lightIndex,
                light,
                scene.shadowFaces,
                casters.faceIndices,
                modelStates);
        } else {
            pointShadowFaceCache_.invalidate(lightIndex);
        }
    }

    // Fills modelStates with the model casters in range of the light.
    // Returns whether any candidate is skinned, which rules out the cache.
    [[nodiscard]] bool collectPointShadowModelStates(
        const RenderFrameData& frameData,
        const RenderFrameData::PointLight& light,
        const PreparedPointShadowCasters& casters,
        std::vector<PointShadowModelState>& modelStates)
    {
        modelStates.clear();
        modelStates.reserve(casters.modelTileIndices.size());
        stats_.pointShadowModelCandidates += static_cast<uint32_t>(
            casters.modelTileIndices.size());
        const Sphere influence { light.position, light.range };
        bool hasSkinnedCaster = false;
        for (std::size_t tileIndex : casters.modelTileIndices) {
            const RenderFrameData::Tile& tile =
                frameData.tiles[tileIndex];
            const bool ready = models_.tileReadyForDraw(
                tile, configuration_.descriptorFrameIndex);
            const bool skinned =
                models_.modelUsesGpuSkinning(tile.model);
            hasSkinnedCaster = hasSkinnedCaster || skinned;
            bool inRange = true;
            // Bind-pose bounds are not conservative for skinned motion.
            // Static loaded meshes have exact local bounds and may be
            // transformed into a safe world-space range test.
            if (pointShadowCacheEnabled_ && ready &&
                !skinned) {
                const Aabb bounds = modelWorldBounds(
                    tile, models_.boundsForModel(tile.model));
                if (bounds.valid()) {
                    inRange = intersects(bounds, influence);
                }
            }
            if (!inRange) {
                ++stats_.pointShadowModelsCulled;
                continue;
            }
            ++stats_.pointShadowModelsInRange;
            modelStates.push_back({
                .tileIndex = tileIndex,
                .tile = tile,
                .ready = ready,
                .groundDebrisAnimation = groundDebrisAnimationData(
                    tile, frameData.effectAnimationTimeSeconds),
            });
            if (ready && !skinned) {
                // Neighbour residency/validation can change the selected
                // indices while this tile itself remains ready. Include
                // that effective selection in the exact shadow-cache key.
                modelStates.back().tile.groundSideMask = models_.meshForTile(
                    tile, configuration_.descriptorFrameIndex).groundSideMask;
            }
        }
        return hasSkinnedCaster;
    }

    void drawPointShadowCubeFaces(
        VkCommandBuffer commandBuffer,
        const RenderFrameData& frameData,
        const PreparedRenderScene& scene,
        std::size_t lightIndex,
        const RenderFrameData::PointLight& light,
        const PreparedPointShadowCasters& casters,
        const std::vector<PointShadowModelState>& modelStates)
    {
        const std::optional<PointShadowFaceBatch> faceBatch =
            writePointShadowFaceBatch(scene, casters);
        for (uint32_t cubeFace = 0; cubeFace < 6; ++cubeFace) {
            shadowPass_.beginPointFace(
                commandBuffer,
                static_cast<uint32_t>(lightIndex),
                cubeFace,
                pipelines_.shadow(),
                stats_);
            bindDescriptorSet(commandBuffer);
            if (faceBatch) {
                drawPointShadowFaceBatch(
                    commandBuffer,
                    static_cast<uint32_t>(lightIndex),
                    cubeFace,
                    *faceBatch);
            } else {
                for (std::size_t faceIndex : casters.faceIndices) {
                    drawPointShadowFaceUnbatched(
                        commandBuffer,
                        light,
                        cubeFace,
                        scene.shadowFaces[faceIndex]);
                }
            }
            VkPipeline pointModelPipeline = VK_NULL_HANDLE;
            for (const PointShadowModelState& state : modelStates) {
                if (!state.ready) {
                    continue;
                }
                const RenderFrameData::Tile& tile = state.tile;
                const VkPipeline modelPipeline =
                    models_.modelUsesGpuSkinning(tile.model)
                    ? pipelines_.skinnedModelShadow()
                    : pipelines_.modelShadow();
                if (pointModelPipeline != modelPipeline) {
                    shadowPass_.bindModelPipeline(
                        commandBuffer,
                        modelPipeline,
                        stats_);
                    bindDescriptorSet(commandBuffer);
                    pointModelPipeline = modelPipeline;
                }
                drawPointModelShadow(
                    commandBuffer,
                    light,
                    cubeFace,
                    tile,
                    frameData.effectAnimationTimeSeconds);
            }
            shadowPass_.endPointFace(commandBuffer);
        }
    }

    [[nodiscard]] bool hasAuthoredBlendMaterials(
        const RenderFrameData& frameData,
        const PreparedRenderScene& scene) const
    {
        return std::ranges::any_of(
            scene.opaqueModelIndices,
            [&](std::size_t tileIndex) {
                return models_.materialForModel(
                    frameData.tiles[tileIndex].model).policy.hasBlend;
            });
    }

    void recordGameRendering(
        VkCommandBuffer commandBuffer,
        VkImageView colorView,
        VkImageView resolveView,
        const RenderFrameData& frameData,
        const PreparedRenderScene& scene,
        bool mirrorPreviewOverFog)
    {
        SOKOBAN_PROFILE_SCOPE("Renderer.Record game scene");
        const bool hasTranslucency = scene.hasTranslucentContent ||
            hasAuthoredBlendMaterials(frameData, scene);
        const auto shadowStart = std::chrono::steady_clock::now();
        gpuProfiler_.beginPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::Shadows);
        if (shadowPass_.valid()) {
            recordShadowMapRendering(
                commandBuffer, frameData, scene);
        }
        gpuProfiler_.endPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::Shadows);
        shadowTimeTelemetry_.record(elapsedMilliseconds(shadowStart));
        const auto sceneStart = std::chrono::steady_clock::now();
        gpuProfiler_.beginPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::Scene);
        gpuProfiler_.beginPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::SceneRaster);
        // Scene fragment pipelines statically reference the sampled scene
        // color binding (blur/refraction branches included). It therefore
        // must remain shader-readable even when a particular opaque draw
        // will not take those branches. Rendering directly into that image
        // creates an attachment/read feedback loop and is invalid without a
        // feedback-loop layout extension.
        swapchain_.ensureSceneColorReadable(commandBuffer, stats_);
        recordScenePass(
            commandBuffer,
            colorView,
            resolveView,
            frameData,
            scene,
            ScenePassOptions {
                .translucent = false,
                .loadColor = false,
                .storeColor = hasTranslucency || !resolveView,
                .loadDepth = false,
                .writeDepth = true,
                .content = mirrorPreviewOverFog
                    ? SceneContent::WithoutMirrorPreview
                    : SceneContent::Full,
                .profileOpaqueGeometry = true,
            },
            { .offset = { 0, 0 }, .extent = swapchain_.renderExtent() });
        gpuProfiler_.endPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::SceneRaster);
        // Publish the single-sample resolve itself. SSAO and translucent
        // water can read it directly; the recorder restores attachment state
        // after those consumers finish.
        gpuProfiler_.beginPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::SceneDepthPublish);
        if (VulkanSsaoPass::samplesSceneDepth(
                frameData.lighting.ambientOcclusion) ||
            atmosphereSamplesSceneDepth(frameData) ||
            hasTranslucency) {
            swapchain_.publishSceneDepth(commandBuffer, stats_);
        }
        gpuProfiler_.endPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::SceneDepthPublish);
        gpuProfiler_.beginPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::SceneTranslucency);
        if (!hasTranslucency) {
            gpuProfiler_.endPhase(
                commandBuffer,
                configuration_.descriptorFrameIndex,
                VulkanGpuPhase::SceneTranslucency);
            gpuProfiler_.endPhase(
                commandBuffer,
                configuration_.descriptorFrameIndex,
                VulkanGpuPhase::Scene);
            sceneTimeTelemetry_.record(elapsedMilliseconds(sceneStart));
            return;
        }
        swapchain_.copyResolvedSceneColor(
            commandBuffer, stats_);
        const bool crystalOutlines = hasFacetedInteractionOutlines(frameData);
        const VkRect2D renderArea { .offset = { 0, 0 }, .extent = swapchain_.renderExtent() };
        recordScenePass(
            commandBuffer,
            colorView,
            resolveView,
            frameData,
            scene,
            ScenePassOptions {
                .translucent = true,
                .loadColor = true,
                .storeColor = crystalOutlines || !resolveView,
                .loadDepth = true,
                .writeDepth = false,
                .content = mirrorPreviewOverFog
                    ? SceneContent::WithoutMirrorPreview
                    : SceneContent::Full,
                .profileParticles = true,
            },
            renderArea);
        if (crystalOutlines) {
            recordFacetedInteractionOutlines(commandBuffer, colorView, resolveView,
                frameData, scene, renderArea);
        }
        gpuProfiler_.endPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::SceneTranslucency);
        gpuProfiler_.endPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::Scene);
        sceneTimeTelemetry_.record(elapsedMilliseconds(sceneStart));
    }

    void recordPreviewRendering(
        VkCommandBuffer commandBuffer,
        VkImageView colorView,
        VkImageView resolveView,
        const RenderFrameData& frameData,
        const PreparedRenderScene& scene)
    {
        SOKOBAN_PROFILE_SCOPE("Renderer.Record preview");
        previewDescriptor_ = true;
        const bool hasTranslucency = scene.hasTranslucentContent ||
            hasAuthoredBlendMaterials(frameData, scene);
        const VkExtent2D full = swapchain_.renderExtent();
        const VkExtent2D extent {
            std::max(1U, static_cast<uint32_t>(
                static_cast<float>(full.width) * 0.75f)),
            std::max(1U, static_cast<uint32_t>(
                static_cast<float>(full.height) * 0.75f)),
        };
        const VkRect2D inset {
            .offset = {
                static_cast<int32_t>((full.width - extent.width) / 2U),
                static_cast<int32_t>((full.height - extent.height) / 2U),
            },
            .extent = extent,
        };

        if (shadowPass_.valid()) {
            recordShadowMapRendering(commandBuffer, frameData, scene);
        }
        swapchain_.ensureSceneColorReadable(commandBuffer, stats_, true);
        recordScenePass(
            commandBuffer,
            colorView,
            resolveView,
            frameData,
            scene,
            ScenePassOptions {
                .translucent = false,
                .loadColor = false,
                .storeColor = hasTranslucency || !resolveView,
                .loadDepth = false,
                .writeDepth = true,
            },
            inset);
        const bool groundFog = groundFogSamplesSceneDepth(frameData);
        if (!hasTranslucency && !groundFog) {
            return;
        }
        swapchain_.publishSceneDepth(commandBuffer, stats_);
        if (hasTranslucency) {
            // Keep the main view's edge-feather snapshot while refracting
            // water and blurred surfaces sample the preview's opaque geometry.
            swapchain_.copyResolvedSceneColor(commandBuffer, stats_, std::nullopt, true);
            const bool crystalOutlines = hasFacetedInteractionOutlines(frameData);
            recordScenePass(
                commandBuffer,
                colorView,
                resolveView,
                frameData,
                scene,
                ScenePassOptions {
                    .translucent = true,
                    .loadColor = true,
                    .storeColor = crystalOutlines || !resolveView,
                    .loadDepth = true,
                    .writeDepth = false,
                },
                inset);
            if (crystalOutlines) {
                recordFacetedInteractionOutlines(commandBuffer, colorView, resolveView,
                    frameData, scene, inset);
            }
        }
        if (groundFog) {
            recordAtmosphere(commandBuffer, frameData,
                isoClipFromWorld(scene.isoLayout, scene.renderExtent), false, inset);
        }
        swapchain_.prepareSceneDepthAttachment(commandBuffer, stats_);
    }

    // Scene target -> display image: linear scene light in, a presentable
    // colour out. Every reader downstream of this point wants the display
    // image rather than the scene target - the upscale blit, the developer
    // workspace's game viewport, and captureRenderedFrame - because the scene
    // target holds range and a format none of them can handle.
    //
    // This is also the frame's only sRGB encode. It happens because the
    // display image is an _SRGB format and the hardware does it on write; see
    // tonemap.frag.glsl before adding any gamma of your own.
    void recordTonemap(
        VkCommandBuffer commandBuffer,
        const RenderFrameData::OutputTransform& outputTransform)
    {
        SOKOBAN_PROFILE_SCOPE("Renderer.Record tonemap");
        const VkPipeline pipeline = pipelines_.tonemap();

        const VkExtent2D extent = swapchain_.displayExtent();
        const VkRenderingAttachmentInfo attachment {
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = swapchain_.displayColorView(),
            .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            // The pass covers every pixel of the target, so its previous
            // contents are worth nothing.
            .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        };
        const VkRenderingInfo renderingInfo {
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = { .offset = { 0, 0 }, .extent = extent },
            .layerCount = 1,
            .colorAttachmentCount = 1,
            .pColorAttachments = &attachment,
        };
        const VkViewport viewport {
            .x = 0.0f,
            .y = static_cast<float>(extent.height),
            .width = static_cast<float>(extent.width),
            .height = -static_cast<float>(extent.height),
            .minDepth = 0.0f,
            .maxDepth = 1.0f,
        };
        const VkRect2D scissor { .offset = { 0, 0 }, .extent = extent };
        GpuDrawInstance pushConstants {};
        // The fragment shader converts EV to a multiplier with exp2. Keeping
        // the persisted value in photographic stops makes the setting
        // symmetric and gives zero an exact no-exposure-change meaning.
        pushConstants.color = {
            normalizedExposureEv(outputTransform.exposureEv),
            static_cast<float>(outputTransform.curve),
            outputTransform.bloomEnabled ? bloomMixFor(outputTransform).total : 0.0f,
            0.0f,
        };
        pushConstants.passData[0] = { static_cast<float>(extent.width), static_cast<float>(extent.height), 0.0f, 0.0f };

        vkCmdBeginRendering(commandBuffer, &renderingInfo);
        ++stats_.renderPasses;
        vkCmdBindPipeline(
            commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        ++stats_.pipelineBinds;
        bindDescriptorSet(commandBuffer);
        vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
        vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
        vkCmdPushConstants(
            commandBuffer,
            pipelines_.layout(),
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(GpuDrawInstance),
            &pushConstants);
        vkCmdDraw(commandBuffer, 3, 1, 0, 0);
        ++stats_.drawCalls;
        vkCmdEndRendering(commandBuffer);
    }

    // The two intensities as this frame wants them: the skirt only where
    // the frame asked for it.
    static BloomMix bloomMixFor(const RenderFrameData::OutputTransform& outputTransform)
    {
        return bloomMix(
            config::bloomIntensity,
            outputTransform.bloomWideEnabled ? config::bloomWideIntensity : 0.0f);
    }

    void recordBloom(
        VkCommandBuffer commandBuffer,
        const RenderFrameData::OutputTransform& outputTransform)
    {
        SOKOBAN_PROFILE_SCOPE("Renderer.Record bloom");
        const VkPipeline extractPipeline = pipelines_.bloomExtract();
        const VkPipeline blurPipeline = pipelines_.bloomBlur();
        if (!bloomPass_.valid()) {
            return;
        }

        // Bloom samples the completed scene target itself, which beginOutput
        // has already made readable. It used to copy the whole target into a
        // snapshot first. Leaving the snapshots alone also keeps the main
        // view intact for the preview's UI feather.
        const VkExtent2D extent = bloomPass_.extent();
        const VkViewport viewport {
            .x = 0.0f,
            .y = static_cast<float>(extent.height),
            .width = static_cast<float>(extent.width),
            .height = -static_cast<float>(extent.height),
            .minDepth = 0.0f,
            .maxDepth = 1.0f,
        };
        const VkRect2D scissor { .offset = { 0, 0 }, .extent = extent };
        GpuDrawInstance pushConstants {};
        pushConstants.color = {
            config::bloomThreshold,
            config::bloomSoftKnee,
            0.0f,
            0.0f,
        };
        pushConstants.normalAndAmbientRed = {
            static_cast<float>(extent.width),
            static_cast<float>(extent.height),
            0.0f,
            0.0f,
        };

        const auto drawPass = [&](
            VkPipeline pipeline,
            VkImageView target,
            VkAttachmentLoadOp loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE) {
            const VkRenderingAttachmentInfo attachment {
                .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                .imageView = target,
                .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                .loadOp = loadOp,
                .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            };
            const VkRenderingInfo renderingInfo {
                .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                .renderArea = { .offset = { 0, 0 }, .extent = extent },
                .layerCount = 1,
                .colorAttachmentCount = 1,
                .pColorAttachments = &attachment,
            };
            vkCmdBeginRendering(commandBuffer, &renderingInfo);
            ++stats_.renderPasses;
            vkCmdBindPipeline(
                commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
            ++stats_.pipelineBinds;
            bindDescriptorSet(commandBuffer);
            vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
            vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
            vkCmdPushConstants(
                commandBuffer,
                pipelines_.layout(),
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                0,
                sizeof(GpuDrawInstance),
                &pushConstants);
            vkCmdDraw(commandBuffer, 3, 1, 0, 0);
            ++stats_.drawCalls;
            vkCmdEndRendering(commandBuffer);
        };

        bloomPass_.prepareExtractTarget(commandBuffer, stats_);
        drawPass(extractPipeline, bloomPass_.extractImageView());
        bloomPass_.publishExtractTarget(commandBuffer, stats_);
        bloomPass_.prepareBlurTarget(commandBuffer, stats_);
        drawPass(blurPipeline, bloomPass_.bloomImageView());
        bloomPass_.publishBlurTarget(commandBuffer, stats_);

        // The bloom target now holds the core. The skirt is that core spread
        // much wider: across into the extract target, which is free again,
        // then down and over the core it came from. Preparing the bloom
        // target a second time keeps what it holds, because it has been
        // published, and the pass loads it for the blend.
        const BloomMix mix = bloomMixFor(outputTransform);
        if (!outputTransform.bloomEnabled || !mix.drawsWide()) {
            return;
        }
        pushConstants.color = { config::bloomWideSpread, 0.0f, 0.0f, 0.0f };
        bloomPass_.prepareExtractTarget(commandBuffer, stats_);
        drawPass(pipelines_.bloomWideHorizontal(), bloomPass_.extractImageView());
        bloomPass_.publishExtractTarget(commandBuffer, stats_);
        pushConstants.color = {
            config::bloomWideSpread, mix.wideShare, mix.coreShare, 0.0f };
        bloomPass_.prepareBlurTarget(commandBuffer, stats_);
        drawPass(
            pipelines_.bloomWideVertical(),
            bloomPass_.bloomImageView(),
            VK_ATTACHMENT_LOAD_OP_LOAD);
        bloomPass_.publishBlurTarget(commandBuffer, stats_);
    }

    void recordAtmosphere(
        VkCommandBuffer commandBuffer,
        const RenderFrameData& frameData,
        const Mat4& clipFromWorld,
        bool preserveMultisampleColor,
        std::optional<VkRect2D> previewArea = std::nullopt)
    {
        SOKOBAN_PROFILE_SCOPE("Renderer.Record atmosphere");
        const RenderFrameData::Lighting& lighting = frameData.lighting;
        const bool multisampleComposite = preserveMultisampleColor &&
            swapchain_.resolveColorView() != VK_NULL_HANDLE;
        const VkPipeline integrationPipeline = pipelines_.atmosphere();
        const VkPipeline compositePipeline = multisampleComposite
            ? pipelines_.atmosphereCompositeMultisample()
            : pipelines_.atmosphereComposite();
        // An SSAO debug view is a diagnostic replacement for scene color.
        // Fogging it would turn the supposedly raw mask into a tinted image
        // and invalidate captures used to tune the bilateral filter.
        if (!atmosphereSamplesSceneDepth(frameData) ||
            !atmospherePass_.valid() ||
            (!previewArea && lighting.ambientOcclusion.debug !=
                RenderFrameData::Lighting::AmbientOcclusion::Debug::Off)) {
            return;
        }

        const VkRect2D viewArea = previewArea.value_or(
            VkRect2D { .extent = swapchain_.renderExtent() });
        const VkExtent2D extent = viewArea.extent;
        const VkExtent2D integrationExtent = VulkanAtmospherePass::integrationExtent(extent);
        const VkImageView resolveView = multisampleComposite
            ? swapchain_.resolveColorView()
            : VK_NULL_HANDLE;
        const VkImageView colorView = multisampleComposite
            ? swapchain_.renderColorView()
            : swapchain_.resolvedColorView();
        const VkViewport compositeViewport {
            .x = static_cast<float>(viewArea.offset.x),
            .y = static_cast<float>(viewArea.offset.y) + static_cast<float>(extent.height),
            .width = static_cast<float>(extent.width),
            .height = -static_cast<float>(extent.height),
            .minDepth = 0.0f,
            .maxDepth = 1.0f,
        };
        const VkViewport integrationViewport {
            .x = 0.0f,
            .y = static_cast<float>(integrationExtent.height),
            .width = static_cast<float>(integrationExtent.width),
            .height = -static_cast<float>(integrationExtent.height),
            .minDepth = 0.0f,
            .maxDepth = 1.0f,
        };

        const AtmospherePass pass {
            .commandBuffer = commandBuffer,
            .frameData = frameData,
            .lighting = lighting,
            .clipFromWorld = clipFromWorld,
            .multisampleComposite = multisampleComposite,
            .integrationPipeline = integrationPipeline,
            .compositePipeline = compositePipeline,
            .extent = extent,
            .integrationExtent = integrationExtent,
            .resolveView = resolveView,
            .colorView = colorView,
            .compositeViewport = compositeViewport,
            .integrationViewport = integrationViewport,
            .previewArea = previewArea,
        };
        if (previewArea) {
            // Only the selected screen's ground fog is requested here. Main
            // view atmosphere phases already own this frame's timestamp slots.
            recordGroundFog(pass);
            return;
        }
        const auto recordMedium = [&](
            const RenderFrameData::Lighting::Atmosphere& atmosphere,
            const RenderFrameData::OverworldFogVolume* volume,
            const AtmosphereVolumeStyle& style,
            uint32_t sampleCount) {
            recordAtmosphereMedium(
                pass, atmosphere, volume, style, sampleCount);
        };

        if (baseAtmosphereSamplesSceneDepth(lighting.atmosphere)) {
            gpuProfiler_.beginPhase(
                commandBuffer,
                configuration_.descriptorFrameIndex,
                VulkanGpuPhase::AtmosphereGlobal);
            recordMedium(
                lighting.atmosphere,
                nullptr,
                {},
                config::atmosphereSampleCount);
            gpuProfiler_.endPhase(
                commandBuffer,
                configuration_.descriptorFrameIndex,
                VulkanGpuPhase::AtmosphereGlobal);
        }

        const bool islandMist = islandMistSamplesSceneDepth(frameData);
        const bool groundFog = groundFogSamplesSceneDepth(frameData);
        if (!islandMist && !groundFog && frameData.overworldFogVolumes.empty()) {
            return;
        }
        gpuProfiler_.beginPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::AtmosphereVolumes);
        // The mist lies below the board and the fog of war on top of it, so
        // the mist goes first: each medium is composited over what is
        // already in the scene target.
        if (islandMist) {
            recordIslandMist(pass);
        }
        if (groundFog) {
            recordGroundFog(pass);
        }
        if (!frameData.overworldFogVolumes.empty()) {
            const RenderFrameData::Lighting::Atmosphere fogOfWar {
                .enabled = true,
                .color = config::fogOfWarColor,
                .density = config::fogOfWarDensity,
                .heightFalloff = 0.0f,
                .baseHeight = config::fogOfWarMinimumHeight,
                // Bounded volumes use the camera-to-surface ray rather than
                // this global cutoff; a positive value keeps the shared
                // shader input valid and documents that distinction.
                .maxDistance = 1.0f,
                .scatteringStrength = config::fogOfWarScatteringStrength,
                .anisotropy = config::fogOfWarAnisotropy,
            };
            const AtmosphereVolumeStyle fogOfWarStyle {
                .edgeFadeDistance = config::fogOfWarEdgeFadeDistance,
                // Thick enough to hide a screen: the cloud light falls on
                // its top as it would on the ground under it.
                .readsAsSurface = true,
                .noiseScale = config::fogOfWarNoiseScale,
                .noiseStrength = config::fogOfWarNoiseStrength,
                .noiseOffset = frameData.effectAnimationTimeSeconds *
                    config::fogOfWarNoiseSpeed,
                .colorNoiseScale = config::fogOfWarColorNoiseScale,
                .colorNoiseStrength = config::fogOfWarColorNoiseStrength,
                .colorNoiseOffset = frameData.effectAnimationTimeSeconds *
                    config::fogOfWarColorNoiseSpeed,
            };
            for (const RenderFrameData::OverworldFogVolume& volume :
                 frameData.overworldFogVolumes) {
                recordMedium(
                    fogOfWar,
                    &volume,
                    fogOfWarStyle,
                    config::fogOfWarSampleCount);
            }
        }
        gpuProfiler_.endPhase(
            commandBuffer,
            configuration_.descriptorFrameIndex,
            VulkanGpuPhase::AtmosphereVolumes);
    }

    // What every medium of one frame is integrated and composited with: the
    // targets, pipelines and viewports recordAtmosphere settled on.
    struct AtmospherePass {
        VkCommandBuffer commandBuffer;
        const RenderFrameData& frameData;
        const RenderFrameData::Lighting& lighting;
        const Mat4& clipFromWorld;
        bool multisampleComposite;
        VkPipeline integrationPipeline;
        VkPipeline compositePipeline;
        VkExtent2D extent;
        VkExtent2D integrationExtent;
        VkImageView resolveView;
        VkImageView colorView;
        VkViewport compositeViewport;
        VkViewport integrationViewport;
        std::optional<VkRect2D> previewArea;
    };

    // The island mist: one bounded medium hanging below the part of the
    // board the camera frames. Its box comes from the frame's own camera
    // extent, so the frame builders do not have to place it, and in the
    // overworld it stays with the screen in view instead of filling the air
    // under the whole map.
    void recordIslandMist(const AtmospherePass& pass)
    {
        const RenderFrameData& frameData = pass.frameData;
        const RenderFrameData::Lighting::IslandMist& mist =
            pass.lighting.islandMist;
        const FramedBoardArea framed = framedBoardArea(frameData);
        const AtmosphereVolumeBounds bounds = islandMistBounds(
            framed.minimum,
            framed.maximum,
            mist.topHeight,
            mist.depth,
            mist.reach);
        // A negative reveal radius is the default: nothing is cleared.
        const RenderFrameData::OverworldFogVolume volume {
            .minimum = bounds.minimum,
            .maximum = bounds.maximum,
        };
        const RenderFrameData::Lighting::Atmosphere medium {
            .enabled = true,
            .color = mist.color,
            .density = mist.density,
            // The box ends at the top height, so nothing lies above it.
            .heightFalloff = 0.0f,
            .baseHeight = mist.topHeight,
            // Unused by a bounded volume; see the fog of war's.
            .maxDistance = 1.0f,
            .scatteringStrength = mist.scatteringStrength,
            .anisotropy = mist.anisotropy,
        };
        const AtmosphereVolumeStyle style {
            .edgeFadeDistance = mist.reach,
            .depthFalloff = mist.depthFalloff,
            .ambientScale = mist.ambientStrength,
            // Otherwise the glow would thicken toward the top of the
            // screen, where rays run flatter, and with every degree a
            // board's camera is pitched away from straight down.
            .verticalThickness = 1.0f,
            .shadowSoftening = mist.shadowSoftening,
            .noiseScale = mist.noiseScale,
            .noiseStrength = mist.noiseStrength,
            .noiseOffset =
                frameData.effectAnimationTimeSeconds * mist.noiseSpeed,
            .colorNoiseScale = mist.colorNoiseScale,
            .colorNoiseStrength = mist.colorNoiseStrength,
            .colorNoiseOffset =
                frameData.effectAnimationTimeSeconds * mist.colorNoiseSpeed,
        };
        recordAtmosphereMedium(
            pass,
            medium,
            &volume,
            style,
            mist.sampleCount);
    }

    // A bank resting at terrain and water level, thinning through the actors
    // above it and spilling into the open air around the board.
    void recordGroundFog(const AtmospherePass& pass)
    {
        const auto& frame = pass.frameData;
        const FramedBoardArea board = framedBoardArea(frame);
        const float base = groundFogBaseHeight(frame, board.minimum, board.maximum);
        constexpr float reach = 14.0f;
        const RenderFrameData::OverworldFogVolume volume {
            .minimum = { board.minimum.x - reach, board.minimum.y - reach, base - 4.0f },
            .maximum = { board.maximum.x + reach, board.maximum.y + reach, base + 3.5f },
        };
        const RenderFrameData::Lighting::Atmosphere medium {
            .enabled = true,
            .color = frame.lighting.groundFogColor,
            .density = 0.32f * std::clamp(frame.lighting.groundFog, 0.0f, 1.0f),
            .heightFalloff = 1.25f,
            .baseHeight = base,
            .maxDistance = 1.0f,
            .scatteringStrength = 0.72f,
            .anisotropy = 0.12f,
        };
        const AtmosphereVolumeStyle style {
            .edgeFadeDistance = reach,
            .depthFalloff = 0.8f,
            .ambientScale = 1.0f,
            .verticalThickness = 0.4f,
            .noiseScale = 0.38f,
            .noiseStrength = 0.20f,
            .noiseOffset = frame.effectAnimationTimeSeconds * 0.09f,
            .colorNoiseScale = 0.23f,
            .colorNoiseStrength = 0.10f,
            .colorNoiseOffset = frame.effectAnimationTimeSeconds * 0.05f,
        };
        recordAtmosphereMedium(pass, medium, &volume, style, 20);
    }

    // One participating medium: integrated into the reduced-resolution
    // target, then composited over the scene. `volume` bounds a fog volume
    // and is null for the medium that fills the view, which ignores `style`.
    void recordAtmosphereMedium(
        const AtmospherePass& pass,
        const RenderFrameData::Lighting::Atmosphere& atmosphere,
        const RenderFrameData::OverworldFogVolume* volume,
        const AtmosphereVolumeStyle& style,
        uint32_t sampleCount)
    {
        const Mat4& clipFromWorld = pass.clipFromWorld;
        const VkExtent2D extent = pass.extent;
        const VkExtent2D integrationExtent = pass.integrationExtent;
        VkRect2D compositeScissor {
            .offset = { 0, 0 },
            .extent = extent,
        };
        if (volume != nullptr) {
            const std::optional<AtmosphereScreenRect> projected =
                projectAtmosphereVolumeToScreen(
                    clipFromWorld,
                    volume->minimum,
                    volume->maximum,
                    extent.width,
                    extent.height);
            if (!projected) {
                return;
            }
            compositeScissor = {
                .offset = {
                    static_cast<int32_t>(projected->x),
                    static_cast<int32_t>(projected->y),
                },
                .extent = {
                    projected->width,
                    projected->height,
                },
            };
        }
        const VkRect2D integrationScissor = atmosphereIntegrationRect(
            compositeScissor, extent, integrationExtent);
        if (pass.previewArea) {
            compositeScissor.offset.x += pass.previewArea->offset.x;
            compositeScissor.offset.y += pass.previewArea->offset.y;
        }
        ++stats_.atmosphereMediaCount;
        stats_.atmosphereCompositePixels +=
            static_cast<uint64_t>(compositeScissor.extent.width) *
            compositeScissor.extent.height;
        stats_.atmosphereUnscissoredPixels +=
            static_cast<uint64_t>(extent.width) * extent.height;

        const GpuDrawInstance pushConstants = atmosphereConstants(
            pass, atmosphere, volume, style, sampleCount);
        integrateAtmosphereMedium(
            pass, volume != nullptr, integrationScissor, pushConstants);
        compositeAtmosphereMedium(
            pass, volume != nullptr, compositeScissor, pushConstants);
    }

    // The push constants both atmosphere draws of one medium share.
    [[nodiscard]] GpuDrawInstance atmosphereConstants(
        const AtmospherePass& pass,
        const RenderFrameData::Lighting::Atmosphere& atmosphere,
        const RenderFrameData::OverworldFogVolume* volume,
        const AtmosphereVolumeStyle& style,
        uint32_t sampleCount) const
    {
        const RenderFrameData::Lighting& lighting = pass.lighting;
        const Mat4& clipFromWorld = pass.clipFromWorld;
        const bool multisampleComposite = pass.multisampleComposite;
        const VkExtent2D integrationExtent = pass.integrationExtent;
        GpuDrawInstance pushConstants {};
        pushConstants.vertices = matrixColumns(inverse(clipFromWorld));
        if (volume != nullptr) {
            pushConstants.passData[0] = {
                volume->minimum.x,
                volume->minimum.y,
                volume->minimum.z,
                pass.previewArea ? 2.0f : 1.0f,
            };
            pushConstants.passData[1] = {
                volume->maximum.x,
                volume->maximum.y,
                volume->maximum.z,
                style.colorNoiseScale,
            };
            pushConstants.passData[2] = {
                volume->revealOrigin.x,
                volume->revealOrigin.y,
                volume->revealRadius,
                volume->revealFeather,
            };
            // Ground fog has no reveal circle. In the inset its four lanes
            // locate this camera's depth pixels in the shared scene target.
            if (pass.previewArea) {
                const VkRect2D& area = *pass.previewArea;
                pushConstants.passData[2] = {
                    static_cast<float>(area.offset.x), static_cast<float>(area.offset.y),
                    static_cast<float>(area.extent.width), static_cast<float>(area.extent.height),
                };
            }
            pushConstants.passData[3] = {
                style.noiseOffset,
                style.edgeFadeDistance,
                style.noiseScale,
                style.noiseStrength,
            };
        }
        pushConstants.color = {
            std::max(atmosphere.color.x, 0.0f),
            std::max(atmosphere.color.y, 0.0f),
            std::max(atmosphere.color.z, 0.0f),
            std::max(atmosphere.density, 0.0f),
        };
        pushConstants.normalAndAmbientRed = {
            std::max(lighting.sun.color.x * lighting.sun.intensity, 0.0f),
            std::max(lighting.sun.color.y * lighting.sun.intensity, 0.0f),
            std::max(lighting.sun.color.z * lighting.sun.intensity, 0.0f),
            std::max(atmosphere.scatteringStrength, 0.0f),
        };
        pushConstants.sunDirectionAndAmbientGreen = {
            lighting.sun.direction.x,
            lighting.sun.direction.y,
            lighting.sun.direction.z,
            std::clamp(atmosphere.anisotropy, -0.85f, 0.85f),
        };
        pushConstants.sunRadianceAndAmbientBlue = {
            std::max(atmosphere.heightFalloff, 0.0f),
            atmosphere.baseHeight,
            std::max(atmosphere.maxDistance, 0.0f),
            static_cast<float>(sampleCount),
        };
        pushConstants.shadowOptions = {
            lighting.shadows.enabled && !style.readsAsSurface ? 1.0f : 0.0f,
            std::clamp(lighting.shadows.opacity, 0.0f, 1.0f),
            std::max(lighting.shadows.bias, 0.0f),
            volume != nullptr ? style.colorNoiseStrength : 0.0f,
        };
        const float ambientIntensity = lighting.ambient.intensity *
            (volume != nullptr ? std::max(style.ambientScale, 0.0f) : 1.0f);
        pushConstants.materialOptions = {
            std::max(lighting.ambient.color.x * ambientIntensity, 0.0f),
            std::max(lighting.ambient.color.y * ambientIntensity, 0.0f),
            std::max(lighting.ambient.color.z * ambientIntensity, 0.0f),
            volume != nullptr ? style.colorNoiseOffset : 0.0f,
        };
        pushConstants.gridColor = {
            static_cast<float>(integrationExtent.width),
            static_cast<float>(integrationExtent.height),
            // Two flags for the composite: one that it replaces the scene,
            // two that it leaves alone what no geometry covers.
            (multisampleComposite ? 1.0f : 0.0f) +
                (pass.frameData.flatBackground ? 2.0f : 0.0f),
            volume != nullptr ? std::max(style.shadowSoftening, 0.0f) : 0.0f,
        };
        const CloudLightMedium clouds =
            cloudLightMedium(lighting, style.readsAsSurface);
        pushConstants.textureOptions = {
            std::max(style.depthFalloff, 0.0f),
            std::clamp(style.verticalThickness, 0.0f, 1.0f),
            clouds.strength,
            clouds.gain,
        };
        return pushConstants;
    }

    // Marches the medium into the reduced-resolution atmosphere target.
    // Only the medium that fills the view is timed as a GPU phase.
    void integrateAtmosphereMedium(
        const AtmospherePass& pass,
        bool boundedVolume,
        const VkRect2D& integrationScissor,
        const GpuDrawInstance& pushConstants)
    {
        const VkCommandBuffer commandBuffer = pass.commandBuffer;
        const VkPipeline integrationPipeline = pass.integrationPipeline;
        const VkViewport& integrationViewport = pass.integrationViewport;
        const VkRenderingAttachmentInfo integrationAttachment {
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = atmospherePass_.imageView(),
            .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        };
        const VkRenderingInfo integrationRenderingInfo {
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = integrationScissor,
            .layerCount = 1,
            .colorAttachmentCount = 1,
            .pColorAttachments = &integrationAttachment,
        };

        if (!boundedVolume) {
            gpuProfiler_.beginPhase(
                commandBuffer,
                configuration_.descriptorFrameIndex,
                VulkanGpuPhase::AtmosphereGlobalIntegration);
        }
        atmospherePass_.prepareTarget(commandBuffer, stats_);
        vkCmdBeginRendering(commandBuffer, &integrationRenderingInfo);
        ++stats_.renderPasses;
        vkCmdBindPipeline(
            commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            integrationPipeline);
        ++stats_.pipelineBinds;
        bindDescriptorSet(commandBuffer);
        vkCmdSetViewport(commandBuffer, 0, 1, &integrationViewport);
        vkCmdSetScissor(commandBuffer, 0, 1, &integrationScissor);
        vkCmdPushConstants(
            commandBuffer,
            pipelines_.layout(),
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(GpuDrawInstance),
            &pushConstants);
        vkCmdDraw(commandBuffer, 3, 1, 0, 0);
        ++stats_.drawCalls;
        vkCmdEndRendering(commandBuffer);
        atmospherePass_.publishTarget(commandBuffer, stats_);
        if (!boundedVolume) {
            gpuProfiler_.endPhase(
                commandBuffer,
                configuration_.descriptorFrameIndex,
                VulkanGpuPhase::AtmosphereGlobalIntegration);
        }
    }

    // Blends the integrated medium over the scene target.
    void compositeAtmosphereMedium(
        const AtmospherePass& pass,
        bool boundedVolume,
        const VkRect2D& compositeScissor,
        const GpuDrawInstance& pushConstants)
    {
        const VkCommandBuffer commandBuffer = pass.commandBuffer;
        const bool multisampleComposite = pass.multisampleComposite;
        const VkPipeline compositePipeline = pass.compositePipeline;
        const VkImageView resolveView = pass.resolveView;
        const VkImageView colorView = pass.colorView;
        const VkViewport& compositeViewport = pass.compositeViewport;
        // The ordinary path uses fixed-function blending in place. The
        // mirror-over-fog path must preserve and resolve MSAA color for a
        // later continuation; sample the already-resolved scene there so
        // SSAO and preceding media survive the replacement draw.
        if (multisampleComposite) {
            swapchain_.copyResolvedSceneColor(
                commandBuffer,
                stats_,
                std::optional<VkRect2D> { compositeScissor });
        }
        swapchain_.synchronizeAtmosphereComposite(
            commandBuffer, multisampleComposite, stats_);
        const VkRenderingAttachmentInfo compositeAttachment {
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = colorView,
            .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .resolveMode = resolveView
                ? VK_RESOLVE_MODE_AVERAGE_BIT
                : VK_RESOLVE_MODE_NONE,
            .resolveImageView = resolveView,
            .resolveImageLayout = resolveView
                ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
                : VK_IMAGE_LAYOUT_UNDEFINED,
            .loadOp = VK_ATTACHMENT_LOAD_OP_LOAD,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        };
        const VkRenderingInfo compositeRenderingInfo {
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = compositeScissor,
            .layerCount = 1,
            .colorAttachmentCount = 1,
            .pColorAttachments = &compositeAttachment,
        };

        if (!boundedVolume) {
            gpuProfiler_.beginPhase(
                commandBuffer,
                configuration_.descriptorFrameIndex,
                VulkanGpuPhase::AtmosphereGlobalComposite);
        }
        vkCmdBeginRendering(commandBuffer, &compositeRenderingInfo);
        ++stats_.renderPasses;
        vkCmdBindPipeline(
            commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            compositePipeline);
        ++stats_.pipelineBinds;
        bindDescriptorSet(commandBuffer);
        vkCmdSetViewport(commandBuffer, 0, 1, &compositeViewport);
        vkCmdSetScissor(commandBuffer, 0, 1, &compositeScissor);
        vkCmdPushConstants(
            commandBuffer,
            pipelines_.layout(),
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(GpuDrawInstance),
            &pushConstants);
        vkCmdDraw(commandBuffer, 3, 1, 0, 0);
        ++stats_.drawCalls;
        vkCmdEndRendering(commandBuffer);
        if (!boundedVolume) {
            gpuProfiler_.endPhase(
                commandBuffer,
                configuration_.descriptorFrameIndex,
                VulkanGpuPhase::AtmosphereGlobalComposite);
        }
    }

    void recordWorldTransition(
        VkCommandBuffer commandBuffer,
        float amount)
    {
        SOKOBAN_PROFILE_SCOPE("Renderer.Record transition");
        const VkPipeline pipeline = pipelines_.worldTransition();
        if (amount <= 0.0f) {
            return;
        }

        // Sample a copy: Vulkan does not permit the transition shader to read
        // and overwrite resolvedColorImage in the same draw.
        swapchain_.copyResolvedSceneColor(
            commandBuffer, stats_, std::nullopt, previewDescriptor_);

        const VkExtent2D extent = swapchain_.renderExtent();
        const VkRenderingAttachmentInfo attachment {
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = swapchain_.resolvedColorView(),
            .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
        };
        const VkRenderingInfo renderingInfo {
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = { .offset = { 0, 0 }, .extent = extent },
            .layerCount = 1,
            .colorAttachmentCount = 1,
            .pColorAttachments = &attachment,
        };
        const VkViewport viewport {
            .x = 0.0f,
            .y = static_cast<float>(extent.height),
            .width = static_cast<float>(extent.width),
            .height = -static_cast<float>(extent.height),
            .minDepth = 0.0f,
            .maxDepth = 1.0f,
        };
        const VkRect2D scissor { .offset = { 0, 0 }, .extent = extent };
        GpuDrawInstance pushConstants {};
        pushConstants.color.x = std::clamp(amount, 0.0f, 1.0f);

        vkCmdBeginRendering(commandBuffer, &renderingInfo);
        ++stats_.renderPasses;
        vkCmdBindPipeline(
            commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
        ++stats_.pipelineBinds;
        bindDescriptorSet(commandBuffer);
        vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
        vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
        vkCmdPushConstants(
            commandBuffer,
            pipelines_.layout(),
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(GpuDrawInstance),
            &pushConstants);
        vkCmdDraw(commandBuffer, 3, 1, 0, 0);
        ++stats_.drawCalls;
        vkCmdEndRendering(commandBuffer);
    }

    // Five booleans in a row, at a call site where getting one wrong produces
    // a subtly wrong frame rather than a crash - the opaque and translucent
    // passes differ in every one of them. Named at the call site instead, the
    // way FrameConfiguration and GltfMeshLoadOptions already are.
    enum class SceneContent : uint8_t {
        Full,
        // Fog is a fullscreen composite, so mirror previews are withheld from
        // the ordinary translucent pass and replayed once that composite ends.
        WithoutMirrorPreview,
        MirrorPreviewOnly,
    };

    struct ScenePassOptions {
        bool translucent = false;
        bool loadColor = false;
        bool storeColor = false;
        bool loadDepth = false;
        bool writeDepth = false;
        SceneContent content = SceneContent::Full;
        // Only the primary opaque scene owns these timestamp slots. Preview,
        // translucency, and mirror replays share this function but must not
        // overwrite the main-scene face/model queries later in the frame.
        bool profileOpaqueGeometry = false;
        bool profileParticles = false;
        VkImageView outlineDepth = VK_NULL_HANDLE;
    };

    enum class InteractionOutlinePass : uint8_t {
        OpaqueMeshes, OpaqueBoxes, Translucent, FacetedDepthMask, FacetedContour,
    };

    bool hasFacetedInteractionOutlines(const RenderFrameData& frameData) const
    {
        return frameData.viewMode == RenderViewMode::Isometric3D &&
            swapchain_.depthView() && !configuration_.wireframeEnabled &&
            std::ranges::any_of(frameData.tiles, [](const auto& tile) {
                return tile.interactionOutline && tile.facetedInteractionOutline;
            });
    }

    void recordFacetedInteractionOutlines(VkCommandBuffer commandBuffer,
        VkImageView colorView, VkImageView resolveView, const RenderFrameData& frameData,
        const PreparedRenderScene& scene, VkRect2D renderArea)
    {
        const VkImageView outlineDepth = swapchain_.copyDepthForOutline(commandBuffer, renderArea, stats_);
        const VkMemoryBarrier2 attachments {
            .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
            .srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
            .dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
            .dstAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        };
        const VkDependencyInfo dependency {
            .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .memoryBarrierCount = 1,
            .pMemoryBarriers = &attachments,
        };
        vkCmdPipelineBarrier2(commandBuffer, &dependency);
        recordScenePass(commandBuffer, colorView, resolveView, frameData, scene,
            ScenePassOptions {
                .translucent = true,
                .loadColor = true,
                .storeColor = !resolveView,
                .loadDepth = true,
                .outlineDepth = outlineDepth,
            }, renderArea);
    }

    void recordScenePass(
        VkCommandBuffer commandBuffer,
        VkImageView colorView,
        VkImageView resolveView,
        const RenderFrameData& frameData,
        const PreparedRenderScene& scene,
        ScenePassOptions options,
        VkRect2D renderArea)
    {
        SOKOBAN_PROFILE_SCOPE("Renderer.Record scene pass");
        const bool translucentPass = options.translucent;
        const bool writeDepth = options.writeDepth;
        beginScenePassRendering(
            commandBuffer, colorView, resolveView, frameData, options, renderArea);

        const VkViewport viewport {
            .x = static_cast<float>(renderArea.offset.x),
            .y = static_cast<float>(
                renderArea.offset.y +
                static_cast<int32_t>(renderArea.extent.height)),
            .width = static_cast<float>(renderArea.extent.width),
            .height = -static_cast<float>(renderArea.extent.height),
            .minDepth = 0.0f,
            .maxDepth = 1.0f,
        };
        bindScenePassState(
            commandBuffer, frameData, translucentPass, writeDepth, viewport, renderArea);

        if (frameData.viewMode == RenderViewMode::Isometric3D &&
            frameData.skyCloudsEnabled && !translucentPass && !options.loadColor) {
            const BackgroundIslandField& islands = placeBackgroundIslandsFor(frameData, scene);
            drawSkyClouds(commandBuffer, frameData, scene, writeDepth, renderArea, islands);
            // The islands use the depth buffer among themselves and then
            // hand it back empty, so only a pass that starts with an empty
            // one of its own can draw them.
            if (writeDepth && !options.loadDepth && swapchain_.depthView()) {
                drawBackgroundIslands(commandBuffer, frameData, scene, renderArea, islands);
            }
        }

        if (options.outlineDepth) {
            const Vec2 viewportExtent { viewport.width, -viewport.height };
            drawInteractionOutlines(commandBuffer, scene, frameData, viewportExtent,
                InteractionOutlinePass::FacetedDepthMask);
            drawInteractionOutlines(commandBuffer, scene, frameData, viewportExtent,
                InteractionOutlinePass::FacetedContour);
        } else if (frameData.viewMode == RenderViewMode::Isometric3D) {
            drawIsoFrame(
                commandBuffer,
                scene,
                frameData,
                translucentPass,
                writeDepth,
                options.content,
                options.profileOpaqueGeometry,
                options.profileParticles,
                { static_cast<float>(renderArea.extent.width),
                  static_cast<float>(renderArea.extent.height) });
            if (!translucentPass && writeDepth &&
                options.content != SceneContent::MirrorPreviewOnly) {
                drawBlurredSolidDepth(commandBuffer, scene, frameData);
            }
            if (translucentPass && options.content != SceneContent::MirrorPreviewOnly) {
                drawDebugView(commandBuffer, scene, frameData);
            }
        } else {
            drawTopDownTiles(commandBuffer, frameData, scene, options);
        }
        vkCmdEndRendering(commandBuffer);
    }

    // Opens the scene pass: which attachments load, clear, store and
    // resolve follows from the options alone.
    void beginScenePassRendering(
        VkCommandBuffer commandBuffer,
        VkImageView colorView,
        VkImageView resolveView,
        const RenderFrameData& frameData,
        const ScenePassOptions& options,
        VkRect2D renderArea)
    {
        const bool loadColor = options.loadColor;
        const bool storeColor = options.storeColor;
        const bool loadDepth = options.loadDepth;
        const bool writeDepth = options.writeDepth;
        // Alpha is the ambient mask, not an opacity: a pixel no geometry
        // covered has no ambient term to occlude, so it clears to zero and
        // the SSAO composite leaves it alone. That matters beyond the
        // background - the 2D board's opaque pass runs on the *blended*
        // pipeline (see flatScenePipeline below), which writes no alpha at
        // all, so the clear is the only value those pixels ever get.
        const auto background = frameData.backgroundColor;
        const VkClearValue clearValue {
            .color = { { background.x, background.y, background.z, 0.0f } },
        };
        const VkRenderingAttachmentInfo colorAttachment {
            .sType =
                VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = colorView,
            .imageLayout =
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .resolveMode = resolveView
                ? VK_RESOLVE_MODE_AVERAGE_BIT
                : VK_RESOLVE_MODE_NONE,
            .resolveImageView = resolveView,
            .resolveImageLayout = resolveView
                ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
                : VK_IMAGE_LAYOUT_UNDEFINED,
            .loadOp = loadColor
                ? VK_ATTACHMENT_LOAD_OP_LOAD
                : VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = storeColor
                ? VK_ATTACHMENT_STORE_OP_STORE
                : VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .clearValue = clearValue,
        };
        const VkClearValue depthClear {
            .depthStencil = { .depth = 1.0f, .stencil = 0 },
        };
        const bool samplesDepthAttachment =
            !writeDepth && !options.outlineDepth && !swapchain_.resolveDepthView();
        const bool resolvesDepth =
            writeDepth && swapchain_.resolveDepthView();
        const VkRenderingAttachmentInfo depthAttachment {
            .sType =
                VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = options.outlineDepth ? options.outlineDepth : swapchain_.depthView(),
            .imageLayout = samplesDepthAttachment
                ? VK_IMAGE_LAYOUT_DEPTH_READ_ONLY_OPTIMAL
                : VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL,
            .resolveMode = resolvesDepth
                ? VK_RESOLVE_MODE_SAMPLE_ZERO_BIT
                : VK_RESOLVE_MODE_NONE,
            .resolveImageView = resolvesDepth
                ? swapchain_.resolveDepthView()
                : VK_NULL_HANDLE,
            .resolveImageLayout = resolvesDepth
                ? VK_IMAGE_LAYOUT_DEPTH_ATTACHMENT_OPTIMAL
                : VK_IMAGE_LAYOUT_UNDEFINED,
            .loadOp = loadDepth
                ? VK_ATTACHMENT_LOAD_OP_LOAD
                : VK_ATTACHMENT_LOAD_OP_CLEAR,
            // A read-only attachment is stored with NONE. STORE declares a
            // write, and this pass samples the same image.
            .storeOp = options.outlineDepth
                ? VK_ATTACHMENT_STORE_OP_DONT_CARE
                : samplesDepthAttachment
                    ? VK_ATTACHMENT_STORE_OP_NONE
                    : VK_ATTACHMENT_STORE_OP_STORE,
            .clearValue = depthClear,
        };
        const VkRenderingInfo renderingInfo {
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = {
                .offset = renderArea.offset,
                .extent = renderArea.extent,
            },
            .layerCount = 1,
            .colorAttachmentCount = 1,
            .pColorAttachments = &colorAttachment,
            .pDepthAttachment = swapchain_.depthView()
                ? &depthAttachment
                : nullptr,
        };
        vkCmdBeginRendering(commandBuffer, &renderingInfo);
        ++stats_.renderPasses;
    }

    // The pipeline and dynamic state every scene pass starts from.
    void bindScenePassState(
        VkCommandBuffer commandBuffer,
        const RenderFrameData& frameData,
        bool translucentPass,
        bool writeDepth,
        const VkViewport& viewport,
        const VkRect2D& scissor)
    {
        // The opaque iso pass starts on the non-blended twin. The 2D path and
        // the translucent pass keep the blended one: the former draws a
        // blended grid overlay, the latter needs the blend unit by definition.
        vkCmdBindPipeline(
            commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            flatScenePipeline(
                frameData.viewMode == RenderViewMode::Isometric3D &&
                !translucentPass));
        ++stats_.pipelineBinds;
        bindDescriptorSet(commandBuffer);
        vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
        vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
        vkCmdSetCullMode(commandBuffer, VK_CULL_MODE_NONE);
        vkCmdSetFrontFace(
            commandBuffer, VK_FRONT_FACE_COUNTER_CLOCKWISE);
        vkCmdSetPrimitiveTopology(
            commandBuffer,
            VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
        vkCmdSetLineWidth(
            commandBuffer,
            configuration_.wireframeEnabled
                ? configuration_.wireframeLineWidth
                : 1.0f);
        vkCmdSetDepthTestEnable(
            commandBuffer,
            swapchain_.depthView() ? VK_TRUE : VK_FALSE);
        vkCmdSetDepthWriteEnable(
            commandBuffer,
            swapchain_.depthView() && writeDepth
                ? VK_TRUE
                : VK_FALSE);
        vkCmdSetDepthCompareOp(
            commandBuffer, VK_COMPARE_OP_LESS_OR_EQUAL);
    }

    // Restores the opaque scene pipeline and depth state when it is done.
    void drawSkyClouds(
        VkCommandBuffer commandBuffer,
        const RenderFrameData& frameData,
        const PreparedRenderScene& scene,
        bool writeDepth,
        VkRect2D renderArea,
        const BackgroundIslandField& islands)
    {
        // Draw before geometry so refraction, fog and the preview inset
        // all see the same sky. Leave depth clear and the ambient mask at
        // zero: clouds must neither occlude tiles nor receive SSAO.
        GpuDrawInstance sky {};
        // The mist that gathers round the islands below the board is part
        // of the sky: sky_clouds.frag.glsl reads its strength at offset 128
        // and the islands in the seven lanes after it.
        const auto& islandSettings = frameData.lighting.backgroundIslands;
        sky.color = {
            islandSettings.mistOpacity,
            islandSettings.mistGather,
            static_cast<float>(islands.mistSphereCount),
            0.0f,
        };
        const std::array<Vec4*, backgroundIslandMistSphereCount> mistLanes {
            &sky.normalAndAmbientRed, &sky.sunDirectionAndAmbientGreen,
            &sky.sunRadianceAndAmbientBlue, &sky.shadowOptions,
            &sky.materialOptions, &sky.gridColor, &sky.textureOptions,
        };
        for (std::size_t index = 0; index < islands.mistSphereCount; ++index) {
            *mistLanes[index] = islands.mistSpheres[index];
        }
        sky.vertices = matrixColumns(inverse(
            isoClipFromWorld(scene.isoLayout, scene.renderExtent)));
        sky.passData[0] = {
            static_cast<float>(renderArea.offset.x),
            static_cast<float>(renderArea.offset.y),
            static_cast<float>(renderArea.extent.width),
            static_cast<float>(renderArea.extent.height),
        };
        sky.passData[1].x = frameData.effectAnimationTimeSeconds;
        const Vec3 sun = frameData.lighting.skySunDirection;
        const Vec3 tint = frameData.lighting.skyTint;
        sky.passData[2] = { sun.x, sun.y, sun.z, 0.0f };
        sky.passData[3] = { tint.x, tint.y, tint.z, 0.0f };
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            pipelines_.skyClouds());
        ++stats_.pipelineBinds;
        vkCmdSetDepthTestEnable(commandBuffer, VK_FALSE);
        vkCmdSetDepthWriteEnable(commandBuffer, VK_FALSE);
        vkCmdPushConstants(commandBuffer, pipelines_.layout(),
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0, sizeof(sky), &sky);
        vkCmdDraw(commandBuffer, 3, 1, 0, 0);
        ++stats_.drawCalls;
        stats_.vertices += 3;
        ++stats_.triangles;
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            flatScenePipeline(true));
        ++stats_.pipelineBinds;
        vkCmdSetDepthTestEnable(commandBuffer,
            swapchain_.depthView() ? VK_TRUE : VK_FALSE);
        vkCmdSetDepthWriteEnable(commandBuffer,
            swapchain_.depthView() && writeDepth ? VK_TRUE : VK_FALSE);
    }

    // The islands in view for this scene, placed afresh for every pass: a
    // refraction or an inset sees them from its own camera.
    const BackgroundIslandField& placeBackgroundIslandsFor(
        const RenderFrameData& frameData,
        const PreparedRenderScene& scene)
    {
        BackgroundIslandField& field = backgroundIslandField_;
        field.draws.clear();
        field.waterfalls.clear();
        field.mistSphereCount = 0;
        field.islandCount = 0;
        const auto& settings = frameData.lighting.backgroundIslands;
        if (!settings.enabled) {
            return field;
        }
        const BackgroundIslandView view =
            backgroundIslandView(scene.isoLayout, scene.renderExtent);
        if (frameData.backgroundIslandSource ==
            RenderFrameData::BackgroundIslandSource::Baked) {
            // The level's own islands, where its bake put them.
            expandBackgroundIslands(
                { frameData.backgroundIslands.data(), frameData.backgroundIslandCount },
                view, frameData.effectAnimationTimeSeconds, settings.placement, field);
        } else {
            // A frame that names no arrangement gets one from its board's
            // size, so worlds of different sizes do not share their scenery.
            const uint32_t seed = frameData.backgroundIslandSeed != 0
                ? frameData.backgroundIslandSeed
                : 0x9e3779b9U ^ (frameData.boardWidth * 73856093U) ^
                    (frameData.boardHeight * 19349663U) ^ (frameData.boardDepth * 83492791U);
            placeBackgroundIslands(seed, view, frameData.effectAnimationTimeSeconds,
                settings.placement, field);
        }
        // All of it or none: an island without its trees, or the mist of an
        // island that is not there yet, would show for the frames its models
        // take to load. The frame asks for every model whatever is in view
        // (renderAssetRequirementsForFrame), so this ends once and for good.
        for (const BackgroundIslandDraw& draw : field.draws) {
            const RenderModel model = frameData.backgroundIslandModels[draw.model];
            if (model.isCube() || !models_.modelReady(model)) {
                field.draws.clear();
                field.waterfalls.clear();
                field.mistSphereCount = 0;
                field.islandCount = 0;
                break;
            }
        }
        return field;
    }

    // The CPU twin of shaders/include/BackgroundIslandDraw.glsl.
    struct BackgroundIslandPush {
        // Pushed for every draw.
        Mat4 worldFromModel;
        Vec4 part;
        Vec4 island;
        // Pushed once for the pass.
        Mat4 clipFromWorld;
        Vec4 air;
        Vec4 sunDirection;
        Vec4 skyTint;
        Vec4 sunRadiance;
        Vec4 ambientRadiance;
        Vec4 lightDirection;
    };
    static_assert(offsetof(BackgroundIslandPush, clipFromWorld) == 96);
    static_assert(sizeof(BackgroundIslandPush) == sizeof(GpuDrawInstance));

    // Draws straight after the sky and restores the opaque scene pipeline
    // and its depth state, as drawSkyClouds does. The islands lie far beyond
    // the scene's own depth range, so they are projected with a range of
    // their own, and the depth they wrote is cleared when they are done:
    // nothing on the board, and no pass that reads depth afterwards, ever
    // meets them. They are part of the background, like the sky.
    void drawBackgroundIslands(
        VkCommandBuffer commandBuffer,
        const RenderFrameData& frameData,
        const PreparedRenderScene& scene,
        VkRect2D renderArea,
        const BackgroundIslandField& islands)
    {
        if (islands.draws.empty()) {
            return;
        }
        const auto& settings = frameData.lighting.backgroundIslands;
        // A depth range of their own, fitted to the islands in view: they
        // stand dozens of tiles beyond the board, outside the scene's range.
        IsoRenderLayout reach = scene.isoLayout;
        float nearest = std::numeric_limits<float>::max();
        float farthest = 0.0f;
        for (const BackgroundIslandDraw& draw : islands.draws) {
            const Vec3 centre { draw.sphere.x, draw.sphere.y, draw.sphere.z };
            const float depth = dot(centre - reach.cameraPosition, reach.cameraForward);
            // Peak, keel, trees and drifting rocks all lie within this of
            // the middle of the rim.
            const float bound = draw.sphere.w * 2.5f + 6.0f;
            nearest = std::min(nearest, depth - bound);
            farthest = std::max(farthest, depth + bound);
        }
        reach.nearestDepth = std::max(nearest * 0.9f, 1.0f);
        reach.farthestDepth = std::max(farthest * 1.1f, reach.nearestDepth + 1.0f);
        BackgroundIslandPush push {};
        push.clipFromWorld = isoClipFromWorld(reach, scene.renderExtent);
        push.air = {
            frameData.effectAnimationTimeSeconds,
            settings.haze,
            settings.hazeToSky,
            settings.mistOpacity,
        };
        const Vec3 sun = frameData.lighting.skySunDirection;
        const Vec3 tint = frameData.lighting.skyTint;
        push.sunDirection = { sun.x, sun.y, sun.z, settings.mistGather };
        push.skyTint = { tint.x, tint.y, tint.z, settings.surfaceDetail };
        const Vec3 sunRadiance =
            frameData.lighting.sun.color * frameData.lighting.sun.intensity;
        const Vec3 ambientRadiance =
            frameData.lighting.ambient.color * frameData.lighting.ambient.intensity;
        // The last float of each of these three is the waterfalls': how much
        // their water hides, and the picture's size in pixels, by which a
        // particle too small to show is widened.
        push.sunRadiance = { sunRadiance.x, sunRadiance.y, sunRadiance.z,
            settings.waterfallOpacity };
        push.ambientRadiance = { ambientRadiance.x, ambientRadiance.y, ambientRadiance.z,
            static_cast<float>(renderArea.extent.width) };
        const Vec3 light = normalizeOr(frameData.lighting.sun.direction, sun);
        push.lightDirection = { light.x, light.y, light.z,
            static_cast<float>(renderArea.extent.height) };

        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            pipelines_.backgroundIslands());
        ++stats_.pipelineBinds;
        vkCmdSetCullMode(commandBuffer, VK_CULL_MODE_NONE);
        vkCmdSetDepthTestEnable(commandBuffer, VK_TRUE);
        vkCmdSetDepthWriteEnable(commandBuffer, VK_TRUE);
        constexpr uint32_t perPassOffset = offsetof(BackgroundIslandPush, clipFromWorld);
        vkCmdPushConstants(commandBuffer, pipelines_.layout(),
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            perPassOffset, sizeof(BackgroundIslandPush) - perPassOffset,
            &push.clipFromWorld);

        RenderFrameData::Tile tile {};
        for (const BackgroundIslandDraw& draw : islands.draws) {
            const RenderModel model = frameData.backgroundIslandModels[draw.model];
            if (model.isCube() || !models_.modelReady(model)) {
                continue;
            }
            tile.model = model;
            const auto mesh = models_.meshForTile(tile, configuration_.descriptorFrameIndex);
            if (mesh.vertexBuffer == VK_NULL_HANDLE || mesh.indexCount == 0) {
                continue;
            }
            push.worldFromModel = draw.worldFromModel;
            // A rock's drift is given in tiles; the model is scaled.
            push.part = {
                draw.seed,
                settings.rockDrift / std::max(draw.scale, 0.01f),
                draw.scale,
                0.0f,
            };
            push.island = draw.sphere;
            vkCmdPushConstants(commandBuffer, pipelines_.layout(),
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                0, perPassOffset, &push);
            const VkBuffer vertexBuffer = mesh.vertexBuffer;
            const VkDeviceSize vertexOffset = mesh.vertexOffset;
            vkCmdBindVertexBuffers(commandBuffer, 0, 1, &vertexBuffer, &vertexOffset);
            vkCmdBindIndexBuffer(commandBuffer, mesh.indexBuffer, mesh.indexOffset,
                VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(commandBuffer, mesh.indexCount, 1, 0, 0, 0);
            ++stats_.drawCalls;
            stats_.vertices += mesh.indexCount;
            stats_.triangles += mesh.indexCount / 3;
        }

        // The waterfalls, over the islands and behind whatever of them is
        // nearer: tested against the depth the islands wrote, writing none.
        // No vertex buffers: the shader makes each particle from its number.
        if (!islands.waterfalls.empty() && settings.waterfallOpacity > 0.0f) {
            vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
                pipelines_.backgroundIslandWaterfalls());
            ++stats_.pipelineBinds;
            vkCmdSetCullMode(commandBuffer, VK_CULL_MODE_NONE);
            vkCmdSetDepthTestEnable(commandBuffer, VK_TRUE);
            vkCmdSetDepthWriteEnable(commandBuffer, VK_FALSE);
            constexpr uint32_t vertexCount = backgroundIslandWaterfallParticles * 6U;
            for (const BackgroundIslandWaterfall& waterfall : islands.waterfalls) {
                push.worldFromModel = waterfall.worldFromFall;
                push.part = { waterfall.seed, waterfall.fall, waterfall.width,
                    static_cast<float>(backgroundIslandLiquid(settings.placement.biome)) };
                push.island = waterfall.sphere;
                vkCmdPushConstants(commandBuffer, pipelines_.layout(),
                    VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                    0, perPassOffset, &push);
                vkCmdDraw(commandBuffer, vertexCount, 1, 0, 0);
                ++stats_.drawCalls;
                stats_.vertices += vertexCount;
                stats_.triangles += vertexCount / 3;
            }
            vkCmdSetDepthWriteEnable(commandBuffer, VK_TRUE);
        }

        // Hand the depth buffer back as the pass began it.
        const VkClearAttachment clear {
            .aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT,
            .clearValue = { .depthStencil = { .depth = 1.0f, .stencil = 0 } },
        };
        const VkClearRect area {
            .rect = renderArea,
            .baseArrayLayer = 0,
            .layerCount = 1,
        };
        vkCmdClearAttachments(commandBuffer, 1, &clear, 1, &area);

        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
            flatScenePipeline(true));
        ++stats_.pipelineBinds;
        vkCmdSetCullMode(commandBuffer, VK_CULL_MODE_NONE);
        vkCmdSetDepthTestEnable(commandBuffer, VK_TRUE);
        vkCmdSetDepthWriteEnable(commandBuffer, VK_TRUE);
    }

    void drawTopDownTiles(
        VkCommandBuffer commandBuffer,
        const RenderFrameData& frameData,
        const PreparedRenderScene& scene,
        const ScenePassOptions& options)
    {
        const bool translucentPass = options.translucent;
        for (const RenderFrameData::Tile& tile :
             frameData.tiles) {
            const bool mirrorPreview =
                tile.effect == RenderSurfaceEffect::MirrorEnergy;
            if ((options.content == SceneContent::MirrorPreviewOnly &&
                    !mirrorPreview) ||
                (options.content == SceneContent::WithoutMirrorPreview &&
                    mirrorPreview)) {
                continue;
            }
            drawTile(
                commandBuffer,
                scene.tileLayout,
                tile,
                frameData.lighting);
        }
        if (!translucentPass &&
            options.content != SceneContent::MirrorPreviewOnly) {
            vkCmdSetDepthWriteEnable(
                commandBuffer, VK_FALSE);
            drawTopDownGridOverlay(
                commandBuffer,
                scene.tileLayout,
                frameData);
        }
    }

    // Ice and crystal are drawn with the translucent pass, which writes no
    // depth, because they blur what stands behind them. They are solid all
    // the same, and whatever reads the published scene depth has to find
    // them there: without it the fog of war was laid over a crystal by the
    // depth of the ground behind it, and cut the crystal off wherever that
    // ground lay under fog.
    static bool writesBlurredSolidDepth(const RenderFrameData::Tile& tile)
    {
        return tile.blurBehind && !tile.pickOnly && !tile.isEditorPreview &&
            !tile.isResizePreview && tile.color.w > 0.0f && tile.height > 0.0f &&
            tile.effect == RenderSurfaceEffect::Standard;
    }

    // Writes the depth of every blurred solid at the end of the opaque
    // pass, before that depth is published, and no colour. The outline
    // shaders draw it: with no width they place a mesh exactly where it
    // stands, a hair behind its surface (see Outline.glsl), so the solid's
    // own colour still passes the depth test in the translucent pass.
    void drawBlurredSolidDepth(
        VkCommandBuffer commandBuffer,
        const PreparedRenderScene& scene,
        const RenderFrameData& frameData)
    {
        if (configuration_.wireframeEnabled || !swapchain_.depthView()) {
            return;
        }
        VkPipeline boundPipeline = VK_NULL_HANDLE;
        for (std::size_t tileIndex = 0; tileIndex < frameData.tiles.size(); ++tileIndex) {
            const auto& tile = frameData.tiles[tileIndex];
            if (!writesBlurredSolidDepth(tile) ||
                !scene.renderables[tileIndex].mainSceneVisible) {
                continue;
            }
            const bool box = tile.model.isCube();
            if (!box && !models_.tileReadyForDraw(tile, configuration_.descriptorFrameIndex)) {
                continue;
            }
            const bool skinned = !box && models_.modelUsesGpuSkinning(tile.model);
            const VkPipeline pipeline = box ? pipelines_.outlineBox()
                : skinned ? pipelines_.outlineSkinned() : pipelines_.outline();
            if (boundPipeline == VK_NULL_HANDLE) {
                vkCmdSetFrontFace(commandBuffer, VK_FRONT_FACE_CLOCKWISE);
                vkCmdSetCullMode(commandBuffer, VK_CULL_MODE_BACK_BIT);
                vkCmdSetDepthTestEnable(commandBuffer, VK_TRUE);
                vkCmdSetDepthWriteEnable(commandBuffer, VK_TRUE);
            }
            if (pipeline != boundPipeline) {
                vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
                ++stats_.pipelineBinds;
                boundPipeline = pipeline;
            }
            // No width and no colour: depth alone.
            const uint32_t instance = writeDrawInstance(GpuDrawInstance {
                .vertices = IsoScenePreparer::modelWorldTransform(tile),
                .passData = { Vec4 {},
                    groundDebrisAnimationData(tile, frameData.effectAnimationTimeSeconds),
                    Vec4 {}, Vec4 {} },
                .color = Vec4 {},
            });
            if (box) {
                vkCmdDraw(commandBuffer, 36, 1, 0, instance);
                ++stats_.drawCalls;
                stats_.vertices += 36;
                stats_.triangles += 12;
            } else {
                const auto mesh = models_.meshForTile(tile, configuration_.descriptorFrameIndex);
                drawModel(commandBuffer, mesh, 1, skinned ? mesh.firstInstance : instance, instance);
            }
        }
        if (boundPipeline != VK_NULL_HANDLE) {
            vkCmdSetDepthWriteEnable(commandBuffer, VK_FALSE);
            vkCmdSetCullMode(commandBuffer, VK_CULL_MODE_NONE);
            vkCmdSetFrontFace(commandBuffer, VK_FRONT_FACE_COUNTER_CLOCKWISE);
        }
    }

    static bool hasInteractionOutline(const RenderFrameData::Tile& tile)
    {
        return tile.interactionOutline && (!tile.pickOnly || tile.interactionOutlineOnly) &&
            !tile.isEditorPreview && !tile.isResizePreview && tile.color.w > 0.0f && tile.height > 0.0f &&
            (tile.effect == RenderSurfaceEffect::Standard ||
                tile.effect == RenderSurfaceEffect::PlateEnergy);
    }

    bool drawInteractionOutlines(
        VkCommandBuffer commandBuffer,
        const PreparedRenderScene& scene,
        const RenderFrameData& frameData,
        Vec2 viewportExtent,
        InteractionOutlinePass pass)
    {
        if (configuration_.wireframeEnabled || !swapchain_.depthView()) {
            return false;
        }
        const float renderScale = static_cast<float>(swapchain_.renderExtent().width) /
            static_cast<float>(std::max(1U, swapchain_.displayExtent().width));
        const bool depthMask = pass == InteractionOutlinePass::FacetedDepthMask;
        const bool facetedPass = depthMask || pass == InteractionOutlinePass::FacetedContour;
        const bool translucentPass = facetedPass || pass == InteractionOutlinePass::Translucent;
        VkPipeline boundPipeline = VK_NULL_HANDLE;
        for (std::size_t tileIndex = 0; tileIndex < frameData.tiles.size(); ++tileIndex) {
            const auto& tile = frameData.tiles[tileIndex];
            if (!hasInteractionOutline(tile) ||
                !scene.renderables[tileIndex].mainSceneVisible) {
                continue;
            }
            const bool box = tile.model.isCube();
            if (!translucentPass && box != (pass == InteractionOutlinePass::OpaqueBoxes)) {
                continue;
            }
            if (!box && !models_.tileReadyForDraw(tile, configuration_.descriptorFrameIndex)) {
                continue;
            }
            const bool transparent = tile.blurBehind || tile.color.w < 1.0f || (!box &&
                !models_.materialForModel(tile.model).policy.hasOpaqueOrMask);
            const bool facetedHull = transparent && !box && tile.facetedInteractionOutline;
            if (transparent != translucentPass || facetedHull != facetedPass) {
                continue;
            }
            const bool skinned = !box && models_.modelUsesGpuSkinning(tile.model);
            const VkPipeline pipeline = box ? pipelines_.outlineBox()
                : skinned ? pipelines_.outlineSkinned() : pipelines_.outline();
            if (pipeline != boundPipeline) {
                vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
                ++stats_.pipelineBinds;
                boundPipeline = pipeline;
            }
            const bool surfaceContour = transparent && !facetedHull;
            Vec4 color = config::interactionOutlineColor;
            color.w *= std::clamp(tile.color.w, 0.0f, 1.0f);
            // The crystal already blended over the scene. Its front depth
            // masks the expanded backfaces without painting over the glass.
            const uint32_t instance = writeDrawInstance(GpuDrawInstance {
                .vertices = IsoScenePreparer::modelWorldTransform(tile),
                .passData = { Vec4 {
                    viewportExtent.x, viewportExtent.y,
                    depthMask ? 0.0f : config::interactionOutlineWidthPixels * renderScale,
                    facetedHull ? 3.0f : surfaceContour ? (box ? 1.0f : 2.0f) : 0.0f,
                }, groundDebrisAnimationData(tile, frameData.effectAnimationTimeSeconds), Vec4 {}, Vec4 {} },
                .color = depthMask ? Vec4 {} : color,
            });
            vkCmdSetFrontFace(commandBuffer, VK_FRONT_FACE_CLOCKWISE);
            vkCmdSetDepthWriteEnable(commandBuffer, depthMask ? VK_TRUE : VK_FALSE);
            vkCmdSetCullMode(commandBuffer,
                depthMask || surfaceContour ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_FRONT_BIT);
            if (box) {
                vkCmdDraw(commandBuffer, 36, 1, 0, instance);
                ++stats_.drawCalls;
                stats_.vertices += 36;
                stats_.triangles += 12;
                stats_.visibleFaces += 6;
            } else {
                const auto mesh = models_.meshForTile(tile, configuration_.descriptorFrameIndex);
                drawModel(commandBuffer, mesh, 1, skinned ? mesh.firstInstance : instance, instance);
            }
        }
        if (boundPipeline != VK_NULL_HANDLE) {
            if (depthMask) {
                vkCmdSetDepthWriteEnable(commandBuffer, VK_FALSE);
            }
            vkCmdSetCullMode(commandBuffer, VK_CULL_MODE_NONE);
            vkCmdSetFrontFace(commandBuffer, VK_FRONT_FACE_COUNTER_CLOCKWISE);
        }
        return boundPipeline != VK_NULL_HANDLE;
    }

    void drawDebugOutlineTile(
        VkCommandBuffer commandBuffer,
        const RenderFrameData::Tile& tile,
        const GpuDrawInstance& draw,
        VkPipeline& boundPipeline)
    {
        const bool box = tile.model.isCube();
        const bool skinned = !box && models_.modelUsesGpuSkinning(tile.model);
        const VkPipeline pipeline = box ? pipelines_.outlineBox()
            : skinned ? pipelines_.outlineSkinned() : pipelines_.outline();
        if (pipeline != boundPipeline) {
            vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
            ++stats_.pipelineBinds;
            boundPipeline = pipeline;
        }
        const uint32_t instance = writeDrawInstance(draw);
        if (box) {
            vkCmdDraw(commandBuffer, 36, 1, 0, instance);
            ++stats_.drawCalls;
            stats_.vertices += 36;
            stats_.triangles += 12;
            stats_.visibleFaces += 6;
        } else {
            const auto mesh = models_.meshForTile(tile, configuration_.descriptorFrameIndex);
            drawModel(commandBuffer, mesh, 1, skinned ? mesh.firstInstance : instance, instance);
        }
    }

    void drawOccludedEntities(
        VkCommandBuffer commandBuffer,
        const PreparedRenderScene& scene,
        const RenderFrameData& frameData)
    {
        if (!swapchain_.depthView() || configuration_.wireframeEnabled) {
            return;
        }
        constexpr float silhouetteMode = 4.0f;
        constexpr float depthBias = 0.00001f;
        constexpr Vec4 highlightColor { 1.0f, 0.63f, 0.12f, 0.8f };
        const Mat4 clipFromWorld = isoClipFromWorld(scene.isoLayout, scene.renderExtent);
        vkCmdSetDepthTestEnable(commandBuffer, VK_TRUE);
        vkCmdSetDepthWriteEnable(commandBuffer, VK_FALSE);
        vkCmdSetDepthCompareOp(commandBuffer, VK_COMPARE_OP_GREATER);
        vkCmdSetFrontFace(commandBuffer, VK_FRONT_FACE_CLOCKWISE);
        vkCmdSetCullMode(commandBuffer, VK_CULL_MODE_BACK_BIT);

        VkPipeline boundPipeline = VK_NULL_HANDLE;
        for (std::size_t tileIndex = 0; tileIndex < frameData.tiles.size(); ++tileIndex) {
            const auto& tile = frameData.tiles[tileIndex];
            const auto& renderable = scene.renderables[tileIndex];
            if (!hasInteractionOutline(tile) || !renderable.mainSceneVisible ||
                (!tile.model.isCube() && !models_.tileReadyForDraw(tile, configuration_.descriptorFrameIndex))) {
                continue;
            }
            Aabb bounds = renderable.worldBounds;
            if (!tile.model.isCube() && !models_.modelUsesGpuSkinning(tile.model)) {
                // Authored models such as the End plate can extend beyond the
                // grid proxy used for picking and scene preparation.
                bounds = merge(bounds, modelWorldBounds(tile, models_.boundsForModel(tile.model)));
            }
            if (!bounds.valid()) {
                continue;
            }
            // Compare at the near side of the entity's bounds so overlapping
            // parts of its own mesh cannot trigger the highlight.
            float nearestDepth = 1.0f;
            for (Vec3 corner : corners(bounds)) {
                const Vec4 clip = transform(clipFromWorld, toVec4(corner, 1.0f));
                if (clip.w <= 0.0f) {
                    nearestDepth = 0.0f;
                    break;
                }
                nearestDepth = std::min(nearestDepth, clip.z / clip.w);
            }
            if (nearestDepth <= depthBias || nearestDepth >= 1.0f) {
                continue;
            }
            drawDebugOutlineTile(commandBuffer, tile, {
                .vertices = IsoScenePreparer::modelWorldTransform(tile),
                .passData = { Vec4 { 0.0f, 0.0f, nearestDepth - depthBias, silhouetteMode },
                    groundDebrisAnimationData(tile, frameData.effectAnimationTimeSeconds), Vec4 {}, Vec4 {} },
                .color = highlightColor,
            }, boundPipeline);
        }
        vkCmdSetDepthCompareOp(commandBuffer, VK_COMPARE_OP_LESS_OR_EQUAL);
        vkCmdSetCullMode(commandBuffer, VK_CULL_MODE_NONE);
        vkCmdSetFrontFace(commandBuffer, VK_FRONT_FACE_COUNTER_CLOCKWISE);
    }

    void drawDebugView(
        VkCommandBuffer commandBuffer,
        const PreparedRenderScene& scene,
        const RenderFrameData& frameData)
    {
        if (frameData.showOccludedEntities) {
            drawOccludedEntities(commandBuffer, scene, frameData);
        }
        if (frameData.debugItemOutlines.empty() && frameData.debugItemLinks.empty()) {
            return;
        }
        vkCmdSetDepthWriteEnable(commandBuffer, VK_FALSE);
        vkCmdSetFrontFace(commandBuffer, VK_FRONT_FACE_CLOCKWISE);
        VkPipeline boundPipeline = VK_NULL_HANDLE;
        for (const auto& tile : frameData.debugItemOutlines) {
            const bool box = tile.model == cubeModel;
            if (!box && !models_.tileReadyForDraw(tile, configuration_.descriptorFrameIndex)) {
                continue;
            }
            vkCmdSetCullMode(commandBuffer, box ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_FRONT_BIT);
            drawDebugOutlineTile(commandBuffer, tile, {
                .vertices = IsoScenePreparer::modelWorldTransform(tile),
                .passData = { Vec4 {
                    scene.renderExtent.x, scene.renderExtent.y, 2.0f, box ? 1.0f : 0.0f,
                }, groundDebrisAnimationData(tile, frameData.effectAnimationTimeSeconds), Vec4 {}, Vec4 {} },
                .color = tile.color,
            }, boundPipeline);
        }
        vkCmdSetCullMode(commandBuffer, VK_CULL_MODE_NONE);
        vkCmdSetFrontFace(commandBuffer, VK_FRONT_FACE_COUNTER_CLOCKWISE);
        // Draw links over the scene so walls and occupants cannot hide the
        // relationship. Outlines retain depth testing against the actual scene.
        vkCmdSetDepthTestEnable(commandBuffer, VK_FALSE);
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.debugLink());
        ++stats_.pipelineBinds;
        const Mat4 clipFromWorld = isoClipFromWorld(scene.isoLayout, scene.renderExtent);
        uint32_t runFirst = 0;
        uint32_t runCount = 0;
        const auto flush = [&] {
            drawQuadRun(commandBuffer, runFirst, runCount);
            runCount = 0;
        };
        for (const auto& link : frameData.debugItemLinks) {
            Vec4 from = transform(clipFromWorld, toVec4(link.from, 1.0f));
            Vec4 to = transform(clipFromWorld, toVec4(link.to, 1.0f));
            // Clip before dividing by w, including for a detached debug camera.
            float lower = 0.0f;
            float upper = 1.0f;
            const auto clipPlane = [&](float a, float b) {
                if (a < 0.0f && b < 0.0f) { return false; }
                if (a < 0.0f) { lower = std::max(lower, a / (a - b)); }
                if (b < 0.0f) { upper = std::min(upper, a / (a - b)); }
                return lower <= upper;
            };
            if (!clipPlane(from.w + from.x, to.w + to.x) ||
                !clipPlane(from.w - from.x, to.w - to.x) ||
                !clipPlane(from.w + from.y, to.w + to.y) ||
                !clipPlane(from.w - from.y, to.w - to.y) ||
                !clipPlane(from.z, to.z) ||
                !clipPlane(from.w - from.z, to.w - to.z)) {
                continue;
            }
            const Vec4 delta = to - from;
            to = from + delta * upper;
            from += delta * lower;
            if (from.w <= 0.00001f || to.w <= 0.00001f) { continue; }
            const Vec3 start = xyz(from / from.w);
            const Vec3 end = xyz(to / to.w);
            Vec2 pixels {
                (end.x - start.x) * scene.renderExtent.x * 0.5f,
                (end.y - start.y) * scene.renderExtent.y * 0.5f,
            };
            const float distance = length(pixels);
            using Style = RenderFrameData::DebugItemLink::Style;
            const bool marker = link.style == Style::Stop;
            if (distance < 1.0f && !marker) { continue; }
            if (marker) { pixels = { 1.0f, 0.0f }; }
            const float directionLength = marker ? 1.0f : distance;
            constexpr float dotRadius = 3.0f;
            constexpr float dotBorder = 1.0f;
            const float halfWidth = link.style == Style::Dots
                ? dotRadius + dotBorder + 1.0f : 8.0f;
            const float dotSpacing = link.style == Style::Dots ? 12.0f : 48.0f;
            const float spacing = distance /
                std::max(1.0f, std::round(distance / dotSpacing));
            const Vec3 side {
                -pixels.y / directionLength * (2.0f * halfWidth) / scene.renderExtent.x,
                pixels.x / directionLength * (2.0f * halfWidth) / scene.renderExtent.y,
                0.0f,
            };
            // Extend the quad so complete dots can sit at both top-center
            // anchors. Fit the spacing to the segment to end on a dot too.
            const Vec3 cap {
                pixels.x / directionLength * (2.0f * halfWidth) / scene.renderExtent.x,
                pixels.y / directionLength * (2.0f * halfWidth) / scene.renderExtent.y,
                0.0f,
            };
            const uint32_t instance = writeDrawInstance(GpuDrawInstance {
                .vertices = quadVertices({
                    start - cap - side, end + cap - side,
                    end + cap + side, start - cap + side,
                }, clipSpaceQuad),
                .passData = { Vec4 { spacing, dotRadius, dotBorder,
                    static_cast<float>(link.style) }, Vec4 {}, Vec4 {}, Vec4 {} },
                .color = link.color,
                .materialOptions = { -halfWidth, distance + 2.0f * halfWidth, 2.0f * halfWidth, distance },
            });
            if (runCount && instance != runFirst + runCount) { flush(); }
            if (!runCount) { runFirst = instance; }
            ++runCount;
            ++stats_.visibleFaces;
            stats_.vertices += 6;
            stats_.triangles += 2;
        }
        flush();
        vkCmdSetDepthTestEnable(commandBuffer, swapchain_.depthView() ? VK_TRUE : VK_FALSE);
    }

    void drawDebugCoordinateLabels(
        VkCommandBuffer commandBuffer,
        const VulkanSceneRecorder::SceneInput& input,
        VkExtent2D targetExtent,
        VkRect2D sceneRect)
    {
        if (sceneRect.extent.width == 0 || sceneRect.extent.height == 0 ||
            debugLabelFont_->pixelHeight <= 0.0f) { return; }
        const auto& font = *debugLabelFont_;
        constexpr float fontSize = 32.0f;
        const float scale = fontSize / font.pixelHeight;
        const Vec2 viewport { static_cast<float>(targetExtent.width), static_cast<float>(targetExtent.height) };
        const Mat4 clipFromWorld = isoClipFromWorld(input.prepared.isoLayout, input.prepared.renderExtent);
        const RenderFrameData::Lighting unlit {};
        const auto draw = [&](const UiDrawCommand& command) {
            drawQuadRun(commandBuffer, drawUiRect(command, viewport, unlit), 1);
        };
        vkCmdSetScissor(commandBuffer, 0, 1, &sceneRect);
        for (const auto& label : input.frameData.debugItemLabels) {
            const Vec4 clip = transform(clipFromWorld, toVec4(label.position, 1.0f));
            if (clip.w <= 0.00001f || clip.z < 0.0f || clip.z > clip.w ||
                std::abs(clip.x) > clip.w || std::abs(clip.y) > clip.w) {
                continue;
            }
            const Vec2 anchor {
                static_cast<float>(sceneRect.offset.x) + (clip.x / clip.w * 0.5f + 0.5f) * static_cast<float>(sceneRect.extent.width),
                static_cast<float>(sceneRect.offset.y) + (0.5f - clip.y / clip.w * 0.5f) * static_cast<float>(sceneRect.extent.height),
            };
            std::array<char, RenderFrameData::DebugItemLabel::textCapacity> text {};
            std::snprintf(text.data(), text.size(), "(%d, %d, %d)",
                label.cell.x, label.cell.y, label.cell.z);
            float width = 0.0f;
            for (const char* character = text.data(); *character; ++character) {
                width += font.glyphs[static_cast<std::size_t>(*character - 32)].advance * scale;
            }
            const float height = font.lineHeight * scale;
            const Vec2 position { anchor.x - width * 0.5f, anchor.y - height - 12.0f };
            draw({
                .rect = { position - Vec2 { 8.0f, 4.0f }, { width + 16.0f, height + 8.0f } },
                .color = { 0.01f, 0.015f, 0.02f, 0.9f },
            });
            float cursor = position.x;
            const float baseline = position.y + font.ascent * scale;
            for (const char* character = text.data(); *character; ++character) {
                const auto& glyph = font.glyphs[static_cast<std::size_t>(*character - 32)];
                if (glyph.size.x > 0.0f && glyph.size.y > 0.0f) {
                    draw({
                        .kind = UiDrawKind::FontGlyph,
                        .rect = { { cursor + glyph.offset.x * scale, baseline + glyph.offset.y * scale },
                            glyph.size * scale },
                        .uvRect = glyph.uv,
                        .color = { 1.0f, 1.0f, 1.0f, 1.0f },
                    });
                }
                cursor += glyph.advance * scale;
            }
        }
        const VkRect2D fullTarget { {0, 0}, targetExtent };
        vkCmdSetScissor(commandBuffer, 0, 1, &fullTarget);
    }

    void recordOverlayRendering(
        VkCommandBuffer commandBuffer,
        VkImage colorImage,
        VkImageView colorView,
        VkExtent2D targetExtent,
        const UiDrawData& uiDrawData,
        bool renderGameUi,
        bool renderImGui,
        bool clearTarget,
        const VulkanSceneRecorder::SceneInput* debugScene = nullptr)
    {
        SOKOBAN_PROFILE_SCOPE("Renderer.Record UI overlay");
#if !SOKOBAN_ENABLE_DEBUG_UI
        renderImGui = false;
#endif
        const bool hasDebugLabels = renderGameUi && debugScene && debugLabelFont_ &&
            !debugScene->frameData.debugItemLabels.empty();
        const bool hasGameUi =
            renderGameUi &&
            !uiDrawData.commands.empty() &&
            uiDrawData.viewportSize.x > 0.0f &&
            uiDrawData.viewportSize.y > 0.0f;
        if (!hasGameUi && !hasDebugLabels && !renderImGui) {
            return;
        }
        beginOverlayRendering(
            commandBuffer, colorImage, colorView, targetExtent, clearTarget);

        if (hasGameUi || hasDebugLabels) {
            bindUiPassState(commandBuffer, targetExtent);
            if (hasDebugLabels) {
                drawDebugCoordinateLabels(commandBuffer, *debugScene, targetExtent,
                    sceneDestination(uiDrawData, targetExtent).value_or(VkRect2D { {0, 0}, targetExtent }));
            }
            if (hasGameUi) {
                drawGameUi(commandBuffer, uiDrawData, targetExtent);
            }
        }
        if (renderImGui) {
            renderDebugUi(commandBuffer);
        }
        vkCmdEndRendering(commandBuffer);
    }

    void beginOverlayRendering(
        VkCommandBuffer commandBuffer,
        VkImage colorImage,
        VkImageView colorView,
        VkExtent2D targetExtent,
        bool clearTarget)
    {
        if (!clearTarget) {
            // The target was last written as a colour attachment, by the
            // tonemap or by the upscale's hand-over, and is loaded here.
            vulkanResources::transitionImage(
                commandBuffer,
                colorImage,
                vulkanResources::subresourceRange(VK_IMAGE_ASPECT_COLOR_BIT),
                {
                    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                },
                {
                    VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                    VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT |
                        VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                },
                VK_DEPENDENCY_BY_REGION_BIT);
            ++stats_.imageBarriers;
        }

        const VkClearValue clearValue {
            .color = { { 0.025f, 0.03f, 0.04f, 1.0f } },
        };

        const VkRenderingAttachmentInfo colorAttachment {
            .sType =
                VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = colorView,
            .imageLayout =
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .loadOp = clearTarget
                ? VK_ATTACHMENT_LOAD_OP_CLEAR
                : VK_ATTACHMENT_LOAD_OP_LOAD,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
            .clearValue = clearValue,
        };
        const VkRenderingInfo renderingInfo {
            .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
            .renderArea = {
                .offset = { 0, 0 },
                .extent = targetExtent,
            },
            .layerCount = 1,
            .colorAttachmentCount = 1,
            .pColorAttachments = &colorAttachment,
        };
        vkCmdBeginRendering(commandBuffer, &renderingInfo);
        ++stats_.renderPasses;
    }

    void bindUiPassState(VkCommandBuffer commandBuffer, VkExtent2D targetExtent)
    {
        const VkViewport viewport {
            .x = 0.0f,
            .y = static_cast<float>(
                targetExtent.height),
            .width = static_cast<float>(
                targetExtent.width),
            .height = -static_cast<float>(
                targetExtent.height),
            .minDepth = 0.0f,
            .maxDepth = 1.0f,
        };
        const VkRect2D scissor {
            .offset = { 0, 0 },
            .extent = targetExtent,
        };
        vkCmdBindPipeline(
            commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            pipelines_.ui());
        ++stats_.pipelineBinds;
        bindDescriptorSet(commandBuffer);
        vkCmdSetViewport(commandBuffer, 0, 1, &viewport);
        vkCmdSetScissor(commandBuffer, 0, 1, &scissor);
        vkCmdSetCullMode(commandBuffer, VK_CULL_MODE_NONE);
        vkCmdSetFrontFace(
            commandBuffer,
            VK_FRONT_FACE_COUNTER_CLOCKWISE);
        vkCmdSetPrimitiveTopology(
            commandBuffer,
            VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
        vkCmdSetLineWidth(commandBuffer, 1.0f);
        vkCmdSetDepthTestEnable(commandBuffer, VK_FALSE);
        vkCmdSetDepthWriteEnable(commandBuffer, VK_FALSE);
        vkCmdSetDepthCompareOp(
            commandBuffer, VK_COMPARE_OP_ALWAYS);
    }

    // Draws the UI commands in order, merging neighbours that share a clip
    // rectangle and sit in consecutive instances into one draw.
    void drawGameUi(
        VkCommandBuffer commandBuffer,
        const UiDrawData& uiDrawData,
        VkExtent2D targetExtent)
    {
        const VkRect2D scissor {
            .offset = { 0, 0 },
            .extent = targetExtent,
        };
        const RenderFrameData::Lighting unlit {};
        uint32_t first = 0, count = 0;
        std::optional<UiRect> activeClip;
        bool clipVisible = true;
        const auto flush = [&] {
            if (count) {
                drawQuadRun(commandBuffer, first, count);
                count = 0;
            }
        };
        for (const UiDrawCommand& command : uiDrawData.commands) {
            if (command.clip != activeClip) {
                flush();
                activeClip = command.clip;
                const VkRect2D commandScissor = activeClip
                    ? uiScissor(*activeClip, uiDrawData.viewportSize, targetExtent)
                    : scissor;
                clipVisible = commandScissor.extent.width > 0 &&
                    commandScissor.extent.height > 0;
                if (clipVisible) {
                    vkCmdSetScissor(commandBuffer, 0, 1, &commandScissor);
                }
            }
            if (!clipVisible) continue;
            const uint32_t instance = drawUiRect(command, uiDrawData.viewportSize, unlit);
            if (count && instance != first + count) {
                flush();
            }
            if (!count) first = instance;
            ++count;
        }
        flush();
    }

    void drawTile(
        VkCommandBuffer commandBuffer,
        const TileRenderLayout& layout,
        const RenderFrameData::Tile& tile,
        const RenderFrameData::Lighting& lighting)
    {
        const Vec2 origin {
            layout.boardBottomLeft.x +
                tile.position.x * layout.tileSize.x,
            layout.boardBottomLeft.y +
                tile.position.y * layout.tileSize.y,
        };
        const Vec2 size {
            layout.tileSize.x * tile.size.x,
            layout.tileSize.y * tile.size.y,
        };
        drawQuadRun(
            commandBuffer,
            drawFace(
            {
                Vec3 { origin.x, origin.y, 0.0f },
                Vec3 { origin.x + size.x, origin.y, 0.0f },
                Vec3 {
                    origin.x + size.x,
                    origin.y + size.y,
                    0.0f },
                Vec3 { origin.x, origin.y + size.y, 0.0f },
            },
            tile.color,
            {},
            lighting,
            false,
            {},
            {},
            0.0f,
            false,
            true),
            1);
    }

    // One pass of the isometric scene, in the order its blending needs: the
    // tile faces, the models, the interaction outlines over both, and last
    // the particles.
    void drawIsoFrame(
        VkCommandBuffer commandBuffer,
        const PreparedRenderScene& scene,
        const RenderFrameData& frameData,
        bool translucentPass,
        bool writeDepth,
        SceneContent content,
        bool profileOpaqueGeometry,
        bool profileParticles,
        Vec2 viewportExtent)
    {
        drawIsoFaces(
            commandBuffer, scene, frameData, translucentPass, content,
            profileOpaqueGeometry);
        const bool opaqueMeshOutlinesDrawn = drawIsoModels(
            commandBuffer, scene, frameData, translucentPass, writeDepth,
            content, profileOpaqueGeometry, viewportExtent);
        const bool opaquePass = !translucentPass;
        if (content != SceneContent::MirrorPreviewOnly) {
            // Pick-only hulls can be present without a matching surface draw.
            if (opaquePass && !opaqueMeshOutlinesDrawn) {
                drawInteractionOutlines(commandBuffer, scene, frameData, viewportExtent,
                    InteractionOutlinePass::OpaqueMeshes);
            }
            drawInteractionOutlines(commandBuffer, scene, frameData, viewportExtent,
                translucentPass ? InteractionOutlinePass::Translucent :
                    InteractionOutlinePass::OpaqueBoxes);
        }
        if (translucentPass &&
            content != SceneContent::MirrorPreviewOnly &&
            !scene.particles.empty()) {
            drawParticles(commandBuffer, scene, profileParticles);
            drawFlameForegroundModels(commandBuffer, scene, frameData, content);
        }
    }

    // The faces of one pass, in prepared order, as runs of consecutive draw
    // instances. Ground chunks go first in the opaque pass.
    void drawIsoFaces(
        VkCommandBuffer commandBuffer,
        const PreparedRenderScene& scene,
        const RenderFrameData& frameData,
        bool translucentPass,
        SceneContent content,
        bool profileOpaqueGeometry)
    {
        const std::vector<std::size_t>& faceIndices =
            translucentPass
            ? scene.translucentFaceIndices
            : scene.opaqueFaceIndices;
        const bool opaquePass = !translucentPass;
        if (profileOpaqueGeometry) {
            gpuProfiler_.beginPhase(
                commandBuffer,
                configuration_.descriptorFrameIndex,
                VulkanGpuPhase::SceneFaces);
        }
        VkPipeline boundFacePipeline = flatScenePipeline(opaquePass);
        if (!translucentPass && content != SceneContent::MirrorPreviewOnly &&
            scene.groundChunks && !scene.groundChunkDraws.empty()) {
            drawGroundChunks(commandBuffer, scene, frameData);
            vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, boundFacePipeline);
            ++stats_.pipelineBinds;
        }
        uint32_t runFirst = 0;
        uint32_t runCount = 0;
        uint32_t runVertices = 6;
        const auto flushFaceRun = [&] {
            drawQuadRun(commandBuffer, runFirst, runCount, runVertices);
            runCount = 0;
        };
        // The whole pass stays on LESS_OR_EQUAL, deliberately.
        //
        // LESS is the textbook compare op for a front-to-back opaque pass and
        // it was tried here. It is the wrong trade for this renderer, because
        // projectIsoPoint clamps z to [0, 1] instead of clipping: anything
        // that lands on the far plane arrives at exactly 1.0, and the depth
        // buffer is cleared to exactly 1.0. Under LESS such a surface does
        // not degrade, it vanishes - an entire row of tiles at a time, with
        // nothing on screen to say why. Under LESS_OR_EQUAL it still draws.
        //
        // What made surfaces land on the far plane at all is fixed at the
        // source, in calculateIsoLayout: the depth range now covers every
        // drawn tile rather than only the ones that frame the camera, so
        // nothing is clamped and no two surfaces share z = 1.0. That removes
        // the ties instead of choosing a winner for them, which is why the
        // stricter compare op is no longer buying anything.
        for (std::size_t position = 0; position < faceIndices.size();
             ++position) {
            const std::size_t faceIndex = faceIndices[position];
            const PreparedIsoFace& face =
                scene.isoFaces[faceIndex];
            const bool mirrorPreview =
                face.material == PreparedSurfaceMaterial::MirrorEnergy;
            if ((content == SceneContent::MirrorPreviewOnly &&
                    !mirrorPreview) ||
                (content == SceneContent::WithoutMirrorPreview &&
                    mirrorPreview)) {
                continue;
            }
            const RenderFrameData::GroundSplatRegion* splatRegion =
                frameData.groundSplatRegionAt(face.cell);
            const GroundSplatTextures& splatTextures = face.groundSplat
                ? *face.groundSplat
                : splatRegion ? splatRegion->textures : frameData.groundSplat;
            // A face in the opaque list can still carry a sub-1.0 alpha - the
            // editor's ladder-rung preview does - and those must keep the
            // blend unit. Everything else in this pass writes coverage it
            // fully owns. Alpha from a sampled texture is not visible here;
            // there is no alpha mode in the material model yet, and adding one
            // belongs with real materials rather than in this pass.
            const bool opaqueSurface = opaquePass && face.color.w >= 1.0f;
            const VkPipeline desiredPipeline =
                isoFacePipeline(face, splatTextures.valid(), opaqueSurface);
            if (desiredPipeline != boundFacePipeline) {
                // The run ends here: a pipeline change is the only thing that
                // can interrupt one, because everything else that used to
                // differ per draw now lives in the instance entry.
                flushFaceRun();
                vkCmdBindPipeline(
                    commandBuffer,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    desiredPipeline);
                ++stats_.pipelineBinds;
                boundFacePipeline = desiredPipeline;
                // Bodies have pipelines of their own, so a run is never mixed.
                runVertices = face.material == PreparedSurfaceMaterial::GroundBody
                    ? groundBodyVertexCount : 6;
            }
            const uint32_t faceInstance = writeIsoFaceInstance(
                scene, frameData, face, splatRegion, splatTextures);
            // Entries are handed out in order, so a run is simply a
            // contiguous span of them. The guard is defensive: if anything
            // ever allocates an entry mid-loop the run breaks cleanly rather
            // than drawing someone else's face.
            if (runCount != 0 && faceInstance != runFirst + runCount) {
                flushFaceRun();
            }
            if (runCount == 0) {
                runFirst = faceInstance;
            }
            ++runCount;
        }
        flushFaceRun();
        if (profileOpaqueGeometry) {
            gpuProfiler_.endPhase(
                commandBuffer,
                configuration_.descriptorFrameIndex,
                VulkanGpuPhase::SceneFaces);
        }
    }

    [[nodiscard]] VkPipeline isoFacePipeline(
        const PreparedIsoFace& face,
        bool splatTexturesValid,
        bool opaqueSurface) const
    {
        switch (face.material) {
        case PreparedSurfaceMaterial::Water:
            return pipelines_.water();
        case PreparedSurfaceMaterial::MirrorEnergy:
        case PreparedSurfaceMaterial::GateEnergy:
        case PreparedSurfaceMaterial::EnemyGateEnergy:
        case PreparedSurfaceMaterial::LinkedObjectAura:
            return pipelines_.mirrorEnergy();
        case PreparedSurfaceMaterial::PortalEnergy:
        case PreparedSurfaceMaterial::PortalBeam:
            return pipelines_.portalEnergy();
        case PreparedSurfaceMaterial::GroundSplat:
            // Falls back to the flat tile shader when the manifest
            // does not provide the ground textures.
            if (!splatTexturesValid) {
                return flatScenePipeline(opaqueSurface);
            }
            return opaqueSurface
                ? pipelines_.groundSplatOpaque()
                : pipelines_.groundSplat();
        case PreparedSurfaceMaterial::GroundBody:
            return opaqueSurface ? pipelines_.groundBodyOpaque() : pipelines_.groundBody();
        case PreparedSurfaceMaterial::ResizePreview:
        case PreparedSurfaceMaterial::Standard:
            return flatScenePipeline(opaqueSurface);
        }
        return flatScenePipeline(opaqueSurface);
    }

    // Writes the draw-instance entry of one face in the form its material
    // needs and returns the index of that entry.
    [[nodiscard]] uint32_t writeIsoFaceInstance(
        const PreparedRenderScene& scene,
        const RenderFrameData& frameData,
        const PreparedIsoFace& face,
        const RenderFrameData::GroundSplatRegion* splatRegion,
        const GroundSplatTextures& splatTextures)
    {
        if (face.material == PreparedSurfaceMaterial::Water) {
            return drawWaterFace(
                face.worldVertices,
                face.color,
                face.worldOrigin,
                face.gridSize,
                Vec2 {
                    static_cast<float>(
                        frameData.waterGridBounds.originX),
                    static_cast<float>(
                        frameData.waterGridBounds.originY),
                },
                Vec2 {
                    static_cast<float>(
                        frameData.waterGridBounds.width),
                    static_cast<float>(
                        frameData.waterGridBounds.height),
                },
                frameData.waterAnimationTimeSeconds,
                face.waterOffshore,
                face.shorelineMask,
                face.streamDirection,
                face.streamBoundaryMask,
                frameData.waterRendering,
                scene.isoLayout,
                face.isEditorPreview);
        } else if (face.material == PreparedSurfaceMaterial::PortalEnergy ||
                   face.material == PreparedSurfaceMaterial::PortalBeam) {
            return drawPortalEnergyFace(
                face.worldVertices,
                face.color,
                face.normal,
                frameData.effectAnimationTimeSeconds,
                face.material == PreparedSurfaceMaterial::PortalBeam);
        } else if (
            face.material == PreparedSurfaceMaterial::MirrorEnergy ||
            (face.material == PreparedSurfaceMaterial::GateEnergy || face.material == PreparedSurfaceMaterial::EnemyGateEnergy) ||
            face.material == PreparedSurfaceMaterial::LinkedObjectAura) {
            return drawMirrorEnergyFace(
                face.worldVertices,
                face.color,
                face.normal,
                frameData.effectAnimationTimeSeconds,
                face.material ==
                    PreparedSurfaceMaterial::LinkedObjectAura,
                face.material == PreparedSurfaceMaterial::MirrorEnergy,
                face.material == PreparedSurfaceMaterial::EnemyGateEnergy);
        } else if (
            face.material == PreparedSurfaceMaterial::GroundBody ||
            (face.material == PreparedSurfaceMaterial::GroundSplat && splatTextures.valid())) {
            const Vec2 splatOrigin = face.groundSplat
                ? Vec2 { face.worldOrigin.x - static_cast<float>(face.groundSplatOrigin.x),
                         face.worldOrigin.y - static_cast<float>(face.groundSplatOrigin.y) }
                : splatRegion ? Vec2 {
                      face.worldOrigin.x -
                          static_cast<float>(splatRegion->origin.x),
                      face.worldOrigin.y -
                          static_cast<float>(splatRegion->origin.y),
                  }
                : face.worldOrigin;
            return drawGroundSplatFace(
                face.worldVertices,
                face.color,
                face.normal,
                frameData.lighting,
                splatOrigin,
                face.gridSize,
                face.showGrid
                    ? frameData.gridOverlay.color
                    : Vec4 {},
                frameData.gridOverlay.width,
                face.isEditorPreview,
                splatTextures,
                Vec2 { static_cast<float>(face.cell.x), static_cast<float>(face.cell.y) },
                face.groundRimWallCoverage,
                face.rockScratchGround,
                true,
                face.material == PreparedSurfaceMaterial::GroundBody ? &face : nullptr);
        } else {
            return drawFace(
                face.worldVertices,
                face.color,
                face.normal,
                frameData.lighting,
                face.blurBehind,
                face.showGrid
                    ? frameData.gridOverlay.color
                    : Vec4 {},
                face.gridSize,
                frameData.gridOverlay.width,
                face.isEditorPreview,
                false,
                face.groundRimSurface,
                face.material == PreparedSurfaceMaterial::ResizePreview
                    ? DrawMaterialMode::ResizePreview : DrawMaterialMode::Untextured);
        }
    }

    // The models of one pass. Returns whether the opaque mesh outlines were
    // drawn along the way, which drawIsoFrame otherwise does afterwards.
    [[nodiscard]] bool drawIsoModels(
        VkCommandBuffer commandBuffer,
        const PreparedRenderScene& scene,
        const RenderFrameData& frameData,
        bool translucentPass,
        bool writeDepth,
        SceneContent content,
        bool profileOpaqueGeometry,
        Vec2 viewportExtent)
    {
        if (profileOpaqueGeometry) {
            gpuProfiler_.beginPhase(
                commandBuffer,
                configuration_.descriptorFrameIndex,
                VulkanGpuPhase::SceneModels);
        }
        // Owned here so that it outlives both halves when reuse is off.
        VulkanSceneRecorder::Scratch transientScratch;
        VulkanSceneRecorder::Scratch& scratch = scratchReuseEnabled_
            ? scratch_
            : transientScratch;
        orderModelDraws(scene, frameData, translucentPass, content, scratch);
        return drawModelBatches(
            commandBuffer, scene, frameData, writeDepth, content,
            profileOpaqueGeometry, viewportExtent, scratch);
    }

    // Fills scratch.modelDraws, scratch.orderedModelDraws and
    // scratch.modelBatches for one pass: which models are drawn, their draw
    // instances, and the order and batching they are drawn in. Records no
    // commands.
    void orderModelDraws(
        const PreparedRenderScene& scene,
        const RenderFrameData& frameData,
        bool translucentPass,
        SceneContent content,
        VulkanSceneRecorder::Scratch& scratch)
    {
        const bool opaquePass = !translucentPass;
        collectModelCandidates(
            scene, frameData, translucentPass, content, scratch.modelCandidates);
        buildModelDraws(
            frameData, opaquePass, scratch.modelCandidates, scratch.modelDraws);
        const std::vector<RecorderModelDraw>& draws = scratch.modelDraws;
        std::vector<OpaqueDrawSortItem>& orderedDraws =
            scratch.orderedModelDraws;
        clearAndReserveScratch(orderedDraws, draws.size());
        for (std::size_t drawIndex = 0; drawIndex < draws.size(); ++drawIndex) {
            const RecorderModelDraw& draw = draws[drawIndex];
            orderedDraws.push_back({
                .key = {
                    .outlined = opaquePass && !configuration_.wireframeEnabled &&
                        hasInteractionOutline(*draw.tile),
                    .pipeline = draw.pipelineRank,
                    .material = std::bit_cast<uint32_t>(
                        draw.constants.textureOptions.x),
                    .mesh = draw.tile->model.value,
                    .geometryVariant = draw.mesh.groundSideMask,
                    .fragmentState = draw.batchState,
                },
                .drawIndex = drawIndex,
                .instancable = !draw.skinned,
            });
        }
        std::vector<OpaqueDrawBatch>& batches = scratch.modelBatches;
        const std::size_t oldBatchCapacity = batches.capacity();
        batches.clear();
        if (translucentPass) {
            batches.reserve(orderedDraws.size());
            for (std::size_t itemIndex = 0;
                 itemIndex < orderedDraws.size();
                 ++itemIndex) {
                batches.push_back({ .firstItem = itemIndex, .itemCount = 1 });
            }
        } else {
            sortOpaqueDraws(orderedDraws, batches);
        }
        if (batches.capacity() != oldBatchCapacity) {
            ++stats_.recorderScratchGrowths;
        }
        stats_.recorderScratchCapacityBytes = std::max(
            stats_.recorderScratchCapacityBytes,
            scratch.capacityBytes());
    }

    // Counts a growth so a frame that reallocates recorder scratch shows up
    // in the statistics.
    void clearAndReserveScratch(auto& values, std::size_t size)
    {
        const std::size_t oldCapacity = values.capacity();
        values.clear();
        values.reserve(size);
        if (values.capacity() != oldCapacity) {
            ++stats_.recorderScratchGrowths;
        }
    }

    // The fragment state two model draws must share to be one batch.
    [[nodiscard]] static std::array<uint32_t, 29> modelBatchState(
        const GpuDrawInstance& constants)
    {
        std::array<uint32_t, 29> result {};
        std::size_t index = 0;
        const auto append = [&result, &index](Vec4 value) {
            result[index++] = std::bit_cast<uint32_t>(value.x);
            result[index++] = std::bit_cast<uint32_t>(value.y);
            result[index++] = std::bit_cast<uint32_t>(value.z);
            result[index++] = std::bit_cast<uint32_t>(value.w);
        };
        append(constants.color);
        result[index++] = std::bit_cast<uint32_t>(
            constants.normalAndAmbientRed.w);
        append(constants.sunDirectionAndAmbientGreen);
        append(constants.sunRadianceAndAmbientBlue);
        append(constants.shadowOptions);
        append(constants.materialOptions);
        append(constants.gridColor);
        append(constants.textureOptions);
        return result;
    }

    // Distance of the model centre along the camera forward axis.
    [[nodiscard]] static float modelViewDepth(
        const PreparedRenderScene& scene,
        const RenderFrameData::Tile& tile)
    {
        const ModelTransformPoints transform =
            IsoScenePreparer::modelTransformPoints(tile);
        const Vec3 center {
            (transform.xPoint.x + transform.yPoint.x +
                transform.zPoint.x - transform.origin.x) * 0.5f,
            (transform.xPoint.y + transform.yPoint.y +
                transform.zPoint.y - transform.origin.y) * 0.5f,
            (transform.xPoint.z + transform.yPoint.z +
                transform.zPoint.z - transform.origin.z) * 0.5f,
        };
        const Vec3 relative {
            center.x - scene.isoLayout.cameraPosition.x,
            center.y - scene.isoLayout.cameraPosition.y,
            center.z - scene.isoLayout.cameraPosition.z,
        };
        return relative.x * scene.isoLayout.cameraForward.x +
            relative.y * scene.isoLayout.cameraForward.y +
            relative.z * scene.isoLayout.cameraForward.z;
    }

    // The models this pass draws, back to front in the translucent pass
    // and in scene order in the opaque one.
    void collectModelCandidates(
        const PreparedRenderScene& scene,
        const RenderFrameData& frameData,
        bool translucentPass,
        SceneContent content,
        std::vector<RecorderModelCandidate>& candidates)
    {
        clearAndReserveScratch(
            candidates,
            scene.opaqueModelIndices.size() +
                scene.translucentModelIndices.size());
        std::size_t sourceOrder = 0;
        if (translucentPass) {
            for (std::size_t tileIndex : scene.translucentModelIndices) {
                const auto& tile = frameData.tiles[tileIndex];
                const bool mirrorPreview = !tile.isResizePreview &&
                    tile.effect == RenderSurfaceEffect::MirrorEnergy;
                if ((content == SceneContent::MirrorPreviewOnly &&
                        !mirrorPreview) ||
                    (content == SceneContent::WithoutMirrorPreview &&
                        mirrorPreview)) {
                    continue;
                }
                candidates.push_back({
                    .tileIndex = tileIndex,
                    .depth = modelViewDepth(scene, tile),
                    .sourceOrder = sourceOrder++,
                });
            }
            for (std::size_t tileIndex : scene.opaqueModelIndices) {
                const RenderFrameData::Tile& tile = frameData.tiles[tileIndex];
                if (content == SceneContent::MirrorPreviewOnly) {
                    continue;
                }
                if (models_.materialForModel(tile.model).policy.hasBlend) {
                    candidates.push_back({
                        .tileIndex = tileIndex,
                        .alphaSelection =
                            MaterialAlphaSelection::BlendOnly,
                        .depth = modelViewDepth(scene, tile),
                        .sourceOrder = sourceOrder++,
                    });
                }
            }
            // The ordinal preserves stable depth ties without stable_sort's
            // temporary allocation.
            std::sort(
                candidates.begin(),
                candidates.end(),
                [](const RecorderModelCandidate& left,
                    const RecorderModelCandidate& right) {
                    if (left.depth > right.depth) {
                        return true;
                    }
                    if (right.depth > left.depth) {
                        return false;
                    }
                    return left.sourceOrder < right.sourceOrder;
                });
        } else {
            for (std::size_t tileIndex : scene.opaqueModelIndices) {
                const RenderFrameData::Tile& tile = frameData.tiles[tileIndex];
                if (content == SceneContent::MirrorPreviewOnly) {
                    continue;
                }
                const ModelMaterialPolicy policy =
                    models_.materialForModel(tile.model).policy;
                if (policy.hasOpaqueOrMask) {
                    candidates.push_back({
                        .tileIndex = tileIndex,
                        .alphaSelection = policy.hasBlend
                            ? MaterialAlphaSelection::OpaqueAndMask
                            : MaterialAlphaSelection::All,
                        .sourceOrder = sourceOrder++,
                    });
                }
            }
        }
    }

    // Resolves each candidate that is ready to its mesh, constants and
    // pipeline.
    void buildModelDraws(
        const RenderFrameData& frameData,
        bool opaquePass,
        const std::vector<RecorderModelCandidate>& candidates,
        std::vector<RecorderModelDraw>& draws)
    {
        clearAndReserveScratch(draws, candidates.size());
        for (const RecorderModelCandidate& candidate : candidates) {
            const RenderFrameData::Tile& tile =
                frameData.tiles[candidate.tileIndex];
            if (!models_.tileReadyForDraw(
                    tile, configuration_.descriptorFrameIndex)) {
                continue;
            }
            const bool mirrorGhost = !tile.isResizePreview &&
                tile.effect == RenderSurfaceEffect::MirrorEnergy;
            const bool energyEffect = mirrorGhost || (!tile.isResizePreview &&
                tile.effect == RenderSurfaceEffect::LinkedObjectAura);
            const bool skinned = models_.modelUsesGpuSkinning(tile.model);
            const VulkanModelResources::MaterialBinding material =
                models_.materialForModel(tile.model);
            const GpuDrawInstance constants = modelPushConstants(
                tile,
                frameData.lighting,
                frameData.effectAnimationTimeSeconds,
                candidate.alphaSelection);
            // Mirror ghosts are translucent by construction. Everything else
            // in the opaque pass with a full-alpha tint skips the blend unit.
            const bool opaqueModel =
                opaquePass && !energyEffect && constants.color.w >= 1.0f;
            const uint32_t pipelineRank = (energyEffect ? 2U : 0U) +
                (skinned ? 1U : 0U) + (opaqueModel ? 0U : 4U);
            const VkPipeline pipeline = energyEffect
                ? (skinned ? pipelines_.skinnedMirrorEnergyModel()
                           : pipelines_.mirrorEnergyModel())
                : opaqueModel
                ? (skinned ? pipelines_.skinnedModelOpaque()
                           : pipelines_.modelOpaque())
                : (skinned ? pipelines_.skinnedModel() : pipelines_.model());
            draws.push_back({
                .tile = &tile,
                .mesh = models_.meshForTile(
                    tile, configuration_.descriptorFrameIndex),
                .constants = constants,
                .materialPolicy = material.policy,
                .pipeline = pipeline,
                .pipelineRank = pipelineRank,
                .batchState = modelBatchState(constants),
                .mirrorGhost = mirrorGhost,
                .skinned = skinned,
            });
        }
    }

    // Draws the batches orderModelDraws left in the scratch, tracking the
    // pipeline and the cull state between them, and restores the state the
    // pass entered with.
    [[nodiscard]] bool drawModelBatches(
        VkCommandBuffer commandBuffer,
        const PreparedRenderScene& scene,
        const RenderFrameData& frameData,
        bool writeDepth,
        SceneContent content,
        bool profileOpaqueGeometry,
        Vec2 viewportExtent,
        const VulkanSceneRecorder::Scratch& scratch)
    {
        const std::vector<RecorderModelDraw>& draws = scratch.modelDraws;
        const std::vector<OpaqueDrawSortItem>& orderedDraws =
            scratch.orderedModelDraws;
        const std::vector<OpaqueDrawBatch>& batches = scratch.modelBatches;
        // Front faces are CLOCKWISE here, not counter-clockwise.
        //
        // glTF authors front faces counter-clockwise, and nothing between
        // object space and clip space reverses that: the camera basis is
        // right-handed (cameraRight x cameraUp == cameraForward),
        // projectIsoPointToClip applies no sign flip to x or y, and decoration
        // scale is clamped positive so no instance carries a mirrored
        // transform. What does reverse it is the scene pass viewport, which
        // has a negative height to put +Y up in Vulkan's Y-down NDC. A
        // negative viewport height flips the winding the rasterizer sees, so
        // a counter-clockwise mesh arrives clockwise.
        //
        // Culling BACK against the pass-level COUNTER_CLOCKWISE front face
        // therefore discards the outside of every mesh and keeps the inside,
        // which is exactly the "hollow model" symptom.
        constexpr VkFrontFace modelFrontFace = VK_FRONT_FACE_CLOCKWISE;

        // Wireframe opts out entirely: seeing through geometry is the whole
        // point of that mode. A model containing a double-sided material also
        // disables whole-draw culling; the fragment shaders then discard back
        // faces only for single-sided primitives in that mixed mesh.
        // recordScenePass left the command buffer on CULL_MODE_NONE and
        // COUNTER_CLOCKWISE for the tile quads drawn above. Tile quads are
        // unaffected by either: they are CPU-culled and never cull on the GPU.
        VkCullModeFlags boundCullMode = VK_CULL_MODE_NONE;
        VkFrontFace boundFrontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        VkPipeline boundModelPipeline = VK_NULL_HANDLE;
        bool mirrorGhostState = false;
        bool opaqueMeshOutlinesDrawn = false;
        for (const OpaqueDrawBatch& batch : batches) {
            const OpaqueDrawSortItem& item = orderedDraws[batch.firstItem];
            const RecorderModelDraw& draw = draws[item.drawIndex];
            if (item.key.outlined && !opaqueMeshOutlinesDrawn) {
                // Opaque scenery already occludes the hulls. Draw the outlined
                // surfaces over them so thin or overlapping faces cover any
                // fragments that the expanded hull projects into the interior.
                if (drawInteractionOutlines(commandBuffer, scene, frameData, viewportExtent,
                        InteractionOutlinePass::OpaqueMeshes)) {
                    vkCmdSetDepthWriteEnable(commandBuffer, writeDepth ? VK_TRUE : VK_FALSE);
                    boundCullMode = VK_CULL_MODE_NONE;
                    boundFrontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
                    boundModelPipeline = VK_NULL_HANDLE;
                }
                opaqueMeshOutlinesDrawn = true;
            }
            if (draw.mirrorGhost != mirrorGhostState) {
                const bool writesMirrorDepth = draw.mirrorGhost &&
                    content != SceneContent::MirrorPreviewOnly &&
                    swapchain_.depthView();
                vkCmdSetDepthWriteEnable(
                    commandBuffer,
                    writesMirrorDepth ? VK_TRUE : VK_FALSE);
                mirrorGhostState = draw.mirrorGhost;
            }
            const ModelRasterPolicy rasterPolicy = modelRasterPolicy(
                configuration_.modelBackfaceCulling,
                configuration_.wireframeEnabled,
                draw.materialPolicy);
            const VkCullModeFlags desiredCullMode = rasterPolicy.cullBackFaces
                ? VK_CULL_MODE_BACK_BIT
                : VK_CULL_MODE_NONE;
            if (desiredCullMode != boundCullMode) {
                vkCmdSetCullMode(commandBuffer, desiredCullMode);
                boundCullMode = desiredCullMode;
            }
            // Front-face classification is shader input even when culling is
            // off. In particular, double-sided glTF materials reverse their
            // normals on !gl_FrontFacing. Leaving the board's CCW state in
            // place made such a model go dark whenever no cull-enabled model
            // happened to precede it in the batch list.
            const VkFrontFace desiredFrontFace =
                rasterPolicy.clockwiseFrontFace
                ? modelFrontFace
                : VK_FRONT_FACE_COUNTER_CLOCKWISE;
            if (desiredFrontFace != boundFrontFace) {
                vkCmdSetFrontFace(commandBuffer, desiredFrontFace);
                boundFrontFace = desiredFrontFace;
            }
            if (boundModelPipeline != draw.pipeline) {
                vkCmdBindPipeline(
                    commandBuffer,
                    VK_PIPELINE_BIND_POINT_GRAPHICS,
                    draw.pipeline);
                ++stats_.pipelineBinds;
                boundModelPipeline = draw.pipeline;
            }
            if (draw.skinned) {
                drawModel(
                    commandBuffer,
                    draw.mesh,
                    1,
                    draw.mesh.firstInstance,
                    writeDrawInstance(draw.constants));
            } else {
                // One instanced draw addresses consecutive entries. When the
                // frame runs out inside the batch, the items past the last
                // real entry are written to the discard slot, which is not
                // consecutive with them: the draw covers only what fits. Every
                // item is still written so each dropped one is counted.
                const uint32_t drawableItems = contiguousDrawInstances(
                    batch.itemCount, models_.availableDrawInstances());
                uint32_t firstInstance = 0;
                for (std::size_t itemIndex = batch.firstItem;
                     itemIndex < batch.firstItem + batch.itemCount;
                     ++itemIndex) {
                    const uint32_t instance = writeDrawInstance(
                        draws[orderedDraws[itemIndex].drawIndex].constants);
                    if (itemIndex == batch.firstItem) {
                        firstInstance = instance;
                    }
                }
                if (drawableItems != 0) {
                    drawModel(
                        commandBuffer,
                        draw.mesh,
                        drawableItems,
                        firstInstance,
                        firstInstance);
                }
            }
        }
        if (profileOpaqueGeometry) {
            gpuProfiler_.endPhase(
                commandBuffer,
                configuration_.descriptorFrameIndex,
                VulkanGpuPhase::SceneModels);
        }
        if (mirrorGhostState) {
            vkCmdSetDepthWriteEnable(commandBuffer, VK_FALSE);
        }
        // Particles and any later quad work assume no culling, and the pass
        // entered on COUNTER_CLOCKWISE. Restore both so nothing downstream
        // inherits model state.
        if (boundCullMode != VK_CULL_MODE_NONE) {
            vkCmdSetCullMode(commandBuffer, VK_CULL_MODE_NONE);
        }
        if (boundFrontFace != VK_FRONT_FACE_COUNTER_CLOCKWISE) {
            vkCmdSetFrontFace(
                commandBuffer, VK_FRONT_FACE_COUNTER_CLOCKWISE);
        }
        return opaqueMeshOutlinesDrawn;
    }

    void drawFlameForegroundModels(
        VkCommandBuffer commandBuffer,
        const PreparedRenderScene& scene,
        const RenderFrameData& frameData,
        SceneContent content)
    {
        if (!swapchain_.depthView() || std::ranges::none_of(scene.opaqueModelIndices,
                [&](std::size_t index) { return frameData.tiles[index].flameForeground; })) {
            return;
        }
        SOKOBAN_PROFILE_SCOPE("Renderer.Record flame foreground");
        VulkanSceneRecorder::Scratch transientScratch;
        VulkanSceneRecorder::Scratch& scratch = scratchReuseEnabled_ ? scratch_ : transientScratch;
        collectModelCandidates(scene, frameData, false, content, scratch.modelCandidates);
        std::erase_if(scratch.modelCandidates, [&](const RecorderModelCandidate& candidate) {
            const auto& tile = frameData.tiles[candidate.tileIndex];
            // Replaying a blended target would accumulate its opacity twice.
            // Only solid surfaces can replace the fire under their silhouette.
            return !tile.flameForeground || tile.color.w < 1.0f ||
                tile.effect == RenderSurfaceEffect::MirrorEnergy ||
                tile.effect == RenderSurfaceEffect::LinkedObjectAura;
        });
        buildModelDraws(frameData, true, scratch.modelCandidates, scratch.modelDraws);
        if (scratch.modelDraws.empty()) return;

        // The same pose and material were drawn in the opaque pass. Replacing
        // just these visible pixels keeps the target readable through fire,
        // while the existing depth still hides it behind foreground scenery.
        vkCmdSetDepthTestEnable(commandBuffer, VK_TRUE);
        vkCmdSetDepthWriteEnable(commandBuffer, VK_FALSE);
        VkPipeline boundPipeline = VK_NULL_HANDLE;
        VkCullModeFlags boundCullMode = VK_CULL_MODE_NONE;
        VkFrontFace boundFrontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        for (const RecorderModelDraw& draw : scratch.modelDraws) {
            const auto raster = modelRasterPolicy(configuration_.modelBackfaceCulling,
                configuration_.wireframeEnabled, draw.materialPolicy);
            const VkCullModeFlags cullMode = raster.cullBackFaces
                ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_NONE;
            if (cullMode != boundCullMode) {
                vkCmdSetCullMode(commandBuffer, cullMode);
                boundCullMode = cullMode;
            }
            const VkFrontFace frontFace = raster.clockwiseFrontFace
                ? VK_FRONT_FACE_CLOCKWISE : VK_FRONT_FACE_COUNTER_CLOCKWISE;
            if (frontFace != boundFrontFace) {
                vkCmdSetFrontFace(commandBuffer, frontFace);
                boundFrontFace = frontFace;
            }
            if (draw.pipeline != boundPipeline) {
                vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, draw.pipeline);
                ++stats_.pipelineBinds;
                boundPipeline = draw.pipeline;
            }
            const uint32_t instance = writeDrawInstance(draw.constants);
            drawModel(commandBuffer, draw.mesh, 1,
                draw.skinned ? draw.mesh.firstInstance : instance, instance);
        }
        if (boundCullMode != VK_CULL_MODE_NONE) {
            vkCmdSetCullMode(commandBuffer, VK_CULL_MODE_NONE);
        }
        if (boundFrontFace != VK_FRONT_FACE_COUNTER_CLOCKWISE) {
            vkCmdSetFrontFace(commandBuffer, VK_FRONT_FACE_COUNTER_CLOCKWISE);
        }
    }

    // Particles keep the blend order they were prepared in. Runs split only
    // where the depth mode changes or draw instances stop being consecutive.
    void drawParticles(
        VkCommandBuffer commandBuffer,
        const PreparedRenderScene& scene,
        bool profileParticles)
    {
        SOKOBAN_PROFILE_SCOPE("Renderer.Record particles");
        if (profileParticles) {
            gpuProfiler_.beginPhase(commandBuffer,
                configuration_.descriptorFrameIndex, VulkanGpuPhase::SceneParticles);
        }
        vkCmdBindPipeline(
            commandBuffer,
            VK_PIPELINE_BIND_POINT_GRAPHICS,
            pipelines_.scene());
        ++stats_.pipelineBinds;
        // One topology command for the particle run. Instance writes do
        // not change topology; repeating it per particle still sent
        // thousands of redundant commands through Debug validation.
        vkCmdSetPrimitiveTopology(
            commandBuffer, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
        const auto particleCount = static_cast<uint32_t>(scene.particles.size());
        stats_.visibleFaces += particleCount;
        stats_.vertices += particleCount * 6;
        stats_.triangles += particleCount * 2;
        bool depthTestEnabled = swapchain_.depthView() != VK_NULL_HANDLE;
        uint32_t firstParticleInstance = 0;
        uint32_t particleInstances = 0;
        const auto flushParticles = [&] {
            if (particleInstances != 0) {
                drawQuadRun(commandBuffer, firstParticleInstance, particleInstances);
                ++stats_.particleDrawCalls;
                particleInstances = 0;
            }
        };
        for (const PreparedParticle& particle : scene.particles) {
            if (particle.waitsForTexture && !models_.textureReady(particle.texture)) {
                continue;
            }
            const bool desiredDepthTest =
                !particle.drawOnTop &&
                swapchain_.depthView() != VK_NULL_HANDLE;
            if (desiredDepthTest != depthTestEnabled) {
                flushParticles();
                vkCmdSetDepthTestEnable(
                    commandBuffer,
                    desiredDepthTest ? VK_TRUE : VK_FALSE);
                depthTestEnabled = desiredDepthTest;
            }
            const uint32_t instance = writeParticleInstance(particle);
            // Keep alpha-blend order exactly as prepared. Bindless texture
            // and nine-slice data already live in each instance. Split at
            // depth-mode changes and nonconsecutive entries, including
            // repeated discard slots when the instance buffer is full.
            if (particleInstances != 0 &&
                instance != firstParticleInstance + particleInstances) {
                flushParticles();
            }
            if (particleInstances == 0) {
                firstParticleInstance = instance;
            }
            ++particleInstances;
        }
        flushParticles();
        if (!depthTestEnabled && swapchain_.depthView()) {
            vkCmdSetDepthTestEnable(commandBuffer, VK_TRUE);
        }
        if (profileParticles) {
            gpuProfiler_.endPhase(commandBuffer,
                configuration_.descriptorFrameIndex, VulkanGpuPhase::SceneParticles);
        }
    }

    void drawTopDownGridOverlay(
        VkCommandBuffer commandBuffer,
        const TileRenderLayout& layout,
        const RenderFrameData& frameData)
    {
        if (frameData.boardWidth == 0 ||
            frameData.boardHeight == 0 ||
            frameData.gridOverlay.color.w <= 0.0f) {
            return;
        }
        const float tileWidthPixels = std::max(
            layout.tileSize.x *
                static_cast<float>(
                    swapchain_.renderExtent().width) *
                0.5f,
            0.001f);
        const float lineWidth = std::clamp(
            frameData.gridOverlay.width / tileWidthPixels,
            0.0f,
            0.5f);
        if (lineWidth <= 0.0f) {
            return;
        }

        const RenderFrameData::Lighting unlit {};
        const float boardWidth =
            static_cast<float>(frameData.boardWidth);
        const float boardHeight =
            static_cast<float>(frameData.boardHeight);
        const float halfLineWidth = lineWidth * 0.5f;
        auto drawRect = [&](float left, float bottom,
                            float right, float top) {
            if (right <= left || top <= bottom) {
                return;
            }
            const Vec2 min {
                layout.boardBottomLeft.x +
                    left * layout.tileSize.x,
                layout.boardBottomLeft.y +
                    bottom * layout.tileSize.y,
            };
            const Vec2 max {
                layout.boardBottomLeft.x +
                    right * layout.tileSize.x,
                layout.boardBottomLeft.y +
                    top * layout.tileSize.y,
            };
            drawQuadRun(
                commandBuffer,
                drawFace(
                {
                    Vec3 { min.x, min.y, 0.0f },
                    Vec3 { max.x, min.y, 0.0f },
                    Vec3 { max.x, max.y, 0.0f },
                    Vec3 { min.x, max.y, 0.0f },
                },
                frameData.gridOverlay.color,
                {},
                unlit,
                false,
                {},
                {},
                0.0f,
                false,
                true),
                1);
        };
        for (uint32_t x = 0; x <= frameData.boardWidth; ++x) {
            const float center = static_cast<float>(x);
            drawRect(
                std::clamp(
                    center - halfLineWidth, 0.0f, boardWidth),
                0.0f,
                std::clamp(
                    center + halfLineWidth, 0.0f, boardWidth),
                boardHeight);
        }
        for (uint32_t y = 0; y <= frameData.boardHeight; ++y) {
            const float center = static_cast<float>(y);
            drawRect(
                0.0f,
                std::clamp(
                    center - halfLineWidth, 0.0f, boardHeight),
                boardWidth,
                std::clamp(
                    center + halfLineWidth, 0.0f, boardHeight));
        }
    }

    // Every quad draw opens the same way: two triangles from the fixed
    // six-index buffer, counted once. Named because five call sites had it
    // written out, and a draw that forgets the topology inherits whichever one
    // the previous draw happened to set.
    // Topology is not set here. Every pipeline a quad is drawn with keeps it
    // dynamic, and recordScenePass and recordOverlayRendering set it once
    // when their pass begins. Only the post-process pipelines carry a static
    // topology, and each of those runs in a pass of its own.
    void countQuad()
    {
        ++stats_.visibleFaces;
        stats_.vertices += 6;
        stats_.triangles += 2;
    }

    [[nodiscard]] uint32_t drawPortalEnergyFace(
        const std::array<Vec3, 4>& vertices,
        Vec4 color,
        Vec3 normal,
        float animationTimeSeconds,
        bool beam)
    {
        countQuad();
        const GpuDrawInstance constants {
            .vertices = quadVertices(vertices, worldSpaceQuad),
            .passData = { Vec4 { beam ? 1.0f : 0.0f, 0.0f, 0.0f, 0.0f } },
            .color = color,
            .normalAndAmbientRed = { normal.x, normal.y, normal.z, 0.0f },
            .materialOptions = { 0.0f, 1.0f, 1.0f, animationTimeSeconds },
        };
        return writeDrawInstance(constants);
    }

    [[nodiscard]] uint32_t drawMirrorEnergyFace(
        const std::array<Vec3, 4>& vertices,
        Vec4 color,
        Vec3 normal,
        float animationTimeSeconds,
        bool linkedAura,
        bool mirrorBeam,
        bool enemyGate)
    {
        countQuad();

        const GpuDrawInstance constants {
            .vertices = quadVertices(vertices, worldSpaceQuad),
            .passData = {
                Vec4 { 0.0f, 0.0f, linkedAura ? 1.0f : 0.0f,
                    enemyGate ? -2.0f : (mirrorBeam ? 1.0f : (linkedAura ? 0.0f : -1.0f)) },
                Vec4 { length(vertices[1] - vertices[0]),
                    length(vertices[3] - vertices[0]) /
                        config::mirrorBeamHaloWidth,
                    config::mirrorBeamFlowSpeed, 0.0f },
                Vec4 {}, Vec4 {},
            },
            .color = color,
            .normalAndAmbientRed = {
                normal.x, normal.y, normal.z, 0.0f },
            // Gate shutters share this pipeline. Keep their established
            // scanline/texture and rim/pulse settings independent of mirrors.
            // Beam ribbons use passData[1] instead of these legacy lanes.
            .shadowOptions = linkedAura
                ? Vec4 { 0.0f, 0.0f, 0.0f, 0.12f }
                : Vec4 { 0.12f, 5.0f, 0.10f, 0.38f },
            .materialOptions = {
                0.0f, 1.0f, 1.0f, animationTimeSeconds },
            .gridColor = linkedAura
                ? Vec4 { config::linkedObjectAuraRimPower,
                    config::linkedObjectAuraRimStrength,
                    config::linkedObjectAuraWispSpeed,
                    config::linkedObjectAuraWispStrength }
                : Vec4 { 2.2f, 1.45f, 3.4f, 0.16f },
        };
        return writeDrawInstance(constants);
    }

    [[nodiscard]] uint32_t writeParticleInstance(const PreparedParticle& particle)
    {
        const float emission = std::max(particle.emissiveStrength, 0.0f);
        NineSliceDrawData nineSlice {};
        if (particle.textureNineSlice.enabled()) {
            const float quadWidth = length(
                particle.vertices[1] - particle.vertices[0]);
            const float quadHeight = length(
                particle.vertices[3] - particle.vertices[0]);
            nineSlice = nineSliceDrawData(
                particle.textureNineSlice, { quadWidth, quadHeight });
        }
        if (particle.beamStream) {
            // A beam owns its lanes as fire does: where it is along its path
            // in passData[0], how its ends close in passData[1], and its
            // width and its streaks in passData[2] (see BeamStream.glsl).
            const RenderFrameData::BeamStream& beam = *particle.beamStream;
            const GpuDrawInstance constants {
                .vertices = quadVertices(particle.vertices, worldSpaceQuad),
                .passData = {
                    Vec4 { beam.timeSeconds, beam.pathOffset, beam.pathLength, beam.seed },
                    Vec4 { beam.startFade, beam.endFade, beam.startFlare, beam.endFlare },
                    Vec4 { particle.beamWidth, beam.flowSpeed, beam.streakStrength, 0.0f },
                    Vec4 {},
                },
                .color = {
                    particle.color.x * emission,
                    particle.color.y * emission,
                    particle.color.z * emission,
                    particle.color.w,
                },
                .materialOptions = { 0.0f, 1.0f, 1.0f, 0.0f },
                .textureOptions = {
                    shaderValue(DrawMaterialMode::BeamStream), 0.0f, 0.0f, 1.0f,
                },
            };
            return writeDrawInstance(constants);
        }
        const Vec4 surfaceData = particle.flameStream
            ? Vec4 { particle.flameStream->timeSeconds,
                  particle.flameStream->pathOffset, particle.flameStream->pathLength,
                  particle.flameStream->seed }
            : nineSlice.sourceBorders;
        const GpuDrawInstance constants {
            .vertices = quadVertices(particle.vertices, worldSpaceQuad),
            .passData = {
                surfaceData,
                particle.flameStream ? particle.flameSurface
                                     : nineSlice.targetExtentAndSourcePixelScale,
                Vec4 { particle.flameAxis.x, particle.flameAxis.y,
                    particle.flameAxis.z, particle.flameCapT.x },
                Vec4 { particle.flameCapT.y, particle.flameImpact.x,
                    particle.flameImpact.y, particle.flameImpact.z },
            },
            .color = {
                particle.color.x * emission,
                particle.color.y * emission,
                particle.color.z * emission,
                particle.color.w,
            },
            .materialOptions = { 0.0f, 1.0f, 1.0f, 0.0f },
            .textureOptions = {
                shaderValue(particle.flameStream ? DrawMaterialMode::FlameStream
                                                : DrawMaterialMode::ProceduralTexture),
                static_cast<float>(particle.texture.value),
                0.0f,
                particle.flipTextureV ? -1.0f : 1.0f,
            },
        };
        return writeDrawInstance(constants);
    }

    // `clipSpace` is for the callers whose quads are already in clip space -
    // the UI and the top-down 2D board. They have no world position and must
    // not be projected; see worldSpaceQuad in VulkanRenderConstants.hpp.
    [[nodiscard]] uint32_t drawFace(
        const std::array<Vec3, 4>& vertices,
        Vec4 color,
        Vec3 normal,
        const RenderFrameData::Lighting& lighting,
        bool blurBehind = false,
        Vec4 gridColor = {},
        Vec2 gridSize = {},
        float gridLineWidth = 0.0f,
        bool isEditorPreview = false,
        bool clipSpace = false,
        bool groundRimSurface = false,
        DrawMaterialMode mode = DrawMaterialMode::Untextured)
    {
        countQuad();

        const SunAmbientLanes lanes = sunAmbientLanes(lighting);
        const GpuDrawInstance constants {
            .vertices = quadVertices(
                vertices, clipSpace ? clipSpaceQuad : worldSpaceQuad),
            .passData = { Vec4 {}, Vec4 {}, Vec4 {},
                Vec4 { 0.0f, 0.0f, 0.0f, groundRimSurface ? 1.0f : 0.0f } },
            .color = color,
            .normalAndAmbientRed = {
                normal.x,
                normal.y,
                normal.z,
                lanes.ambientRed,
            },
            .sunDirectionAndAmbientGreen = lanes.sunDirectionAndAmbientGreen,
            .sunRadianceAndAmbientBlue = lanes.sunRadianceAndAmbientBlue,
            .shadowOptions = faceShadowOptions(
                lighting, gridColor, gridLineWidth, gridSize),
            .materialOptions = {
                blurBehind ? 1.0f : 0.0f,
                gridSize.x,
                gridSize.y,
                isEditorPreview
                    ? -config::iceBlurRadiusPixels
                    : config::iceBlurRadiusPixels,
            },
            .gridColor = gridColor,
            .textureOptions = {
                shaderValue(mode),
                0.0f,
                std::max(lighting.specularStrength, 0.0f),
                0.0f,
            },
        };
        return writeDrawInstance(constants);
    }

    void drawGroundChunkShadows(VkCommandBuffer commandBuffer, const PreparedRenderScene& scene)
    {
        if (!scene.groundChunks || scene.groundChunkDraws.empty()) return;
        shadowPass_.bindModelPipeline(commandBuffer, pipelines_.groundChunkShadow(), stats_);
        bindDescriptorSet(commandBuffer);
        const GpuDrawInstance constants {
            .vertices = std::bit_cast<std::array<Vec4, 4>>(shadowClipFromWorld(scene.shadowLayout)) };
        vkCmdPushConstants(commandBuffer, pipelines_.layout(),
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(constants), &constants);
        for (const auto& draw : scene.groundChunkDraws) {
            const auto mesh = groundChunks_.mesh(scene.groundChunks.get(), draw.chunkIndex);
            if (!mesh.buffer) continue;
            vkCmdBindVertexBuffers(commandBuffer, 0, 1, &mesh.buffer, &mesh.vertexOffset);
            vkCmdBindIndexBuffer(commandBuffer, mesh.buffer, mesh.indexOffset, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(commandBuffer, mesh.indexCount, 1, 0, 0, 0);
            ++stats_.drawCalls; stats_.triangles += mesh.indexCount / 3;
            stats_.vertices += mesh.indexCount;
        }
    }

    void drawGroundChunks(VkCommandBuffer commandBuffer, const PreparedRenderScene& scene,
        const RenderFrameData& frameData)
    {
        if (!scene.groundChunks || scene.groundChunkDraws.empty()) return;
        vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.groundChunkOpaque());
        ++stats_.pipelineBinds;
        vkCmdSetPrimitiveTopology(commandBuffer, VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
        vkCmdSetCullMode(commandBuffer, VK_CULL_MODE_BACK_BIT);
        vkCmdSetFrontFace(commandBuffer, VK_FRONT_FACE_CLOCKWISE);
        for (const auto& draw : scene.groundChunkDraws) {
            if (!draw.mainSceneVisible) continue;
            const auto mesh = groundChunks_.mesh(scene.groundChunks.get(), draw.chunkIndex);
            if (!mesh.buffer) continue;
            // A chunk's vertices find their tile's entry by slot, so the chunk
            // needs all of its entries consecutively. When they no longer fit
            // the chunk is dropped whole, like any other draw the frame has no
            // entry for; the contiguity check below is then an invariant.
            if (models_.availableDrawInstances() < draw.tileCount) {
                models_.recordDroppedDrawInstances(draw.tileCount);
                continue;
            }
            uint32_t firstInstance = 0;
            for (uint32_t slot = 0; slot < draw.tileCount; ++slot) {
                const auto& tile = frameData.tiles[draw.tileIndices[slot]];
                const auto* region = frameData.groundSplatRegionAt(tile.cell);
                const auto& textures = tile.groundSplat ? *tile.groundSplat
                    : region ? region->textures : frameData.groundSplat;
                const Vec2 paintOrigin = tile.groundSplat
                    ? Vec2 { static_cast<float>(tile.groundSplatOrigin.x), static_cast<float>(tile.groundSplatOrigin.y) }
                    : region ? Vec2 { static_cast<float>(region->origin.x), static_cast<float>(region->origin.y) }
                    : Vec2 {};
                const float top = tile.baseElevation + tile.height;
                const std::array<Vec3, 4> corners { Vec3 {tile.position.x, tile.position.y, top},
                    Vec3 {tile.position.x + 1, tile.position.y, top},
                    Vec3 {tile.position.x + 1, tile.position.y + 1, top},
                    Vec3 {tile.position.x, tile.position.y + 1, top} };
                const std::array<float, 4> wallWeights = tile.groundRimWidth > 0
                    ? std::array<float, 4> {1,1,1,1} : std::array<float, 4> {};
                const uint32_t instance = drawGroundSplatFace(corners, tile.color,
                    {0,0,1}, frameData.lighting, tile.position - paintOrigin, {1,1},
                    tile.showGrid ? frameData.gridOverlay.color : Vec4 {}, frameData.gridOverlay.width,
                    false, textures, {static_cast<float>(tile.cell.x), static_cast<float>(tile.cell.y)},
                    wallWeights, tile.groundTop && !tile.cliffWall, false);
                if (slot == 0) firstInstance = instance;
                else if (instance != firstInstance + slot) throw std::logic_error("Ground chunk instances must be contiguous");
            }
            vkCmdBindVertexBuffers(commandBuffer, 0, 1, &mesh.buffer, &mesh.vertexOffset);
            vkCmdBindIndexBuffer(commandBuffer, mesh.buffer, mesh.indexOffset, VK_INDEX_TYPE_UINT32);
            vkCmdDrawIndexed(commandBuffer, mesh.indexCount, 1, 0, 0, firstInstance);
            ++stats_.drawCalls; ++stats_.groundChunkDraws; stats_.groundChunkTiles += draw.tileCount;
            stats_.visibleFaces += mesh.indexCount / 3; stats_.triangles += mesh.indexCount / 3;
            stats_.vertices += mesh.indexCount;
        }
        vkCmdSetCullMode(commandBuffer, VK_CULL_MODE_NONE);
        vkCmdSetFrontFace(commandBuffer, VK_FRONT_FACE_COUNTER_CLOCKWISE);
    }

    // Ground tops blended from four textures via an RGBA splat map. Lighting,
    // shadowing, grid, and dithering come from the same helpers drawFace uses,
    // so they agree by construction. passData carries the optional layer data
    // maps, specular strength, the splat region's world origin, scratch
    // eligibility, and rim wall coverage. Unpublished wall maps retain the
    // ordinary painted material.
    [[nodiscard]] uint32_t drawGroundSplatFace(
        const std::array<Vec3, 4>& vertices,
        Vec4 color,
        Vec3 normal,
        const RenderFrameData::Lighting& lighting,
        Vec2 worldOrigin,
        Vec2 gridSize,
        Vec4 gridColor,
        float gridLineWidth,
        bool isEditorPreview,
        const GroundSplatTextures& textures,
        Vec2 rimTileOrigin,
        const std::array<float, 4>& rimWallCoverage,
        bool rockScratchGround,
        bool countGeometry = true,
        const PreparedIsoFace* bodyFace = nullptr)
    {
        if (countGeometry && bodyFace) {
            ++stats_.visibleFaces;
            stats_.vertices += groundBodyVertexCount;
            stats_.triangles += groundBodyVertexCount / 3;
        } else if (countGeometry) {
            countQuad();
        }

        const SunAmbientLanes lanes = sunAmbientLanes(lighting);
        const bool wallBlend = std::ranges::any_of(rimWallCoverage,
            [](float coverage) { return coverage > 0.0f; }) &&
            models_.textureReady(textures.rimWall);
        const auto wallHandle = [&](RenderTexture texture) {
            return wallBlend && models_.textureReady(texture)
                ? static_cast<float>(texture.value) : 0.0f;
        };
        // Zero keeps a body flat and evenly coloured until its map arrives.
        const auto rockHandle = [&](RenderTexture texture) {
            return !texture.isNone() && models_.textureReady(texture)
                ? static_cast<float>(texture.value) : 0.0f;
        };
        const float layerTextures = packGroundTextureHandles(textures.texture2, textures.texture3);
        const GpuDrawInstance constants {
            .vertices = quadVertices(vertices, worldSpaceQuad),
            .passData = {
                Vec4 {
                    packGroundTextureHandles(textures.baseNormal, textures.texture2Normal),
                    packGroundTextureHandles(textures.detailNormal, textures.texture3Normal),
                    packGroundTextureHandles(textures.baseOrm, textures.texture2Orm),
                    packGroundTextureHandles(textures.detailOrm, textures.texture3Orm),
                },
                Vec4 {
                    std::max(lighting.specularStrength, 0.0f),
                    vertices[0].x - worldOrigin.x,
                    vertices[0].y - worldOrigin.y,
                    rockScratchGround ? 1.0f : 0.0f,
                },
                bodyFace
                    ? Vec4 { rockHandle(textures.rock), rockHandle(textures.rockNormal),
                          rockHandle(textures.rockOrm), layerTextures }
                    : Vec4 { wallHandle(textures.rimWall), wallHandle(textures.rimWallNormal),
                          wallHandle(textures.rimWallOrm), layerTextures },
                bodyFace
                    ? Vec4 { static_cast<float>(bodyFace->groundBodyFlags & ((1U << groundBodyMetShift) - 1U)),
                          packGroundRockColor(textures.rockColor),
                          rockHandle(textures.rockHeight) +
                              65536.0f * static_cast<float>(bodyFace->groundBodyFlags >> groundBodyMetShift),
                          bodyFace->groundBodyBase }
                    : Vec4 { rimWallCoverage[0], rimWallCoverage[1],
                          rimWallCoverage[2], rimWallCoverage[3] },
            },
            .color = color,
            .normalAndAmbientRed = {
                normal.x,
                normal.y,
                normal.z,
                lanes.ambientRed,
            },
            .sunDirectionAndAmbientGreen = lanes.sunDirectionAndAmbientGreen,
            .sunRadianceAndAmbientBlue = lanes.sunRadianceAndAmbientBlue,
            .shadowOptions = faceShadowOptions(
                lighting, gridColor, gridLineWidth, gridSize),
            .materialOptions = {
                rimTileOrigin.x,
                gridSize.x,
                gridSize.y,
                isEditorPreview
                    ? -config::iceBlurRadiusPixels
                    : config::iceBlurRadiusPixels,
            },
            .gridColor = gridColor,
            .textureOptions = {
                static_cast<float>(textures.base.value),
                static_cast<float>(textures.detail.value),
                static_cast<float>(textures.splatMap.value),
                rimTileOrigin.y,
            },
        };
        return writeDrawInstance(constants);
    }

    [[nodiscard]] uint32_t drawWaterFace(
        const std::array<Vec3, 4>& vertices,
        Vec4 color,
        Vec2 worldOrigin,
        Vec2 size,
        Vec2 boardOrigin,
        Vec2 boardSize,
        float animationTimeSeconds,
        const std::array<float, 4>& offshore,
        uint32_t shorelineMask,
        uint32_t streamDirection,
        uint32_t streamBoundaryMask,
        const RenderFrameData::WaterRendering& rendering,
        const IsoRenderLayout& layout,
        bool isEditorPreview)
    {
        countQuad();

        const float waterRenderingMode =
            rendering.visualizeCausticsOnly ? 2.0f : 1.0f;

        // The vertex shader only asks whether w is above the clip-space
        // mark, so what a corner adds to it is free to carry its distance
        // from the shore.
        std::array<Vec4, 4> corners = quadVertices(vertices, worldSpaceQuad);
        for (std::size_t corner = 0; corner < corners.size(); ++corner) {
            corners[corner].w += std::max(offshore[corner], 0.0f);
        }

        const GpuDrawInstance constants {
            .vertices = corners,
            // Water is the pass that claims passData. These are its border
            // and ripple parameters, not geometry.
            .passData = {
                Vec4 {
                    config::waterTileBorderColor.x,
                    config::waterTileBorderColor.y,
                    config::waterTileBorderColor.z,
                    config::waterGridLineOpacity,
                },
                Vec4 {
                    config::waterTileBorderWidth,
                    config::waterTileBorderWarpAmplitude,
                    config::waterTileBorderWarpFrequency,
                    config::waterTileBorderSpeed,
                },
                Vec4 {
                    boardOrigin.x,
                    boardOrigin.y,
                    boardSize.x,
                    boardSize.y,
                },
                Vec4 {
                    rendering.primaryRippleOpacity,
                    rendering.primaryShorelineOpacity,
                    rendering.secondaryShorelineOpacity,
                    rendering.underwaterCausticStrength,
                },
            },
            .color = color,
            .normalAndAmbientRed = {
                layout.nearestDepth,
                layout.farthestDepth,
                rendering.rippleCrestHalfWidth,
                rendering.rippleHaloWidth,
            },
            .sunDirectionAndAmbientGreen = {
                config::waterToneSpatialFrequency,
                config::waterDarkToneMultiplier,
                config::waterLightToneMultiplier,
                config::waterToneTransitionWidth,
            },
            .sunRadianceAndAmbientBlue = {
                config::waterToneSpeed,
                rendering.rippleHaloStrength,
                rendering.rippleCrestStrength,
                rendering.secondaryRippleThicknessScale,
            },
            .shadowOptions = {
                config::waterSecondaryRippleColor.x,
                config::waterSecondaryRippleColor.y,
                config::waterSecondaryRippleColor.z,
                rendering.secondaryRippleOpacity,
            },
            .materialOptions = {
                rendering.reflectionStrength,
                size.x,
                size.y,
                isEditorPreview
                    ? -waterRenderingMode
                    : waterRenderingMode,
            },
            .gridColor = {
                worldOrigin.x,
                worldOrigin.y,
                animationTimeSeconds,
                rendering.reflectionMaxDistance,
            },
            .textureOptions = {
                rendering.rippleSpatialFrequency,
                rendering.rippleSpeed,
                rendering.refractionStrength,
                // All flags remain exact in FP32 and retain the existing GPU
                // instance ABI. The cached cellular water field is unchanged.
                static_cast<float>((shorelineMask & 255U) |
                    ((streamDirection & 15U) << 8U) |
                    ((streamBoundaryMask & 15U) << 12U) |
                    (static_cast<uint32_t>(std::lround(
                         std::clamp(rendering.depthFade, 0.0f, 1.0f) * 255.0f)) << 16U)),
            },
        };
        return writeDrawInstance(constants);
    }

    void drawShadowFaces(
        VkCommandBuffer commandBuffer,
        const ShadowRenderLayout& layout,
        const std::vector<std::array<Vec3, 4>>& faces)
    {
        // All faces go out as one instanced draw, so it may cover only the
        // entries that are really handed out; see contiguousDrawInstances.
        // Faces past them are still written, to be counted as dropped.
        const uint32_t instanceCount = contiguousDrawInstances(
            faces.size(), models_.availableDrawInstances());
        uint32_t firstInstance = 0;
        bool firstFace = true;
        for (const std::array<Vec3, 4>& worldVertices : faces) {
            std::array<Vec4, 4> shadowVertices {};
            for (std::size_t i = 0; i < worldVertices.size(); ++i) {
                shadowVertices[i] = IsoScenePreparer::projectShadowPoint(
                    layout, worldVertices[i]);
            }
            const uint32_t instance = writeDrawInstance({
                .vertices = shadowVertices,
            });
            if (firstFace) {
                firstInstance = instance;
                firstFace = false;
            }
        }
        if (instanceCount == 0) {
            return;
        }
        const GpuDrawInstance batchConstants {};
        vkCmdPushConstants(
            commandBuffer,
            pipelines_.layout(),
            VK_SHADER_STAGE_VERTEX_BIT |
                VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(GpuDrawInstance),
            &batchConstants);
        bindDescriptorSet(commandBuffer);
        vkCmdDraw(commandBuffer, 6, instanceCount, 0, firstInstance);
        // Count batched sun cap draws like indexed chunk shadows so the
        // experiment compares submitted geometry and commands consistently.
        ++stats_.drawCalls;
        stats_.triangles += instanceCount * 2U;
        stats_.vertices += instanceCount * 6U;
    }

    struct PointShadowFaceBatch {
        uint32_t firstInstance = 0;
        uint32_t instanceCount = 0;
    };

    [[nodiscard]] std::optional<PointShadowFaceBatch>
    writePointShadowFaceBatch(
        const PreparedRenderScene& scene,
        const PreparedPointShadowCasters& casters)
    {
        const uint64_t required = casters.faceIndices.size();
        const uint64_t available = models_.availableDrawInstances();
        if (!pointShadowBatchFitsDrawInstances(
                required, available, pointShadowDrawInstanceReserve_)) {
            return std::nullopt;
        }
        PointShadowFaceBatch batch;
        for (std::size_t faceIndex : casters.faceIndices) {
            const uint32_t instance = writeDrawInstance({
                .vertices = quadVertices(
                    scene.shadowFaces[faceIndex], worldSpaceQuad),
            });
            if (batch.instanceCount == 0) {
                batch.firstInstance = instance;
            }
            ++batch.instanceCount;
        }
        return batch;
    }

    void drawPointShadowFaceBatch(
        VkCommandBuffer commandBuffer,
        uint32_t lightIndex,
        uint32_t cubeFace,
        PointShadowFaceBatch batch)
    {
        if (batch.instanceCount == 0) {
            return;
        }
        GpuDrawInstance constants {};
        constants.passData[0] = {
            2.0f,
            static_cast<float>(lightIndex),
            static_cast<float>(cubeFace),
            config::pointShadowNearPlane,
        };
        vkCmdPushConstants(
            commandBuffer,
            pipelines_.layout(),
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(GpuDrawInstance),
            &constants);
        vkCmdDraw(
            commandBuffer,
            6,
            batch.instanceCount,
            0,
            batch.firstInstance);
        ++stats_.pointShadowQuadDrawCalls;
        stats_.pointShadowQuadInstances += batch.instanceCount;
    }

    void drawPointShadowFaceUnbatched(
        VkCommandBuffer commandBuffer,
        const RenderFrameData::PointLight& light,
        uint32_t cubeFace,
        const std::array<Vec3, 4>& worldVertices)
    {
        std::array<Vec4, 4> shadowVertices {};
        for (std::size_t i = 0; i < worldVertices.size(); ++i) {
            shadowVertices[i] = projectPointShadow(
                light, cubeFace, worldVertices[i]);
        }
        // This path is deliberately independent of instance-buffer capacity.
        // A light lands here when its complete batch would consume the reserve
        // retained for the visible scene, preview and UI.
        GpuDrawInstance constants {
            .vertices = shadowVertices,
        };
        constants.passData[0].x = 1.0f;
        vkCmdPushConstants(
            commandBuffer,
            pipelines_.layout(),
            VK_SHADER_STAGE_VERTEX_BIT |
                VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(GpuDrawInstance),
            &constants);
        vkCmdDraw(commandBuffer, 6, 1, 0, 0);
        ++stats_.pointShadowQuadDrawCalls;
        ++stats_.pointShadowQuadInstances;
    }

    // Neither camera is a parameter any more. A model's push constants are
    // now entirely about the model: where it is in the world and what it is
    // made of. Where it lands on screen, and where the sun sees it, are the
    // frame's business and live in the uniform buffer.
    [[nodiscard]] GpuDrawInstance modelPushConstants(
        const RenderFrameData::Tile& tile,
        const RenderFrameData::Lighting& lighting,
        float effectAnimationTimeSeconds,
        MaterialAlphaSelection alphaSelection)
    {
        const VulkanModelResources::MaterialBinding material =
            models_.materialForModel(tile.model);
        const SunAmbientLanes lanes = sunAmbientLanes(lighting);
        const bool mirrorEnergy = !tile.isResizePreview &&
            tile.effect == RenderSurfaceEffect::MirrorEnergy;
        const bool linkedAura = !tile.isResizePreview &&
            tile.effect == RenderSurfaceEffect::LinkedObjectAura;
        const bool specialEnergy = mirrorEnergy || linkedAura;
        const float editorHighlightState =
            tile.editorDecorationHighlight ==
                    RenderFrameData::EditorDecorationHighlight::Selected
                ? 2.0f
                : (tile.editorDecorationHighlight ==
                          RenderFrameData::EditorDecorationHighlight::Hovered
                      ? 1.0f
                      : 0.0f);
        // The authored rotation and scale used to be restated here - the
        // rotation as an Euler triple in normalAndAmbientRed.xyz and the
        // reciprocal of the scale in gridColor.xyz - so that the vertex
        // shaders could rebuild a rotation matrix per vertex. Both are
        // columns of the worldFromModel this same draw already carries in
        // `vertices`, so the shaders read them from there and these two
        // slots are free for a model draw.
        const GpuDrawInstance constants {
            .vertices = IsoScenePreparer::modelWorldTransform(tile),
            // x is the base of the model's material range. y asks the fragment
            // shader to restore single-sided rejection per primitive when a
            // mixed double-sided model has disabled fixed-function culling.
            // w enables authored plate energy; passData[1].x is its clock.
            // Keeping that clock separate preserves the editor preview's
            // negative materialOptions.w dither marker.
            .passData = {
                Vec4 {
                    static_cast<float>(material.materialBase),
                    material.policy.hasDoubleSided &&
                            configuration_.modelBackfaceCulling &&
                            !configuration_.wireframeEnabled
                        ? 1.0f
                        : 0.0f,
                    linkedAura ? 1.0f : 0.0f,
                    tile.effect == RenderSurfaceEffect::PlateEnergy ? 1.0f : 0.0f,
                },
                hasAnimatedGroundDebris(tile)
                    ? groundDebrisAnimationData(tile, effectAnimationTimeSeconds)
                    : Vec4 { tile.effect == RenderSurfaceEffect::PlateEnergy
                        ? effectAnimationTimeSeconds : 0.0f, 0.0f, 0.0f, 0.0f },
                Vec4 { tile.groundRimWidth, tile.groundRimDepth,
                    GroundRimProfile {}.bodyBand, static_cast<float>(tile.groundRimSides) },
                Vec4 { static_cast<float>(tile.groundRimConcaveCorners),
                    tile.position.x, tile.position.y, 0.0f },
            },
            // Ground's top tint stays on its splat face. The rock body uses
            // its authored sandstone factors rather than the green top tint.
            .color = !tile.isResizePreview && (tile.effect == RenderSurfaceEffect::GroundSplat ||
                    (tile.groundTop && tile.effect == RenderSurfaceEffect::Standard))
                ? Vec4 { 1.0f, 1.0f, 1.0f, tile.color.w } : tile.color,
            // xyz free; see above. w is the ambient term's red channel.
            .normalAndAmbientRed = { 0.0f, 0.0f, 0.0f, lanes.ambientRed },
            .sunDirectionAndAmbientGreen = lanes.sunDirectionAndAmbientGreen,
            .sunRadianceAndAmbientBlue = lanes.sunRadianceAndAmbientBlue,
            .shadowOptions = {
                specialEnergy
                    ? config::mirrorEnergyFlowFrequency
                    : (lighting.shadows.enabled ? 1.0f : 0.0f),
                specialEnergy
                    ? config::mirrorEnergyFlowSpeed
                    : std::clamp(
                          lighting.shadows.opacity *
                              std::clamp(
                                  lighting.modelShadowReceive,
                                  0.0f,
                                  1.0f),
                          0.0f,
                          1.0f),
                specialEnergy
                    ? config::mirrorEnergyFlowStrength
                    : std::max(lighting.shadows.bias, 0.0f),
                specialEnergy
                    ? (linkedAura ? 0.12f : config::mirrorGhostTextureInfluence)
                    : 0.0f,
            },
            .materialOptions = {
                tile.blurBehind ? 1.0f : 0.0f,
                tile.beltScrollOffset,
                static_cast<float>(material.textureIndex),
                specialEnergy
                    ? effectAnimationTimeSeconds
                    : (editorHighlightState > 0.0f
                            ? effectAnimationTimeSeconds
                            : (tile.isEditorPreview
                                      ? -config::iceBlurRadiusPixels
                                      : config::iceBlurRadiusPixels)),
            },
            .gridColor = specialEnergy
                ? Vec4 {
                      linkedAura ? config::linkedObjectAuraRimPower
                                 : config::mirrorGhostRimPower,
                      linkedAura ? config::linkedObjectAuraRimStrength
                                 : config::mirrorGhostRimStrength,
                      linkedAura ? config::linkedObjectAuraWispSpeed
                                 : config::mirrorEnergyPulseSpeed,
                      linkedAura ? config::linkedObjectAuraWispStrength
                                 : config::mirrorEnergyPulseStrength,
                  }
                // xyz free; see above. The marker in w is what the fragment
                // stage reads to decide the editor highlight and to keep the
                // grid overlay off; see modelDrawMarkerAlpha.
                //
                // Mirror energy takes the other branch and so carries no
                // marker. It is safe because it is a different pipeline with a
                // different fragment shader, not because anything here checks.
                : Vec4 { 0.0f, 0.0f, 0.0f, modelDrawMarkerAlpha },
            .textureOptions = {
                tile.isResizePreview ? shaderValue(DrawMaterialMode::ResizePreview)
                                     : shaderValue(material.mode),
                editorHighlightState,
                std::max(lighting.specularStrength, 0.0f),
                // Mixed meshes can share the existing opaque and blended
                // pipelines while each pass keeps its authored modes.
                static_cast<float>(alphaSelection),
            },
        };
        return constants;
    }

    // `firstInstance` is what gl_InstanceIndex starts at; for a static model
    // that is its draw-instance entry, and for a skinned one it is its
    // skinning-palette entry. `drawInstance` is the material and transform
    // entry either way, pushed for the skinned pipeline that cannot reach it
    // through gl_InstanceIndex.
    void drawModel(
        VkCommandBuffer commandBuffer,
        const VulkanModelResources::MeshView& mesh,
        uint32_t instanceCount,
        uint32_t firstInstance,
        uint32_t drawInstance)
    {
        const VkBuffer vertexBuffer = mesh.vertexBuffer;
        const VkDeviceSize offset = mesh.vertexOffset;
        vkCmdBindVertexBuffers(
            commandBuffer, 0, 1, &vertexBuffer, &offset);
        vkCmdBindIndexBuffer(
            commandBuffer,
            mesh.indexBuffer,
            mesh.indexOffset,
            VK_INDEX_TYPE_UINT32);
        pushDrawInstanceIndex(commandBuffer, drawInstance);
        vkCmdDrawIndexed(
            commandBuffer, mesh.indexCount, instanceCount, 0, 0, firstInstance);
        stats_.visibleFaces += mesh.indexCount / 3 * instanceCount;
        ++stats_.drawCalls;
        stats_.vertices += mesh.indexCount * instanceCount;
        stats_.triangles += mesh.indexCount / 3 * instanceCount;
        if (mesh.groundGeometryVariant) {
            stats_.groundTrianglesBeforeProcessing +=
                uint64_t { mesh.unprocessedIndexCount / 3 } * instanceCount;
            stats_.groundTrianglesAfterProcessing +=
                uint64_t { mesh.indexCount / 3 } * instanceCount;
        }
    }

    void drawModelShadow(
        VkCommandBuffer commandBuffer,
        const ShadowRenderLayout& layout,
        const RenderFrameData::Tile& tile,
        float effectAnimationTimeSeconds)
    {
        const VulkanModelResources::MeshView mesh =
            models_.meshForTile(tile, configuration_.descriptorFrameIndex);
        const ModelTransformPoints transform =
            IsoScenePreparer::modelTransformPoints(tile);
        const GpuDrawInstance constants {
            .vertices = affineTransformColumns(
                IsoScenePreparer::projectShadowPoint(
                    layout, transform.origin),
                IsoScenePreparer::projectShadowPoint(
                    layout, transform.xPoint),
                IsoScenePreparer::projectShadowPoint(
                    layout, transform.yPoint),
                IsoScenePreparer::projectShadowPoint(
                    layout, transform.zPoint)),
            .passData = { Vec4 {}, groundDebrisAnimationData(tile, effectAnimationTimeSeconds),
                Vec4 { tile.groundRimWidth, tile.groundRimDepth,
                    GroundRimProfile {}.bodyBand, static_cast<float>(tile.groundRimSides) },
                Vec4 { static_cast<float>(tile.groundRimConcaveCorners),
                    tile.position.x, tile.position.y, 0.0f } },
        };
        const VkBuffer vertexBuffer = mesh.vertexBuffer;
        const VkDeviceSize offset = mesh.vertexOffset;
        vkCmdBindVertexBuffers(
            commandBuffer, 0, 1, &vertexBuffer, &offset);
        vkCmdBindIndexBuffer(
            commandBuffer,
            mesh.indexBuffer,
            mesh.indexOffset,
            VK_INDEX_TYPE_UINT32);
        vkCmdPushConstants(
            commandBuffer,
            pipelines_.layout(),
            VK_SHADER_STAGE_VERTEX_BIT |
                VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(GpuDrawInstance),
            &constants);
        vkCmdDrawIndexed(
            commandBuffer, mesh.indexCount, 1, 0, 0, mesh.firstInstance);
        if (mesh.groundGeometryVariant) {
            stats_.groundShadowTrianglesRemoved +=
                (mesh.unprocessedIndexCount - mesh.indexCount) / 3;
        }
    }

    void drawPointModelShadow(
        VkCommandBuffer commandBuffer,
        const RenderFrameData::PointLight& light,
        uint32_t cubeFace,
        const RenderFrameData::Tile& tile,
        float effectAnimationTimeSeconds)
    {
        const VulkanModelResources::MeshView mesh =
            models_.meshForTile(tile, configuration_.descriptorFrameIndex);
        const ModelTransformPoints transform =
            IsoScenePreparer::modelTransformPoints(tile);
        const GpuDrawInstance constants {
            .vertices = affineTransformColumns(
                projectPointShadow(light, cubeFace, transform.origin),
                projectPointShadow(light, cubeFace, transform.xPoint),
                projectPointShadow(light, cubeFace, transform.yPoint),
                projectPointShadow(light, cubeFace, transform.zPoint)),
            .passData = { Vec4 {}, groundDebrisAnimationData(tile, effectAnimationTimeSeconds),
                Vec4 { tile.groundRimWidth, tile.groundRimDepth,
                    GroundRimProfile {}.bodyBand, static_cast<float>(tile.groundRimSides) },
                Vec4 { static_cast<float>(tile.groundRimConcaveCorners),
                    tile.position.x, tile.position.y, 0.0f } },
        };
        const VkBuffer vertexBuffer = mesh.vertexBuffer;
        const VkDeviceSize offset = mesh.vertexOffset;
        vkCmdBindVertexBuffers(
            commandBuffer, 0, 1, &vertexBuffer, &offset);
        vkCmdBindIndexBuffer(
            commandBuffer, mesh.indexBuffer, mesh.indexOffset, VK_INDEX_TYPE_UINT32);
        vkCmdPushConstants(
            commandBuffer,
            pipelines_.layout(),
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
            0,
            sizeof(GpuDrawInstance),
            &constants);
        vkCmdDrawIndexed(
            commandBuffer, mesh.indexCount, 1, 0, 0, mesh.firstInstance);
        if (mesh.groundGeometryVariant) {
            stats_.groundShadowTrianglesRemoved +=
                (mesh.unprocessedIndexCount - mesh.indexCount) / 3;
        }
    }

    [[nodiscard]] uint32_t drawUiRect(
        const UiDrawCommand& command,
        Vec2 viewportSize,
        const RenderFrameData::Lighting& lighting)
    {
        const float pad = paperPadding(command);
        const Vec2 padding { pad, pad };
        const Vec2 low = command.rect.position - padding;
        const Vec2 high = command.rect.position + command.rect.size + padding;
        const float left = -1.0f + 2.0f * low.x / viewportSize.x;
        const float right = -1.0f + 2.0f * high.x / viewportSize.x;
        const float top = 1.0f - 2.0f * low.y / viewportSize.y;
        const float bottom = 1.0f - 2.0f * high.y / viewportSize.y;
        if (command.kind == UiDrawKind::Line ||
            (command.kind == UiDrawKind::Solid && command.paper == UiPaper::Flat && command.cornerRadius <= 0.0f)) {
            std::array vertices {
                Vec3 { left, top, 0.0f },
                Vec3 { right, top, 0.0f },
                Vec3 { right, bottom, 0.0f },
                Vec3 { left, bottom, 0.0f },
            };
            if (command.kind == UiDrawKind::Line) {
                std::ranges::transform(command.lineCorners, vertices.begin(), [viewportSize](Vec2 point) {
                    return Vec3 { 2.0f * (point.x / viewportSize.x) - 1.0f,
                        1.0f - 2.0f * (point.y / viewportSize.y), 0.0f };
                });
            }
            return drawFace(
                vertices,
                command.color,
                {},
                lighting,
                false,
                {},
                {},
                0.0f,
                false,
                true);
        }

        ++stats_.visibleFaces;
        stats_.vertices += 6;
        stats_.triangles += 2;
        const float materialMode =
            shaderValue(uiDrawMaterialMode(command));
        const NineSliceDrawData nineSlice = nineSliceDrawData(
            command.nineSlice, command.rect.size);
        std::array<Vec4, 4> passData { nineSlice.sourceBorders, nineSlice.targetExtentAndSourcePixelScale };
        passData[1].w = command.cornerRadius;
        if (command.kind == UiDrawKind::ColorGradient) {
            std::ranges::transform(command.gradientColors, passData.begin(), [](Vec3 color) {
                return Vec4 { color.x, color.y, color.z, 1.0f };
            });
        } else if (command.kind == UiDrawKind::LatticeSurface) {
            passData[0] = command.lattice.etching;
            passData[1].z = command.lattice.scale;
            passData[1].w = static_cast<float>(command.lattice.shape);
        } else if (command.kind == UiDrawKind::PanelPaper) {
            passData[1].z = static_cast<float>(command.panelPattern);
        }
        if (command.paper != UiPaper::Flat) {
            passData[2] = { static_cast<float>(command.paper), command.paperScale, pad,
                            command.kind == UiDrawKind::LatticeSurface ? 1.0f : 0.0f };
        }
        const GpuDrawInstance constants {
            .vertices = {
                Vec4 { left, top, 0.0f, clipSpaceQuad },
                Vec4 { right, top, 0.0f, clipSpaceQuad },
                Vec4 { right, bottom, 0.0f, clipSpaceQuad },
                Vec4 { left, bottom, 0.0f, clipSpaceQuad },
            },
            .passData = passData,
            .color = command.color,
            .shadowOptions = command.effectOptions,
            .materialOptions = {
                0.0f,
                command.kind == UiDrawKind::Solid ? 1.0f : command.uvRect.size.x,
                command.kind == UiDrawKind::Solid ? 1.0f : command.uvRect.size.y,
                0.0f,
            },
            .gridColor = {
                command.uvRect.position.x,
                command.uvRect.position.y,
                0.0f,
                0.0f,
            },
            .textureOptions = {
                materialMode,
                static_cast<float>(command.outlineGlyph ? command.glyphCurveOffset : command.texture.value),
                command.outlineGlyph ? 1.0f : 0.0f, 1.0f },
        };
        return writeDrawInstance(constants);
    }

    VkDevice device_ = VK_NULL_HANDLE;
    VulkanGpuProfiler& gpuProfiler_;
    VulkanSwapchainResources& swapchain_;
    VulkanShadowPass& shadowPass_;
    VulkanCloudLightPass& cloudLightPass_;
    bool previewDescriptor_ = false;
    VulkanSsaoPass& ssaoPass_;
    VulkanAtmospherePass& atmospherePass_;
    VulkanBloomPass& bloomPass_;
    VulkanWaterCellCache& waterCellCache_;
    VulkanSceneDescriptors& descriptors_;
    VulkanPipelineFactory& pipelines_;
    VulkanModelResources& models_;
    VulkanGroundChunkCache& groundChunks_;
    VulkanUiResources& uiResources_;
    const VulkanSceneRecorder::DebugLabelFont* debugLabelFont_ = nullptr;
    const VulkanSceneRecorder::FrameConfiguration& configuration_;
    PointShadowFaceCache& pointShadowFaceCache_;
    IslandShadowCache& islandShadow_;
    IslandShadowCache& previewIslandShadow_;
    std::array<std::vector<PointShadowModelState>,
        RenderFrameData::pointLightCapacity>& pointShadowModelStateScratch_;
    bool pointShadowCacheEnabled_ = true;
    uint64_t pointShadowDrawInstanceReserve_ = 0;
    VulkanSceneRecorder::Scratch& scratch_;
    bool scratchReuseEnabled_ = true;
    FrameTimeTelemetry& setupTimeTelemetry_;
    FrameTimeTelemetry& gameTimeTelemetry_;
    FrameTimeTelemetry& shadowTimeTelemetry_;
    FrameTimeTelemetry& sceneTimeTelemetry_;
    FrameTimeTelemetry& ssaoTimeTelemetry_;
    FrameTimeTelemetry& atmosphereTimeTelemetry_;
    FrameTimeTelemetry& previewTimeTelemetry_;
    FrameTimeTelemetry& outputTimeTelemetry_;
    RenderStats stats_ {};
    // Filled afresh by every pass that draws the sky, in the frame's arena.
    BackgroundIslandField backgroundIslandField_;
};

RenderStats VulkanSceneRecorder::record(
    Resources resources,
    const FrameConfiguration& configuration,
    const FrameInputs& inputs) const
{
    return SceneRecordingSession(
        resources,
        configuration,
        *this).record(inputs);
}

void VulkanSceneRecorder::populateTimingStats(RenderStats& stats) const
{
    stats.recorderSetupTiming = renderPhaseTiming(
        setupTimeTelemetry_.summary());
    stats.gameCommandRecordingTiming = renderPhaseTiming(
        gameTimeTelemetry_.summary());
    stats.shadowCommandRecordingTiming = renderPhaseTiming(
        shadowTimeTelemetry_.summary());
    stats.sceneCommandRecordingTiming = renderPhaseTiming(
        sceneTimeTelemetry_.summary());
    stats.ssaoCommandRecordingTiming = renderPhaseTiming(
        ssaoTimeTelemetry_.summary());
    stats.atmosphereCommandRecordingTiming = renderPhaseTiming(
        atmosphereTimeTelemetry_.summary());
    stats.previewCommandRecordingTiming = renderPhaseTiming(
        previewTimeTelemetry_.summary());
    stats.outputCommandRecordingTiming = renderPhaseTiming(
        outputTimeTelemetry_.summary());
}

void VulkanSceneRecorder::populateLatestTimingStats(RenderStats& stats) const
{
    const auto latest = [](const FrameTimeTelemetry& telemetry) {
        return RenderPhaseTiming {
            .available = telemetry.hasSamples(),
            .samples = telemetry.hasSamples() ? 1U : 0U,
            .latestMilliseconds = telemetry.latestMilliseconds(),
        };
    };
    stats.recorderSetupTiming = latest(setupTimeTelemetry_);
    stats.gameCommandRecordingTiming = latest(gameTimeTelemetry_);
    stats.shadowCommandRecordingTiming = latest(shadowTimeTelemetry_);
    stats.sceneCommandRecordingTiming = latest(sceneTimeTelemetry_);
    stats.ssaoCommandRecordingTiming = latest(ssaoTimeTelemetry_);
    stats.atmosphereCommandRecordingTiming = latest(atmosphereTimeTelemetry_);
    stats.previewCommandRecordingTiming = stats.scenePreparations > 1
        ? latest(previewTimeTelemetry_) : RenderPhaseTiming {};
    stats.outputCommandRecordingTiming = latest(outputTimeTelemetry_);
}

} // namespace sokoban
