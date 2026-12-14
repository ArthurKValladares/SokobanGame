#pragma once

#include "engine/Geometry.hpp"
#include "engine/MakerSession.hpp"
#include "engine/ui/Ui.hpp"

#include <algorithm>
#include <array>
#include <bitset>
#include <optional>

namespace sokoban {

// Draw each shared edge once, in tile coordinates relative to the active screen.
template<class Emit>
void forEachMakerScreenBoundary(
    const OverworldLayout& layout, OverworldSlot active, bool fullOverworld, Emit emit)
{
    // Valid layouts fit within maxSlotSpan. Leave an empty row and column
    // beyond the map for the bottom and right edge checks.
    constexpr auto size = OverworldLayout::maxSlotSpan + 1;
    std::array<std::bitset<size>, size> visible {};
    OverworldSlot first = active;
    for (const auto& screen : layout.screens) {
        first.x = std::min(first.x, screen.slot.x);
        first.y = std::min(first.y, screen.slot.y);
    }
    for (const auto& screen : layout.screens) {
        if (fullOverworld || screen.slot == active)
            visible[screen.slot.y - first.y].set(screen.slot.x - first.x);
    }
    const int width = static_cast<int>(layout.screenWidth);
    const int height = static_cast<int>(layout.screenHeight);
    for (const auto& screen : layout.screens) {
        const int row = screen.slot.y - first.y;
        const int col = screen.slot.x - first.x;
        if (!visible[row][col]) continue;
        const int x = (screen.slot.x - active.x) * width;
        const int y = (screen.slot.y - active.y) * height;
        emit(GridPosition { x, y }, GridPosition { x + width, y });
        emit(GridPosition { x, y }, GridPosition { x, y + height });
        // The next screen supplies a shared edge as its top or left.
        if (!visible[row][col + 1])
            emit(GridPosition { x + width, y }, GridPosition { x + width, y + height });
        if (!visible[row + 1][col])
            emit(GridPosition { x, y + height }, GridPosition { x + width, y + height });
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
    const auto& layout = maker.overworldLayout();
    const auto screenCount = maker.showFullOverworld() ? layout.screens.size() : 1;
    ArenaArray<Segment> segments(ui.frameArena(), 4 * screenCount);
    const auto groundCorner = [](GridPosition cell) -> Vec3 {
        return { static_cast<float>(cell.x), static_cast<float>(cell.y), 1.0f };
    };
    forEachMakerScreenBoundary(layout, maker.currentScreenSlot(), maker.showFullOverworld(),
        [&](GridPosition from, GridPosition to) {
            auto start = groundCorner(from);
            auto end = groundCorner(to);
            if (nearPlane && !clipMakerBoundaryToNearPlane(start, end, *nearPlane)) return;
            const auto a = project(start);
            const auto b = project(end);
            if (a && b) segments.push_back({ *a, *b });
        });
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
