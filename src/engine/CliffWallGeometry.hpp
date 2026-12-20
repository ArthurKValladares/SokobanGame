#pragma once

#include "engine/AssetManifest.hpp"
#include "engine/render/RenderTypes.hpp"
#include "engine/TileModuleGeometry.hpp"
#include "engine/TileTypes.hpp"

#include <algorithm>
#include <array>
#include <span>
#include <string_view>

namespace sokoban {

inline constexpr std::array<std::array<std::string_view, 2>, 6> cliffWallModelNames {{
    { "CliffWallIslandA", "CliffWallIslandB" },
    { "CliffWallEndA", "CliffWallEndB" },
    { "CliffWallStripA", "CliffWallStripB" },
    { "CliffWallCornerA", "CliffWallCornerB" },
    { "CliffWallEdgeA", "CliffWallEdgeB" },
    { "CliffWallInteriorA", "CliffWallInteriorB" },
}};

inline constexpr std::array<std::array<float, 13>, 2> cliffWallTopInsetProfiles {{
    { 0, 0, .0429f, .066f, .05808f, .07788f, .06864f, .0594f, .07392f, .05478f, .03762f, 0, 0 },
    { 0, 0, .05412f, .04026f, .07128f, .05808f, .07986f, .06468f, .05544f, .06864f, .04884f, 0, 0 },
}};
inline constexpr std::size_t cliffWallTopBoundaryCount = 48;
inline constexpr std::size_t cliffWallTopPatchCount = 24;
inline constexpr float cliffWallCornerTaperRadius = 1.0f / 6.0f;
inline constexpr std::array<float, 2> cliffWallCornerTaperAmounts { .0605f, .066f };

// Match the native convex-corner taper. Shared or concave corners stay fixed:
// only a corner with both incident sides exposed can move inward. Weights use
// the original point, and the disjoint supports leave neighboring joins intact.
[[nodiscard]] constexpr Vec2 cliffWallConvexCornerTaper(
    Vec2 point, uint8_t exposedSideMask, uint32_t variant, float height = 1.0f)
{
    constexpr std::array<Vec2, 4> corners {{ { 0, 0 }, { 1, 0 }, { 1, 1 }, { 0, 1 } }};
    constexpr std::array<uint8_t, 4> cornerMasks { 9, 3, 6, 12 };
    const float amount = cliffWallCornerTaperAmounts[variant % cliffWallCornerTaperAmounts.size()] *
        std::clamp(height, 0.0f, 1.0f);
    Vec2 tapered = point;
    for (std::size_t corner = 0; corner < corners.size(); ++corner) {
        if ((exposedSideMask & cornerMasks[corner]) != cornerMasks[corner]) continue;
        const Vec2 origin = corners[corner];
        const float dx = std::max(0.0f, origin.x == 0 ? point.x : 1.0f - point.x);
        const float dy = std::max(0.0f, origin.y == 0 ? point.y : 1.0f - point.y);
        const float shift = amount * std::max(0.0f, 1.0f - dx / cliffWallCornerTaperRadius) *
            std::max(0.0f, 1.0f - dy / cliffWallCornerTaperRadius);
        tapered.x += origin.x == 0 ? shift : -shift;
        tapered.y += origin.y == 0 ? shift : -shift;
    }
    return tapered;
}

// The native upper boundary, in local unit-cell XY. Side samples run
// North/East/South/West with no duplicated corner; hidden sides stay straight.
[[nodiscard]] constexpr std::array<Vec2, cliffWallTopBoundaryCount> cliffWallTopBoundary(
    uint8_t exposedSideMask, uint32_t variant)
{
    std::array<Vec2, cliffWallTopBoundaryCount> points {};
    const auto& profile = cliffWallTopInsetProfiles[variant % cliffWallTopInsetProfiles.size()];
    for (std::size_t side = 0; side < 4; ++side) {
        for (std::size_t sample = 0; sample < 12; ++sample) {
            const float u = static_cast<float>(sample) / 12.0f;
            const float depth = (exposedSideMask & (1U << side)) != 0 ? profile[sample] : 0.0f;
            const Vec2 point = side == 0 ? Vec2 { u, depth }
                : side == 1 ? Vec2 { 1.0f - depth, u }
                : side == 2 ? Vec2 { 1.0f - u, 1.0f - depth }
                : Vec2 { depth, 1.0f - u };
            points[side * 12 + sample] = cliffWallConvexCornerTaper(point, exposedSideMask, variant);
        }
    }
    return points;
}

// The same planar fan is used by drawing, continuous paint picking and
// shadows. Visual scale/elevation affect these points, never the logical cell.
[[nodiscard]] std::array<std::array<Vec3, 4>, cliffWallTopPatchCount> cliffWallTopPatches(
    const RenderFrameData::Tile& tile);

using CliffWallModule = TileModule;

// Native unit-cell modules rotate about the cell center, North toward East.
[[nodiscard]] constexpr CliffWallModule cliffWallModuleForMask(uint8_t mask)
{
    return tileModuleForMask(mask);
}

[[nodiscard]] constexpr CliffWallModule cliffWallModuleForMask(uint8_t mask, uint32_t authoredQuarterTurns)
{
    return tileModuleForMask(mask, authoredQuarterTurns);
}

// Resolve authored and hover-preview cliffs against emitted, same-height
// cliff cells. Their body stays undeformed and their flat top stays splattable.
// Authored rotation is retained wherever the connection shape is symmetric;
// asymmetric modules keep their exposed faces and hidden joins in place.
void processCliffWallGeometry(
    std::span<RenderFrameData::Tile> tiles, const AssetManifest& manifest);

// Hedge wall modules, one row per shape in tileModuleCanonicalMasks order and
// one column per Hedge Wall brush. The island is the brush's own model.
inline constexpr std::array<std::array<std::string_view, 4>, 6> hedgeWallModelNames {{
    { "HedgeWall01", "HedgeWall02", "HedgeWall03", "HedgeWall04" },
    { "HedgeWallEnd01", "HedgeWallEnd02", "HedgeWallEnd03", "HedgeWallEnd04" },
    { "HedgeWallStrip01", "HedgeWallStrip02", "HedgeWallStrip03", "HedgeWallStrip04" },
    { "HedgeWallCorner01", "HedgeWallCorner02", "HedgeWallCorner03", "HedgeWallCorner04" },
    { "HedgeWallEdge01", "HedgeWallEdge02", "HedgeWallEdge03", "HedgeWallEdge04" },
    { "HedgeWallInterior01", "HedgeWallInterior02", "HedgeWallInterior03", "HedgeWallInterior04" },
}};

// Sandstone wall modules, laid out like the hedge wall's.
inline constexpr std::array<std::array<std::string_view, 4>, 6> sandstoneWallModelNames {{
    { "SandstoneWall01", "SandstoneWall02", "SandstoneWall03", "SandstoneWall04" },
    { "SandstoneWallEnd01", "SandstoneWallEnd02", "SandstoneWallEnd03", "SandstoneWallEnd04" },
    { "SandstoneWallStrip01", "SandstoneWallStrip02", "SandstoneWallStrip03", "SandstoneWallStrip04" },
    { "SandstoneWallCorner01", "SandstoneWallCorner02", "SandstoneWallCorner03", "SandstoneWallCorner04" },
    { "SandstoneWallEdge01", "SandstoneWallEdge02", "SandstoneWallEdge03", "SandstoneWallEdge04" },
    { "SandstoneWallInterior01", "SandstoneWallInterior02", "SandstoneWallInterior03",
      "SandstoneWallInterior04" },
}};

// Basalt column wall modules, laid out like the hedge wall's.
inline constexpr std::array<std::array<std::string_view, 4>, 6> basaltWallModelNames {{
    { "BasaltWall01", "BasaltWall02", "BasaltWall03", "BasaltWall04" },
    { "BasaltWallEnd01", "BasaltWallEnd02", "BasaltWallEnd03", "BasaltWallEnd04" },
    { "BasaltWallStrip01", "BasaltWallStrip02", "BasaltWallStrip03", "BasaltWallStrip04" },
    { "BasaltWallCorner01", "BasaltWallCorner02", "BasaltWallCorner03", "BasaltWallCorner04" },
    { "BasaltWallEdge01", "BasaltWallEdge02", "BasaltWallEdge03", "BasaltWallEdge04" },
    { "BasaltWallInterior01", "BasaltWallInterior02", "BasaltWallInterior03",
      "BasaltWallInterior04" },
}};

// The joined wall families in JoinedWall order, after None.
inline constexpr std::array<JoinedWall, 3> joinedWallFamilies {
    JoinedWall::Hedge, JoinedWall::Sandstone, JoinedWall::Basalt };

[[nodiscard]] constexpr const std::array<std::array<std::string_view, 4>, 6>& joinedWallModelNames(
    JoinedWall family)
{
    return family == JoinedWall::Sandstone ? sandstoneWallModelNames
        : family == JoinedWall::Basalt     ? basaltWallModelNames
                                           : hedgeWallModelNames;
}

[[nodiscard]] constexpr JoinedWall joinedWallFor(TileType tile)
{
    return tileTypeIsHedgeWall(tile)       ? JoinedWall::Hedge
        : tileTypeIsSandstoneWall(tile)    ? JoinedWall::Sandstone
        : tileTypeIsBasaltWall(tile)       ? JoinedWall::Basalt
                                           : JoinedWall::None;
}

[[nodiscard]] constexpr uint32_t joinedWallVariantFor(TileType tile)
{
    return tileTypeIsHedgeWall(tile)      ? hedgeWallVariantFor(tile)
        : tileTypeIsSandstoneWall(tile)   ? sandstoneWallVariantFor(tile)
                                          : basaltWallVariantFor(tile);
}

// Join same-height walls of one family, of any version, into one continuous
// body: each picks the module whose flat, open sides face its neighbours.
void processJoinedWallGeometry(
    std::span<RenderFrameData::Tile> tiles, const AssetManifest& manifest);

} // namespace sokoban
