#include "engine/render/VulkanRenderer.hpp"

#include "engine/render/VulkanResourceUtils.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <span>
#include <utility>

// Where things are on the screen: what a prepared frame has under a pointer,
// and where a point of its world was drawn.
namespace sokoban {
namespace {

// Orientation of the turn origin->first->second. Named apart from the shared
// cross2D because it takes three points rather than two vectors.
float turn(Vec2 origin, Vec2 first, Vec2 second)
{
    return cross2D(first - origin, second - origin);
}

bool pointInConvexHull(std::array<Vec2, 8> points, Vec2 point)
{
    std::ranges::sort(points, {}, [](Vec2 value) {
        return std::pair { value.x, value.y };
    });
    std::array<Vec2, 16> hull {};
    std::size_t count = 0;
    for (Vec2 candidate : points) {
        while (count >= 2 &&
               turn(hull[count - 2], hull[count - 1], candidate) <= 0.0f) {
            --count;
        }
        hull[count++] = candidate;
    }
    const std::size_t lowerCount = count;
    for (std::size_t index = points.size() - 1; index-- > 0;) {
        const Vec2 candidate = points[index];
        while (count > lowerCount &&
               turn(hull[count - 2], hull[count - 1], candidate) <= 0.0f) {
            --count;
        }
        hull[count++] = candidate;
    }
    if (count < 4) {
        return false;
    }
    --count;
    constexpr float edgeTolerancePixels = 1.5f;
    for (std::size_t index = 0; index < count; ++index) {
        if (turn(hull[index], hull[(index + 1) % count], point) <
            -edgeTolerancePixels) {
            return false;
        }
    }
    return true;
}

// A box in a tile's own space, as the tile's transform and the frame's camera
// put it on a target of `extent` pixels.
struct ProjectedBox {
    std::array<Vec2, 8> corners {};
    Vec2 minimum;
    Vec2 maximum;
    float depth = 0.0f;

    ProjectedBox(const PreparedRenderScene& scene, const RenderFrameData::Tile& tile,
        const Aabb& box, Vec2 extent)
    {
        constexpr float limit = std::numeric_limits<float>::max();
        minimum = { limit, limit };
        maximum = { -limit, -limit };
        const ModelTransformPoints transform = IsoScenePreparer::modelTransformPoints(tile);
        const std::array<Vec3, 8> local = sokoban::corners(box);
        for (std::size_t corner = 0; corner < corners.size(); ++corner) {
            const Vec3 clip = IsoScenePreparer::projectIsoPoint(
                scene.isoLayout, scene.renderExtent, transform.place(local[corner]));
            const Vec2 pixel = clipToPixels(clip, extent);
            corners[corner] = pixel;
            minimum = { std::min(minimum.x, pixel.x), std::min(minimum.y, pixel.y) };
            maximum = { std::max(maximum.x, pixel.x), std::max(maximum.y, pixel.y) };
            depth += clip.z / static_cast<float>(corners.size());
        }
    }

    [[nodiscard]] bool contains(Vec2 point) const
    {
        constexpr float paddingPixels = 3.0f;
        return point.x >= minimum.x - paddingPixels && point.y >= minimum.y - paddingPixels &&
            point.x <= maximum.x + paddingPixels && point.y <= maximum.y + paddingPixels &&
            pointInConvexHull(corners, point);
    }
};

constexpr Aabb unitBox { Vec3 { 0.0f, 0.0f, 0.0f }, Vec3 { 1.0f, 1.0f, 1.0f } };

} // namespace

void VulkanRenderer::setGameViewportDisplay(std::optional<GameViewportDisplay> display)
{
    if (display && (display->size.x <= 0.0f || display->size.y <= 0.0f)) {
        display.reset();
    }
    gameViewportDisplay_ = display;
}

bool VulkanRenderer::hasGameViewportDisplay() const
{
    return gameViewportDisplay_.has_value();
}

Vec2 VulkanRenderer::mapPointerToGameViewport(Vec2 pointer, Vec2 gameUiExtent) const
{
    if (!gameViewportDisplay_) {
        return pointer;
    }
    const GameViewportDisplay& display = *gameViewportDisplay_;
    const Vec2 local = pointer - display.position;
    if (local.x < 0.0f || local.y < 0.0f ||
        local.x > display.size.x || local.y > display.size.y) {
        return { -1.0f, -1.0f };
    }
    return {
        local.x * gameUiExtent.x / display.size.x,
        local.y * gameUiExtent.y / display.size.y,
    };
}

std::optional<VulkanRenderer::PickPoint> VulkanRenderer::pickPointFor(
    const PreparedFrameScratch& prepared, Vec2 pixel, const std::optional<UiRect>& viewport) const
{
    if (prepared.frameData.viewMode != RenderViewMode::Isometric3D) {
        return std::nullopt;
    }
    if (viewport) {
        const Vec2 local = pixel - viewport->position;
        const bool inside = local.x >= 0.0f && local.y >= 0.0f &&
            local.x < viewport->size.x && local.y < viewport->size.y;
        return inside ? std::optional { PickPoint { local, viewport->size } } : std::nullopt;
    }
    const Vec2 extent = toVec2(activeResources_.swapchain->extent());
    if (extent.x == 0.0f || extent.y == 0.0f) {
        return std::nullopt;
    }
    // Negative means the pointer is outside the game viewport - in the debug
    // UI's chrome, say - which is not a miss but a question that does not
    // apply.
    const Vec2 mapped = mapPointerToGameViewport(pixel, extent);
    if (mapped.x < 0.0f || mapped.y < 0.0f) {
        return std::nullopt;
    }
    return PickPoint { mapped, extent };
}

std::optional<GridPosition3> VulkanRenderer::pickIsoGridCell(
    const PreparedFrame& frame, Vec2 pixel, std::optional<UiRect> viewport) const
{
    const PreparedFrameScratch& prepared = resolvePreparedFrame(frame);
    const RenderFrameData& data = prepared.frameData;
    const auto point = pickPointFor(prepared, pixel, viewport);
    if (!point || data.boardWidth == 0 || data.boardHeight == 0) {
        return std::nullopt;
    }
    return IsoScenePreparer::pickGridCell(prepared.scene, point->position, point->extent,
        data.boardWidth, data.boardHeight, data.gridPickBorder);
}

std::optional<GridPosition3> VulkanRenderer::pickIsoGridCellOnPlane(
    const PreparedFrame& frame, Vec2 pixel, UiRect viewport, int layer) const
{
    const PreparedFrameScratch& prepared = resolvePreparedFrame(frame);
    const auto point = pickPointFor(prepared, pixel, viewport);
    if (!point) {
        return std::nullopt;
    }
    return IsoScenePreparer::pickGridCellOnPlane(
        prepared.scene, point->position, point->extent, layer);
}

std::optional<GridPosition3> VulkanRenderer::pickIsoPortalCell(
    const PreparedFrame& frame, Vec2 pixel, UiRect viewport) const
{
    const PreparedFrameScratch& prepared = resolvePreparedFrame(frame);
    const RenderFrameData& data = prepared.frameData;
    const auto point = pickPointFor(prepared, pixel, viewport);
    if (!point) {
        return std::nullopt;
    }
    return IsoScenePreparer::pickPortalCell(prepared.scene, point->position, point->extent,
        data.boardWidth, data.boardHeight, data.gridPickBorder);
}

std::optional<Vec3> VulkanRenderer::pickIsoGroundPoint(
    const PreparedFrame& frame, Vec2 pixel, std::optional<UiRect> viewport) const
{
    const PreparedFrameScratch& prepared = resolvePreparedFrame(frame);
    const auto point = pickPointFor(prepared, pixel, viewport);
    if (!point) {
        return std::nullopt;
    }
    return IsoScenePreparer::pickGroundPoint(prepared.scene, point->position, point->extent);
}

std::optional<std::size_t> VulkanRenderer::pickDecoration(
    const PreparedFrame& frame, Vec2 pixel, std::optional<UiRect> viewport) const
{
    const PreparedFrameScratch& prepared = resolvePreparedFrame(frame);
    const auto point = pickPointFor(prepared, pixel, viewport);
    if (!point) {
        return std::nullopt;
    }
    std::optional<std::size_t> nearest;
    float nearestDepth = std::numeric_limits<float>::max();
    for (const RenderFrameData::Tile& tile : prepared.frameData.tiles) {
        if (!tile.editorDecorationIndex || tile.model.isCube()) {
            continue;
        }
        const Aabb meshBounds = modelResources_.boundsForModel(tile.model);
        const ProjectedBox box(prepared.scene, tile,
            meshBounds.valid() ? meshBounds : unitBox, point->extent);
        if (box.depth < nearestDepth && box.contains(point->position)) {
            nearestDepth = box.depth;
            nearest = static_cast<std::size_t>(*tile.editorDecorationIndex);
        }
    }
    return nearest;
}

std::optional<Vec2> VulkanRenderer::projectToPixels(
    const PreparedFrame& frame, Vec3 worldPoint) const
{
    const UiRect viewport = gameViewportDisplay_
        ? UiRect { gameViewportDisplay_->position, gameViewportDisplay_->size }
        : UiRect { {}, toVec2(activeResources_.swapchain->extent()) };
    return projectToPixels(frame, worldPoint, viewport);
}

std::optional<Vec2> VulkanRenderer::projectToPixels(
    const PreparedFrame& frame, Vec3 worldPoint, UiRect viewport) const
{
    const PreparedFrameScratch& prepared = resolvePreparedFrame(frame);
    if (prepared.frameData.viewMode != RenderViewMode::Isometric3D ||
        viewport.size.x <= 0.0f || viewport.size.y <= 0.0f) {
        return std::nullopt;
    }
    const Vec3 clip = IsoScenePreparer::projectIsoPoint(
        prepared.scene.isoLayout, prepared.scene.renderExtent, worldPoint);
    return viewport.position + clipToPixels(clip, viewport.size);
}

namespace {

// Pixel bounds of the first tile that `isActor` accepts.
template <typename Predicate>
std::optional<UiRect> actorBounds(
    const RenderFrameData& frameData, const PreparedRenderScene& scene, Vec2 extent, Predicate isActor)
{
    // SelectorPrompt is part of UiDrawData, which is composited into the
    // game image before that image is displayed in the Debug viewport.
    // Its coordinates therefore belong to the game UI's full output
    // extent. Mapping them to gameViewportDisplay_ here would apply the
    // viewport translation and scale twice and make the prompt drift as
    // the player moves across the board.
    if (frameData.viewMode != RenderViewMode::Isometric3D ||
        extent.x == 0.0f || extent.y == 0.0f) {
        return std::nullopt;
    }
    const std::span<const RenderFrameData::Tile> tiles = frameData.tiles;
    const auto actor = std::ranges::find_if(tiles, isActor);
    if (actor == tiles.end()) {
        return std::nullopt;
    }
    // The actor's retained unit transform, not its mesh bounds - see the
    // handoff note about model-backed tiles failing open here.
    const ProjectedBox box(scene, *actor, unitBox, extent);
    return UiRect { .position = box.minimum, .size = box.maximum - box.minimum };
}

} // namespace

std::optional<UiRect> VulkanRenderer::primaryPlayerBoundsToPixels(
    const PreparedFrame& frame) const
{
    const PreparedFrameScratch& prepared = resolvePreparedFrame(frame);
    return actorBounds(prepared.frameData, prepared.scene,
        toVec2(activeResources_.swapchain->extent()), &RenderFrameData::Tile::isPrimaryPlayer);
}

std::optional<UiRect> VulkanRenderer::heroBoundsToPixels(
    const PreparedFrame& frame, EntityId hero) const
{
    const PreparedFrameScratch& prepared = resolvePreparedFrame(frame);
    return actorBounds(prepared.frameData, prepared.scene,
        toVec2(activeResources_.swapchain->extent()), [hero](const RenderFrameData::Tile& tile) {
            // Effects that go with a hero can carry its id as well.
            return tile.renderableId == hero && tile.animationInstanceId == hero && tile.interactionOutline;
        });
}

} // namespace sokoban
