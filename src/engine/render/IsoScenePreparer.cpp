#include "engine/render/IsoScenePreparer.hpp"

#include "engine/Profiler.hpp"
#include "engine/TaskSystem.hpp"

#include "engine/BoardLayout.hpp"
#include "engine/CliffWallGeometry.hpp"
#include "engine/GroundTileGeometry.hpp"
#include "engine/render/CameraConfig.hpp"
#include "engine/render/LightingConfig.hpp"
#include "engine/render/GroundRimSurface.hpp"
#include "engine/render/GroundChunkGeometry.hpp"
#include "engine/render/GroundDebris.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <ranges>
#include <tuple>

namespace sokoban {
namespace {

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
Vec4 projectIsoPointToClip(
    const IsoRenderLayout& layout,
    Vec2 renderExtent,
    Vec3 point)
{
    const Vec3 relative = subtract(point, layout.cameraPosition);
    const float cameraX = dot(relative, layout.cameraRight);
    const float cameraY = dot(relative, layout.cameraUp);
    const float cameraZ =
        std::max(dot(relative, layout.cameraForward), 0.001f);
    const float aspect =
        std::max(renderExtent.x, 1.0f) /
        std::max(renderExtent.y, 1.0f);
    const float nearDepth = std::max(layout.nearestDepth, 0.001f);
    const float farDepth =
        std::max(layout.farthestDepth, nearDepth + 0.001f);
    const float depthRange = farDepth - nearDepth;

    // Keep perspective division in the GPU. Reconstructing a model matrix
    // from points that have already been divided cannot preserve shared edges.
    return {
        layout.fitScale *
            (layout.focalLength * cameraX / aspect -
                layout.projectedCenter.x * cameraZ),
        layout.fitScale *
            (layout.focalLength * cameraY -
                layout.projectedCenter.y * cameraZ),
        farDepth * (cameraZ - nearDepth) / depthRange,
        cameraZ,
    };
}

} // namespace

Mat4 isoClipFromView(const IsoRenderLayout& layout, Vec2 renderExtent)
{
    const float aspect =
        std::max(renderExtent.x, 1.0f) / std::max(renderExtent.y, 1.0f);
    const float nearDepth = std::max(layout.nearestDepth, 0.001f);
    const float farDepth = std::max(layout.farthestDepth, nearDepth + 0.001f);
    return mat4PerspectiveOffCenter(
        layout.focalLength,
        aspect,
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

namespace {

struct CameraFootprint {
    float originX;
    float originY;
    float width;
    float height;
};

CameraFootprint cameraFootprint(const RenderFrameData::CameraExtent& extent)
{
    const float width = static_cast<float>(extent.width) * extent.scale;
    const float height = static_cast<float>(extent.height) * extent.scale;
    return {
        .originX = static_cast<float>(extent.originX) +
            (static_cast<float>(extent.width) - width) * 0.5f,
        .originY = static_cast<float>(extent.originY) +
            (static_cast<float>(extent.height) - height) * 0.5f,
        .width = width,
        .height = height,
    };
}

} // namespace

FramedBoardArea framedBoardArea(const RenderFrameData& frameData)
{
    // The same extent, offset and interpolation calculateIsoLayout applies
    // before it fits the camera. Keep the two in step.
    const RenderFrameData::CameraExtent extent =
        frameData.cameraExtent.value_or(RenderFrameData::CameraExtent {
            .width = frameData.boardWidth,
            .height = frameData.boardHeight,
            .depth = frameData.boardDepth,
        });
    const CameraFootprint footprint = cameraFootprint(extent);
    float originX = footprint.originX + frameData.cameraOffset.x;
    float originY = footprint.originY + frameData.cameraOffset.y;
    float width = footprint.width;
    float height = footprint.height;
    if (frameData.cameraExtentTransitionTarget) {
        const CameraFootprint target =
            cameraFootprint(*frameData.cameraExtentTransitionTarget);
        const float progress = std::clamp(
            frameData.cameraExtentTransitionProgress, 0.0f, 1.0f);
        const auto interpolate = [progress](float from, float to) {
            return from + (to - from) * progress;
        };
        originX = interpolate(originX, target.originX);
        originY = interpolate(originY, target.originY);
        width = interpolate(width, target.width);
        height = interpolate(height, target.height);
    }
    return {
        .minimum = { originX, originY },
        .maximum = { originX + width, originY + height },
    };
}

namespace {

std::array<Vec3, 8> logicalTileCorners(const RenderFrameData::Tile& tile,
    std::optional<float> heightOverride = std::nullopt)
{
    const float x = tile.position.x;
    const float y = tile.position.y;
    const float width = tile.size.x;
    const float depth = tile.size.y;
    const float base = tile.baseElevation;
    const float top = base + std::max(heightOverride.value_or(tile.height), 0.0f);
    return {
        Vec3 { x, y, base },
        Vec3 { x + width, y, base },
        Vec3 { x + width, y + depth, base },
        Vec3 { x, y + depth, base },
        Vec3 { x, y, top },
        Vec3 { x + width, y, top },
        Vec3 { x + width, y + depth, top },
        Vec3 { x, y + depth, top },
    };
}

std::array<Vec3, 8> tileCorners(const RenderFrameData::Tile& tile)
{
    if (tile.modelTransform) {
        const ModelTransformPoints transform =
            IsoScenePreparer::modelTransformPoints(tile);
        const Vec3 xAxis = subtract(transform.xPoint, transform.origin);
        const Vec3 yAxis = subtract(transform.yPoint, transform.origin);
        const Vec3 zAxis = subtract(transform.zPoint, transform.origin);
        const Vec3 xy = add(add(transform.origin, xAxis), yAxis);
        return {
            transform.origin,
            transform.xPoint,
            xy,
            transform.yPoint,
            transform.zPoint,
            add(transform.xPoint, zAxis),
            add(xy, zAxis),
            add(transform.yPoint, zAxis),
        };
    }

    auto result = logicalTileCorners(tile);
    if (tile.groundModule && tile.groundModuleBottom) {
        const uint8_t sides = tile.groundModuleSideMask;
        const float left = tile.position.x -
            (((sides & groundWestSide) ? groundTileBottomOverhang : 0.0f) +
                groundDebrisHorizontalAmplitude) * tile.size.x;
        const float right = tile.position.x + tile.size.x +
            (((sides & groundEastSide) ? groundTileBottomOverhang : 0.0f) +
                groundDebrisHorizontalAmplitude) * tile.size.x;
        const float nearY = tile.position.y -
            (((sides & groundNorthSide) ? groundTileBottomOverhang : 0.0f) +
                groundDebrisHorizontalAmplitude) * tile.size.y;
        const float farY = tile.position.y + tile.size.y +
            (((sides & groundSouthSide) ? groundTileBottomOverhang : 0.0f) +
                groundDebrisHorizontalAmplitude) * tile.size.y;
        // The mask is already in world-cell orientation. The enclosing box
        // covers the lower rocks without changing the model transform or
        // the logical faces used for picking.
        for (std::size_t corner = 0; corner < result.size(); ++corner) {
            result[corner].x = corner % 4 == 0 || corner % 4 == 3 ? left : right;
            result[corner].y = corner % 4 < 2 ? nearY : farY;
        }
        for (std::size_t corner = 0; corner < 4; ++corner) {
            result[corner].z -= (groundTileBottomDepth + groundDebrisVerticalAmplitude) *
                std::max(tile.height, 0.0f);
        }
    } else if (tile.groundBody && tile.groundModuleBottom) {
        for (std::size_t corner = 0; corner < 4; ++corner) result[corner].z -= groundBodyFringeDepth;
    }
    return result;
}

// Where a body's shadow casters stand: behind its deepest recess, so that the
// rock never falls into the shadow of its own cell.
std::array<Vec3, 8> groundBodyShadowCorners(const RenderFrameData::Tile& tile)
{
    auto result = logicalTileCorners(tile);
    const float inset = tile.groundBodyCliff ? groundBodyCliffShadowInset : groundBodyShadowInset;
    for (std::size_t corner = 0; corner < result.size(); ++corner) {
        const bool west = corner % 4 == 0 || corner % 4 == 3;
        const bool north = corner % 4 < 2;
        if (tile.groundModuleSideMask & (west ? groundWestSide : groundEastSide)) {
            result[corner].x += west ? inset : -inset;
        }
        if (tile.groundModuleSideMask & (north ? groundNorthSide : groundSouthSide)) {
            result[corner].y += north ? inset : -inset;
        }
    }
    return result;
}

TileRenderLayout calculateTileLayout(
    const RenderFrameData& frameData,
    Vec2 renderExtent)
{
    const BoardPixelLayout pixelLayout = calculateBoardPixelLayout(
        renderExtent, frameData.boardWidth, frameData.boardHeight);
    const Vec2 safeExtent {
        std::max(renderExtent.x, 1.0f),
        std::max(renderExtent.y, 1.0f),
    };
    return {
        .boardBottomLeft = {
            -1.0f + 2.0f * pixelLayout.bottomLeft.x / safeExtent.x,
            1.0f - 2.0f * pixelLayout.bottomLeft.y / safeExtent.y,
        },
        .tileSize = {
            2.0f * pixelLayout.tileSize / safeExtent.x,
            2.0f * pixelLayout.tileSize / safeExtent.y,
        },
    };
}

IsoRenderLayout calculateIsoLayout(
    const RenderFrameData& frameData,
    Vec2 renderExtent)
{
    if (frameData.boardWidth == 0 || frameData.boardHeight == 0) {
        return {};
    }

    constexpr float radiansPerDegree =
        3.14159265358979323846f / 180.0f;
    const float pitch = frameData.cameraPitchDegrees.value_or(
        config::cameraPitchDegrees) * radiansPerDegree;
    const float yaw = frameData.cameraYawDegrees.value_or(
        config::cameraYawDegrees) * radiansPerDegree;
    const RenderFrameData::CameraExtent sourceCameraExtent =
        frameData.cameraExtent.value_or(RenderFrameData::CameraExtent {
            .width = frameData.boardWidth,
            .height = frameData.boardHeight,
            .depth = frameData.boardDepth,
        });
    // framedBoardArea derives this rectangle too. Keep the two in step.
    const CameraFootprint footprint = cameraFootprint(sourceCameraExtent);
    struct ContinuousCameraExtent {
        float originX = 0.0f;
        float originY = 0.0f;
        float originZ = 0.0f;
        float width = 1.0f;
        float height = 1.0f;
        float depth = 1.0f;
    } cameraExtent {
        footprint.originX + frameData.cameraOffset.x,
        footprint.originY + frameData.cameraOffset.y,
        static_cast<float>(sourceCameraExtent.originZ),
        footprint.width,
        footprint.height,
        static_cast<float>(sourceCameraExtent.depth),
    };
    if (frameData.cameraExtentTransitionTarget) {
        const RenderFrameData::CameraExtent& target =
            *frameData.cameraExtentTransitionTarget;
        const CameraFootprint targetFootprint = cameraFootprint(target);
        const float progress = std::clamp(
            frameData.cameraExtentTransitionProgress, 0.0f, 1.0f);
        const auto interpolate = [progress](float from, float to) {
            return from + (to - from) * progress;
        };
        cameraExtent.originX = interpolate(
            cameraExtent.originX, targetFootprint.originX);
        cameraExtent.originY = interpolate(
            cameraExtent.originY, targetFootprint.originY);
        cameraExtent.originZ = interpolate(
            cameraExtent.originZ, static_cast<float>(target.originZ));
        cameraExtent.width = interpolate(
            cameraExtent.width, targetFootprint.width);
        cameraExtent.height = interpolate(
            cameraExtent.height, targetFootprint.height);
        cameraExtent.depth = interpolate(
            cameraExtent.depth, static_cast<float>(target.depth));
    }
    const Vec3 target {
        cameraExtent.originX + cameraExtent.width * 0.5f,
        cameraExtent.originY + cameraExtent.height * 0.5f,
        cameraExtent.originZ +
            (std::max(cameraExtent.depth, 1.0f) - 1.0f) * 0.5f,
    };
    Vec3 cameraPosition;
    Vec3 cameraForward;
    Vec3 cameraRight;
    Vec3 cameraUp;
    float verticalFovDegrees = config::cameraVerticalFovDegrees;
    if (frameData.cameraOverride) {
        cameraPosition = frameData.cameraOverride->position;
        cameraForward = normalizeOr(
            frameData.cameraOverride->forward,
            Vec3 { 0.0f, 1.0f, 0.0f });
        const Vec3 referenceUp = std::abs(cameraForward.z) > 0.999f
            ? Vec3 { 0.0f, 1.0f, 0.0f }
            : Vec3 { 0.0f, 0.0f, 1.0f };
        cameraRight = normalizeOr(
            cross(referenceUp, cameraForward),
            Vec3 { 1.0f, 0.0f, 0.0f });
        if (const auto& right = frameData.cameraOverride->right) {
            cameraRight = normalizeOr(
                *right - cameraForward * dot(*right, cameraForward),
                cameraRight);
        }
        cameraUp = normalize(cross(cameraForward, cameraRight));
        verticalFovDegrees = std::clamp(
            frameData.cameraOverride->verticalFovDegrees,
            1.0f,
            179.0f);
    } else {
        const float cameraDistance = std::max(
            std::max(cameraExtent.width, cameraExtent.height),
            1.0f) * config::cameraDistanceScale *
            std::max(
                frameData.cameraDistanceMultiplier.value_or(1.0f),
                0.01f);
        const float horizontalDistance =
            std::sin(pitch) * cameraDistance;
        cameraPosition = {
            target.x + std::sin(yaw) * horizontalDistance,
            target.y + std::cos(yaw) * horizontalDistance,
            target.z + std::cos(pitch) * cameraDistance,
        };
        cameraForward = normalize(subtract(target, cameraPosition));
        cameraRight = std::abs(horizontalDistance) > 0.0001f
            ? normalize(cross({ 0.0f, 0.0f, 1.0f }, cameraForward))
            : Vec3 { std::cos(yaw), -std::sin(yaw), 0.0f };
        cameraUp = normalize(cross(cameraForward, cameraRight));
    }

    IsoRenderLayout layout {
        .cameraPosition = cameraPosition,
        .cameraRight = cameraRight,
        .cameraUp = cameraUp,
        .cameraForward = cameraForward,
        .focalLength = 1.0f / std::tan(
            verticalFovDegrees * radiansPerDegree * 0.5f),
    };

    Vec2 minPoint {
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max(),
    };
    Vec2 maxPoint {
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest(),
    };
    float nearestDepth = frameData.cameraOverride
        ? config::freeCameraNearDistance
        : std::numeric_limits<float>::max();
    float farthestDepth = frameData.cameraOverride
        ? config::freeCameraNearDistance
        : std::numeric_limits<float>::lowest();

    // The depth range and the on-screen fit are separate questions and must
    // stay separate. The fit is authored: an explicit cameraExtent decides
    // what the camera frames, and tiles outside it are deliberately excluded
    // so a decoration cannot zoom the board out. The depth range is not a
    // matter of taste - it has to cover everything that will actually be
    // drawn, because projectIsoPoint *clamps* z to [0, 1] rather than
    // clipping. Geometry past the far plane therefore does not disappear, it
    // lands on z = 1.0 exactly, along with every other such surface, and the
    // depth test can no longer tell those surfaces apart.
    auto includeDepth = [&](Vec3 worldPoint) {
        const float cameraDepth =
            dot(subtract(worldPoint, layout.cameraPosition),
                layout.cameraForward);
        if (frameData.cameraOverride) {
            if (cameraDepth > 0.0f) {
                farthestDepth = std::max(farthestDepth, cameraDepth);
            }
            return;
        }
        nearestDepth = std::min(nearestDepth, cameraDepth);
        farthestDepth = std::max(farthestDepth, cameraDepth);
    };
    auto includePoint = [&](Vec3 worldPoint) {
        const Vec3 projected =
            IsoScenePreparer::projectIsoPoint(
                layout, renderExtent, worldPoint);
        minPoint.x = std::min(minPoint.x, projected.x);
        minPoint.y = std::min(minPoint.y, projected.y);
        maxPoint.x = std::max(maxPoint.x, projected.x);
        maxPoint.y = std::max(maxPoint.y, projected.y);
        includeDepth(worldPoint);
    };

    const float left = cameraExtent.originX;
    const float nearY = cameraExtent.originY;
    const float right = left + cameraExtent.width;
    const float farY = nearY + cameraExtent.height;
    float fitLeft = left;
    float fitRight = right;
    float fitNearY = nearY;
    float fitFarY = farY;
    float bottom = cameraExtent.originZ;
    const float top = cameraExtent.originZ + std::max(cameraExtent.depth, 1.0f);
    // An authored screen extent owns its framing, including during overworld
    // pans. Relevant undersides may extend it by their exposed-side margin
    // and depth; surrounding screens still contribute depth alone.
    if (frameData.cameraExtent) {
        for (const auto& tile : frameData.tiles) {
            if (!(tile.groundModule || tile.groundBody) || !tile.groundModuleBottom || tile.isEditorPreview ||
                tile.isResizePreview || !tile.affectsCameraFit ||
                tile.position.x + tile.size.x <= left || tile.position.x >= right ||
                tile.position.y + tile.size.y <= nearY || tile.position.y >= farY ||
                tile.baseElevation < cameraExtent.originZ || tile.baseElevation >= top) continue;
            if (tile.groundBody) {
                bottom = std::min(bottom, tile.baseElevation - groundBodyFringeDepth);
                continue;
            }
            bottom = std::min(bottom, tile.baseElevation -
                (groundTileBottomDepth + groundDebrisVerticalAmplitude) * std::max(tile.height, 0.0f));
            const auto visual = tileCorners(tile);
            const uint8_t sides = tile.groundModuleSideMask;
            const float xMargin = (groundTileBottomOverhang + groundDebrisHorizontalAmplitude) * tile.size.x;
            const float yMargin = (groundTileBottomOverhang + groundDebrisHorizontalAmplitude) * tile.size.y;
            // A partially intersecting cell during a pan cannot pull the fit
            // past this small margin beyond the authored/interpolated extent.
            if (sides & groundWestSide) fitLeft = std::min(fitLeft, std::max(visual[0].x, left - xMargin));
            if (sides & groundEastSide) fitRight = std::max(fitRight, std::min(visual[1].x, right + xMargin));
            if (sides & groundNorthSide) fitNearY = std::min(fitNearY, std::max(visual[0].y, nearY - yMargin));
            if (sides & groundSouthSide) fitFarY = std::max(fitFarY, std::min(visual[2].y, farY + yMargin));
        }
    }
    for (Vec3 point : corners(Aabb {
             Vec3 { fitLeft, fitNearY, bottom },
             Vec3 { fitRight, fitFarY, top },
         })) {
        if (frameData.cameraOverride) {
            includeDepth(point);
        } else {
            includePoint(point);
        }
    }
    // Every tile is walked for depth. Only the ones that own the framing are
    // also walked for the fit, and only when the fit is not authored.
    const bool fitToContent = !frameData.cameraExtent;
    for (const RenderFrameData::Tile& tile : frameData.tiles) {
        const bool framesTheCamera = !frameData.cameraOverride &&
            fitToContent &&
            !tile.isEditorPreview && !tile.isResizePreview && tile.affectsCameraFit;
        for (Vec3 point : tileCorners(tile)) {
            if (framesTheCamera) {
                includePoint(point);
            } else {
                includeDepth(point);
            }
        }
    }
    for (const RenderFrameData::IsoFace& face : frameData.isoFaces) {
        for (Vec3 point : face.vertices) {
            if (!frameData.cameraOverride && fitToContent && !face.isResizePreview) {
                includePoint(point);
            } else {
                includeDepth(point);
            }
        }
    }

    if (frameData.cameraOverride) {
        layout.projectedCenter = {};
        layout.fitScale = 1.0f;
        layout.nearestDepth = nearestDepth;
        layout.farthestDepth = std::max(
            farthestDepth + config::cameraDepthPaddingTiles,
            layout.nearestDepth + 1.0f);
        return layout;
    }

    const Vec2 sceneSize {
        std::max(maxPoint.x - minPoint.x, 0.001f),
        std::max(maxPoint.y - minPoint.y, 0.001f),
    };
    layout.projectedCenter = {
        (minPoint.x + maxPoint.x) * 0.5f,
        (minPoint.y + maxPoint.y) * 0.5f,
    };
    layout.fitScale =
        config::cameraFitScale *
        std::min(1.0f / sceneSize.x, 1.0f / sceneSize.y);
    if (const auto& viewport = frameData.viewportCamera) {
        layout.fitScale *= viewport->zoom;
        layout.projectedCenter = layout.projectedCenter - viewport->clipOffset * (1.0f / layout.fitScale);
    }
    layout.nearestDepth =
        nearestDepth - config::cameraDepthPaddingTiles;
    layout.farthestDepth =
        std::max(
            farthestDepth + config::cameraDepthPaddingTiles,
            layout.nearestDepth + 0.001f);
    return layout;
}

struct PlaneFootprint {
    float left = std::numeric_limits<float>::max();
    float top = std::numeric_limits<float>::max();
    float right = std::numeric_limits<float>::lowest();
    float bottom = std::numeric_limits<float>::lowest();
    bool valid = false;
};

std::optional<Vec3> worldPointOnIsoPlane(
    const IsoRenderLayout& layout, Vec2 renderExtent, Vec2 clip, float planeHeight)
{
    const float aspect = std::max(renderExtent.x, 1.0f) / std::max(renderExtent.y, 1.0f);
    const float inverseFitScale = 1.0f / std::max(layout.fitScale, 0.0001f);
    const float inverseFocalLength = 1.0f / std::max(layout.focalLength, 0.0001f);
    const float cameraXOverDepth = aspect *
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

PlaneFootprint visiblePlaneFootprint(
    const IsoRenderLayout& layout,
    Vec2 renderExtent,
    float planeHeight)
{
    constexpr float viewportOverscan = 1.02f;
    constexpr float worldPadding = 0.5f;
    PlaneFootprint footprint;
    for (Vec2 clipCorner : std::array<Vec2, 4> {
             Vec2 { -viewportOverscan, -viewportOverscan },
             Vec2 { viewportOverscan, -viewportOverscan },
             Vec2 { viewportOverscan, viewportOverscan },
             Vec2 { -viewportOverscan, viewportOverscan },
         }) {
        const auto point = worldPointOnIsoPlane(layout, renderExtent, clipCorner, planeHeight);
        if (!point) continue;
        footprint.left = std::min(footprint.left, point->x);
        footprint.top = std::min(footprint.top, point->y);
        footprint.right = std::max(footprint.right, point->x);
        footprint.bottom = std::max(footprint.bottom, point->y);
        footprint.valid = true;
    }

    if (footprint.valid) {
        footprint.left -= worldPadding;
        footprint.top -= worldPadding;
        footprint.right += worldPadding;
        footprint.bottom += worldPadding;
    }
    return footprint;
}

ShadowRenderLayout calculateShadowLayout(const RenderFrameData& frameData)
{
    const Vec3 lightDirection =
        normalize(frameData.lighting.sun.direction);
    const Vec3 lightForward = normalize(multiply(
        lightDirection.x == 0.0f &&
                lightDirection.y == 0.0f &&
                lightDirection.z == 0.0f
            ? Vec3 { 0.0f, 0.0f, 1.0f }
            : lightDirection,
        -1.0f));
    const Vec3 referenceUp = std::abs(lightForward.z) > 0.9f
        ? Vec3 { 0.0f, 1.0f, 0.0f }
        : Vec3 { 0.0f, 0.0f, 1.0f };
    const Vec3 lightRight = normalize(cross(referenceUp, lightForward));
    const Vec3 lightUp = normalize(cross(lightForward, lightRight));

    Vec3 minPoint {
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max(),
        std::numeric_limits<float>::max(),
    };
    Vec3 maxPoint {
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest(),
        std::numeric_limits<float>::lowest(),
    };
    auto includePoint = [&](Vec3 worldPoint) {
        const Vec3 lightPoint {
            dot(worldPoint, lightRight),
            dot(worldPoint, lightUp),
            dot(worldPoint, lightForward),
        };
        minPoint.x = std::min(minPoint.x, lightPoint.x);
        minPoint.y = std::min(minPoint.y, lightPoint.y);
        minPoint.z = std::min(minPoint.z, lightPoint.z);
        maxPoint.x = std::max(maxPoint.x, lightPoint.x);
        maxPoint.y = std::max(maxPoint.y, lightPoint.y);
        maxPoint.z = std::max(maxPoint.z, lightPoint.z);
    };

    bool hasBounds = false;
    for (const RenderFrameData::Tile& tile : frameData.tiles) {
        if (!tile.isEditorPreview && !tile.isResizePreview) {
            for (Vec3 point : tileCorners(tile)) {
                includePoint(point);
            }
            hasBounds = true;
        }
    }
    for (const RenderFrameData::IsoFace& face : frameData.isoFaces) {
        if (face.isResizePreview) continue;
        for (Vec3 point : face.vertices) {
            includePoint(point);
        }
        hasBounds = true;
    }
    if (!hasBounds) {
        minPoint = { -1.0f, -1.0f, -1.0f };
        maxPoint = { 1.0f, 1.0f, 1.0f };
    }

    const float padding = config::shadowMapPadding;
    const float centerX = (minPoint.x + maxPoint.x) * 0.5f;
    const float centerY = (minPoint.y + maxPoint.y) * 0.5f;
    const float centerZ = (minPoint.z + maxPoint.z) * 0.5f;
    return {
        .lightRight = lightRight,
        .lightUp = lightUp,
        .lightForward = lightForward,
        .center = add(
            add(multiply(lightRight, centerX),
                multiply(lightUp, centerY)),
            multiply(lightForward, centerZ)),
        .halfWidth =
            std::max((maxPoint.x - minPoint.x) * 0.5f + padding, 0.5f),
        .halfHeight =
            std::max((maxPoint.y - minPoint.y) * 0.5f + padding, 0.5f),
        .nearestDepth = minPoint.z - padding,
        .farthestDepth =
            std::max(maxPoint.z + padding, minPoint.z + 0.001f),
    };
}

bool faceVisible(
    const IsoRenderLayout& layout,
    const std::array<Vec3, 4>& vertices,
    Vec3 normal)
{
    const Vec3 center = multiply(
        add(add(vertices[0], vertices[1]), add(vertices[2], vertices[3])),
        0.25f);
    return dot(normal, subtract(layout.cameraPosition, center)) > 0.0f;
}

float faceDepth(
    const IsoRenderLayout& layout,
    const std::array<Vec3, 4>& vertices)
{
    float depth = 0.0f;
    for (Vec3 vertex : vertices) {
        depth += dot(
            subtract(vertex, layout.cameraPosition),
            layout.cameraForward);
    }
    return depth * 0.25f;
}

bool pointInTriangle(Vec2 point, Vec2 a, Vec2 b, Vec2 c)
{
    constexpr float epsilon = 0.001f;
    const float ab = cross2D(subtract(b, a), subtract(point, a));
    const float bc = cross2D(subtract(c, b), subtract(point, b));
    const float ca = cross2D(subtract(a, c), subtract(point, c));
    const bool hasNegative =
        ab < -epsilon || bc < -epsilon || ca < -epsilon;
    const bool hasPositive =
        ab > epsilon || bc > epsilon || ca > epsilon;
    return !(hasNegative && hasPositive);
}

std::optional<float> pointDepthInTriangle(
    Vec2 point,
    Vec3 a,
    Vec3 b,
    Vec3 c)
{
    constexpr float epsilon = 0.00001f;
    const Vec2 a2 { a.x, a.y };
    const Vec2 b2 { b.x, b.y };
    const Vec2 c2 { c.x, c.y };
    const float area = cross2D(subtract(b2, a2), subtract(c2, a2));
    if (std::abs(area) <= epsilon) {
        return std::nullopt;
    }
    const float weightA =
        cross2D(subtract(b2, point), subtract(c2, point)) / area;
    const float weightB =
        cross2D(subtract(c2, point), subtract(a2, point)) / area;
    const float weightC = 1.0f - weightA - weightB;
    if (weightA < -epsilon ||
        weightB < -epsilon ||
        weightC < -epsilon) {
        return std::nullopt;
    }
    return weightA * a.z + weightB * b.z + weightC * c.z;
}

std::optional<float> pointDepthInQuad(
    Vec2 point,
    const std::array<Vec3, 4>& quad)
{
    if (const std::optional<float> depth =
            pointDepthInTriangle(point, quad[0], quad[1], quad[2])) {
        return depth;
    }
    return pointDepthInTriangle(point, quad[0], quad[2], quad[3]);
}

// Screen-space barycentric weights of `point` within a triangle, or nothing
// when the point is outside it or the triangle is degenerate.
std::optional<Vec3> triangleWeights(Vec2 point, Vec2 a, Vec2 b, Vec2 c)
{
    constexpr float epsilon = 0.00001f;
    const float area = cross2D(subtract(b, a), subtract(c, a));
    if (std::abs(area) <= epsilon) {
        return std::nullopt;
    }
    const float weightA =
        cross2D(subtract(b, point), subtract(c, point)) / area;
    const float weightB =
        cross2D(subtract(c, point), subtract(a, point)) / area;
    const float weightC = 1.0f - weightA - weightB;
    if (weightA < -epsilon || weightB < -epsilon || weightC < -epsilon) {
        return std::nullopt;
    }
    return Vec3 { weightA, weightB, weightC };
}

// Interpolate the actual surface, including sloped rim patches. Correcting
// screen weights by clip W makes this agree with the GPU's world position.
std::optional<Vec3> worldPointInQuad(
    Vec2 point,
    const std::array<Vec2, 4>& pixelQuad,
    const std::array<float, 4>& clipW,
    const std::array<Vec3, 4>& worldVertices)
{
    constexpr std::array<std::array<std::size_t, 3>, 2> triangles {
        std::array<std::size_t, 3> { 0, 1, 2 },
        std::array<std::size_t, 3> { 0, 2, 3 },
    };
    for (const auto& triangle : triangles) {
        const std::optional<Vec3> weights = triangleWeights(
            point,
            pixelQuad[triangle[0]],
            pixelQuad[triangle[1]],
            pixelQuad[triangle[2]]);
        if (!weights) {
            continue;
        }
        const std::array<float, 3> screenWeights {
            weights->x, weights->y, weights->z,
        };
        float total = 0.0f;
        Vec3 accumulated {};
        for (std::size_t i = 0; i < triangle.size(); ++i) {
            const std::size_t corner = triangle[i];
            const float w = screenWeights[i] / std::max(clipW[corner], 0.001f);
            total += w;
            accumulated += worldVertices[corner] * w;
        }
        if (std::abs(total) <= 0.00001f) {
            continue;
        }
        return accumulated / total;
    }
    return std::nullopt;
}

} // namespace

IsoRenderLayout isoRenderLayout(
    const RenderFrameData& frameData, Vec2 renderExtent)
{
    return calculateIsoLayout(frameData, renderExtent);
}

std::array<Vec3, 8> isoTileCorners(const RenderFrameData::Tile& tile)
{
    return tileCorners(tile);
}

std::optional<FramedBoardArea> visiblePlaneArea(
    const IsoRenderLayout& layout, Vec2 renderExtent, float planeHeight)
{
    constexpr float viewportOverscan = 1.02f;
    FramedBoardArea area {
        .minimum = {
            std::numeric_limits<float>::max(),
            std::numeric_limits<float>::max(),
        },
        .maximum = {
            std::numeric_limits<float>::lowest(),
            std::numeric_limits<float>::lowest(),
        },
    };
    for (Vec2 clipCorner : std::array<Vec2, 4> {
             Vec2 { -viewportOverscan, -viewportOverscan },
             Vec2 { viewportOverscan, -viewportOverscan },
             Vec2 { viewportOverscan, viewportOverscan },
             Vec2 { -viewportOverscan, viewportOverscan },
         }) {
        const auto point =
            worldPointOnIsoPlane(layout, renderExtent, clipCorner, planeHeight);
        if (!point) {
            return std::nullopt;
        }
        area.minimum.x = std::min(area.minimum.x, point->x);
        area.minimum.y = std::min(area.minimum.y, point->y);
        area.maximum.x = std::max(area.maximum.x, point->x);
        area.maximum.y = std::max(area.maximum.y, point->y);
    }
    return area;
}

Vec3 isoCameraPosition(const RenderFrameData& frameData)
{
    // The fit needs an extent, and any will do: the camera is placed before
    // the frame is fitted to what it is drawn into.
    return calculateIsoLayout(frameData, { 1.0f, 1.0f }).cameraPosition;
}

Vec3 IsoScenePreparer::projectIsoPoint(
    const IsoRenderLayout& layout,
    Vec2 renderExtent,
    Vec3 point)
{
    const Vec4 clip = projectIsoPointToClip(layout, renderExtent, point);
    return {
        clip.x / clip.w,
        clip.y / clip.w,
        std::clamp(clip.z / clip.w, 0.0f, 1.0f),
    };
}

ModelTransformPoints IsoScenePreparer::modelTransformPoints(
    const RenderFrameData::Tile& tile)
{
    if (tile.modelTransform) {
        const RenderFrameData::ModelTransform& authored =
            *tile.modelTransform;
        const Vec3 xAxis = rotateEulerXyz(
            { authored.scale.x, 0.0f, 0.0f },
            authored.rotationRadians);
        const Vec3 yAxis = rotateEulerXyz(
            { 0.0f, authored.scale.y, 0.0f },
            authored.rotationRadians);
        const Vec3 zAxis = rotateEulerXyz(
            { 0.0f, 0.0f, authored.scale.z },
            authored.rotationRadians);
        const Vec3 pivotOffset = add(
            add(
                multiply(xAxis, authored.pivot.x),
                multiply(yAxis, authored.pivot.y)),
            multiply(zAxis, authored.pivot.z));
        const Vec3 origin = subtract(
            authored.translation, pivotOffset);
        return {
            .origin = origin,
            .xPoint = add(origin, xAxis),
            .yPoint = add(origin, yAxis),
            .zPoint = add(origin, zAxis),
        };
    }

    const float x = tile.position.x;
    const float y = tile.position.y;
    const float z = tile.baseElevation;
    const float width = tile.size.x;
    const float depth = tile.size.y;
    const float height = std::max(tile.height, 0.0f);

    ModelTransformPoints result;
    switch (tile.modelRotationQuarterTurns % 4) {
    case 0:
        result.origin = { x, y, z };
        result.xPoint = { x + width, y, z };
        result.yPoint = { x, y + depth, z };
        break;
    case 1:
        result.origin = { x + width, y, z };
        result.xPoint = { x + width, y + depth, z };
        result.yPoint = { x, y, z };
        break;
    case 2:
        result.origin = { x + width, y + depth, z };
        result.xPoint = { x, y + depth, z };
        result.yPoint = { x + width, y, z };
        break;
    case 3:
        result.origin = { x, y + depth, z };
        result.xPoint = { x, y, z };
        result.yPoint = { x + width, y + depth, z };
        break;
    default:
        // Unsigned modulo four guarantees cases zero through three.
        break;
    }
    if (std::abs(tile.modelRotationOffsetRadians) > 0.0001f) {
        const float centerX = x + width * 0.5f;
        const float centerY = y + depth * 0.5f;
        const float cosine = std::cos(tile.modelRotationOffsetRadians);
        const float sine = std::sin(tile.modelRotationOffsetRadians);
        auto rotateAroundCenter = [&](Vec3& modelPoint) {
            const float offsetX = modelPoint.x - centerX;
            const float offsetY = modelPoint.y - centerY;
            modelPoint.x = centerX + cosine * offsetX - sine * offsetY;
            modelPoint.y = centerY + sine * offsetX + cosine * offsetY;
        };
        rotateAroundCenter(result.origin);
        rotateAroundCenter(result.xPoint);
        rotateAroundCenter(result.yPoint);
    }
    result.zPoint = {
        result.origin.x,
        result.origin.y,
        z + height,
    };
    return result;
}

std::array<Vec4, 4> IsoScenePreparer::modelWorldTransform(
    const RenderFrameData::Tile& tile)
{
    const ModelTransformPoints points = modelTransformPoints(tile);
    const auto axis = [&points](Vec3 endPoint) {
        return Vec4 {
            endPoint.x - points.origin.x,
            endPoint.y - points.origin.y,
            endPoint.z - points.origin.z,
            0.0f,
        };
    };
    return {
        axis(points.xPoint),
        axis(points.yPoint),
        axis(points.zPoint),
        Vec4 { points.origin.x, points.origin.y, points.origin.z, 1.0f },
    };
}

std::array<Vec4, 4> IsoScenePreparer::modelClipTransform(
    const IsoRenderLayout& layout,
    Vec2 renderExtent,
    const RenderFrameData::Tile& tile)
{
    const ModelTransformPoints points = modelTransformPoints(tile);
    auto difference = [](Vec4 left, Vec4 right) {
        return Vec4 {
            left.x - right.x,
            left.y - right.y,
            left.z - right.z,
            left.w - right.w,
        };
    };

    const Vec4 origin =
        projectIsoPointToClip(layout, renderExtent, points.origin);
    return {
        difference(
            projectIsoPointToClip(layout, renderExtent, points.xPoint),
            origin),
        difference(
            projectIsoPointToClip(layout, renderExtent, points.yPoint),
            origin),
        difference(
            projectIsoPointToClip(layout, renderExtent, points.zPoint),
            origin),
        origin,
    };
}

Vec4 IsoScenePreparer::projectShadowPoint(
    const ShadowRenderLayout& layout,
    Vec3 point)
{
    const Vec3 relative = subtract(point, layout.center);
    const float x =
        dot(relative, layout.lightRight) / std::max(layout.halfWidth, 0.001f);
    const float y =
        dot(relative, layout.lightUp) / std::max(layout.halfHeight, 0.001f);
    const float depth = dot(point, layout.lightForward);
    const float depthRange =
        std::max(layout.farthestDepth - layout.nearestDepth, 0.001f);
    const float z = std::clamp(
        (depth - layout.nearestDepth) / depthRange, 0.0f, 1.0f);
    return { x, y, z, 1.0f };
}

std::vector<IsoScenePreparer::CachedRenderable>&
IsoScenePreparer::cacheFor(PreparedRenderable::Kind kind) const
{
    switch (kind) {
    case PreparedRenderable::Kind::Tile:
        return tileRenderableCache_;
    case PreparedRenderable::Kind::WaterSurface:
        return waterRenderableCache_;
    case PreparedRenderable::Kind::IsoFace:
        return isoFaceRenderableCache_;
    }
    return tileRenderableCache_;
}

PreparedRenderable IsoScenePreparer::reconcileRenderable(
    PreparedRenderable::Kind kind,
    std::size_t sourceIndex,
    std::span<const Vec3> points,
    GridPosition3 semanticCell,
    RenderModel model,
    uint64_t semanticId,
    uint32_t semanticTag) const
{
    std::vector<CachedRenderable>& cache = cacheFor(kind);
    if (cache.size() <= sourceIndex) {
        cache.resize(sourceIndex + 1);
    }
    CachedRenderable& cached = cache[sourceIndex];

    const bool sameSemanticSource = cached.identity != 0 &&
        cached.semanticCell == semanticCell && cached.model == model &&
        cached.semanticId == semanticId &&
        cached.semanticTag == semanticTag;
    bool samePoints = sameSemanticSource &&
        cached.pointCount == points.size();
    for (std::size_t index = 0; samePoints && index < points.size(); ++index) {
        samePoints = cached.points[index] == points[index];
    }

    if (!sameSemanticSource) {
        cached.identity = nextRenderableIdentity_++;
        cached.boundsRevision = 1;
    } else if (!samePoints) {
        ++cached.boundsRevision;
    }
    if (!samePoints) {
        cached.pointCount = points.size();
        std::ranges::copy(points, cached.points.begin());
        cached.semanticCell = semanticCell;
        cached.model = model;
        cached.semanticId = semanticId;
        cached.semanticTag = semanticTag;
        cached.worldBounds = aabbFromPoints(points);
    }

    return {
        .kind = kind,
        .sourceIndex = sourceIndex,
        .identity = cached.identity,
        .boundsRevision = cached.boundsRevision,
        .worldBounds = cached.worldBounds,
        .boundsReused = samePoints,
    };
}

namespace {

auto groundChunkCellKey(GridPosition3 cell)
{
    return std::tuple { cell.z, cell.y, cell.x };
}

bool validGroundChunkMaterial(
    const RenderFrameData& frameData, const RenderFrameData::Tile& tile)
{
    if (tile.groundSplat) {
        return tile.groundSplat->valid();
    }
    if (const auto* region = frameData.groundSplatRegionAt(tile.cell)) {
        return region->textures.valid();
    }
    return frameData.groundSplat.valid();
}

std::size_t moduleTopFaceReserve(std::span<const RenderFrameData::Tile> tiles)
{
    std::size_t count = 0;
    for (const auto& tile : tiles) {
        // Its top, two visible sides and their undersides.
        if (tile.groundBody) count += 5;
        if (tile.model.isCube()) continue;
        if (tile.groundModule) count += groundTileTopPatchCountFor(tile);
        else if (tile.cliffWall) count += cliffWallTopPatchCount;
    }
    return count;
}

void prepareGroundChunkDraws(PreparedRenderScene& scene,
    const RenderFrameData& frameData, std::vector<std::size_t>& tileOrder)
{
    scene.groundChunks.reset();
    scene.groundChunkDraws.clear();
    scene.groundChunkTileMask.resize(frameData.tiles.size());
    std::fill(scene.groundChunkTileMask.begin(), scene.groundChunkTileMask.end(), uint8_t { 0 });
    if (!frameData.groundChunksRequested || !frameData.groundChunksReady ||
        !frameData.groundChunks || frameData.viewMode != RenderViewMode::Isometric3D) {
        return;
    }
    // Point-shadow caster lists still use the individual cap path. Keep the
    // complete prototype on that path whenever a point shadow is active.
    const std::size_t lightCount = std::min(frameData.lighting.pointLightCount,
        RenderFrameData::pointLightCapacity);
    for (std::size_t index = 0; index < lightCount; ++index) {
        const auto& light = frameData.lighting.pointLights[index];
        if (light.castsShadows && light.intensity > 0.0f &&
            light.range > config::pointShadowNearPlane) {
            return;
        }
    }

    tileOrder.clear();
    tileOrder.reserve(frameData.tiles.size());
    for (std::size_t index = 0; index < frameData.tiles.size(); ++index) {
        if (isGroundChunkTileEligible(frameData.tiles[index])) {
            tileOrder.push_back(index);
        }
    }
    std::ranges::sort(tileOrder, [&](std::size_t left, std::size_t right) {
        return groundChunkCellKey(frameData.tiles[left].cell) <
            groundChunkCellKey(frameData.tiles[right].cell);
    });
    scene.groundChunkDraws.reserve(frameData.groundChunks->chunks.size());
    for (std::size_t chunkIndex = 0;
         chunkIndex < frameData.groundChunks->chunks.size(); ++chunkIndex) {
        const GroundChunk& chunk = frameData.groundChunks->chunks[chunkIndex];
        PreparedGroundChunkDraw draw { .chunkIndex = chunkIndex };
        if (chunk.tiles.empty() || chunk.tiles.size() > draw.tileIndices.size() ||
            chunk.vertices.empty() || chunk.indices.empty() || chunk.indices.size() % 3 != 0) {
            continue;
        }
        bool complete = true;
        for (std::size_t slot = 0; slot < chunk.tiles.size(); ++slot) {
            const auto& expected = chunk.tiles[slot];
            const auto found = std::lower_bound(tileOrder.begin(), tileOrder.end(), expected.cell,
                [&](std::size_t index, GridPosition3 cell) {
                    return groundChunkCellKey(frameData.tiles[index].cell) < groundChunkCellKey(cell);
                });
            if (found == tileOrder.end()) {
                complete = false;
                break;
            }
            const std::size_t tileIndex = *found;
            const auto& tile = frameData.tiles[tileIndex];
            const bool duplicate = found + 1 != tileOrder.end() &&
                frameData.tiles[*(found + 1)].cell == tile.cell;
            if (tile.cell != expected.cell || duplicate ||
                groundRimSurfaceKey(tile) != expected.key ||
                scene.groundChunkTileMask[tileIndex] != 0 ||
                !validGroundChunkMaterial(frameData, tile)) {
                complete = false;
                break;
            }
            // A malformed provider must not claim the same current tile twice.
            for (std::size_t previous = 0; previous < slot; ++previous) {
                if (draw.tileIndices[previous] == tileIndex) complete = false;
            }
            if (!complete) break;
            draw.tileIndices[slot] = tileIndex;
            if (tile.pickable) draw.pickableTiles |= uint64_t { 1 } << slot;
        }
        if (!complete) continue;
        draw.tileCount = static_cast<uint32_t>(chunk.tiles.size());
        for (std::size_t slot = 0; slot < draw.tileCount; ++slot) {
            scene.groundChunkTileMask[draw.tileIndices[slot]] = 1;
        }
        scene.groundChunkDraws.push_back(draw);
    }
    if (!scene.groundChunkDraws.empty()) scene.groundChunks = frameData.groundChunks;
}

// Cap triangles are projected only while a pick is actually requested. The
// prepared frame owns geometry and picking flags; no source-frame pointer or
// projected rim-patch array needs to survive scene preparation.
template <typename Visit>
void visitGroundChunkPickFaces(const PreparedRenderScene& scene, Visit&& visit)
{
    if (!scene.groundChunks) return;
    for (const auto& draw : scene.groundChunkDraws) {
        if (draw.chunkIndex >= scene.groundChunks->chunks.size()) continue;
        const GroundChunk& chunk = scene.groundChunks->chunks[draw.chunkIndex];
        for (std::size_t first = 0; first + 2 < chunk.indices.size(); first += 3) {
            const uint32_t a = chunk.indices[first];
            const uint32_t b = chunk.indices[first + 1];
            const uint32_t c = chunk.indices[first + 2];
            if (a >= chunk.vertices.size() || b >= chunk.vertices.size() ||
                c >= chunk.vertices.size()) continue;
            const GroundChunkVertex& va = chunk.vertices[a];
            const GroundChunkVertex& vb = chunk.vertices[b];
            const GroundChunkVertex& vc = chunk.vertices[c];
            if (va.tileSlot >= draw.tileCount || va.tileSlot >= chunk.tiles.size() ||
                va.tileSlot != vb.tileSlot || va.tileSlot != vc.tileSlot) continue;
            const std::array<Vec3, 4> world { va.position, vb.position, vc.position, vc.position };
            if (!faceVisible(scene.isoLayout, world, va.normal)) continue;
            const GridPosition3 cell = chunk.tiles[va.tileSlot].cell;
            PreparedIsoFace face {
                .worldVertices = world,
                .normal = va.normal,
                .cell = cell,
                .pickBoundsCell = { cell.x, cell.y },
                .pickable = (draw.pickableTiles & (uint64_t { 1 } << va.tileSlot)) != 0,
                .groundRimSurface = true,
                .material = PreparedSurfaceMaterial::GroundSplat,
            };
            for (std::size_t corner = 0; corner < world.size(); ++corner) {
                face.vertices[corner] = IsoScenePreparer::projectIsoPoint(
                    scene.isoLayout, scene.renderExtent, world[corner]);
                face.clipW[corner] = std::max(dot(world[corner] - scene.isoLayout.cameraPosition,
                    scene.isoLayout.cameraForward), 0.001f);
            }
            visit(face);
        }
    }
}

} // namespace

static void appendFlameWisp(
    const RenderFrameData::Particle& source,
    const IsoRenderLayout& layout,
    std::vector<PreparedParticle>& particles,
    int sections)
{
    const auto& curve = *source.flameWisp;
    if (length(curve.control - source.position) + length(curve.end - curve.control) <
        0.0001f) {
        return;
    }
    // Every section shares its complete end edge with the next one. Building
    // separate billboards for curve chords leaves angular gaps and restarts
    // their feathering at each join.
    Vec3 previousCenter = source.position;
    Vec3 previousLeft = source.position;
    Vec3 previousRight = source.position;
    Vec3 previousAcross = layout.cameraRight;
    float traveled = 0.0f;
    for (int section = 1; section <= sections; ++section) {
        const float t = static_cast<float>(section) / static_cast<float>(sections);
        const float oneMinusT = 1.0f - t;
        const Vec3 center = section == sections ? curve.end :
            source.position * (oneMinusT * oneMinusT) +
            curve.control * (2.0f * oneMinusT * t) + curve.end * (t * t);
        const Vec3 tangent = (curve.control - source.position) * oneMinusT +
            (curve.end - curve.control) * t;
        Vec3 across = cross(tangent, layout.cameraPosition - center);
        if (dot(across, across) < 0.000001f) {
            across = previousAcross;
        } else {
            across = normalize(across);
            if (section > 1 && dot(across, previousAcross) < 0.0f) across = -across;
        }
        const float profile = section == sections ? 0.0f :
            std::pow(std::max(std::sin(pi * t), 0.0f), 0.65f) * (1.0f - 0.35f * t);
        const Vec3 halfWidth = across * (source.size.x * 0.5f * profile);
        const Vec3 left = center - halfWidth;
        const Vec3 right = center + halfWidth;
        const float distance = length(center - previousCenter);
        auto flow = *source.flameStream;
        flow.pathOffset += traveled;
        flow.pathLength = distance;
        particles.push_back({
            .vertices = { previousLeft, previousRight, right, left },
            .color = source.color,
            .emissiveStrength = source.emissiveStrength,
            .depth = dot((previousCenter + center) * 0.5f - layout.cameraPosition,
                layout.cameraForward),
            .drawOnTop = source.drawOnTop,
            .drawOrder = source.drawOrder,
            .flameStream = flow,
            .flameSurface = { 2.0f, static_cast<float>(section - 1) /
                static_cast<float>(sections), 1.0f / static_cast<float>(sections), 1.0f },
        });
        previousCenter = center;
        previousLeft = left;
        previousRight = right;
        previousAcross = across;
        traveled += distance;
    }
}

static void appendFlameVolume(
    const RenderFrameData::FlameVolume& source,
    const IsoRenderLayout& layout,
    std::vector<PreparedParticle>& particles,
    int maximumRings)
{
    const Vec3 delta = source.end - source.start;
    const float distance = length(delta);
    if (distance < 0.0001f || source.radius <= 0.0f || source.color.w <= 0.0f) {
        return;
    }
    const Vec3 axis = delta / distance;
    const Vec3 reference = std::abs(axis.z) < 0.92f
        ? Vec3 { 0.0f, 0.0f, 1.0f } : Vec3 { 0.0f, 1.0f, 0.0f };
    const Vec3 right = normalize(cross(axis, reference));
    const Vec3 up = cross(axis, right);
    constexpr int sides = 16;
    const int capRings = maximumRings < 6 ? 2 : 4;
    const float capLength = std::min(distance * 0.35f,
        source.radius * (source.impactEnd ? 0.35f : 0.9f));
    const float bodyLength = distance - capLength;
    const float impactFadeLength = source.impactEnd ? std::min(0.52f, distance * 0.58f) : 0.0f;
    const int bodyRings = std::clamp(static_cast<int>(std::ceil(bodyLength / 0.33f)),
        1, maximumRings - capRings);
    const int rings = bodyRings + capRings;
    // Fixed ring storage bounds CPU work even for an unusually long ray.
    std::array<Vec3, sides> previous {};
    float previousAlong = 0.0f;
    float previousCapT = 0.0f;
    for (int ring = 0; ring <= rings; ++ring) {
        const float along = ring == rings ? distance : ring <= bodyRings
            ? bodyLength * static_cast<float>(ring) / static_cast<float>(bodyRings)
            : bodyLength + capLength * static_cast<float>(ring - bodyRings) /
                static_cast<float>(capRings);
        const float path = source.flow.pathOffset + along;
        const float nozzleT = std::clamp(path / 0.65f, 0.0f, 1.0f);
        const float nozzle = lerp(0.47f, 1.0f, nozzleT * nozzleT * (3.0f - 2.0f * nozzleT));
        const float capT = ring == rings ? 1.0f :
            std::clamp((along - bodyLength) / capLength, 0.0f, 1.0f);
        const float rounded = std::sqrt(std::max(1.0f - capT * capT, 0.0f));
        const float shoulder = source.impactEnd
            ? 1.0f + 0.07f * std::clamp(1.0f - (distance - along) /
                (source.radius * 2.5f), 0.0f, 1.0f)
            : 1.0f;
        const float impact = source.impactEnd
            ? std::clamp(1.0f - (distance - along) / impactFadeLength, 0.0f, 1.0f)
            : 0.0f;
        const float advected = path - source.flow.timeSeconds * 4.2f;
        const float sway = source.radius * 0.055f * nozzleT * rounded;
        const Vec3 center = ring == rings ? source.end : source.start + axis * along +
            right * (sway * std::sin(advected * 3.8f + source.flow.seed)) +
            up * (sway * std::sin(advected * 4.7f + source.flow.seed * 1.3f));
        std::array<Vec3, sides> current {};
        for (int side = 0; side < sides; ++side) {
            const float phi = 2.0f * pi * static_cast<float>(side) /
                static_cast<float>(sides);
            const float lobe = 1.0f + 0.13f * std::sin(advected * 5.1f + phi * 3.0f +
                source.flow.seed) + 0.07f * std::sin(advected * 8.3f - phi * 2.0f) +
                impact * (0.08f * std::sin(advected * 6.3f + phi * 3.0f) +
                    0.04f * std::sin(advected * 9.7f - phi * 5.0f));
            const float radius = source.radius * nozzle * rounded * shoulder * lobe;
            current[side] = center + (right * std::cos(phi) + up * std::sin(phi)) * radius;
        }
        if (ring != 0) {
            for (int side = 0; side < sides; ++side) {
                const int next = (side + 1) % sides;
                const std::array<Vec3, 4> vertices {
                    previous[side], previous[next], current[next], current[side],
                };
                const Vec3 centerOfFace = (vertices[0] + vertices[1] + vertices[2] +
                    vertices[3]) * 0.25f;
                auto flow = source.flow;
                flow.pathOffset += previousAlong;
                flow.pathLength = along - previousAlong;
                particles.push_back({
                    .vertices = vertices,
                    .color = source.color,
                    .emissiveStrength = source.emissiveStrength,
                    .depth = dot(centerOfFace - layout.cameraPosition, layout.cameraForward),
                    .drawOnTop = source.drawOnTop,
                    .flameStream = flow,
                    .flameSurface = { 1.0f, static_cast<float>(side) /
                        static_cast<float>(sides), 1.0f / static_cast<float>(sides), 1.0f },
                    .flameAxis = axis,
                    .flameCapT = { previousCapT, capT },
                    .flameImpact = { distance - previousAlong, distance - along,
                        impactFadeLength },
                });
            }
        }
        previous = current;
        previousAlong = along;
        previousCapT = capT;
    }
}

static void prepareAuxiliaryGeometry(
    const RenderFrameData& frameData,
    const GroundRimSurfaceCache& groundRimSurfaces,
    std::span<const uint8_t> groundChunkTileMask,
    const IsoRenderLayout& isoLayout,
    std::vector<PreparedParticle>& particles,
    std::vector<std::array<Vec3, 4>>& shadowFaces,
    std::vector<Aabb>& shadowFaceBounds,
    std::vector<std::size_t>& shadowModelIndices,
    std::array<PreparedPointShadowCasters,
        RenderFrameData::pointLightCapacity>& pointShadowCasters,
    uint32_t& pointShadowFaceCandidates,
    uint32_t& pointShadowFacesInRange,
    uint32_t& pointShadowFacesCulled,
    bool pointShadowRangeCulling)
{
    particles.clear();
    particles.reserve(frameData.particles.size());
    const std::size_t rimFaceReserve = groundRimSurfaces.surfaceCount() *
        GroundRimSurface::capacity;
    const std::size_t moduleFaceReserve = moduleTopFaceReserve(frameData.tiles);
    shadowFaces.clear();
    shadowFaces.reserve(
        frameData.tiles.size() * 5 + rimFaceReserve + moduleFaceReserve + frameData.isoFaces.size());
    shadowFaceBounds.clear();
    shadowFaceBounds.reserve(
        frameData.tiles.size() * 5 + rimFaceReserve + moduleFaceReserve + frameData.isoFaces.size());
    shadowModelIndices.clear();
    shadowModelIndices.reserve(frameData.tiles.size());

    if (frameData.viewMode == RenderViewMode::Isometric3D) {
        SOKOBAN_PROFILE_SCOPE("Renderer.Prepare particles");
        const auto wispCount = static_cast<std::size_t>(std::ranges::count_if(
            frameData.particles, [](const auto& particle) { return particle.flameWisp.has_value(); }));
        constexpr std::size_t wispFaceBudget = 16384;
        const int wispSections = static_cast<int>(std::clamp(wispFaceBudget /
            std::max(wispCount, std::size_t { 1 }), std::size_t { 2 }, std::size_t { 20 }));
        for (const RenderFrameData::Particle& source : frameData.particles) {
            if ((source.texture.isNone() && !source.flameStream && !source.beamStream) ||
                source.color.w <= 0.0f ||
                source.size.x <= 0.0f || source.size.y <= 0.0f) {
                continue;
            }
            if (source.flameWisp && source.flameStream) {
                appendFlameWisp(source, isoLayout, particles, wispSections);
                continue;
            }
            float projectedAlignmentX = 0.0f;
            float projectedAlignmentY = 0.0f;
            float projectedAlignmentLength = 0.0f;
            if (source.billboardAlignment.x != 0.0f ||
                source.billboardAlignment.y != 0.0f ||
                source.billboardAlignment.z != 0.0f) {
                projectedAlignmentX =
                    dot(source.billboardAlignment, isoLayout.cameraRight);
                projectedAlignmentY =
                    dot(source.billboardAlignment, isoLayout.cameraUp);
                projectedAlignmentLength = std::sqrt(
                    projectedAlignmentX * projectedAlignmentX +
                    projectedAlignmentY * projectedAlignmentY);
            }
            float cosine;
            float sine;
            float sizeYScale = 1.0f;
            if (projectedAlignmentLength > 0.0001f) {
                if (source.billboardAlignmentUsesY) {
                    // up = cameraUp*cosine - cameraRight*sine
                    cosine = projectedAlignmentY /
                        projectedAlignmentLength;
                    sine = -projectedAlignmentX /
                        projectedAlignmentLength;
                    // A ribbon's length is measured in world-space along its
                    // shot path. Apply the same foreshortening as projecting
                    // that path so its head and tail land on their endpoints.
                    sizeYScale = projectedAlignmentLength;
                } else {
                    cosine = projectedAlignmentX /
                        projectedAlignmentLength;
                    sine = projectedAlignmentY /
                        projectedAlignmentLength;
                }
            } else {
                cosine = std::cos(source.rotationRadians);
                sine = std::sin(source.rotationRadians);
            }
            const float rightCosine = cosine * source.size.x * 0.5f;
            const float rightSine = sine * source.size.x * 0.5f;
            const float upCosine = cosine * source.size.y * sizeYScale * 0.5f;
            const float upSine = -sine * source.size.y * sizeYScale * 0.5f;
            const Vec3& cameraRight = isoLayout.cameraRight;
            const Vec3& cameraUp = isoLayout.cameraUp;
            const Vec3 right {
                cameraRight.x * rightCosine + cameraUp.x * rightSine,
                cameraRight.y * rightCosine + cameraUp.y * rightSine,
                cameraRight.z * rightCosine + cameraUp.z * rightSine,
            };
            const Vec3 billboardUp {
                cameraUp.x * upCosine + cameraRight.x * upSine,
                cameraUp.y * upCosine + cameraRight.y * upSine,
                cameraUp.z * upCosine + cameraRight.z * upSine,
            };
            // A long fire ribbon must meet its real world-space endpoints.
            // Flattening its length into the camera plane moves the nozzle
            // and target after perspective projection, even at the right center.
            // A beam of light is held to its endpoints the same way.
            const Vec3 up = (source.flameStream || source.beamStream) &&
                    source.billboardAlignmentUsesY
                ? normalize(source.billboardAlignment) * (source.size.y * 0.5f)
                : billboardUp;
            const Vec3 diagonal = add(right, up);
            PreparedParticle particle {
                .vertices = {
                    subtract(source.position, diagonal),
                    add(subtract(source.position, up), right),
                    add(source.position, diagonal),
                    add(subtract(source.position, right), up),
                },
                .color = source.color,
                .emissiveStrength = source.emissiveStrength,
                .textureNineSlice = source.textureNineSlice,
                .texture = source.texture,
                .depth = dot(
                    subtract(source.position, isoLayout.cameraPosition),
                    isoLayout.cameraForward),
                .flipTextureV = source.flipTextureV,
                .waitsForTexture = source.waitsForTexture,
                .drawOnTop = source.drawOnTop,
                .drawOrder = source.drawOrder,
                .flameStream = source.flameStream,
                .beamStream = source.beamStream,
                .beamWidth = source.beamStream ? source.size.x : 0.0f,
            };
            particles.push_back(particle);
        }
        // Leave most of the draw-instance buffer for the board, its shadows
        // and UI even when an editor or stress fixture fills the flame array.
        // Normal scenes retain the full geometry; dense scenes share a fixed
        // face budget by reducing axial detail before reducing roundness.
        {
            SOKOBAN_PROFILE_SCOPE("Renderer.Prepare flame volumes");
            constexpr std::size_t flameFaceBudget = 24576;
            const std::size_t flameCount = std::max(frameData.flameVolumes.size(), std::size_t { 1 });
            const int maximumFlameRings = static_cast<int>(std::clamp(
                flameFaceBudget / flameCount / 16, std::size_t { 3 }, std::size_t { 36 }));
            for (const auto& volume : frameData.flameVolumes) {
                appendFlameVolume(volume, isoLayout, particles, maximumFlameRings);
            }
        }
        if (particles.size() > 1) {
            SOKOBAN_PROFILE_SCOPE("Renderer.Sort particles");
            // Sorting owned contiguous storage avoids the projection adapters
            // that add measurable CPU cost at Debug effect-stress counts.
            std::sort(
                particles.data(), particles.data() + particles.size(),
                [](const PreparedParticle& left, const PreparedParticle& right) {
                    if (left.drawOnTop != right.drawOnTop) {
                        return !left.drawOnTop;
                    }
                    if (left.drawOrder != right.drawOrder) {
                        return left.drawOrder < right.drawOrder;
                    }
                    return left.depth > right.depth;
                });
        }
    }

    const auto appendShadowFace = [&](const std::array<Vec3, 4>& vertices) {
        shadowFaces.push_back(vertices);
        shadowFaceBounds.push_back(aabbFromPoints(vertices));
    };
    for (std::size_t tileIndex = 0;
         tileIndex < frameData.tiles.size();
         ++tileIndex) {
        const RenderFrameData::Tile& tile = frameData.tiles[tileIndex];
        if (tile.isEditorPreview || tile.isResizePreview || tile.pickOnly ||
            isEnergyEffect(tile.effect)) {
            continue;
        }
        if (!tile.model.isCube()) {
            if (!tile.groundModule || tile.groundModuleSideMask != 0 || tile.groundModuleBottom) shadowModelIndices.push_back(tileIndex);
            // Rock assets contain the sides; the painted top belongs to the
            // tile renderer and must also close the body's shadow volume.
            if ((tile.groundTop || tile.effect == RenderSurfaceEffect::GroundSplat) &&
                groundChunkTileMask[tileIndex] == 0) {
                const auto* rim = groundRimSurfaces.surfaceForTileIndex(tileIndex);
                if (tile.groundModule) {
                    const auto surface = groundTileTopSurface(tile);
                    for (const auto& patch : surface.faces()) appendShadowFace(patch.vertices);
                } else if (tile.cliffWall) {
                    for (const auto& patch : cliffWallTopPatches(tile)) appendShadowFace(patch);
                } else if (rim) {
                    for (std::size_t i = 0; i < rim->count; ++i) {
                        appendShadowFace(rim->patches[i].vertices);
                    }
                } else {
                    const auto top = tileCorners(tile);
                    appendShadowFace({ top[4], top[5], top[6], top[7] });
                }
            }
            continue;
        }

        const std::array<Vec3, 8> corners =
            tile.groundBody ? groundBodyShadowCorners(tile) : tileCorners(tile);
        if (std::max(tile.height, 0.0f) <= 0.0f) {
            appendShadowFace(
                { corners[0], corners[1], corners[2], corners[3] });
            continue;
        }
        appendShadowFace(
            { corners[0], corners[1], corners[5], corners[4] });
        appendShadowFace(
            { corners[1], corners[2], corners[6], corners[5] });
        appendShadowFace(
            { corners[2], corners[3], corners[7], corners[6] });
        appendShadowFace(
            { corners[3], corners[0], corners[4], corners[7] });
        appendShadowFace(
            { corners[4], corners[5], corners[6], corners[7] });
    }
    for (const RenderFrameData::IsoFace& face : frameData.isoFaces) {
        if (face.castsShadows && !face.isResizePreview &&
            !isEnergyEffect(face.effect)) {
            appendShadowFace(face.vertices);
        }
    }

    pointShadowFaceCandidates = 0;
    pointShadowFacesInRange = 0;
    pointShadowFacesCulled = 0;
    for (PreparedPointShadowCasters& casters : pointShadowCasters) {
        casters.faceIndices.clear();
        casters.modelTileIndices.clear();
    }
    const std::size_t pointLightCount = std::min(
        frameData.lighting.pointLightCount,
        RenderFrameData::pointLightCapacity);
    for (std::size_t lightIndex = 0;
         lightIndex < pointLightCount;
         ++lightIndex) {
        const RenderFrameData::PointLight& light =
            frameData.lighting.pointLights[lightIndex];
        if (!light.castsShadows || light.intensity <= 0.0f ||
            light.range <= config::pointShadowNearPlane) {
            continue;
        }
        PreparedPointShadowCasters& casters =
            pointShadowCasters[lightIndex];
        casters.faceIndices.reserve(shadowFaces.size());
        casters.modelTileIndices.reserve(shadowModelIndices.size());
        pointShadowFaceCandidates +=
            static_cast<uint32_t>(shadowFaces.size());
        const Sphere influence { light.position, light.range };
        for (std::size_t faceIndex = 0;
             faceIndex < shadowFaceBounds.size();
             ++faceIndex) {
            if (!pointShadowRangeCulling ||
                intersects(shadowFaceBounds[faceIndex], influence)) {
                casters.faceIndices.push_back(faceIndex);
                ++pointShadowFacesInRange;
            } else {
                ++pointShadowFacesCulled;
            }
        }
        // Non-cube model bounds remain provisional until the loaded mesh AABB
        // joins the retained-renderable contract. Fail open rather than clip a
        // caster whose authored mesh extends outside its logical unit box.
        for (std::size_t tileIndex : shadowModelIndices) {
            if (!light.excludesShadowCaster(tileIndex)) {
                casters.modelTileIndices.push_back(tileIndex);
            }
        }
    }
}

namespace {

// Record a renderable and decide whether the main scene can see it.
//
// Was a lambda inside prepare() capturing scene, frameData, mainSceneFrustum
// and `this`. Those four are a context rather than four arguments, so they are
// one - which is what lets the isometric block below take the same object
// instead of the lambda.
struct RenderableCulling {
    PreparedRenderScene& scene;
    const RenderFrameData& frameData;
    const Frustum& mainSceneFrustum;
    bool enabled = false;
};

bool appendRenderable(
    const RenderableCulling& culling,
    PreparedRenderable renderable,
    bool boundsTrusted)
{
    if (renderable.boundsReused) {
        ++culling.scene.reusedRenderableBounds;
    } else {
        ++culling.scene.rebuiltRenderableBounds;
    }
    // An invalid or provisional bound must fail open. Non-cube model
    // records currently retain their authored unit transform rather than
    // the loaded mesh's local AABB, so they also remain visible until the
    // mesh bound becomes part of the persistent contract.
    renderable.mainSceneVisible =
        !culling.enabled ||
        culling.frameData.viewMode != RenderViewMode::Isometric3D ||
        !boundsTrusted ||
        !renderable.worldBounds.valid() ||
        intersects(culling.mainSceneFrustum, renderable.worldBounds);
    if (renderable.mainSceneVisible) {
        ++culling.scene.visibleRenderables;
    } else {
        ++culling.scene.culledRenderables;
    }
    culling.scene.renderables.push_back(renderable);
    return renderable.mainSceneVisible;
}

// One face of the isometric scene, as asked for rather than as positioned.
//
// This was a thirteen-parameter lambda inside prepare(), five of whose
// parameters were consecutive booleans - `false, false, water.isEditorPreview,
// water.pickable && !water.isEditorPreview, mainSceneVisible` was a real call
// site, and getting one of those wrong produces a face that is subtly wrong
// rather than a crash. Named fields cost nothing and the call sites now say
// which flag is which.
//
// A free function rather than a member because it needs nothing but the scene:
// the lambda captured by reference but used only `scene` out of everything in
// view, which is also what made it safe to lift out of prepare() at all.
struct IsoFaceRequest {
    std::array<Vec3, 4> vertices {};
    Vec3 normal {};
    Vec4 color {};
    GridPosition3 cell {};
    GridPosition pickBoundsCell {};
    bool blurBehind = false;
    bool showGrid = false;
    bool editorPreview = false;
    bool pickable = false;
    bool pickOutsideBoard = false;
    bool portalAperture = false;
    bool groundRimSurface = false;
    bool rockScratchGround = false;
    std::array<float, 4> groundRimWallCoverage {};
    bool drawable = false;
    Vec2 gridSize {};
    PreparedSurfaceMaterial material {};
    std::array<float, 4> waterOffshore {};
    uint32_t shorelineMask = 0;
    uint32_t streamDirection = 0;
    uint32_t streamBoundaryMask = 0;
    std::optional<GroundSplatTextures> groundSplat;
    GridPosition groundSplatOrigin {};
    uint32_t groundBodyFlags = 0;
    float groundBodyBase = 0.0f;
};

void appendIsoFace(PreparedRenderScene& scene, const IsoFaceRequest& request)
{
    if (!faceVisible(scene.isoLayout, request.vertices, request.normal)) {
        return;
    }
    PreparedIsoFace face {
        .normal = request.normal,
        .color = request.color,
        .cell = request.cell,
        .pickBoundsCell = request.pickBoundsCell,
        .blurBehind = request.blurBehind,
        .showGrid = request.showGrid,
        .isEditorPreview = request.editorPreview,
        .pickable = request.pickable,
        .pickOutsideBoard = request.pickOutsideBoard,
        .portalAperture = request.portalAperture,
        .groundRimSurface = request.groundRimSurface,
        .rockScratchGround = request.rockScratchGround,
        .groundRimWallCoverage = request.groundRimWallCoverage,
        .gridSize = request.gridSize,
        .worldOrigin = {
            request.vertices[0].x,
            request.vertices[0].y,
        },
        .worldHeight = request.vertices[0].z,
        .material = request.material,
        .waterOffshore = request.waterOffshore,
        .shorelineMask = request.shorelineMask,
        .streamDirection = request.streamDirection,
        .streamBoundaryMask = request.streamBoundaryMask,
        .depth = faceDepth(scene.isoLayout, request.vertices),
        .groundSplat = request.groundSplat,
        .groundSplatOrigin = request.groundSplatOrigin,
        .groundBodyFlags = request.groundBodyFlags,
        .groundBodyBase = request.groundBodyBase,
    };
    for (std::size_t i = 0; i < request.vertices.size(); ++i) {
        face.worldVertices[i] = request.vertices[i];
        face.vertices[i] = IsoScenePreparer::projectIsoPoint(
            scene.isoLayout, scene.renderExtent, request.vertices[i]);
        face.clipW[i] = std::max(
            dot(
                subtract(request.vertices[i], scene.isoLayout.cameraPosition),
                scene.isoLayout.cameraForward),
            0.001f);
    }
    const std::size_t index = scene.isoFaces.size();
    scene.isoFaces.push_back(face);
    if (request.drawable) {
        (request.blurBehind || request.material == PreparedSurfaceMaterial::ResizePreview ||
                request.material == PreparedSurfaceMaterial::Water ||
                isEnergyMaterial(request.material)
                ? scene.translucentFaceIndices
                : scene.opaqueFaceIndices)
            .push_back(index);
    }
    if (request.pickable) {
        scene.pickFaceIndices.push_back(index);
    }
}

// Tile faces: the five faces of every tile in the frame, each with the
// material, pick bounds and grid overlay that tile asks for.
//
// A free function because it needs nothing but the scene and the frame. Only
// the water step below records renderables, so only that one has to stay a
// member.
void appendTileFaces(
    PreparedRenderScene& scene, const RenderFrameData& frameData,
    const GroundRimSurfaceCache& groundRimSurfaces)
{
    static constexpr GroundRimSurface emptyRim {};
    for (std::size_t tileIndex = 0;
         tileIndex < frameData.tiles.size();
         ++tileIndex) {
        const RenderFrameData::Tile& tile = frameData.tiles[tileIndex];
        const bool mainSceneVisible =
            scene.renderables[tileIndex].mainSceneVisible;
        const bool chunked = scene.groundChunkTileMask[tileIndex] != 0;
        const float width = tile.size.x;
        const float depth = tile.size.y;
        const float height = std::max(tile.pickHeight.value_or(tile.height), 0.0f);
        const bool drawCube = tile.model.isCube() && !tile.pickOnly && !tile.groundBody;
        const bool moduleTop = (tile.cliffWall || tile.groundModule) && !tile.model.isCube();
        const bool drawTop = !chunked && !tile.pickOnly &&
            (drawCube || tile.groundTop || tile.effect == RenderSurfaceEffect::GroundSplat);
        // Authored model transforms describe how mesh-local coordinates
        // reach the world, but their unit cube is not necessarily the
        // model's logical editor hit box. Model-backed editor objects such
        // as selector flags carry an explicit centered position/size/
        // height for picking, so use that volume for their invisible
        // faces while leaving their visual transform untouched.
        const std::array<Vec3, 8> corners = tile.pickHeight
            ? logicalTileCorners(tile, tile.pickHeight)
            : drawCube ? tileCorners(tile) : logicalTileCorners(tile);
        const bool pickable =
            tile.pickable &&
            !tile.isEditorPreview && !tile.isResizePreview &&
            !isEnergyEffect(tile.effect);
        const PreparedSurfaceMaterial tileMaterial =
            tile.isResizePreview ? PreparedSurfaceMaterial::ResizePreview
            : energyMaterialOrStandard(tile.effect);
        // Splatting is a top-surface treatment; rocky sides use their own
        // glTF geometry and materials without affecting the painted surface.
        const PreparedSurfaceMaterial topMaterial =
            !tile.isResizePreview && tile.effect == RenderSurfaceEffect::GroundSplat && !tile.pickOnly
            ? PreparedSurfaceMaterial::GroundSplat
            : tileMaterial;
        const bool rockScratchGround = tile.groundTop && !tile.cliffWall && !tile.groundBodyCliff;
        const auto* cachedRim = groundRimSurfaces.surfaceForTileIndex(tileIndex);
        const GroundRimSurface& rim = cachedRim ? *cachedRim : emptyRim;
        // Visual scaling can move an edge tile's origin into the neighboring
        // cell. Bounds checks belong to its authored cell, even when its
        // rendered geometry extends beyond the board.
        const GridPosition pickBoundsCell { tile.cell.x, tile.cell.y };

        // What every face of this tile carries.
        const IsoFaceRequest tileFace {
            .color = tile.color,
            .cell = tile.cell,
            .pickBoundsCell = pickBoundsCell,
            .blurBehind = tile.blurBehind,
            .showGrid = tile.showGrid,
            .editorPreview = tile.isEditorPreview,
            .pickable = pickable,
        };
        // A face of the tile's logical box. Only these extend picking past
        // the board and mark a portal aperture.
        const auto boxFace = [&](
            const std::array<std::size_t, 4>& corner,
            Vec3 normal,
            Vec2 gridSize) {
            IsoFaceRequest face = tileFace;
            face.vertices = {
                corners[corner[0]], corners[corner[1]],
                corners[corner[2]], corners[corner[3]]
            };
            face.normal = normal;
            face.pickOutsideBoard = tile.pickOutsideBoard;
            face.portalAperture = tile.portalAperture;
            face.gridSize = gridSize;
            return face;
        };
        // The painted top surface: the flat face, the box top, and the
        // sloped patches that replace it on rims and ground modules.
        const auto withTopSurface = [&](IsoFaceRequest face) {
            face.rockScratchGround = rockScratchGround;
            face.groundSplat = tile.groundSplat;
            face.groundSplatOrigin = tile.groundSplatOrigin;
            return face;
        };
        const auto appendTopPatch = [&](
            const std::array<Vec3, 4>& vertices,
            Vec3 normal,
            const std::array<float, 4>& wallCoverage) {
            IsoFaceRequest face = withTopSurface(tileFace);
            face.vertices = vertices;
            face.normal = normal;
            face.groundRimSurface = true;
            face.groundRimWallCoverage = wallCoverage;
            face.drawable = drawTop && mainSceneVisible;
            face.gridSize = { width, depth };
            face.material = topMaterial;
            appendIsoFace(scene, face);
        };

        if (height <= 0.0f) {
            IsoFaceRequest face = withTopSurface(boxFace(
                { 0, 1, 2, 3 }, { 0.0f, 0.0f, 1.0f }, { width, depth }));
            face.drawable = drawTop && mainSceneVisible && !moduleTop;
            face.material = topMaterial;
            appendIsoFace(scene, face);
        } else {
            struct Side {
                std::array<std::size_t, 4> corner;
                Vec3 normal;
                float span;
            };
            const std::array<Side, 4> sides {{
                { { 0, 1, 5, 4 }, { 0.0f, -1.0f, 0.0f }, width },
                { { 1, 2, 6, 5 }, { 1.0f, 0.0f, 0.0f }, depth },
                { { 2, 3, 7, 6 }, { 0.0f, 1.0f, 0.0f }, width },
                { { 3, 0, 4, 7 }, { -1.0f, 0.0f, 0.0f }, depth },
            }};
            for (const Side& side : sides) {
                IsoFaceRequest face =
                    boxFace(side.corner, side.normal, { side.span, height });
                face.drawable = drawCube && mainSceneVisible;
                face.material = tileMaterial;
                appendIsoFace(scene, face);
            }
            IsoFaceRequest top = withTopSurface(boxFace(
                { 4, 5, 6, 7 }, { 0.0f, 0.0f, 1.0f }, { width, depth }));
            top.drawable =
                drawTop && mainSceneVisible && rim.count == 0 && !moduleTop &&
                // Nothing displaces a top that is walled in all round.
                (!tile.groundBody || tile.groundBodyNeighbors == 0xff);
            // Keep the logical box for tile selection, but paint picking
            // must hit the actual sloped surface rather than this plane.
            top.material = rim.count == 0 && !chunked && !moduleTop
                ? topMaterial : PreparedSurfaceMaterial::Standard;
            appendIsoFace(scene, top);
            for (std::size_t i = 0; !chunked && !moduleTop && i < rim.count; ++i) {
                const auto& patch = rim.patches[i];
                appendTopPatch(patch.vertices, patch.normal, patch.wallCoverage);
            }
        }

        if (tile.groundBody && !tile.pickOnly) {
            const auto appendBodyFace = [&](
                const std::array<Vec3, 4>& vertices, Vec3 normal, GroundBodyFace side, bool fringe) {
                IsoFaceRequest face = withTopSurface(tileFace);
                face.vertices = vertices;
                face.normal = normal;
                face.pickable = false;
                face.drawable = mainSceneVisible;
                face.gridSize = { width, depth };
                face.material = PreparedSurfaceMaterial::GroundBody;
                face.groundBodyFlags = packGroundBodyFlags(tile.groundBodyNeighbors, side,
                    tile.groundBodyCapped, tile.groundBodyCliff, fringe, tile.groundSplat->body,
                    fringe && (tile.groundBodyAbutted & (1U << (static_cast<uint32_t>(side) - 1U))) != 0,
                    tile.groundBodyMet, tile.groundBodyBlendBelow);
                face.groundBodyBase = tile.baseElevation;
                appendIsoFace(scene, face);
            };
            const auto box = logicalTileCorners(tile);
            if (tile.groundBodyNeighbors != 0xff) {
                appendBodyFace({ box[4], box[5], box[6], box[7] }, { 0, 0, 1 }, GroundBodyFace::Top, false);
            }
            struct BodySide {
                std::size_t first;
                std::size_t second;
                Vec3 normal;
                GroundBodyFace face;
            };
            static constexpr std::array<BodySide, 4> bodySides {{
                { 0, 1, { 0, -1, 0 }, GroundBodyFace::North },
                { 1, 2, { 1, 0, 0 }, GroundBodyFace::East },
                { 2, 3, { 0, 1, 0 }, GroundBodyFace::South },
                { 3, 0, { -1, 0, 0 }, GroundBodyFace::West },
            }};
            for (std::size_t side = 0; side < bodySides.size(); ++side) {
                if (tile.groundBodyNeighbors & (1U << side)) continue;
                const auto& [first, second, normal, bodyFace] = bodySides[side];
                appendBodyFace({ box[first], box[second], box[second + 4], box[first + 4] },
                    normal, bodyFace, false);
                if (!tile.groundModuleBottom) continue;
                Vec3 lowFirst = box[first];
                Vec3 lowSecond = box[second];
                lowFirst.z -= groundBodyFringeDepth;
                lowSecond.z -= groundBodyFringeDepth;
                appendBodyFace({ lowFirst, lowSecond, box[second], box[first] }, normal, bodyFace, true);
            }
        }

        if (moduleTop && !chunked && !tile.pickOnly) {
            if (tile.groundModule) {
                const auto surface = groundTileTopSurface(tile);
                for (const auto& patch : surface.faces()) {
                    appendTopPatch(
                        patch.vertices, patch.normal, patch.wallCoverage);
                }
            } else {
                for (const auto& patch : cliffWallTopPatches(tile)) {
                    appendTopPatch(patch, { 0, 0, 1 }, {});
                }
            }
        }

        if (!tile.model.isCube() && !tile.pickOnly && mainSceneVisible &&
            (!tile.groundModule || tile.groundModuleSideMask != 0 || tile.groundModuleBottom)) {
            (tile.isResizePreview || tile.blurBehind || tile.color.w < 1.0f ||
                    isEnergyEffect(tile.effect)
                    ? scene.translucentModelIndices
                    : scene.opaqueModelIndices)
                .push_back(tileIndex);
        }
    }
}

// Authored isometric faces: projected into the same face list as the tiles,
// and visible on the same terms as the renderable that carries them.
void appendSourceIsoFaces(
    PreparedRenderScene& scene, const RenderFrameData& frameData)
{
    for (std::size_t sourceIndex = 0;
         sourceIndex < frameData.isoFaces.size();
         ++sourceIndex) {
        const RenderFrameData::IsoFace& source =
            frameData.isoFaces[sourceIndex];
        const Vec3 normal = normalize(cross(
            subtract(source.vertices[1], source.vertices[0]),
            subtract(source.vertices[2], source.vertices[0])));
        PreparedIsoFace face {
            .normal = normal,
            .color = source.color,
            .material =
                source.isResizePreview ? PreparedSurfaceMaterial::ResizePreview
                : energyMaterialOrStandard(source.effect),
            .depth = faceDepth(scene.isoLayout, source.vertices),
        };
        for (std::size_t i = 0; i < source.vertices.size(); ++i) {
            face.worldVertices[i] = source.vertices[i];
            face.vertices[i] = IsoScenePreparer::projectIsoPoint(
                scene.isoLayout, scene.renderExtent, source.vertices[i]);
        }
        const std::size_t renderableIndex =
            frameData.tiles.size() + sourceIndex;
        if (scene.renderables[renderableIndex].mainSceneVisible) {
            (source.translucent || source.isResizePreview ||
                    isEnergyMaterial(face.material)
                    ? scene.translucentFaceIndices
                    : scene.opaqueFaceIndices)
                .push_back(scene.isoFaces.size());
        }
        scene.isoFaces.push_back(face);
    }
}

// The order the recorder draws the finished face lists in. Runs last, once
// every face is in.
void orderIsoFaces(PreparedRenderScene& scene, bool opaqueFrontToBackSort)
{
    auto fartherFirst = [&](std::size_t left, std::size_t right) {
        return scene.isoFaces[left].depth > scene.isoFaces[right].depth;
    };
    auto nearerFirst = [&](std::size_t left, std::size_t right) {
        return scene.isoFaces[left].depth < scene.isoFaces[right].depth;
    };
    // Opaque geometry draws nearest first so the depth test rejects
    // occluded fragments before they are shaded. Back-to-front is the
    // painter's-algorithm order, which guarantees the opposite: every
    // hidden surface is shaded and then overwritten. Picking is unaffected
    // - it walks pickFaceIndices, which is unsorted and compares depth
    // explicitly.
    //
    // Two things make the opaque order matter anyway, and front-to-back
    // has to handle both or it silently breaks geometry that the
    // painter's order was covering for:
    //
    // 1. A face in this list may carry a sub-1.0 alpha - the editor's
    //    ladder-rung preview does. Those blend, and they write depth.
    //    Drawn front to back, such a face writes depth before the
    //    geometry behind it is drawn, so it blends against the
    //    background instead of against that geometry, and the result is
    //    a hole rather than a tint. They are partitioned off and drawn
    //    last, farthest first, which is the order the whole list used to
    //    be in.
    // 2. Coincident fully opaque surfaces are resolved by the depth
    //    test, and LESS_OR_EQUAL hands the pixel to whichever drew last.
    //    Reversing the order therefore reverses every tie. The recorder
    //    answers that by running this prefix on LESS; the partition is
    //    what tells it where the prefix ends.
    if (opaqueFrontToBackSort) {
        const auto blendedBegin = std::stable_partition(
            scene.opaqueFaceIndices.begin(),
            scene.opaqueFaceIndices.end(),
            [&scene](std::size_t index) {
                return scene.isoFaces[index].color.w >= 1.0f;
            });
        std::sort(
            scene.opaqueFaceIndices.begin(), blendedBegin, nearerFirst);
        std::sort(
            blendedBegin, scene.opaqueFaceIndices.end(), fartherFirst);
        scene.opaqueBlendedFirst = static_cast<std::size_t>(
            blendedBegin - scene.opaqueFaceIndices.begin());
    } else {
        // Legacy order: one back-to-front list, blended faces left
        // interleaved, and no LESS prefix for the recorder to apply.
        std::ranges::sort(scene.opaqueFaceIndices, fartherFirst);
        scene.opaqueBlendedFirst = scene.opaqueFaceIndices.size();
    }
    // Composite the portal opening over its diffuse energy. Otherwise the
    // axial sheets paint their intersections across the nearly black core.
    // Keep ordinary translucency, and openings amongst themselves, in depth
    // order. Opaque-world depth testing still occludes every effect.
    std::ranges::sort(scene.translucentFaceIndices,
        [&](std::size_t left, std::size_t right) {
            const bool leftOpening =
                scene.isoFaces[left].material == PreparedSurfaceMaterial::PortalEnergy;
            const bool rightOpening =
                scene.isoFaces[right].material == PreparedSurfaceMaterial::PortalEnergy;
            if (leftOpening != rightOpening) return !leftOpening;
            return fartherFirst(left, right);
        });
}

} // namespace

// Water tops and their exposed sides share one set of culling bounds.
//
// This stays a member because it records water through reconcileRenderable,
// which owns the per-kind caches and identity counter.
void IsoScenePreparer::appendWaterFaces(
    PreparedRenderScene& scene,
    const RenderFrameData& frameData,
    const Frustum& mainSceneFrustum) const
{
    // What every renderable is culled against, rebuilt here rather than
    // passed in: RenderableCulling is file-local, and keeping it that way is
    // what lets this take three ordinary arguments the header can name.
    const RenderableCulling culling {
        scene,
        frameData,
        mainSceneFrustum,
        frustumCulling_,
    };
    for (const RenderFrameData::WaterSurface& water :
         frameData.waterSurfaces) {
        const std::size_t waterIndex = static_cast<std::size_t>(
            &water - frameData.waterSurfaces.data());
        float left = water.position.x;
        float top = water.position.y;
        float right = left + water.size.x;
        float bottom = top + water.size.y;

        // The exterior strips are deliberately excluded from camera fit,
        // but still need to reach every visible ray/plane intersection.
        // Extending only these large, non-pickable strips preserves the
        // authored shoreline cells while avoiding a far-edge seam at
        // wide aspect ratios or low camera pitches.
        if (!water.pickable && !water.isResizePreview &&
            (water.size.x > 1.0f || water.size.y > 1.0f)) {
            const PlaneFootprint footprint = visiblePlaneFootprint(
                scene.isoLayout,
                scene.renderExtent,
                water.elevation);
            if (footprint.valid) {
                const float boardRight =
                    static_cast<float>(frameData.boardWidth);
                const float boardBottom =
                    static_cast<float>(frameData.boardHeight);
                if (right <= -1.0f) {
                    left = std::min(left, footprint.left);
                    top = std::min(top, footprint.top);
                    bottom = std::max(bottom, footprint.bottom);
                } else if (left >= boardRight + 1.0f) {
                    right = std::max(right, footprint.right);
                    top = std::min(top, footprint.top);
                    bottom = std::max(bottom, footprint.bottom);
                } else if (bottom <= -1.0f) {
                    // The left/right continuations own the exterior corners
                    // and already reach the full visible Y range. Extending
                    // this strip in X would shade those corners twice.
                    top = std::min(top, footprint.top);
                } else if (top >= boardBottom + 1.0f) {
                    bottom = std::max(bottom, footprint.bottom);
                }
            }
        }
        const std::array<Vec3, 4> waterVertices {
                Vec3 { left, top, water.elevation },
                Vec3 { right, top, water.elevation },
                Vec3 { right, bottom, water.elevation },
                Vec3 { left, bottom, water.elevation },
        };
        const std::array<Vec3, 2> bounds {
            Vec3 { left, top, water.exposedSides ? water.sideBaseElevation : water.elevation },
            waterVertices[2],
        };
        const bool mainSceneVisible = appendRenderable(culling,
            reconcileRenderable(
                PreparedRenderable::Kind::WaterSurface,
                waterIndex,
                bounds,
                water.cell,
                cubeModel,
                0,
                water.shorelineMask),
            true);
        appendIsoFace(scene, {
            .vertices = waterVertices,
            .normal = { 0.0f, 0.0f, 1.0f },
            .color = water.color,
            .cell = water.cell,
            .pickBoundsCell = {
                static_cast<int>(std::floor(left + 0.0001f)),
                static_cast<int>(std::floor(top + 0.0001f)),
                },
            .blurBehind = false,
            .showGrid = false,
            .editorPreview = water.isEditorPreview,
            .pickable = water.pickable && !water.isEditorPreview && !water.isResizePreview,
            .drawable = mainSceneVisible,
            .gridSize = { right - left, bottom - top },
            .material = water.isResizePreview ? PreparedSurfaceMaterial::ResizePreview
                                             : PreparedSurfaceMaterial::Water,
            .waterOffshore = water.offshore,
            .shorelineMask = water.shorelineMask,
            .streamDirection = water.streamDirection,
            .streamBoundaryMask = water.streamBoundaryMask,
        });
        if (!water.exposedSides) continue;
        constexpr std::array<Vec3, 4> normals {{
            { 0, -1, 0 }, { 1, 0, 0 }, { 0, 1, 0 }, { -1, 0, 0 },
        }};
        for (std::size_t side = 0; side < waterVertices.size(); ++side) {
            if ((water.exposedSides & (1U << side)) == 0) continue;
            const Vec3 a = waterVertices[side];
            const Vec3 b = waterVertices[(side + 1) % waterVertices.size()];
            appendIsoFace(scene, {
                .vertices = { Vec3 { a.x, a.y, water.sideBaseElevation },
                              Vec3 { b.x, b.y, water.sideBaseElevation }, b, a },
                .normal = normals[side],
                .color = water.color,
                .cell = water.cell,
                .editorPreview = water.isEditorPreview,
                .drawable = mainSceneVisible,
                .gridSize = { side % 2 == 0 ? water.size.x : water.size.y,
                              water.elevation - water.sideBaseElevation },
                .material = water.isResizePreview ? PreparedSurfaceMaterial::ResizePreview
                                                 : PreparedSurfaceMaterial::Water,
            });
        }
    }
}
void IsoScenePreparer::prepare(
    const RenderFrameData& frameData,
    Vec2 renderExtent,
    PreparedRenderScene& scene,
    TaskSystem* auxiliaryTasks) const
{
    SOKOBAN_PROFILE_SCOPE("Renderer.Prepare scene");
    scene.isoFaces.clear();
    scene.opaqueFaceIndices.clear();
    scene.opaqueBlendedFirst = 0;
    scene.translucentFaceIndices.clear();
    scene.pickFaceIndices.clear();
    scene.opaqueModelIndices.clear();
    scene.translucentModelIndices.clear();
    scene.renderables.clear();
    scene.frustumCullingEnabled = frustumCulling_;
    scene.reusedRenderableBounds = 0;
    scene.rebuiltRenderableBounds = 0;
    scene.visibleRenderables = 0;
    scene.culledRenderables = 0;
    scene.renderExtent = {
        std::max(renderExtent.x, 1.0f),
        std::max(renderExtent.y, 1.0f),
    };
    scene.tileLayout = calculateTileLayout(frameData, scene.renderExtent);
    scene.isoLayout = calculateIsoLayout(frameData, scene.renderExtent);
    scene.shadowLayout = calculateShadowLayout(frameData);
    const Frustum mainSceneFrustum = frustumFromViewProjection(
        isoClipFromWorld(scene.isoLayout, scene.renderExtent));
    scene.hasTranslucentContent = false;

    // Resolve all owning geometry before workers read it. Paint/material and
    // projection state still comes from this frame, never from the cache.
    {
        SOKOBAN_PROFILE_SCOPE("Renderer.Update ground rim surfaces");
        groundRimSurfaceCache_.update(frameData.tiles, frameData.processedGroundArtifact.get());
    }
    scene.reusedGroundRimSurfaces = static_cast<uint32_t>(
        groundRimSurfaceCache_.reusedSurfaceCount());
    scene.generatedGroundRimSurfaces = static_cast<uint32_t>(
        groundRimSurfaceCache_.generatedSurfaceCount());
    scene.groundRimSurfaceCacheHits = groundRimSurfaceCache_.hitCount();
    scene.groundRimSurfaceCacheRebuilds = groundRimSurfaceCache_.rebuildCount();
    scene.groundRimSurfaceCacheBytes = groundRimSurfaceCache_.capacityBytes();
    scene.bakedGroundRimSurfaces = static_cast<uint32_t>(
        groundRimSurfaceCache_.bakedSurfaceCount());
    scene.importedGroundRimSurfaces = static_cast<uint32_t>(
        groundRimSurfaceCache_.importedSurfaceCount());
    scene.groundRimArtifactImports = groundRimSurfaceCache_.bakedImportCount();
    prepareGroundChunkDraws(scene, frameData, groundChunkTileOrder_);

    const auto prepareAuxiliary = [
                                      &frameData,
                                      &scene,
                                      this] {
        prepareAuxiliaryGeometry(
            frameData,
            groundRimSurfaceCache_,
            scene.groundChunkTileMask,
            scene.isoLayout,
            scene.particles,
            scene.shadowFaces,
            scene.shadowFaceBounds,
            scene.shadowModelIndices,
            scene.pointShadowCasters,
            scene.pointShadowFaceCandidates,
            scene.pointShadowFacesInRange,
            scene.pointShadowFacesCulled,
            pointShadowRangeCulling_);
    };
    using AuxiliaryTask =
        TaskSystem::ScopedTask<decltype(prepareAuxiliary)>;
    std::optional<AuxiliaryTask> auxiliaryTask;
    if (auxiliaryTasks) {
        auxiliaryTask.emplace(*auxiliaryTasks, prepareAuxiliary);
    } else {
        prepareAuxiliary();
    }

    const std::size_t rimFaceReserve = groundRimSurfaceCache_.surfaceCount() *
        GroundRimSurface::capacity;
    const std::size_t moduleFaceReserve = moduleTopFaceReserve(frameData.tiles);
    scene.isoFaces.reserve(
        frameData.tiles.size() * 5 + rimFaceReserve + moduleFaceReserve + frameData.waterSurfaces.size());
    scene.opaqueFaceIndices.reserve(frameData.tiles.size() * 3 + rimFaceReserve + moduleFaceReserve);
    scene.translucentFaceIndices.reserve(
        frameData.tiles.size() + moduleFaceReserve + frameData.waterSurfaces.size());
    scene.pickFaceIndices.reserve(
        frameData.tiles.size() * 3 + rimFaceReserve + moduleFaceReserve + frameData.waterSurfaces.size());
    scene.renderables.reserve(
        frameData.tiles.size() + frameData.waterSurfaces.size() +
        frameData.isoFaces.size());

    tileRenderableCache_.resize(frameData.tiles.size());
    waterRenderableCache_.resize(frameData.waterSurfaces.size());
    isoFaceRenderableCache_.resize(frameData.isoFaces.size());

    // What every renderable is culled against. Bundled because the three
    // references and the flag travel together to every caller, including the
    // isometric block below.
    const RenderableCulling culling {
        scene,
        frameData,
        mainSceneFrustum,
        frustumCulling_,
    };
    for (std::size_t tileIndex = 0;
         tileIndex < frameData.tiles.size();
         ++tileIndex) {
        const RenderFrameData::Tile& tile = frameData.tiles[tileIndex];
        const std::array<Vec3, 8> boundsCorners = tileCorners(tile);
        appendRenderable(culling,
            reconcileRenderable(
                PreparedRenderable::Kind::Tile,
                tileIndex,
                boundsCorners,
                tile.renderableId == 0 ? tile.cell : GridPosition3 {},
                tile.model,
                tile.renderableId,
                static_cast<uint32_t>(tile.effect)),
            tile.model.isCube());
    }
    for (std::size_t faceIndex = 0;
         faceIndex < frameData.isoFaces.size();
         ++faceIndex) {
        const RenderFrameData::IsoFace& face = frameData.isoFaces[faceIndex];
        appendRenderable(culling,
            reconcileRenderable(
                PreparedRenderable::Kind::IsoFace,
                faceIndex,
                face.vertices,
                {},
                cubeModel,
                0,
                static_cast<uint32_t>(face.effect)),
            true);
    }

    for (auto& draw : scene.groundChunkDraws) {
        // Unlike the provisional rock-model bounds, these bounds enclose the
        // actual immutable cap vertices. Keep every participating chunk for
        // shadows and picking; only its main-scene draw is culled.
        const Aabb bounds = scene.groundChunks->chunks[draw.chunkIndex].bounds;
        const bool finiteBounds =
            std::isfinite(bounds.minimum.x) && std::isfinite(bounds.minimum.y) &&
            std::isfinite(bounds.minimum.z) && std::isfinite(bounds.maximum.x) &&
            std::isfinite(bounds.maximum.y) && std::isfinite(bounds.maximum.z);
        draw.mainSceneVisible = !frustumCulling_ || !bounds.valid() ||
            !finiteBounds || intersects(mainSceneFrustum, bounds);
    }

    if (frameData.viewMode == RenderViewMode::Isometric3D) {
        appendTileFaces(scene, frameData, groundRimSurfaceCache_);
        appendWaterFaces(scene, frameData, mainSceneFrustum);
        appendSourceIsoFaces(scene, frameData);
        orderIsoFaces(scene, opaqueFrontToBackSort_);
    }
    if (auxiliaryTask) {
        auxiliaryTask->finish();
    }
    scene.hasTranslucentContent =
        !scene.translucentFaceIndices.empty() ||
        !scene.translucentModelIndices.empty() ||
        !scene.particles.empty() ||
        !frameData.debugItemOutlines.empty() || !frameData.debugItemLinks.empty() ||
        (frameData.showOccludedEntities && frameData.viewMode == RenderViewMode::Isometric3D);
}

namespace {

struct GridFaceHit {
    GridPosition3 cell;
    bool portalAperture;
};

std::optional<GridFaceHit> pickNearestGridFace(
    const PreparedRenderScene& scene,
    Vec2 pixelPosition,
    Vec2 outputExtent,
    uint32_t boardWidth,
    uint32_t boardHeight,
    uint32_t gridPickBorder,
    bool allowNeighboringPortals)
{
    if (outputExtent.x <= 0.0f || outputExtent.y <= 0.0f) {
        return std::nullopt;
    }

    std::optional<GridFaceHit> picked;
    float pickedDepth = std::numeric_limits<float>::max();
    const int pickBorder = static_cast<int>(gridPickBorder);
    const auto considerFace = [&](const PreparedIsoFace& face) {
        if (!face.pickable) return;
        const bool outsideBoard = face.pickBoundsCell.x < -pickBorder ||
            face.pickBoundsCell.y < -pickBorder ||
            face.pickBoundsCell.x >= static_cast<int>(boardWidth) + pickBorder ||
            face.pickBoundsCell.y >= static_cast<int>(boardHeight) + pickBorder;
        if (outsideBoard && !face.pickOutsideBoard && !(allowNeighboringPortals && face.portalAperture)) return;
        std::array<Vec3, 4> pixelQuad {};
        std::array<Vec2, 4> pixelQuad2D {};
        for (std::size_t i = 0; i < face.vertices.size(); ++i) {
            const Vec3 clip = face.vertices[i];
            pixelQuad[i] = {
                (clip.x + 1.0f) * 0.5f * outputExtent.x,
                (1.0f - clip.y) * 0.5f * outputExtent.y,
                clip.z,
            };
            pixelQuad2D[i] = { pixelQuad[i].x, pixelQuad[i].y };
        }
        if (!(pointInTriangle(
                  pixelPosition,
                  pixelQuad2D[0],
                  pixelQuad2D[1],
                  pixelQuad2D[2]) ||
                pointInTriangle(
                    pixelPosition,
                    pixelQuad2D[0],
                    pixelQuad2D[2],
                    pixelQuad2D[3]))) {
            return;
        }
        const std::optional<float> depth =
            pointDepthInQuad(pixelPosition, pixelQuad);
        if (!depth || *depth >= pickedDepth) return;
        picked = GridFaceHit { face.cell, face.portalAperture };
        pickedDepth = *depth;
    };
    for (std::size_t faceIndex : scene.pickFaceIndices) {
        considerFace(scene.isoFaces[faceIndex]);
    }
    visitGroundChunkPickFaces(scene, considerFace);
    return picked;
}

} // namespace

std::optional<GridPosition3> IsoScenePreparer::pickGridCell(
    const PreparedRenderScene& scene, Vec2 pixelPosition, Vec2 outputExtent,
    uint32_t boardWidth, uint32_t boardHeight, uint32_t gridPickBorder) const
{
    const auto hit = pickNearestGridFace(
        scene, pixelPosition, outputExtent, boardWidth, boardHeight, gridPickBorder, false);
    return hit ? std::optional { hit->cell } : std::nullopt;
}

std::optional<GridPosition3> IsoScenePreparer::pickPortalCell(
    const PreparedRenderScene& scene, Vec2 pixelPosition, Vec2 outputExtent,
    uint32_t boardWidth, uint32_t boardHeight, uint32_t gridPickBorder)
{
    const auto hit = pickNearestGridFace(
        scene, pixelPosition, outputExtent, boardWidth, boardHeight, gridPickBorder, true);
    return hit && hit->portalAperture ? std::optional { hit->cell } : std::nullopt;
}

std::optional<GridPosition3> IsoScenePreparer::pickGridCellOnPlane(
    const PreparedRenderScene& scene, Vec2 pixelPosition, Vec2 outputExtent, int layer)
{
    if (layer < 0 ||
        !(pixelPosition.x >= 0.0f && pixelPosition.y >= 0.0f &&
            pixelPosition.x < outputExtent.x && pixelPosition.y < outputExtent.y)) {
        return std::nullopt;
    }
    const Vec2 clip {
        2.0f * pixelPosition.x / outputExtent.x - 1.0f,
        1.0f - 2.0f * pixelPosition.y / outputExtent.y,
    };
    const auto point = worldPointOnIsoPlane(
        scene.isoLayout, scene.renderExtent, clip, static_cast<float>(layer) + 1.0f);
    if (!point) return std::nullopt;
    const double x = std::floor(static_cast<double>(point->x));
    const double y = std::floor(static_cast<double>(point->y));
    constexpr double minCoordinate = std::numeric_limits<int>::min();
    constexpr double maxCoordinate = std::numeric_limits<int>::max();
    if (!(x >= minCoordinate && x <= maxCoordinate && y >= minCoordinate && y <= maxCoordinate)) {
        return std::nullopt;
    }
    return GridPosition3 { static_cast<int>(x), static_cast<int>(y), layer };
}

std::optional<Vec3> IsoScenePreparer::pickGroundPoint(
    const PreparedRenderScene& scene,
    Vec2 pixelPosition,
    Vec2 outputExtent) const
{
    if (outputExtent.x <= 0.0f || outputExtent.y <= 0.0f) {
        return std::nullopt;
    }

    std::optional<Vec3> picked;
    float pickedDepth = std::numeric_limits<float>::max();
    // Every face, not just scene.pickFaceIndices: that list excludes editor
    // previews, which is right for tile editing but wrong here. Ground on a
    // layer other than the active one is drawn as a preview, and painting its
    // texture has nothing to do with which tile layer is being edited - the
    // ground you can see is the ground you can paint.
    const auto considerFace = [&](const PreparedIsoFace& face) {
        // Only splattable tops are paintable. Block sides, non-ground tiles
        // and the editor's invisible pick planes all carry a different
        // material, and a brush stroke on them has nowhere to go.
        if (face.material != PreparedSurfaceMaterial::GroundSplat) {
            return;
        }

        std::array<Vec3, 4> pixelQuad {};
        std::array<Vec2, 4> pixelQuad2D {};
        for (std::size_t i = 0; i < face.vertices.size(); ++i) {
            const Vec3 clip = face.vertices[i];
            pixelQuad[i] = {
                (clip.x + 1.0f) * 0.5f * outputExtent.x,
                (1.0f - clip.y) * 0.5f * outputExtent.y,
                clip.z,
            };
            pixelQuad2D[i] = { pixelQuad[i].x, pixelQuad[i].y };
        }

        const std::optional<float> depth =
            pointDepthInQuad(pixelPosition, pixelQuad);
        if (!depth || *depth >= pickedDepth) {
            return;
        }
        const std::optional<Vec3> worldPoint = worldPointInQuad(
            pixelPosition, pixelQuad2D, face.clipW, face.worldVertices);
        if (!worldPoint) {
            return;
        }

        picked = worldPoint;
        pickedDepth = *depth;
    };
    for (const PreparedIsoFace& face : scene.isoFaces) {
        considerFace(face);
    }
    visitGroundChunkPickFaces(scene, considerFace);
    return picked;
}

} // namespace sokoban
