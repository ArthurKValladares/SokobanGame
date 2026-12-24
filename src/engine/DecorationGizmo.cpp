#include "engine/DecorationGizmo.hpp"

#include <algorithm>
#include <limits>

namespace sokoban {
namespace {

constexpr float axisHitRadiusPixels = 11.0f;
constexpr float ringHitRadiusPixels = 9.0f;
constexpr float rotationDegreesPerPixel = 0.75f;

struct NearestSegment {
    float distance = std::numeric_limits<float>::max();
    Vec2 direction {};
};

// The part of a ring that is nearest to the pointer.
NearestSegment nearestSegment(const DecorationGizmo::Ring& ring, Vec2 pointer)
{
    NearestSegment nearest;
    for (std::size_t point = 1; point < ring.size(); ++point) {
        const float distance = distanceToSegment(pointer, ring[point - 1], ring[point]);
        if (distance < nearest.distance) {
            nearest = { distance, normalize(ring[point] - ring[point - 1]) };
        }
    }
    return nearest;
}

std::size_t axisIndex(DecorationGizmo::Axis axis)
{
    return static_cast<std::size_t>(axis);
}

float& component(Vec3& value, DecorationGizmo::Axis axis)
{
    switch (axis) {
    case DecorationGizmo::Axis::X: return value.x;
    case DecorationGizmo::Axis::Y: return value.y;
    case DecorationGizmo::Axis::Z: return value.z;
    }
    return value.x;
}

} // namespace

void DecorationGizmo::setMode(Mode mode)
{
    if (!drag_) {
        mode_ = mode;
    }
}

DecorationGizmo::Mode DecorationGizmo::mode() const
{
    return mode_;
}

std::optional<DecorationGizmo::Axis> DecorationGizmo::hoveredAxis(
    const Geometry& geometry,
    Vec2 pointer) const
{
    const bool rotating = mode_ == Mode::Rotate;
    if (rotating && !geometry.hasRings) return std::nullopt;
    const float radius = rotating ? ringHitRadiusPixels : axisHitRadiusPixels;
    float nearestDistance = std::numeric_limits<float>::max();
    std::optional<Axis> nearest;
    for (const Axis axis : axes) {
        const std::size_t index = axisIndex(axis);
        const float distance = rotating
            ? nearestSegment(geometry.rings[index], pointer).distance
            : distanceToSegment(pointer, geometry.axes[index].start, geometry.axes[index].end);
        if (distance <= radius && distance < nearestDistance) {
            nearestDistance = distance;
            nearest = axis;
        }
    }
    return nearest;
}

bool DecorationGizmo::beginDrag(
    const Geometry& geometry,
    Vec2 pointer,
    const Puzzle::Decoration& decoration)
{
    if (drag_) {
        return false;
    }
    const std::optional<Axis> hit = hoveredAxis(geometry, pointer);
    if (!hit) {
        return false;
    }

    Vec2 direction;
    float unitsPerPixel = 1.0f;
    const std::size_t index = axisIndex(*hit);
    if (mode_ == Mode::Rotate) {
        direction = nearestSegment(geometry.rings[index], pointer).direction;
        unitsPerPixel = rotationDegreesPerPixel;
    } else {
        const AxisHandle& handle = geometry.axes[index];
        const Vec2 projectedAxis = subtract(handle.end, handle.start);
        const float projectedLength = std::max(length(projectedAxis), 1.0f);
        direction = normalize(projectedAxis);
        unitsPerPixel = mode_ == Mode::Translate
            ? handle.worldLength / projectedLength
            : 1.0f / projectedLength;
    }

    drag_ = DragState {
        .axis = *hit,
        .startPointer = pointer,
        .pixelDirection = direction,
        .unitsPerPixel = unitsPerPixel,
        .startDecoration = decoration,
    };
    return true;
}

std::optional<Puzzle::Decoration> DecorationGizmo::updateDrag(Vec2 pointer) const
{
    if (!drag_) {
        return std::nullopt;
    }
    Puzzle::Decoration result = drag_->startDecoration;
    const float amount = dot(
        subtract(pointer, drag_->startPointer),
        drag_->pixelDirection) * drag_->unitsPerPixel;
    switch (mode_) {
    case Mode::Translate:
        component(result.position, drag_->axis) += amount;
        break;
    case Mode::Rotate:
        component(result.rotationDegrees, drag_->axis) += amount;
        break;
    case Mode::Scale: {
        float& scale = component(result.scale, drag_->axis);
        scale = std::max(scale + amount, 0.001f);
        break;
    }
    }
    return result;
}

void DecorationGizmo::endDrag()
{
    drag_.reset();
}

bool DecorationGizmo::dragging() const
{
    return drag_.has_value();
}

std::optional<DecorationGizmo::Axis> DecorationGizmo::activeAxis() const
{
    return drag_ ? std::optional<Axis>(drag_->axis) : std::nullopt;
}

} // namespace sokoban
