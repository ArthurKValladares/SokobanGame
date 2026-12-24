#include "engine/EditorInteraction.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace sokoban {
namespace {

constexpr float brushPreviewAlpha = 0.72f;

constexpr std::array<Vec3, 3> axisDirections {
    Vec3 { 1.0f, 0.0f, 0.0f },
    Vec3 { 0.0f, 1.0f, 0.0f },
    Vec3 { 0.0f, 0.0f, 1.0f },
};

// Which way a point lies that is a part of the way round a circle.
Vec2 roundCircle(std::size_t segment, std::size_t segments)
{
    const float angle = static_cast<float>(segment) *
        twoPi / static_cast<float>(segments);
    return { std::cos(angle), std::sin(angle) };
}

} // namespace

bool EditorInteraction::adjustBrush(
    SplatBrush& brush, SplatTextureSwap& textures, const InputRouter::EditorInput& keys)
{
    textures.follow(brush.color);
    if (keys.brushSizeStep) {
        stepSplatBrush(brush, SplatBrushField::Radius, keys.brushSizeStep);
    } else if (keys.brushHardnessStep) {
        stepSplatBrush(brush, SplatBrushField::Hardness, keys.brushHardnessStep * 2);
    } else if (keys.swapBrushTexturePressed) {
        brush.color = textures.other;
    } else if (keys.recentTileSlot) {
        // The slots past the textures do nothing here.
        if (*keys.recentTileSlot < SplatCanvas::layerCount)
            brush.color = static_cast<SplatBrush::Color>(*keys.recentTileSlot);
    } else if (keys.rotateTilePressed) {
        turnSplatBrush(brush, splatBrushField(SplatBrushField::Angle).step);
    } else if (keys.cycleToolPressed) {
        brush.tool = static_cast<SplatBrush::Tool>((static_cast<int>(brush.tool) + 1) % SplatBrush::toolCount);
    } else {
        return false;
    }
    textures.follow(brush.color);
    return true;
}

Vec2 EditorInteraction::brushRim(const SplatBrush& brush, std::size_t segment, std::size_t segments)
{
    const Vec2 direction = roundCircle(segment, segments);
    const SplatDabShape shape(SplatDab::of(brush, {}), brush);
    return direction * (shape.edgeTexels(direction) / SplatDabShape::texelsPerTile);
}

std::optional<EditorInteraction::BrushPreview> EditorInteraction::brushPreview(
    const SplatCanvas::Brush& brush,
    Vec3 brushPoint,
    const ProjectToPixels& project)
{
    if (brush.radiusTiles <= 0.0f) return std::nullopt;
    BrushPreview preview;
    for (std::size_t segment = 0; segment < BrushPreview::segments; ++segment) {
        const Vec2 rim = brushRim(brush, segment, BrushPreview::segments);
        for (std::size_t ring = 0; ring < BrushPreview::rings; ++ring) {
            const Vec2 offset =
                rim * (static_cast<float>(ring) / static_cast<float>(BrushPreview::rings - 1));
            preview.vertices[ring * BrushPreview::segments + segment] = {
                .position = project(brushPoint + Vec3 { offset.x, offset.y, 0.0f }).value_or(Vec2 {}),
                .opacity = std::clamp(
                    SplatCanvas::coverageAt(offset, brush) * brushPreviewAlpha, 0.0f, 1.0f),
            };
        }
    }
    return preview;
}

std::span<const std::uint16_t> EditorInteraction::BrushPreview::indices()
{
    static constexpr auto table = [] {
        std::array<std::uint16_t, (rings - 1) * segments * 6> result {};
        std::size_t count = 0;
        for (std::size_t inner = 0; inner < (rings - 1) * segments; inner += segments) {
            for (std::size_t segment = 0; segment < segments; ++segment) {
                const std::size_t next = (segment + 1) % segments;
                const std::size_t outer = inner + segments;
                for (const std::size_t index : { inner + segment, inner + next, outer + next,
                         inner + segment, outer + next, outer + segment }) {
                    result[count++] = static_cast<std::uint16_t>(index);
                }
            }
        }
        return result;
    }();
    return table;
}

std::optional<DecorationGizmo::Geometry>
EditorInteraction::decorationGizmoGeometry(
    const Puzzle::Decoration& decoration,
    const ProjectToPixels& project,
    bool includeRotationRings)
{
    const std::optional<Vec2> projectedOrigin = project(decoration.position);
    if (!projectedOrigin) {
        return std::nullopt;
    }

    constexpr float targetAxisLengthPixels = 92.0f;
    constexpr float ringRadiusScale = 0.72f;
    DecorationGizmo::Geometry geometry { .origin = *projectedOrigin, .axes = {}, .rings = {} };
    for (std::size_t axis = 0; axis < axisDirections.size(); ++axis) {
        const std::optional<Vec2> unit = project(decoration.position + axisDirections[axis]);
        if (!unit) return std::nullopt;
        const float unitPixels = std::max(distance(*unit, *projectedOrigin), 1.0f);
        const float worldLength = std::clamp(targetAxisLengthPixels / unitPixels, 0.05f, 100.0f);
        const std::optional<Vec2> end = project(decoration.position + axisDirections[axis] * worldLength);
        if (!end) return std::nullopt;
        geometry.axes[axis] = { .start = *projectedOrigin, .end = *end, .worldLength = worldLength };
    }
    if (!includeRotationRings) return geometry;

    // Each ring lies across the axis it turns about.
    constexpr std::array<std::array<std::size_t, 2>, 3> ringAxes { { { 1, 2 }, { 0, 2 }, { 0, 1 } } };
    for (std::size_t ring = 0; ring < geometry.rings.size(); ++ring) {
        const auto [first, second] = ringAxes[ring];
        const Vec3 across = axisDirections[first] * (geometry.axes[first].worldLength * ringRadiusScale);
        const Vec3 along = axisDirections[second] * (geometry.axes[second].worldLength * ringRadiusScale);
        for (std::size_t segment = 0; segment <= DecorationGizmo::ringSegments; ++segment) {
            const Vec2 circle = roundCircle(segment, DecorationGizmo::ringSegments);
            const std::optional<Vec2> pixel =
                project(decoration.position + across * circle.x + along * circle.y);
            if (!pixel) return std::nullopt;
            geometry.rings[ring][segment] = *pixel;
        }
    }
    geometry.hasRings = true;
    return geometry;
}

Vec2 EditorInteraction::pointerPixels(
    Vec2 pointer,
    Vec2 windowSize,
    Vec2 pixelSize)
{
    return {
        windowSize.x > 0.0f
            ? pointer.x * pixelSize.x / windowSize.x
            : pointer.x,
        windowSize.y > 0.0f
            ? pointer.y * pixelSize.y / windowSize.y
            : pointer.y,
    };
}

std::optional<Vec2> EditorInteraction::selectorLabelAnchor(
    const Puzzle::PuzzleSelector& selector, const ProjectToPixels& project)
{
    return project({
        static_cast<float>(selector.cell.x) + 0.5f,
        static_cast<float>(selector.cell.y) + 0.5f,
        static_cast<float>(selector.cell.z) + 1.25f,
    });
}

GridPosition EditorInteraction::constrainToAxis(
    GridPosition anchor, GridPosition point)
{
    if (std::abs(point.x - anchor.x) >= std::abs(point.y - anchor.y)) {
        point.y = anchor.y;
    } else {
        point.x = anchor.x;
    }
    return point;
}

} // namespace sokoban
