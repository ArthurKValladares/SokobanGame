#pragma once

#include "engine/Puzzle.hpp"
#include "engine/Math.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>

namespace sokoban {

// Vulkan- and UI-free transform manipulator. Presentation code supplies the
// projected handles; this class owns hit testing and drag semantics.
class DecorationGizmo {
public:
    enum class Mode : uint8_t {
        Translate,
        Rotate,
        Scale,
    };

    enum class Axis : uint8_t {
        X,
        Y,
        Z,
    };

    struct AxisHandle {
        Vec2 start;
        Vec2 end;
        float worldLength = 1.0f;
    };

    static constexpr std::array axes { Axis::X, Axis::Y, Axis::Z };

    // The points of a circle as it is seen, with the first again at the end.
    static constexpr std::size_t ringSegments = 64;
    using Ring = std::array<Vec2, ringSegments + 1>;

    struct Geometry {
        Vec2 origin;
        std::array<AxisHandle, 3> axes;
        // Only made for turning.
        std::array<Ring, 3> rings;
        bool hasRings = false;
    };

    void setMode(Mode mode);
    [[nodiscard]] Mode mode() const;
    [[nodiscard]] std::optional<Axis> hoveredAxis(
        const Geometry& geometry,
        Vec2 pointer) const;
    [[nodiscard]] bool beginDrag(
        const Geometry& geometry,
        Vec2 pointer,
        const Puzzle::Decoration& decoration);
    [[nodiscard]] std::optional<Puzzle::Decoration> updateDrag(
        Vec2 pointer) const;
    void endDrag();
    [[nodiscard]] bool dragging() const;
    [[nodiscard]] std::optional<Axis> activeAxis() const;

private:
    struct DragState {
        Axis axis = Axis::X;
        Vec2 startPointer;
        Vec2 pixelDirection { 1.0f, 0.0f };
        float unitsPerPixel = 1.0f;
        Puzzle::Decoration startDecoration;
    };

    Mode mode_ = Mode::Translate;
    std::optional<DragState> drag_;
};

} // namespace sokoban
