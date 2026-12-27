#pragma once

#include "engine/render/BackgroundIslands.hpp"
#include "engine/render/MaterialRenderPolicy.hpp"
#include "engine/render/OpaqueDrawSorter.hpp"
#include "engine/render/OutlineConfig.hpp"
#include "engine/render/VulkanGpuProfiler.hpp"
#include "engine/render/VulkanModelResources.hpp"
#include "engine/render/VulkanOcclusionQueries.hpp"
#include "engine/render/VulkanPipelineFactory.hpp"
#include "engine/render/VulkanPostTargets.hpp"
#include "engine/render/VulkanRenderConstants.hpp"
#include "engine/render/VulkanSceneRecorder.hpp"
#include "engine/render/VulkanSwapchainResources.hpp"
#include "engine/ui/FontAtlas.hpp"

#include <array>
#include <bit>
#include <cstdint>
#include <optional>
#include <vector>

// The recording of one frame, shared by the SceneRecording*.cpp files that
// hold its parts. Nothing else includes this; everyone else records through
// VulkanSceneRecorder.
namespace sokoban {

struct VulkanSceneRecorder::Scratch {
    // A model of the translucent pass, before they are put in order.
    struct ModelCandidate {
        const RenderFrameData::Tile* tile = nullptr;
        MaterialAlphaSelection alphaSelection = MaterialAlphaSelection::All;
        float depth = 0.0f;
        std::size_t sourceOrder = 0;
    };

    struct ModelDraw {
        VulkanModelResources::MeshView mesh {};
        GpuDrawInstance constants {};
        ModelMaterialPolicy materialPolicy {};
        RenderPipeline pipeline = RenderPipeline::Model;
        bool mirrorGhost = false;
    };

    // A piece that may show through what stands in front of it.
    struct OccludablePiece {
        const RenderFrameData::Tile* tile = nullptr;
        Aabb bounds {};
        // Of its own near side, and of the nearest piece that does not count
        // as hiding it: whoever stands on a plate covers it, no more.
        float ownDepth = 0.0f;
        float depth = 0.0f;
        // The pieces of one object, such as a gate, are hidden or not as one.
        uint32_t object = 0;
    };

    std::vector<ModelCandidate> modelCandidates;
    std::vector<ModelDraw> modelDraws;
    std::vector<OpaqueDrawSortItem> orderedModelDraws;
    std::vector<OpaqueDrawBatch> modelBatches;
    std::vector<OccludablePiece> occludablePieces;

    [[nodiscard]] uint64_t capacityBytes() const
    {
        return modelCandidates.capacity() * sizeof(ModelCandidate) +
            modelDraws.capacity() * sizeof(ModelDraw) +
            orderedModelDraws.capacity() * sizeof(OpaqueDrawSortItem) +
            modelBatches.capacity() * sizeof(OpaqueDrawBatch) +
            occludablePieces.capacity() * sizeof(OccludablePiece);
    }
};

struct VulkanSceneRecorder::DebugLabelFont {
    std::array<FontGlyph, 95> glyphs;
    float pixelHeight = 0.0f;
    float ascent = 0.0f;
    float lineHeight = 0.0f;

    [[nodiscard]] const FontGlyph& glyph(char character) const
    {
        return glyphs[static_cast<std::size_t>(character - ' ')];
    }
};

class SceneRecordingSession {
public:
    SceneRecordingSession(
        const VulkanSceneRecorder::Resources& resources,
        const VulkanSceneRecorder::FrameConfiguration& configuration,
        const VulkanSceneRecorder::FrameInputs& inputs,
        VulkanSceneRecorder& recorder);

    // One frame, start to finish. Each stage below records into the same
    // command buffer and adds to stats_.
    [[nodiscard]] RenderStats record();

private:
    using SceneInput = VulkanSceneRecorder::SceneInput;
    using Tile = RenderFrameData::Tile;
    using Lighting = RenderFrameData::Lighting;
    using Scratch = VulkanSceneRecorder::Scratch;
    using ModelDraw = Scratch::ModelDraw;

    // Fog is a fullscreen composite, so mirror previews are withheld from the
    // ordinary translucent pass and replayed once that composite ends.
    enum class SceneContent : uint8_t {
        Full,
        WithoutMirrorPreview,
        MirrorPreviewOnly,
    };

    struct ScenePass {
        const SceneInput& scene;
        // The part of the scene target the view fills.
        VkRect2D area;
        // The opaque pass begins a view: it clears color and depth and writes
        // both. Every other pass draws over what it left and writes no depth.
        bool opaque = false;
        SceneContent content = SceneContent::Full;
        // Whether another pass draws on from this one's multisampled color.
        bool continued = false;
        // Only the main view's passes own the timestamps of what they draw.
        // The preview and the mirror replay share the code and must not
        // overwrite them later in the frame.
        bool timed = false;
        // A copy of the scene's depth for the outlines that write to it, in
        // the pass that draws nothing else.
        VkImageView outlineDepth = VK_NULL_HANDLE;
        // Draws no color: it counts samples, for the pass after it.
        bool counts = false;

        [[nodiscard]] bool isometric() const
        {
            return scene.frameData.viewMode == RenderViewMode::Isometric3D;
        }
        [[nodiscard]] bool draws(bool mirrorPreview) const
        {
            return content == SceneContent::Full ||
                (content == SceneContent::MirrorPreviewOnly) == mirrorPreview;
        }
    };

    // What the pipelines of geometry leave to the command buffer and draws of
    // one pass differ in.
    struct DrawState {
        VkCullModeFlags cullMode = VK_CULL_MODE_NONE;
        VkFrontFace frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
        bool depthTest = true;
        bool depthWrite = true;
        VkCompareOp depthCompare = VK_COMPARE_OP_LESS_OR_EQUAL;

        bool operator==(const DrawState&) const = default;
    };

    // Names a stretch of commands for a graphics debugger.
    class Label {
    public:
        Label(const SceneRecordingSession& session, const char* name, std::array<float, 4> color);
        ~Label();
        Label(const Label&) = delete;
        Label& operator=(const Label&) = delete;

    private:
        const SceneRecordingSession& session_;
    };

    // Has the GPU time a stretch of commands. An empty stretch is timed too:
    // a phase of the main view is there in every frame's measurements.
    class GpuPhase {
    public:
        GpuPhase(
            const SceneRecordingSession& session, VulkanGpuPhase phase, bool enabled = true);
        ~GpuPhase();
        GpuPhase(const GpuPhase&) = delete;
        GpuPhase& operator=(const GpuPhase&) = delete;

    private:
        const SceneRecordingSession& session_;
        VulkanGpuPhase phase_;
        bool enabled_;
    };

    // Quads whose parameters lie in consecutive entries go out as one draw.
    // Moving per-draw parameters into a buffer was for this: neighbours that
    // share a pipeline need no draw call each.
    class QuadRun {
    public:
        explicit QuadRun(SceneRecordingSession& session) : session_(session) { }
        // Entries are handed out in order, so a break is defensive, but for
        // the discard slot that every draw gets once the entries run out.
        void add(uint32_t instance);
        void flush();
        // Six, but for ground bodies, which are more than a quad.
        void setVertexCount(uint32_t count) { vertexCount_ = count; }

    private:
        SceneRecordingSession& session_;
        uint32_t vertexCount_ = 6;
        uint32_t first_ = 0;
        uint32_t count_ = 0;
    };

    // ---- SceneRecordingSession.cpp: the order of a frame ----
    void beginFrameStats();
    void recordFrameSetup();
    void writeViewUniforms();
    [[nodiscard]] WeatherUniform weatherFor(const SceneInput& scene);
    void recordGameRendering();
    void recordAmbientPasses();
    void recordPreviewRendering(const SceneInput& preview);
    void recordTranslucentPasses(ScenePass pass);
    void recordScenePass(const ScenePass& pass);
    void beginScenePass(const ScenePass& pass);
    void recordOutput();
    [[nodiscard]] bool hasTranslucency(const SceneInput& scene) const;

    // Selects the camera, the lights and the snapshots the shaders read.
    // Every pipeline shares one layout, so what is bound here stays bound.
    void bindView(bool preview);
    void bindPipeline(RenderPipeline pipeline);
    // The viewport and the state no draw of a pass changes, and the state
    // the first of them starts from.
    void beginGeometry(const VkViewport& viewport, const VkRect2D& area, DrawState state);
    void setDrawState(DrawState state);
    void pushConstants(const void* data, std::size_t bytes, std::size_t offset = 0) const;
    void pushConstants(const GpuDrawInstance& constants) const
    {
        pushConstants(&constants, sizeof(constants));
    }
    // Counts a growth, so that a frame that reallocates recorder scratch shows
    // up in the statistics.
    template <typename T>
    void clearAndReserveScratch(std::vector<T>& values, std::size_t size)
    {
        const std::size_t oldCapacity = values.capacity();
        values.clear();
        values.reserve(size);
        if (values.capacity() != oldCapacity) {
            ++stats_.recorderScratchGrowths;
        }
    }
    // Records one draw's parameters and returns the index a shader reads them
    // back at. Only the shadow and the full-screen pipelines push them.
    [[nodiscard]] uint32_t writeDrawInstance(const GpuDrawInstance& instance)
    {
        return models_.writeDrawInstance(frameIndex_, instance);
    }
    void bindMesh(VkBuffer vertices, VkDeviceSize vertexOffset,
        VkBuffer indices, VkDeviceSize indexOffset) const;
    void countGeometry(uint32_t vertices, uint32_t instances = 1)
    {
        stats_.vertices += vertices * instances;
        stats_.triangles += vertices / 3 * instances;
    }

    // ---- SceneRecordingShadows.cpp ----
    void recordShadowMaps(const SceneInput& scene);
    void recordSunShadowMap(const SceneInput& scene);
    void recordPointLightShadow(const SceneInput& scene, std::size_t lightIndex);
    [[nodiscard]] bool collectPointShadowModels(
        const SceneInput& scene,
        const RenderFrameData::PointLight& light,
        const PreparedPointShadowCasters& casters,
        std::vector<PointShadowModelState>& models);
    void drawPointShadowFace(
        const SceneInput& scene,
        std::size_t lightIndex,
        uint32_t cubeFace,
        const std::vector<PointShadowModelState>& models,
        std::optional<uint32_t> firstCasterInstance);
    void beginShadowMap(uint32_t size);
    void drawShadowCasters(
        const SceneInput& scene, const ShadowRenderLayout& layout, uint32_t mapSize);
    void drawShadowFaces(const PreparedRenderScene& scene, const ShadowRenderLayout& layout);
    void drawGroundChunkShadows(const PreparedRenderScene& scene, const ShadowRenderLayout& layout);
    template <typename Project>
    void drawModelShadow(const Tile& tile, float animationTimeSeconds, Project&& project);

    // ---- SceneRecordingFullscreen.cpp ----
    struct FullscreenPass {
        RenderPipeline pipeline;
        VkImageView target = VK_NULL_HANDLE;
        // The pixels it draws, every one of them.
        VkRect2D area {};
        // Nothing of the target is worth keeping where a pass replaces it.
        VkAttachmentLoadOp loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        VkClearColorValue clearColor {};
        VkImageView resolveTarget = VK_NULL_HANDLE;
        // A pass that draws nothing leaves its target cleared.
        bool draws = true;
    };
    void drawFullscreen(const FullscreenPass& pass, const GpuDrawInstance& constants);
    void recordCloudLightMap();
    void recordAmbientOcclusion();
    void recordWorldTransition();
    void recordBloom();
    void recordTonemap();

    // ---- SceneRecordingAtmosphere.cpp ----
    struct AtmosphereView;
    struct AtmosphereMedium;
    void recordAtmosphere(const SceneInput& scene, bool keepMultisampledColor);
    void recordPreviewGroundFog(const SceneInput& preview, const VkRect2D& area);
    [[nodiscard]] static AtmosphereMedium islandMist(const RenderFrameData& frame);
    [[nodiscard]] static AtmosphereMedium groundFogBank(const RenderFrameData& frame);
    [[nodiscard]] static AtmosphereMedium fogOfWar(
        const RenderFrameData& frame, const RenderFrameData::OverworldFogVolume& volume);
    void recordAtmosphereMedium(const AtmosphereView& view, const AtmosphereMedium& medium);

    // ---- SceneRecordingWeather.cpp ----
    void recordWeather();
    void recordWeatherGround();
    void recordWeatherParticles();

    // ---- SceneRecordingBackground.cpp ----
    void drawBackground(const ScenePass& pass);
    void placeIslands(const SceneInput& scene);
    void drawSkyClouds(const ScenePass& pass);
    void drawBackgroundIslands(const ScenePass& pass);

    // ---- SceneRecordingFaces.cpp ----
    void drawTopDownTiles(const ScenePass& pass);
    void drawTopDownGridOverlay(const SceneInput& scene);
    void drawFaces(const ScenePass& pass);
    void drawParticles(const ScenePass& pass);
    [[nodiscard]] uint32_t writeFace(const SceneInput& scene, const PreparedIsoFace& face);
    [[nodiscard]] uint32_t writeFlatRect(
        const TileRenderLayout& layout, Vec2 minimum, Vec2 maximum, Vec4 color);
    [[nodiscard]] uint32_t writeFlatQuad(const std::array<Vec3, 4>& clipCorners, Vec4 color);
    [[nodiscard]] uint32_t writeParticle(const PreparedParticle& particle);
    // Two triangles from the fixed six-index order, counted once.
    void countQuad()
    {
        ++stats_.visibleFaces;
        countGeometry(6);
    }

    // ---- SceneRecordingGround.cpp ----
    // The textures a face is painted with, and the cell their splat map
    // starts at. None for a face that is not painted.
    struct GroundPaint {
        const GroundSplatTextures* textures = nullptr;
        Vec2 origin {};
    };
    [[nodiscard]] static GroundPaint groundPaintAt(
        const RenderFrameData& frame,
        GridPosition3 cell,
        const std::optional<GroundSplatTextures>& ownTextures,
        GridPosition ownOrigin);
    [[nodiscard]] static GroundPaint groundPaintOf(
        const RenderFrameData& frame, const PreparedIsoFace& face);
    [[nodiscard]] uint32_t writeGroundFace(
        const RenderFrameData& frame, const PreparedIsoFace& face, const GroundPaint& paint);
    void drawGroundChunks(const SceneInput& scene);
    [[nodiscard]] uint32_t writeWaterFace(const SceneInput& scene, const PreparedIsoFace& face);

    // ---- SceneRecordingModels.cpp ----
    void drawModels(const ScenePass& pass);
    void drawOpaqueModels(const ScenePass& pass, Scratch& scratch);
    void drawTranslucentModels(const ScenePass& pass, Scratch& scratch);
    void drawFlameForegroundModels(const ScenePass& pass);
    [[nodiscard]] std::optional<ModelDraw> solidModelDraw(
        const RenderFrameData& frame, const Tile& tile) const;
    [[nodiscard]] ModelDraw modelDraw(
        const RenderFrameData& frame,
        const Tile& tile,
        MaterialAlphaSelection alphaSelection,
        bool opaquePass) const;
    [[nodiscard]] DrawState modelState(const ModelDraw& draw, bool writesDepth) const;
    [[nodiscard]] GpuDrawInstance modelConstants(
        const Tile& tile,
        const RenderFrameData& frame,
        const VulkanModelResources::MaterialBinding& material,
        MaterialAlphaSelection alphaSelection) const;
    void drawModel(const VulkanModelResources::MeshView& mesh, uint32_t instance);
    void drawModelInstances(
        const VulkanModelResources::MeshView& mesh, uint32_t firstInstance, uint32_t count);

    // ---- SceneRecordingOutlines.cpp ----
    enum class OutlinePass : uint8_t {
        OpaqueMeshes,
        OpaqueBoxes,
        Translucent,
        FacetedDepthMask,
        FacetedContour,
    };
    [[nodiscard]] static bool hasInteractionOutline(const Tile& tile);
    [[nodiscard]] bool hasFacetedOutlines(const RenderFrameData& frame) const;
    [[nodiscard]] bool showsOccludedPieces(const RenderFrameData& frame) const;
    void recordLastOutlines(ScenePass pass);
    [[nodiscard]] float renderPixelsPerDisplayPixel() const;
    void drawInteractionOutlines(const ScenePass& pass, OutlinePass outlines);
    void drawBlurredSolidDepth(const ScenePass& pass);
    void drawDebugView(const ScenePass& pass);
    void drawPortalOpenings(const ScenePass& pass, PortalDrawMode mode);
    void collectOccludablePieces(const ScenePass& pass);
    void countHiddenSamples(ScenePass pass);
    template <typename Draw>
    void countSamples(uint32_t query, Draw&& draw);
    [[nodiscard]] Vec4 occlusionRule(
        const config::OccludedPieceStyle& style, uint32_t object) const;
    void drawOccludedPieces(const ScenePass& pass);
    void drawDebugLinks(const ScenePass& pass);
    [[nodiscard]] bool outlineReady(const Tile& tile) const;
    // The tile's shape in one of the outline shaders' modes; see Outline.glsl.
    void drawOutlineShape(const Tile& tile, float animationTimeSeconds,
        Vec4 options, Vec4 color, Vec4 silhouette = {}, Vec4 occlusion = {});
    [[nodiscard]] uint32_t writeOutlineShape(const Tile& tile, float animationTimeSeconds,
        Vec4 options, Vec4 color, Vec4 silhouette = {}, Vec4 occlusion = {});
    void drawOutlineShape(const Tile& tile, uint32_t instance);

    // ---- SceneRecordingUi.cpp ----
    struct OverlayTarget {
        VkImage image = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkExtent2D extent {};
        // Holds nothing yet: it is cleared, not drawn over.
        bool fresh = false;
    };
    void recordOverlay(const OverlayTarget& target, bool gameUi, bool developerUi);
    void beginOverlay(const OverlayTarget& target);
    void drawGameUi(const UiDrawData& ui, VkExtent2D target);
    void drawCoordinateLabels(VkExtent2D target, const VkRect2D& sceneArea);
    [[nodiscard]] uint32_t writeUiCommand(const UiDrawCommand& command, Vec2 viewport);

    const VulkanSceneRecorder::FrameConfiguration& configuration_;
    const VulkanSceneRecorder::FrameInputs& inputs_;
    VulkanSceneRecorder& recorder_;
    const VkCommandBuffer commandBuffer_;
    const uint32_t frameIndex_;

    const VkDevice device_;
    VulkanGpuProfiler& gpuProfiler_;
    VulkanOcclusionQueries& occlusionQueries_;
    VulkanSwapchainResources& swapchain_;
    VulkanShadowPass& shadowPass_;
    VulkanColorTarget& cloudLightMap_;
    VulkanWeatherResources& weather_;
    VulkanPostTargets& postTargets_;
    VulkanWaterCellCache& waterCellCache_;
    VulkanSceneDescriptors& descriptors_;
    const VulkanPipelineFactory& pipelines_;
    VulkanModelResources& models_;
    VulkanGroundChunkCache& groundChunks_;
    VulkanUiResources& uiResources_;

    RenderStats stats_ {};
    // What the command buffer has been told, so that it is not told again.
    RenderPipeline boundPipeline_ = RenderPipeline::Count;
    std::optional<DrawState> drawState_;
    bool previewView_ = false;
    // Whether something reads the main view's depth once it is drawn.
    bool sceneDepthPublished_ = false;
    // Whether the main view keeps its mirror previews for after the fog.
    bool mirrorPreviewOverFog_ = false;
    uint64_t pointShadowDrawInstanceReserve_ = 0;
    // Where the sample counts of the view's portals begin, and after them its
    // objects', two draw instances for each. Nothing where none were counted.
    std::optional<uint32_t> sampleCounts_;
    uint32_t countedPortals_ = 0;
    // Filled afresh by every pass that draws the sky, in the frame's arena.
    BackgroundIslandField islands_;
};

[[nodiscard]] constexpr VkRect2D wholeArea(VkExtent2D extent)
{
    return { .offset = {}, .extent = extent };
}

// An area as the shaders read one: its corner, then its size.
[[nodiscard]] constexpr Vec4 toVec4(const VkRect2D& area)
{
    return {
        static_cast<float>(area.offset.x), static_cast<float>(area.offset.y),
        static_cast<float>(area.extent.width), static_cast<float>(area.extent.height),
    };
}

// Turned over, so that +Y points up in Vulkan's downward clip space.
[[nodiscard]] constexpr VkViewport viewportOver(const VkRect2D& area)
{
    const Vec4 lanes = toVec4(area);
    return {
        .x = lanes.x,
        .y = lanes.y + lanes.w,
        .width = lanes.z,
        .height = -lanes.w,
        .minDepth = 0.0f,
        .maxDepth = 1.0f,
    };
}

[[nodiscard]] constexpr std::array<Vec4, 4> matrixColumns(const Mat4& matrix)
{
    return std::bit_cast<std::array<Vec4, 4>>(matrix);
}

// Whether a pass runs that reads the scene once it is drawn, and its depth in
// particular. The depth is published, and the scene copied, for whoever
// answers yes: both have to ask here, or a frame either pays for work nothing
// reads or samples what an earlier frame left.
[[nodiscard]] bool ambientOcclusionReadsScene(const RenderFrameData& frame);
[[nodiscard]] bool atmosphereReadsDepth(const RenderFrameData& frame);
[[nodiscard]] bool groundFogReadsDepth(const RenderFrameData& frame);

// The part of a display image the scene is shown in, when the UI names one.
[[nodiscard]] std::optional<VkRect2D> sceneDestination(const UiDrawData& ui, VkExtent2D target);

// How the shaders find the edges of a ground tile's rim: passData[2] and [3]
// of a model, and of its shadow.
[[nodiscard]] std::array<Vec4, 2> groundRimLanes(const RenderFrameData::Tile& tile);

// Where a tile's model can be, as it moves.
[[nodiscard]] Aabb modelWorldBounds(const RenderFrameData::Tile& tile, Aabb modelBounds);

// The effect a tile is drawn with. A resize preview is a plain shape
// whatever it is a preview of.
[[nodiscard]] constexpr RenderSurfaceEffect shownEffect(const RenderFrameData::Tile& tile)
{
    return tile.isResizePreview ? RenderSurfaceEffect::Standard : tile.effect;
}

} // namespace sokoban
