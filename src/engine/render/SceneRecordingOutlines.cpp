#include "engine/render/SceneRecordingSession.hpp"

#include "engine/render/GroundDebris.hpp"
#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/OutlineConfig.hpp"
#include "engine/render/SceneDrawLanes.hpp"

#include <algorithm>
#include <cmath>

namespace sokoban {
namespace {

// How the outline shaders draw a shape; see Outline.glsl.
enum class OutlineMode : uint8_t {
    // The whole shape pushed outward, to show round the one it belongs to.
    Hull = 0,
    BoxEdges = 1,
    SurfaceContour = 2,
    FacetedHull = 3,
    // The shape itself, all of it at one depth.
    Silhouette = 4,
};

// `width` is in pixels of the view. A silhouette has its depth there.
[[nodiscard]] constexpr Vec4 outlineOptions(Vec2 view, float width, OutlineMode mode)
{
    return { view.x, view.y, width, static_cast<float>(mode) };
}

// Ice and crystal are drawn with the translucent pass, which writes no depth,
// because they blur what stands behind them. They are solid all the same, and
// whatever reads the published scene depth has to find them there: without it
// the fog of war was laid over a crystal by the depth of the ground behind it,
// and cut the crystal off wherever that ground lay under fog.
[[nodiscard]] bool isBlurredSolid(const RenderFrameData::Tile& tile)
{
    return tile.blurBehind && !tile.pickOnly && !tile.isEditorPreview && !tile.isResizePreview &&
        tile.color.w > 0.0f && tile.height > 0.0f && tile.effect == RenderSurfaceEffect::Standard;
}

// The depth of the nearest corner, and zero when one is behind the camera.
[[nodiscard]] float nearestDepth(const Aabb& bounds, const Mat4& clipFromWorld)
{
    float nearest = 1.0f;
    for (const Vec3 corner : corners(bounds)) {
        const Vec4 clip = transform(clipFromWorld, toVec4(corner, 1.0f));
        if (clip.w <= 0.0f) {
            return 0.0f;
        }
        nearest = std::min(nearest, clip.z / clip.w);
    }
    return nearest;
}

// Cuts a segment to the view, before the division by w: a detached debug
// camera can stand between its ends. False when none of it is in view.
[[nodiscard]] bool clipToView(Vec4& from, Vec4& to)
{
    float lower = 0.0f;
    float upper = 1.0f;
    const auto cut = [&](float a, float b) {
        if (a < 0.0f && b < 0.0f) {
            return false;
        }
        if (a < 0.0f) {
            lower = std::max(lower, a / (a - b));
        }
        if (b < 0.0f) {
            upper = std::min(upper, a / (a - b));
        }
        return lower <= upper;
    };
    if (!cut(from.w + from.x, to.w + to.x) || !cut(from.w - from.x, to.w - to.x) ||
        !cut(from.w + from.y, to.w + to.y) || !cut(from.w - from.y, to.w - to.y) ||
        !cut(from.z, to.z) || !cut(from.w - from.z, to.w - to.z)) {
        return false;
    }
    const Vec4 delta = to - from;
    to = from + delta * upper;
    from += delta * lower;
    return from.w > 0.00001f && to.w > 0.00001f;
}

} // namespace

bool SceneRecordingSession::hasInteractionOutline(const Tile& tile)
{
    return tile.interactionOutline && (!tile.pickOnly || tile.interactionOutlineOnly) &&
        !tile.isEditorPreview && !tile.isResizePreview &&
        tile.color.w > 0.0f && tile.height > 0.0f &&
        (tile.effect == RenderSurfaceEffect::Standard ||
            tile.effect == RenderSurfaceEffect::PlateEnergy);
}

bool SceneRecordingSession::hasFacetedOutlines(const RenderFrameData& frame) const
{
    return frame.viewMode == RenderViewMode::Isometric3D && !configuration_.wireframeEnabled &&
        std::ranges::any_of(frame.tiles, [](const Tile& tile) {
            return tile.facetedInteractionOutline && hasInteractionOutline(tile);
        });
}

// A crystal has blended over the scene already. The depth of its front masks
// the expanded back faces, so that the contour does not paint over the glass.
// That depth goes into a copy: later effects sample the scene's own.
void SceneRecordingSession::recordFacetedOutlines(ScenePass pass)
{
    pass.outlineDepth = swapchain_.copyDepthForOutline(commandBuffer_, pass.area, stats_);
    const VkMemoryBarrier2 colorWritten {
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .srcAccessMask = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
        .dstAccessMask =
            VK_ACCESS_2_COLOR_ATTACHMENT_READ_BIT | VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
    };
    const VkDependencyInfo dependency {
        .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .memoryBarrierCount = 1,
        .pMemoryBarriers = &colorWritten,
    };
    vkCmdPipelineBarrier2(commandBuffer_, &dependency);
    recordScenePass(pass);
}

void SceneRecordingSession::drawInteractionOutlines(const ScenePass& pass, OutlinePass outlines)
{
    if (configuration_.wireframeEnabled) {
        return;
    }
    const RenderFrameData& frame = pass.scene.frameData;
    const Vec2 view = toVec2(pass.area.extent);
    // The width is given in pixels of the display.
    const float width = config::interactionOutlineWidthPixels *
        toVec2(swapchain_.renderExtent()).x /
        std::max(toVec2(swapchain_.displayExtent()).x, 1.0f);
    for (std::size_t index = 0; index < frame.tiles.size(); ++index) {
        const Tile& tile = frame.tiles[index];
        if (!hasInteractionOutline(tile) ||
            !pass.scene.prepared.renderables[index].mainSceneVisible || !outlineReady(tile)) {
            continue;
        }
        const bool box = tile.model.isCube();
        const bool translucent = tile.blurBehind || tile.color.w < 1.0f ||
            (!box && !models_.materialForModel(tile.model).policy.hasOpaqueOrMask);
        const bool faceted = translucent && !box && tile.facetedInteractionOutline;
        const bool drawnHere = faceted
            ? outlines == OutlinePass::FacetedDepthMask || outlines == OutlinePass::FacetedContour
            : outlines == (translucent ? OutlinePass::Translucent
                    : box ? OutlinePass::OpaqueBoxes : OutlinePass::OpaqueMeshes);
        if (!drawnHere) {
            continue;
        }
        Vec4 color = config::interactionOutlineColor;
        color.w *= std::clamp(tile.color.w, 0.0f, 1.0f);
        DrawState state {
            .cullMode = VK_CULL_MODE_BACK_BIT,
            .frontFace = VK_FRONT_FACE_CLOCKWISE,
            .depthWrite = false,
        };
        Vec4 options {};
        if (outlines == OutlinePass::FacetedDepthMask) {
            state.depthWrite = true;
            options = outlineOptions(view, 0.0f, OutlineMode::FacetedHull);
            color = {};
        } else if (outlines == OutlinePass::Translucent) {
            // What lies behind shows through, a hull too. These trace the
            // surface itself.
            options = outlineOptions(
                view, width, box ? OutlineMode::BoxEdges : OutlineMode::SurfaceContour);
        } else {
            state.cullMode = VK_CULL_MODE_FRONT_BIT;
            options = outlineOptions(
                view, width, faceted ? OutlineMode::FacetedHull : OutlineMode::Hull);
        }
        setDrawState(state);
        drawOutlineShape(tile, frame.effectAnimationTimeSeconds, options, color);
    }
}

// Writes the depth of every blurred solid at the end of the opaque pass,
// before that depth is published, and no color. With no width the outline
// shaders place a mesh exactly where it stands, a hair behind its surface, so
// the solid's own color still passes the depth test in the translucent pass.
void SceneRecordingSession::drawBlurredSolidDepth(const ScenePass& pass)
{
    if (configuration_.wireframeEnabled) {
        return;
    }
    const RenderFrameData& frame = pass.scene.frameData;
    setDrawState({ .cullMode = VK_CULL_MODE_BACK_BIT, .frontFace = VK_FRONT_FACE_CLOCKWISE });
    for (std::size_t index = 0; index < frame.tiles.size(); ++index) {
        const Tile& tile = frame.tiles[index];
        if (isBlurredSolid(tile) &&
            pass.scene.prepared.renderables[index].mainSceneVisible && outlineReady(tile)) {
            drawOutlineShape(tile, frame.effectAnimationTimeSeconds, {}, {});
        }
    }
}

// What the developer tools show over a scene.
void SceneRecordingSession::drawDebugView(const ScenePass& pass)
{
    const RenderFrameData& frame = pass.scene.frameData;
    if (frame.showOccludedEntities && !configuration_.wireframeEnabled) {
        drawOccludedEntities(pass);
    }
    for (const Tile& tile : frame.debugItemOutlines) {
        if (outlineReady(tile)) {
            const bool box = tile.model.isCube();
            setDrawState({
                .cullMode = static_cast<VkCullModeFlags>(
                    box ? VK_CULL_MODE_BACK_BIT : VK_CULL_MODE_FRONT_BIT),
                .frontFace = VK_FRONT_FACE_CLOCKWISE,
                .depthWrite = false,
            });
            drawOutlineShape(tile, frame.effectAnimationTimeSeconds,
                outlineOptions(pass.scene.prepared.renderExtent, 2.0f,
                    box ? OutlineMode::BoxEdges : OutlineMode::Hull),
                tile.color);
        }
    }
    if (!frame.debugItemLinks.empty()) {
        drawDebugLinks(pass);
    }
}

// Entities that something stands in front of, seen through it.
void SceneRecordingSession::drawOccludedEntities(const ScenePass& pass)
{
    constexpr float depthBias = 0.00001f;
    constexpr Vec4 highlightColor { 1.0f, 0.63f, 0.12f, 0.8f };
    const RenderFrameData& frame = pass.scene.frameData;
    const PreparedRenderScene& scene = pass.scene.prepared;
    const Mat4 clipFromWorld = isoClipFromWorld(scene.isoLayout, scene.renderExtent);
    setDrawState({
        .cullMode = VK_CULL_MODE_BACK_BIT,
        .frontFace = VK_FRONT_FACE_CLOCKWISE,
        .depthWrite = false,
        .depthCompare = VK_COMPARE_OP_GREATER,
    });
    for (std::size_t index = 0; index < frame.tiles.size(); ++index) {
        const Tile& tile = frame.tiles[index];
        if (!hasInteractionOutline(tile) || !scene.renderables[index].mainSceneVisible ||
            !outlineReady(tile)) {
            continue;
        }
        Aabb bounds = scene.renderables[index].worldBounds;
        if (!tile.model.isCube() && !models_.modelUsesGpuSkinning(tile.model)) {
            // Authored models such as the End plate can extend beyond the grid
            // proxy used for picking and scene preparation.
            bounds = merge(bounds, modelWorldBounds(tile, models_.boundsForModel(tile.model)));
        }
        if (!bounds.valid()) {
            continue;
        }
        // Compare at the near side of the entity's bounds so overlapping parts
        // of its own mesh cannot trigger the highlight.
        const float depth = nearestDepth(bounds, clipFromWorld);
        if (depth > depthBias && depth < 1.0f) {
            drawOutlineShape(tile, frame.effectAnimationTimeSeconds,
                outlineOptions({}, depth - depthBias, OutlineMode::Silhouette), highlightColor);
        }
    }
}

// Links between items that belong together, over the scene, so that walls and
// occupants cannot hide the relationship.
void SceneRecordingSession::drawDebugLinks(const ScenePass& pass)
{
    using Style = RenderFrameData::DebugItemLink::Style;
    constexpr float dotRadius = 3.0f;
    constexpr float dotBorder = 1.0f;
    const PreparedRenderScene& scene = pass.scene.prepared;
    const Mat4 clipFromWorld = isoClipFromWorld(scene.isoLayout, scene.renderExtent);
    bindPipeline(RenderPipeline::DebugLink);
    setDrawState({ .depthTest = false, .depthWrite = false });
    QuadRun run(*this);
    for (const RenderFrameData::DebugItemLink& link : pass.scene.frameData.debugItemLinks) {
        Vec4 from = transform(clipFromWorld, toVec4(link.from, 1.0f));
        Vec4 to = transform(clipFromWorld, toVec4(link.to, 1.0f));
        if (!clipToView(from, to)) {
            continue;
        }
        const Vec3 start = xyz(from / from.w);
        const Vec3 end = xyz(to / to.w);
        const Vec2 pixels {
            (end.x - start.x) * scene.renderExtent.x * 0.5f,
            (end.y - start.y) * scene.renderExtent.y * 0.5f,
        };
        const float distance = length(pixels);
        const bool marker = link.style == Style::Stop;
        if (distance < 1.0f && !marker) {
            continue;
        }
        const Vec2 along = marker ? Vec2 { 1.0f, 0.0f } : pixels / distance;
        const bool dots = link.style == Style::Dots;
        const float halfWidth = dots ? dotRadius + dotBorder + 1.0f : 8.0f;
        // Fitted to the segment, so that it ends on a dot too.
        const float spacing =
            distance / std::max(1.0f, std::round(distance / (dots ? 12.0f : 48.0f)));
        // The quad reaches past both ends, so that whole dots can sit there.
        const Vec2 reach {
            2.0f * halfWidth / scene.renderExtent.x, 2.0f * halfWidth / scene.renderExtent.y };
        const Vec3 cap { along.x * reach.x, along.y * reach.y, 0.0f };
        const Vec3 side { -along.y * reach.x, along.x * reach.y, 0.0f };
        countQuad();
        run.add(writeDrawInstance({
            .vertices = quadVertices({
                start - cap - side, end + cap - side, end + cap + side, start - cap + side,
            }, clipSpaceQuad),
            .passData = {
                Vec4 { spacing, dotRadius, dotBorder, static_cast<float>(link.style) } },
            .color = link.color,
            .materialOptions = {
                -halfWidth, distance + 2.0f * halfWidth, 2.0f * halfWidth, distance },
        }));
    }
    run.flush();
}

bool SceneRecordingSession::outlineReady(const Tile& tile) const
{
    return tile.model.isCube() || models_.tileReadyForDraw(tile, frameIndex_);
}

void SceneRecordingSession::drawOutlineShape(
    const Tile& tile, float animationTimeSeconds, Vec4 options, Vec4 color)
{
    const uint32_t instance = writeDrawInstance({
        .vertices = IsoScenePreparer::modelWorldTransform(tile),
        .passData = { options, groundDebrisAnimationData(tile, animationTimeSeconds) },
        .color = color,
    });
    if (tile.model.isCube()) {
        constexpr uint32_t vertexCount = 36;
        bindPipeline(RenderPipeline::OutlineBox);
        vkCmdDraw(commandBuffer_, vertexCount, 1, 0, instance);
        ++stats_.drawCalls;
        stats_.visibleFaces += 6;
        countGeometry(vertexCount);
    } else {
        const VulkanModelResources::MeshView mesh = models_.meshForTile(tile, frameIndex_);
        bindPipeline(mesh.skinned ? RenderPipeline::OutlineSkinned : RenderPipeline::Outline);
        drawModel(mesh, instance);
    }
}

} // namespace sokoban
