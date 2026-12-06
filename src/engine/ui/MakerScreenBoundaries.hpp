#pragma once

#include "engine/Geometry.hpp"
#include "engine/MakerSession.hpp"
#include "engine/ui/Ui.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace sokoban {

// Screen slots in the editor are relative to the active screen. A 3-by-3
// neighborhood has 12 horizontal and 12 vertical segments, including seams.
template<class Emit>
void forEachMakerScreenBoundary(
    const OverworldLayout& layout, OverworldSlot active, bool showNeighbors, Emit emit)
{
    std::array<std::array<bool, 3>, 3> visible {};
    visible[1][1] = true;
    if (showNeighbors) {
        for (const auto& screen : layout.screens) {
            const auto dx = static_cast<std::int64_t>(screen.slot.x) - active.x;
            const auto dy = static_cast<std::int64_t>(screen.slot.y) - active.y;
            if (dx >= -1 && dx <= 1 && dy >= -1 && dy <= 1) {
                visible[dy + 1][dx + 1] = true;
            }
        }
    }
    const int width = static_cast<int>(layout.screenWidth);
    const int height = static_cast<int>(layout.screenHeight);
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            if (!visible[row][col]) continue;
            const int x = (col - 1) * width;
            const int y = (row - 1) * height;
            emit(GridPosition { x, y }, GridPosition { x + width, y });
            emit(GridPosition { x, y }, GridPosition { x, y + height });
            // The next screen supplies a shared edge as its top or left.
            if (col == 2 || !visible[row][col + 1])
                emit(GridPosition { x + width, y }, GridPosition { x + width, y + height });
            if (row == 2 || !visible[row + 1][col])
                emit(GridPosition { x, y + height }, GridPosition { x + width, y + height });
        }
    }
}

inline bool clipMakerBoundaryToNearPlane(Vec3& from, Vec3& to, Plane plane)
{
    const float a = signedDistance(plane, from);
    const float b = signedDistance(plane, to);
    if (a < 0.0f && b < 0.0f) return false;
    if (a < 0.0f) from = lerp(from, to, a / (a - b));
    else if (b < 0.0f) to = lerp(from, to, a / (a - b));
    return true;
}

template<class Project>
void drawMakerScreenBoundaries(
    UiContext& ui, UiRect scene, const MakerSession& maker, float scale, Project project,
    std::optional<Plane> nearPlane = {})
{
    struct Segment { Vec2 from, to; };
    std::array<Segment, 24> lines;
    std::size_t count = 0;
    const auto groundCorner = [](GridPosition cell) -> Vec3 {
        return { static_cast<float>(cell.x), static_cast<float>(cell.y), 1.0f };
    };
    forEachMakerScreenBoundary(maker.overworldLayout(), maker.currentScreenSlot(), maker.showNeighbors(),
        [&](GridPosition from, GridPosition to) {
            auto start = groundCorner(from);
            auto end = groundCorner(to);
            if (nearPlane && !clipMakerBoundaryToNearPlane(start, end, *nearPlane)) return;
            const auto a = project(start);
            const auto b = project(end);
            if (a && b) lines[count++] = { *a, *b };
        });
    const auto segments = std::span(lines).first(count);
    ui.pushClip(scene);
    // A dark casing keeps the boundary legible over both stone and water.
    // Draw it first so it never covers the bright line at a shared corner.
    for (const auto& segment : segments)
        ui.line(segment.from, segment.to, { 0.04f, 0.08f, 0.10f, 0.92f }, 4.0f * scale);
    for (const auto& segment : segments)
        ui.line(segment.from, segment.to, { 0.55f, 0.95f, 0.83f, 1.0f }, 2.0f * scale);
    ui.popClip();
}

} // namespace sokoban
