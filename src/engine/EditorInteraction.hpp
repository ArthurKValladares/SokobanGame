#pragma once

#include "engine/DecorationGizmo.hpp"
#include "engine/SplatCanvas.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace sokoban {

// Headless geometry and coordinate policy for editor interaction overlays.
// The renderer adapter supplies world-to-pixel projection; this module owns
// sampling, topology, and scale so those rules can be tested without Vulkan
// or ImGui.
class EditorInteraction {
public:
    using ProjectToPixels = std::function<std::optional<Vec2>(Vec3)>;
    using SelectorText =
        std::function<std::string(const Puzzle::PuzzleSelector&)>;

    struct BrushVertex {
        Vec2 position;
        float opacity = 0.0f;
    };

    struct BrushPreview {
        std::vector<BrushVertex> vertices;
        std::vector<std::uint32_t> indices;
        std::vector<Vec2> rim;
    };

    struct SelectorLabel {
        uint32_t id = 0;
        std::string text;
        Vec2 anchor;

        bool operator==(const SelectorLabel&) const = default;
    };

    [[nodiscard]] static BrushPreview brushPreview(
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
    [[nodiscard]] static std::vector<SelectorLabel> selectorLabels(
        const std::vector<Puzzle::PuzzleSelector>& selectors,
        const ProjectToPixels& project,
        const SelectorText& text = {});

    // The board columns a drag crosses between two sampled pointer cells,
    // both ends included, so a fast drag paints a connected line instead of
    // one cell per frame. 8-connected (Bresenham).
    [[nodiscard]] static std::vector<GridPosition> gridLine(
        GridPosition from, GridPosition to);

    // Shift-drag: keeps `point` on the anchor's row or column, whichever the
    // pointer has moved further along.
    [[nodiscard]] static GridPosition constrainToAxis(
        GridPosition anchor, GridPosition point);
};

} // namespace sokoban
