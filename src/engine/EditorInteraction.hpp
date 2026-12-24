#pragma once

#include "engine/DecorationGizmo.hpp"
#include "engine/InputRouter.hpp"
#include "engine/SplatCanvas.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <optional>
#include <span>

namespace sokoban {

// Headless geometry and coordinate policy for editor interaction overlays.
// The renderer adapter supplies world-to-pixel projection; this module owns
// sampling, topology, and scale so those rules can be tested without Vulkan
// or ImGui.
class EditorInteraction {
public:
    using ProjectToPixels = std::function<std::optional<Vec2>(Vec3)>;

    struct BrushVertex {
        Vec2 position;
        float opacity = 0.0f;
    };

    // A disc of rings round the brush's center, the last of them its rim.
    struct BrushPreview {
        static constexpr std::size_t segments = 48;
        static constexpr std::size_t rings = 13;

        std::array<BrushVertex, rings * segments> vertices;

        [[nodiscard]] std::span<const BrushVertex> rim() const
        {
            return std::span(vertices).last(segments);
        }
        // The two triangles of every quad between two rings.
        [[nodiscard]] static std::span<const std::uint16_t> indices();
    };

    // What the brush's keys do while it paints a blend mask: size, hardness,
    // angle, tool and texture. False if none of them was pressed.
    static bool adjustBrush(SplatBrush& brush, SplatTextureSwap& textures, const InputRouter::EditorInput& keys);

    // From the centre of the brush to a point on its outline, in tiles.
    [[nodiscard]] static Vec2 brushRim(
        const SplatBrush& brush, std::size_t segment, std::size_t segments);

    // Nothing for a brush without a size.
    [[nodiscard]] static std::optional<BrushPreview> brushPreview(
        const SplatCanvas::Brush& brush,
        Vec3 brushPoint,
        const ProjectToPixels& project);

    [[nodiscard]] static std::optional<DecorationGizmo::Geometry>
        decorationGizmoGeometry(
            const Puzzle::Decoration& decoration,
            const ProjectToPixels& project,
            bool includeRotationRings = true);

    [[nodiscard]] static Vec2 pointerPixels(
        Vec2 pointer,
        Vec2 windowSize,
        Vec2 pixelSize);

    // Where a selector's label is centred, if it is in view.
    [[nodiscard]] static std::optional<Vec2> selectorLabelAnchor(
        const Puzzle::PuzzleSelector& selector, const ProjectToPixels& project);

    // Visits the board columns a drag crosses between two sampled pointer
    // cells, both ends included, so a fast drag paints a connected line
    // instead of one cell per frame. 8-connected (Bresenham).
    static void forEachOnLine(GridPosition from, GridPosition to, const auto& visit)
    {
        const int deltaX = std::abs(to.x - from.x);
        const int deltaY = -std::abs(to.y - from.y);
        const int stepX = from.x < to.x ? 1 : -1;
        const int stepY = from.y < to.y ? 1 : -1;
        int error = deltaX + deltaY;
        visit(from);
        while (from != to) {
            const int doubled = 2 * error;
            if (doubled >= deltaY) {
                error += deltaY;
                from.x += stepX;
            }
            if (doubled <= deltaX) {
                error += deltaX;
                from.y += stepY;
            }
            visit(from);
        }
    }

    // Shift-drag: keeps `point` on the anchor's row or column, whichever the
    // pointer has moved further along.
    [[nodiscard]] static GridPosition constrainToAxis(
        GridPosition anchor, GridPosition point);
};

} // namespace sokoban
