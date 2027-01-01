#include "engine/render/SceneRecordingSession.hpp"

#include "engine/render/GroundDebris.hpp"
#include "engine/render/IsoScenePreparer.hpp"
#include "engine/render/SceneDrawLanes.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>
#include <tuple>
#include <utility>

namespace sokoban {
namespace {

// How the outline shaders draw a shape; see Outline.glsl.
enum class OutlineMode : uint8_t {
    // The whole shape pushed outward, to show round the one it belongs to.
    Hull = 0,
    BoxEdges = 1,
    SurfaceContour = 2,
    FacetedHull = 3,
    // The shape at one depth, as it is, narrower or wider.
    Silhouette = 4,
};

// `width` is in pixels of the view.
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

struct DepthRange {
    float nearest = 1.0f;
    float farthest = 0.0f;
};

// The depths of the nearest and the farthest corner, and zero for both when
// one is behind the camera.
[[nodiscard]] DepthRange depthRange(const Aabb& bounds, const Mat4& clipFromWorld)
{
    DepthRange range;
    for (const Vec3 corner : corners(bounds)) {
        const Vec4 clip = transform(clipFromWorld, toVec4(corner, 1.0f));
        if (clip.w <= 0.0f) {
            return { 0.0f, 0.0f };
        }
        range.nearest = std::min(range.nearest, clip.z / clip.w);
        range.farthest = std::max(range.farthest, clip.z / clip.w);
    }
    return range;
}

// Whether one stands on or in the other: a rock on a plate, a rider on an
// elevator. Neighbours that only touch do not.
[[nodiscard]] bool shareColumn(const Aabb& left, const Aabb& right)
{
    constexpr float margin = 0.1f;
    return left.minimum.x + margin < right.maximum.x && right.minimum.x + margin < left.maximum.x &&
        left.minimum.y + margin < right.maximum.y && right.minimum.y + margin < left.maximum.y &&
        left.minimum.z < right.maximum.z + margin && right.minimum.z < left.maximum.z + margin;
}

// Before the bounds of an occludable piece, whose corners are worked out here
// and not where the surfaces are, and then from layer to layer of its outline.
// A detached camera sees a whole level within a few hundred thousandths.
constexpr float occludedDepthBias = 0.00001f;
constexpr float occludedDepthStep = 0.000001f;

// Draws all of a piece at one depth; see Outline.glsl.
[[nodiscard]] Vec4 silhouetteOptions(
    const RenderFrameData::Tile& tile, float depth, bool shaded = false)
{
    // Pushed away from the middle, hard corners stay closed.
    const bool radial = tile.model.isCube() || tile.facetedInteractionOutline;
    return { depth, radial ? 1.0f : 0.0f, shaded ? 1.0f : 0.0f, 0.0f };
}

// What the pieces of one object have in common. Whatever moves has a name of
// its own; what is built into a cell has none.
[[nodiscard]] auto occludableObject(const RenderFrameData::Tile& tile)
{
    return std::tuple { tile.cell.z, tile.cell.y, tile.cell.x, tile.renderableId };
}

[[nodiscard]] const config::OccludedPieceStyle& occludedPieceStyle(const RenderFrameData& frame)
{
    return frame.occludedPieces == RenderFrameData::OccludedPieces::Highlighted
        ? config::occludedPieceHighlight : config::occludedPieceOutline;
}

[[nodiscard]] bool isPortalOpening(const PreparedIsoFace& face)
{
    return face.material == PreparedSurfaceMaterial::PortalEnergy;
}

[[nodiscard]] GpuDrawInstance portalOpening(const PreparedIsoFace& face, PortalDrawMode mode)
{
    return {
        .vertices = quadVertices(face.worldVertices, worldSpaceQuad),
        .passData = { Vec4 { shaderValue(mode), 0.0f, 0.0f, 0.0f } },
        .normalAndAmbientRed = toVec4(face.normal, 0.0f),
        // One face, from corner to corner, as drawFaces has it.
        .materialOptions = { 0.0f, 1.0f, 1.0f, 0.0f },
    };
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
        tile.color.w > 0.0f && tile.height > 0.0f && tile.ether <= 0.0f &&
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

bool SceneRecordingSession::showsOccludedPieces(const RenderFrameData& frame) const
{
    return frame.occludedPieces != RenderFrameData::OccludedPieces::Hidden &&
        frame.viewMode == RenderViewMode::Isometric3D && !configuration_.wireframeEnabled &&
        std::ranges::any_of(frame.tiles, hasInteractionOutline);
}

// Widths are given in pixels of the display.
float SceneRecordingSession::renderPixelsPerDisplayPixel() const
{
    return toVec2(swapchain_.renderExtent()).x /
        std::max(toVec2(swapchain_.displayExtent()).x, 1.0f);
}

// The outlines that write depth of their own, over a scene that is complete.
// A crystal has blended over it already, and the depth of its front masks the
// expanded back faces, so that the contour does not paint over the glass.
// Occluded pieces need the depth of everything that can stand before them.
// All of it goes into a copy: later effects sample the scene's own.
void SceneRecordingSession::recordLastOutlines(ScenePass pass)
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
    sampleCounts_.reset();
    if (showsOccludedPieces(pass.scene.frameData)) {
        collectOccludablePieces(pass);
        vkCmdPipelineBarrier2(commandBuffer_, &dependency);
        countHiddenSamples(pass);
    }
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
    const float width = config::interactionOutlineWidthPixels * renderPixelsPerDisplayPixel();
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

// A portal's opening is as good as solid from the front, but it is drawn with
// the translucent faces, which write no depth. What stands behind one is
// occluded all the same. The shader keeps the oval, and drops the back.
//
// An opening can be hidden itself, by a wall. Its line then goes round the
// hoop.
void SceneRecordingSession::drawPortalOpenings(const ScenePass& pass, PortalDrawMode mode)
{
    const PreparedRenderScene& scene = pass.scene.prepared;
    const bool depth = mode == PortalDrawMode::OpeningDepth;
    const config::OccludedPieceStyle& style = occludedPieceStyle(pass.scene.frameData);
    const float line = 0.5f * style.lineWidthPixels * renderPixelsPerDisplayPixel();
    const float border = line + style.borderWidthPixels * renderPixelsPerDisplayPixel();
    QuadRun run(*this);
    uint32_t portal = 0;
    for (const std::size_t index : scene.translucentFaceIndices) {
        const PreparedIsoFace& face = scene.isoFaces[index];
        if (!isPortalOpening(face)) {
            continue;
        }
        bindPipeline(RenderPipeline::PortalEnergy);
        setDrawState({
            .depthWrite = depth,
            .depthCompare = depth ? VK_COMPARE_OP_LESS_OR_EQUAL : VK_COMPARE_OP_GREATER,
        });
        countQuad();
        GpuDrawInstance instance = portalOpening(face, mode);
        instance.passData = {
            Vec4 { shaderValue(mode), line, border, 0.0f }, style.border, style.fill,
            occlusionRule(style, portal++),
        };
        instance.color = style.line;
        run.add(writeDrawInstance(instance));
    }
    run.flush();
}

// When an object shows, for OccludedObject.glsl. The portals come first.
Vec4 SceneRecordingSession::occlusionRule(
    const config::OccludedPieceStyle& style, uint32_t object) const
{
    return sampleCounts_
        ? Vec4 { static_cast<float>(*sampleCounts_ + 2 * object),
              style.shownFrom, style.shownInFull, 0.0f }
        : Vec4 {};
}

// The pieces that can be occluded, those of one object after each other.
void SceneRecordingSession::collectOccludablePieces(const ScenePass& pass)
{
    const RenderFrameData& frame = pass.scene.frameData;
    const PreparedRenderScene& scene = pass.scene.prepared;
    const Mat4 clipFromWorld = isoClipFromWorld(scene.isoLayout, scene.renderExtent);

    using Piece = Scratch::OccludablePiece;
    std::vector<Piece>& pieces = recorder_.scratch_->occludablePieces;
    clearAndReserveScratch(pieces, static_cast<std::size_t>(
        std::ranges::count_if(frame.tiles, hasInteractionOutline)));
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
        // The rock round a piece inside it is no nearer than the near side of
        // the piece's own box. It is nearer than the far side.
        const DepthRange range = depthRange(bounds, clipFromWorld);
        const float depth = tile.insideTerrain ? range.farthest : range.nearest;
        if (depth > occludedDepthBias + 2.0f * occludedDepthStep && depth < 1.0f) {
            pieces.push_back({ &tile, bounds, depth, depth });
        }
    }
    for (Piece& piece : pieces) {
        // Whoever stands on the rock does not bring out what is in it.
        if (piece.tile->insideTerrain) continue;
        for (const Piece& other : pieces) {
            // The parts of a gate or a turret are in one cell.
            if (other.ownDepth < piece.depth &&
                (piece.tile->cell == other.tile->cell || shareColumn(piece.bounds, other.bounds))) {
                piece.depth = other.ownDepth;
            }
        }
    }
    std::ranges::sort(pieces, {}, [](const Piece& piece) {
        return occludableObject(*piece.tile);
    });
    for (std::size_t index = 1; index < pieces.size(); ++index) {
        const Piece& previous = pieces[index - 1];
        pieces[index].object = previous.object +
            (occludableObject(*pieces[index].tile) != occludableObject(*previous.tile) ? 1U : 0U);
    }
}

template <typename Draw>
void SceneRecordingSession::countSamples(uint32_t query, Draw&& draw)
{
    vkCmdBeginQuery(
        commandBuffer_, occlusionQueries_.pool(), query, VK_QUERY_CONTROL_PRECISE_BIT);
    draw();
    vkCmdEndQuery(commandBuffer_, occlusionQueries_.pool(), query);
}

// Has the GPU count the samples of every object, those that something hides
// and then all of them, and write both into draw instances. The shaders of the
// next pass read them there and leave out what is in plain sight. So the
// outlines follow what this very frame shows, and the CPU never waits.
void SceneRecordingSession::countHiddenSamples(ScenePass pass)
{
    const RenderFrameData& frame = pass.scene.frameData;
    const PreparedRenderScene& scene = pass.scene.prepared;
    const std::vector<Scratch::OccludablePiece>& pieces = recorder_.scratch_->occludablePieces;
    const auto isPortal = [&](std::size_t index) {
        return isPortalOpening(scene.isoFaces[index]);
    };
    countedPortals_ = static_cast<uint32_t>(
        std::ranges::count_if(scene.translucentFaceIndices, isPortal));
    const uint32_t objects = countedPortals_ + (pieces.empty() ? 0 : pieces.back().object + 1);
    const uint32_t counts = 2 * objects;
    if (objects == 0 || occludedPieceStyle(frame).shownFrom <= 0.0f ||
        models_.availableDrawInstances() < counts) {
        return;
    }
    const std::optional<uint32_t> queries = occlusionQueries_.take(frameIndex_, counts);
    if (!queries) {
        return;
    }

    // One entry for each count, in a row. The first piece of an object is
    // drawn with them.
    constexpr std::array comparisons { VK_COMPARE_OP_GREATER, VK_COMPARE_OP_ALWAYS };
    const Vec2 view = toVec2(pass.area.extent);
    const auto writePiece = [&](const Scratch::OccludablePiece& piece) {
        return writeOutlineShape(*piece.tile, frame.effectAnimationTimeSeconds,
            outlineOptions(view, 0.0f, OutlineMode::Silhouette), {},
            silhouetteOptions(*piece.tile, piece.depth - occludedDepthBias));
    };
    std::optional<uint32_t> first;
    const auto writeTwice = [&](auto&& write) {
        for (std::size_t copy = 0; copy < comparisons.size(); ++copy) {
            const uint32_t instance = write();
            first = first.value_or(instance);
        }
    };
    for (const std::size_t index : scene.translucentFaceIndices) {
        if (isPortal(index)) {
            writeTwice([&] {
                return writeDrawInstance(
                    portalOpening(scene.isoFaces[index], PortalDrawMode::OpeningShape));
            });
        }
    }
    for (std::size_t index = 0; index < pieces.size(); ++index) {
        if (index == 0 || pieces[index].object != pieces[index - 1].object) {
            writeTwice([&] { return writePiece(pieces[index]); });
        }
    }

    pass.counts = true;
    pass.continued = true;
    beginScenePass(pass);
    drawPortalOpenings(pass, PortalDrawMode::OpeningDepth);
    for (uint32_t which = 0; which < comparisons.size(); ++which) {
        const DrawState state { .depthWrite = false, .depthCompare = comparisons[which] };
        if (countedPortals_ > 0) {
            bindPipeline(RenderPipeline::PortalEnergy);
            setDrawState(state);
        }
        for (uint32_t portal = 0; portal < countedPortals_; ++portal) {
            const uint32_t entry = 2 * portal + which;
            countSamples(*queries + entry, [&] {
                QuadRun run(*this);
                countQuad();
                run.add(*first + entry);
                run.flush();
            });
        }
        DrawState solid = state;
        solid.cullMode = VK_CULL_MODE_BACK_BIT;
        solid.frontFace = VK_FRONT_FACE_CLOCKWISE;
        setDrawState(solid);
        for (std::size_t begin = 0; begin < pieces.size();) {
            const uint32_t object = pieces[begin].object;
            const uint32_t entry = 2 * (countedPortals_ + object) + which;
            countSamples(*queries + entry, [&] {
                drawOutlineShape(*pieces[begin].tile, *first + entry);
                for (++begin; begin < pieces.size() && pieces[begin].object == object; ++begin) {
                    drawOutlineShape(*pieces[begin].tile, writePiece(pieces[begin]));
                }
            });
        }
    }
    vkCmdEndRendering(commandBuffer_);

    // The entries have been read as draws before they are written, and the
    // depth of the openings stays for the pass after this one.
    const VkMemoryBarrier2 drawn {
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT |
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT |
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
            VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        .srcAccessMask = VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT |
            VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
            VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
        .dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT |
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
            VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
    };
    const VkMemoryBarrier2 counted {
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
        .srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
        .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .dstStageMask = VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT |
            VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
        .dstAccessMask = VK_ACCESS_2_SHADER_STORAGE_READ_BIT,
    };
    const auto wait = [&](const VkMemoryBarrier2& barrier) {
        const VkDependencyInfo dependency {
            .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
            .memoryBarrierCount = 1,
            .pMemoryBarriers = &barrier,
        };
        vkCmdPipelineBarrier2(commandBuffer_, &dependency);
    };
    constexpr VkDeviceSize entryBytes = sizeof(GpuDrawInstance);
    constexpr VkDeviceSize countOffset =
        offsetof(GpuDrawInstance, passData) + 3 * sizeof(Vec4);
    wait(drawn);
    vkCmdCopyQueryPoolResults(commandBuffer_, occlusionQueries_.pool(), *queries, counts,
        models_.drawInstanceBuffer().buffer, *first * entryBytes + countOffset, entryBytes,
        VK_QUERY_RESULT_WAIT_BIT);
    wait(counted);
    sampleCounts_ = first;
}

// Pieces that something stands in front of, seen through it.
//
// Each is drawn flat, at the depth of the near side of its bounds, so that a
// piece cannot occlude a part of itself, and only where the scene is nearer
// than that. The fill is narrower than the piece by the width of the line, and
// leaves its depth behind. The line is the shape of the piece itself, a hair
// nearer: that fails the test everywhere the fill passed it. The border is
// wider and nearer still. So the line lies on what is hidden, and none shows
// where a wall merely touches a piece. The nearest piece goes first: one that
// is further away then draws over it, and both lines are whole.
void SceneRecordingSession::drawOccludedPieces(const ScenePass& pass)
{
    const RenderFrameData& frame = pass.scene.frameData;
    const Vec2 view = toVec2(pass.area.extent);
    const float pixel = renderPixelsPerDisplayPixel();
    const config::OccludedPieceStyle& style = occludedPieceStyle(frame);

    using Piece = Scratch::OccludablePiece;
    std::vector<Piece>& pieces = recorder_.scratch_->occludablePieces;
    std::ranges::sort(pieces, {}, [](const Piece& piece) {
        return std::pair { piece.depth, piece.ownDepth };
    });
    setDrawState({
        .cullMode = VK_CULL_MODE_BACK_BIT,
        .frontFace = VK_FRONT_FACE_CLOCKWISE,
        .depthCompare = VK_COMPARE_OP_GREATER,
    });
    for (const Piece& piece : pieces) {
        const Vec4 occlusion = occlusionRule(style, countedPortals_ + piece.object);
        const auto draw = [&](Vec4 color, float widthPixels, float steps) {
            if (color.w <= 0.0f) {
                return;
            }
            drawOutlineShape(*piece.tile, frame.effectAnimationTimeSeconds,
                outlineOptions(view, widthPixels * pixel, OutlineMode::Silhouette), color,
                silhouetteOptions(*piece.tile,
                    piece.depth - occludedDepthBias - steps * occludedDepthStep, style.shaded),
                occlusion);
        };
        draw(style.fill, -style.lineWidthPixels, 0.0f);
        draw(style.line, 0.0f, 1.0f);
        draw(style.border, style.borderWidthPixels, 2.0f);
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

uint32_t SceneRecordingSession::writeOutlineShape(const Tile& tile, float animationTimeSeconds,
    Vec4 options, Vec4 color, Vec4 silhouette, Vec4 occlusion)
{
    return writeDrawInstance({
        .vertices = IsoScenePreparer::modelWorldTransform(tile),
        .passData = {
            options, groundDebrisAnimationData(tile, animationTimeSeconds), silhouette, occlusion },
        .color = color,
    });
}

void SceneRecordingSession::drawOutlineShape(const Tile& tile, float animationTimeSeconds,
    Vec4 options, Vec4 color, Vec4 silhouette, Vec4 occlusion)
{
    drawOutlineShape(tile, writeOutlineShape(
        tile, animationTimeSeconds, options, color, silhouette, occlusion));
}

void SceneRecordingSession::drawOutlineShape(const Tile& tile, uint32_t instance)
{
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
