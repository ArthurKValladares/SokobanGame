#include "engine/render/IsoSceneParts.hpp"

#include "engine/GroundTileGeometry.hpp"
#include "engine/render/CameraConfig.hpp"
#include "engine/render/GroundDebris.hpp"
#include "engine/render/LightingConfig.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

// Where the camera and the sun stand for a frame, what they see, and how a
// point of the world reaches their pictures.
namespace sokoban {
namespace {

using isoScene::BoxCorners;

float aspectOf(Vec2 extent)
{
    return std::max(extent.x, 1.0f) / std::max(extent.y, 1.0f);
}

// The scalar half of a pair. isoClipFromView builds the same projection as a
// matrix, and IsoScenePreparer.hpp explains why both exist - briefly, this one
// can clamp view-space z where a matrix cannot, and the CPU still projects for
// picking and camera fitting.
//
// The two are algebraically identical but not bit-identical, and cannot be:
// this form multiplies by fitScale once at the end, while the matrix folds it
// into each coefficient, so the roundings differ. Measured over 200,000
// randomised camera states the difference is exactly zero at the median and
// 1.3e-4 relative at its worst, where the two terms of a component nearly
// cancel; it never reached 1e-3. IsoScenePreparerTests compares them after the
// perspective divide with an absolute tolerance of 5e-4, which is why that
// number is what it is.
//
// Change either side and that test is what tells you about the other.
Vec4 projectIsoPointToClip(const IsoRenderLayout& layout, Vec2 renderExtent, Vec3 point)
{
    const Vec3 relative = point - layout.cameraPosition;
    const float cameraX = dot(relative, layout.cameraRight);
    const float cameraY = dot(relative, layout.cameraUp);
    const float cameraZ = std::max(dot(relative, layout.cameraForward), 0.001f);
    const float nearDepth = std::max(layout.nearestDepth, 0.001f);
    const float farDepth = std::max(layout.farthestDepth, nearDepth + 0.001f);

    // Keep perspective division in the GPU. Reconstructing a model matrix
    // from points that have already been divided cannot preserve shared edges.
    return {
        layout.fitScale *
            (layout.focalLength * cameraX / aspectOf(renderExtent) - layout.projectedCenter.x * cameraZ),
        layout.fitScale * (layout.focalLength * cameraY - layout.projectedCenter.y * cameraZ),
        farDepth * (cameraZ - nearDepth) / (farDepth - nearDepth),
        cameraZ,
    };
}

Vec3 dividedByW(Vec4 clip)
{
    return { clip.x / clip.w, clip.y / clip.w, std::clamp(clip.z / clip.w, 0.0f, 1.0f) };
}

// The box of board the camera frames.
struct CameraExtent {
    Vec3 origin;
    Vec3 size;
};

CameraExtent scaledExtent(const RenderFrameData::CameraExtent& extent)
{
    const float width = static_cast<float>(extent.width) * extent.scale;
    const float height = static_cast<float>(extent.height) * extent.scale;
    return {
        .origin = {
            static_cast<float>(extent.originX) + (static_cast<float>(extent.width) - width) * 0.5f,
            static_cast<float>(extent.originY) + (static_cast<float>(extent.height) - height) * 0.5f,
            static_cast<float>(extent.originZ),
        },
        .size = { width, height, static_cast<float>(extent.depth) },
    };
}

// The frame's extent, panned by its offset and part-way to its transition
// target, or the whole board when the frame has no extent of its own.
CameraExtent framedExtent(const RenderFrameData& frame)
{
    CameraExtent extent = scaledExtent(frame.cameraExtent.value_or(RenderFrameData::CameraExtent {
        .width = frame.boardWidth, .height = frame.boardHeight, .depth = frame.boardDepth }));
    extent.origin.x += frame.cameraOffset.x;
    extent.origin.y += frame.cameraOffset.y;
    if (frame.cameraExtentTransitionTarget) {
        const CameraExtent target = scaledExtent(*frame.cameraExtentTransitionTarget);
        const float progress = std::clamp(frame.cameraExtentTransitionProgress, 0.0f, 1.0f);
        extent.origin = lerp(extent.origin, target.origin, progress);
        extent.size = lerp(extent.size, target.size, progress);
    }
    return extent;
}

float focalLengthFor(float verticalFovDegrees)
{
    return 1.0f / std::tan(degreesToRadians(verticalFovDegrees) * 0.5f);
}

// Where the free camera stands and looks.
IsoRenderLayout freeCameraPose(const RenderFrameData::CameraOverride& camera)
{
    const Vec3 forward = normalizeOr(camera.forward, Vec3 { 0.0f, 1.0f, 0.0f });
    const Vec3 referenceUp = std::abs(forward.z) > 0.999f
        ? Vec3 { 0.0f, 1.0f, 0.0f } : Vec3 { 0.0f, 0.0f, 1.0f };
    Vec3 right = normalizeOr(cross(referenceUp, forward), Vec3 { 1.0f, 0.0f, 0.0f });
    if (camera.right) {
        right = normalizeOr(*camera.right - forward * dot(*camera.right, forward), right);
    }
    return {
        .cameraPosition = camera.position,
        .cameraRight = right,
        .cameraUp = normalize(cross(forward, right)),
        .cameraForward = forward,
        .focalLength = focalLengthFor(std::clamp(camera.verticalFovDegrees, 1.0f, 179.0f)),
    };
}

// Where the board's camera stands to look at the middle of what it frames.
IsoRenderLayout boardCameraPose(const RenderFrameData& frame, const CameraExtent& extent)
{
    const float pitch = degreesToRadians(frame.cameraPitchDegrees.value_or(config::cameraPitchDegrees));
    const float yaw = degreesToRadians(frame.cameraYawDegrees.value_or(config::cameraYawDegrees));
    const Vec3 target {
        extent.origin.x + extent.size.x * 0.5f,
        extent.origin.y + extent.size.y * 0.5f,
        extent.origin.z + (std::max(extent.size.z, 1.0f) - 1.0f) * 0.5f,
    };
    const float distance = std::max(std::max(extent.size.x, extent.size.y), 1.0f) *
        config::cameraDistanceScale * std::max(frame.cameraDistanceMultiplier.value_or(1.0f), 0.01f);
    const float horizontalDistance = std::sin(pitch) * distance;
    const Vec3 position {
        target.x + std::sin(yaw) * horizontalDistance,
        target.y + std::cos(yaw) * horizontalDistance,
        target.z + std::cos(pitch) * distance,
    };
    const Vec3 forward = normalize(target - position);
    const Vec3 right = std::abs(horizontalDistance) > 0.0001f
        ? normalize(cross({ 0.0f, 0.0f, 1.0f }, forward))
        : Vec3 { std::cos(yaw), -std::sin(yaw), 0.0f };
    return {
        .cameraPosition = position,
        .cameraRight = right,
        .cameraUp = normalize(cross(forward, right)),
        .cameraForward = forward,
        .focalLength = focalLengthFor(config::cameraVerticalFovDegrees),
    };
}

IsoRenderLayout cameraPose(const RenderFrameData& frame, const CameraExtent& extent)
{
    return frame.cameraOverride ? freeCameraPose(*frame.cameraOverride) : boardCameraPose(frame, extent);
}

// The box the camera is fitted to whatever stands in it. An authored screen
// extent owns its framing, including during overworld pans. Relevant undersides
// may extend it by their exposed-side margin and depth; surrounding screens
// still contribute depth alone.
Aabb fittedBox(const RenderFrameData& frame, const CameraExtent& extent,
    std::span<const BoxCorners> tileCorners)
{
    const float left = extent.origin.x;
    const float nearY = extent.origin.y;
    const float right = left + extent.size.x;
    const float farY = nearY + extent.size.y;
    const float top = extent.origin.z + std::max(extent.size.z, 1.0f);
    Aabb box { extent.origin, { right, farY, top } };
    if (!frame.cameraExtent) return box;
    for (std::size_t index = 0; index < frame.tiles.size(); ++index) {
        const RenderFrameData::Tile& tile = frame.tiles[index];
        if (!(tile.groundModule || tile.groundBody) || !tile.groundModuleBottom || tile.isEditorPreview ||
            tile.isResizePreview || !tile.affectsCameraFit ||
            tile.position.x + tile.size.x <= left || tile.position.x >= right ||
            tile.position.y + tile.size.y <= nearY || tile.position.y >= farY ||
            tile.baseElevation < extent.origin.z || tile.baseElevation >= top) continue;
        const BoxCorners& corners = tileCorners[index];
        box.minimum.z = std::min(box.minimum.z, corners[0].z);
        if (tile.groundBody) continue;
        const uint8_t sides = tile.groundModuleSideMask;
        const float xMargin = (groundTileBottomOverhang + groundDebrisHorizontalAmplitude) * tile.size.x;
        const float yMargin = (groundTileBottomOverhang + groundDebrisHorizontalAmplitude) * tile.size.y;
        // A partially intersecting cell during a pan cannot pull the fit
        // past this small margin beyond the authored/interpolated extent.
        if (sides & groundWestSide) box.minimum.x = std::min(box.minimum.x, std::max(corners[0].x, left - xMargin));
        if (sides & groundEastSide) box.maximum.x = std::max(box.maximum.x, std::min(corners[1].x, right + xMargin));
        if (sides & groundNorthSide) box.minimum.y = std::min(box.minimum.y, std::max(corners[0].y, nearY - yMargin));
        if (sides & groundSouthSide) box.maximum.y = std::max(box.maximum.y, std::min(corners[2].y, farY + yMargin));
    }
    return box;
}

} // namespace

Mat4 isoClipFromView(const IsoRenderLayout& layout, Vec2 renderExtent)
{
    const float nearDepth = std::max(layout.nearestDepth, 0.001f);
    const float farDepth = std::max(layout.farthestDepth, nearDepth + 0.001f);
    return mat4PerspectiveOffCenter(
        layout.focalLength,
        aspectOf(renderExtent),
        nearDepth,
        farDepth,
        layout.projectedCenter,
        layout.fitScale);
}

Mat4 isoClipFromWorld(const IsoRenderLayout& layout, Vec2 renderExtent)
{
    return isoClipFromView(layout, renderExtent) *
        mat4View(
            layout.cameraPosition,
            layout.cameraRight,
            layout.cameraUp,
            layout.cameraForward);
}

Mat4 shadowClipFromWorld(const ShadowRenderLayout& layout)
{
    const float halfWidth = std::max(layout.halfWidth, 0.001f);
    const float halfHeight = std::max(layout.halfHeight, 0.001f);
    const float depthRange = std::max(
        layout.farthestDepth - layout.nearestDepth, 0.001f);
    // Note the depth row measures along lightForward from the world origin,
    // not from the layout's centre - that is what projectShadowPoint does, and
    // the difference is a constant offset that would silently shift every
    // shadow if it were "tidied up".
    const Mat4 result { {
        layout.lightRight.x / halfWidth,
        layout.lightUp.x / halfHeight,
        layout.lightForward.x / depthRange,
        0.0f,

        layout.lightRight.y / halfWidth,
        layout.lightUp.y / halfHeight,
        layout.lightForward.y / depthRange,
        0.0f,

        layout.lightRight.z / halfWidth,
        layout.lightUp.z / halfHeight,
        layout.lightForward.z / depthRange,
        0.0f,

        -dot(layout.center, layout.lightRight) / halfWidth,
        -dot(layout.center, layout.lightUp) / halfHeight,
        -layout.nearestDepth / depthRange,
        1.0f,
    } };
    return result;
}

FramedBoardArea framedBoardArea(const RenderFrameData& frameData)
{
    const CameraExtent extent = framedExtent(frameData);
    return { .minimum = xy(extent.origin), .maximum = xy(extent.origin + extent.size) };
}

Vec3 isoCameraPosition(const RenderFrameData& frameData)
{
    if (frameData.boardWidth == 0 || frameData.boardHeight == 0) return {};
    return cameraPose(frameData, framedExtent(frameData)).cameraPosition;
}

IsoRenderLayout isoRenderLayout(const RenderFrameData& frameData, Vec2 renderExtent)
{
    std::vector<BoxCorners> tileCorners(frameData.tiles.size());
    std::ranges::transform(frameData.tiles, tileCorners.begin(), isoTileCorners);
    return isoScene::isoLayoutFor(frameData, renderExtent, tileCorners);
}

IsoRenderLayout isoScene::isoLayoutFor(
    const RenderFrameData& frame, Vec2 renderExtent, std::span<const BoxCorners> tileCorners)
{
    if (frame.boardWidth == 0 || frame.boardHeight == 0) {
        return {};
    }
    const CameraExtent extent = framedExtent(frame);
    IsoRenderLayout layout = cameraPose(frame, extent);

    // The depth range and the on-screen fit are separate questions and must
    // stay separate. The fit is authored: an explicit cameraExtent decides
    // what the camera frames, and tiles outside it are deliberately excluded
    // so a decoration cannot zoom the board out. The depth range is not a
    // matter of taste - it has to cover everything that will actually be
    // drawn, because projectIsoPoint *clamps* z to [0, 1] rather than
    // clipping. Geometry past the far plane therefore does not disappear, it
    // lands on z = 1.0 exactly, along with every other such surface, and the
    // depth test can no longer tell those surfaces apart.
    float nearestDepth = std::numeric_limits<float>::max();
    float farthestDepth = std::numeric_limits<float>::lowest();
    Vec2 fitMinimum { nearestDepth, nearestDepth };
    Vec2 fitMaximum { farthestDepth, farthestDepth };
    const auto include = [&](std::span<const Vec3> points, bool fits) {
        for (const Vec3 point : points) {
            const float depth = cameraDepth(layout, point);
            nearestDepth = std::min(nearestDepth, depth);
            farthestDepth = std::max(farthestDepth, depth);
            if (!fits) continue;
            const Vec3 projected = IsoScenePreparer::projectIsoPoint(layout, renderExtent, point);
            fitMinimum = { std::min(fitMinimum.x, projected.x), std::min(fitMinimum.y, projected.y) };
            fitMaximum = { std::max(fitMaximum.x, projected.x), std::max(fitMaximum.y, projected.y) };
        }
    };
    const bool fitted = !frame.cameraOverride;
    include(corners(fittedBox(frame, extent, tileCorners)), fitted);
    // Every tile is walked for depth. Only the ones that own the framing are
    // also walked for the fit, and only when the fit is not authored.
    const bool fitToContent = fitted && !frame.cameraExtent;
    for (std::size_t index = 0; index < frame.tiles.size(); ++index) {
        const RenderFrameData::Tile& tile = frame.tiles[index];
        include(tileCorners[index], fitToContent &&
            !tile.isEditorPreview && !tile.isResizePreview && tile.affectsCameraFit);
    }
    for (const RenderFrameData::IsoFace& face : frame.isoFaces) {
        include(face.vertices, fitToContent && !face.isResizePreview);
    }

    if (frame.cameraOverride) {
        layout.nearestDepth = config::freeCameraNearDistance;
        layout.farthestDepth = std::max(
            std::max(farthestDepth, layout.nearestDepth) + config::cameraDepthPaddingTiles,
            layout.nearestDepth + 1.0f);
        return layout;
    }

    layout.projectedCenter = (fitMinimum + fitMaximum) * 0.5f;
    layout.fitScale = config::cameraFitScale *
        std::min(1.0f / std::max(fitMaximum.x - fitMinimum.x, 0.001f),
            1.0f / std::max(fitMaximum.y - fitMinimum.y, 0.001f));
    if (const auto& viewport = frame.viewportCamera) {
        layout.fitScale *= viewport->zoom;
        layout.projectedCenter = layout.projectedCenter - viewport->clipOffset * (1.0f / layout.fitScale);
    }
    layout.nearestDepth = nearestDepth - config::cameraDepthPaddingTiles;
    layout.farthestDepth = std::max(
        farthestDepth + config::cameraDepthPaddingTiles, layout.nearestDepth + 0.001f);
    return layout;
}

ShadowRenderLayout isoScene::shadowLayoutFor(
    const RenderFrameData& frame, std::span<const BoxCorners> tileCorners)
{
    const Vec3 lightForward = normalize(
        -normalizeOr(frame.lighting.sun.direction, Vec3 { 0.0f, 0.0f, 1.0f }));
    const Vec3 referenceUp = std::abs(lightForward.z) > 0.9f
        ? Vec3 { 0.0f, 1.0f, 0.0f }
        : Vec3 { 0.0f, 0.0f, 1.0f };
    const Vec3 lightRight = normalize(cross(referenceUp, lightForward));
    const Vec3 lightUp = normalize(cross(lightForward, lightRight));

    // Everything that can cast, in the light's own axes.
    Aabb bounds;
    const auto include = [&](std::span<const Vec3> points) {
        for (const Vec3 point : points) {
            bounds = expand(bounds,
                Vec3 { dot(point, lightRight), dot(point, lightUp), dot(point, lightForward) });
        }
    };
    for (std::size_t index = 0; index < frame.tiles.size(); ++index) {
        const RenderFrameData::Tile& tile = frame.tiles[index];
        if (!tile.isEditorPreview && !tile.isResizePreview) include(tileCorners[index]);
    }
    for (const RenderFrameData::IsoFace& face : frame.isoFaces) {
        if (!face.isResizePreview) include(face.vertices);
    }
    if (!bounds.valid()) bounds = { { -1.0f, -1.0f, -1.0f }, { 1.0f, 1.0f, 1.0f } };

    const float padding = config::shadowMapPadding;
    const Vec3 middle = center(bounds);
    const Vec3 size = bounds.maximum - bounds.minimum;
    return {
        .lightRight = lightRight,
        .lightUp = lightUp,
        .lightForward = lightForward,
        .center = lightRight * middle.x + lightUp * middle.y + lightForward * middle.z,
        .halfWidth = std::max(size.x * 0.5f + padding, 0.5f),
        .halfHeight = std::max(size.y * 0.5f + padding, 0.5f),
        .nearestDepth = bounds.minimum.z - padding,
        .farthestDepth = std::max(bounds.maximum.z + padding, bounds.minimum.z + 0.001f),
    };
}

BoxCorners isoScene::logicalTileCorners(
    const RenderFrameData::Tile& tile, std::optional<float> height)
{
    const float x = tile.position.x;
    const float y = tile.position.y;
    const float right = x + tile.size.x;
    const float farY = y + tile.size.y;
    const float base = tile.baseElevation;
    const float top = base + std::max(height.value_or(tile.height), 0.0f);
    return {
        Vec3 { x, y, base },
        Vec3 { right, y, base },
        Vec3 { right, farY, base },
        Vec3 { x, farY, base },
        Vec3 { x, y, top },
        Vec3 { right, y, top },
        Vec3 { right, farY, top },
        Vec3 { x, farY, top },
    };
}

std::array<Vec3, 8> isoTileCorners(const RenderFrameData::Tile& tile)
{
    if (tile.modelTransform) {
        const ModelTransformPoints transform = IsoScenePreparer::modelTransformPoints(tile);
        const Vec3 zAxis = transform.zPoint - transform.origin;
        const Vec3 across = transform.origin + (transform.xPoint - transform.origin) +
            (transform.yPoint - transform.origin);
        return {
            transform.origin,
            transform.xPoint,
            across,
            transform.yPoint,
            transform.zPoint,
            transform.xPoint + zAxis,
            across + zAxis,
            transform.yPoint + zAxis,
        };
    }

    BoxCorners result = isoScene::logicalTileCorners(tile);
    if (!tile.groundModuleBottom) return result;
    if (tile.groundModule) {
        // How far the rocks under a side reach past it. The mask is already
        // in world-cell orientation. The enclosing box covers the lower rocks
        // without changing the model transform or the logical faces used for
        // picking.
        const auto reach = [&](uint8_t side) {
            return ((tile.groundModuleSideMask & side) ? groundTileBottomOverhang : 0.0f) +
                groundDebrisHorizontalAmplitude;
        };
        const float left = tile.position.x - reach(groundWestSide) * tile.size.x;
        const float right = tile.position.x + tile.size.x + reach(groundEastSide) * tile.size.x;
        const float nearY = tile.position.y - reach(groundNorthSide) * tile.size.y;
        const float farY = tile.position.y + tile.size.y + reach(groundSouthSide) * tile.size.y;
        for (std::size_t corner = 0; corner < result.size(); ++corner) {
            result[corner].x = isoScene::cornerIsWest(corner) ? left : right;
            result[corner].y = isoScene::cornerIsNorth(corner) ? nearY : farY;
        }
        for (std::size_t corner = 0; corner < 4; ++corner) {
            result[corner].z -= (groundTileBottomDepth + groundDebrisVerticalAmplitude) *
                std::max(tile.height, 0.0f);
        }
    } else if (tile.groundBody) {
        for (std::size_t corner = 0; corner < 4; ++corner) result[corner].z -= groundBodyFringeDepth;
    }
    return result;
}

std::optional<Vec3> isoScene::worldPointOnIsoPlane(
    const IsoRenderLayout& layout, Vec2 renderExtent, Vec2 clip, float planeHeight)
{
    const float inverseFitScale = 1.0f / std::max(layout.fitScale, 0.0001f);
    const float inverseFocalLength = 1.0f / std::max(layout.focalLength, 0.0001f);
    const float cameraXOverDepth = aspectOf(renderExtent) *
        (clip.x * inverseFitScale + layout.projectedCenter.x) * inverseFocalLength;
    const float cameraYOverDepth =
        (clip.y * inverseFitScale + layout.projectedCenter.y) * inverseFocalLength;
    const Vec3 rayDirection = layout.cameraForward +
        layout.cameraRight * cameraXOverDepth + layout.cameraUp * cameraYOverDepth;
    if (std::abs(rayDirection.z) <= 0.0001f) return std::nullopt;
    const float depth = (planeHeight - layout.cameraPosition.z) / rayDirection.z;
    if (!(depth > 0.0f)) return std::nullopt;
    return layout.cameraPosition + rayDirection * depth;
}

isoScene::PlaneHits isoScene::visiblePlaneHits(
    const IsoRenderLayout& layout, Vec2 renderExtent, float planeHeight)
{
    constexpr float overscan = 1.02f;
    constexpr float lowest = std::numeric_limits<float>::lowest();
    constexpr float highest = std::numeric_limits<float>::max();
    PlaneHits hits { .area = { .minimum = { highest, highest }, .maximum = { lowest, lowest } } };
    for (const GridPosition corner : cornerOffsets) {
        const auto point = worldPointOnIsoPlane(layout, renderExtent, toVec2(corner) * overscan, planeHeight);
        if (!point) continue;
        hits.area.minimum = { std::min(hits.area.minimum.x, point->x), std::min(hits.area.minimum.y, point->y) };
        hits.area.maximum = { std::max(hits.area.maximum.x, point->x), std::max(hits.area.maximum.y, point->y) };
        ++hits.count;
    }
    return hits;
}

std::optional<FramedBoardArea> visiblePlaneArea(
    const IsoRenderLayout& layout, Vec2 renderExtent, float planeHeight)
{
    const isoScene::PlaneHits hits = isoScene::visiblePlaneHits(layout, renderExtent, planeHeight);
    return hits.count == 4 ? std::optional { hits.area } : std::nullopt;
}

Vec3 IsoScenePreparer::projectIsoPoint(
    const IsoRenderLayout& layout, Vec2 renderExtent, Vec3 point)
{
    return dividedByW(projectIsoPointToClip(layout, renderExtent, point));
}

ModelTransformPoints IsoScenePreparer::modelTransformPoints(const RenderFrameData::Tile& tile)
{
    if (tile.modelTransform) {
        const RenderFrameData::ModelTransform& authored = *tile.modelTransform;
        const EulerRotation rotation(authored.rotationRadians);
        const Vec3 xAxis = rotation({ authored.scale.x, 0.0f, 0.0f });
        const Vec3 yAxis = rotation({ 0.0f, authored.scale.y, 0.0f });
        const Vec3 zAxis = rotation({ 0.0f, 0.0f, authored.scale.z });
        const Vec3 origin = authored.translation -
            (xAxis * authored.pivot.x + yAxis * authored.pivot.y + zAxis * authored.pivot.z);
        return {
            .origin = origin,
            .xPoint = origin + xAxis,
            .yPoint = origin + yAxis,
            .zPoint = origin + zAxis,
        };
    }

    // The model's own axes start at the corner its quarter turns bring round
    // and run along the two edges that meet there.
    const float z = tile.baseElevation;
    const std::array<Vec3, 4> around {
        Vec3 { tile.position.x, tile.position.y, z },
        Vec3 { tile.position.x + tile.size.x, tile.position.y, z },
        Vec3 { tile.position.x + tile.size.x, tile.position.y + tile.size.y, z },
        Vec3 { tile.position.x, tile.position.y + tile.size.y, z },
    };
    const uint32_t turns = tile.modelRotationQuarterTurns % 4;
    ModelTransformPoints result {
        .origin = around[turns],
        .xPoint = around[(turns + 1) % 4],
        .yPoint = around[(turns + 3) % 4],
    };
    if (std::abs(tile.modelRotationOffsetRadians) > 0.0001f) {
        const Vec2 middle = tile.position + tile.size * 0.5f;
        const float cosine = std::cos(tile.modelRotationOffsetRadians);
        const float sine = std::sin(tile.modelRotationOffsetRadians);
        for (Vec3* point : { &result.origin, &result.xPoint, &result.yPoint }) {
            const Vec2 offset = xy(*point) - middle;
            point->x = middle.x + cosine * offset.x - sine * offset.y;
            point->y = middle.y + sine * offset.x + cosine * offset.y;
        }
    }
    result.zPoint = { result.origin.x, result.origin.y, z + std::max(tile.height, 0.0f) };
    return result;
}

std::array<Vec4, 4> IsoScenePreparer::modelWorldTransform(const RenderFrameData::Tile& tile)
{
    const ModelTransformPoints points = modelTransformPoints(tile);
    return {
        toVec4(points.xPoint - points.origin, 0.0f),
        toVec4(points.yPoint - points.origin, 0.0f),
        toVec4(points.zPoint - points.origin, 0.0f),
        toVec4(points.origin, 1.0f),
    };
}

std::array<Vec4, 4> IsoScenePreparer::modelClipTransform(
    const IsoRenderLayout& layout, Vec2 renderExtent, const RenderFrameData::Tile& tile)
{
    const ModelTransformPoints points = modelTransformPoints(tile);
    const Vec4 origin = projectIsoPointToClip(layout, renderExtent, points.origin);
    return {
        projectIsoPointToClip(layout, renderExtent, points.xPoint) - origin,
        projectIsoPointToClip(layout, renderExtent, points.yPoint) - origin,
        projectIsoPointToClip(layout, renderExtent, points.zPoint) - origin,
        origin,
    };
}

Vec4 IsoScenePreparer::projectShadowPoint(const ShadowRenderLayout& layout, Vec3 point)
{
    const Vec3 relative = point - layout.center;
    const float depthRange = std::max(layout.farthestDepth - layout.nearestDepth, 0.001f);
    return {
        dot(relative, layout.lightRight) / std::max(layout.halfWidth, 0.001f),
        dot(relative, layout.lightUp) / std::max(layout.halfHeight, 0.001f),
        std::clamp((dot(point, layout.lightForward) - layout.nearestDepth) / depthRange, 0.0f, 1.0f),
        1.0f,
    };
}

IsoScenePreparer::ProjectedFace IsoScenePreparer::projectFace(
    const PreparedRenderScene& scene, const std::array<Vec3, 4>& vertices)
{
    ProjectedFace projected;
    for (std::size_t corner = 0; corner < vertices.size(); ++corner) {
        const Vec4 clip = projectIsoPointToClip(scene.isoLayout, scene.renderExtent, vertices[corner]);
        projected.corners[corner] = dividedByW(clip);
        projected.clipW[corner] = clip.w;
    }
    return projected;
}

} // namespace sokoban
