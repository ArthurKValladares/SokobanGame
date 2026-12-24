#include "TestHarness.hpp"

#include "engine/EditorCursorArt.hpp"
#include "engine/EditorInteraction.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <utility>
#include <iostream>
#include <optional>
#include <vector>

namespace {

bool near(float left, float right, float tolerance = 0.001f)
{
    return std::abs(left - right) <= tolerance;
}

void testBrushPreviewTopologyAndCoverage()
{
    sokoban::SplatCanvas::Brush brush;
    brush.radiusTiles = 3.0f;
    brush.hardness = 0.5f;
    brush.opacity = 0.8f;
    float projectedElevation = -1.0f;
    const auto preview = sokoban::EditorInteraction::brushPreview(
        brush,
        { 10.0f, 20.0f, 4.25f },
        [&](sokoban::Vec3 world) -> std::optional<sokoban::Vec2> {
            projectedElevation = world.z;
            return sokoban::Vec2 { world.x * 10.0f, world.y * 10.0f };
        });

    CHECK(preview.has_value());
    if (!preview) return;
    const auto indices = sokoban::EditorInteraction::BrushPreview::indices();
    CHECK(preview->vertices.size() == 13 * 48);
    CHECK(indices.size() == 12 * 48 * 6);
    CHECK(preview->rim().size() == 48);
    CHECK(near(projectedElevation, 4.25f));
    CHECK(near(preview->vertices.front().position.x, 100.0f));
    CHECK(near(preview->vertices.front().position.y, 200.0f));
    CHECK(near(preview->rim().front().position.x, 130.0f));
    CHECK(near(preview->rim().front().position.y, 200.0f));
    CHECK(preview->vertices.front().opacity > preview->vertices.back().opacity);

    // Every ring but the rim starts two triangles at each of its points, and
    // no triangle has a point twice.
    for (std::size_t first = 0; first < indices.size(); first += 3) {
        const auto [a, b, c] = std::array { indices[first], indices[first + 1], indices[first + 2] };
        CHECK(a < preview->vertices.size() && b < preview->vertices.size() && c < preview->vertices.size());
        CHECK(a != b && b != c && a != c);
    }
}

void testEmptyBrushHasNoGeometry()
{
    sokoban::SplatCanvas::Brush brush;
    brush.radiusTiles = 0.0f;
    const auto preview = sokoban::EditorInteraction::brushPreview(
        brush,
        {},
        [](sokoban::Vec3) -> std::optional<sokoban::Vec2> {
            return sokoban::Vec2 {};
        });
    CHECK(!preview.has_value());
}

void testBrushOutlineFollowsTheTip()
{
    using namespace sokoban;
    const SplatBrush square { .radiusTiles = 2.0f, .tip = SplatBrush::Tip::Square };
    const Vec2 side = EditorInteraction::brushRim(square, 0, 48);
    const Vec2 corner = EditorInteraction::brushRim(square, 6, 48);
    CHECK(near(side.x, 2.0f) && near(side.y, 0.0f));
    CHECK(near(corner.x, 2.0f) && near(corner.y, 2.0f));
    CHECK(near(length(EditorInteraction::brushRim({ .radiusTiles = 2.0f }, 6, 48)), 2.0f));
}

void testBrushKeys()
{
    using namespace sokoban;
    using enum SplatBrush::Color;
    SplatBrush brush;
    SplatTextureSwap textures;
    const auto press = [&](const InputRouter::EditorInput& keys) {
        return EditorInteraction::adjustBrush(brush, textures, keys);
    };
    CHECK(!press({}) && !press({ .deleting = true }) && brush == SplatBrush {});
    CHECK(press({ .brushSizeStep = 1 }) && brush.radiusTiles > 1.1f);
    CHECK(press({ .brushSizeStep = -1 }) && near(brush.radiusTiles, 1.0f));
    CHECK(press({ .brushHardnessStep = 1 }) && near(brush.hardness, 0.6f));
    CHECK(press({ .rotateTilePressed = true }) && near(brush.angleDegrees, 15.0f));
    CHECK(press({ .cycleToolPressed = true }) && brush.tool == SplatBrush::Tool::Smooth);
    CHECK(press({ .cycleToolPressed = true }) && press({ .cycleToolPressed = true }));
    CHECK(brush.tool == SplatBrush::Tool::Paint);
    CHECK(press({ .recentTileSlot = 3 }) && brush.color == Layer3);
    CHECK(press({ .recentTileSlot = 4 }) && brush.color == Layer3);
    CHECK(press({ .swapBrushTexturePressed = true }) && brush.color == Layer1);
    CHECK(press({ .swapBrushTexturePressed = true }) && brush.color == Layer3);
    // A texture that was chosen in the panel counts too.
    brush.color = Layer2;
    CHECK(!press({}));
    CHECK(press({ .swapBrushTexturePressed = true }) && brush.color == Layer3);
}

void testGizmoTargetsConstantPixelLength()
{
    sokoban::Puzzle::Decoration decoration;
    decoration.position = { 2.0f, 3.0f, 4.0f };
    const auto geometry =
        sokoban::EditorInteraction::decorationGizmoGeometry(
            decoration,
            [](sokoban::Vec3 world) -> std::optional<sokoban::Vec2> {
                return sokoban::Vec2 {
                    world.x * 20.0f + world.z * 5.0f,
                    world.y * 10.0f - world.z * 5.0f,
                };
            });

    CHECK(geometry.has_value());
    for (const auto& axis : geometry->axes) {
        const float x = axis.end.x - axis.start.x;
        const float y = axis.end.y - axis.start.y;
        CHECK(near(std::sqrt(x * x + y * y), 92.0f));
    }
    CHECK(geometry->hasRings);
    for (const auto& ring : geometry->rings) {
        CHECK(near(ring.front().x, ring.back().x));
        CHECK(near(ring.front().y, ring.back().y));
    }
}

void testPointerPixelScaling()
{
    const sokoban::Vec2 scaled = sokoban::EditorInteraction::pointerPixels(
        { 320.0f, 180.0f }, { 1280.0f, 720.0f }, { 2560.0f, 1440.0f });
    CHECK(near(scaled.x, 640.0f));
    CHECK(near(scaled.y, 360.0f));
}

void testSelectorLabelsHangOverTheirSelector()
{
    const auto project = [](sokoban::Vec3 world) -> std::optional<sokoban::Vec2> {
        if (world.x > 5.0f) return std::nullopt;
        return sokoban::Vec2 { world.x * 10.0f, world.z * 20.0f };
    };
    const auto anchor = sokoban::EditorInteraction::selectorLabelAnchor(
        { .id = 2, .cell = { 1, 3, 1 } }, project);
    CHECK(anchor.has_value());
    CHECK(anchor && near(anchor->x, 15.0f) && near(anchor->y, 45.0f));
    CHECK(!sokoban::EditorInteraction::selectorLabelAnchor({ .id = 9, .cell = { 5, 7, 2 } }, project));
}

std::vector<sokoban::GridPosition> gridLine(sokoban::GridPosition from, sokoban::GridPosition to)
{
    std::vector<sokoban::GridPosition> cells;
    sokoban::EditorInteraction::forEachOnLine(from, to, [&](sokoban::GridPosition cell) { cells.push_back(cell); });
    return cells;
}

void testGridLineIsContinuousAndInclusive()
{
    using sokoban::GridPosition;
    const auto single = gridLine({ 3, 4 }, { 3, 4 });
    CHECK(single.size() == 1);

    const auto horizontal = gridLine({ 5, 1 }, { 1, 1 });
    CHECK(horizontal.size() == 5);
    CHECK((horizontal.front() == GridPosition { 5, 1 }));
    CHECK((horizontal.back() == GridPosition { 1, 1 }));

    for (const auto& [from, to] : std::array {
             std::pair { GridPosition { 0, 0 }, GridPosition { 7, 3 } },
             std::pair { GridPosition { 2, 9 }, GridPosition { -3, 0 } },
             std::pair { GridPosition { 0, 0 }, GridPosition { 4, -4 } },
         }) {
        const auto line = gridLine(from, to);
        CHECK((line.front() == from));
        CHECK((line.back() == to));
        CHECK(line.size() ==
            static_cast<std::size_t>(std::max(
                std::abs(to.x - from.x), std::abs(to.y - from.y))) + 1U);
        for (std::size_t index = 1; index < line.size(); ++index) {
            CHECK(std::abs(line[index].x - line[index - 1].x) <= 1);
            CHECK(std::abs(line[index].y - line[index - 1].y) <= 1);
        }
    }
}

void testAxisConstraint()
{
    using sokoban::EditorInteraction;
    using sokoban::GridPosition;
    CHECK((EditorInteraction::constrainToAxis({ 2, 2 }, { 7, 4 }) ==
        GridPosition { 7, 2 }));
    CHECK((EditorInteraction::constrainToAxis({ 2, 2 }, { 1, -5 }) ==
        GridPosition { 2, -5 }));
}

} // namespace

void testEditorToolCursors()
{
    TEST("editorToolCursors");
    namespace art = sokoban::editorCursorArt;
    const auto check = [](const art::Image& image) {
        CHECK(image.rgba.size() ==
            static_cast<std::size_t>(art::size * art::size * 4));
        // The tip under the hotspot is solid; the opposite corners are
        // clear, so the cursor is a drawing and not a square.
        CHECK(image.alphaAt(image.hotspotX, image.hotspotY) == 255);
        CHECK(image.alphaAt(art::size - 1, art::size - 1) == 0);
        CHECK(image.alphaAt(0, 0) == 0);
        // Mostly transparent, with something drawn on it.
        std::size_t opaque = 0;
        for (int y = 0; y < art::size; ++y) {
            for (int x = 0; x < art::size; ++x) {
                opaque += image.alphaAt(x, y) > 128 ? 1U : 0U;
            }
        }
        CHECK(opaque > 100);
        CHECK(opaque < static_cast<std::size_t>(art::size * art::size / 2));
    };
    check(art::eyedropper());
    const art::Image brush = art::brush({ 0.2f, 0.4f, 1.0f });
    check(brush);
    // The bristles carry the active link color.
    const std::size_t bristle =
        static_cast<std::size_t>((25 * art::size + 7) * 4);
    CHECK(brush.rgba[bristle + 2] > 200);
    CHECK(brush.rgba[bristle + 0] < 80);
    const art::Image orange = art::brush({ 1.0f, 0.72f, 0.12f });
    CHECK(orange.rgba[bristle + 0] > 200);
    CHECK(orange.rgba[bristle + 2] < 80);
}

int main()
{
    testEditorToolCursors();
    testBrushPreviewTopologyAndCoverage();
    testEmptyBrushHasNoGeometry();
    testBrushOutlineFollowsTheTip();
    testBrushKeys();
    testGizmoTargetsConstantPixelLength();
    testPointerPixelScaling();
    testSelectorLabelsHangOverTheirSelector();
    testGridLineIsContinuousAndInclusive();
    testAxisConstraint();

    if (failures != 0) {
        std::cerr << "EditorInteractionTests: " << failures
                  << " failure(s) of " << checks << " checks\n";
        return 1;
    }
    std::cout << "EditorInteractionTests: " << checks << " checks passed\n";
    return 0;
}
